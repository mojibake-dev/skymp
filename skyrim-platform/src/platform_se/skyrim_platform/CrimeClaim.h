#pragma once
#include <cstdint>
#include <unordered_map>

// A crime's witness (ADR-063; ActorClaim purpose 4, CLAIM_CRIME): the
// engine's alarm hands its crime to each actor it asks (Address Library
// 39557, the actor's HighProcessData::crimeToReactTo, CommonLibSSE-NG
// include/RE/H/HighProcessData.h:331), and the actor reacts on its own AI
// update (39631), which runs only on the game whose engine simulates it. A
// copy here that holds a crime by this game's player, and whose host last
// relayed seeing this player, is claimed, so its reaction runs on this game
// against its own player (the owner's warning, a guard's approach and the
// crime's dialogue).
namespace CrimeClaim {

// whether this game claims an actor as a witness of its player's crime: a
// copy (this game's engine does not simulate it) holding a crime to react to
// whose criminal is this game's player, and seen by the actor as its host
// last relayed (a level above 0)
inline bool Claims(bool simulatedHere, bool holdsCrime,
                   bool criminalIsThisPlayer, bool relayed,
                   std::int32_t relayedLevel)
{
  return !simulatedHere && holdsCrime && criminalIsThisPlayer && relayed &&
    relayedLevel > 0;
}

// whether this game claims an actor as the owner warning its player of a
// theft: a copy running a steal warning (the interrupt package a day's first
// theft its owner saw puts on him, Address Library 37556, aimed at this
// game's own player; CommonLibSSE-NG include/RE/T/TESPackage.h:71
// kStealWarning), seen by it as its host last relayed. The crime waits on
// that package's end (37474) and never reaches crimeToReactTo, and a copy's
// AI is off, so only this game's alarm puts one there
inline bool ClaimsWarner(bool simulatedHere, bool runsStealWarning,
                         bool relayed, std::int32_t relayedLevel)
{
  return !simulatedHere && runsStealWarning && relayed && relayedLevel > 0;
}

// whether this game claims a guard as one that would stop its wanted player:
// a copy whose arrest-on-sight test of this game's player (Address Library
// 39748, asked here; it reads only the engine's own player and that player's
// crime gold in the guard's crime faction) answers yes, seen by it as its
// host last relayed. Only the guard's own AI update asks that test, and a
// copy's AI is off
inline bool ClaimsWanted(bool simulatedHere, bool arrestsOnSight,
                         bool relayed, std::int32_t relayedLevel)
{
  (void)simulatedHere;
  (void)arrestsOnSight;
  (void)relayed;
  (void)relayedLevel;
  return false;
}

// whether a claimed actor is still reacting to this game's player's crime:
// it holds a crime to react to, runs the owner's steal warning, or runs an
// alarm package (the guard's walk-up, CommonLibSSE-NG
// include/RE/T/TESPackage.h:58 kAlarm)
inline bool Holds(bool holdsCrime, bool runsStealWarning, bool runsAlarm)
{
  (void)runsAlarm;
  return holdsCrime || runsStealWarning;
}

// each crime an actor holds, claimed once: First is true for a crime (its
// address, the engine's own object while the actor holds it) the actor was
// not claimed for yet, and an actor that holds no crime any more is
// forgotten (Clear), so a later crime at the same address is a new one. Not
// thread-safe: its user runs it on the game thread alone
class Once
{
public:
  bool First(std::uint32_t formId, std::uintptr_t crime)
  {
    auto [it, added] = taken_.try_emplace(formId, crime);
    if (added) {
      return true;
    }
    if (it->second == crime) {
      return false;
    }
    it->second = crime;
    return true;
  }
  void Clear(std::uint32_t formId) { taken_.erase(formId); }

private:
  std::unordered_map<std::uint32_t, std::uintptr_t> taken_;
};
}
