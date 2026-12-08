#include "../skyrim-platform/src/platform_se/skyrim_platform/TopicInfoRoute.h"
#include <catch2/catch_all.hpp>

// Which line the platform's sink passes to JavaScript (TopicInfoRoute.h,
// ADR-063): the owner of what speaks says it. An actor's line is its
// simulator's, so it crosses from the game that hosts the actor; a scene's
// line whose speaker is no actor (a marker its alias forces) is the line of
// the reference's cell's host, whose engine voices it through its say for a
// non-actor speaker and raises the line's begin naming the reference. An
// end, an actor another game hosts and a reference in a cell another game
// hosts stay native. The header is std only, so the server's T0 build
// reaches it by path, as ActRouteTest.cpp reaches ActRoute.h
TEST_CASE("A line's begin crosses for an actor this game hosts and for a "
          "reference that is no actor in a cell this game hosts; an end, "
          "another game's actor and a reference elsewhere stay native",
          "[TopicInfoRoute]")
{
  using TopicInfoRoute::Of;
  using TopicInfoRoute::Speaker;
  // begin, isActor, hostedActor, cellHosted
  REQUIRE(Of(true, true, true, false) == Speaker::kActor);
  REQUIRE(Of(true, false, false, true) == Speaker::kReference);
  // an actor another game simulates, in a cell this game hosts or not
  REQUIRE(Of(true, true, false, true) == Speaker::kNone);
  REQUIRE(Of(true, true, false, false) == Speaker::kNone);
  // a reference in a cell another game hosts
  REQUIRE(Of(true, false, false, false) == Speaker::kNone);
  // a line's end, whatever speaks it
  REQUIRE(Of(false, true, true, true) == Speaker::kNone);
  REQUIRE(Of(false, false, false, true) == Speaker::kNone);
}
