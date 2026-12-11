#include "../skyrim-platform/src/platform_se/skyrim_platform/SayCut.h"
#include <catch2/catch_all.hpp>

// Whether a say on a puppet stops the line still in flight first (SayCut.h,
// PuppetApi.cpp's sayTopicInfo): the host's engine cuts a line for the next,
// so the puppet's line in flight is stopped, whichever path plays it. A line
// on the sound descriptor path runs the voice timer (state byte -1); a line
// on SpeakSoundFunction's lip path holds the sound callback's state byte at 3
// with the timer at -1. The header is std only, so the server's T0 build
// reaches it by path, as TopicInfoRouteTest.cpp reaches TopicInfoRoute.h
TEST_CASE("A say cuts a lip-path line still in flight as it cuts a timed one",
          "[SayCut]")
{
  using SayCut::CutsLineInFlight;
  // repeat, hasHigh, timerBefore, stateBefore
  // a timed line in flight: the sound descriptor path's running timer
  REQUIRE(CutsLineInFlight(false, true, 0.86f, -1));
  // a lip-path line in flight: the state byte at 3, the timer at -1
  REQUIRE(CutsLineInFlight(false, true, -1.f, 3));
}

TEST_CASE("A relayed repeat of the item in progress cuts nothing, timed or "
          "on the lip path",
          "[SayCut]")
{
  using SayCut::CutsLineInFlight;
  REQUIRE_FALSE(CutsLineInFlight(true, true, 0.86f, -1));
  REQUIRE_FALSE(CutsLineInFlight(true, true, -1.f, 3));
}

TEST_CASE("A speaker with no high process cuts nothing", "[SayCut]")
{
  using SayCut::CutsLineInFlight;
  REQUIRE_FALSE(CutsLineInFlight(false, false, 0.86f, -1));
  REQUIRE_FALSE(CutsLineInFlight(false, false, -1.f, 3));
}

TEST_CASE("A say with no line in flight cuts nothing", "[SayCut]")
{
  using SayCut::CutsLineInFlight;
  // the state byte idle and the timer not running
  REQUIRE_FALSE(CutsLineInFlight(false, true, -1.f, -1));
  REQUIRE_FALSE(CutsLineInFlight(false, true, 0.f, -1));
}

TEST_CASE("A cut line leaves its speaker free for the next say, however "
          "long its voice timer had left",
          "[SayCut]")
{
  using SayCut::Busy;
  using SayCut::Cut;
  using SayCut::Voice;
  // a line on its voice timer with 0.06 s left, the done bits clear
  Voice timed{ false, -1, 0.06f };
  Cut(timed);
  REQUIRE_FALSE(Busy(timed));
  REQUIRE(timed.state == SayCut::kCallbackIdle);
  REQUIRE(timed.timer == SayCut::kTimerStopped);
  // a lip-path line just started: the state byte at 3, the timer at -1
  Voice lip{ false, SayCut::kLipLineStarted, -1.f };
  Cut(lip);
  REQUIRE_FALSE(Busy(lip));
  REQUIRE(lip.state == SayCut::kCallbackIdle);
}

// A line cut in flight with its lip entry and sound still held: a cut that
// leaves the lip entry hands it to the next say, which loads no lip file of
// its own and writes the cut line's soundDelay
TEST_CASE("A cut line leaves no lip entry for the next say to reuse and "
          "releases its sound handle",
          "[SayCut]")
{
  using SayCut::Cut;
  using SayCut::ReusesLipEntry;
  using SayCut::Voice;
  Voice greeting{ false, -1, 2.66f, true, true };
  REQUIRE(ReusesLipEntry(greeting));
  Cut(greeting);
  REQUIRE_FALSE(ReusesLipEntry(greeting));
  REQUIRE_FALSE(greeting.soundHandle);
  // a lip-path line just started: the state byte at 3, the timer at -1
  Voice lip{ false, SayCut::kLipLineStarted, -1.f, true, true };
  Cut(lip);
  REQUIRE_FALSE(ReusesLipEntry(lip));
  REQUIRE_FALSE(lip.soundHandle);
}
