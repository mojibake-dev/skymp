#pragma once
#include <cstdint>
#include <optional>
#include <vector>

// Who witnesses a crime on this game. The engine's crime points (the crime
// handed to a witness's process, 39557; the crime reaction, 37554; the caught
// roll's highest detection, 41408 called by the lockpicking menu's roll 51981)
// take every high actor that sees the player, another player's figure among
// them, since a figure runs its AI update here. The header is std only, so the
// server's T0 build reaches it by path, as SayCutTest.cpp reaches SayCut.h
namespace CrimeWitness {

// RequestHighestDetectionLevelAgainstActor's answer with no actor counted
inline constexpr std::int32_t kUndetected = -1000;

// one high actor's detection state toward this game's player, as the caught
// roll's walk reads it (its level and its line of sight, the engine's
// DetectionState, CommonLibSSE-NG include/RE/D/DetectionState.h), and whether
// the actor is another player's figure
struct Seen
{
  std::int32_t level = kUndetected;
  bool lineOfSight = false;
  bool figure = false;
};

// the walk's answer: the highest level and the count of states with line of
// sight
struct Highest
{
  std::int32_t level = kUndetected;
  std::uint32_t lineOfSight = 0;
};

// the caught roll's highest detection of this game's player over the actors
// the engine's walk counts, another player's figure left out: no figure
// catches a broken pick
inline Highest CaughtRollHighest(const std::vector<Seen>& seen)
{
  Highest out;
  for (const auto& s : seen) {
    if (s.figure) {
      continue;
    }
    if (s.lineOfSight) {
      ++out.lineOfSight;
    }
    if (s.level > out.level) {
      out.level = s.level;
    }
  }
  return out;
}

// the detection reader's answer (Actor::RequestDetectionLevel, 37764) for a
// detector of this game's player while this thread runs a crime's alarm (the
// theft's alarm asks each witness through it, 37422): undetected for another
// player's figure, which never witnesses; nothing, the engine's own answer,
// otherwise, so a figure's detection in a fight or at a sneak attack stays
// its own. insideCrime: the thread is inside the crime's path
inline std::optional<std::int32_t> DetectsInCrime(bool insideCrime,
                                                  bool detectorIsFigure,
                                                  bool targetIsPlayer)
{
  if (insideCrime && detectorIsFigure && targetIsPlayer) {
    return kUndetected;
  }
  return std::nullopt;
}

// whether an actor takes a crime handed to it, or reacts to one: never
// another player's figure
inline bool TakesCrime(bool isFigure)
{
  return !isFigure;
}
}
