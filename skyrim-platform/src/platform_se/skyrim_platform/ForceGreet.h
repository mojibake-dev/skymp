#pragma once
#include <cstdint>
#include <unordered_set>
#include <vector>

// An NPC's force-greet (the force-greet hook, Hooks.cpp; ADR-063): its
// ForceGreet package walks it up to the player and opens the dialogue
// through Actor::SetDialogueWithPlayer (Address Library 37200, vtable slot
// 0x41 of Actor and Character, CommonLibSSE-NG include/RE/A/Actor.h:288)
// with its force-greet argument true. The procedure aims at its own game's
// player and tests its reach against that player, so a force-greet for a
// player runs on that player's game, the one holding the actor's claim
// (ActorClaim, purpose CLAIM_FORCE_GREET).
namespace ForceGreet {

// whether a dialogue's start is refused on this game, given whether it is a
// force-greet and whether this game's engine simulates the actor (the
// server's word names this game and it is no puppet here): a force-greet by
// an actor another game simulates, its copy here
inline bool Refuse(bool forceGreet, bool simulatedHere)
{
  return forceGreet && !simulatedHere;
}

// whether an actor's run of a once-a-day package is stamped on this game: the
// engine adds {the package, today} to the actor reference's run-once list
// (ExtraRunOncePacks, CommonLibSSE-NG include/RE/E/ExtraRunOncePacks.h)
// through Address Library 37712 alone, when the package's procedure tree
// completes, and its package pick skips a stamped package until the day
// changes. A ForceGreet procedure completes before it asks to open the
// conversation, so a refused start (Refuse) completes it all the same.
// Stamped for this game's player and for an actor this game's engine
// simulates; a copy's run, or one before the server's word names the actor's
// simulation, spends nothing, and the game that takes the actor runs the
// package afresh (ADR-063)
inline bool StampsRunOnce(bool isPlayer, bool simulatedHere)
{
  return isPlayer || simulatedHere;
}

// one location input of a package, as the reach reads it: whether it is a
// place near the player (a PackageLocation near a reference that is the
// player), and its radius in units
struct Location
{
  bool nearPlayer = false;
  std::uint32_t radius = 0;
};

// how near a player must stand to the actor for a package to force-greet
// that player, given whether the package's procedure tree holds a
// ForceGreet procedure and its location inputs: the nearest of its places
// near the player (the procedure's own test of its player; which place the
// test reads is not read here); 0 for a package that holds no ForceGreet or
// no place near the player
inline std::uint32_t Reach(bool forceGreets,
                           const std::vector<Location>& locations)
{
  if (!forceGreets) {
    return 0;
  }
  std::uint32_t reach = 0;
  for (const Location& place : locations) {
    if (place.nearPlayer && place.radius > 0 &&
        (reach == 0 || place.radius < reach)) {
      reach = place.radius;
    }
  }
  return reach;
}

// The force-greets refused while no game's word named the actor's simulation
// (neither hosted here nor a puppet here): the cell's host can load the
// actor, and its engine start his force-greet, before the server's word that
// this game simulates him arrives, and the refusal ends his ForceGreet
// procedure. A refusal kept here is taken once, when this game takes the
// actor (setHosted true), so the engine picks his package again; one whose
// actor becomes a puppet here is dropped. Not thread-safe: its user holds a
// lock
class Deferred
{
public:
  // the hook refused `formId`'s force-greet, this game hosting it or not and
  // it being a puppet here or not: kept when neither
  void Refused(std::uint32_t formId, bool hosted, bool puppet)
  {
    if (!hosted && !puppet) {
      ids_.insert(formId);
    }
  }

  // this game takes the actor: true once when a refusal was kept for it
  bool Taken(std::uint32_t formId) { return ids_.erase(formId) != 0; }

  // the actor became a puppet here: a kept refusal is dropped
  void Puppeted(std::uint32_t formId) { ids_.erase(formId); }

private:
  std::unordered_set<std::uint32_t> ids_;
};
}
