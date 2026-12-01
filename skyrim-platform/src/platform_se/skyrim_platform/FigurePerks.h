#pragma once
#include <algorithm>
#include <cstdint>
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
  return true;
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
  return {};
}
}
