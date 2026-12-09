#include "ActionListener.h"
#include "Messages.h"
#include "TestUtils.hpp"
#include "wire_bridge_cxx/rules.h"
#include <catch2/catch_all.hpp>
#include <chrono>
#include <fmt/format.h>
#include <string>
#include <vector>

PartOne& GetPartOne();

// A word wall is known by the data its record carries, never by a script's
// name or a base (ADR-063): its trigger's scripts name its words as object
// properties whose values are words of power (WOOP records), and those values
// are its words. A fired wall (its trigger's own Disable in the record) is
// put back for a player who lacks a word of it by the shapes table (the
// server's scriptShapes setting): each script of the wall's record stands in
// the state its row's put-back leaves, goes to the state the row names, with
// the row's variables. The walls of every family the game runs: Bleak Falls
// Sanctum's and Dustman's Cairn's (WordWallTriggerScript), Dimhollow Crypt's
// (Dawnguard.esm, DLC1WordWallTriggerScript), Bloodskal Barrow's
// (Dragonborn.esm, DLC2WordWallTriggerScript) and the Dark Brotherhood
// Sanctuary's (a subclass, DBSanctuaryWordWallTriggerScript, with the vanilla
// listener). The test's load order holds Dawnguard.esm third and
// Dragonborn.esm fifth.
namespace {
using Arg = std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>;

constexpr uint32_t kHostActor = 0xff000f91;
constexpr uint32_t kGuestActor = 0xff000f92;
constexpr int kScriptStateOverride = 89;

struct Wall
{
  uint32_t cell;
  uint32_t trigger;
  std::vector<uint32_t> words;
  const char* wordScript;
  const char* listener;
};

const Wall kBleakFalls{ 0x371dd,
                        0x709d2,
                        { 0x13e22 },
                        "WordWallTriggerScript",
                        "WordWallTriggerBleakFallsScript" };
const Wall kDustmansCairn{ 0x2a03a,
                           0x70a02,
                           { 0x20e17, 0x20e18, 0x20e19 },
                           "WordWallTriggerScript",
                           "WordWallTrigger02Script" };
const Wall kDimhollowCrypt{ 0x02000eb7,
                            0x020153eb,
                            { 0x02008a65, 0x02008a64, 0x02008a63 },
                            "DLC1WordWallTriggerScript",
                            "DLC1WordWallTrigger02Script" };
const Wall kBloodskalBarrow{ 0x040142fc,
                             0x04027457,
                             { 0x0401df93, 0x0401df94, 0x0401df95 },
                             "DLC2WordWallTriggerScript",
                             "DLC2WordWallTrigger02Script" };
const Wall kSanctuary{ 0xad5a1,
                       0x70a0e,
                       { 0x60297, 0x60298, 0x60299 },
                       "DBSanctuaryWordWallTriggerScript",
                       "WordWallTrigger02Script" };

// the shapes table as the server's settings carry it (layer-render.py's
// rendering of papyrus-shapes.tsv): the wall's word script and its listener,
// with their put-backs, beside the pillar's row, which has none
const char* kShapes = R"([
  {"shape": "pillar", "properties": ["initialState", "solveState"],
   "states": ["busy", "position01", "position02", "position03"]},
  {"shape": "wordwall",
   "properties": ["myWord01", "wordWall01", "lookTargetWord01"],
   "states": ["done"],
   "putBack": {"from": "done", "to": "",
               "vars": [{"name": "::wordLearned_var", "bool": false},
                        {"name": "iInTrigger", "int": 1}]}},
  {"shape": "wordwall-listener", "properties": [],
   "states": ["listening", "done"],
   "putBack": {"from": "done", "to": "listening", "vars": []}}
])";

uint64_t NowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

MpObjectReference& Trigger(PartOne& p, const Wall& wall)
{
  return p.worldState.GetFormAt<MpObjectReference>(wall.trigger);
}

void Loaded(PartOne& p, Networking::UserId user, uint32_t cell)
{
  RawMessageData raw;
  raw.userId = user;
  CellLoadedMessage msg;
  msg.cell = cell;
  msg.loaded = true;
  p.GetActionListener().OnCellLoaded(raw, msg);
}

// the host (user 0) and the guest (user 1) at the wall's trigger, the host
// hosting its cell, the shapes table set
void Enter(PartOne& p, const Wall& wall)
{
  p.SetScriptShapesSettings(kShapes);
  const NiPoint3 at = Trigger(p, wall).GetPos();
  DoConnect(p, 0);
  p.CreateActor(kHostActor, at, 0, wall.cell);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  p.CreateActor(kGuestActor, at, 0, wall.cell);
  p.SetUserActor(1, kGuestActor);
  const auto past = NowMs() + skymp::rules::host_grace_ms() + 2'000;
  p.TickCellHosts(past);
  Loaded(p, 0, wall.cell);
  p.TickCellHosts(past);
  Loaded(p, 1, wall.cell);
  REQUIRE(p.GetCellHost(wall.cell).hosted);
  REQUIRE(p.GetCellHost(wall.cell).player == kHostActor);
  p.Messages().clear();
}

void Leave(PartOne& p, const Wall& wall)
{
  auto& trigger = Trigger(p, wall);
  trigger.SetScriptState(std::nullopt);
  trigger.SetRefState(false, false, trigger.GetRefStateSeq().value_or(0));
  DoDisconnect(p, 0);
  DoDisconnect(p, 1);
  p.DestroyActor(kHostActor);
  p.DestroyActor(kGuestActor);
}

// the trigger's record as its owner reports it: the word script and the
// listener in their states
void Record(PartOne& p, const Wall& wall, const char* wordScriptState,
            const char* listenerState)
{
  ScriptStateRecord record;
  record.epoch = 1;
  record.sender = kHostActor;
  for (const auto& [type, state] :
       { std::pair{ wall.wordScript, wordScriptState },
         std::pair{ wall.listener, listenerState } }) {
    ScriptStateObject script;
    script.type = type;
    script.state = state;
    script.flags = 0x0b;
    record.scripts.push_back(script);
  }
  Trigger(p, wall).SetScriptState(record);
}

// the wall's own switch-off of its trigger as the record holds it
void Fired(PartOne& p, const Wall& wall)
{
  auto& trigger = Trigger(p, wall);
  trigger.SetRefState(true, false, trigger.GetRefStateSeq().value_or(0) + 1);
}

// the guest's game reports its own player's entry into the trigger (1) or
// its leave (2), the trap path's entry (activationService's)
void GuestMoves(PartOne& p, const Wall& wall, uint32_t entry)
{
  ActivateMessage msg;
  msg.data.caster = 0x14;
  msg.data.target = wall.trigger;
  msg.data.isSecondActivation = false;
  msg.data.entry = entry;
  RawMessageData raw;
  raw.userId = 1;
  p.GetActionListener().OnActivate(raw, msg);
}

void GuestEnters(PartOne& p, const Wall& wall)
{
  GuestMoves(p, wall, 1);
}

void GuestLeaves(PartOne& p, const Wall& wall)
{
  GuestMoves(p, wall, 2);
}

// the owner reports the wall's own Disable of its trigger, as its game's
// script channel reports the listener's call (a DLC listener's, from its
// leave once the word is learned)
void OwnerDisables(PartOne& p, const Wall& wall)
{
  ScriptCallMessage msg;
  msg.epoch = p.GetCellHost(wall.cell).epoch;
  msg.selfId = wall.trigger;
  msg.cls = "ObjectReference";
  msg.fn = "Disable";
  msg.args = { Arg(false) };
  msg.caller = wall.listener;
  msg.handler = "OnTriggerLeave";
  msg.latent = true;
  RawMessageData raw;
  raw.userId = 0;
  p.GetActionListener().OnScriptCall(raw, msg);
}

// the owner's game reports the trigger's script record: the word script and
// the listener in their states (the read its Disable made due)
void OwnerRecords(PartOne& p, const Wall& wall, const char* wordScriptState,
                  const char* listenerState, uint32_t fnv)
{
  ScriptStateMessage msg;
  msg.epoch = p.GetCellHost(wall.cell).epoch;
  msg.formId = wall.trigger;
  msg.fnv1a = fnv;
  for (const auto& [type, state] :
       { std::pair{ wall.wordScript, wordScriptState },
         std::pair{ wall.listener, listenerState } }) {
    ScriptStateObject script;
    script.type = type;
    script.state = state;
    script.flags = 0x0b;
    msg.scripts.push_back(script);
  }
  RawMessageData raw;
  raw.userId = 0;
  p.GetActionListener().OnScriptState(raw, msg);
}

void Knows(PartOne& p, uint32_t actor, uint32_t word)
{
  REQUIRE(p.worldState.GetFormAt<MpActor>(actor).RecordShoutEntry(
    MpActor::ShoutEntry::WordKnown,
    FormDesc::FromFormId(word, p.worldState.espmFiles)));
}

// the overrides of the trigger and the relayed entries into it and leaves
// of it sent to `user`, in order: "override", "enter <caster>" or
// "leave <caster>"
std::vector<std::string> SentAboutTheWall(PartOne& p, Networking::UserId user,
                                          const Wall& wall)
{
  p.Tick();
  std::vector<std::string> out;
  for (auto& m : p.Messages()) {
    if (m.userId != user) {
      continue;
    }
    if (m.j["t"] == kScriptStateOverride && m.j["refrId"] == wall.trigger) {
      out.push_back("override");
    } else if (m.j["t"] == static_cast<int>(MsgType::RelayedActivation) &&
               m.j["target"] == wall.trigger &&
               (m.j["entry"] == 1 || m.j["entry"] == 2)) {
      out.push_back(fmt::format("{} {:x}",
                                m.j["entry"] == 1 ? "enter" : "leave",
                                m.j["caster"].get<uint32_t>()));
    }
  }
  return out;
}

nlohmann::json OverrideTo(PartOne& p, Networking::UserId user)
{
  nlohmann::json override;
  for (auto& m : p.Messages()) {
    if (m.userId == user && m.j["t"] == kScriptStateOverride) {
      override = m.j;
    }
  }
  return override;
}

void RequireWordScriptPutBack(const nlohmann::json& script, const Wall& wall)
{
  REQUIRE(script["type"] == wall.wordScript);
  REQUIRE(script["state"] == "");
  REQUIRE(script["vars"].size() == 2);
  REQUIRE(script["vars"][0]["name"] == "::wordLearned_var");
  REQUIRE(script["vars"][0]["k"] == 5);
  REQUIRE(script["vars"][0]["b"] == false);
  REQUIRE(script["vars"][1]["name"] == "iInTrigger");
  REQUIRE(script["vars"][1]["k"] == 3);
  REQUIRE(script["vars"][1]["i"] == 1);
}
}

TEST_CASE("A fired wall's trigger stays on for a player who lacks any of its "
          "words and is off for one who knows them all, at the wall of every "
          "family; a reference whose scripts name no word is off for all",
          "[WallShape][espm]")
{
  PartOne& p = GetPartOne();
  uint32_t actorId = 0xff000fa0;
  for (const Wall* wall : { &kBleakFalls, &kDustmansCairn, &kDimhollowCrypt,
                            &kBloodskalBarrow, &kSanctuary }) {
    INFO(fmt::format("wall {:x}", wall->trigger));
    auto& trigger = Trigger(p, *wall);
    p.CreateActor(actorId, trigger.GetPos(), 0, wall->cell);
    auto& player = p.worldState.GetFormAt<MpActor>(actorId);
    Fired(p, *wall);
    REQUIRE_FALSE(p.DisabledFor(trigger, player));
    // every word but the last: the wall still teaches it
    for (size_t i = 0; i + 1 < wall->words.size(); ++i) {
      Knows(p, actorId, wall->words[i]);
    }
    REQUIRE_FALSE(p.DisabledFor(trigger, player));
    Knows(p, actorId, wall->words.back());
    REQUIRE(p.DisabledFor(trigger, player));
    trigger.SetRefState(false, false, trigger.GetRefStateSeq().value_or(0));
    p.DestroyActor(actorId);
    ++actorId;
  }
  // Bleak Falls Temple's bandit chest, which no script names a word on
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(0x371e9);
  p.CreateActor(actorId, chest.GetPos(), 0, 0x371de);
  chest.SetRefState(true, false, chest.GetRefStateSeq().value_or(0) + 1);
  REQUIRE(p.DisabledFor(chest, p.worldState.GetFormAt<MpActor>(actorId)));
  chest.SetRefState(false, false, chest.GetRefStateSeq().value_or(0));
  p.DestroyActor(actorId);
}

TEST_CASE("A guest's entry into Dimhollow Crypt's fired wall, a word of it "
          "lacking, puts the wall's word script back on the owner's copy by "
          "the shapes table ahead of the entry's relay, and leaves its "
          "still-listening listener alone",
          "[WallShape][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p, kDimhollowCrypt);
  // the word script done, the listener as the record last read it before
  // its leave (which goes to "done" and switches the trigger off): a script
  // standing where no put-back leaves is left alone
  Record(p, kDimhollowCrypt, "done", "listening");
  // not fired yet: the engine's own run plays the wall, nothing is put back
  GuestEnters(p, kDimhollowCrypt);
  REQUIRE(SentAboutTheWall(p, 0, kDimhollowCrypt) ==
          std::vector<std::string>{ "enter ff000f92" });
  GuestLeaves(p, kDimhollowCrypt);
  p.Messages().clear();
  Fired(p, kDimhollowCrypt);
  GuestEnters(p, kDimhollowCrypt);
  REQUIRE(SentAboutTheWall(p, 0, kDimhollowCrypt) ==
          std::vector<std::string>{ "override", "leave ff000f92",
                                    "enter ff000f92" });
  const auto override = OverrideTo(p, 0);
  REQUIRE(override["scripts"].size() == 1);
  RequireWordScriptPutBack(override["scripts"][0], kDimhollowCrypt);
  // a guest who knows every word of it gets the entry alone
  GuestLeaves(p, kDimhollowCrypt);
  p.Messages().clear();
  for (uint32_t word : kDimhollowCrypt.words) {
    Knows(p, kGuestActor, word);
  }
  GuestEnters(p, kDimhollowCrypt);
  REQUIRE(SentAboutTheWall(p, 0, kDimhollowCrypt) ==
          std::vector<std::string>{ "enter ff000f92" });
  Leave(p, kDimhollowCrypt);
}

TEST_CASE("A guest's entry into the Sanctuary's fired wall puts back its "
          "subclass word script and its vanilla listener, each by its row of "
          "the shapes table",
          "[WallShape][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p, kSanctuary);
  Record(p, kSanctuary, "done", "done");
  Fired(p, kSanctuary);
  GuestEnters(p, kSanctuary);
  REQUIRE(SentAboutTheWall(p, 0, kSanctuary) ==
          std::vector<std::string>{ "override", "leave ff000f92",
                                    "enter ff000f92" });
  const auto override = OverrideTo(p, 0);
  REQUIRE(override["scripts"].size() == 2);
  RequireWordScriptPutBack(override["scripts"][0], kSanctuary);
  REQUIRE(override["scripts"][1]["type"] == "WordWallTrigger02Script");
  REQUIRE(override["scripts"][1]["state"] == "listening");
  REQUIRE(override["scripts"][1]["vars"].empty());
  Leave(p, kSanctuary);
}

TEST_CASE("The wall's own Disable puts the owner's copy back when the owner's "
          "player lacks a word of it, raising its walk-up only from inside "
          "the trigger, and leaves it when that player knows them all",
          "[WallShape][espm]")
{
  PartOne& p = GetPartOne();
  // the host inside Bloodskal Barrow's trigger; its Disable comes first and
  // its record of the fired scripts after it
  Enter(p, kBloodskalBarrow);
  OwnerDisables(p, kBloodskalBarrow);
  REQUIRE(SentAboutTheWall(p, 0, kBloodskalBarrow).empty());
  OwnerRecords(p, kBloodskalBarrow, "done", "done", 1);
  REQUIRE(SentAboutTheWall(p, 0, kBloodskalBarrow) ==
          std::vector<std::string>{ "override", "leave ff000f91",
                                    "enter ff000f91" });
  RequireWordScriptPutBack(OverrideTo(p, 0)["scripts"][0], kBloodskalBarrow);
  // the DLC listener's leave went to "done": back to listening
  REQUIRE(OverrideTo(p, 0)["scripts"].size() == 2);
  REQUIRE(OverrideTo(p, 0)["scripts"][1]["state"] == "listening");
  // outside the trigger: put back, its own walk-in raises the entry
  auto& trigger = Trigger(p, kBloodskalBarrow);
  trigger.SetRefState(false, false, trigger.GetRefStateSeq().value_or(0));
  p.worldState.GetFormAt<MpActor>(kHostActor)
    .SetPos(trigger.GetPos() + NiPoint3{ 20'000.f, 0.f, 0.f });
  p.Messages().clear();
  OwnerDisables(p, kBloodskalBarrow);
  OwnerRecords(p, kBloodskalBarrow, "done", "done", 2);
  REQUIRE(SentAboutTheWall(p, 0, kBloodskalBarrow) ==
          std::vector<std::string>{ "override", "leave ff000f91" });
  // the owner's player knows every word: nothing put back for it; the guest
  // inside the trigger, who lacks them, has the wall put back in its place
  trigger.SetRefState(false, false, trigger.GetRefStateSeq().value_or(0));
  for (uint32_t word : kBloodskalBarrow.words) {
    Knows(p, kHostActor, word);
  }
  p.Messages().clear();
  OwnerDisables(p, kBloodskalBarrow);
  OwnerRecords(p, kBloodskalBarrow, "done", "done", 3);
  REQUIRE(SentAboutTheWall(p, 0, kBloodskalBarrow) ==
          std::vector<std::string>{ "override", "leave ff000f92",
                                    "enter ff000f92" });
  // no player inside who lacks a word: nothing put back for anyone
  trigger.SetRefState(false, false, trigger.GetRefStateSeq().value_or(0));
  for (uint32_t word : kBloodskalBarrow.words) {
    Knows(p, kGuestActor, word);
  }
  p.Messages().clear();
  OwnerDisables(p, kBloodskalBarrow);
  OwnerRecords(p, kBloodskalBarrow, "done", "done", 4);
  REQUIRE(SentAboutTheWall(p, 0, kBloodskalBarrow).empty());
  Leave(p, kBloodskalBarrow);
}

TEST_CASE(
  "A later learner at a wall an earlier learner fired has its walk-out "
  "raised on the owner's copy after the put-back and ahead of its "
  "walk-up, so the scripts' own leave turns back on what the earlier "
  "walk-up turned off, at the wall of every family, a guest's walk-up "
  "and the owner's own player's",
  "[WallShape][espm]")
{
  PartOne& p = GetPartOne();
  for (const Wall* wall : { &kBleakFalls, &kDustmansCairn, &kDimhollowCrypt,
                            &kBloodskalBarrow, &kSanctuary }) {
    INFO(fmt::format("wall {:x}", wall->trigger));
    // the host learned first and the wall fired: the guest walks up
    Enter(p, *wall);
    Record(p, *wall, "done", "done");
    Fired(p, *wall);
    GuestEnters(p, *wall);
    REQUIRE(SentAboutTheWall(p, 0, *wall) ==
            std::vector<std::string>{ "override", "leave ff000f92",
                                      "enter ff000f92" });
    REQUIRE(SentAboutTheWall(p, 1, *wall).empty());
    Leave(p, *wall);
    // the guest learned first on the host's copy: the wall's own Disable and
    // the record after it, and the host's own player inside lacks a word
    Enter(p, *wall);
    OwnerDisables(p, *wall);
    OwnerRecords(p, *wall, "done", "done", 1);
    REQUIRE(SentAboutTheWall(p, 0, *wall) ==
            std::vector<std::string>{ "override", "leave ff000f91",
                                      "enter ff000f91" });
    Leave(p, *wall);
  }
}
