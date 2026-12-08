#include "ActionListener.h"
#include "Messages.h"
#include "SpSnippet.h"
#include "TestUtils.hpp"
#include "wire_bridge_cxx/rules.h"
#include <catch2/catch_all.hpp>
#include <chrono>
#include <fmt/format.h>
#include <string>
#include <vector>

PartOne& GetPartOne();

// A word wall teaches each player once, and its world effects happen once
// (the rule a script variable the player's own record
// decides). WordWallTriggerScript's StartFX
// goes to its state "done" and sets WordLearned in the block that teaches,
// and WordWallTriggerBleakFallsScript's enter goes to "done" when WordLearned
// is set (the scripts' pex, Skyrim - Misc.bsa), so the
// trigger's scripts, which its cell's host runs, never play the wall again for
// a second player. A player who lacks the word and reports a wall whose record
// shows the wall's script in "done" gets that state put back on the owner's
// copy, by name (ScriptStateOverride, MsgType 89), then its walk-up raised
// there as a relayed entry (RelayedActivation's entry 1), once a player and
// wall. Bleak Falls Sanctum 0x371dd, its trigger 0x709d2 and the word WordFus
// 0x13e22 (WordWallTest.cpp's reads).
namespace {
constexpr uint32_t kHostActor = 0xff000f7a;
constexpr uint32_t kGuestActor = 0xff000f7b;
constexpr uint32_t kSanctum = 0x371dd;
constexpr uint32_t kTrigger = 0x709d2;
constexpr uint32_t kWord = 0x13e22;
// the override's MsgType (the wire's 97)
constexpr int kScriptStateOverride = 89;
// the trigger's sphere, about 1,860 units off the word's mark
const NiPoint3 kFarInTheSphere{ -7601.f, -1654.f, 674.f };
// about 100 units off the mark
const NiPoint3 kByTheWord{ -7800.f, 150.f, 600.f };

uint64_t NowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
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

// the shapes table as the server's settings carry it: the wall's word script
// and its listener, with their put-backs
const char* kShapes = R"([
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

// the host (user 0) and the guest (user 1) in the sanctum, the host hosting it
void Enter(PartOne& p)
{
  p.SetScriptShapesSettings(kShapes);
  DoConnect(p, 0);
  p.CreateActor(kHostActor, kFarInTheSphere, 0, kSanctum);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  p.CreateActor(kGuestActor, kFarInTheSphere, 0, kSanctum);
  p.SetUserActor(1, kGuestActor);
  const auto past = NowMs() + skymp::rules::host_grace_ms() + 2'000;
  p.TickCellHosts(past);
  Loaded(p, 0, kSanctum);
  p.TickCellHosts(past);
  Loaded(p, 1, kSanctum);
  REQUIRE(p.GetCellHost(kSanctum).hosted);
  REQUIRE(p.GetCellHost(kSanctum).player == kHostActor);
  p.Messages().clear();
}

void Leave(PartOne& p)
{
  auto& trigger = p.worldState.GetFormAt<MpObjectReference>(kTrigger);
  trigger.SetScriptState(std::nullopt);
  trigger.SetRefState(false, false, trigger.GetRefStateSeq().value_or(0));
  DoDisconnect(p, 0);
  DoDisconnect(p, 1);
  p.DestroyActor(kHostActor);
  p.DestroyActor(kGuestActor);
}

// the trigger's record as its owner reports it, its two scripts in `state`
void RecordWall(PartOne& p, const char* state)
{
  ScriptStateRecord record;
  record.epoch = 1;
  record.sender = kHostActor;
  for (const char* type :
       { "WordWallTriggerScript", "WordWallTriggerBleakFallsScript" }) {
    ScriptStateObject script;
    script.type = type;
    script.state = state;
    script.flags = 0x0b;
    record.scripts.push_back(script);
  }
  p.worldState.GetFormAt<MpObjectReference>(kTrigger).SetScriptState(record);
}

// the wall fired for someone: its scripts done in the record and its trigger
// switched off by its own Disable
void FiredWall(PartOne& p)
{
  RecordWall(p, "done");
  auto& trigger = p.worldState.GetFormAt<MpObjectReference>(kTrigger);
  trigger.SetRefState(true, false, trigger.GetRefStateSeq().value_or(0) + 1);
}

// the guest's game reports its own player's entry into the trigger (1) or
// its leave (2), the trap path's entry
void GuestMoves(PartOne& p, uint32_t entry)
{
  ActivateMessage msg;
  msg.data.caster = 0x14;
  msg.data.target = kTrigger;
  msg.data.isSecondActivation = false;
  msg.data.entry = entry;
  RawMessageData raw;
  raw.userId = 1;
  p.GetActionListener().OnActivate(raw, msg);
}

void GuestEnters(PartOne& p)
{
  GuestMoves(p, 1);
}

void GuestLeaves(PartOne& p)
{
  GuestMoves(p, 2);
}

// the host's game reports the trigger's script record, its scripts done
void HostRecordsFired(PartOne& p)
{
  ScriptStateMessage msg;
  msg.epoch = p.GetCellHost(kSanctum).epoch;
  msg.formId = kTrigger;
  msg.fnv1a = 0x5eed;
  for (const char* type :
       { "WordWallTriggerScript", "WordWallTriggerBleakFallsScript" }) {
    ScriptStateObject script;
    script.type = type;
    script.state = "done";
    script.flags = 0x0b;
    msg.scripts.push_back(script);
  }
  RawMessageData raw;
  raw.userId = 0;
  p.GetActionListener().OnScriptState(raw, msg);
}

// the overrides of the trigger and the relayed entries into it and leaves
// of it sent to `user`, in order: "override", "enter <caster>" or
// "leave <caster>"
std::vector<std::string> SentAboutTheWall(PartOne& p, Networking::UserId user)
{
  p.Tick();
  std::vector<std::string> out;
  for (auto& m : p.Messages()) {
    if (m.userId != user) {
      continue;
    }
    if (m.j["t"] == kScriptStateOverride && m.j["refrId"] == kTrigger) {
      out.push_back("override");
    } else if (m.j["t"] == static_cast<int>(MsgType::RelayedActivation) &&
               m.j["target"] == kTrigger &&
               (m.j["entry"] == 1 || m.j["entry"] == 2)) {
      out.push_back(fmt::format("{} {:x}",
                                m.j["entry"] == 1 ? "enter" : "leave",
                                m.j["caster"].get<uint32_t>()));
    }
  }
  return out;
}
}

TEST_CASE("A guest who lacks a word wall's word gets nothing while the wall "
          "has not fired, then, once it has, the wall's player-decided state "
          "put back on its owner's copy by name and its walk-up raised, once",
          "[WordWallOverride][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  // the wall's scripts still listening, or no record: the engine's own first
  // run plays the wall, its entry relayed and nothing put back
  RecordWall(p, "Listening");
  GuestEnters(p);
  REQUIRE(SentAboutTheWall(p, 0) ==
          std::vector<std::string>{ "enter ff000f7b" });
  GuestLeaves(p);
  p.Messages().clear();
  p.worldState.GetFormAt<MpObjectReference>(kTrigger).SetScriptState(
    std::nullopt);
  GuestEnters(p);
  REQUIRE(SentAboutTheWall(p, 0) ==
          std::vector<std::string>{ "enter ff000f7b" });
  GuestLeaves(p);
  p.Messages().clear();
  // the wall fired for someone: put back, then the guest's entry relayed
  FiredWall(p);
  GuestEnters(p);
  REQUIRE(SentAboutTheWall(p, 0) ==
          std::vector<std::string>{ "override", "leave ff000f7b",
                                    "enter ff000f7b" });
  REQUIRE(SentAboutTheWall(p, 1).empty());
  // the override names each script's state to go back to and the wall's
  // learned flag, as the owner's game resolves them by name
  nlohmann::json override;
  for (auto& m : p.Messages()) {
    if (m.userId == 0 && m.j["t"] == kScriptStateOverride) {
      override = m.j;
    }
  }
  REQUIRE(override["scripts"].size() == 2);
  REQUIRE(override["scripts"][0]["type"] == "WordWallTriggerScript");
  REQUIRE(override["scripts"][0]["state"] == "");
  REQUIRE(override["scripts"][0]["vars"].size() == 2);
  REQUIRE(override["scripts"][0]["vars"][0]["name"] == "::wordLearned_var");
  REQUIRE(override["scripts"][0]["vars"][0]["k"] == 5);
  REQUIRE(override["scripts"][0]["vars"][0]["b"] == false);
  REQUIRE(override["scripts"][1]["type"] == "WordWallTriggerBleakFallsScript");
  REQUIRE(override["scripts"][1]["state"] == "listening");
  REQUIRE(override["scripts"][1]["vars"].empty());
  // the guest's next entry inside the same walk-in puts nothing back again,
  // and teaches nothing: the word is the wall script's, recorded from the
  // host's forward (WallWordTest)
  GuestLeaves(p);
  p.Messages().clear();
  auto& guest = p.worldState.GetFormAt<MpActor>(kGuestActor);
  guest.SetPos(kByTheWord);
  GuestEnters(p);
  REQUIRE_FALSE(guest.HasShoutEntry(MpActor::ShoutEntry::WordKnown, kWord));
  REQUIRE(SentAboutTheWall(p, 0) ==
          std::vector<std::string>{ "enter ff000f7b" });
  Leave(p);
}

TEST_CASE("A fired word wall put back for a later learner has its count of "
          "players inside set to one, which the walk-out raised after it "
          "takes to none, so the walk-up raised after that is the one the "
          "wall's loop counts",
          "[WordWallOverride][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  FiredWall(p);
  GuestEnters(p);
  p.Tick();
  nlohmann::json override;
  for (auto& m : p.Messages()) {
    if (m.userId == 0 && m.j["t"] == kScriptStateOverride) {
      override = m.j;
    }
  }
  REQUIRE(override["scripts"].size() == 2);
  REQUIRE(override["scripts"][0]["type"] == "WordWallTriggerScript");
  // WordWallTriggerScript's StartWordWall adds one to iInTrigger and only its
  // StopWordWall takes one away; a learner leaves through the listener's
  // "done" state, which calls neither, so a fired wall's count is one too
  // many and its update loop (while iInTrigger > 0) would outlive a later
  // learner's walk-out. The put-back's walk-out runs the listener's leave,
  // whose StopWordWall takes one away, so the count stands at one for it
  // and the walk-up's StartWordWall counts the later learner in from none
  nlohmann::json count;
  for (auto& v : override["scripts"][0]["vars"]) {
    if (v["name"] == "iInTrigger") {
      count = v;
    }
  }
  REQUIRE(count.is_object());
  REQUIRE(count["k"] == 3);
  REQUIRE(count["i"] == 1);
  Leave(p);
}

TEST_CASE("At a fired word wall a guest who knows the word gets nothing, and "
          "the host of the wall's cell who lacks it gets the wall put back on "
          "its own copy and its own walk-up raised",
          "[WordWallOverride][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  FiredWall(p);
  auto& guest = p.worldState.GetFormAt<MpActor>(kGuestActor);
  guest.RecordShoutEntry(MpActor::ShoutEntry::WordKnown,
                         FormDesc::FromFormId(kWord, p.worldState.espmFiles));
  GuestEnters(p);
  REQUIRE(SentAboutTheWall(p, 0) ==
          std::vector<std::string>{ "enter ff000f7b" });
  // the host's own walk-in is its engine's alone: its record after the
  // switch-off puts its copy back, its walk-up raised from inside
  p.Messages().clear();
  HostRecordsFired(p);
  REQUIRE(SentAboutTheWall(p, 0) ==
          std::vector<std::string>{ "override", "leave ff000f7a",
                                    "enter ff000f7a" });
  Leave(p);
}

// A fired wall's trigger on and off is each player's: the wall's own Disable
// of its trigger (WordWallTriggerBleakFallsScript's "done" state, from its
// onBeginState) reaches as disabled only the games whose players know the
// wall's word, the owner's copy is turned back on while its own player lacks
// it, a later player is served the trigger by its own record, and a repeat
// of the Disable still turns off the copy of a player who has learned since.
// A disabled trigger raises no entry for anyone (the engine's trigger pass
// skips a form with its disabled flag set), so one value for the world would
// leave every later learner without its walk-up.
namespace {
using Arg = std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>;
constexpr uint32_t kLateActor = 0xff000f7c;

// the owner's Disable of the trigger, as its game's script channel reports
// the wall's own call
void WallDisables(PartOne& p, Networking::UserId user)
{
  ScriptCallMessage msg;
  msg.epoch = p.GetCellHost(kSanctum).epoch;
  msg.selfId = kTrigger;
  msg.cls = "ObjectReference";
  msg.fn = "Disable";
  msg.args = { Arg(false) };
  msg.caller = "WordWallTriggerBleakFallsScript";
  msg.handler = "onBeginState";
  msg.latent = true;
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

// the trigger's ref state words sent to `user`, its disabled flags in order
std::vector<bool> TriggerWordsTo(PartOne& p, Networking::UserId user)
{
  std::vector<bool> out;
  for (auto& m : p.Messages()) {
    auto typed = dynamic_cast<DestructionStageMessage*>(m.message.get());
    if (m.userId == user && typed && typed->refr == kTrigger &&
        typed->disabled) {
      out.push_back(*typed->disabled);
    }
  }
  return out;
}

// the snippets that turn `user`'s copy of the trigger back on (a snippet's
// send is deferred to the next tick, its self the long form id)
size_t TurnedBackOn(PartOne& p, Networking::UserId user)
{
  p.Tick();
  size_t n = 0;
  for (auto& m : p.Messages()) {
    if (m.userId == user && m.j["t"] == static_cast<int>(MsgType::SpSnippet) &&
        m.j["class"] == "ObjectReference" &&
        m.j["function"] == "EnableNoWait" &&
        m.j["selfId"] == SpSnippet::MakeLongFormId(&p.worldState, kTrigger)) {
      ++n;
    }
  }
  return n;
}

void Knows(PartOne& p, uint32_t actor)
{
  p.worldState.GetFormAt<MpActor>(actor).RecordShoutEntry(
    MpActor::ShoutEntry::WordKnown,
    FormDesc::FromFormId(kWord, p.worldState.espmFiles));
}

void Subscribed(PartOne& p)
{
  for (uint32_t id : { kHostActor, kGuestActor }) {
    p.worldState.GetFormAt<MpActor>(id).ForceSubscriptionsUpdate();
  }
  p.Messages().clear();
}

void EnableTrigger(PartOne& p)
{
  auto& trigger = p.worldState.GetFormAt<MpObjectReference>(kTrigger);
  trigger.SetRefState(false, false, trigger.GetRefStateSeq().value_or(0));
}
}

TEST_CASE("The wall's own Disable of its fired trigger reaches as disabled "
          "only the games whose players know the word, and the owner's copy "
          "is turned back on while its own player lacks it",
          "[WordWallOverride][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  Subscribed(p);
  // the guest learned first and walked out: its leave ends the wall's play on
  // the host's copy, whose "done" state disables the trigger
  Knows(p, kGuestActor);
  WallDisables(p, 0);
  REQUIRE(p.worldState.GetFormAt<MpObjectReference>(kTrigger).IsDisabled());
  REQUIRE(TriggerWordsTo(p, 1) == std::vector<bool>{ true });
  // the host lacks the word: its own engine's copy is turned back on, so its
  // walk-in reaches the wall
  REQUIRE(TurnedBackOn(p, 0) == 1);
  EnableTrigger(p);
  Leave(p);
}

TEST_CASE("A later player who lacks a fired wall's word is served its "
          "trigger on, though the record holds it disabled",
          "[WordWallOverride][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  Subscribed(p);
  Knows(p, kHostActor);
  WallDisables(p, 0);
  REQUIRE(TurnedBackOn(p, 0) == 0);
  // the guest lacks it too: its copy stays on
  REQUIRE(TriggerWordsTo(p, 1) == std::vector<bool>{ false });
  // a late player beside the wall, its subscribe served the trigger's state
  p.Messages().clear();
  DoConnect(p, 2);
  p.CreateActor(kLateActor, kFarInTheSphere, 0, kSanctum);
  p.SetUserActor(2, kLateActor);
  REQUIRE(TriggerWordsTo(p, 2) == std::vector<bool>{ false });
  DoDisconnect(p, 2);
  p.DestroyActor(kLateActor);
  EnableTrigger(p);
  Leave(p);
}

TEST_CASE("The wall's Disable again after a second learner's walk-out turns "
          "off that learner's copy, though the record holds it disabled "
          "already, and leaves the owner who knows the word alone",
          "[WordWallOverride][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  Subscribed(p);
  Knows(p, kHostActor);
  WallDisables(p, 0);
  REQUIRE(TriggerWordsTo(p, 1) == std::vector<bool>{ false });
  // the guest learns at its own walk-up, then walks out: the wall's "done"
  // state disables the trigger again on the host's copy
  p.Messages().clear();
  Knows(p, kGuestActor);
  WallDisables(p, 0);
  REQUIRE(TriggerWordsTo(p, 1) == std::vector<bool>{ true });
  REQUIRE(TurnedBackOn(p, 0) == 0);
  EnableTrigger(p);
  Leave(p);
}

// The wall is put back once a player's walk-in, not once a session: a player
// who walks out of the trigger before it teaches has it put back again at
// its next walk-in, and a new host of the wall's cell hears it put back for
// a player who still stands inside lacking the word.
namespace {
// `user`'s own movement update at `pos` in the sanctum, the record put there
// first so the movement rules spend nothing on the step
void WalkTo(PartOne& p, Networking::UserId user, uint32_t actorId,
            const NiPoint3& pos)
{
  auto& actor = p.worldState.GetFormAt<MpActor>(actorId);
  actor.SetPos(pos);
  auto j = jMovement;
  j["idx"] = actor.GetIdx();
  j["data"]["worldOrCell"] = kSanctum;
  j["data"]["pos"] = nlohmann::json::array({ pos.x, pos.y, pos.z });
  DoMessage(p, user, j);
}

// in the sanctum, far outside the trigger's 2,065-unit sphere
const NiPoint3 kOutOfTheSphere{ -1600.f, -608.f, 540.f };
}

TEST_CASE("A player who walks out of a fired wall's trigger before it "
          "teaches has the wall put back again at its next walk-in",
          "[WordWallOverride][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  FiredWall(p);
  GuestEnters(p);
  REQUIRE(SentAboutTheWall(p, 0) ==
          std::vector<std::string>{ "override", "leave ff000f7b",
                                    "enter ff000f7b" });
  // out of the sphere, then back in: its next entry plays the wall again
  p.Messages().clear();
  WalkTo(p, 1, kGuestActor, kOutOfTheSphere);
  GuestLeaves(p);
  WalkTo(p, 1, kGuestActor, kFarInTheSphere);
  GuestEnters(p);
  // its own walk-out relayed, then the wall put back again behind the raised
  // walk-out, and its walk-up
  REQUIRE(SentAboutTheWall(p, 0) ==
          std::vector<std::string>{ "leave ff000f7b", "override",
                                    "leave ff000f7b", "enter ff000f7b" });
  Leave(p);
}

TEST_CASE("A new host of a fired wall's cell hears the wall put back for a "
          "player who lacks its word and stands inside its trigger",
          "[WordWallOverride][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  FiredWall(p);
  GuestEnters(p);
  REQUIRE(SentAboutTheWall(p, 0) ==
          std::vector<std::string>{ "override", "leave ff000f7b",
                                    "enter ff000f7b" });
  // the host leaves; the guest, inside the trigger, is granted the cell and
  // hears the wall put back on its own copy and its own walk-up raised there
  p.Messages().clear();
  DoDisconnect(p, 0);
  p.TickCellHosts(NowMs() + skymp::rules::host_grace_ms() + 4'000);
  REQUIRE(p.GetCellHost(kSanctum).hosted);
  REQUIRE(p.GetCellHost(kSanctum).player == kGuestActor);
  REQUIRE(SentAboutTheWall(p, 1) ==
          std::vector<std::string>{ "override", "leave ff000f7b",
                                    "enter ff000f7b" });
  EnableTrigger(p);
  p.worldState.GetFormAt<MpObjectReference>(kTrigger).SetScriptState(
    std::nullopt);
  DoDisconnect(p, 1);
  p.DestroyActor(kHostActor);
  p.DestroyActor(kGuestActor);
}

TEST_CASE("A guest inside a wall's trigger who lacks its word, whose walk-up "
          "the wall's own run spent going to done after another player's "
          "learn, has the wall put back on the owner's copy at the owner's "
          "record after the switch-off, its walk-out and walk-up raised",
          "[WordWallOverride][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  // the host learned the word on its own copy; the trigger is still on and
  // the record still shows the scripts as the last read had them
  p.worldState.GetFormAt<MpActor>(kHostActor)
    .RecordShoutEntry(MpActor::ShoutEntry::WordKnown,
                      FormDesc::FromFormId(kWord, p.worldState.espmFiles));
  RecordWall(p, "Listening");
  // the guest walks up: the wall has not fired, its walk-up relayed as it is,
  // and the listener spends it reading the host's learn
  GuestEnters(p);
  REQUIRE(SentAboutTheWall(p, 0) ==
          std::vector<std::string>{ "enter ff000f7b" });
  p.Messages().clear();
  // the listener goes to done and switches its trigger off; the owner's
  // record after the switch-off
  auto& trigger = p.worldState.GetFormAt<MpObjectReference>(kTrigger);
  trigger.SetRefState(true, false, trigger.GetRefStateSeq().value_or(0) + 1);
  HostRecordsFired(p);
  REQUIRE(SentAboutTheWall(p, 0) ==
          std::vector<std::string>{ "override", "leave ff000f7b",
                                    "enter ff000f7b" });
  REQUIRE(SentAboutTheWall(p, 1).empty());
  Leave(p);
}
