#include "TestUtils.hpp"
#include <catch2/catch_all.hpp>
#include <chrono>
#include <memory>
#include <optional>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>
#include <sstream>
#include <string>

#include "ActionListener.h"
#include "ActorValueRecord.h"
#include "HitMessage.h"
#include "PlayerBowShotMessage.h"

PartOne& GetPartOne();
using namespace std::chrono_literals;

// ADR-093: a weapon hit's damage is the number the
// engine that registered the hit computed (its HitData.totalDamage, with the
// draw, the power and sneak multipliers and the perks already in it), carried
// on OnHit and recorded by the server, which checks that the hit happened and
// never computes a number of its own. The block is the victim's own: the
// share of the hit the hitter's engine saw blocked, carried beside the
// number, is taken back out and the share the victim's own block stops (the
// server's records of the victim's game) applied
namespace {
constexpr uint32_t kAggressor = 0xff000000;
constexpr uint32_t kTarget = 0xff000001;
constexpr uint32_t kIronSword = 0x00012eb7;
constexpr uint32_t kIronShield = 0x00012eb6;
constexpr uint32_t kLongBow = 0x0003b562;
constexpr uint32_t kIronArrow = 0x0001397d;
constexpr float kTargetHealth = 250.f;

Inventory::ExtraData Worn(bool left)
{
  Inventory::ExtraData extra;
  if (left) {
    extra.wornLeft = true;
  } else {
    extra.worn_ = true;
  }
  return extra;
}

// two players a step apart, the target facing the aggressor, the target's
// base health its record's 250; the aggressor holds `weapon` (and arrows
// for a bow), the target a shield when asked
MpActor& Pair(PartOne& p, uint32_t weapon, bool shield = false)
{
  DoConnect(p, 0);
  DoConnect(p, 1);
  p.CreateActor(kAggressor, { 0, 0, 0 }, 0, 0x3c);
  p.SetUserActor(0, kAggressor);
  p.CreateActor(kTarget, { 0, 100, 0 }, 0, 0x3c);
  p.SetUserActor(1, kTarget);
  auto& aggressor = p.worldState.GetFormAt<MpActor>(kAggressor);
  aggressor.AddItem(weapon, 1);
  Equipment eq;
  eq.inv.entries.push_back(Inventory::Entry(weapon, 1, Worn(false)));
  if (weapon == kLongBow) {
    aggressor.AddItem(kIronArrow, 10);
    eq.inv.entries.push_back(Inventory::Entry(kIronArrow, 10, Worn(false)));
  }
  aggressor.SetEquipment(eq);

  auto& target = p.worldState.GetFormAt<MpActor>(kTarget);
  target.SetAngle({ 0.f, 0.f, 180.f });
  ActorValueRecord record;
  record.bases = { { 9, 15.f }, { 24, kTargetHealth } };
  REQUIRE(target.SetActorValueRecord(record));
  if (shield) {
    target.AddItem(kIronShield, 1);
    Equipment teq;
    teq.inv.entries.push_back(Inventory::Entry(kIronShield, 1, Worn(true)));
    target.SetEquipment(teq);
  }
  return target;
}

struct Claims
{
  bool power = false;
  bool sneak = false;
  bool blocked = false;
};

void Hit(PartOne& p, uint32_t weapon, std::optional<float> damage,
         Claims claims = {}, std::optional<float> blockedShare = std::nullopt)
{
  auto& aggressor = p.worldState.GetFormAt<MpActor>(kAggressor);
  aggressor.SetLastHitTime(kTarget, std::chrono::steady_clock::now() - 10s);
  RawMessageData raw;
  raw.userId = 0;
  HitMessage hit;
  hit.data.aggressor = 0x14;
  hit.data.target = kTarget;
  hit.data.source = weapon;
  hit.data.isPowerAttack = claims.power;
  hit.data.isSneakAttack = claims.sneak;
  hit.data.isHitBlocked = claims.blocked;
  hit.data.damage = damage;
  hit.data.blockedShare = blockedShare;
  p.GetActionListener().OnHit(raw, hit);
}

void Shoot(PartOne& p, float power)
{
  RawMessageData raw;
  raw.userId = 0;
  PlayerBowShotMessage shot;
  shot.idx = p.serverState.ActorByUser(raw.userId)->GetIdx();
  shot.weaponId = kLongBow;
  shot.ammoId = kIronArrow;
  shot.power = power;
  shot.aimAngle = 0.125f;
  shot.aimHeading = 1.5f;
  p.GetActionListener().OnPlayerBowShot(raw, shot);
}

float Health(MpActor& target)
{
  return target.GetChangeForm().actorValues.healthPercentage;
}

void Leave(PartOne& p)
{
  p.DestroyActor(kTarget);
  p.DestroyActor(kAggressor);
  DoDisconnect(p, 1);
  DoDisconnect(p, 0);
}

struct LogCapture
{
  std::shared_ptr<spdlog::logger> old = spdlog::default_logger();
  std::ostringstream oss;
  LogCapture()
  {
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(oss);
    auto logger = std::make_shared<spdlog::logger>("hit-number-test", sink);
    logger->set_pattern("%v");
    logger->set_level(spdlog::level::info);
    spdlog::set_default_logger(logger);
  }
  ~LogCapture() { spdlog::set_default_logger(old); }
  bool Has(const std::string& text) const
  {
    return oss.str().find(text) != std::string::npos;
  }
};
}

TEST_CASE("A sword hit takes from its target the damage the hitter's engine "
          "computed",
          "[HitNumber][espm]")
{
  PartOne& p = GetPartOne();
  auto& target = Pair(p, kIronSword);

  Hit(p, kIronSword, 10.f);
  REQUIRE(Health(target) == Catch::Approx(1.f - 10.f / kTargetHealth));
  Leave(p);
}

TEST_CASE("A power attack and a sneak attack take the engine's number, which "
          "holds their multipliers; a claim the server did not see is logged "
          "and the number stands",
          "[HitNumber][espm]")
{
  PartOne& p = GetPartOne();
  auto& target = Pair(p, kIronSword);
  LogCapture log;

  Claims claims;
  claims.power = true;
  claims.sneak = true;
  Hit(p, kIronSword, 30.f, claims);
  REQUIRE(Health(target) == Catch::Approx(1.f - 30.f / kTargetHealth));
  REQUIRE(log.Has("E_HIT_POWER"));
  REQUIRE(log.Has("E_HIT_SNEAK"));
  Leave(p);
}

TEST_CASE("An arrow takes the engine's number, which holds the shot's draw",
          "[HitNumber][espm]")
{
  PartOne& p = GetPartOne();
  auto& target = Pair(p, kLongBow);

  Shoot(p, 0.5f);
  Hit(p, kLongBow, 20.f);
  REQUIRE(Health(target) == Catch::Approx(1.f - 20.f / kTargetHealth));
  Leave(p);
}

// the share of a hit the target's Iron Shield lets through at its recorded
// Block 15, by the server's block rule (BlockingTest's shield case: 12.525
// of 25)
constexpr float kShieldLets = 12.525f / 25.f;

TEST_CASE("A hit its hitter's engine saw blocked, on a victim the server's "
          "records show not blocking, takes the whole hit",
          "[HitNumber][espm]")
{
  PartOne& p = GetPartOne();
  auto& target = Pair(p, kIronSword, true);

  Claims claims;
  claims.blocked = true;
  // a hit of 40, a quarter of it blocked in the hitter's engine
  Hit(p, kIronSword, 30.f, claims, 0.25f);
  REQUIRE(Health(target) == Catch::Approx(1.f - 40.f / kTargetHealth));
  Leave(p);
}

TEST_CASE("A hit its hitter's engine saw unblocked, on a victim blocking by "
          "the server's records, takes the share the victim's own block lets "
          "through",
          "[HitNumber][espm]")
{
  PartOne& p = GetPartOne();
  auto& target = Pair(p, kIronSword, true);
  target.SetIsBlockActive(true);

  Hit(p, kIronSword, 40.f);
  REQUIRE(Health(target) ==
          Catch::Approx(1.f - 40.f * kShieldLets / kTargetHealth));
  Leave(p);
}

TEST_CASE("A hit both games saw blocked takes the victim's own block in place "
          "of its hitter's engine's",
          "[HitNumber][espm]")
{
  PartOne& p = GetPartOne();
  auto& target = Pair(p, kIronSword, true);
  target.SetIsBlockActive(true);

  Claims claims;
  claims.blocked = true;
  Hit(p, kIronSword, 30.f, claims, 0.25f);
  REQUIRE(Health(target) ==
          Catch::Approx(1.f - 40.f * kShieldLets / kTargetHealth));
  Leave(p);
}

TEST_CASE("A hit its hitter's engine saw wholly blocked keeps its number, "
          "which holds nothing to take the block back out of, and is logged",
          "[HitNumber][espm]")
{
  PartOne& p = GetPartOne();
  auto& target = Pair(p, kIronSword, true);
  LogCapture log;

  Claims claims;
  claims.blocked = true;
  Hit(p, kIronSword, 0.f, claims, 1.f);
  REQUIRE(Health(target) == 1.f);
  REQUIRE(log.Has("E_HIT_WHOLE_BLOCK"));
  Leave(p);
}

TEST_CASE("A weapon hit with no number from the hitter's engine takes nothing",
          "[HitNumber][espm]")
{
  PartOne& p = GetPartOne();
  auto& target = Pair(p, kIronSword);
  LogCapture log;

  Hit(p, kIronSword, std::nullopt);
  REQUIRE(Health(target) == 1.f);
  REQUIRE(log.Has("E_HIT_NO_NUMBER"));
  Leave(p);
}
