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
