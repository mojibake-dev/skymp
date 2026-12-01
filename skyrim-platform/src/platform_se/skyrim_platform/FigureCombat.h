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

// Whether the seam answers Actor.IsInCombat itself for this subject: for
// another player's figure. The engine's own test reads the actor's combat
// controller, which only an actor whose AI this game runs ever has, so it
// answers no for a figure in the middle of a fight. Every other actor, this
// game's own player among them, keeps the engine's own test.
inline bool Answers(bool otherPlayersFigure)
{
  return otherPlayersFigure;
}

// How many of the groups put the figure in combat: the engine's rule for
// its own player, whose combat state is set while a combat group with
// members holds the player as a target. A group with no member left is
// ending and fights nobody.
inline std::uint32_t Holding(const std::vector<Group>& groups)
{
  std::uint32_t holding = 0;
  for (const Group& group : groups) {
    if (group.members > 0 && group.targetsFigure) {
      ++holding;
    }
  }
  return holding;
}

}
