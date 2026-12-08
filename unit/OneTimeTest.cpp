#include "ActionListener.h"
#include "Messages.h"
#include "SpSnippet.h"
#include "TestUtils.hpp"
#include "wire_bridge_cxx/rules.h"
#include <catch2/catch_all.hpp>
#include <chrono>
#include <optional>
#include <simdjson.h>
#include <string>
#include <variant>
#include <vector>

PartOne& GetPartOne();

// ADR-097 decision 2: a world object's one-time work is the player's whose
// visit taught that player something it keeps. The object's owner (its
// cell's host) runs the object's scripts for every player; its record at the
// end of a teaching visit names the visit's player (madeFor) and carries the
// values the fields the visit changed held at its walk-up (pre). The server
// keeps, beside the object's record, the fields' values before the first
// marked visit, their values as the latest marked record left them and the
// players done, serves the three with the record, and gives the object's own
// on and off to each player by that player's place in them. Bleak Falls
// Sanctum 0x371dd and its word wall's trigger 0x709d2 (WordWallTest.cpp's
// reads): the host (user 0) hosts the sanctum, the guest (user 1) learns.
namespace {
using Arg = std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>;
// the server's player actors, from its first server-made form id (the top
// byte 0xff) up
constexpr uint32_t kServerForms = 0xffu << 24;
constexpr uint32_t kHostActor = kServerForms + 0xf7a;
constexpr uint32_t kGuestActor = kServerForms + 0xf7b;
constexpr uint32_t kLateActor = kServerForms + 0xf7c;
constexpr uint32_t kSanctum = 0x371dd;
constexpr uint32_t kTrigger = 0x709d2;
// the trigger's sphere, about 1,860 units off the word's mark
const NiPoint3 kFarInTheSphere{ -7601.f, -1654.f, 674.f };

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

// the host and the guest in the sanctum, the host hosting it, each
// subscribed to the trigger
void Enter(PartOne& p)
{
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
  REQUIRE(p.GetCellHost(kSanctum).player == kHostActor);
  for (uint32_t id : { kHostActor, kGuestActor }) {
    p.worldState.GetFormAt<MpActor>(id).ForceSubscriptionsUpdate();
  }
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

// the guest's game reports its own player's walk-up (1) or walk-out (2),
// relayed to the host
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

// the owner's Disable of the trigger, the listener's "done" state's own
// call at the walk-out, as the host's script channel reports it
void WallDisables(PartOne& p)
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
  raw.userId = 0;
  p.GetActionListener().OnScriptCall(raw, msg);
}

ScriptStateVar Flag(bool b)
{
  ScriptStateVar v;
  v.k = 5;
  v.b = b;
  return v;
}

// the wall as a visit leaves it: the word script in "done" with its learned
// flag (its first variable here) set, the listener in "done"
std::vector<ScriptStateObject> DoneWall()
{
  ScriptStateObject word;
  word.type = "WordWallTriggerScript";
  word.state = "done";
  word.flags = 0x0b;
  word.vars = { Flag(true) };
  ScriptStateObject listener;
  listener.type = "WordWallTriggerBleakFallsScript";
  listener.state = "done";
  listener.flags = 0x0b;
  return { word, listener };
}

// the visit's pre-image: the word script back in its empty state with the
// flag clear, the listener listening, the trigger on
ScriptStateImage WallPre()
{
  ScriptStateImage pre;
  ScriptStateImageScript word;
  word.type = "WordWallTriggerScript";
  word.state = "";
  ScriptStateImageVar flag;
  flag.at = 0;
  flag.v = Flag(false);
  word.vars = { flag };
  ScriptStateImageScript listener;
  listener.type = "WordWallTriggerBleakFallsScript";
  listener.state = "listening";
  pre.scripts = { word, listener };
  pre.disabled = false;
  return pre;
}

// the host's record of the trigger at a visit's end, naming `madeFor` with
// the visit's pre-image, or the world's record with neither
void HostRecords(PartOne& p, std::optional<uint32_t> madeFor)
{
  ScriptStateMessage msg;
  msg.epoch = p.GetCellHost(kSanctum).epoch;
  msg.formId = kTrigger;
  msg.fnv1a = 0x5eed;
  msg.scripts = DoneWall();
  if (madeFor) {
    msg.madeFor = *madeFor;
    msg.pre = WallPre();
  }
  RawMessageData raw;
  raw.userId = 0;
  p.GetActionListener().OnScriptState(raw, msg);
}

// a guest's whole teaching visit at the wall: its walk-up and walk-out
// relayed to the host, the listener's own switch-off at the walk-out, and
// the host's record of the visit's end naming the guest
void GuestLearns(PartOne& p)
{
  GuestMoves(p, 1);
  GuestMoves(p, 2);
  WallDisables(p);
  HostRecords(p, kGuestActor);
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
}

TEST_CASE("A guest's teaching visit at the Sanctum's wall, closed by its "
          "owner's record naming the guest, keeps the visit's pre-image and "
          "the guest done, and the next serve carries both images and the "
          "guest",
          "[OneTime][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  GuestLearns(p);
  auto& trigger = p.worldState.GetFormAt<MpObjectReference>(kTrigger);
  const auto& record = trigger.GetScriptState();
  REQUIRE(record.has_value());
  REQUIRE(record->oneTime.has_value());
  REQUIRE(record->oneTime->doneFor == std::vector<uint32_t>{ kGuestActor });
  // the pre-image as the visit's walk-up held it
  REQUIRE(record->oneTime->pre == WallPre());
  // the same fields as the visit's end left them: the word script done with
  // its flag set, the listener done, the trigger off
  const auto& made = record->oneTime->made;
  REQUIRE(made.scripts.size() == 2);
  REQUIRE(made.scripts[0].type == "WordWallTriggerScript");
  REQUIRE(made.scripts[0].state == std::optional<std::string>("done"));
  REQUIRE(made.scripts[0].vars.size() == 1);
  REQUIRE(made.scripts[0].vars[0].at == 0);
  REQUIRE(made.scripts[0].vars[0].v == Flag(true));
  REQUIRE(made.scripts[1].type == "WordWallTriggerBleakFallsScript");
  REQUIRE(made.scripts[1].state == std::optional<std::string>("done"));
  REQUIRE(made.disabled == std::optional<bool>(true));
  // the serve a new owner gets carries the record's images and the guest
  ScriptStateApplyMessage apply;
  REQUIRE(trigger.BuildScriptStateApply(apply));
  REQUIRE(apply.pre == std::optional<ScriptStateImage>(WallPre()));
  REQUIRE(apply.made == std::optional<ScriptStateImage>(made));
  REQUIRE(apply.doneFor ==
          std::optional<std::vector<uint32_t>>({ kGuestActor }));
  Leave(p);
}

TEST_CASE("After a guest's teaching visit the wall's own switch-off reaches "
          "the guest alone: the owner's own player, outside the visit, is "
          "served the trigger on with its copy turned back on, a late "
          "player is served it on, and the guest walking back finds it off",
          "[OneTime][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  GuestLearns(p);
  auto& trigger = p.worldState.GetFormAt<MpObjectReference>(kTrigger);
  REQUIRE(trigger.IsDisabled());
  auto& host = p.worldState.GetFormAt<MpActor>(kHostActor);
  auto& guest = p.worldState.GetFormAt<MpActor>(kGuestActor);
  REQUIRE_FALSE(p.DisabledFor(trigger, host));
  REQUIRE(p.DisabledFor(trigger, guest));
  // the owner's engine ran the Disable on its own copy: turned back on there
  // at the visit's record, so its own player's walk-up reaches the wall
  REQUIRE(TurnedBackOn(p, 0) == 1);
  // the guest's copy stays off, its last word disabled
  REQUIRE_FALSE(TriggerWordsTo(p, 1).empty());
  REQUIRE(TriggerWordsTo(p, 1).back());
  // a late player beside the wall is served it on
  p.Messages().clear();
  DoConnect(p, 2);
  p.CreateActor(kLateActor, kFarInTheSphere, 0, kSanctum);
  p.SetUserActor(2, kLateActor);
  REQUIRE(TriggerWordsTo(p, 2) == std::vector<bool>{ false });
  DoDisconnect(p, 2);
  p.DestroyActor(kLateActor);
  // the wall's Disable again at a later walk-out reaches the guest as off
  // and the owner, still outside, has its copy turned back on again
  p.Messages().clear();
  WallDisables(p);
  REQUIRE(TriggerWordsTo(p, 1) == std::vector<bool>{ true });
  REQUIRE(TurnedBackOn(p, 0) == 1);
  Leave(p);
}

TEST_CASE("A script record's one-time record survives the save and the "
          "load whole, and a record saved before it loads with none",
          "[OneTime]")
{
  ScriptStateRecord record;
  record.epoch = 2;
  record.fnv1a = 0x5eed;
  record.sender = kHostActor;
  record.seq = 4;
  record.scripts = DoneWall();
  ScriptOneTime oneTime;
  oneTime.pre = WallPre();
  oneTime.made = WallPre();
  oneTime.made.scripts[0].state = "done";
  oneTime.made.scripts[0].vars[0].v = Flag(true);
  oneTime.made.scripts[1].state = "done";
  oneTime.made.disabled = true;
  oneTime.doneFor = { kGuestActor, kHostActor };
  record.oneTime = oneTime;

  MpChangeForm changeForm;
  changeForm.recType = MpChangeForm::REFR;
  changeForm.scriptState = record;
  const nlohmann::json saved = MpChangeForm::ToJson(changeForm);
  REQUIRE(saved["scriptState"].contains("oneTime"));
  REQUIRE(saved["scriptState"]["oneTime"]["doneFor"] ==
          nlohmann::json::array({ kGuestActor, kHostActor }));
  simdjson::dom::parser parser;
  const std::string dump = saved.dump();
  auto element = parser.parse(dump).value();
  const auto loaded = MpChangeForm::JsonToChangeForm(element);
  REQUIRE(loaded.scriptState.has_value());
  REQUIRE(loaded.scriptState->oneTime ==
          std::optional<ScriptOneTime>(oneTime));
  REQUIRE(*loaded.scriptState == record);

  // a record saved before the field: no key, read as none
  nlohmann::json older = saved;
  older["scriptState"].erase("oneTime");
  const std::string olderDump = older.dump();
  auto olderElement = parser.parse(olderDump).value();
  const auto olderLoaded = MpChangeForm::JsonToChangeForm(olderElement);
  REQUIRE(olderLoaded.scriptState.has_value());
  REQUIRE_FALSE(olderLoaded.scriptState->oneTime.has_value());
  REQUIRE(olderLoaded.scriptState->scripts == record.scripts);
}

TEST_CASE("A record no teaching visit closed keeps no one-time record, and "
          "the trigger's switch-off then reaches every player as the "
          "world's",
          "[OneTime][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  GuestMoves(p, 1);
  GuestMoves(p, 2);
  WallDisables(p);
  HostRecords(p, std::nullopt);
  auto& trigger = p.worldState.GetFormAt<MpObjectReference>(kTrigger);
  REQUIRE(trigger.GetScriptState().has_value());
  REQUIRE_FALSE(trigger.GetScriptState()->oneTime.has_value());
  ScriptStateApplyMessage apply;
  REQUIRE(trigger.BuildScriptStateApply(apply));
  REQUIRE_FALSE(apply.pre.has_value());
  REQUIRE_FALSE(apply.doneFor.has_value());
  REQUIRE(p.DisabledFor(trigger, p.worldState.GetFormAt<MpActor>(kHostActor)));
  REQUIRE(
    p.DisabledFor(trigger, p.worldState.GetFormAt<MpActor>(kGuestActor)));
  REQUIRE(TriggerWordsTo(p, 1) == std::vector<bool>{ true });
  REQUIRE(TurnedBackOn(p, 0) == 0);
  Leave(p);
}

TEST_CASE("A record naming a guest whose act on the object the server never "
          "relayed to the owner is recorded as the world's, and one naming "
          "the owner's own player is taken",
          "[OneTime][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  auto& trigger = p.worldState.GetFormAt<MpObjectReference>(kTrigger);
  // no walk-up of the guest's reached the host through the server
  WallDisables(p);
  HostRecords(p, kGuestActor);
  REQUIRE(trigger.GetScriptState().has_value());
  REQUIRE_FALSE(trigger.GetScriptState()->oneTime.has_value());
  REQUIRE(TurnedBackOn(p, 0) == 0);
  // the host's own player learned at its own copy
  HostRecords(p, kHostActor);
  REQUIRE(trigger.GetScriptState()->oneTime.has_value());
  REQUIRE(trigger.GetScriptState()->oneTime->doneFor ==
          std::vector<uint32_t>{ kHostActor });
  // the guest outside it is served the trigger on
  REQUIRE_FALSE(
    p.DisabledFor(trigger, p.worldState.GetFormAt<MpActor>(kGuestActor)));
  Leave(p);
}

TEST_CASE("A second learner's visit keeps the first visit's pre-image and "
          "joins the players done, each once",
          "[OneTime][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  GuestLearns(p);
  // the host's own visit after the guest's, from the pre-image the apply set
  HostRecords(p, kHostActor);
  // the guest learns again (a record repeated) and stays named once
  GuestLearns(p);
  auto& trigger = p.worldState.GetFormAt<MpObjectReference>(kTrigger);
  const auto& oneTime = trigger.GetScriptState()->oneTime;
  REQUIRE(oneTime.has_value());
  REQUIRE(oneTime->pre == WallPre());
  REQUIRE(oneTime->doneFor ==
          std::vector<uint32_t>{ kGuestActor, kHostActor });
  REQUIRE(p.DisabledFor(trigger, p.worldState.GetFormAt<MpActor>(kHostActor)));
  Leave(p);
}
