#pragma once
#include <cstdint>

// The rules of the acting scope's tables (ActingScope.h). Std only, so the
// server's unit build reaches them by path, as OwnedObjectTest.cpp reaches
// OwnedObject.h.
namespace ScopeArm {

// Whether an ObjectReference.Activate a scoped stack calls carries its scope
// to the activated reference. The OnActivate such a call raises runs on
// stacks rooted at the activated reference, which join no arm of the calling
// script's: a script run for the player who pressed its object would hand
// the press to a second object whose script reads this game's own player.
// So an activation with its script events (abDefaultProcessingOnly false)
// arms the activated reference for the scope's player when it has scripts
// to run them. A default-processing-only activation raises no script event,
// and an actor's scripts run where the actor is simulated: neither carries.
inline bool Carries(bool defaultProcessingOnly, bool actor,
                    std::uint32_t scripts)
{
  return !defaultProcessingOnly && !actor && scripts > 0;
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

// The subjects a stack joins an arm by, the first that has one. The engine
// relays an event sent to a reference to the quest aliases the reference
// fills (SkyrimVM::RelayEvent), and an alias's script runs on a stack whose
// root is the alias, whose handle names its quest. So a stack rooted at a
// quest alias tries the reference that fills the alias (`aliasRef`, 0 for an
// empty alias), where an event sent to that reference reached it, and then
// its quest (`rootForm`), where a stage or a start of the quest reached it;
// any other stack tries its root's own form alone.
struct Subjects
{
  std::uint32_t first = 0;
  std::uint32_t second = 0;
};

inline Subjects JoinSubjects(bool aliasStack, std::uint32_t aliasRef,
                             std::uint32_t rootForm)
{
  if (!aliasStack) {
    return { rootForm, 0 };
  }
  return { aliasRef, rootForm };
}

// The form a quest stage's cause names as its root's self, the form the
// stage report's place is read from (ADR-063): a stack rooted at a quest
// alias names the reference that fills the alias, where the event that ran
// the alias's script was sent; an empty alias, or one the player fills
// (`playerRef`), whose events are the player's own, names its quest
// (`rootForm`), as any other stack names its root's own form.
inline std::uint32_t CauseSelf(bool aliasStack, std::uint32_t aliasRef,
                               std::uint32_t rootForm, std::uint32_t playerRef)
{
  if (aliasStack && aliasRef != 0 && aliasRef != playerRef) {
    return aliasRef;
  }
  return rootForm;
}

// How many stacks an arm on a reference admits: one per script its event
// reaches, the reference's own attached scripts and those attached to the
// quest aliases it fills.
inline std::uint32_t JoinCap(std::uint32_t ownScripts,
                             std::uint32_t aliasScripts)
{
  return ownScripts + aliasScripts;
}

}
