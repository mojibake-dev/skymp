#include "../skyrim-platform/src/platform_se/skyrim_platform/FigureCombat.h"
#include <catch2/catch_all.hpp>
#include <vector>

TEST_CASE("A script's IsInCombat on another player's figure is answered "
          "from this game's combat groups, and on any other actor by the "
          "engine's own test",
          "[FigureCombat]")
{
  // the word wall's script, run by the wall's host for a guest, asks the
  // guest's figure; a bandit and the host's own player are the engine's
  REQUIRE(FigureCombat::Answers(true));
  REQUIRE(!FigureCombat::Answers(false));
}

TEST_CASE("A figure is in combat while a combat group with members holds it "
          "as a target, as the engine counts for its own player",
          "[FigureCombat]")
{
  using Group = FigureCombat::Group;
  // two bandits the host runs fight the guest: their group holds the
  // guest's figure
  REQUIRE(FigureCombat::Holding({ Group{ 2, true } }) == 1);
  // beside a group fighting the host's own player
  REQUIRE(FigureCombat::Holding({ Group{ 3, false }, Group{ 2, true } }) == 1);
  // two groups hold it
  REQUIRE(FigureCombat::Holding({ Group{ 1, true }, Group{ 4, true } }) == 2);
  // a group whose last member left still lists its targets until it ends:
  // nobody fights the figure
  REQUIRE(FigureCombat::Holding({ Group{ 0, true } }) == 0);
  // groups that hold others, and no group at all
  REQUIRE(FigureCombat::Holding({ Group{ 2, false } }) == 0);
  REQUIRE(FigureCombat::Holding({}) == 0);
}
