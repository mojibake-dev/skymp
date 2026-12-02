#include "ActionListener.h"
#include "Messages.h"
#include "MpChangeForms.h"
#include "SpSnippet.h"
#include "TestUtils.hpp"
#include "wire_bridge_cxx/rules.h"
#include <algorithm>
#include <catch2/catch_all.hpp>
#include <chrono>

PartOne& GetPartOne();

// A container's contents at its cell's reset (ADR-095 decision 4): the cell's
// host's engine resets the container on its own game and reports it as its
// owner's ObjectReference.Reset on the container (the one script channel,
// ADR-068); the server rolls the record again from the base's lists (R0),
// once per grant, for a base that respawns, and every game that watches the
// container hears the record. The chest is LockTest's: Bleak Falls Temple
// 0x371de's bandit chest 0x371e9 (TreasBanditChest 0x3ac21, whose DATA
// flags hold kRespawn). The players stand by it.
namespace {
using Arg = std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>;

constexpr uint32_t kHostActor = 0xff000e71;
constexpr uint32_t kGuestActor = 0xff000e72;
constexpr uint32_t kTemple = 0x371de;
constexpr uint32_t kBanditChest = 0x371e9;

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

// the host (user 0) and the guest (user 1) by the chest, the host hosting the
// temple and both games reporting it loaded; returns the grant's epoch
uint32_t Enter(PartOne& p)
{
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBanditChest);
  const NiPoint3 by = chest.GetPos() + NiPoint3{ 100.f, 0.f, 0.f };
  DoConnect(p, 0);
  p.CreateActor(kHostActor, by, 0, kTemple);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  p.CreateActor(kGuestActor, by, 0, kTemple);
  p.SetUserActor(1, kGuestActor);
  for (uint32_t id : { kHostActor, kGuestActor }) {
    auto& actor = p.worldState.GetFormAt<MpActor>(id);
    actor.SetPos(by);
    actor.ForceSubscriptionsUpdate();
  }
  const auto past = NowMs() + skymp::rules::host_grace_ms() + 2'000;
  p.TickCellHosts(past);
  Loaded(p, 0, kTemple, true);
  p.TickCellHosts(past);
  Loaded(p, 1, kTemple, true);
  REQUIRE(p.GetCellHost(kTemple).hosted);
  REQUIRE(p.GetCellHost(kTemple).player == kHostActor);
  REQUIRE(chest.GetActorListeners().size() >= 2);
  p.Messages().clear();
  return p.GetCellHost(kTemple).epoch;
}

void Leave(PartOne& p)
{
  DoDisconnect(p, 0);
  DoDisconnect(p, 1);
  p.DestroyActor(kHostActor);
  p.DestroyActor(kGuestActor);
}

// `user`'s game reports its engine's reset of the chest: the owner's
// ObjectReference.Reset on it, from the reset pass
void Reset(PartOne& p, Networking::UserId user, uint32_t epoch)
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
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

// the chest rolled from its base's lists, then emptied by a player's take
MpObjectReference& Looted(PartOne& p)
{
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBanditChest);
  chest.RelootContainer();
  REQUIRE_FALSE(chest.GetInventory().IsEmpty());
  chest.RemoveAllItems();
  REQUIRE(chest.GetInventory().IsEmpty());
  return chest;
}
}

TEST_CASE("The cell's host's Reset of the emptied bandit chest rolls its "
          "record again from its base's lists",
          "[ContentsReset][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p);
  auto& chest = Looted(p);
  // the take asked the wall-clock reloot (RemoveItems on an empty CONT)
  REQUIRE(chest.GetNextRelootMoment() != nullptr);

  Reset(p, 0, epoch);
  REQUIRE_FALSE(chest.GetInventory().IsEmpty());
  // the reset's roll stands for the hour's: no second roll on top of it
  REQUIRE(chest.GetNextRelootMoment() == nullptr);

  // a second report in the same grant rolls nothing: the bound against a
  // host rolling the same loot again and again
  chest.RemoveAllItems();
  REQUIRE(chest.GetInventory().IsEmpty());
  Reset(p, 0, epoch);
  REQUIRE(chest.GetInventory().IsEmpty());

  Leave(p);
}

TEST_CASE("Every game that watches the chest is sent its rolled contents",
          "[ContentsReset][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch = Enter(p);
  auto& chest = Looted(p);
  p.Messages().clear();

  Reset(p, 0, epoch);
  REQUIRE_FALSE(chest.GetInventory().IsEmpty());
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

TEST_CASE("A container whose base does not respawn is not rolled again, and "
          "one that does is rolled again once per grant",
          "[ContentsReset]")
{
  // 0 roll, 1 rolled at this grant already, 2 a base that does not respawn
  REQUIRE(skymp::rules::contents_reset(false, 0, 3) == 2);
  REQUIRE(skymp::rules::contents_reset(true, 0, 3) == 0);
  REQUIRE(skymp::rules::contents_reset(true, 3, 3) == 1);
  REQUIRE(skymp::rules::contents_reset(true, 3, 4) == 0);
}
