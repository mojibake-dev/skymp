#include "../skyrim-platform/src/platform_se/skyrim_platform/OneTimeHold.h"
#include <catch2/catch_all.hpp>

// ADR-097 decision 2: the owner sets a player's image of a world object's
// per-player fields before that player's stack starts on it. This game's
// own player's walk-up and walk-out reach a trigger's scripts straight from
// its engine, so the Papyrus event gate holds them at a trigger the client
// marked, in a cell this game hosts, until the client's apply lands and it
// sends them again through TESModPlatform.SendTriggerEvent. Bleak Falls
// Sanctum's word wall trigger 0x709d2.
namespace {
constexpr std::uint32_t kTrigger = 0x709d2;
constexpr std::uint32_t kPlayer = 0x14;
// a guest's figure on this game (a form this game made, its top byte 0xff),
// and a draugr
constexpr std::uint32_t kFigure = (0xffu << 24) + 0x802;
constexpr std::uint32_t kDraugr = 0x3c63c;
constexpr int kEnter = 1;
constexpr int kLeave = 2;
}

TEST_CASE("This game's own player's walk-up and walk-out at a marked "
          "trigger in a cell it hosts are held for the apply; another "
          "presser's, an unmarked trigger's, one in a cell it does not host "
          "and an event that is no trigger's pass",
          "[OneTimeHold]")
{
  REQUIRE(OneTimeHold::Holds(true, kEnter, kPlayer, true));
  REQUIRE(OneTimeHold::Holds(true, kLeave, kPlayer, true));
  // a guest's figure and an NPC: their walk-ups reach the owner as relays
  // the client holds, or are no player's
  REQUIRE_FALSE(OneTimeHold::Holds(true, kEnter, kFigure, true));
  REQUIRE_FALSE(OneTimeHold::Holds(true, kEnter, kDraugr, true));
  // a trigger no visit marked: the engine's own delivery, as before
  REQUIRE_FALSE(OneTimeHold::Holds(false, kEnter, kPlayer, true));
  // a cell another game hosts: the gate's presser rule tells it there
  REQUIRE_FALSE(OneTimeHold::Holds(true, kEnter, kPlayer, false));
  // an event that is no trigger's
  REQUIRE_FALSE(OneTimeHold::Holds(true, 0, kPlayer, true));
}

TEST_CASE("A trigger is marked for the hold and let go by its form id; no "
          "form id 0, and none past the bound",
          "[OneTimeHold]")
{
  OneTimeHold::Marked marked;
  REQUIRE_FALSE(marked.Is(kTrigger));
  REQUIRE(marked.Mark(kTrigger, true));
  REQUIRE(marked.Is(kTrigger));
  REQUIRE(marked.Size() == 1);
  REQUIRE(marked.Mark(kTrigger, false));
  REQUIRE_FALSE(marked.Is(kTrigger));
  REQUIRE_FALSE(marked.Mark(0, true));
  REQUIRE(marked.Size() == 0);
  for (std::uint32_t id = 1; id <= OneTimeHold::kMaxMarked; ++id) {
    REQUIRE(marked.Mark(id, true));
  }
  REQUIRE_FALSE(marked.Mark(kTrigger, true));
  REQUIRE_FALSE(marked.Is(kTrigger));
  // one already marked is marked again whatever the bound
  REQUIRE(marked.Mark(1, true));
  REQUIRE(marked.Size() == OneTimeHold::kMaxMarked);
}
