#include "../skyrim-platform/src/platform_se/skyrim_platform/CrimeWitness.h"
#include <catch2/catch_all.hpp>

// No figure ever witnesses a crime (CrimeWitness.h): in Skyrim alone there is
// no second player to see one. The caught roll leaves another player's figure
// out of its highest detection, and no figure is handed a crime or reacts to
// one; detection itself stays the engine's everywhere else

TEST_CASE("A broken pick in view of the other player's figure alone is not "
          "caught: the caught roll counts no figure",
          "[CrimeWitness]")
{
  using CrimeWitness::Seen;
  const std::vector<Seen> seen{
    { 20, true, true },
    { CrimeWitness::kUndetected, false, false },
  };
  const auto highest = CrimeWitness::CaughtRollHighest(seen);
  REQUIRE(highest.level == CrimeWitness::kUndetected);
  REQUIRE(highest.lineOfSight == 0);
}

TEST_CASE("A broken pick in a guard's view is still caught: the caught roll "
          "counts the guards and leaves the figure out",
          "[CrimeWitness]")
{
  using CrimeWitness::Seen;
  const std::vector<Seen> seen{
    { 50, true, false },
    { 80, true, true },
  };
  const auto highest = CrimeWitness::CaughtRollHighest(seen);
  REQUIRE(highest.level == 50);
  REQUIRE(highest.lineOfSight == 1);
}

TEST_CASE(
  "No figure is handed a crime or reacts to one, and an NPC is and does",
  "[CrimeWitness]")
{
  REQUIRE_FALSE(CrimeWitness::TakesCrime(true));
  REQUIRE(CrimeWitness::TakesCrime(false));
}

TEST_CASE("A theft seen only by the other player's figure has no witness in "
          "the thief's alarm, and the same figure's detection outside a crime "
          "stays its own, so a sneak attack on it gets no bonus",
          "[CrimeWitness]")
{
  const auto inAlarm = CrimeWitness::DetectsInCrime(true, true, true);
  REQUIRE(inAlarm.has_value());
  REQUIRE(*inAlarm == CrimeWitness::kUndetected);
  // outside a crime's path: the engine's own detection, combat and sneak
  // attacks included
  REQUIRE_FALSE(CrimeWitness::DetectsInCrime(false, true, true).has_value());
  // an NPC witness inside the alarm keeps the engine's own answer
  REQUIRE_FALSE(CrimeWitness::DetectsInCrime(true, false, true).has_value());
}
