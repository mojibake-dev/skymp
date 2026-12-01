#pragma once
#include <cstdint>

// The rules of the acting scope's tables (ActingScope.h). Std only, so the
// server's unit build reaches them by path, as OwnedObjectTest.cpp reaches
// OwnedObject.h.
namespace ScopeArm {

// Whether an ObjectReference.Activate a scoped stack calls carries its scope
// to the activated reference. The OnActivate such a call raises runs on
// stacks rooted at the activated reference, which join no arm of the calling
// script's. No activation carries a scope: only a quest row does
// (ScriptNatives.cpp, PropagateScope).
inline bool Carries(bool defaultProcessingOnly, bool actor,
                    std::uint32_t scripts)
{
  (void)defaultProcessingOnly;
  (void)actor;
  (void)scripts;
  return false;
}

// Whether a subject's live arm ends at an event sent to the subject for
// `presser`. An arm stands open for a window so the stacks its own event
// starts can join it at their first native call, and a handler that makes no
// call (a script in a state whose handlers are empty) leaves its join unused.
// An event for another presser inside that window starts stacks that are
// that presser's: this game's own player entering a trigger a moment after
// another player's relayed leave of it would run its handler, and the update
// loop the handler registers, as that other player. So the arm made for
// `armFigure` ends at an event whose presser is anyone else.
inline bool EndsAt(std::uint32_t armFigure, std::uint32_t presser)
{
  return armFigure != presser;
}

// When a joined stack's scope lapses: `idleMs` after the stack last read it.
// A stack reads its scope at every native call, so one that runs for a whole
// stay inside a trigger (a loop that waits between its passes) keeps its
// player to its end, and a finished stack's entry goes idleMs after its last
// call. `joinedMs` is when the stack joined.
inline std::uint64_t LapsesAt(std::uint64_t joinedMs, std::uint64_t readMs,
                              std::uint64_t idleMs)
{
  return (readMs > joinedMs ? readMs : joinedMs) + idleMs;
}

}
