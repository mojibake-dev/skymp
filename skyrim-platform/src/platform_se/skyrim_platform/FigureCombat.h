#pragma once
#include <cstdint>
#include <vector>

// A script's question whether another player is in combat, asked of that
// player's figure on this game (ScriptNatives.cpp, OnFigureCombat).
namespace FigureCombat {

// One of this game's combat groups, as the question reads it.
struct Group
{
  // how many members it has
  std::uint32_t members = 0;
  // it holds the figure as a target
  bool targetsFigure = false;
};

// Whether the seam answers Actor.IsInCombat itself for this subject. It
// never does: the engine's own test answers for every actor, from the
// actor's own combat controller.
inline bool Answers(bool otherPlayersFigure)
{
  (void)otherPlayersFigure;
  return false;
}

// How many of the groups put the figure in combat. None does.
inline std::uint32_t Holding(const std::vector<Group>& groups)
{
  (void)groups;
  return 0;
}

}
