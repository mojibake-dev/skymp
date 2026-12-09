#include "ActionListener.h"
#include "Messages.h"
#include "TestUtils.hpp"
#include "libespm/Convert.h"
#include "libespm/REFR.h"
#include "script_classes/PapyrusObjectReference.h"
#include "wire_bridge_cxx/rules.h"
#include <algorithm>
#include <catch2/catch_all.hpp>
#include <chrono>
#include <fmt/format.h>
#include <limits>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>
#include <sstream>
#include <string>

PartOne& GetPartOne();

// ADR-068 (the one seam): the engine that owns a script's subject
// reports a tabled native the script ran (ScriptCall); the server judges it by
// the table's rule (wire-rules natives) and relays an accepted action at once
// to the subject's other listeners as SpSnippet with the subject's sequence.
// The stage is ObjectAnimationTest's: Bleak Falls Temple 0x371de, the
// portcullis 0x3b9f1 (an ACTI, NorPortcullisLarge01) at (4992, -1408, -768),
// both players beside it; and LockTest's bandit chest 0x371e9 (a CONT,
// TreasBanditChest) at (-3420, 732, 575) in the same temple. The hall door's
// FX (rung 2's merged-head review): Bleak Falls Sanctum 0x371dd's door FX
// 0x5256c, a REFR of RuinsPuzzleDoorFX 0x52172 (an MSTT) at (128, -320,
// -256), which HallofStoriesKeyholeScript's openDoor plays FXDoorOpen on
// (no override in Update.esm or the three DLCs); the
// temple's draugr 0x380b4, an ACHR the fresh world never loads (npcEnabled
// false; TrapRelayTest's). An exterior one (the hall door's FX):
// the forest motes 0xb15e6 by Riverwood, a REFR of
// FXMotesForest01 0xb15e4 (an MSTT) at (17697.3, -46985.8, -100.1) in
// Tamriel 0x3c (no override in Update.esm or the
// three DLCs), in the cell of the grid square there. Since physics rung 4
// (ADR-071) the loader holds every movable static, so
// both are held references; the placements by their record are two STATs
// the loader never attaches (their REFRs in Skyrim.esm; no override in
// Update.esm or the three DLCs): the Sanctum's room marker 0x23358 (STAT
// RoomMarker 0x1f) at (5152, -736, -512), and the rock 0x94b15 (STAT RockS03
// 0x1b0a9) at (17553.3, -46793.6, -181.3) in Tamriel, 240 units from the
// motes, in the same grid square.
namespace {
using Arg = std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>;

constexpr uint32_t kHostActor = 0xff000fe3;
constexpr uint32_t kGuestActor = 0xff000fe4;
constexpr uint32_t kTemple = 0x371de;
constexpr uint32_t kPortcullis = 0x3b9f1;
constexpr uint32_t kBanditChest = 0x371e9;
const NiPoint3 kByThePortcullis{ 4992.f, -1508.f, -768.f };
const NiPoint3 kByTheChest{ -3420.f, 732.f, 575.f };
constexpr uint32_t kSanctum = 0x371dd;
constexpr uint32_t kDoorFx = 0x5256c;
constexpr uint32_t kDoorFxBase = 0x52172;
constexpr uint32_t kDraugrUnloaded = 0x380b4;
const NiPoint3 kByTheDoorFx{ 128.f, -220.f, -256.f };
constexpr uint32_t kTamriel = 0x3c;
constexpr uint32_t kForestMotes = 0xb15e6;
// the motes' DATA position rounded, in the record's grid square (4, -12)
const NiPoint3 kAtTheMotes{ 17697.f, -46986.f, -100.f };
constexpr uint32_t kRoomMarker = 0x23358;
constexpr uint32_t kRockByTheMotes = 0x94b15;
// the rock's DATA position rounded, in the same grid square
const NiPoint3 kAtTheRock{ 17553.f, -46794.f, -181.f };

uint64_t NowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

// `user`'s game reports `cell` loaded or unloaded (CellLoaded)
void Loaded(PartOne& p, Networking::UserId user, uint32_t cell, bool loaded)
{
  RawMessageData raw;
  raw.userId = user;
  CellLoadedMessage msg;
  msg.cell = cell;
  msg.loaded = loaded;
  p.GetActionListener().OnCellLoaded(raw, msg);
}

// `user` hosts `cell` (TrapRelayTest's shape)
void Host(PartOne& p, Networking::UserId user, uint32_t cell)
{
  const auto past = NowMs() + skymp::rules::host_grace_ms() + 2'000;
  p.TickCellHosts(past);
  Loaded(p, user, cell, true);
  p.TickCellHosts(past);
}

// the host (user 0) and the guest (user 1) at `where` in the temple, the host
// hosting it; returns the grant's epoch
uint32_t Enter(PartOne& p, const NiPoint3& where = kByThePortcullis)
{
  DoConnect(p, 0);
  p.CreateActor(kHostActor, where, 0, kTemple);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  p.CreateActor(kGuestActor, where, 0, kTemple);
  p.SetUserActor(1, kGuestActor);
  // the handler looks a subject up without a load: the references stand
  // loaded, as a hosted cell's do
  p.worldState.GetFormAt<MpObjectReference>(kPortcullis);
  p.worldState.GetFormAt<MpObjectReference>(kBanditChest);
  for (uint32_t id : { kHostActor, kGuestActor }) {
    auto& actor = p.worldState.GetFormAt<MpActor>(id);
    actor.SetPos(where);
    actor.ForceSubscriptionsUpdate();
  }
  Host(p, 0, kTemple);
  REQUIRE(p.GetCellHost(kTemple).hosted);
  REQUIRE(p.GetCellHost(kTemple).player == kHostActor);
  p.Messages().clear();
  return p.GetCellHost(kTemple).epoch;
}

// the host (user 0) and the guest (user 1) at `where` in `worldOrCell`, the
// host hosting `cell` (an interior itself, or the grid square's cell in a
// world) and the guest's game reporting it loaded; returns the grant's epoch
uint32_t EnterLoaded(PartOne& p, uint32_t worldOrCell, const NiPoint3& where,
                     uint32_t cell)
{
  DoConnect(p, 0);
  p.CreateActor(kHostActor, where, 0, worldOrCell);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  p.CreateActor(kGuestActor, where, 0, worldOrCell);
  p.SetUserActor(1, kGuestActor);
  for (uint32_t id : { kHostActor, kGuestActor }) {
    auto& actor = p.worldState.GetFormAt<MpActor>(id);
    actor.SetPos(where);
    actor.ForceSubscriptionsUpdate();
  }
  Host(p, 0, cell);
  Loaded(p, 1, cell, true);
  // the second loader takes nothing from the host
  REQUIRE(p.GetCellHost(cell).hosted);
  REQUIRE(p.GetCellHost(cell).player == kHostActor);
  const std::vector<uint32_t> bothGames{ kHostActor, kGuestActor };
  REQUIRE(p.GetCellLoaders(cell) == bothGames);
  p.Messages().clear();
  return p.GetCellHost(cell).epoch;
}

// the two by the door FX in the Sanctum
uint32_t EnterSanctum(PartOne& p)
{
  return EnterLoaded(p, kSanctum, kByTheDoorFx, kSanctum);
}

void Leave(PartOne& p)
{
  DoDisconnect(p, 0);
  DoDisconnect(p, 1);
  p.DestroyActor(kHostActor);
  p.DestroyActor(kGuestActor);
}

void Call(PartOne& p, Networking::UserId user, uint32_t epoch, uint32_t selfId,
          const char* cls, const char* fn, std::vector<Arg> args,
          const char* caller = "default2StateActivator",
          const char* handler = "onActivate")
{
  ScriptCallMessage msg;
  msg.epoch = epoch;
  msg.selfId = selfId;
  msg.cls = cls;
  msg.fn = fn;
  msg.args = std::move(args);
  msg.caller = caller;
  msg.handler = handler;
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

// the default logger's lines at info and above while the guard lives
// (TrapRelayTest's shape), restored at its end
struct LogCapture
{
  std::shared_ptr<spdlog::logger> old = spdlog::default_logger();
  std::ostringstream oss;
  LogCapture()
  {
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(oss);
    auto logger = std::make_shared<spdlog::logger>("script-call-test", sink);
    logger->set_pattern("%v");
    logger->set_level(spdlog::level::info);
    spdlog::set_default_logger(logger);
  }
  ~LogCapture() { spdlog::set_default_logger(old); }
  size_t Count(const std::string& line) const
  {
    const std::string log = oss.str();
    size_t n = 0;
    for (size_t at = log.find(line); at != std::string::npos;
         at = log.find(line, at + line.size())) {
      ++n;
    }
    return n;
  }
};

Arg Text(const char* s)
{
  return Arg(std::string(s));
}

Arg FormArg(uint32_t formId, const char* type)
{
  SpSnippetObjectArgument object;
  object.formId = formId;
  object.type = type;
  return Arg(object);
}

// the snippets sent to `user`, as the fake send target recorded them (JSON)
std::vector<nlohmann::json> SnippetsTo(PartOne& p, Networking::UserId user)
{
  std::vector<nlohmann::json> out;
  for (auto& m : p.Messages()) {
    if (m.userId == user && m.j["t"] == static_cast<int>(MsgType::SpSnippet)) {
      out.push_back(m.j);
    }
  }
  return out;
}

std::optional<std::string> LastAnimation(PartOne& p, uint32_t refr)
{
  return p.worldState.GetFormAt<MpObjectReference>(refr)
    .GetChangeForm()
    .lastAnimation;
}

// HallofStoriesKeyholeScript.openDoor's first native: PlayAnimation of
// FXDoorOpen on the door FX (or on `selfId`: the server never reads which
// script made a call, nor its event), reported by `user` at `epoch`
void OpenDoorFx(PartOne& p, Networking::UserId user, uint32_t epoch,
                uint32_t selfId = kDoorFx)
{
  Call(p, user, epoch, selfId, "ObjectReference", "PlayAnimation",
       { Text("FXDoorOpen") }, "HallofStoriesKeyholeScript", "openDoor");
}

// the type of the base a game-file placement names, read from its record as
// the handler's PlacementOfRecord reads it: a by-record case's premise
std::string BaseTypeOfRecord(PartOne& p, uint32_t refr)
{
  const auto& browser = p.GetEspm().GetBrowser();
  const auto record = browser.LookupById(refr);
  const auto* placement = espm::Convert<espm::REFR>(record.rec);
  REQUIRE(placement);
  const auto data = placement->GetData(p.worldState.GetEspmCache());
  const auto base = browser.LookupById(record.ToGlobalId(data.baseId));
  REQUIRE(base.rec);
  return base.rec->GetType().ToString();
}

// whether the actor `actorId` listens to the held reference `refr`: the
// grid squares around its player keep it subscribed, whatever its game
// reports of the cell
bool Listens(PartOne& p, uint32_t refr, uint32_t actorId)
{
  const auto& listeners =
    p.worldState.GetFormAt<MpObjectReference>(refr).GetActorListeners();
  const MpActor* actor = &p.worldState.GetFormAt<MpActor>(actorId);
  return std::find(listeners.begin(), listeners.end(), actor) !=
    listeners.end();
}
}

TEST_CASE("The host's script call is relayed at once to the cell's other "
          "game with the subject's sequence",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p);
  Call(p, 0, epoch, kPortcullis, "ObjectReference", "PlayAnimation",
       { Text("Open") });
  // no tick: the relay never waits in the deferred queue (6.11 item 1)
  auto relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["class"] == "ObjectReference");
  REQUIRE(relayed[0]["function"] == "PlayAnimation");
  REQUIRE(relayed[0]["selfId"] == kPortcullis);
  REQUIRE(relayed[0]["arguments"] == nlohmann::json::array({ "Open" }));
  REQUIRE(relayed[0]["snippetIdx"] == std::numeric_limits<uint32_t>::max());
  REQUIRE(relayed[0]["seq"] == 1);
  // never back to the reporter
  REQUIRE(SnippetsTo(p, 0).empty());
  // the PlayAnimation pair keeps its event as the reference's lastAnimation
  REQUIRE(LastAnimation(p, kPortcullis) == std::optional<std::string>("Open"));

  // the next call on the same object takes the next sequence
  p.Messages().clear();
  Call(p, 0, epoch, kPortcullis, "ObjectReference", "PlayAnimation",
       { Text("Close") });
  relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["seq"] == 2);
  REQUIRE(relayed[0]["arguments"] == nlohmann::json::array({ "Close" }));
  REQUIRE(LastAnimation(p, kPortcullis) ==
          std::optional<std::string>("Close"));
  Leave(p);
}

TEST_CASE("PlayAnimationAndWait is relayed as its twin PlayAnimation",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p);
  Call(p, 0, epoch, kPortcullis, "ObjectReference", "PlayAnimationAndWait",
       { Text("Trigger02"), Text("Turned02") });
  const auto relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["class"] == "ObjectReference");
  REQUIRE(relayed[0]["function"] == "PlayAnimation");
  REQUIRE(relayed[0]["selfId"] == kPortcullis);
  // the twin's own argument, then the event the latent call's wait ends on,
  // for a receiver that waits for that end with its own engine
  REQUIRE(relayed[0]["arguments"] ==
          nlohmann::json::array({ "Trigger02", "Turned02" }));
  REQUIRE(relayed[0]["seq"] == 1);
  REQUIRE(LastAnimation(p, kPortcullis) ==
          std::optional<std::string>("Trigger02"));
  Leave(p);
}

TEST_CASE("A static Debug.SendAnimationEvent is relayed with no self, its "
          "target first, with the target's sequence",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p);
  // the call's selfId is its subject, the target, named again as the first
  // argument
  Call(p, 0, epoch, kPortcullis, "Debug", "SendAnimationEvent",
       { FormArg(kPortcullis, "ObjectReference"), Text("Open") });
  auto relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["class"] == "Debug");
  REQUIRE(relayed[0]["function"] == "SendAnimationEvent");
  REQUIRE(relayed[0]["selfId"] == 0);
  REQUIRE(relayed[0]["arguments"].size() == 2);
  REQUIRE(relayed[0]["arguments"][0]["formId"] == kPortcullis);
  REQUIRE(relayed[0]["arguments"][0]["type"] == "ObjectReference");
  REQUIRE(relayed[0]["arguments"][1] == "Open");
  REQUIRE(relayed[0]["seq"] == 1);
  REQUIRE(SnippetsTo(p, 0).empty());
  // the row keeps nothing
  REQUIRE(!LastAnimation(p, kPortcullis).has_value());

  // one sequence per object, whichever row moved it
  p.Messages().clear();
  Call(p, 0, epoch, kPortcullis, "ObjectReference", "PlayAnimation",
       { Text("Close") });
  relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["seq"] == 2);
  Leave(p);
}

TEST_CASE("A guest's script call, an untabled pair, a wrong argument, a stale "
          "epoch and an actor's call are refused and relayed to nobody",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p);
  // E_SCRIPTCALL_OWNER: the guest does not host the temple
  Call(p, 1, epoch, kPortcullis, "ObjectReference", "PlayAnimation",
       { Text("Open") });
  // E_SCRIPTCALL_OWNER: the host's report names an epoch the cell is not at
  Call(p, 0, epoch + 1, kPortcullis, "ObjectReference", "PlayAnimation",
       { Text("Open") });
  // E_SCRIPTCALL_ROW: a pair the table lacks, and a state row of the flip
  // with no record channel (Enable is rung 4's record row, its own case in
  // RefStateTest.cpp)
  Call(p, 0, epoch, kPortcullis, "Debug", "Notification", { Text("hi") });
  Call(p, 0, epoch, kPortcullis, "ObjectReference", "SetOpen", { Arg(false) });
  // E_SCRIPTCALL_ARGS: the row's count and kinds, a static call's selfId
  // other than its target
  Call(p, 0, epoch, kPortcullis, "ObjectReference", "PlayAnimation", {});
  Call(p, 0, epoch, kPortcullis, "ObjectReference", "PlayAnimation",
       { Arg(1.0) });
  Call(p, 0, epoch, 0, "Debug", "SendAnimationEvent",
       { FormArg(kPortcullis, "ObjectReference"), Text("Open") });
  // E_SCRIPTCALL_ROW: an actor's animation is the streams', the reporter's
  // own player (0x14) among them; E_SCRIPTCALL_ARGS: a figure the server
  // names
  Call(p, 0, epoch, 0x14, "ObjectReference", "PlayAnimation",
       { Text("Open") });
  Call(p, 0, epoch, kGuestActor, "ObjectReference", "PlayAnimation",
       { Text("Open") });
  REQUIRE(SnippetsTo(p, 0).empty());
  REQUIRE(SnippetsTo(p, 1).empty());
  REQUIRE(!LastAnimation(p, kPortcullis).has_value());

  // and no refusal took a sequence: the host's own call is the first
  Call(p, 0, epoch, kPortcullis, "ObjectReference", "PlayAnimation",
       { Text("Open") });
  const auto relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["seq"] == 1);
  Leave(p);
}

TEST_CASE("A container's script call is dropped quietly", "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  // both players beside the chest, so a relay would reach the guest
  const uint32_t epoch = Enter(p, kByTheChest);
  Call(p, 0, epoch, kBanditChest, "ObjectReference", "PlayAnimation",
       { Text("Open") });
  // its lid is isOpen's (Activate's path), as OnObjectAnimation drops it
  REQUIRE(SnippetsTo(p, 0).empty());
  REQUIRE(SnippetsTo(p, 1).empty());
  REQUIRE(!LastAnimation(p, kBanditChest).has_value());
  Leave(p);
}

// the forward ("forward, never drop"): a
// state call a guest's engine skipped because the host's game owns the
// subject (a dialogue fragment unlocking a door the host's game owns),
// forwarded to that owner to run
void Forward(PartOne& p, Networking::UserId user, uint32_t selfId,
             std::vector<Arg> args)
{
  ScriptCallMessage msg;
  msg.epoch = 0;
  msg.selfId = selfId;
  msg.cls = "ObjectReference";
  msg.fn = "Lock";
  msg.args = std::move(args);
  msg.caller = "TestTopicInfoFragment";
  msg.handler = "Fragment_0";
  msg.forward = true;
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

TEST_CASE("A host-run script's seat of the acting player at a mining "
          "furniture is run by the server as that player's own use: the "
          "player occupies it and its own game alone is told to sit",
          "[ScriptCall][espm]")
{
  constexpr uint32_t kMiningFurniture = 0x10d4bf;
  PartOne& p = GetPartOne();
  auto& furniture =
    p.worldState.GetFormAt<MpObjectReference>(kMiningFurniture);
  Enter(p, furniture.GetPos() + NiPoint3{ 60.f, 0.f, 0.f });
  const auto told = [&](Networking::UserId user) {
    size_t n = 0;
    for (auto& m : p.Messages()) {
      const auto* open = dynamic_cast<OpenContainerMessage*>(m.message.get());
      if (m.userId == user && open && open->target == kMiningFurniture) {
        ++n;
      }
    }
    return n;
  };
  // the host's game runs the furniture's script for the guest who pressed
  // the vein; its self.Activate(akActionRef, True) is skipped on the guest's
  // figure there and forwarded with the guest as the acting player
  ScriptCallMessage msg;
  msg.epoch = 0;
  msg.selfId = kMiningFurniture;
  msg.cls = "ObjectReference";
  msg.fn = "Activate";
  msg.args = { FormArg(kGuestActor, "Actor"), Arg(true) };
  msg.caller = "MineOreFurnitureScript";
  msg.handler = "OnActivate";
  msg.forward = true;
  msg.acting = kGuestActor;
  RawMessageData raw;
  raw.userId = 0;
  {
    LogCapture log;
    p.GetActionListener().OnScriptCall(raw, msg);
    REQUIRE(log.Count("E_SCRIPTCALL") == 0);
    REQUIRE(log.Count("run by the server as that player's own use") == 1);
  }
  REQUIRE(furniture.GetOccupant() ==
          &p.worldState.GetFormAt<MpActor>(kGuestActor));
  REQUIRE(told(1) == 1);
  REQUIRE(told(0) == 0);
  // no game is handed the native to run
  REQUIRE(SnippetsTo(p, 0).empty());
  REQUIRE(SnippetsTo(p, 1).empty());
  p.Messages().clear();

  // the same call with its script events is the owner's own, refused as any
  // call of its own object is, and seats nobody
  msg.args = { FormArg(kGuestActor, "Actor"), Arg(false) };
  {
    LogCapture log;
    p.GetActionListener().OnScriptCall(raw, msg);
    REQUIRE(log.Count("E_SCRIPTCALL_OWNER") == 1);
  }
  REQUIRE(told(1) == 0);
  Leave(p);
}

TEST_CASE("A registration for an animation event on the acting player is "
          "served to that player's own game, and the event that game then "
          "hears reaches the furniture's owner as OnAnimationEvent, from "
          "that player alone and for that event alone",
          "[ScriptCall][espm]")
{
  constexpr uint32_t kMiningFurniture = 0x10d4bf;
  PartOne& p = GetPartOne();
  auto& furniture =
    p.worldState.GetFormAt<MpObjectReference>(kMiningFurniture);
  Enter(p, furniture.GetPos() + NiPoint3{ 60.f, 0.f, 0.f });
  // a game's report of an event its own player's graph raised
  const auto hear = [&](Networking::UserId user, const char* event) {
    ObjectAnimationMessage msg;
    msg.refr = kMiningFurniture;
    msg.event = event;
    msg.heard = true;
    RawMessageData raw;
    raw.userId = user;
    p.GetActionListener().OnObjectAnimation(raw, msg);
  };
  // the script events and the plain animations sent to a user so far
  const auto events = [&](Networking::UserId user) {
    std::vector<RelayedActivationMessage> out;
    for (auto& m : p.Messages()) {
      const auto* relayed =
        dynamic_cast<RelayedActivationMessage*>(m.message.get());
      if (m.userId == user && relayed && relayed->event) {
        out.push_back(*relayed);
      }
    }
    return out;
  };
  const auto animations = [&] {
    size_t n = 0;
    for (auto& m : p.Messages()) {
      n += dynamic_cast<ObjectAnimationMessage*>(m.message.get()) ? 1 : 0;
    }
    return n;
  };

  // before the script registered anything, the event is nobody's to report
  {
    LogCapture log;
    hear(1, "AddToInventory");
    REQUIRE(log.Count("E_OBJANIM_NOT_REGISTERED") == 1);
  }
  REQUIRE(events(0).empty());

  // the furniture's script, run on the host for the guest, registers for
  // the event on Game.GetPlayer(), the guest; the host's platform forwards
  // it, and the guest's own game alone is told to register on its player
  ScriptCallMessage listen;
  listen.epoch = 0;
  listen.selfId = kMiningFurniture;
  listen.cls = "Form";
  listen.fn = "RegisterForAnimationEvent";
  listen.args = { FormArg(kGuestActor, "Actor"), Text("AddToInventory") };
  listen.caller = "MineOreFurnitureScript";
  listen.handler = "RegisterForEvents";
  listen.forward = true;
  listen.acting = kGuestActor;
  RawMessageData host;
  host.userId = 0;
  {
    LogCapture log;
    p.GetActionListener().OnScriptCall(host, listen);
    REQUIRE(log.Count("E_SCRIPTCALL") == 0);
  }
  const auto served = SnippetsTo(p, 1);
  REQUIRE(served.size() == 1);
  REQUIRE(served[0]["class"] == "Form");
  REQUIRE(served[0]["function"] == "RegisterForAnimationEvent");
  REQUIRE(served[0]["selfId"] == kMiningFurniture);
  REQUIRE(served[0]["arguments"][0]["formId"] == 0x14);
  REQUIRE(served[0]["arguments"][1] == "AddToInventory");
  REQUIRE(SnippetsTo(p, 0).empty());
  p.Messages().clear();

  // the guest mines and its game hears the event: the host alone gets it,
  // as OnAnimationEvent with the guest as its source; no copy plays it
  hear(1, "addtoinventory");
  const auto toHost = events(0);
  REQUIRE(toHost.size() == 1);
  REQUIRE(toHost[0].event ==
          std::optional<uint32_t>(RelayedActivationMessage::kEventAnimation));
  REQUIRE(toHost[0].target == kMiningFurniture);
  REQUIRE(toHost[0].caster == kGuestActor);
  REQUIRE(toHost[0].name == std::optional<std::string>("addtoinventory"));
  REQUIRE(events(1).empty());
  REQUIRE(animations() == 0);
  p.Messages().clear();

  // an event the script did not register for, and the same event from the
  // host's game, are refused
  {
    LogCapture log;
    hear(1, "IdleFurnitureExit");
    hear(0, "AddToInventory");
    REQUIRE(log.Count("E_OBJANIM_NOT_REGISTERED") == 2);
  }
  REQUIRE(events(0).empty());

  // the script unregisters: the guest's game is told, and the event is
  // nobody's again
  listen.fn = "UnregisterForAnimationEvent";
  p.GetActionListener().OnScriptCall(host, listen);
  REQUIRE(SnippetsTo(p, 1).size() == 1);
  p.Messages().clear();
  {
    LogCapture log;
    hear(1, "AddToInventory");
    REQUIRE(log.Count("E_OBJANIM_NOT_REGISTERED") == 1);
  }
  REQUIRE(events(0).empty());
  Leave(p);
}

TEST_CASE("A heard animation event counts in its reference's window: the "
          "ninth in a second is dropped",
          "[ScriptCall][espm]")
{
  constexpr uint32_t kMiningFurniture = 0x10d4bf;
  PartOne& p = GetPartOne();
  auto& furniture =
    p.worldState.GetFormAt<MpObjectReference>(kMiningFurniture);
  Enter(p, furniture.GetPos() + NiPoint3{ 60.f, 0.f, 0.f });
  ScriptCallMessage listen;
  listen.epoch = 0;
  listen.selfId = kMiningFurniture;
  listen.cls = "Form";
  listen.fn = "RegisterForAnimationEvent";
  listen.args = { FormArg(kGuestActor, "Actor"), Text("AddToInventory") };
  listen.caller = "MineOreFurnitureScript";
  listen.handler = "RegisterForEvents";
  listen.forward = true;
  listen.acting = kGuestActor;
  RawMessageData host;
  host.userId = 0;
  p.GetActionListener().OnScriptCall(host, listen);
  p.Messages().clear();

  ObjectAnimationMessage msg;
  msg.refr = kMiningFurniture;
  msg.event = "AddToInventory";
  msg.heard = true;
  RawMessageData guest;
  guest.userId = 1;
  LogCapture log;
  for (int i = 0; i < 9; ++i) {
    p.GetActionListener().OnObjectAnimation(guest, msg);
  }
  size_t raised = 0;
  for (auto& m : p.Messages()) {
    const auto* relayed =
      dynamic_cast<RelayedActivationMessage*>(m.message.get());
    raised += m.userId == 0 && relayed && relayed->event ? 1 : 0;
  }
  REQUIRE(raised == 8);
  REQUIRE(log.Count("E_OBJANIM_RATE") == 1);
  Leave(p);
}

TEST_CASE("A guest's forwarded state call on a container the host's game "
          "owns is sent to the host alone, and the owner's own is refused",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p, kByTheChest);
  {
    LogCapture log;
    Forward(p, 1, kBanditChest, { Arg(false), Arg(false) });
    const auto toHost = SnippetsTo(p, 0);
    REQUIRE(toHost.size() == 1);
    REQUIRE(toHost[0]["class"] == "ObjectReference");
    REQUIRE(toHost[0]["function"] == "Lock");
    REQUIRE(toHost[0]["selfId"] == kBanditChest);
    REQUIRE(toHost[0]["arguments"] == nlohmann::json::array({ false, false }));
    REQUIRE(toHost[0]["seq"] == 1);
    // never back to the guest that skipped it
    REQUIRE(SnippetsTo(p, 1).empty());
    REQUIRE(log.Count(fmt::format("{:x} forwards ObjectReference.Lock on "
                                  "{:x}",
                                  kGuestActor, kBanditChest)) == 1);
  }
  p.Messages().clear();
  // the owner's own call ran on its own game: nothing to forward (the
  // refusal's line is one a minute per reporter and code, so the outcome is
  // what is read here)
  Forward(p, 0, kBanditChest, { Arg(false), Arg(false) });
  REQUIRE(SnippetsTo(p, 0).empty());
  REQUIRE(SnippetsTo(p, 1).empty());
  // and the same call unforwarded is a state row with no channel
  Call(p, 1, epoch, kBanditChest, "ObjectReference", "Lock",
       { Arg(false), Arg(false) });
  REQUIRE(SnippetsTo(p, 0).empty());
  REQUIRE(SnippetsTo(p, 1).empty());
  Leave(p);
}

// the one script channel: a forward names its cause and the player who
// acted; one cause's call reaches the owner once
void ForwardCaused(PartOne& p, Networking::UserId user, uint32_t selfId,
                   std::vector<Arg> args, uint32_t causeKind,
                   uint32_t causeForm, uint32_t causeN,
                   std::optional<uint32_t> acting = std::nullopt)
{
  ScriptCallMessage msg;
  msg.epoch = 0;
  msg.selfId = selfId;
  msg.cls = "ObjectReference";
  msg.fn = "Lock";
  msg.args = std::move(args);
  msg.caller = "TestTopicInfoFragment";
  msg.handler = "Fragment_0";
  msg.forward = true;
  msg.cause = ScriptCallMessage::Cause{ causeKind, causeForm, causeN };
  msg.acting = acting;
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

TEST_CASE("A forward names its acting player to the owner and one cause's "
          "call is delivered once",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p, kByTheChest);
  // a conversation line's cause (an INFO the test names): the guest acted
  constexpr uint32_t kInfo = 0x10d4c1;
  ForwardCaused(p, 1, kBanditChest, { Arg(false), Arg(false) }, 2, kInfo, 0,
                kGuestActor);
  auto toHost = SnippetsTo(p, 0);
  REQUIRE(toHost.size() == 1);
  REQUIRE(toHost[0]["function"] == "Lock");
  REQUIRE(toHost[0]["acting"] == kGuestActor);
  // the same cause's same call again: folded, the owner hears it once
  p.Messages().clear();
  {
    LogCapture log;
    ForwardCaused(p, 1, kBanditChest, { Arg(false), Arg(false) }, 2, kInfo, 0,
                  kGuestActor);
    REQUIRE(SnippetsTo(p, 0).empty());
    REQUIRE(log.Count("folded, not delivered") == 1);
  }
  // the same cause's call with other values is another call
  ForwardCaused(p, 1, kBanditChest, { Arg(true), Arg(false) }, 2, kInfo, 0,
                kGuestActor);
  toHost = SnippetsTo(p, 0);
  REQUIRE(toHost.size() == 1);
  REQUIRE(toHost[0]["arguments"] == nlohmann::json::array({ true, false }));
  // a forward naming no acting player names its reporter
  p.Messages().clear();
  ForwardCaused(p, 1, kBanditChest, { Arg(false), Arg(true) }, 2, kInfo, 0);
  toHost = SnippetsTo(p, 0);
  REQUIRE(toHost.size() == 1);
  REQUIRE(toHost[0]["acting"] == kGuestActor);
  Leave(p);
}

// ADR-063: a line the server relayed from its owner, the host of its
// speaker's cell, is a world-caused act in its place. Each non-owner says it
// on its own copy of the speaker and runs the line's fragment there, rooted
// at the relay; the owner's engine already ran that fragment, so a state call
// the non-owner forwards from it (its cause a conversation line, kind 2, its
// form the INFO) is folded, said each time (FOLD_LINE). A line no relay named
// goes to the owner as before. The chest stands for the speaker, a reference
// that is no actor in the host's cell; INFO 0xb646a of topic 0xb6469 and INFO
// 0x93bc8 are Skyrim.esm's
TEST_CASE("A forward whose cause is a line the server relayed from its owner "
          "is folded, and one with no relayed line goes to the owner",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p, kByTheChest);
  Loaded(p, 1, kTemple, true);
  p.Messages().clear();
  constexpr uint32_t kRelayedInfo = 0xb646a;
  constexpr uint32_t kOtherInfo = 0x93bc8;
  DoMessage(p, 0,
            nlohmann::json{ { "t", static_cast<int>(MsgType::ActorSpeech) },
                            { "idx", std::numeric_limits<uint32_t>::max() },
                            { "topic", 0xb6469 },
                            { "info", kRelayedInfo },
                            { "speaker", kBanditChest } });
  size_t lines = 0;
  for (auto& m : p.Messages()) {
    lines += m.userId == 1 && m.j.is_object() &&
        m.j.value("t", -1) == static_cast<int>(MsgType::ActorSpeech) &&
        m.j.value("speaker", 0u) == kBanditChest
      ? 1
      : 0;
  }
  REQUIRE(lines == 1);
  p.Messages().clear();
  {
    LogCapture log;
    ForwardCaused(p, 1, kBanditChest, { Arg(true), Arg(true) }, 2,
                  kRelayedInfo, 0);
    REQUIRE(SnippetsTo(p, 0).empty());
    REQUIRE(log.Count(fmt::format(
              "FOLD_LINE: {:x} forwards ObjectReference.Lock on {:x} (from "
              "TestTopicInfoFragment.Fragment_0, cause 2 b646a): its cause "
              "is a line the server relayed from the owner, whose own engine "
              "ran the call; folded, not delivered",
              kGuestActor, kBanditChest)) == 1);
  }
  ForwardCaused(p, 1, kBanditChest, { Arg(true), Arg(true) }, 2, kOtherInfo,
                0);
  const auto toHost = SnippetsTo(p, 0);
  REQUIRE(toHost.size() == 1);
  REQUIRE(toHost[0]["function"] == "Lock");
  Leave(p);
}

TEST_CASE("A forward whose cause is a quest stage the server relays to every "
          "seat is never delivered: the owner's own run of the stage makes "
          "the call",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  // every quest's stages are the world's but the gate quest's
  // (DialogueWhiterunGuardGateStop 0xd1984), which stays each player's own
  p.SetSharedQuestsSettings(
    R"({"mode": "all", "denied": ["d1984:Skyrim.esm"]})");
  Enter(p, kByTheChest);
  // a stage of a relayed quest (Skyrim.esm QUST 0x39645 MS13,
  // QuestStageTest's, stage 10)
  ForwardCaused(p, 1, kBanditChest, { Arg(false), Arg(false) }, 1, 0x39645, 10,
                kGuestActor);
  REQUIRE(SnippetsTo(p, 0).empty());
  // the denied quest's stage ran on the guest's game alone: delivered
  ForwardCaused(p, 1, kBanditChest, { Arg(false), Arg(false) }, 1, 0xd1984, 10,
                kGuestActor);
  const auto toHost = SnippetsTo(p, 0);
  REQUIRE(toHost.size() == 1);
  REQUIRE(toHost[0]["function"] == "Lock");
  Leave(p);
  p.SetSharedQuestsSettings("[]");
}

// a question: the host's script asks whether the guest's player sees the
// wall's look marker (Actor.HasLOS, a read only the guest's game can
// answer); the answer: the guest's game's read of its own player
constexpr uint32_t kLookMarker = 0x709d4;

void Ask(PartOne& p, Networking::UserId user, uint32_t acting,
         uint32_t marker = kLookMarker)
{
  ScriptCallMessage msg;
  msg.epoch = 0;
  msg.selfId = 0x14;
  msg.cls = "Actor";
  msg.fn = "HasLOS";
  msg.args = { Arg(SpSnippetObjectArgument{ marker, "ObjectReference" }) };
  msg.caller = "WordWallTriggerScript";
  msg.handler = "isLooking";
  msg.forward = true;
  msg.acting = acting;
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

void Answer(PartOne& p, Networking::UserId user, bool sees,
            uint32_t marker = kLookMarker)
{
  ScriptCallMessage msg;
  msg.epoch = 0;
  msg.selfId = 0x14;
  msg.cls = "Actor";
  msg.fn = "HasLOS";
  msg.args = { Arg(SpSnippetObjectArgument{ marker, "ObjectReference" }) };
  msg.answer = sees;
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

TEST_CASE("A question about the guest's player goes to the guest's own game "
          "alone, and its answer to the seat that asked",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  Ask(p, 0, kGuestActor);
  const auto toGuest = SnippetsTo(p, 1);
  REQUIRE(toGuest.size() == 1);
  REQUIRE(toGuest[0]["class"] == "Actor");
  REQUIRE(toGuest[0]["function"] == "HasLOS");
  // the guest's own player, as its game names it
  REQUIRE(toGuest[0]["selfId"] == 0x14);
  REQUIRE(toGuest[0]["question"] == true);
  REQUIRE(toGuest[0]["arguments"][0]["formId"] == kLookMarker);
  REQUIRE(SnippetsTo(p, 0).empty());
  p.Messages().clear();
  Answer(p, 1, true);
  const auto toHost = SnippetsTo(p, 0);
  REQUIRE(toHost.size() == 1);
  REQUIRE(toHost[0]["function"] == "HasLOS");
  // the guest's actor, as the host's game names it
  REQUIRE(toHost[0]["selfId"] == kGuestActor);
  REQUIRE(toHost[0]["answer"] == true);
  REQUIRE(SnippetsTo(p, 1).empty());
  // an answer to a question nobody asked (another marker) reaches nobody
  p.Messages().clear();
  Answer(p, 1, true, 0x709d5);
  REQUIRE(SnippetsTo(p, 0).empty());
  // a question about the asker's own player asks nobody
  Ask(p, 0, kHostActor);
  REQUIRE(SnippetsTo(p, 0).empty());
  REQUIRE(SnippetsTo(p, 1).empty());
  Leave(p);
}

// an act: what a script the host runs for the guest does to the guest's
// player, skipped on the host and forwarded with the guest as its acting
// player. The word wall's trigger 0x709d2 teaches WordFus (Skyrim.esm WOOP
// 0x13e22) and fades the screen (IMAD 0x4e77b, LearnWordFadeLoop02); the cause
// is the guest's relayed entry (kind 6, the trigger,
// the scope's arm)
constexpr uint32_t kWallTrigger = 0x709d2;
constexpr uint32_t kWordFus = 0x13e22;
constexpr uint32_t kLearnWordFade = 0x4e77b;

void Act(PartOne& p, Networking::UserId user, uint32_t selfId, const char* cls,
         const char* fn, std::vector<Arg> args, uint32_t acting,
         uint32_t causeKind = 6, uint32_t causeForm = kWallTrigger,
         uint32_t causeN = 1)
{
  ScriptCallMessage msg;
  msg.epoch = 0;
  msg.selfId = selfId;
  msg.cls = cls;
  msg.fn = fn;
  msg.args = std::move(args);
  msg.caller = "WordWallTriggerScript";
  msg.handler = "OnTriggerEnter";
  msg.forward = true;
  msg.cause = ScriptCallMessage::Cause{ causeKind, causeForm, causeN };
  msg.acting = acting;
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

Arg WordFus()
{
  return Arg(SpSnippetObjectArgument{ kWordFus, "WordOfPower" });
}

TEST_CASE("An act on the guest's player a script the host runs for it goes "
          "to the guest's own game alone, on that game's own player",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  // the teach, a static on no object: the guest's game runs it as its own
  Act(p, 0, 0x14, "Game", "TeachWord", { WordFus() }, kGuestActor);
  auto toGuest = SnippetsTo(p, 1);
  REQUIRE(toGuest.size() == 1);
  REQUIRE(toGuest[0]["class"] == "Game");
  REQUIRE(toGuest[0]["function"] == "TeachWord");
  REQUIRE(toGuest[0]["selfId"] == 0);
  REQUIRE(toGuest[0]["arguments"][0]["formId"] == kWordFus);
  REQUIRE(!toGuest[0].contains("question"));
  REQUIRE(SnippetsTo(p, 0).empty());
  // the fade, a method on a form: the form stays its self
  p.Messages().clear();
  Act(p, 0, kLearnWordFade, "ImageSpaceModifier", "Apply", { Arg(1.0) },
      kGuestActor);
  toGuest = SnippetsTo(p, 1);
  REQUIRE(toGuest.size() == 1);
  REQUIRE(toGuest[0]["function"] == "Apply");
  REQUIRE(toGuest[0]["selfId"] == kLearnWordFade);
  REQUIRE(SnippetsTo(p, 0).empty());
  // a method on the player (the host's script named it, the host's game
  // reports it as 0x14): the guest's own player, as its game names it
  p.Messages().clear();
  Act(p, 0, 0x14, "Actor", "SetPlayerResistingArrest", {}, kGuestActor);
  toGuest = SnippetsTo(p, 1);
  REQUIRE(toGuest.size() == 1);
  REQUIRE(toGuest[0]["function"] == "SetPlayerResistingArrest");
  REQUIRE(toGuest[0]["selfId"] == 0x14);
  REQUIRE(SnippetsTo(p, 0).empty());
  Leave(p);
}

TEST_CASE("The wall's rise of the walker's count of a shout's words, "
          "forwarded by the host, is served to the walker's own game alone "
          "on the global; a global that is no player's own is refused",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  // the shout's count WWUnrelentingForce 0x7096d is a player's own
  p.SetPlayerGlobalsSettings(R"(["7096d:Skyrim.esm"])");
  Enter(p);
  Act(p, 0, 0x7096d, "GlobalVariable", "SetValue", { Arg(1.0) }, kGuestActor);
  auto toGuest = SnippetsTo(p, 1);
  REQUIRE(toGuest.size() == 1);
  REQUIRE(toGuest[0]["class"] == "GlobalVariable");
  REQUIRE(toGuest[0]["function"] == "SetValue");
  REQUIRE(toGuest[0]["selfId"] == 0x7096d);
  REQUIRE(toGuest[0]["arguments"][0] == 1.0);
  REQUIRE(toGuest[0]["acting"] == 0x14);
  REQUIRE(SnippetsTo(p, 0).empty());

  // the game hour 0x38 is no player's own: its write stays on the game that
  // made it
  p.Messages().clear();
  {
    LogCapture log;
    Act(p, 0, 0x38, "GlobalVariable", "SetValue", { Arg(9.0) }, kGuestActor);
    REQUIRE(log.Count("E_SCRIPTCALL_ROW") == 1);
    REQUIRE(log.Count("38 is no player's own global") == 1);
  }
  REQUIRE(SnippetsTo(p, 1).empty());
  REQUIRE(SnippetsTo(p, 0).empty());
  p.SetPlayerGlobalsSettings("[]");
  Leave(p);
}

TEST_CASE("An act served to the guest's game names the guest as the player "
          "whose act it is, as that game names its own player",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  Act(p, 0, 0x14, "Game", "TeachWord", { WordFus() }, kGuestActor);
  auto toGuest = SnippetsTo(p, 1);
  REQUIRE(toGuest.size() == 1);
  REQUIRE(toGuest[0].contains("acting"));
  REQUIRE(toGuest[0]["acting"] == 0x14);
  // an act carries no sequence: it is no relay of an owner's call
  REQUIRE(!toGuest[0].contains("seq"));
  Leave(p);
}

// an act on the player's own state: an iron vein's script (the ACTI reference
// 0x10d4c0, MineOreScript) the host runs for the guest gives the player ore
// (MISC 0x71cf3, OreIron) and a roll of a leveled list (LVLI 0x10e992,
// lItemGems10) and shows a message (MESG 0xe2bc9, MiningDepletedMessage); the
// cause is the guest's hit on the vein, relayed to the host's game
constexpr uint32_t kOreVein = 0x10d4c0;
constexpr uint32_t kOreIron = 0x71cf3;
constexpr uint32_t kGems10 = 0x10e992;
constexpr uint32_t kDepletedMessage = 0xe2bc9;

TEST_CASE("An item a script the host runs gives the guest's player is the "
          "server's to add: no game is served the AddItem",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  // the ore: the host's script named the player and the host's game reports
  // it as 0x14; the server adds it to the guest's record itself
  Act(p, 0, 0x14, "ObjectReference", "AddItem",
      { Arg(SpSnippetObjectArgument{ kOreIron, "MiscObject" }), Arg(1.0),
        Arg(false) },
      kGuestActor, 6, kOreVein);
  for (const auto& snippet : SnippetsTo(p, 1)) {
    REQUIRE(snippet["class"] != "ObjectReference");
  }
  REQUIRE(SnippetsTo(p, 0).empty());
  // the leveled list: no game is handed the list to roll
  p.Messages().clear();
  Act(p, 0, 0x14, "ObjectReference", "AddItem",
      { Arg(SpSnippetObjectArgument{ kGems10, "LeveledItem" }), Arg(1.0),
        Arg(false) },
      kGuestActor, 6, kOreVein);
  for (const auto& snippet : SnippetsTo(p, 1)) {
    REQUIRE(snippet["class"] != "ObjectReference");
  }
  REQUIRE(SnippetsTo(p, 0).empty());
  Leave(p);
}

TEST_CASE("A message a script the host runs shows for the guest goes to the "
          "guest's own game alone, the message its self",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  Act(p, 0, kDepletedMessage, "Message", "Show",
      { Arg(0.0), Arg(0.0), Arg(0.0), Arg(0.0), Arg(0.0), Arg(0.0), Arg(0.0),
        Arg(0.0), Arg(0.0) },
      kGuestActor, 6, kOreVein);
  const auto toGuest = SnippetsTo(p, 1);
  REQUIRE(toGuest.size() == 1);
  REQUIRE(toGuest[0]["class"] == "Message");
  REQUIRE(toGuest[0]["function"] == "Show");
  REQUIRE(toGuest[0]["selfId"] == kDepletedMessage);
  REQUIRE(toGuest[0]["arguments"].size() == 9);
  REQUIRE(SnippetsTo(p, 0).empty());
  Leave(p);
}

// the ObjectReference.AddItem snippets served to `user`'s game
size_t AddItemSnippetsTo(PartOne& p, Networking::UserId user)
{
  size_t n = 0;
  for (const auto& snippet : SnippetsTo(p, user)) {
    if (snippet["class"] == "ObjectReference" &&
        snippet["function"] == "AddItem") {
      ++n;
    }
  }
  return n;
}

TEST_CASE("The ore a script the host runs gives the guest lands in the "
          "guest's record and no snippet is served for it",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  auto& guest = p.worldState.GetFormAt<MpActor>(kGuestActor);
  auto& host = p.worldState.GetFormAt<MpActor>(kHostActor);
  const uint32_t held = guest.GetInventory().GetItemCount(kOreIron);
  const uint32_t hostHeld = host.GetInventory().GetItemCount(kOreIron);
  Act(p, 0, 0x14, "ObjectReference", "AddItem",
      { Arg(SpSnippetObjectArgument{ kOreIron, "MiscObject" }), Arg(1.0),
        Arg(false) },
      kGuestActor, 6, kOreVein);
  // the server's own AddItem put it in the acting player's inventory
  REQUIRE(guest.GetInventory().GetItemCount(kOreIron) == held + 1);
  REQUIRE(host.GetInventory().GetItemCount(kOreIron) == hostHeld);
  // and neither game is told to add it itself
  REQUIRE(AddItemSnippetsTo(p, 1) == 0);
  REQUIRE(AddItemSnippetsTo(p, 0) == 0);
  Leave(p);
}

TEST_CASE("A leveled list an act gives is rolled once by the server: an "
          "entry may land, the list itself never does",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  auto& guest = p.worldState.GetFormAt<MpActor>(kGuestActor);
  for (int i = 0; i < 3; ++i) {
    Act(p, 0, 0x14, "ObjectReference", "AddItem",
        { Arg(SpSnippetObjectArgument{ kGems10, "LeveledItem" }), Arg(1.0),
          Arg(false) },
        kGuestActor, 6, kOreVein);
  }
  // no game is handed the list to roll for itself
  REQUIRE(AddItemSnippetsTo(p, 1) == 0);
  REQUIRE(AddItemSnippetsTo(p, 0) == 0);
  // whatever the rolls gave is an item of the game files, never a list
  REQUIRE(guest.GetInventory().GetItemCount(kGems10) == 0);
  auto& browser = p.GetEspm().GetBrowser();
  for (const auto& entry : guest.GetInventory().entries) {
    const auto rec = browser.LookupById(entry.baseId).rec;
    REQUIRE(rec);
    REQUIRE(rec->GetType().ToString() != "LVLI");
  }
  Leave(p);
}

TEST_CASE("An act reaches the acting player's game once: never when its cause "
          "is a quest stage every game ran, nor with no other player acting, "
          "nor a quit",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  // every quest's stages are the world's but the gate quest's
  // (DialogueWhiterunGuardGateStop 0xd1984), which stays each player's own
  p.SetSharedQuestsSettings(
    R"({"mode": "all", "denied": ["d1984:Skyrim.esm"]})");
  Enter(p);
  // a stage of the denied quest ran on the host's game alone: delivered
  Act(p, 0, 0x14, "Game", "TeachWord", { WordFus() }, kGuestActor, 1, 0xd1984,
      10);
  REQUIRE(SnippetsTo(p, 1).size() == 1);
  // a stage of a relayed quest (Skyrim.esm QUST 0x39645 MS13,
  // QuestStageTest's, stage 10): the guest's own game ran it and made the act
  // itself
  p.Messages().clear();
  {
    LogCapture log;
    Act(p, 0, 0x14, "Game", "TeachWord", { WordFus() }, kGuestActor, 1,
        0x39645, 10);
    REQUIRE(SnippetsTo(p, 1).empty());
    REQUIRE(log.Count("folded, not delivered") == 1);
  }
  // the reporter's own player acting: its own game ran it
  Act(p, 0, 0x14, "Game", "TeachWord", { WordFus() }, kHostActor);
  // a quit is the seat's own
  Act(p, 0, 0x14, "Debug", "QuitGame", {}, kGuestActor);
  REQUIRE(SnippetsTo(p, 0).empty());
  REQUIRE(SnippetsTo(p, 1).empty());
  Leave(p);
  p.SetSharedQuestsSettings("[]");
}

TEST_CASE("A reporter's script calls past its budget are refused and relayed "
          "to nobody",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p);
  // the reporter's budget (wire-rules natives: BURST 32 at once, then
  // PER_SECOND 8 a second) runs on the server's own monotonic clock, so the
  // count allows the refill the loop's own time bought (a fixed count would
  // flake on a slow runner)
  const uint64_t startMs = NowMs();
  size_t sent = 0;
  size_t relayed = 0;
  bool refused = false;
  while (!refused && sent < 200) {
    Call(p, 0, epoch, kPortcullis, "ObjectReference", "PlayAnimation",
         { Text("Open") });
    ++sent;
    const size_t now = SnippetsTo(p, 1).size();
    refused = now == relayed;
    relayed = now;
  }
  const uint64_t elapsedMs = NowMs() - startMs;
  REQUIRE(refused);
  REQUIRE(relayed >= 32);
  REQUIRE(relayed <= 32 + elapsedMs * 8 / 1000 + 1);
  // the refused call took no sequence: the last relay's is the count
  REQUIRE(SnippetsTo(p, 1).back()["seq"] == relayed);
  Leave(p);
}

TEST_CASE("The server VM's own snippet carries no sequence and waits for "
          "the tick",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  PapyrusObjectReference papyrusObjectReference;
  auto& portcullis = p.worldState.GetFormAt<MpObjectReference>(kPortcullis);
  papyrusObjectReference.PlayAnimation(portcullis.ToVarValue(),
                                       { VarValue(std::string("Open")) });
  // the deferred queue: nothing before the tick
  REQUIRE(SnippetsTo(p, 1).empty());
  p.Tick();
  const auto snippets = SnippetsTo(p, 1);
  REQUIRE(snippets.size() == 1);
  REQUIRE(snippets[0]["function"] == "PlayAnimation");
  REQUIRE(snippets[0]["selfId"] == kPortcullis);
  REQUIRE(!snippets[0].contains("seq"));
  Leave(p);
}

// physics rung 4 (ADR-071): the loader holds every
// movable static, so the hall door's FX is a reference of the server's,
// attached with the Sanctum's chunk by the players' own grid pass, and its
// calls are a held world object's: relayed to its listeners (the grid's,
// never the cell's load reports) and, for the PlayAnimation pair, kept as
// its lastAnimation (wire-rules natives Keep::Last), which the server serves
// a late joiner (the code assumes its game replays it once, unchecked
// until the stage's late join at the Sanctum door). Until rung 4 the FX was
// judged by its record (the room marker's case below), and a game that
// unloaded the cell heard it no more
TEST_CASE("The host's script call on the hall door's FX, a movable static the "
          "server holds, is relayed at once to its listeners and kept as its "
          "last animation; a game that unloads the cell hears it while it "
          "listens",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = EnterSanctum(p);
  // the premise: held before any call looked it up
  const auto& form = p.worldState.LookupFormByIdNoLoad(kDoorFx);
  REQUIRE(form);
  REQUIRE(form->AsObjectReference());
  REQUIRE(form->AsObjectReference()->GetBaseType() == "MSTT");
  REQUIRE(form->AsObjectReference()->GetBaseId() == kDoorFxBase);
  REQUIRE(Listens(p, kDoorFx, kGuestActor));
  // the lines the held path writes, byte for byte
  const std::string animates = "[verb:traps] 5256c animates 5256c "
                               "'FXDoorOpen' in cell 371dd (its host "
                               "ff000fe3 reports): recorded, relayed to ";
  const std::string reports = "[verb:scripts] ff000fe3 reports "
                              "ObjectReference.PlayAnimation on 5256c in "
                              "cell 371dd (epoch " +
    std::to_string(epoch) +
    ", from HallofStoriesKeyholeScript.openDoor): seq ";
  {
    LogCapture log;
    OpenDoorFx(p, 0, epoch);
    REQUIRE(log.Count(animates + "1 game(s)") == 1);
    REQUIRE(log.Count(reports +
                      "1, relayed to 1 game(s) as "
                      "ObjectReference.PlayAnimation") == 1);
    REQUIRE(log.Count("E_SCRIPTCALL_") == 0);
  }
  auto relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["class"] == "ObjectReference");
  REQUIRE(relayed[0]["function"] == "PlayAnimation");
  REQUIRE(relayed[0]["selfId"] == kDoorFx);
  REQUIRE(relayed[0]["arguments"] == nlohmann::json::array({ "FXDoorOpen" }));
  REQUIRE(relayed[0]["snippetIdx"] == std::numeric_limits<uint32_t>::max());
  REQUIRE(relayed[0]["seq"] == 1);
  // never back to the reporter
  REQUIRE(SnippetsTo(p, 0).empty());
  // kept on the reference, as the portcullis keeps its event
  REQUIRE(LastAnimation(p, kDoorFx) ==
          std::optional<std::string>("FXDoorOpen"));

  // the next call on the object takes its next sequence
  p.Messages().clear();
  OpenDoorFx(p, 0, epoch);
  relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["seq"] == 2);

  // a game that unloads the cell is still the reference's listener, so it
  // hears the object still (the relay goes to the listeners, not the loaders)
  Loaded(p, 1, kSanctum, false);
  REQUIRE(p.GetCellLoaders(kSanctum) == std::vector<uint32_t>(1, kHostActor));
  REQUIRE(Listens(p, kDoorFx, kGuestActor));
  p.Messages().clear();
  {
    LogCapture log;
    OpenDoorFx(p, 0, epoch);
    REQUIRE(log.Count(animates + "1 game(s)") == 1);
    REQUIRE(log.Count(reports +
                      "3, relayed to 1 game(s) as "
                      "ObjectReference.PlayAnimation") == 1);
  }
  REQUIRE(SnippetsTo(p, 0).empty());
  relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["seq"] == 3);
  Leave(p);
}

// physics rung 4: a held reference's look (ADR-068) is judged
// by reach from the reference, where a placement by its record measures none
// and takes only its host's word (the room marker's case below): the guest
// beside the FX, with the Sanctum loaded, is a firing's look
TEST_CASE("A guest's script call on the hall door's FX from beside it is its "
          "look, judged by reach from the held reference: relayed to the "
          "host's game with the FX's sequence and kept nowhere",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = EnterSanctum(p);
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kDoorFx));
  {
    LogCapture log;
    OpenDoorFx(p, 1, epoch);
    REQUIRE(log.Count("[verb:traps] ff000fe4 reports "
                      "ObjectReference.PlayAnimation on 5256c in cell 371dd "
                      "(epoch " +
                      std::to_string(epoch) +
                      ", from HallofStoriesKeyholeScript.openDoor): its "
                      "firing seat's look, seq 1, relayed to 1 game"
                      "(s) as ObjectReference.PlayAnimation, kept nowhere") ==
            1);
    REQUIRE(log.Count("E_SCRIPTCALL_") == 0);
    REQUIRE(log.Count(" animates ") == 0);
  }
  const auto relayed = SnippetsTo(p, 0);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["function"] == "PlayAnimation");
  REQUIRE(relayed[0]["selfId"] == kDoorFx);
  REQUIRE(relayed[0]["arguments"] == nlohmann::json::array({ "FXDoorOpen" }));
  REQUIRE(relayed[0]["seq"] == 1);
  REQUIRE(SnippetsTo(p, 1).empty());
  // kept nowhere: a late joiner never replays a firing's look
  REQUIRE(!LastAnimation(p, kDoorFx).has_value());
  Leave(p);
}

// a placement the loader never attaches (since physics rung 4 a STAT or
// another base it skips; the Sanctum's room marker stands for any): judged by
// its record's cell, mirrored to the games that report that cell loaded, and
// kept nowhere, since no reference of the server's carries it
TEST_CASE("The host's script call on a placement the server never loads is "
          "judged by its record and mirrored to the other games with its "
          "cell loaded",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = EnterSanctum(p);
  REQUIRE(BaseTypeOfRecord(p, kRoomMarker) == "STAT");
  // the lines the by-record path writes, byte for byte
  const std::string animates = "[verb:traps] 23358 animates 23358 "
                               "'FXDoorOpen' in cell 371dd (its host "
                               "ff000fe3 reports): recorded, relayed to ";
  const std::string reports = "[verb:scripts] ff000fe3 reports "
                              "ObjectReference.PlayAnimation on 23358 in "
                              "cell 371dd (epoch " +
    std::to_string(epoch) +
    ", from HallofStoriesKeyholeScript.openDoor): seq ";
  {
    LogCapture log;
    OpenDoorFx(p, 0, epoch, kRoomMarker);
    REQUIRE(log.Count(animates + "1 game(s)") == 1);
    REQUIRE(log.Count(reports +
                      "1, relayed to 1 game(s) as "
                      "ObjectReference.PlayAnimation") == 1);
    REQUIRE(log.Count("E_SCRIPTCALL_") == 0);
  }
  // judged by its record: the server made no reference of it
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kRoomMarker) == nullptr);
  auto relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["class"] == "ObjectReference");
  REQUIRE(relayed[0]["function"] == "PlayAnimation");
  REQUIRE(relayed[0]["selfId"] == kRoomMarker);
  REQUIRE(relayed[0]["arguments"] == nlohmann::json::array({ "FXDoorOpen" }));
  REQUIRE(relayed[0]["snippetIdx"] == std::numeric_limits<uint32_t>::max());
  REQUIRE(relayed[0]["seq"] == 1);
  // never back to the reporter
  REQUIRE(SnippetsTo(p, 0).empty());

  // the next call on the object takes its next sequence
  p.Messages().clear();
  OpenDoorFx(p, 0, epoch, kRoomMarker);
  relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["seq"] == 2);

  // a game that unloads the cell hears the object no more
  Loaded(p, 1, kSanctum, false);
  REQUIRE(p.GetCellLoaders(kSanctum) == std::vector<uint32_t>(1, kHostActor));
  p.Messages().clear();
  {
    LogCapture log;
    OpenDoorFx(p, 0, epoch, kRoomMarker);
    REQUIRE(log.Count(animates + "0 game(s)") == 1);
    REQUIRE(log.Count(reports +
                      "3, relayed to 0 game(s) as "
                      "ObjectReference.PlayAnimation") == 1);
  }
  REQUIRE(SnippetsTo(p, 0).empty());
  REQUIRE(SnippetsTo(p, 1).empty());
  Leave(p);
}

TEST_CASE("A script call on a placement by its record from a game that does "
          "not host its cell at the epoch is refused and mirrored to nobody",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = EnterSanctum(p);
  REQUIRE(BaseTypeOfRecord(p, kRoomMarker) == "STAT");
  const std::string byRecord = " (a reference the server does not load, "
                               "placed by its game-file record)";
  {
    LogCapture log;
    // E_SCRIPTCALL_FAR: the guest has the Sanctum loaded but does not host
    // it, and a firing's look (ADR-068) measures no reach from
    // a placement the server holds no reference for: only its host's word
    // is taken
    OpenDoorFx(p, 1, epoch, kRoomMarker);
    // E_SCRIPTCALL_OWNER: the host's report names an epoch the cell is not
    // at
    OpenDoorFx(p, 0, epoch + 1, kRoomMarker);
    REQUIRE(log.Count("[verb:scripts] E_SCRIPTCALL_FAR: ff000fe4 reports "
                      "ObjectReference.PlayAnimation on 23358 (epoch " +
                      std::to_string(epoch) +
                      ", from HallofStoriesKeyholeScript.openDoor): a game "
                      "with cell 371dd loaded, and no reference of the "
                      "server's to measure its reach from, so only the "
                      "host's word is taken" +
                      byRecord + "; refused, 1 since the last line") == 1);
    REQUIRE(log.Count("[verb:scripts] E_SCRIPTCALL_OWNER: ff000fe3 reports "
                      "ObjectReference.PlayAnimation on 23358 (epoch " +
                      std::to_string(epoch + 1) +
                      ", from HallofStoriesKeyholeScript.openDoor): cell "
                      "371dd stands at epoch " +
                      std::to_string(epoch) + ", the report names " +
                      std::to_string(epoch + 1) + byRecord +
                      "; refused, 1 since the last line") == 1);
    REQUIRE(log.Count(" animates ") == 0);
  }
  REQUIRE(SnippetsTo(p, 0).empty());
  REQUIRE(SnippetsTo(p, 1).empty());

  // and no refusal took a sequence: the host's own call is the first
  OpenDoorFx(p, 0, epoch, kRoomMarker);
  const auto relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["seq"] == 1);
  Leave(p);
}

TEST_CASE("A script call on an actor's placement or on a record that is no "
          "placement keeps the refusal of a subject the server does not hold",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = EnterSanctum(p);
  {
    LogCapture log;
    // the temple's draugr, an ACHR (an actor's placement: the streams'),
    // from the host; the door FX's base, an MSTT record and no placement,
    // from the guest (a refusal line is once a minute per reporter and
    // code, so one reporter each)
    OpenDoorFx(p, 0, epoch, kDraugrUnloaded);
    OpenDoorFx(p, 1, epoch, kDoorFxBase);
    REQUIRE(log.Count("[verb:scripts] E_SCRIPTCALL_OWNER: ff000fe3 reports "
                      "ObjectReference.PlayAnimation on 380b4 (epoch " +
                      std::to_string(epoch) +
                      ", from HallofStoriesKeyholeScript.openDoor): the "
                      "server holds no such reference; refused, 1 since the "
                      "last line") == 1);
    REQUIRE(log.Count("[verb:scripts] E_SCRIPTCALL_OWNER: ff000fe4 reports "
                      "ObjectReference.PlayAnimation on 52172 (epoch " +
                      std::to_string(epoch) +
                      ", from HallofStoriesKeyholeScript.openDoor): the "
                      "server holds no such reference; refused, 1 since the "
                      "last line") == 1);
    REQUIRE(log.Count("placed by its game-file record") == 0);
  }
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kDraugrUnloaded) == nullptr);
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kDoorFxBase) == nullptr);
  REQUIRE(SnippetsTo(p, 0).empty());
  REQUIRE(SnippetsTo(p, 1).empty());
  Leave(p);
}

// an exterior placement the loader never attaches (the hall door's FX
// placement; since physics rung 4 the motes are held, so the rock
// beside them, a STAT, stands for every such placement): its record's cell is
// its world's grid square's at its DATA position
TEST_CASE("The host's script call on an exterior placement the server never "
          "loads is judged by its record's grid square and mirrored to a "
          "game with that cell loaded; a guest's is refused",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  // the cell the handler places the record in (its world and its DATA
  // position, WorldState::CellOf), read the same way here, never a literal
  const auto cell = p.worldState.CellOf(kTamriel, kAtTheRock);
  REQUIRE(cell.has_value());
  REQUIRE(*cell != 0);
  REQUIRE(*cell != kTamriel);
  const uint32_t epoch = EnterLoaded(p, kTamriel, kAtTheRock, *cell);
  REQUIRE(BaseTypeOfRecord(p, kRockByTheMotes) == "STAT");
  const std::string cellHex = fmt::format("{:x}", *cell);
  // the event is a value the server never judges (ADR-062's amendment)
  const auto play = [&](Networking::UserId user) {
    Call(p, user, epoch, kRockByTheMotes, "ObjectReference", "PlayAnimation",
         { Text("PlayAnim01") });
  };
  {
    LogCapture log;
    play(0);
    REQUIRE(log.Count("[verb:traps] 94b15 animates 94b15 'PlayAnim01' in "
                      "cell " +
                      cellHex +
                      " (its host ff000fe3 reports): recorded, relayed to 1 "
                      "game(s)") == 1);
    REQUIRE(log.Count("[verb:scripts] ff000fe3 reports "
                      "ObjectReference.PlayAnimation on 94b15 in cell " +
                      cellHex + " (epoch " + std::to_string(epoch) +
                      ", from default2StateActivator.onActivate): seq 1, "
                      "relayed to 1 game(s) as "
                      "ObjectReference.PlayAnimation") == 1);
    REQUIRE(log.Count("E_SCRIPTCALL_") == 0);
  }
  // judged by its record: the server made no reference of it
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kRockByTheMotes) == nullptr);
  auto relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["class"] == "ObjectReference");
  REQUIRE(relayed[0]["function"] == "PlayAnimation");
  REQUIRE(relayed[0]["selfId"] == kRockByTheMotes);
  REQUIRE(relayed[0]["arguments"] == nlohmann::json::array({ "PlayAnim01" }));
  REQUIRE(relayed[0]["seq"] == 1);
  // never back to the reporter
  REQUIRE(SnippetsTo(p, 0).empty());

  // E_SCRIPTCALL_FAR: the guest has the cell loaded but does not host it,
  // and a firing's look (ADR-068) measures no reach from a
  // placement the server holds no reference for
  p.Messages().clear();
  {
    LogCapture log;
    play(1);
    REQUIRE(log.Count("[verb:scripts] E_SCRIPTCALL_FAR: ff000fe4 reports "
                      "ObjectReference.PlayAnimation on 94b15 (epoch " +
                      std::to_string(epoch) +
                      ", from default2StateActivator.onActivate): a game "
                      "with cell " +
                      cellHex +
                      " loaded, and no reference of the server's to measure "
                      "its reach from, so only the host's word is taken (a "
                      "reference the server does not load, placed by its "
                      "game-file record); refused, 1 since the last line") ==
            1);
    REQUIRE(log.Count(" animates ") == 0);
  }
  REQUIRE(SnippetsTo(p, 0).empty());
  REQUIRE(SnippetsTo(p, 1).empty());

  // and the refusal took no sequence: the host's next call is the second
  play(0);
  relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["seq"] == 2);
  Leave(p);
}

// physics rung 4: the forest motes are held, attached with
// their grid square's chunk: the host's call is relayed to their listeners
// and kept, and the guest beside them is a firing's look by reach from the
// reference (ADR-068), where by their record it was
// E_SCRIPTCALL_FAR (the rock's case above)
TEST_CASE("The host's script call on an exterior movable static the server "
          "holds is relayed to its listeners and kept; a guest's beside it "
          "is its look, which takes the next sequence and is kept nowhere",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const auto cell = p.worldState.CellOf(kTamriel, kAtTheMotes);
  REQUIRE(cell.has_value());
  REQUIRE(*cell != 0);
  REQUIRE(*cell != kTamriel);
  const uint32_t epoch = EnterLoaded(p, kTamriel, kAtTheMotes, *cell);
  const std::string cellHex = fmt::format("{:x}", *cell);
  // the premise: held before any call looked it up, in the grid square's
  // cell the players' games report loaded
  const auto& form = p.worldState.LookupFormByIdNoLoad(kForestMotes);
  REQUIRE(form);
  REQUIRE(form->AsObjectReference());
  REQUIRE(form->AsObjectReference()->GetBaseType() == "MSTT");
  REQUIRE(p.worldState.CellOf(*form->AsObjectReference()) == cell);
  REQUIRE(Listens(p, kForestMotes, kGuestActor));
  const auto play = [&](Networking::UserId user) {
    Call(p, user, epoch, kForestMotes, "ObjectReference", "PlayAnimation",
         { Text("PlayAnim01") });
  };
  {
    LogCapture log;
    play(0);
    REQUIRE(log.Count("[verb:traps] b15e6 animates b15e6 'PlayAnim01' in "
                      "cell " +
                      cellHex +
                      " (its host ff000fe3 reports): recorded, relayed to 1 "
                      "game(s)") == 1);
    REQUIRE(log.Count("[verb:scripts] ff000fe3 reports "
                      "ObjectReference.PlayAnimation on b15e6 in cell " +
                      cellHex + " (epoch " + std::to_string(epoch) +
                      ", from default2StateActivator.onActivate): seq 1, "
                      "relayed to 1 game(s) as "
                      "ObjectReference.PlayAnimation") == 1);
    REQUIRE(log.Count("E_SCRIPTCALL_") == 0);
  }
  auto relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["selfId"] == kForestMotes);
  REQUIRE(relayed[0]["arguments"] == nlohmann::json::array({ "PlayAnim01" }));
  REQUIRE(relayed[0]["seq"] == 1);
  REQUIRE(SnippetsTo(p, 0).empty());
  REQUIRE(LastAnimation(p, kForestMotes) ==
          std::optional<std::string>("PlayAnim01"));

  // the guest beside the motes: its look, relayed to the host's game
  p.Messages().clear();
  {
    LogCapture log;
    Call(p, 1, epoch, kForestMotes, "ObjectReference", "PlayAnimation",
         { Text("PlayAnim02") });
    REQUIRE(log.Count("[verb:traps] ff000fe4 reports "
                      "ObjectReference.PlayAnimation on b15e6 in cell " +
                      cellHex + " (epoch " + std::to_string(epoch) +
                      ", from default2StateActivator.onActivate): its "
                      "firing seat's look, seq 2, relayed to 1 game"
                      "(s) as ObjectReference.PlayAnimation, kept nowhere") ==
            1);
    REQUIRE(log.Count("E_SCRIPTCALL_") == 0);
  }
  relayed = SnippetsTo(p, 0);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["seq"] == 2);
  REQUIRE(relayed[0]["arguments"] == nlohmann::json::array({ "PlayAnim02" }));
  REQUIRE(SnippetsTo(p, 1).empty());
  REQUIRE(LastAnimation(p, kForestMotes) ==
          std::optional<std::string>("PlayAnim01"));

  // the host's next call takes the next sequence
  p.Messages().clear();
  play(0);
  relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["seq"] == 3);
  Leave(p);
}

// the kept graph variable:
// the host's SetAnimationVariable
// call on a world object is relayed as an action as before, and its
// variable is kept on the reference with the call's sequence (wire-rules
// natives Keep::Variable), the record a seat that missed it is served with
// the script record. The portcullis stands in for the cobweb 0x3758c, whose
// fToggleBlend the host's FXtriggerAmbFX sets
TEST_CASE("The host's graph variable call is relayed and kept on the "
          "reference with its sequence",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p);
  auto& portcullis = p.worldState.GetFormAt<MpObjectReference>(kPortcullis);
  const auto set = [&](Networking::UserId user, const char* fn, Arg name,
                       Arg value) {
    Call(p, user, epoch, kPortcullis, "ObjectReference", fn,
         { std::move(name), std::move(value) }, "FXtriggerAmbFX",
         "OnTriggerEnter");
  };
  set(0, "SetAnimationVariableFloat", Text("fToggleBlend"), Arg(1.0));
  auto relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["function"] == "SetAnimationVariableFloat");
  REQUIRE(relayed[0]["arguments"] ==
          nlohmann::json::array({ "fToggleBlend", 1.0 }));
  REQUIRE(relayed[0]["seq"] == 1);
  auto kept = portcullis.GetGraphVariables();
  REQUIRE(kept.size() == 1);
  REQUIRE(kept[0].name == "fToggleBlend");
  REQUIRE(kept[0].k == 4);
  REQUIRE(kept[0].f == std::optional<float>(1.f));
  REQUIRE(!kept[0].i.has_value());
  REQUIRE(!kept[0].b.has_value());
  REQUIRE(kept[0].seq == 1);
  // a variable is no graph event: no lastAnimation from it
  REQUIRE(!LastAnimation(p, kPortcullis).has_value());

  // the same variable spelled in another case is the engine's one variable,
  // in its place at the next sequence; an int and a bool beside it
  p.Messages().clear();
  set(0, "SetAnimationVariableFloat", Text("ftoggleblend"), Arg(0.5));
  set(0, "SetAnimationVariableInt", Text("iState"), Arg(2.0));
  set(0, "SetAnimationVariableBool", Text("bOpen"), Arg(true));
  REQUIRE(SnippetsTo(p, 1).size() == 3);
  kept = portcullis.GetGraphVariables();
  REQUIRE(kept.size() == 3);
  REQUIRE(kept[0].name == "ftoggleblend");
  REQUIRE(kept[0].f == std::optional<float>(0.5f));
  REQUIRE(kept[0].seq == 2);
  REQUIRE(kept[1].name == "iState");
  REQUIRE(kept[1].k == 3);
  REQUIRE(kept[1].i == std::optional<int32_t>(2));
  REQUIRE(kept[1].seq == 3);
  REQUIRE(kept[2].name == "bOpen");
  REQUIRE(kept[2].k == 5);
  REQUIRE(kept[2].b == std::optional<bool>(true));
  REQUIRE(kept[2].seq == 4);

  // a guest's call is refused by its owner and keeps nothing
  set(1, "SetAnimationVariableFloat", Text("fToggleBlend"), Arg(0.0));
  REQUIRE(portcullis.GetGraphVariables() == kept);
  // a name past the wire's bound for an event is relayed and kept nowhere,
  // so no served record carries what a seat would refuse
  p.Messages().clear();
  set(0, "SetAnimationVariableFloat", Arg(std::string(129, 'x')), Arg(1.0));
  REQUIRE(SnippetsTo(p, 1).size() == 1);
  REQUIRE(portcullis.GetGraphVariables() == kept);
  Leave(p);
}

// after a restart every sequence starts at 0 and the stored record seeds the
// object's (ScriptCalls::seed, a max): a kept variable's sequence seeds it
// too, so the next call is never taken as older than the variable kept
TEST_CASE("A kept graph variable's sequence seeds its object's next call",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p);
  auto& portcullis = p.worldState.GetFormAt<MpObjectReference>(kPortcullis);
  MpChangeFormREFR::GraphVariable blend;
  blend.name = "fToggleBlend";
  blend.k = 4;
  blend.f = 1.f;
  blend.seq = 9;
  REQUIRE(portcullis.KeepGraphVariable(blend));
  REQUIRE(p.GetScriptCalls().seq_of(kPortcullis) == 0);
  Call(p, 0, epoch, kPortcullis, "ObjectReference", "PlayAnimation",
       { Text("Open") });
  const auto relayed = SnippetsTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(relayed[0]["seq"] == 10);
  Leave(p);
}

// ADR-068 rung 5: inside an acting scope the seat names the acting
// player's figure by the player's actor id where its script named the
// player; the edge passes an object argument at 0xff000000 and up, and the
// core takes it only when it names a connected player's actor
// (wire-rules natives::figures), any other server form refused by name
TEST_CASE("A script call's figure argument is taken when it names a "
          "connected player's actor, and refused for any other server form",
          "[ScriptCall][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p);
  LogCapture log;
  const std::string refusal = "a server form that is no connected player's "
                              "actor";
  // the guest's actor, connected: past the figure check (the six own rows'
  // rule judges the rest: an actor is no item, so their kind check refuses
  // it)
  Call(p, 0, epoch, 0x14, "Actor", "EquipItem",
       { FormArg(kGuestActor, "Actor"), Arg(false), Arg(true) },
       "PlayerWerewolfChangeScript", "StartTracking");
  REQUIRE(log.Count(refusal) == 0);
  REQUIRE(log.Count("is no item record") == 1);
  // a load-order form and None: no figure at all
  Call(p, 0, epoch, 0x14, "Actor", "EquipItem",
       { FormArg(0x12eb7, "Weapon"), Arg(false), Arg(true) },
       "PlayerWerewolfChangeScript", "StartTracking");
  REQUIRE(log.Count(refusal) == 0);
  // a server id no player holds: refused by name, relayed to nobody
  Call(p, 0, epoch, 0x14, "Actor", "EquipItem",
       { FormArg(0xff000abc, "Actor"), Arg(false), Arg(true) },
       "PlayerWerewolfChangeScript", "StartTracking");
  REQUIRE(log.Count("[verb:scripts] E_SCRIPTCALL_ARGS") == 1);
  REQUIRE(log.Count(refusal) == 1);
  REQUIRE(SnippetsTo(p, 1).empty());
  REQUIRE(SnippetsTo(p, 0).empty());
  Leave(p);
}
