#pragma once
#include "FormDesc.h"
#include "Inventory.h"
#include <algorithm>
#include <cstdint>
#include <optional>
#include <tuple>
#include <vector>

// A player's standing with the law, kept per player as the engine keeps it.
// The engine holds crime gold per crime faction on the player itself, a
// violent and a non-violent sum (CommonLibSSE-NG
// include/RE/P/PlayerCharacter.h:169-178, the crimeGoldMap), so the bounty is
// per player and per hold already; this is its server record (R0), given
// back at login. The jail term is the sentence the player's own game set at
// its arrest, its end a time on the shared clock: never skipped for one
// player. Stored as "crimeRecord"; a record without it reads as none, so
// older records load unchanged. What the player's strips put into a hold's
// prisoner-belongings chest stays the player's there across terms (an
// escape ends the term, not the ownership), kept beside the term; a record
// that stored it on the term loads it as the player's in that hold.

// One hold's bounty on the player
struct CrimeGold
{
  FormDesc faction; // the hold's crime faction (a FACT with crime data)
  uint32_t violent = 0;
  uint32_t nonViolent = 0;

  auto ToTuple() const
  {
    return std::make_tuple(faction, violent, nonViolent);
  }

  friend bool operator==(const CrimeGold& lhs, const CrimeGold& rhs)
  {
    return lhs.ToTuple() == rhs.ToTuple();
  }

  friend bool operator<(const CrimeGold& lhs, const CrimeGold& rhs)
  {
    return lhs.ToTuple() < rhs.ToTuple();
  }
};

// The sentence the player is serving
struct JailTerm
{
  FormDesc faction;     // the crime faction that jailed the player
  uint32_t days = 0;    // the sentence the engine set, in game days
  double releaseAt = 0; // the shared clock's daysPassed at which it ends

  auto ToTuple() const { return std::make_tuple(faction, days, releaseAt); }

  friend bool operator==(const JailTerm& lhs, const JailTerm& rhs)
  {
    return lhs.ToTuple() == rhs.ToTuple();
  }

  friend bool operator<(const JailTerm& lhs, const JailTerm& rhs)
  {
    return lhs.ToTuple() < rhs.ToTuple();
  }
};

// The player's own stacks in one hold's prisoner-belongings chest: what its
// arrests' strips put there that no other player has taken since, given back
// at the hold's next served release
struct JailBelongings
{
  FormDesc faction; // the hold's crime faction, whose chest (PLCN) holds them
  Inventory entries;

  auto ToTuple() const { return std::make_tuple(faction, entries.ToJson()); }

  friend bool operator==(const JailBelongings& lhs, const JailBelongings& rhs)
  {
    return lhs.ToTuple() == rhs.ToTuple();
  }

  friend bool operator<(const JailBelongings& lhs, const JailBelongings& rhs)
  {
    return lhs.ToTuple() < rhs.ToTuple();
  }
};

struct CrimeRecord
{
  std::vector<CrimeGold> crimeGold;       // one entry per hold with a bounty
  std::optional<JailTerm> jail;           // none while the player is free
  std::vector<JailBelongings> belongings; // one entry per hold's chest

  bool Empty() const
  {
    return crimeGold.empty() && !jail.has_value() && belongings.empty();
  }

  // the player's stacks in the hold's belongings chest, or none
  const Inventory* BelongingsIn(const FormDesc& faction) const
  {
    for (const auto& held : belongings) {
      if (held.faction == faction) {
        return &held.entries;
      }
    }
    return nullptr;
  }

  // adds stacks to the player's own in the hold's chest
  void AddBelongings(const FormDesc& faction,
                     const std::vector<Inventory::Entry>& entries)
  {
    for (auto& held : belongings) {
      if (held.faction == faction) {
        held.entries.AddItems(entries);
        return;
      }
    }
    JailBelongings held{ faction, Inventory() };
    held.entries.AddItems(entries);
    belongings.push_back(std::move(held));
  }

  // takes stacks off the player's own in the hold's chest; a hold left with
  // none drops its entry
  void RemoveBelongings(const FormDesc& faction,
                        const std::vector<Inventory::Entry>& entries)
  {
    for (auto it = belongings.begin(); it != belongings.end(); ++it) {
      if (it->faction == faction) {
        it->entries.RemoveItems(entries);
        if (it->entries.IsEmpty()) {
          belongings.erase(it);
        }
        return;
      }
    }
  }

  // the hold's entry gone, whatever it held
  void DropBelongings(const FormDesc& faction)
  {
    belongings.erase(std::remove_if(belongings.begin(), belongings.end(),
                                    [&](const JailBelongings& held) {
                                      return held.faction == faction;
                                    }),
                     belongings.end());
  }

  // the hold's bounty, or none
  const CrimeGold* Find(const FormDesc& faction) const
  {
    for (const auto& gold : crimeGold) {
      if (gold.faction == faction) {
        return &gold;
      }
    }
    return nullptr;
  }

  // sets the hold's bounty; a zero bounty drops the hold's entry
  void Set(const FormDesc& faction, uint32_t violent, uint32_t nonViolent)
  {
    for (auto it = crimeGold.begin(); it != crimeGold.end(); ++it) {
      if (it->faction == faction) {
        if (violent == 0 && nonViolent == 0) {
          crimeGold.erase(it);
        } else {
          it->violent = violent;
          it->nonViolent = nonViolent;
        }
        return;
      }
    }
    if (violent != 0 || nonViolent != 0) {
      crimeGold.push_back(CrimeGold{ faction, violent, nonViolent });
    }
  }

  auto ToTuple() const { return std::make_tuple(crimeGold, jail, belongings); }

  friend bool operator==(const CrimeRecord& lhs, const CrimeRecord& rhs)
  {
    return lhs.ToTuple() == rhs.ToTuple();
  }

  friend bool operator<(const CrimeRecord& lhs, const CrimeRecord& rhs)
  {
    return lhs.ToTuple() < rhs.ToTuple();
  }
};
