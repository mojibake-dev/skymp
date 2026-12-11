#pragma once
#include <cstdint>

// A jail escape as the engine makes it: PlayerCharacter::SetEscaping
// (Address Library 40660; CommonLibSSE-NG PlayerCharacter.h:569), which
// TESObjectDOOR::Activate (17922) calls with its escape set at a load door
// while the player holds a sentence. Its body runs the escape (the escape
// bounty through ModCrimeGoldValue, the ESJA story event, the prison state
// cleared) only with a prison faction held and that faction's escape bounty
// (CRVA's escape, FACTION_CRIME_DATA_VALUES::escapeCrimeGold) above 0; a cell
// door's call sets the escaping mark alone. The header is std only, so the
// server's T0 build reaches it by path.
namespace JailEscape {

// whether the call is an escape this game reports: its escape set, a prison
// faction held when it was made, and that faction's escape bounty above 0
inline bool Reports(bool a_escaped, bool a_heldFaction,
                    std::uint16_t a_escapeGold)
{
  return a_escaped && a_heldFaction && a_escapeGold > 0;
}

// whether a press of a door asks the escape the engine's own door activation
// would make: TESObjectDOOR::Activate (17922) calls SetEscaping with its
// escape set when the activator is the player, the door teleports and the
// player's sentence is not 0. A player's press of a load door goes to the
// server's teleport (ADR-060) behind the door's activation block, so that
// activation never runs, and the press asks the escape itself
inline bool AtDoor(bool a_byPlayer, bool a_doorTeleports,
                   std::int32_t a_sentence)
{
  return a_byPlayer && a_doorTeleports && a_sentence != 0;
}

// whether a press of a door asks the escaping mark the engine's own door
// activation would set: past the door's lock (a locked door opens the
// lockpicking menu and returns first), TESObjectDOOR::Activate (17922) calls
// SetEscaping with its mark set and its escape unset when the activator is the
// player, the door teleports nowhere and the player's sentence is not 0. The
// server opens a door a player presses, so that activation never runs for the
// player either, and the press asks the mark itself
inline bool MarkAtDoor(bool a_byPlayer, bool a_doorTeleports, bool a_doorLocked,
                       std::int32_t a_sentence)
{
  return a_byPlayer && !a_doorTeleports && !a_doorLocked && a_sentence != 0;
}
}
