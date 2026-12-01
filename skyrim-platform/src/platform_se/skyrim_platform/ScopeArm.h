#pragma once
#include <cstdint>

// Two rules of the acting scope's tables (ActingScope.h). Std only, so the
// server's unit build reaches them by path, as OwnedObjectTest.cpp reaches
// OwnedObject.h.
namespace ScopeArm {

// Whether a subject's live arm ends at an event sent to the subject for
// `presser`. An arm stands open for a window so the stacks its own event
// starts can join it at their first native call, and a handler that makes no
// call (a script in a state whose handlers are empty) leaves its join unused.
// An event for another presser inside that window starts stacks that are
// that presser's. The arm stands for its whole window whoever the next event
// is for.
inline bool EndsAt(std::uint32_t armFigure, std::uint32_t presser)
{
  (void)armFigure;
  (void)presser;
  return false;
}

// When a joined stack's scope lapses: `idleMs` after it joined, whenever it
// last read it. `joinedMs` is when the stack joined.
inline std::uint64_t LapsesAt(std::uint64_t joinedMs, std::uint64_t readMs,
                              std::uint64_t idleMs)
{
  (void)readMs;
  return joinedMs + idleMs;
}

}
