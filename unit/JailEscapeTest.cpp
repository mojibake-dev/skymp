#include "../skyrim-platform/src/platform_se/skyrim_platform/JailEscape.h"
#include <catch2/catch_all.hpp>
#include <cstdint>

// A jail escape as the engine's own SetEscaping makes it (JailEscape.h, the
// hook on 40660). The header is std only, so the server's T0 build reaches it
// by path, as DetectionReachTest.cpp reaches DetectionReach.h

TEST_CASE("An escape is reported only when the engine's SetEscaping has its "
          "escape set, a prison faction was held and that hold's escape "
          "bounty is above 0",
          "[JailEscape]")
{
  // Whiterun's escape bounty, 100 in its CRVA
  constexpr std::uint16_t kEscape = 100;
  // a load door activated with a sentence held: the escape
  REQUIRE(JailEscape::Reports(true, true, kEscape));
  // a cell door's call sets the escaping mark alone
  REQUIRE_FALSE(JailEscape::Reports(false, true, kEscape));
  // no prison faction held (a free player's door, or an escape already made)
  REQUIRE_FALSE(JailEscape::Reports(true, false, kEscape));
  // a hold whose escape costs nothing runs no escape in the engine either
  REQUIRE_FALSE(JailEscape::Reports(true, true, 0));
}

TEST_CASE("The player's press of a load door while it holds a sentence asks "
          "the engine's own escape; another actor's press, a door that "
          "teleports nowhere and a player serving no sentence ask none",
          "[JailEscape]")
{
  // a one-day sentence, as an arrest for a small bounty gives
  constexpr std::int32_t kSentence = 1;
  // the jail's way out, pressed by the jailed player: the escape the door's
  // own activation would make, which the server's teleport never runs
  REQUIRE(JailEscape::AtDoor(true, true, kSentence));
  // a guard's press of the same door is no escape
  REQUIRE_FALSE(JailEscape::AtDoor(false, true, kSentence));
  // the cell's own door teleports nowhere: its press marks the player
  // escaping in the engine and escapes nothing
  REQUIRE_FALSE(JailEscape::AtDoor(true, false, kSentence));
  // a free player, or one whose term is served and released, walks out
  REQUIRE_FALSE(JailEscape::AtDoor(true, true, 0));
}

TEST_CASE("The player's press of an unlocked door that teleports nowhere "
          "while it holds a sentence asks the engine's escaping mark; a "
          "locked door, a load door, another actor's press and a player "
          "serving no sentence ask none",
          "[JailEscape]")
{
  // a one-day sentence, as an arrest for a small bounty gives
  constexpr std::int32_t kSentence = 1;
  // the cell's own door, picked and pressed by the jailed player: the mark the
  // door's own activation sets, which the server's open of the door never runs
  REQUIRE(JailEscape::MarkAtDoor(true, false, false, kSentence));
  // the same door still locked: the activation opens the lockpicking menu and
  // returns before the mark
  REQUIRE_FALSE(JailEscape::MarkAtDoor(true, false, true, kSentence));
  // a load door is the escape itself (AtDoor), never the mark alone
  REQUIRE_FALSE(JailEscape::MarkAtDoor(true, true, false, kSentence));
  // a guard's press of the cell door marks nobody
  REQUIRE_FALSE(JailEscape::MarkAtDoor(false, false, false, kSentence));
  // a free player, or one whose term is served and released, opens any door
  REQUIRE_FALSE(JailEscape::MarkAtDoor(true, false, false, 0));
}
