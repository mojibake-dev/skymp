#include "TestUtils.hpp"
#include <catch2/catch_all.hpp>
#include <memory>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>
#include <sstream>
#include <string>

#include "ActionListener.h"
#include "ActorValueRecord.h"
#include "HitMessage.h"

PartOne& GetPartOne();
using namespace std::chrono_literals;

// whether a hit was blocked, and the share of
// its damage the block stops, are the server's (wire-rules block): the
// target's recorded block and its facing, a shield for an arrow, the game's
// formula; the attacker's own verdict
// is not read. Skyrim.esm: ArmorIronShield 0x12EB6 (BOD2 0x200, the shield's
// slot; rating 20), IronSword 0x12EB7, LongBow 0x3B562. Each hit carries its
// hitter's engine's number for it, 25, no share of it blocked there
// (ADR-093), against the target's recorded 250.
namespace {
constexpr uint32_t kAggressor = 0xff000000;
constexpr uint32_t kTarget = 0xff000001;
constexpr uint32_t kIronSword = 0x00012eb7;
constexpr uint32_t kIronShield = 0x00012eb6;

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

// The aggressor (user 0) at the origin facing north with an Iron Sword; the
// target (user 1) 100 units north facing it, its health 250 and its Block
// 15 recorded, an Iron Shield in its left hand when `shield`
MpActor& Pair(PartOne& p, bool shield)
{
  DoConnect(p, 0);
  DoConnect(p, 1);
  p.CreateActor(kAggressor, { 0, 0, 0 }, 0, 0x3c);
  p.SetUserActor(0, kAggressor);
  p.CreateActor(kTarget, { 0, 100, 0 }, 0, 0x3c);
  p.SetUserActor(1, kTarget);
  auto& aggressor = p.worldState.GetFormAt<MpActor>(kAggressor);
  aggressor.AddItem(kIronSword, 1);
  Equipment eq;
  eq.inv.entries.push_back(Inventory::Entry(kIronSword, 1, Worn(false)));
  aggressor.SetEquipment(eq);

  auto& target = p.worldState.GetFormAt<MpActor>(kTarget);
  target.SetAngle({ 0.f, 0.f, 180.f });
  ActorValueRecord record;
  record.bases = { { 9, 15.f }, { 24, 250.f } };
  REQUIRE(target.SetActorValueRecord(record));
  if (shield) {
    target.AddItem(kIronShield, 1);
    Equipment teq;
    teq.inv.entries.push_back(Inventory::Entry(kIronShield, 1, Worn(true)));
    target.SetEquipment(teq);
  }
  return target;
}

float Health(MpActor& target)
{
  return target.GetChangeForm().actorValues.healthPercentage;
}

// a sword hit as the aggressor's game reports it, with its own verdict
void Hit(PartOne& p, bool claimsBlocked)
{
  RawMessageData raw;
  raw.userId = 0;
  HitMessage hit;
  hit.data.aggressor = 0x14;
  hit.data.target = kTarget;
  hit.data.source = kIronSword;
  hit.data.damage = 25.f; // the hitter's engine's number (ADR-093)
  hit.data.isHitBlocked = claimsBlocked;
  p.GetActionListener().OnHit(raw, hit);
}

void Leave(PartOne& p)
{
  p.DestroyActor(kTarget);
  p.DestroyActor(kAggressor);
  DoDisconnect(p, 1);
  DoDisconnect(p, 0);
}

// the server's verdict, as it logs one that differs from the attacker's
// game's
struct LogCapture
{
  std::shared_ptr<spdlog::logger> old = spdlog::default_logger();
  std::ostringstream oss;
  LogCapture()
  {
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(oss);
    auto logger = std::make_shared<spdlog::logger>("blocking-test", sink);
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

constexpr const char* kServerBlocks =
  "blocked false in the attacker's game, true by the server's records";
constexpr const char* kServerDoesNot =
  "blocked true in the attacker's game, false by the server's records";
}

// ADR-093: the damage is the hitter's engine's
// number; the block is the victim's own, from the server's records of the
// victim's game (what scripts hear, OnHit's abHitBlocked, and the share its
// block stops), logged where the attacker's game saw otherwise

TEST_CASE("A blocker facing its attacker is blocked by the server's records, "
          "and its own shield stops the game's share of the hit",
          "[Blocking][espm]")
{
  PartOne& p = GetPartOne();
  auto& target = Pair(p, true);
  target.SetIsBlockActive(true);
  LogCapture log;

  Hit(p, false);
  REQUIRE(log.Has(kServerBlocks));
  REQUIRE(Health(target) == Catch::Approx(1.f - 12.525f / 250.f));
  Leave(p);
}

TEST_CASE("A blocker hit from behind is not blocked by the server's records, "
          "whatever the attacker's game says",
          "[Blocking][espm]")
{
  PartOne& p = GetPartOne();
  auto& target = Pair(p, true);
  target.SetIsBlockActive(true);
  target.SetAngle({ 0.f, 0.f, 0.f });
  LogCapture log;

  Hit(p, true);
  REQUIRE(log.Has(kServerDoesNot));
  REQUIRE(Health(target) == Catch::Approx(1.f - 25.f / 250.f));
  Leave(p);
}

TEST_CASE("A target not blocking is not blocked, whatever the attacker's "
          "game says",
          "[Blocking][espm]")
{
  PartOne& p = GetPartOne();
  auto& target = Pair(p, true);
  LogCapture log;

  Hit(p, true);
  REQUIRE(log.Has(kServerDoesNot));
  REQUIRE(Health(target) == Catch::Approx(1.f - 25.f / 250.f));
  Leave(p);
}

TEST_CASE("A block with a weapon is blocked by the server's records too, "
          "and stops the weapon formula's share",
          "[Blocking][espm]")
{
  PartOne& p = GetPartOne();
  auto& target = Pair(p, false);
  target.SetIsBlockActive(true);
  LogCapture log;

  Hit(p, false);
  REQUIRE(log.Has(kServerBlocks));
  REQUIRE(Health(target) == Catch::Approx(1.f - 17.07125f / 250.f));
  Leave(p);
}
