#include "../skyrim-platform/src/platform_se/skyrim_platform/OwnRow.h"
#include <catch2/catch_all.hpp>

// A wall's Game.TeachWord on the host's own walk-in: a static native on no
// object, its row kept as the player's own record, called outside any acting
// scope. The seam has no subject reference to read for it, so the rule names
// the seat's own player as its self; inside a scope the scope routes it.
TEST_CASE("A static native on no object kept as the player's own record is "
          "queued as the seat's own player's act outside an acting scope",
          "[OwnRow]")
{
  REQUIRE(OwnRow::QueuesAsOwnPlayer(true, true, false));
  REQUIRE(OwnRow::kPlayer == 0x14);
  // inside an acting scope: the scope's route, not the seat's own row
  REQUIRE_FALSE(OwnRow::QueuesAsOwnPlayer(true, true, true));
  // a native on an object reads its subject as before
  REQUIRE_FALSE(OwnRow::QueuesAsOwnPlayer(false, true, false));
  // a row kept as no player's own record is not the seat's own row
  REQUIRE_FALSE(OwnRow::QueuesAsOwnPlayer(true, false, false));
}
