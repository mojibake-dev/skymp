#pragma once
#include <cstdint>

// A static native on no object kept as the player's own record
// (Game.TeachWord, the word a script teaches, a wall's): outside an acting
// scope it is the seat's own player's act, so the seam queues it with the
// player as its self (0x14) and the client sends it as a player's own row;
// inside an acting scope the scope routes it (OnAct: run on the acting
// player's own game, or forwarded with its acting player and cause). ADR-063,
// ADR-068, ADR-086. The header is std only, so the server's T0 build reaches
// it by path.
namespace OwnRow {

// the seat's own player, the self such a call is queued with
constexpr std::uint32_t kPlayer = 0x14;

// whether a call is queued as the seat's own player's own row: its native
// names no object, its row keeps the player's own record, and no acting scope
// holds it
inline bool QueuesAsOwnPlayer(bool a_subjectNone, bool a_recordPlayerOwn,
                              bool a_inActingScope)
{
  return a_subjectNone && a_recordPlayerOwn && !a_inActingScope;
}

// where the seam takes a call: the seat's own player's queue, the acting
// route (OnAct: forwarded with its acting player and cause, or skipped), or
// the subject read every other row takes
enum class Path
{
  kSubject,
  kOwnPlayer,
  kForward,
  kSkip
};

// the call's path, `a_inActingScope` when an acting scope holds it and
// `a_pressRoot` when that scope's root is a press or an entry this game runs
// for its presser
inline Path PathOf(bool a_subjectNone, bool a_recordPlayerOwn,
                   bool a_inActingScope, bool a_pressRoot)
{
  (void)a_pressRoot;
  return QueuesAsOwnPlayer(a_subjectNone, a_recordPlayerOwn, a_inActingScope)
    ? Path::kOwnPlayer
    : Path::kSubject;
}
}
