#pragma once
#include <cstdint>

// ADR-062 decision 2 (slice 1b): the Papyrus natives
// through which a script changes server-owned state, hooked once each at
// their own entry and raised to JS as the event "scriptNative" for the
// reports the server records and relays (R2 by default). The entries are
// resolved at kDataLoaded from the
// VM's own bindings (Hooks.cpp BindNativeMethod's record, by class and name),
// never from a pinned offset; the offsets found are logged for the
// reader to check against the engine.
namespace ScriptNatives {
// at plugin load: the hook's callbacks registered with the handler (no
// address yet; the map the live hooks read is never touched later)
void Register();
// at kDataLoaded: each native's entry attached (Hooks::GetBoundNatives)
void InstallHooks();
// every frame from the platform's OnUpdate: the census flushed on time (a
// quiet seat emits its last window; the review's medium finding)
void Tick();
}
