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

TEST_CASE("A script's activation of another reference with its script "
          "events, inside a player's scope, carries the scope to that "
          "reference's scripts; one with default processing only, an "
          "activated actor and a reference with no script carry none",
          "[ScopeArm]")
{
  // a vein's script, run for the player who pressed it, hands the press to
  // its mining furniture: the furniture's OnActivate reads that player
  REQUIRE(ScopeArm::Carries(false, false, 1));
  REQUIRE(ScopeArm::Carries(false, false, 3));
  // abDefaultProcessingOnly raises no script event; an actor's scripts run
  // where it is simulated; nothing joins an arm on a reference with no
  // script
  REQUIRE(!ScopeArm::Carries(true, false, 1));
  REQUIRE(!ScopeArm::Carries(false, true, 1));
  REQUIRE(!ScopeArm::Carries(false, false, 0));
}

TEST_CASE("An activation's acting scope admits the scripts of the quest "
          "aliases its reference fills, and a stage's scope still admits its "
          "quest's aliases",
          "[ScopeArm]")
{
  const std::uint32_t lever = 0xb6c8c;
  const std::uint32_t quest = 0xb6fef;
  // a stack rooted at a quest alias the lever fills tries the lever, then
  // its quest
  const auto alias = ScopeArm::JoinSubjects(true, lever, quest);
  REQUIRE(alias.first == lever);
  REQUIRE(alias.second == quest);
  // an empty alias names no reference: its quest alone
  const auto empty = ScopeArm::JoinSubjects(true, 0, quest);
  REQUIRE(empty.first == 0);
  REQUIRE(empty.second == quest);
  // a stack rooted at the reference itself tries its own form alone
  const auto own = ScopeArm::JoinSubjects(false, 0, lever);
  REQUIRE(own.first == lever);
  REQUIRE(own.second == 0);
  // the arm admits the aliases' scripts beside the reference's own
  REQUIRE(ScopeArm::JoinCap(2, 1) == 3);
  REQUIRE(ScopeArm::JoinCap(2, 0) == 2);
}

TEST_CASE("A stage an event on a quest alias sets names the reference that "
          "fills the alias as its cause's root, so its report names that "
          "reference's cell; an empty alias or the player's own names its "
          "quest",
          "[ScopeArm]")
{
  const std::uint32_t player = 0x14;
  const std::uint32_t trigger = 0xb7aa8;
  const std::uint32_t quest = 0x4e4e1;
  // an alias's OnTriggerEnter on the trigger it holds: the trigger, whose
  // cell is the report's place
  REQUIRE(ScopeArm::CauseSelf(true, trigger, quest, player) == trigger);
  // an empty alias names no reference: its quest, which names no place
  REQUIRE(ScopeArm::CauseSelf(true, 0, quest, player) == quest);
  // an alias the player fills: its event is the player's own, its quest
  REQUIRE(ScopeArm::CauseSelf(true, player, quest, player) == quest);
  // a stack rooted at the reference itself names its own form
  REQUIRE(ScopeArm::CauseSelf(false, 0, trigger, player) == trigger);
}
