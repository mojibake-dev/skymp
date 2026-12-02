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

TEST_CASE("A once-a-day package run by an actor this game does not simulate "
          "is not stamped, so the game that takes him runs it afresh; this "
          "game's player's and its simulated actors' runs are",
          "[ForceGreet]")
{
  // the gate guard's force-greet, once a day, run on the host's engine at
  // the cell's load before the server's word, and on the other game's copy
  REQUIRE_FALSE(ForceGreet::StampsRunOnce(false, false));
  // the same package once this game takes him
  REQUIRE(ForceGreet::StampsRunOnce(false, true));
  // a package the engine runs on this game's own player
  REQUIRE(ForceGreet::StampsRunOnce(true, false));
}

TEST_CASE("A force-greet refused before any game's word on the guard is kept "
          "for the game that takes him, and dropped for one that makes him a "
          "puppet",
          "[ForceGreet]")
{
  ForceGreet::Deferred kept;
  // the cell's load: the host's engine starts it before the server's word
  kept.Refused(0xdc9e4, false, false);
  REQUIRE(kept.Taken(0xdc9e4));
  REQUIRE_FALSE(kept.Taken(0xdc9e4));

  // the other game's copy: refused at its load, then made a puppet
  kept.Refused(0xdc9e4, false, false);
  kept.Puppeted(0xdc9e4);
  REQUIRE_FALSE(kept.Taken(0xdc9e4));

  // a start refused on a puppet, or on an actor already hosted here, is not
  // kept
  kept.Refused(0xdc9e4, false, true);
  kept.Refused(0xdc9e5, true, false);
  REQUIRE_FALSE(kept.Taken(0xdc9e4));
  REQUIRE_FALSE(kept.Taken(0xdc9e5));
}
