#include "ActionListener.h"
#include "HitMessage.h"
#include "TestUtils.hpp"
#include "libespm/Loader.h"
#include "libespm/RACE.h"
#include "wire_bridge_cxx/rules.h"
#include <catch2/catch_all.hpp>
#include <chrono>
#include <memory>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>
#include <sstream>
#include <string>
#include <thread>

#include "libespm/Convert.h"
#include "libespm/MOVT.h"
#include "libespm/RACE.h"

PartOne& GetPartOne();

// ADR-096: a melee hit counts when the attacker's game registers it and the
// defender, placed where the reporting game saw it (its recorded positions
// rewound by that game's measured round trip and its figures' smoothing,
// the server setting hitInterpolationMs), stands within the attacker's
// reach, one rule for an NPC's hit and a player's. The defender's engine is
// not asked to detect the hit.
namespace {
constexpr uint32_t kTamriel = 0x3c;
constexpr uint32_t kC1 = 0xff000f71;
constexpr uint32_t kC2 = 0xff000f72;
// Riverwood's Sigrid (unit/NpcExists.cpp), loaded by a host's sighting as
// CellHostTest loads her
constexpr uint32_t kSigrid = 0x13483;
const NiPoint3 kSigridPos{ 24063.7f, -45204.2f, -40.6f };
const NiPoint3 kLanding{ 17225.f, -47204.f, -128.f };
constexpr uint32_t kIronSword = 0x00012eb7;
// MAG_EnchDraugrSwordFrost01 (Skyrim.esm 5bf0c), Bleak Falls' boss's
// sword, enchanted with frost
constexpr uint32_t kFrostSword = 0x0005bf0c;
// Bleak Falls' boss, a leveled draugr: its base LvlDraugrAmbushBossMale
// (b7989) carries FoxRace as a placeholder, and its template
// LvlDraugrBossMale (b7988) is a leveled pick, rolled at random
constexpr uint32_t kBoss = 0x0009bcd6;
constexpr uint32_t kBossBaseRace = 0x00109c7c;
// Whiterun's cow (unit/NpcExists.cpp), a creature: its race is not playable
constexpr uint32_t kCow = 0x0010ebaf;
const uint32_t kWhiterun = ToUnderlying(Constants::kWhiterunCell);
// the unarmed source (WEAP 0x1F4), a creature's attack
constexpr uint32_t kUnarmed = 0x000001f4;

const auto kWorn = [] {
  Inventory::ExtraData extra;
  extra.worn_ = true;
  return extra;
}();

MpActor& Player(PartOne& p, Networking::UserId user, uint32_t id,
                const NiPoint3& pos)
{
  DoConnect(p, user);
  p.CreateActor(id, pos, 0, kTamriel);
  p.SetUserActor(user, id);
  return p.worldState.GetFormAt<MpActor>(id);
}

void Arm(MpActor& actor, uint32_t weapon)
{
  if (!actor.GetInventory().HasItem(weapon)) {
    actor.AddItem(weapon, 1);
  }
  Equipment eq;
  eq.inv.entries.push_back(Inventory::Entry(weapon, 1, kWorn));
  actor.SetEquipment(eq);
}

// c1 hosts Riverwood's cell and has sighted Sigrid; c2 stands far north of
// her
MpActor& HostedSigrid(PartOne& p)
{
  p.worldState.npcEnabled = true;
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kSigrid) == nullptr);
  Player(p, 0, kC1, kLanding);
  Player(p, 1, kC2, kSigridPos + NiPoint3{ 0.f, 2000.f, 0.f });
  const auto cell = p.worldState.CellOf(kTamriel, kSigridPos);
  REQUIRE(cell.has_value());
  DoMessage(p, 0,
            nlohmann::json{ { "t", MsgType::CellLoaded },
                            { "cell", *cell },
                            { "loaded", true } });
  REQUIRE(p.GetCellHost(*cell).player == kC1);
  DoMessage(p, 0,
            nlohmann::json{
              { "t", MsgType::ActorSightings },
              { "sightings",
                nlohmann::json::array({ nlohmann::json{
                  { "refrId", kSigrid },
                  { "worldOrCell", kTamriel },
                  { "pos", { kSigridPos.x, kSigridPos.y, kSigridPos.z } },
                  { "rot", { 0.f, 0.f, 0.f } } } }) } });
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kSigrid) != nullptr);
  return p.worldState.GetFormAt<MpActor>(kSigrid);
}

// `aggressor`'s melee hit on `victim` as `user`'s game reports it (naming
// the aggressor as `reported`, 0x14 for that game's own player); whether it
// counts by the reach and cone rule (no E_HIT_REACH or E_HIT_CONE said),
// whatever the damage that follows
bool Hit(PartOne& p, Networking::UserId user, uint32_t aggressor,
         MpActor& victim, uint32_t weapon, uint32_t reported = 0)
{
  struct LogCapture
  {
    std::shared_ptr<spdlog::logger> old = spdlog::default_logger();
    std::ostringstream oss;
    LogCapture()
    {
      auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(oss);
      auto logger = std::make_shared<spdlog::logger>("hit-rule-test", sink);
      logger->set_pattern("%v");
      logger->set_level(spdlog::level::info);
      spdlog::set_default_logger(logger);
    }
    ~LogCapture() { spdlog::set_default_logger(old); }
  } log;
  p.worldState.GetFormAt<MpActor>(aggressor).SetLastHitTime(
    victim.GetFormId(),
    std::chrono::steady_clock::now() - std::chrono::seconds(10));
  RawMessageData raw;
  raw.userId = user;
  HitMessage hit;
  hit.data.aggressor = reported ? reported : aggressor;
  hit.data.target = victim.GetFormId();
  hit.data.source = weapon;
  p.GetActionListener().OnHit(raw, hit);
  const std::string said = log.oss.str();
  return said.find("E_HIT_REACH") == std::string::npos &&
    said.find("E_HIT_CONE") == std::string::npos;
}

void Leave(PartOne& p)
{
  p.SetRoundTripSource({});
  DoDisconnect(p, 0);
  DoDisconnect(p, 1);
  p.DestroyActor(kC1);
  p.DestroyActor(kC2);
  if (p.worldState.LookupFormByIdNoLoad(kSigrid)) {
    p.DestroyActor(kSigrid);
  }
}
}

// the round trip the server measures for user 0's game (renet's, through
// PartOne's round-trip source), the game judging the hits here; Leave clears
// it
void RoundTrip(PartOne& p, int64_t ms)
{
  p.SetRoundTripSource(
    [ms](Networking::UserId user) { return user == 0 ? ms : int64_t{ -1 }; });
}

// the player's own reports walking north from `fromY` to `toY` off
// `origin`, 50 units every 100 ms (500 units a second), the last just sent
void WalkNorth(MpActor& player, const NiPoint3& origin, float fromY, float toY)
{
  for (float y = fromY; y <= toY + 0.5f; y += 50.f) {
    player.SetPos(origin + NiPoint3{ 0.f, y, 0.f });
    if (y + 50.f <= toY + 0.5f) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  }
}

TEST_CASE("A resident's hit on a player walking out of her reach is refused "
          "when her host's game, a short round trip away, saw it already out",
          "[HitRule][espm]")
{
  auto& p = GetPartOne();
  auto& sigrid = HostedSigrid(p);
  auto& victim = p.worldState.GetFormAt<MpActor>(kC2);
  Arm(sigrid, kIronSword);
  RoundTrip(p, 50);

  // the player walks north from 5 to 405 off her: her host's game, 50 ms
  // away with its figures' smoothing, saw the player about 300 off when it
  // struck, past her sword's edge (about 190) and the 65 the walk leaves
  WalkNorth(victim, kSigridPos, 5.f, 405.f);
  REQUIRE_FALSE(Hit(p, 0, kSigrid, victim, kIronSword));
  Leave(p);
}

TEST_CASE("A resident's hit on a player whose own reports stood within her "
          "reach only before the moment her game saw is refused",
          "[HitRule][espm]")
{
  auto& p = GetPartOne();
  auto& sigrid = HostedSigrid(p);
  auto& victim = p.worldState.GetFormAt<MpActor>(kC2);
  Arm(sigrid, kIronSword);

  // in her reach, then far north and standing there well before the moment
  // her game saw (the rewind, ADR-096): a jump holds its old place only
  // until the report that ends it
  victim.SetPos(kSigridPos + NiPoint3{ 0.f, 60.f, 0.f });
  std::this_thread::sleep_for(std::chrono::milliseconds(700));
  victim.SetPos(kSigridPos + NiPoint3{ 0.f, 2000.f, 0.f });
  std::this_thread::sleep_for(std::chrono::milliseconds(700));
  victim.SetPos(kSigridPos + NiPoint3{ 0.f, 2000.f, 0.f });
  REQUIRE_FALSE(Hit(p, 0, kSigrid, victim, kIronSword));
  Leave(p);
}

TEST_CASE("A resident's hit on a player who stood 370 units from her, past "
          "her sword's edge and one report's slack, is refused",
          "[HitRule][espm]")
{
  auto& p = GetPartOne();
  auto& sigrid = HostedSigrid(p);
  auto& victim = p.worldState.GetFormAt<MpActor>(kC2);
  Arm(sigrid, kIronSword);

  // its own reports all 370 north of her, within the tolerance: past her
  // iron sword's edge (fCombatDistance times its reach 1, plus both
  // bodies' extents) and the one report's slack her own position carries
  victim.SetPos(kSigridPos + NiPoint3{ 0.f, 370.f, 0.f });
  REQUIRE_FALSE(Hit(p, 0, kSigrid, victim, kIronSword));
  Leave(p);
}

TEST_CASE("A refused hit with an enchanted weapon runs none of its "
          "enchantment on the victim",
          "[HitRule][espm]")
{
  auto& p = GetPartOne();
  auto& sigrid = HostedSigrid(p);
  auto& victim = p.worldState.GetFormAt<MpActor>(kC2);
  Arm(sigrid, kFrostSword);

  victim.SetPos(kSigridPos + NiPoint3{ 0.f, 2000.f, 0.f });
  REQUIRE_FALSE(Hit(p, 0, kSigrid, victim, kFrostSword));
  REQUIRE_FALSE(victim.HasRunningEffects());
  Leave(p);
}

TEST_CASE("Bleak Falls' boss, a leveled draugr, is judged by its template's "
          "race, not its base record's",
          "[HitRule][espm]")
{
  auto& p = GetPartOne();
  p.worldState.npcEnabled = true;
  const auto& form = p.worldState.LookupFormById(kBoss, nullptr, true);
  REQUIRE(form);
  REQUIRE(form->AsActor());
  // whichever actor the pick rolled, a draugr (DraugrRace, d53) or a dragon
  // priest (DragonPriestRace, 131ef): its race, never the base's
  // placeholder, and not playable, so the rule judges the boss a creature
  const uint32_t race = form->AsActor()->GetRaceId();
  REQUIRE(race != 0);
  REQUIRE(race != kBossBaseRace);
  REQUIRE((espm::GetData<espm::RACE>(race, &p.worldState).flags &
           espm::RACE::kPlayable) == 0);
  p.DestroyActor(kBoss);
}

TEST_CASE("A creature's hit its host reports, on a player whose own reports "
          "all stand beyond its reach, is refused",
          "[HitRule][espm]")
{
  auto& p = GetPartOne();
  p.worldState.npcEnabled = true;
  auto& cow = p.worldState.GetFormAt<MpActor>(kCow);
  const NiPoint3 cowPos = cow.GetPos();
  const auto cell = p.worldState.CellOf(cow);
  REQUIRE(cell.has_value());
  DoConnect(p, 0);
  p.CreateActor(kC1, cowPos + NiPoint3{ 100.f, 0.f, 0.f }, 0, kWhiterun);
  p.SetUserActor(0, kC1);
  DoConnect(p, 1);
  p.CreateActor(kC2, cowPos + NiPoint3{ 0.f, 2000.f, 0.f }, 0, kWhiterun);
  p.SetUserActor(1, kC2);
  DoMessage(p, 0,
            nlohmann::json{ { "t", MsgType::CellLoaded },
                            { "cell", *cell },
                            { "loaded", true } });
  REQUIRE(p.GetCellHost(*cell).player == kC1);
  auto& victim = p.worldState.GetFormAt<MpActor>(kC2);

  REQUIRE_FALSE(Hit(p, 0, kCow, victim, kUnarmed));
  Leave(p);
  p.DestroyActor(kCow);
}

TEST_CASE("A resident's hit on a player who jumped 3000 units between two "
          "reports, struck from beyond her reach, is refused",
          "[HitRule][espm]")
{
  auto& p = GetPartOne();
  auto& sigrid = HostedSigrid(p);
  auto& victim = p.worldState.GetFormAt<MpActor>(kC2);
  Arm(sigrid, kIronSword);
  RoundTrip(p, 50);

  // the player's reports 3100 north of her, then 100 north of her (a load
  // door, a teleport, a lag spike): no body covers 3000 units in 150 ms, so
  // the reports straddle a jump. Her host's game saw the player 210 ms
  // before the report came, still at 3100: no motion between the two
  // reports widens her reach to it
  victim.SetPos(kSigridPos + NiPoint3{ 0.f, 3100.f, 0.f });
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  victim.SetPos(kSigridPos + NiPoint3{ 0.f, 3100.f, 0.f });
  std::this_thread::sleep_for(std::chrono::milliseconds(150));
  victim.SetPos(kSigridPos + NiPoint3{ 0.f, 100.f, 0.f });
  std::this_thread::sleep_for(std::chrono::milliseconds(150));
  victim.SetPos(kSigridPos + NiPoint3{ 0.f, 100.f, 0.f });
  REQUIRE_FALSE(Hit(p, 0, kSigrid, victim, kIronSword));
  Leave(p);
}

TEST_CASE(
  "A resident's hit on a player walking out of her reach counts "
  "when her host's game, a long round trip away, saw it still in reach",
  "[HitRule][espm]")
{
  auto& p = GetPartOne();
  auto& sigrid = HostedSigrid(p);
  auto& victim = p.worldState.GetFormAt<MpActor>(kC2);
  Arm(sigrid, kIronSword);
  RoundTrip(p, 600);

  // the same walk, 5 to 405 off her: her host's game, 600 ms away with its
  // figures' smoothing, saw the player about 25 off when it struck, though
  // the player's latest report is 405 off
  WalkNorth(victim, kSigridPos, 5.f, 405.f);
  REQUIRE(Hit(p, 0, kSigrid, victim, kIronSword));
  Leave(p);
}

TEST_CASE("A player's hit on a player walking out of its reach counts when "
          "its game, a long round trip away, saw it still in reach",
          "[HitRule][espm]")
{
  auto& p = GetPartOne();
  // c1 at the origin facing north with an iron sword, c2 north of it
  auto& attacker = Player(p, 0, kC1, { 0.f, 0.f, 0.f });
  auto& victim = Player(p, 1, kC2, { 0.f, 3000.f, 0.f });
  Arm(attacker, kIronSword);
  RoundTrip(p, 600);

  WalkNorth(victim, { 0.f, 0.f, 0.f }, 5.f, 405.f);
  REQUIRE(Hit(p, 0, kC1, victim, kIronSword, 0x14));
  Leave(p);
}

TEST_CASE("A race's body moves at most its fastest movement type: a deer's "
          "833 units a second, and a Nord's race names none",
          "[HitRule][espm]")
{
  auto& p = GetPartOne();
  auto& browser = p.GetEspm().GetBrowser();
  espm::CompressedFieldsCache cache;
  const auto topOf = [&](uint32_t raceId) {
    const auto race = browser.LookupById(raceId);
    const auto record = espm::Convert<espm::RACE>(race.rec);
    REQUIRE(record);
    float top = 0.f;
    for (const uint32_t local : record->GetData(cache).movementTypes) {
      if (local == 0) {
        continue;
      }
      const auto movt = espm::Convert<espm::MOVT>(
        browser.LookupById(race.ToGlobalId(local)).rec);
      REQUIRE(movt);
      top = std::max(top, movt->GetData(cache).TopSpeed());
    }
    return top;
  };
  // DeerRace 0xcf89b names Deer_Default_MT, whose forward run is 833
  REQUIRE(topOf(0xcf89b) == 833.f);
  // NordRace 0x13746 names none: the engine's default types move it, and
  // the server holds it to the fastest a player's movement allows
  REQUIRE(topOf(0x13746) == 0.f);
}
