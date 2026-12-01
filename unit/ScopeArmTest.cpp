#include "../skyrim-platform/src/platform_se/skyrim_platform/ScopeArm.h"
#include <catch2/catch_all.hpp>

// Whose run a stack rooted at a trigger is (ScopeArm.h, the acting scope's
// arm and its joined stacks). A relayed entry or leave arms its trigger for
// its player for a window; the header is std only, so the server's unit
// build reaches it by path, as OwnedObjectTest.cpp reaches OwnedObject.h
TEST_CASE("This game's own player's entry into a trigger ends the arm "
          "another player's relayed leave left open, so its handler and the "
          "loop it starts run as its own",
          "[ScopeArm]")
{
  const std::uint32_t othersFigure = 0xff000e3a;
  const std::uint32_t ownPlayer = 0x14;
  REQUIRE(ScopeArm::EndsAt(othersFigure, ownPlayer));
}

TEST_CASE("An event for the player a trigger's arm was made for leaves the "
          "arm standing, and a third player's event ends it",
          "[ScopeArm]")
{
  const std::uint32_t figure = 0xff000e3a;
  REQUIRE(!ScopeArm::EndsAt(figure, figure));
  REQUIRE(ScopeArm::EndsAt(figure, 0xff000e3b));
}

TEST_CASE("A joined stack that still calls natives keeps its scope: a loop "
          "that runs a whole stay inside a trigger lapses only after it has "
          "been idle, not a fixed time after it joined",
          "[ScopeArm]")
{
  const std::uint64_t idle = 120000;
  // read 119 s after the join: it lapses 120 s after that read
  REQUIRE(ScopeArm::LapsesAt(1000, 120000, idle) == 240000);
  // never read again: 120 s after the join
  REQUIRE(ScopeArm::LapsesAt(1000, 1000, idle) == 121000);
}
