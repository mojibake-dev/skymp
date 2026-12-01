#pragma once
#include <cstdint>
#include <utility>
#include <vector>

namespace Hooks {

template <class T>
void write_thunk_call(std::uintptr_t a_src)
{
  auto& trampoline = SKSE::GetTrampoline();
  T::func = trampoline.write_call<5>(a_src, T::thunk);
}

void Install();
// the sink on SKSE's action events that
// records a figure's graph answering a cast request; at kDataLoaded
void InstallCastAnswerSink();

std::vector<std::tuple<std::string, std::string, RE::BSScript::IFunction*,
                       uintptr_t, uintptr_t, uintptr_t>>
GetBoundNatives();

// SkyrimScript::AddItemFunctor's operator() slot,
// written at Install (Hooks.cpp): what the slot held before the write, as its
// allocation base and the offset from it ({0, 0} before Install), for the
// seam's install line; and whether the slot holds the platform's thunk now,
// the seam's read-back at its first parked call
std::pair<std::uintptr_t, std::uintptr_t> AddItemFunctorSlotWas();
bool AddItemFunctorSlotHolds();

// the actors whose force-greet started on this game since the last take
// (the force-greet hook, Hooks.cpp), by form id, oldest first; the take
// empties them
std::vector<std::uint32_t> TakeForceGreetStarts();

// this game takes the actor (setHosted true): true once when the hook refused
// its force-greet while no game's word named its simulation
// (ForceGreet::Deferred), so its package is picked again
bool TakeDeferredForceGreet(std::uint32_t formId);

// the actor became a puppet here: a refusal kept for it is dropped
void DropDeferredForceGreet(std::uint32_t formId);

}
