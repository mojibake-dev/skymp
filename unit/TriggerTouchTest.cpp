#include "../skyrim-platform/src/platform_se/skyrim_platform/TriggerTouch.h"
#include <catch2/catch_all.hpp>

using TriggerTouch::Table;
using TriggerTouch::Verdict;

namespace {
// Dustman's Cairn's dart plate, this game's player, the other player's figure
// here
constexpr uint32_t kPlate = 0x2a2b6;
constexpr uint32_t kPlayer = 0x14;
constexpr uint32_t kFigure = 0xff000b32;
}

TEST_CASE("A trigger's first entry by this game's player is held and claimed, "
          "and at the grant it replays and the trigger is this game's",
          "[TriggerTouch]")
{
  Table t;
  bool emptied = true;
  REQUIRE(t.OnEvent(kPlate, kPlayer, true, true, emptied) ==
          Verdict::kHoldAndClaim);
  REQUIRE_FALSE(emptied);
  REQUIRE_FALSE(t.Owned(kPlate));
  // the grant replays the held enter and counts the body
  const auto replay = t.OnWord(kPlate, true, emptied);
  REQUIRE(replay == std::vector<uint32_t>{ kPlayer });
  REQUIRE_FALSE(emptied);
  REQUIRE(t.Owned(kPlate));
}

TEST_CASE(
  "On the trigger's owner every body's entry and leave runs, the other "
  "player's figure counted, and the last leave empties it",
  "[TriggerTouch]")
{
  Table t;
  bool emptied = false;
  t.OnEvent(kPlate, kPlayer, true, true, emptied);
  t.OnWord(kPlate, true, emptied);
  // the other player steps on beside this one: counted here, no claim
  REQUIRE(t.OnEvent(kPlate, kFigure, true, false, emptied) == Verdict::kPass);
  // this game's player steps off: one body still in it
  REQUIRE(t.OnEvent(kPlate, kPlayer, false, true, emptied) == Verdict::kPass);
  REQUIRE_FALSE(emptied);
  REQUIRE(t.Owned(kPlate));
  // the other player steps off: the last body out, the release
  REQUIRE(t.OnEvent(kPlate, kFigure, false, false, emptied) == Verdict::kPass);
  REQUIRE(emptied);
  REQUIRE_FALSE(t.Owned(kPlate));
  // the next entry by this game's player claims it again
  REQUIRE(t.OnEvent(kPlate, kPlayer, true, true, emptied) ==
          Verdict::kHoldAndClaim);
}

TEST_CASE("A trigger another game holds blanks this game's player's entry and "
          "its figures': the claim's refusal drops the held enter, and a "
          "body this game does not own never claims",
          "[TriggerTouch]")
{
  Table t;
  bool emptied = false;
  // the other player's figure walks onto a trigger nobody here holds: not
  // this game's to claim
  REQUIRE(t.OnEvent(kPlate, kFigure, true, false, emptied) == Verdict::kBlank);
  // this game's player steps on: held and claimed
  REQUIRE(t.OnEvent(kPlate, kPlayer, true, true, emptied) ==
          Verdict::kHoldAndClaim);
  // the figure's own leave and enter while the claim is in flight: kept
  // with it, never run here
  REQUIRE(t.OnEvent(kPlate, kFigure, true, false, emptied) == Verdict::kHold);
  // the answer names the other player: refused, the held enters dropped
  REQUIRE(t.OnWord(kPlate, false, emptied).empty());
  REQUIRE_FALSE(t.Owned(kPlate));
  // a later word of a grant this game never claimed replays nothing
  REQUIRE(t.OnWord(kPlate, true, emptied).empty());
  REQUIRE_FALSE(t.Owned(kPlate));
  // this game's player still stands on it: a leave runs nothing here
  REQUIRE(t.OnEvent(kPlate, kPlayer, false, true, emptied) == Verdict::kBlank);
  REQUIRE_FALSE(emptied);
}

TEST_CASE("A presser who leaves before the word takes its held enter back, "
          "and a grant with nobody left empties the trigger at once",
          "[TriggerTouch]")
{
  Table t;
  bool emptied = false;
  REQUIRE(t.OnEvent(kPlate, kPlayer, true, true, emptied) ==
          Verdict::kHoldAndClaim);
  REQUIRE(t.OnEvent(kPlate, kPlayer, false, true, emptied) == Verdict::kHold);
  REQUIRE_FALSE(emptied);
  // granted, but nobody stands on it: nothing replays, and the release goes
  REQUIRE(t.OnWord(kPlate, true, emptied).empty());
  REQUIRE(emptied);
  REQUIRE_FALSE(t.Owned(kPlate));
}

TEST_CASE("The server's word naming another player while this game holds the "
          "trigger takes it back (its holder's departure or unload), and the "
          "next own entry claims again",
          "[TriggerTouch]")
{
  Table t;
  bool emptied = false;
  t.OnEvent(kPlate, kPlayer, true, true, emptied);
  t.OnWord(kPlate, true, emptied);
  REQUIRE(t.Owned(kPlate));
  REQUIRE(t.OnWord(kPlate, false, emptied).empty());
  REQUIRE_FALSE(emptied);
  REQUIRE_FALSE(t.Owned(kPlate));
  REQUIRE(t.OnEvent(kPlate, kPlayer, false, true, emptied) == Verdict::kBlank);
  REQUIRE(t.OnEvent(kPlate, kPlayer, true, true, emptied) ==
          Verdict::kHoldAndClaim);
}
