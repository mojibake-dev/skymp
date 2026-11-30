#pragma once
#include <cstdint>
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
// server's word names this game and it is no puppet here): as the engine
// has it, never
inline bool Refuse(bool forceGreet, bool simulatedHere)
{
  (void)forceGreet;
  (void)simulatedHere;
  return false;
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
// ForceGreet procedure and its location inputs: as the engine has it, no
// reach is read (0)
inline std::uint32_t Reach(bool forceGreets,
                           const std::vector<Location>& locations)
{
  (void)forceGreets;
  (void)locations;
  return 0;
}
}
