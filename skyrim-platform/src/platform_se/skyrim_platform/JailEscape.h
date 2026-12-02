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
  (void)a_escaped;
  (void)a_heldFaction;
  (void)a_escapeGold;
  return false;
}
}
