#include "ActorValueRecord.h"
#include "MsgType.h"
#include "TestUtils.hpp"
#include <algorithm>
#include <catch2/catch_all.hpp>

PartOne& GetPartOne();

// A player's perks and actor values reach the games that show its figure,
// named by the player's id, so its figure there holds them (ADR-094): with
// the figure when a game gets it, and at each change; the player's own game
// gets its own, unnamed, as before.
namespace {
// one actor per test case: the test server is shared
constexpr uint32_t kLateHolder = 0xff000fd1;
constexpr uint32_t kLateViewer = 0xff000fd2;
constexpr uint32_t kHolder = 0xff000fd3;
constexpr uint32_t kViewer = 0xff000fd4;
constexpr uint32_t kOffHolder = 0xff000fd5;
constexpr uint32_t kOffViewer = 0xff000fd6;
constexpr uint32_t kTamriel = 0x0000003c;
constexpr uint32_t kArmsman = 0xbabe4;
constexpr uint32_t kArmsman20 = 0x79343;
constexpr uint8_t kSneak = 15; // ActorValue::kSneak

// a player standing at the origin, its record holding one perk and its Sneak
MpActor& Enter(PartOne& p, Networking::UserId user, uint32_t actorId)
{
  DoConnect(p, user);
  p.CreateActor(actorId, { 0, 0, 0 }, 0, kTamriel);
  p.SetUserActor(user, actorId);
  auto& actor = p.worldState.GetFormAt<MpActor>(actorId);
  ActorValueRecord record;
  record.level = 21;
  record.bases.push_back({ kSneak, 62.f });
  record.perks = { kArmsman };
  actor.SetActorValueRecord(record);
  return actor;
}

// the messages of type `t` that `user` got since the last clear
std::vector<nlohmann::json> Got(PartOne& p, Networking::UserId user, MsgType t)
{
  std::vector<nlohmann::json> out;
  for (auto& m : p.Messages()) {
    if (m.userId == user && m.j["t"] == t) {
      out.push_back(m.j);
    }
  }
  return out;
}

bool Names(const nlohmann::json& j, uint32_t actorId)
{
  return j.contains("actor") && j["actor"].get<uint32_t>() == actorId;
}

bool HasSneak(const nlohmann::json& j, float base)
{
  return std::any_of(j["bases"].begin(), j["bases"].end(), [&](auto& b) {
    return b["av"].template get<int>() == kSneak &&
      b["base"].template get<float>() == base;
  });
}

void Leave(PartOne& p, Networking::UserId user, uint32_t actorId)
{
  DoDisconnect(p, user);
  p.DestroyActor(actorId);
}
}

TEST_CASE("A game that gets a player's figure later gets that player's perks "
          "and actor values with it, naming the player",
          "[FigurePerks]")
{
  PartOne& p = GetPartOne();
  p.SetPerksEnabled(true);
  Enter(p, 0, kLateHolder);

  DoConnect(p, 1);
  p.CreateActor(kLateViewer, { 0, 0, 0 }, 0, kTamriel);
  p.Messages().clear();
  p.SetUserActor(1, kLateViewer);

  const auto perks = Got(p, 1, MsgType::PerkState);
  REQUIRE(std::count_if(perks.begin(), perks.end(), [](auto& j) {
            return Names(j, kLateHolder) &&
              j["perks"] == std::vector<uint32_t>{ kArmsman };
          }) == 1);
  const auto values = Got(p, 1, MsgType::ActorValues);
  REQUIRE(std::count_if(values.begin(), values.end(), [](auto& j) {
            return Names(j, kLateHolder) && HasSneak(j, 62.f);
          }) == 1);

  Leave(p, 1, kLateViewer);
  Leave(p, 0, kLateHolder);
  p.SetPerksEnabled(false);
}

TEST_CASE("A player's changed perks and skill bases reach every game that "
          "shows its figure, naming it, and its own game gets its own "
          "unnamed",
          "[FigurePerks]")
{
  PartOne& p = GetPartOne();
  p.SetPerksEnabled(true);
  auto& holder = Enter(p, 0, kHolder);
  Enter(p, 1, kViewer);
  p.Messages().clear();

  auto picked = *holder.GetActorValueRecord();
  picked.perks = { kArmsman20, kArmsman };
  holder.SetActorValueRecord(picked);
  holder.SendPerkState();
  const auto seen = Got(p, 1, MsgType::PerkState);
  REQUIRE(std::count_if(seen.begin(), seen.end(), [](auto& j) {
            return Names(j, kHolder) &&
              j["perks"] == std::vector<uint32_t>{ kArmsman20, kArmsman };
          }) == 1);
  const auto own = Got(p, 0, MsgType::PerkState);
  REQUIRE(own.size() == 1);
  REQUIRE_FALSE(own[0].contains("actor"));

  p.Messages().clear();
  auto record = *holder.GetActorValueRecord();
  record.bases = { { kSneak, 70.f } };
  holder.SetActorValueRecord(record);
  const auto values = Got(p, 1, MsgType::ActorValues);
  REQUIRE(std::count_if(values.begin(), values.end(), [](auto& j) {
            return Names(j, kHolder) && HasSneak(j, 70.f);
          }) == 1);

  Leave(p, 1, kViewer);
  Leave(p, 0, kHolder);
  p.SetPerksEnabled(false);
}

TEST_CASE("With perks off no player's perks reach the games that show its "
          "figure",
          "[FigurePerks]")
{
  PartOne& p = GetPartOne();
  p.SetPerksEnabled(false);
  Enter(p, 0, kOffHolder);

  DoConnect(p, 1);
  p.CreateActor(kOffViewer, { 0, 0, 0 }, 0, kTamriel);
  p.Messages().clear();
  p.SetUserActor(1, kOffViewer);
  const auto perks = Got(p, 1, MsgType::PerkState);
  REQUIRE(std::none_of(perks.begin(), perks.end(),
                       [](auto& j) { return Names(j, kOffHolder); }));

  Leave(p, 1, kOffViewer);
  Leave(p, 0, kOffHolder);
}
