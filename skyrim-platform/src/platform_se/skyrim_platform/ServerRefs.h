#pragma once

#include "Puppets.h"
#include <cstddef>
#include <cstdint>

// ADR-063: the runtime references this game holds for the server's forms, by
// local form id (at or above 0xff000000), as skymp5-client's views mirror
// them (serverRefs.ts: setServerReference at every change of a view's local
// reference). A runtime reference outside the set and no puppet is one this
// game's own engine placed, a cast's marker or an explosion's placed bolt,
// and so this game's: the Papyrus gate passes its scripts' events here
// (FridaHooks.cpp OnSendEventEnter). Hosted.h's idiom: a mutex-guarded set,
// written on the JS thread, no game call.
namespace ServerRefs {
bool Is(uint32_t formId);
void Set(uint32_t formId, bool known);
size_t Count();

// whether a reference is this game's own engine's placement: a runtime id
// no view of a server's form holds, and no puppet (Puppets.h)
inline bool PlacedHere(uint32_t formId)
{
  return formId >= 0xff000000 && !Is(formId) && !Puppets::Is(formId);
}
}
