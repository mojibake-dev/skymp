#include "../skyrim-platform/src/platform_se/skyrim_platform/FateRoute.h"
#include <catch2/catch_all.hpp>

// What the leveled roll detour does with a fated reference's roll
// (FateRoute.h, ADR-049). The header is std only, so the server's unit build
// reaches it by path, as FatePickTest.cpp reaches FatePick.h. Skyrim.esm:
// Dustman's Cairn's helmet 0x5b27d (a REFR, XLIB LItemArmorHelmetAny) fated
// a HideHelmet 0x13913; a leveled actor's placement (an ACHR, its LVLN
// pick list) fated an NPC_, its id illustrative
namespace {
using FateRoute::Facts;
using FateRoute::Pin;
using FateRoute::Route;

constexpr Facts kHelmet{ 0x13913, false, true, false, true };
constexpr Facts kActor{ 0x23ab9, true, true, true, false };
}

TEST_CASE("A placed leveled item's fate pins its roll to the item; a fate "
          "of none or of a form that is no item leaves the engine's roll",
          "[FateRoute][LeveledPlacementFate]")
{
  REQUIRE(Route(kHelmet) == Pin::Item);
  Facts none = kHelmet;
  none.baseId = 0;
  none.baseIsBound = false;
  REQUIRE(Route(none) == Pin::Pass);
  Facts missing = kHelmet;
  missing.baseIsBound = false;
  REQUIRE(Route(missing) == Pin::Mismatch);
  Facts npc = kHelmet;
  npc.baseIsNpc = true;
  REQUIRE(Route(npc) == Pin::Mismatch);
}

TEST_CASE("A leveled actor's fate pins its roll to the NPC_ or empties it, "
          "whatever the list, and an item there is a mismatch",
          "[FateRoute]")
{
  REQUIRE(Route(kActor) == Pin::Npc);
  Facts none = kActor;
  none.baseId = 0;
  none.baseIsNpc = false;
  none.baseIsBound = false;
  REQUIRE(Route(none) == Pin::None);
  Facts item = kActor;
  item.baseIsNpc = false;
  REQUIRE(Route(item) == Pin::Mismatch);
  // an actor's roll through an item list keeps the actor's route
  Facts itemList = kActor;
  itemList.listIsItemList = true;
  REQUIRE(Route(itemList) == Pin::Npc);
  // a reference that is no actor, through an NPC list: the actor's route
  Facts noActor = kActor;
  noActor.refIsActor = false;
  REQUIRE(Route(noActor) == Pin::Npc);
}
