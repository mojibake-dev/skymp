#include "LeveledListUtils.h"
#include "PartOne.h"
#include "TestUtils.hpp"
#include "ZoneLevel.h"
#include "libespm/Loader.h"
#include "libespm/espm.h"
#include <catch2/catch_all.hpp>
#include <set>

PartOne& GetPartOne();
extern espm::Loader& GetEspmLoader();

// An actor placed in an encounter zone rolls its leveled base at the zone's
// level, and a leveled list's pick takes the entries the engine's own pick
// takes. Skyrim.esm: Bleak Falls Barrow's zone, BleakFallsBarrowZone (ECZN
// 38ab1: minimum 6, no flags, maximum 20), and LCharDraugrBoss (LVLN 42480,
// LVLF 0x02, no "all levels"), whose entries are 0xddd57 at level 1,
// 0xddd58 at 6, two at 13 and pairs at 21, 30, 40, 50, and a nested list at
// 60.

TEST_CASE("An encounter zone's level is its minimum below it, the minimum "
          "plus 0.6 of the levels above it, and never past its maximum",
          "[EncounterZone]")
{
  const EncounterZoneLevels bleakFalls{ 0x38ab1, 6, 0, 20 };
  REQUIRE(ZoneRollLevel(1, bleakFalls) == 6);
  REQUIRE(ZoneRollLevel(3, bleakFalls) == 6);
  REQUIRE(ZoneRollLevel(6, bleakFalls) == 6);
  REQUIRE(ZoneRollLevel(16, bleakFalls) == 12);
  REQUIRE(ZoneRollLevel(30, bleakFalls) == 20);
  REQUIRE(ZoneRollLevel(60, bleakFalls) == 20);
}

TEST_CASE("A zone that matches a player below its minimum takes that "
          "level, and a maximum of 0 caps nothing",
          "[EncounterZone]")
{
  const EncounterZoneLevels matching{ 1, 6, 0x02, 20 };
  REQUIRE(ZoneRollLevel(3, matching) == 3);
  REQUIRE(ZoneRollLevel(16, matching) == 12);
  const EncounterZoneLevels open{ 2, 6, 0, 0 };
  REQUIRE(ZoneRollLevel(60, open) == 38);
}

TEST_CASE("Bleak Falls' boss's placement rolls in Bleak Falls Barrow's "
          "encounter zone",
          "[EncounterZone][espm]")
{
  auto& p = GetPartOne();
  // the boss draugr 9bcd6 in BleakFallsBarrow02 (CELL 371dd)
  const auto zone =
    p.worldState.EncounterZoneOf(0x9bcd6, 0x371dd, NiPoint3{ 0, 0, 0 });
  REQUIRE(zone.has_value());
  REQUIRE(zone->zoneId == 0x38ab1);
  REQUIRE(zone->minLevel == 6);
  REQUIRE(zone->flags == 0);
  REQUIRE(zone->maxLevel == 20);
}

TEST_CASE("A leveled list without all levels picks only among its entries "
          "at the highest level at or under the roll's",
          "[EncounterZone][espm]")
{
  auto& br = GetEspmLoader().GetBrowser();
  const auto list = br.LookupById(0x42480);
  REQUIRE(list.rec);
  std::set<uint32_t> atTen;
  std::set<uint32_t> atSix;
  for (int i = 0; i < 64; ++i) {
    for (const auto& e : LeveledListUtils::EvaluateList(br, list, 10)) {
      atTen.insert(e.formId);
    }
    for (const auto& e : LeveledListUtils::EvaluateList(br, list, 6)) {
      atSix.insert(e.formId);
    }
  }
  REQUIRE(atTen == std::set<uint32_t>{ 0xddd58 });
  REQUIRE(atSix == std::set<uint32_t>{ 0xddd58 });
}
