#include "../skyrim-platform/src/platform_se/skyrim_platform/ForceGreet.h"
#include <catch2/catch_all.hpp>
#include <vector>

// An NPC's force-greet (ForceGreet.h, the force-greet hook at
// Actor::SetDialogueWithPlayer). The header is std only, so the server's T0
// build reaches it by path, as DetectionReachTest.cpp reaches
// DetectionReach.h

TEST_CASE("On a game whose engine does not run the gate guard, his "
          "force-greet's start is refused",
          "[ForceGreet]")
{
  REQUIRE(ForceGreet::Refuse(true, false));
}

TEST_CASE("The gate guard's force-greet reaches a player within its nearest "
          "place near the player, 500 units of his 500 and 5000",
          "[ForceGreet]")
{
  // WhiterunGateGuardForcegreet 0xd198b's places: near its marker (2000),
  // near the player (500), near the player (5000)
  const std::vector<ForceGreet::Location> places{ { false, 2000 },
                                                  { true, 500 },
                                                  { true, 5000 } };
  REQUIRE(ForceGreet::Reach(true, places) == 500);
}

TEST_CASE("On the game that runs the guard, his force-greet starts, and a "
          "dialogue the player opens is never refused",
          "[ForceGreet]")
{
  REQUIRE_FALSE(ForceGreet::Refuse(true, true));
  REQUIRE_FALSE(ForceGreet::Refuse(false, false));
  REQUIRE_FALSE(ForceGreet::Refuse(false, true));
}

TEST_CASE("A package that holds no ForceGreet, or no place near the player, "
          "reaches no player",
          "[ForceGreet]")
{
  const std::vector<ForceGreet::Location> places{ { true, 500 } };
  REQUIRE(ForceGreet::Reach(false, places) == 0);
  REQUIRE(ForceGreet::Reach(true, { { false, 2000 } }) == 0);
  REQUIRE(ForceGreet::Reach(true, {}) == 0);
}
