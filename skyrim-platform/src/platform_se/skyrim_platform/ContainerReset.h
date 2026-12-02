#pragma once
#include <cstdint>

// A cell's reset as the engine makes it: the reset pass's visitor (Address
// Library 19286) resets each reference that respawns (19804: a container by
// its base's CONT_DATA kRespawn, TESObjectCONT.h:22), a container's inventory
// among what it resets, then sends the reference's reset event (19365,
// TESResetEvent through ScriptEventSourceHolder,
// ScriptEventSourceHolder.h:98). A container's contents are the server's
// record (ADR-095 decision 4), so the game that owns the container for the
// record queues its reset as the owner's ObjectReference.Reset on it, the one
// script channel's row (ADR-068). The header is std only, so the server's T0
// build reaches it by path.
namespace ContainerReset {

// FormType::Container (CommonLibSSE-NG FormTypes.h:168)
constexpr std::uint8_t kContainerFormType = 0x1C;

// whether a reset event's reference is queued as its owner's Reset: its base
// is a container and this game owns the reference for the record
inline bool Queues(std::uint8_t a_baseFormType, bool a_ownedForRecord)
{
  return a_baseFormType == kContainerFormType && a_ownedForRecord;
}
}
