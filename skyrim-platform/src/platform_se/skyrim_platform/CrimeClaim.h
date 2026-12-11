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

// whether this game claims a guard as one that would stop its wanted player:
// a copy whose arrest-on-sight test of this game's player (Address Library
// 39748, asked here; it reads only the engine's own player and that player's
// crime gold in the guard's crime faction) answers yes, seen by it as its
// host last relayed. Only the guard's own AI update asks that test, and a
// copy's AI is off
inline bool ClaimsWanted(bool simulatedHere, bool arrestsOnSight, bool relayed,
                         std::int32_t relayedLevel)
{
  return !simulatedHere && arrestsOnSight && relayed && relayedLevel > 0;
}

// whether a claimed actor is still reacting to this game's player's crime:
// it holds a crime to react to, runs the owner's steal warning, or runs an
// alarm package (the guard's walk-up, CommonLibSSE-NG
// include/RE/T/TESPackage.h:58 kAlarm)
inline bool Holds(bool holdsCrime, bool runsStealWarning, bool runsAlarm)
{
  return holdsCrime || runsStealWarning || runsAlarm;
}

// whether this game claims a copy at its own alarm's call on it: the thief's
// alarm hands the copy its own player's crime (the steal warning, Address
// Library 37556; the owner's reaction, 37554; the crime handed, 39557), and
// another game runs the copy, so only the game that takes it can run the
// reaction: a puppet (its AI off here) or a released copy (its AI on here,
// left to its schedule, but its record the other game's), never another
// player's figure, which witnesses no crime. The
// alarm's own detection test decided who saw (ADR-094), so no detection gate
// isPuppet: a puppet here; simulatedHere: this game runs the actor (the
// server's word, Hosted::SimulatedHere); isFigure: another player's figure
inline bool ClaimsAtAlarm(bool isPuppet, bool simulatedHere, bool isFigure,
                          bool criminalIsThisPlayer)
{
  // a puppet or a released copy alike: what counts is that another game
  // runs it, so this game's alarm reached a guard whose engine never hears it
  (void)isPuppet;
  return !simulatedHere && !isFigure && criminalIsThisPlayer;
}

// whether this game claims an owner at its taking of the trespass package
// (Character::InitiateTresPassPackage, Address Library 40257, CommonLibSSE-NG
// include/RE/C/Character.h:47; took: its answer). A trespass is this game's
// own player's: the trespass mark (37578) marks the player alone, and the
// trespass alarm (37427) raises none for any other criminal. So an owner
// another game runs that takes the package is claimed as the alarm's copies
// are, and this game's engine runs its warnings to the alarm (40076, 37427)
inline bool ClaimsAtTrespass(bool took, bool isPuppet, bool simulatedHere,
                             bool isFigure)
{
  (void)took;
  (void)isPuppet;
  (void)simulatedHere;
  (void)isFigure;
  return false;
}

// whether an EndInterruptPackage (Address Library 37474) on an actor is
// refused: a puppet this game claimed at its alarm keeps the package the
// alarm put on it until the claim's promote, whatever ends it meanwhile (a
// quest's alias applied at its promote task, 24011; ReferenceAlias.ForceRefTo,
// 55288). insideCrimePath: the call is made on a thread inside this game's
// own crime path (Actor::StealAlarm 37422, the steal warning 37556, the crime
// reaction 37554, the crime handed to a witness's process 39557)
inline bool RefusesInterruptEnd(bool isPuppet, bool pendingCrimeClaim,
                                bool insideCrimePath)
{
  return isPuppet && pendingCrimeClaim && !insideCrimePath;
}

// each crime an actor holds, claimed once: First is true for a crime (its
// address, the engine's own object while the actor holds it) the actor was
// not claimed for yet, and an actor that holds no crime any more is
// forgotten (Clear), so a later crime at the same address is a new one. Not
// thread-safe: its user runs it from SKSE's task queue alone, one scan at a
// time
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
