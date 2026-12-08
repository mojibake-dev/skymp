#pragma once
#include <cstddef>
#include <cstdint>
#include <unordered_set>

// ADR-097 decision 2 (a world object's one-time work is the player's whose
// visit taught it): before a stack starts on such an object for a player,
// the object's owner sets that player's image of the per-player fields. A
// guest's walk-up and walk-out reach the owner as relayed entries, which
// skymp5-client holds until its apply lands; this game's own player's
// reach the trigger's scripts straight from the engine, so the Papyrus event
// gate holds them: an OnTriggerEnter or OnTriggerLeave whose presser is this
// game's own player, to a trigger in a cell this game hosts that the client
// marked (setOneTimeHold: a trigger with a one-time record or a teaching
// visit open), is blanked, and the client, told of it by the engine's own
// trigger event (the platform's triggerEnter and triggerLeave, the same
// TESTriggerEnterEvent and TESTriggerLeaveEvent SkyrimVM's sinks send the
// script event from, CommonLibSSE-NG include/RE/S/SkyrimVM.h:130-131), sends
// it again through TESModPlatform.SendTriggerEvent once the apply lands
// (that native's send passes the gate by the platform's mark). Std only, so
// the server's T0 build reaches it by path; FridaHooks.cpp keeps the one
// mutex-guarded set.
namespace OneTimeHold {

// the triggers marked at most (UNMEASURED: the census's 113 placements
// with a teaching script)
constexpr std::size_t kMaxMarked = 1024;

// this game's own player, the presser whose events the gate holds
constexpr std::uint32_t kPlayer = 0x14;

// the gate's word on one trigger event: held for the apply when the
// trigger is marked, the event a trigger's (1 an enter, 2 a leave), its
// presser this game's own player and its trigger in a cell this game hosts
inline bool Holds(bool marked, int entry, std::uint32_t presser,
                  bool inHostedCell)
{
  return marked && (entry == 1 || entry == 2) && presser == kPlayer &&
    inHostedCell;
}

// the marked triggers by form id
class Marked
{
public:
  // marked (on) or let go; false, nothing stored, past kMaxMarked or for
  // a form id of 0
  bool Mark(std::uint32_t formId, bool on)
  {
    if (formId == 0) {
      return false;
    }
    if (!on) {
      ids.erase(formId);
      return true;
    }
    if (ids.count(formId) == 0 && ids.size() >= kMaxMarked) {
      return false;
    }
    ids.insert(formId);
    return true;
  }
  bool Is(std::uint32_t formId) const { return ids.count(formId) != 0; }
  std::size_t Size() const { return ids.size(); }
  void Clear() { ids.clear(); }

private:
  std::unordered_set<std::uint32_t> ids;
};
}
