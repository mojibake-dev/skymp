#include "ActionListener.h"
#include "Messages.h"
#include "MpChangeForms.h"
#include "SpSnippet.h"
#include "TestUtils.hpp"
#include "wire_bridge_cxx/rules.h"
#include <algorithm>
#include <catch2/catch_all.hpp>
#include <chrono>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>
#include <sstream>

PartOne& GetPartOne();

// A reference at its cell's reset (ADR-095 decisions 1 and 4), one clock: the
// cell's host's engine resets the reference on its own game and reports it as
// its owner's ObjectReference.Reset on it (the one script channel, ADR-068);
// the server returns its record to the reset, once per grant: a dead NPC
// stood at its placement, a taken item back, a script record dropped. A
// container's contents are never rolled by the server: its owner's report of
// them after the engine's own reset (ScriptCall's landed, ADR-063) is the
// record, heard by every game that watches it, and a report without them
// leaves the record as it stands. The chest is LockTest's: Bleak Falls
// Temple 0x371de's bandit chest 0x371e9 (TreasBanditChest 0x3ac21, whose
// DATA flags hold kRespawn), no merchant's. The players stand by it.
namespace {
using Arg = std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>;

constexpr uint32_t kHostActor = 0xff000e71;
constexpr uint32_t kGuestActor = 0xff000e72;
constexpr uint32_t kTemple = 0x371de;
constexpr uint32_t kBanditChest = 0x371e9;
// the temple's bandit (ObjectAnimationOwnerTest's) and its pillar lever, a
// scripted reference
constexpr uint32_t kBandit = 0x39fe1;
constexpr uint32_t kLever = 0xaa8c3;
// PartOne_ActivateTest's: a torch on a table in its interior, and Whiterun's
// purple mountain flower and main gate in the exterior cell beside them
constexpr uint32_t kTorchCell = 0x56c1b;
constexpr uint32_t kTorch = 0x671a8;
constexpr uint32_t kWhiterunCell = 0x1a26f;
constexpr uint32_t kFlower = 0x0100122a;
constexpr uint32_t kGate = 0x1b1f3;

// the server's log lines while it lives, the debug ones too (AiVariablesTest's
// idiom), so a failed case shows what the reset judged
struct LogCapture
{
  std::shared_ptr<spdlog::logger> old = spdlog::default_logger();
  std::ostringstream oss;
  LogCapture()
  {
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(oss);
    auto logger =
      std::make_shared<spdlog::logger>("reference-reset-test", sink);
    logger->set_pattern("%v");
    logger->set_level(spdlog::level::debug);
    spdlog::set_default_logger(logger);
  }
  ~LogCapture() { spdlog::set_default_logger(old); }
  std::string Text() const { return oss.str(); }
};

uint64_t NowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

void Loaded(PartOne& p, Networking::UserId user, uint32_t cell, bool loaded)
{
  RawMessageData raw;
  raw.userId = user;
  CellLoadedMessage msg;
  msg.cell = cell;
  msg.loaded = loaded;
  p.GetActionListener().OnCellLoaded(raw, msg);
}

// the host (user 0) and the guest (user 1) by `near` (the chest by default),
// the host hosting `cell` and both games reporting it loaded; returns the
// grant's epoch
uint32_t Enter(PartOne& p, uint32_t cell = kTemple,
               uint32_t near = kBanditChest)
{
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(near);
  const NiPoint3 by = chest.GetPos() + NiPoint3{ 100.f, 0.f, 0.f };
  DoConnect(p, 0);
  p.CreateActor(kHostActor, by, 0, cell);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  p.CreateActor(kGuestActor, by, 0, cell);
  p.SetUserActor(1, kGuestActor);
  for (uint32_t id : { kHostActor, kGuestActor }) {
    auto& actor = p.worldState.GetFormAt<MpActor>(id);
    actor.SetPos(by);
    actor.ForceSubscriptionsUpdate();
  }
  const auto past = NowMs() + skymp::rules::host_grace_ms() + 2'000;
  p.TickCellHosts(past);
  Loaded(p, 0, cell, true);
  p.TickCellHosts(past);
  Loaded(p, 1, cell, true);
  REQUIRE(p.GetCellHost(cell).hosted);
  REQUIRE(p.GetCellHost(cell).player == kHostActor);
  REQUIRE(chest.GetActorListeners().size() >= 2);
  p.Messages().clear();
  return p.GetCellHost(cell).epoch;
}

void Leave(PartOne& p)
{
  DoDisconnect(p, 0);
  DoDisconnect(p, 1);
  p.DestroyActor(kHostActor);
  p.DestroyActor(kGuestActor);
}

// `user`'s game reports its engine's reset of `self` (the chest by default):
// the owner's ObjectReference.Reset on it, from the reset pass
void Reset(PartOne& p, Networking::UserId user, uint32_t epoch,
           uint32_t self = kBanditChest)
{
  ScriptCallMessage msg;
  msg.epoch = epoch;
  msg.selfId = self;
  msg.cls = "ObjectReference";
  msg.fn = "Reset";
  msg.args = { Arg{} };
  msg.caller = "ResetPass";
  msg.handler = "Reset";
  msg.latent = true;
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

// `user`'s game reports its engine's reset of the chest with the contents the
// reset left in it (ScriptCall's landed): each base and its count
void ResetWith(PartOne& p, Networking::UserId user, uint32_t epoch,
               const std::vector<std::pair<uint32_t, int32_t>>& rows)
{
  ScriptCallMessage msg;
  msg.epoch = epoch;
  msg.selfId = kBanditChest;
  msg.cls = "ObjectReference";
  msg.fn = "Reset";
  msg.args = { Arg{} };
  msg.caller = "ResetPass";
  msg.handler = "Reset";
  msg.latent = true;
  std::vector<ScriptCallMessage::Landing> landed;
  for (const auto& [item, count] : rows) {
    ScriptCallMessage::Landing landing;
    landing.item = item;
    landing.count = count;
    landed.push_back(landing);
  }
  msg.landed = landed;
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

// Skyrim.esm Gold001 and IronArrow, the contents a reset reports
constexpr uint32_t kGold = 0xf;
constexpr uint32_t kArrows = 0x1397d;

// the chest rolled from its base's lists, then emptied by a player's take.
// Each list's chance of none is off (PartOne_ActivateTest's idiom): a roll of
// the chest's lists can come up empty, and the cases read what a roll gives
MpObjectReference& Looted(PartOne& p)
{
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBanditChest);
  chest.SetChanceNoneOverride(0);
  chest.RelootContainer();
  REQUIRE_FALSE(chest.GetInventory().IsEmpty());
  chest.RemoveAllItems();
  REQUIRE(chest.GetInventory().IsEmpty());
  return chest;
}
}

TEST_CASE("The cell's host's Reset of the emptied bandit chest records the "
          "contents it reports, once per grant",
          "[ReferenceReset][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p);
  auto& chest = Looted(p);
  // the take asks no wall-clock reloot (ADR-095 decision 1): the cell's reset
  // alone refills it
  REQUIRE(chest.GetNextRelootMoment() == nullptr);

  {
    CAPTURE(p.GetResetEpoch(kBanditChest), epoch);
    LogCapture log;
    ResetWith(p, 0, epoch, { { kGold, 30 }, { kArrows, 5 } });
    INFO(log.Text());
    // exactly the host's engine's reset, no roll of the server's
    REQUIRE(chest.GetInventory().entries.size() == 2);
    REQUIRE(chest.GetInventory().GetItemCount(kGold) == 30);
    REQUIRE(chest.GetInventory().GetItemCount(kArrows) == 5);
  }
  // no merchant's chest: no restock day stamped
  REQUIRE(chest.GetVendorResetDay() == std::nullopt);
  // the reset's contents stand for the hour's: no reloot on top of them
  REQUIRE(chest.GetNextRelootMoment() == nullptr);

  // a second report in the same grant records nothing: the bound against a
  // host reporting the reset again and again
  ResetWith(p, 0, epoch, { { kGold, 999 } });
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == 30);
  REQUIRE(chest.GetInventory().GetItemCount(kArrows) == 5);

  Leave(p);
}

TEST_CASE("Every game that watches the chest is sent the contents its reset "
          "reported",
          "[ReferenceReset][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p);
  auto& chest = Looted(p);
  p.Messages().clear();

  ResetWith(p, 0, epoch, { { kGold, 30 }, { kArrows, 5 } });
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == 30);
  const std::string rows = chest.GetInventory().ToJson().dump();
  for (const Networking::UserId user :
       { Networking::UserId{ 0 }, Networking::UserId{ 1 } }) {
    const auto it = std::find_if(
      p.Messages().begin(), p.Messages().end(), [&](PartOne::Message& m) {
        return m.userId == user && m.j["t"] == MsgType::UpdateProperty &&
          m.j["idx"] == chest.GetIdx() && m.j["propName"] == "inventory";
      });
    REQUIRE(it != p.Messages().end());
    REQUIRE(it->j["dataDump"] == rows);
  }

  Leave(p);
}

TEST_CASE("The cell's host's Reset of a container without its contents "
          "records no new contents",
          "[ReferenceReset][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p);
  auto& chest = Looted(p);
  p.Messages().clear();

  LogCapture log;
  Reset(p, 0, epoch);
  INFO(log.Text());
  // the server rolls nothing: the emptied record stands, and no game hears
  // new contents
  REQUIRE(chest.GetInventory().IsEmpty());
  REQUIRE(std::none_of(
    p.Messages().begin(), p.Messages().end(), [&](PartOne::Message& m) {
      return m.j["t"] == MsgType::UpdateProperty &&
        m.j["idx"] == chest.GetIdx() && m.j["propName"] == "inventory";
    }));

  Leave(p);
}

TEST_CASE("A container's reported contents are its record once per grant, "
          "a merchant's once a day, and none are ever rolled",
          "[ReferenceReset]")
{
  // contents: 0 no container, 1 none reported, 2 recorded, 3 recorded at this
  // grant already, 4 a merchant's restocked on this day already
  skymp::rules::ResetHeld held{};
  held.container = true;
  skymp::rules::ResetReport report{};
  report.epoch = 3;
  report.days_passed = 4.5f;
  // a reset without its contents: nothing rolled, nothing stamped
  const auto unreported = skymp::rules::reference_reset(held, report);
  REQUIRE(unreported.contents == 1);
  REQUIRE_FALSE(unreported.stamp_epoch);
  report.landed = true;
  const auto recorded = skymp::rules::reference_reset(held, report);
  REQUIRE(recorded.contents == 2);
  REQUIRE(recorded.stamp_epoch);
  REQUIRE_FALSE(recorded.stamp_day);
  report.reset_at = 3;
  REQUIRE(skymp::rules::reference_reset(held, report).contents == 3);
  // a merchant's container: by its day, whatever the grant
  held.merchant = true;
  const auto restocked = skymp::rules::reference_reset(held, report);
  REQUIRE(restocked.contents == 2);
  REQUIRE(restocked.stamp_day);
  REQUIRE(restocked.day == 4);
  held.restocked = true;
  held.restocked_on = 4;
  REQUIRE(skymp::rules::reference_reset(held, report).contents == 4);
}

// ADR-095 decision 1, one clock: the host's engine's. A dead NPC stands again
// only by its cell's reset, the host's ObjectReference.Reset on it ending the
// record's death; the server schedules nothing of its own
TEST_CASE("The cell's host's Reset of a dead actor ends its death as the "
          "host's write; a guest's changes nothing",
          "[ReferenceReset][espm]")
{
  PartOne& p = GetPartOne();
  p.worldState.npcSettings["Skyrim.esm"].spawnInInterior = true;
  p.worldState.npcEnabled = true;
  const uint32_t epoch = Enter(p);
  auto& bandit = p.worldState.GetFormAt<MpActor>(kBandit);
  if (bandit.IsDead()) {
    bandit.Respawn(false);
  }
  bandit.Kill(nullptr);
  REQUIRE(bandit.IsDead());

  // the guest's word is no owner's: the body lies
  Reset(p, 1, epoch, kBandit);
  REQUIRE(bandit.IsDead());

  // the host's: alive, the death's day cleared
  Reset(p, 0, epoch, kBandit);
  REQUIRE_FALSE(bandit.IsDead());
  REQUIRE_FALSE(bandit.GetChangeForm().fateDiedAt.has_value());

  Leave(p);
}

TEST_CASE("A dead NPC is never stood up by the server's own clock",
          "[ReferenceReset][espm]")
{
  PartOne& p = GetPartOne();
  p.worldState.npcSettings["Skyrim.esm"].spawnInInterior = true;
  p.worldState.npcEnabled = true;
  Enter(p);
  auto& bandit = p.worldState.GetFormAt<MpActor>(kBandit);
  if (bandit.IsDead()) {
    bandit.Respawn(false);
  }
  bandit.Kill(nullptr);
  REQUIRE(bandit.IsDead());
  // the death's day is kept, and no respawn waits on it
  REQUIRE(bandit.GetChangeForm().fateDiedAt.has_value());
  REQUIRE_FALSE(bandit.IsRespawning());

  Leave(p);
}

TEST_CASE("The cell's host's Reset of a reference drops its script-state "
          "record",
          "[ReferenceReset][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p);
  auto& lever = p.worldState.GetFormAt<MpObjectReference>(kLever);
  ScriptStateRecord record;
  record.epoch = epoch;
  record.fnv1a = 0x1234;
  record.seq = 1;
  lever.SetScriptState(record);
  REQUIRE(lever.GetScriptState().has_value());

  Reset(p, 1, epoch, kLever);
  REQUIRE(lever.GetScriptState().has_value());

  // its next grant replays nothing from before the reset
  Reset(p, 0, epoch, kLever);
  REQUIRE_FALSE(lever.GetScriptState().has_value());

  Leave(p);
}

TEST_CASE("An emptied container, a taken item and a harvested flora are "
          "never brought back by the hour",
          "[ReferenceReset][espm]")
{
  PartOne& p = GetPartOne();
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBanditChest);
  auto& torch = p.worldState.GetFormAt<MpObjectReference>(kTorch);
  auto& flower = p.worldState.GetFormAt<MpObjectReference>(kFlower);
  for (MpObjectReference* ref : { &chest, &torch, &flower }) {
    ref->RequestReloot();
    REQUIRE(ref->GetNextRelootMoment() == nullptr);
  }
  // a door's close is no reset: its three seconds stay
  auto& gate = p.worldState.GetFormAt<MpObjectReference>(kGate);
  gate.RequestReloot();
  REQUIRE(gate.GetNextRelootMoment() != nullptr);
  gate.DoReloot();
}

TEST_CASE("The cell's host's Reset of a taken item puts it back",
          "[ReferenceReset][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p, kTorchCell, kTorch);
  auto& torch = p.worldState.GetFormAt<MpObjectReference>(kTorch);
  torch.SetHarvested(true);

  Reset(p, 1, epoch, kTorch);
  REQUIRE(torch.IsHarvested());

  Reset(p, 0, epoch, kTorch);
  REQUIRE_FALSE(torch.IsHarvested());

  Leave(p);
}

TEST_CASE("A player's death still respawns the player after the server's "
          "delay",
          "[ReferenceReset][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  auto& host = p.worldState.GetFormAt<MpActor>(kHostActor);
  host.Kill(nullptr);
  REQUIRE(host.IsDead());
  // the gamemode's respawn, not a cell's reset
  REQUIRE(host.IsRespawning());

  Leave(p);
}

// ADR-049, ADR-095 decision 1: a placed leveled item (an XLIB placement) is
// rolled by the server and its roll kept on its record; the cell's host's
// Reset of it rolls it again, once per grant, and the new roll is sent to
// every game as its fate. Dustman's Cairn 0x1528c (Skyrim.esm): REFR
// 0x5b27d, base DummyHelmet 0x6a0af, XLIB LItemArmorHelmetAny 0x16743
TEST_CASE("The cell's host's Reset of a placed leveled helmet rolls it "
          "again once per grant and sends every game the new roll",
          "[ReferenceReset][LeveledPlacementFate][espm]")
{
  constexpr uint32_t kCairn = 0x1528c;
  constexpr uint32_t kHelmet = 0x5b27d;
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p, kCairn, kHelmet);
  const auto fatesOf = [&](Networking::UserId user) {
    size_t n = 0;
    for (auto& m : p.Messages()) {
      auto fate = dynamic_cast<ActorFateMessage*>(m.message.get());
      if (m.userId != user || !fate) {
        continue;
      }
      n += static_cast<size_t>(std::count_if(
        fate->fates.begin(), fate->fates.end(),
        [&](const ActorFateMessage::Fate& f) { return f.refrId == kHelmet; }));
    }
    return n;
  };

  {
    LogCapture log;
    Reset(p, 0, epoch, kHelmet);
    INFO(log.Text());
    REQUIRE(fatesOf(0) == 1);
    REQUIRE(fatesOf(1) == 1);
  }

  // the same grant: nothing rolled, nothing sent
  p.Messages().clear();
  Reset(p, 0, epoch, kHelmet);
  REQUIRE(fatesOf(0) == 0);
  REQUIRE(fatesOf(1) == 0);

  Leave(p);
}

namespace {
// Whiterun's crime faction CrimeFactionWhiterun 0x267ea, whose jail marker's
// teleport lands in WhiterunDragonsreachBasement 0x4a376, and a cell door
// there, 0xa7618 (DOOR WRJailDoor01, its own XLOC: level 50, key 0x5aec4)
constexpr uint32_t kWhiterunCrime = 0x267ea;
constexpr uint32_t kWhiterunJail = 0x4a376;
constexpr uint32_t kCellDoor = 0xa7618;

void Arrested(PartOne& p, Networking::UserId user, uint32_t faction)
{
  DoMessage(p, user,
            nlohmann::json{ { "t", MsgType::Arrest },
                            { "faction", faction },
                            { "days", 1 } });
}
}

TEST_CASE("An arrested player's game's reset of a door in its jail cell, "
          "which nobody hosts, returns the door's lock to the game files' "
          "lock inside its arrest's window; another player's report of it is "
          "refused",
          "[ReferenceReset][Jail][espm]")
{
  PartOne& p = GetPartOne();
  const NiPoint3 street{ 22000.f, -2000.f, -2400.f };
  DoConnect(p, 0);
  p.CreateActor(kHostActor, street, 0, kWhiterunCell);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  p.CreateActor(kGuestActor, street, 0, kWhiterunCell);
  p.SetUserActor(1, kGuestActor);
  REQUIRE_FALSE(p.GetCellHost(kWhiterunJail).hosted);

  // the door as an earlier prisoner's pick left it on the record
  auto& door = p.worldState.GetFormAt<MpObjectReference>(kCellDoor);
  MpChangeFormREFR::Lock picked;
  picked.level = 50;
  picked.key = 0x5aec4;
  picked.locked = false;
  picked.broken = 10;
  door.SetLock(picked);
  REQUIRE(door.LockRecorded());

  // the arrest moves the host's player into the jail, and its engine's
  // forced reset of the cell reports the door's reset before any grant of
  // the cell (epoch 0: its game hosts no cell there)
  Arrested(p, 0, kWhiterunCrime);
  REQUIRE(p.worldState.GetFormAt<MpActor>(kHostActor).GetCrimeRecord().jail);

  {
    LogCapture log;
    // the other player holds no arrest there: refused, the record stands
    Reset(p, 1, 0, kCellDoor);
    INFO(log.Text());
    REQUIRE(door.LockRecorded());
  }
  {
    LogCapture log;
    Reset(p, 0, 0, kCellDoor);
    INFO(log.Text());
    // the game files' lock (XLOC: level 50, its key), locked, on the record
    const auto lock = door.GetChangeForm().lock;
    REQUIRE(lock.has_value());
    REQUIRE(lock->locked);
    REQUIRE(lock->level == 50);
  }

  Leave(p);
}

TEST_CASE("An arrested player's game's reset of a door in its jail cell "
          "shuts the door's open record: the reset pass shut the door on its "
          "game, and an open record applied to it again would open it",
          "[ReferenceReset][Jail][espm]")
{
  PartOne& p = GetPartOne();
  const NiPoint3 street{ 22000.f, -2000.f, -2400.f };
  DoConnect(p, 0);
  p.CreateActor(kHostActor, street, 0, kWhiterunCell);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  p.CreateActor(kGuestActor, street, 0, kWhiterunCell);
  p.SetUserActor(1, kGuestActor);
  REQUIRE_FALSE(p.GetCellHost(kWhiterunJail).hosted);

  // the door as an earlier prisoner left it on the record: opened
  auto& door = p.worldState.GetFormAt<MpObjectReference>(kCellDoor);
  door.SetOpen(true);
  REQUIRE(door.IsOpen());

  Arrested(p, 0, kWhiterunCrime);
  REQUIRE(p.worldState.GetFormAt<MpActor>(kHostActor).GetCrimeRecord().jail);
  {
    LogCapture log;
    Reset(p, 0, 0, kCellDoor);
    INFO(log.Text());
    REQUIRE_FALSE(door.IsOpen());
  }

  Leave(p);
}

TEST_CASE("An arrested player's game's reset of a door in a jail cell "
          "another player's game runs shuts its open record and returns its "
          "lock to the game files' lock, and takes nothing else of the "
          "cell's reset",
          "[ReferenceReset][Jail][espm]")
{
  PartOne& p = GetPartOne();
  // the world's locks on, so the record and the game files' lock are read
  p.worldState.locksEnabled = true;
  const NiPoint3 street{ 22000.f, -2000.f, -2400.f };
  auto& door = p.worldState.GetFormAt<MpObjectReference>(kCellDoor);
  // the prisoner out on the street, the other player in the jail, its host
  DoConnect(p, 0);
  p.CreateActor(kHostActor, street, 0, kWhiterunCell);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  const NiPoint3 inJail = door.GetPos() + NiPoint3{ 100.f, 0.f, 0.f };
  p.CreateActor(kGuestActor, inJail, 0, kWhiterunJail);
  p.SetUserActor(1, kGuestActor);
  auto& jailer = p.worldState.GetFormAt<MpActor>(kGuestActor);
  jailer.SetPos(inJail);
  jailer.ForceSubscriptionsUpdate();
  const auto past = NowMs() + skymp::rules::host_grace_ms() + 2'000;
  p.TickCellHosts(past);
  Loaded(p, 1, kWhiterunJail, true);
  p.TickCellHosts(past);
  REQUIRE(p.GetCellHost(kWhiterunJail).hosted);
  REQUIRE(p.GetCellHost(kWhiterunJail).player == kGuestActor);

  // the door as a prisoner left it: its lock picked, the door opened
  MpChangeFormREFR::Lock picked;
  picked.level = 50;
  picked.key = 0x5aec4;
  picked.locked = false;
  picked.broken = 10;
  door.SetLock(picked);
  door.SetOpen(true);
  REQUIRE(door.IsOpen());
  REQUIRE(door.GetLock().has_value());
  REQUIRE_FALSE(door.GetLock()->locked);

  // the arrest's forced reset ran on the prisoner's own game, which hosts
  // nothing there: its report names no epoch
  Arrested(p, 0, kWhiterunCrime);
  REQUIRE(p.worldState.GetFormAt<MpActor>(kHostActor).GetCrimeRecord().jail);
  {
    LogCapture log;
    Reset(p, 0, 0, kCellDoor);
    INFO(log.Text());
    REQUIRE_FALSE(door.IsOpen());
    REQUIRE(door.GetLock().has_value());
    // the game files' lock (XLOC: level 50, its key), locked, on the record
    // so the jail's host's game is sent it
    REQUIRE(door.GetLock()->locked);
    REQUIRE(door.GetLock()->level == 50);
    REQUIRE(door.LockRecorded());
    // no grant's reset: the cell's host's own reset of the door is still
    // taken at its epoch
    REQUIRE(p.GetResetEpoch(kCellDoor) == 0);
  }

  Leave(p);
}

TEST_CASE("An arrested player's game that hosts its jail cell, reporting a "
          "door's reset, returns the door's lock to the game files' lock and "
          "sends it to every game that holds the door, its own among them: "
          "the record served at its grant can reach its engine after its "
          "reset pass relocked the door",
          "[ReferenceReset][Jail][espm]")
{
  PartOne& p = GetPartOne();
  p.worldState.locksEnabled = true;
  const NiPoint3 street{ 22000.f, -2000.f, -2400.f };
  auto& door = p.worldState.GetFormAt<MpObjectReference>(kCellDoor);
  // the other player out on the street; the prisoner in the jail, its host
  DoConnect(p, 0);
  p.CreateActor(kHostActor, street, 0, kWhiterunCell);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  const NiPoint3 inJail = door.GetPos() + NiPoint3{ 100.f, 0.f, 0.f };
  p.CreateActor(kGuestActor, inJail, 0, kWhiterunJail);
  p.SetUserActor(1, kGuestActor);
  auto& prisoner = p.worldState.GetFormAt<MpActor>(kGuestActor);
  prisoner.SetPos(inJail);
  prisoner.ForceSubscriptionsUpdate();
  const auto past = NowMs() + skymp::rules::host_grace_ms() + 2'000;
  p.TickCellHosts(past);
  Loaded(p, 1, kWhiterunJail, true);
  p.TickCellHosts(past);
  REQUIRE(p.GetCellHost(kWhiterunJail).hosted);
  REQUIRE(p.GetCellHost(kWhiterunJail).player == kGuestActor);

  // the door as an escape left it: its lock picked, the door opened
  MpChangeFormREFR::Lock picked;
  picked.level = 50;
  picked.key = 0x5aec4;
  picked.locked = false;
  picked.broken = 10;
  door.SetLock(picked);
  door.SetOpen(true);
  REQUIRE_FALSE(door.GetLock()->locked);

  // re-arrested into it: its own engine's forced reset reports the door,
  // the pass having run before the grant (epoch 0)
  Arrested(p, 1, kWhiterunCrime);
  REQUIRE(prisoner.GetCrimeRecord().jail);
  p.Messages().clear();
  {
    LogCapture log;
    Reset(p, 1, 0, kCellDoor);
    INFO(log.Text());
    REQUIRE_FALSE(door.IsOpen());
    // the game files' lock (XLOC: level 50, its key), locked, on the record
    REQUIRE(door.LockRecorded());
    REQUIRE(door.GetLock()->locked);
    REQUIRE(door.GetLock()->level == 50);
  }
  // and sent to the reporter's own game, after anything served before
  bool sentLocked = false;
  for (auto& m : p.Messages()) {
    auto prop = dynamic_cast<UpdatePropertyMessage*>(m.message.get());
    if (m.userId == 1 && prop && prop->propName == "lock") {
      const auto lock = nlohmann::json::parse(prop->dataDump);
      sentLocked = lock.is_object() && lock.value("locked", false);
    }
  }
  REQUIRE(sentLocked);

  Leave(p);
}
