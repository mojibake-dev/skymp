#include "../skyrim-platform/src/platform_se/skyrim_platform/OwnedObject.h"
#include <catch2/catch_all.hpp>

// A world object the host's game owns, its script run there for a guest's
// press (OwnedObject.h, OnCall's rules). The host's engine accepts a graph
// event on an object its own player is away from but does not advance the
// graph until that player comes near, so a pillar's PlayAnimationAndWait
// would wait until then; the guest's game renders the object. The header is
// std only, so the server's T0 build reaches it by path, as
// PushRouteTest.cpp reaches PushRoute.h
TEST_CASE("The host answers a pillar's turn a guest pressed at once, its 3D "
          "loaded or not",
          "[OwnedObject]")
{
  REQUIRE(OwnedObject::AnswersAtOnce(true, false, true, true, 0));
  REQUIRE(OwnedObject::AnswersAtOnce(true, false, false, true, 0));
}

TEST_CASE("The host's own turn of a loaded pillar waits on its graph as the "
          "engine runs it; one with no 3D here is answered at once",
          "[OwnedObject]")
{
  REQUIRE(!OwnedObject::AnswersAtOnce(true, false, true, false, 0));
  REQUIRE(OwnedObject::AnswersAtOnce(true, false, false, false, 0));
  // an actor's animation is its stream's, and a non-latent row never waits
  REQUIRE(!OwnedObject::AnswersAtOnce(true, true, false, true, 0));
  REQUIRE(!OwnedObject::AnswersAtOnce(false, false, false, true, 0));
}

TEST_CASE("The host's own turn of a loaded pillar is answered at once while "
          "its graph is owed turns answered before it",
          "[OwnedObject]")
{
  // another player's turns answered at once left the graph behind the script:
  // the script's next event, run on the graph, would find no transition and
  // its wait would never end
  REQUIRE(OwnedObject::AnswersAtOnce(true, false, true, false, 1));
  REQUIRE(OwnedObject::AnswersAtOnce(true, false, true, false, 3));
  // an actor's animation is its stream's, and a non-latent row never waits
  REQUIRE(!OwnedObject::AnswersAtOnce(true, true, true, false, 1));
  REQUIRE(!OwnedObject::AnswersAtOnce(false, false, true, false, 1));
}

TEST_CASE("Turns the client settled with a jump of the pillar's graph leave "
          "it owed that many fewer, and never fewer than none",
          "[OwnedObject]")
{
  // two turns another player made while this game was not showing the
  // pillar, settled with one jump to their last side: nothing is owed, and
  // this game's own player's next turn waits on its graph again
  REQUIRE(OwnedObject::OwedAfter(2, 2) == 0);
  // the turn onto side 1, which no jump reaches, is still played: it stays
  // owed until its play ends
  REQUIRE(OwnedObject::OwedAfter(3, 2) == 1);
  REQUIRE(OwnedObject::OwedAfter(1, 2) == 0);
  REQUIRE(OwnedObject::OwedAfter(4, 0) == 4);
}

TEST_CASE("A cobweb's own tear sound on the host crosses to the games that "
          "render the web",
          "[OwnedObject]")
{
  REQUIRE(OwnedObject::OwnLookCrosses(true, true));
}

TEST_CASE("A sound another script plays on the web, or one on an object this "
          "game does not own, stays local",
          "[OwnedObject]")
{
  REQUIRE(!OwnedObject::OwnLookCrosses(true, false));
  REQUIRE(!OwnedObject::OwnLookCrosses(false, true));
}
