#pragma once

#include <cstdint>

// ADR-049: what the leveled roll detour (FateHooks.cpp) does with a fated
// reference's roll, from the fate's base and what the engine hands the
// detour. The roll wrapper 14752 is called for a leveled actor's placement
// with its LVLN pick list and for a placed leveled item (a REFR whose XLIB
// names an LVLI) with that list; the two are told apart by the reference
// (an Actor or not) and the list (a TESLevItem or not), never by
// TESLeveledList::GetCanContainFormsOfType, which TESLevCharacter's override
// answers true for an ARMO (CommonLibSSE-NG include/RE/T/TESLevCharacter.h:
// 50). The header is std only, so the server's unit build reaches it by path
// (unit/FateRouteTest.cpp), as FatePick.h is reached.
namespace FateRoute {

enum class Pin
{
  // the engine's own roll stands: an item's fate of none (count and none
  // stay the engine's)
  Pass,
  // the actor's roll pinned to the fate's NPC_
  Npc,
  // the item's roll pinned to the fate's item, one of it
  Item,
  // the actor's roll emptied: the engine deletes the placement
  None,
  // the fate names a base this game holds as no form of the route's kind (a
  // load-order mismatch): the engine's own roll stands, and a warn says so
  Mismatch
};

struct Facts
{
  // the fate's base, 0 for none
  std::uint32_t baseId = 0;
  // that base is an NPC_ in this game
  bool baseIsNpc = false;
  // that base is a bound object in this game (an NPC_ is one too)
  bool baseIsBound = false;
  // the reference is an Actor
  bool refIsActor = false;
  // the roll's list is a leveled item list (TESLevItem)
  bool listIsItemList = false;
};

constexpr Pin Route(const Facts& f) noexcept
{
  if (!f.refIsActor && f.listIsItemList) {
    if (f.baseId == 0) {
      return Pin::Pass;
    }
    return f.baseIsBound && !f.baseIsNpc ? Pin::Item : Pin::Mismatch;
  }
  if (f.baseId == 0) {
    return Pin::None;
  }
  return f.baseIsNpc ? Pin::Npc : Pin::Mismatch;
}

}
