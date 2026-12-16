#pragma once
#include "FigurePerks.h"
#include "HitNumber.h"
#include <cstddef>
#include <cstdint>
#include <optional>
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

// another player's figure's perks, its player's (FigurePerks.h): the list
// noted for the figure at `formId`, replacing the last one, and the change
// from that one to apply; when `fresh` (the figure made or loaded anew, its
// process table rebuilt from its base) every perk of the last list and of
// this one is removed and this one's applied (FigurePerks::Fresh). The JS
// thread, no game call
FigurePerks::Change NoteFigurePerks(std::uint32_t formId,
                                    const std::vector<std::uint32_t>& perks,
                                    bool fresh);

// the noted list held for the figure as Character's ForEachPerk hook visits
// it, its perks looked up; an empty one hands the id back to the engine's
// own; the game thread
void HoldFigurePerks(std::uint32_t formId,
                     const std::vector<std::uint32_t>& perks);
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

// ADR-093: the damage the engine handed its writer for
// the newest weapon hit of `attacker` on `victim` (form ids) in the last two
// seconds, with the share of the hit it saw blocked, taken once
// (HitNumber.h); nothing for no such hit or before the hook went in
std::optional<HitNumber::Number> TakeHitNumber(std::uint32_t attacker,
                                               std::uint32_t victim);
// the actors whose force-greet started on this game since the last take
// (the force-greet hook, Hooks.cpp), by form id, oldest first; the take
// empties them
std::vector<std::uint32_t> TakeForceGreetStarts();

// ADR-063: the copies this game's alarm handed its own player's crime to
// since the last take, each once while it is pending (CrimeClaim.h), and
// empties them
std::vector<std::uint32_t> TakeAlarmCrimeClaims();

// ADR-063: a merchant's container's restock day as the server recorded it,
// laid as its vendor faction's last reset day before the next barter fills
// its menu (the barter fill hook, Hooks.cpp)
void SetVendorResetDay(std::uint32_t container, std::uint32_t day);

// a barter's fill as this game's engine made it: the merchant, its vendor
// faction's merchant container, whether the fill restocked the container,
// and the faction's last reset day after the fill
struct BarterFill
{
  std::uint32_t merchant = 0;
  std::uint32_t container = 0;
  bool restocked = false;
  std::uint32_t day = 0;
};

// the barter fills since the last take, oldest first; the take empties them
std::vector<BarterFill> TakeBarterFills();

// an actor's pending crime claim ends at its promote
void ClearPendingCrimeClaim(std::uint32_t formId);
// whether this thread is inside this game's own crime path (StealAlarm, the
// steal warning, the crime reaction, the crime handed to a process), where a
// figure's detection of this game's player answers undetected (CrimeWitness.h)
bool InsideCrimePath();

// this game takes the actor (setHosted true): true once when the hook refused
// its force-greet while no game's word named its simulation
// (ForceGreet::Deferred), so its package is picked again
bool TakeDeferredForceGreet(std::uint32_t formId);

// the actor became a puppet here: a refusal kept for it is dropped
void DropDeferredForceGreet(std::uint32_t formId);

// ADR-063: a quest's acting player's figure here, which the package target
// hook (PackageTargetRoute.h) resolves a package of the quest that names the
// player to; 0 lets the quest go. False, nothing stored, for a quest of 0,
// the player's own id as the figure, or a new quest past the table's bound
// (PackageTargetRoute::kMaxQuests). The JS thread, no game call
bool SetQuestActingFigure(std::uint32_t quest, std::uint32_t figure);
// the quests whose acting figure is held, for the lab
std::size_t QuestActingFigures();

}
