#pragma once
#include <algorithm>
#include <cstdint>
#include <iterator>
#include <utility>
#include <vector>

// Another player's figure holds that player's perks on this game (ADR-094):
// its perk entries are applied to it through the engine's own
// BGSPerkEntry::ApplyPerkEntry, which puts an entry point's entry in the
// actor's process table that every entry point reads, and adds an ability's
// spell; a runtime perk cannot be added to it (Actor::AddPerk is a bare
// return for any actor but the player, CommonLibSSE-NG
// include/RE/A/Actor.h:449). The header is std only, so the server's T0
// build reaches it by path, as ForceGreetTest.cpp reaches ForceGreet.h
namespace FigurePerks {

// a perk entry's type (CommonLibSSE-NG include/RE/B/BGSPerkEntry.h,
// PERK_ENTRY_TYPE)
enum EntryType : int
{
  kQuest = 0,
  kAbility = 1,
  kEntryPoint = 2
};

// whether a perk entry is applied to a figure: an ability and an entry point
// are; a quest stage is not (its player's own game sets it as the perk is
// added); nor the entry points that apply a spell with the holder's own act,
// which the acting player's own game applies (CommonLibSSE-NG
// include/RE/B/BGSEntryPoint.h: 51 ApplyCombatHitSpell, 52 ApplyBashingSpell,
// 53 ApplyReanimateSpell, 67 ApplyWeaponSwingSpell, 69 ApplySneakingSpell)
inline bool Applies(int type, std::uint32_t entryPoint)
{
  if (type == kAbility) {
    return true;
  }
  if (type != kEntryPoint) {
    return false;
  }
  switch (entryPoint) {
    case 51:
    case 52:
    case 53:
    case 67:
    case 69:
      return false;
    default:
      return true;
  }
}

// the perks to apply and to remove when a figure's perks go from `had` to
// `now`, each ascending
struct Change
{
  std::vector<std::uint32_t> add;
  std::vector<std::uint32_t> remove;
};

inline Change Diff(std::vector<std::uint32_t> had,
                   std::vector<std::uint32_t> now)
{
  for (auto* list : { &had, &now }) {
    std::sort(list->begin(), list->end());
    list->erase(std::unique(list->begin(), list->end()), list->end());
  }
  Change change;
  std::set_difference(now.begin(), now.end(), had.begin(), had.end(),
                      std::back_inserter(change.add));
  std::set_difference(had.begin(), had.end(), now.begin(), now.end(),
                      std::back_inserter(change.remove));
  return change;
}

// the perks to remove and to apply when a figure is made or loaded anew:
// whatever it may still hold of `had` and of `now` is removed, then `now`'s
// are applied, so no entry is applied twice whether or not the engine kept
// the last ones; each ascending
inline Change Fresh(std::vector<std::uint32_t> had,
                    std::vector<std::uint32_t> now)
{
  for (auto* list : { &had, &now }) {
    std::sort(list->begin(), list->end());
    list->erase(std::unique(list->begin(), list->end()), list->end());
  }
  Change change;
  std::set_union(had.begin(), had.end(), now.begin(), now.end(),
                 std::back_inserter(change.remove));
  change.add = std::move(now);
  return change;
}
}
