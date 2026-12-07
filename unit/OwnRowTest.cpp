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
  // the seam's path: the own player's queue, from either root
  REQUIRE(OwnRow::PathOf(true, true, false, true) == OwnRow::Path::kOwnPlayer);
  REQUIRE(OwnRow::PathOf(true, true, false, false) ==
          OwnRow::Path::kOwnPlayer);
  // any other row reads its subject
  REQUIRE(OwnRow::PathOf(false, true, true, true) == OwnRow::Path::kSubject);
  REQUIRE(OwnRow::PathOf(true, false, true, true) == OwnRow::Path::kSubject);
}

// A wall's Game.TeachWord on the host's run of the wall a guest walked up to:
// the host runs the wall's script inside the guest's acting scope (its root
// the guest's relayed entry), so the word is the guest's, whose own game alone
// may teach it. The seam never runs it here and never drops it as a call on
// no reference: it is forwarded with the acting player and its cause, its
// self the player, for the server to record and run on the guest's game.
TEST_CASE("Inside another player's acting scope from a press or an entry "
          "this game runs for that player, a static on no object kept as "
          "the player's own record is forwarded to that player's own game",
          "[OwnRow]")
{
  REQUIRE(OwnRow::PathOf(true, true, true, true) == OwnRow::Path::kForward);
}

// The same call from a stage or a word that player's game set: that game ran
// the script and taught the word itself, so the call is skipped here and sent
// nowhere.
TEST_CASE("Inside another player's acting scope from a stage or a word that "
          "player's game set, a static on no object kept as the player's own "
          "record is skipped here and sent nowhere",
          "[OwnRow]")
{
  REQUIRE(OwnRow::PathOf(true, true, true, false) == OwnRow::Path::kSkip);
}
