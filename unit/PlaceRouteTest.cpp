#include "../skyrim-platform/src/platform_se/skyrim_platform/PlaceRoute.h"
#include <catch2/catch_all.hpp>

// What a scene puts on one player's screen, and where (PlaceRoute.h,
// ADR-063): a scene runs on its owner's game alone, so its own fragment's
// call of a row that renders on that game's player's screen crosses with its
// place, and a stage a scene's line sets names the scene's place. The header
// is std only, so the server's T0 build reaches it by path, as
// ActRouteTest.cpp reaches ActRoute.h
namespace {
// ScriptCall's cause kinds (wire-schema ScriptCause): 1 a quest stage, 2 a
// conversation line, 3 a scene, 4 a package, 5 an interaction event, 6
// another player's relayed entry or press
constexpr std::uint8_t kStage = 1;
constexpr std::uint8_t kLine = 2;
constexpr std::uint8_t kScene = 3;
constexpr std::uint8_t kPackage = 4;
constexpr std::uint8_t kEvent = 5;
constexpr std::uint8_t kRelayedPress = 6;
}

TEST_CASE("MQ204's Greybeards' introduction rumbling its owner's controller "
          "crosses with its place: a scene's own fragment's call of a row "
          "that renders on one player's screen",
          "[PlaceRoute]")
{
  REQUIRE(PlaceRoute::Crosses(true, kScene, false));
}

TEST_CASE("A call of any other row, any other cause's, or one inside a "
          "relayed scope stays on the game that ran it",
          "[PlaceRoute]")
{
  // an achievement, an item, a word: a row that renders on no one screen
  REQUIRE(!PlaceRoute::Crosses(false, kScene, false));
  // a topic line's call is its talker's act; a package's, an event's and a
  // stage's fragment run where their actor, their object or every game
  // that applied the stage runs them
  for (const std::uint8_t cause :
       { std::uint8_t{ 0 }, kStage, kLine, kPackage, kEvent, kRelayedPress }) {
    REQUIRE(!PlaceRoute::Crosses(true, cause, false));
  }
  // a stage another game set and relayed here: that game made the call
  REQUIRE(!PlaceRoute::Crosses(true, kScene, true));
}

TEST_CASE("MQ105's lines that set stages 280, 282 and 284 are a scene's: "
          "their topic's type is the scene dialogue's, and a plain topic's "
          "line is its talker's own",
          "[PlaceRoute]")
{
  // DIALOGUE_TYPE (CommonLibSSE-NG include/RE/D/DialogueTypes.h): 0 the
  // player's dialogue, 1 a command's, 2 a scene's, 3 combat, 4 favors, 5
  // detection, 6 a service, 7 miscellaneous
  REQUIRE(PlaceRoute::SceneLine(2));
  for (const int type : { 0, 1, 3, 4, 5, 6, 7 }) {
    REQUIRE(!PlaceRoute::SceneLine(static_cast<std::uint8_t>(type)));
  }
}
