#include "../skyrim-platform/src/platform_se/skyrim_platform/TriggerTouch.h"
#include <catch2/catch_all.hpp>

using TriggerTouch::Table;
using TriggerTouch::Verdict;
using TriggerTouch::Word;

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
  const auto granted = t.OnWord(kPlate, Word::kMine);
  REQUIRE(granted.replay == std::vector<uint32_t>{ kPlayer });
  REQUIRE_FALSE(granted.emptied);
  REQUIRE_FALSE(granted.reclaim);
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
  t.OnWord(kPlate, Word::kMine);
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
  // its own release's word changes nothing, and the next entry by this
  // game's player claims it again
  REQUIRE(t.OnWord(kPlate, Word::kNone).replay.empty());
  REQUIRE(t.OnEvent(kPlate, kPlayer, true, true, emptied) ==
          Verdict::kHoldAndClaim);
}

TEST_CASE(
  "A trigger another game holds never runs here: a body this game does "
  "not own never claims, and a refused claim's enters wait for the "
  "holder's release, then claim again while this game's own body "
  "still stands on it",
  "[TriggerTouch]")
{
  Table t;
  bool emptied = false;
  // the other player's figure walks onto a trigger nobody here waits for
  REQUIRE(t.OnEvent(kPlate, kFigure, true, false, emptied) == Verdict::kBlank);
  // this game's player steps on beside it: held and claimed
  REQUIRE(t.OnEvent(kPlate, kPlayer, true, true, emptied) ==
          Verdict::kHoldAndClaim);
  // the answer names the other player: refused, and its enters wait
  const auto refused = t.OnWord(kPlate, Word::kOther);
  REQUIRE(refused.replay.empty());
  REQUIRE_FALSE(refused.reclaim);
  REQUIRE_FALSE(t.Owned(kPlate));
  // a later grant this game holds no claim for replays nothing
  REQUIRE(t.OnWord(kPlate, Word::kMine).replay.empty());
  // the figure's leave while it waits is kept with it, never run here
  REQUIRE(t.OnEvent(kPlate, kFigure, false, false, emptied) == Verdict::kHold);
  // the holder's release: this game's player still stands on it, so it
  // claims again
  const auto released = t.OnWord(kPlate, Word::kNone);
  REQUIRE(released.reclaim);
  REQUIRE(released.replay.empty());
  // granted: its enter replays, and the trigger is this game's
  REQUIRE(t.OnWord(kPlate, Word::kMine).replay ==
          std::vector<uint32_t>{ kPlayer });
  REQUIRE(t.Owned(kPlate));
}

TEST_CASE("A refused claim whose own body left before the holder's release "
          "claims nothing at the release",
          "[TriggerTouch]")
{
  Table t;
  bool emptied = false;
  t.OnEvent(kPlate, kPlayer, true, true, emptied);
  t.OnWord(kPlate, Word::kOther);
  REQUIRE(t.OnEvent(kPlate, kPlayer, false, true, emptied) == Verdict::kHold);
  REQUIRE_FALSE(t.OnWord(kPlate, Word::kNone).reclaim);
  REQUIRE_FALSE(t.Owned(kPlate));
  // nothing waits: the figure's next entry is no claim of this game's
  REQUIRE(t.OnEvent(kPlate, kFigure, true, false, emptied) == Verdict::kBlank);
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
  const auto granted = t.OnWord(kPlate, Word::kMine);
  REQUIRE(granted.replay.empty());
  REQUIRE(granted.emptied);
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
  t.OnWord(kPlate, Word::kMine);
  REQUIRE(t.Owned(kPlate));
  REQUIRE(t.OnWord(kPlate, Word::kOther).replay.empty());
  REQUIRE_FALSE(t.Owned(kPlate));
  REQUIRE(t.OnEvent(kPlate, kPlayer, false, true, emptied) == Verdict::kBlank);
  REQUIRE_FALSE(emptied);
  REQUIRE(t.OnEvent(kPlate, kPlayer, true, true, emptied) ==
          Verdict::kHoldAndClaim);
}
