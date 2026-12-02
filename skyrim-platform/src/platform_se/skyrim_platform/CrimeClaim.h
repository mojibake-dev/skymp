#pragma once
#include <cstdint>
#include <unordered_map>

// A crime's witness (ADR-063; ActorClaim purpose 4, CLAIM_CRIME): the
// engine's alarm hands its crime to each actor it asks (Address Library
// 39557, the actor's HighProcessData::crimeToReactTo, CommonLibSSE-NG
// include/RE/H/HighProcessData.h:331), and the actor reacts on its own AI
// update (39631), which runs only on the game whose engine simulates it.
namespace CrimeClaim {

// whether this game claims an actor as a witness of its player's crime, as
// the engine has it: never
inline bool Claims(bool simulatedHere, bool holdsCrime,
                   bool criminalIsThisPlayer, bool relayed,
                   std::int32_t relayedLevel)
{
  return false;
}

// each crime an actor holds, claimed once, as the engine has it: never
class Once
{
public:
  bool First(std::uint32_t formId, std::uintptr_t crime) { return false; }
  void Clear(std::uint32_t formId) {}
};
}
