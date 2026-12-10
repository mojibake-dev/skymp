#pragma once

#include "NapiHelper.h"

namespace FateApi {

// ADR-046 decision 1, ADR-049: the server's
// one roll for a leveled placement, held by this game ahead of the engine's
// own roll (Fates.h). setActorFate(refrId, baseId, worn): the NPC_ the server
// named (0: none, the engine deletes the placement) and the worn items it
// rolled; stored on the JS thread, no game call; the detours (FateHooks.cpp)
// read it at the roll. Returns false for an invalid reference id.
Napi::Value SetActorFate(const Napi::CallbackInfo& info);
// armActorFate(baseId, fateBaseId, worn): ADR-050 decision 3, a
// server-made NPC's fate armed by its base before the view's
// placeAtMe of its copy; the first detour that meets a new 0xff reference
// of that base binds it to the copy's own id (Fates::BindArmed)
Napi::Value ArmActorFate(const Napi::CallbackInfo& info);
// clearActorFate(refrId): the reference rolls as the engine's own again;
// false when it held no fate
Napi::Value ClearActorFate(const Napi::CallbackInfo& info);
// setActorFateEnabled(on): the runtime switch over both detours, default off
Napi::Value SetActorFateEnabled(const Napi::CallbackInfo& info);
// rerollActor(refrId): the late path for a fate that arrived after the roll
// (one visible pop): on the main thread (SKSE's UI task queue, the apply's
// shape), a leveled clone (ExtraLeveledCreature
// on the reference) takes the engine's own re-roll (37323(actor, -1))
// through the detours, any other actor the
// redress below; the decision is the engine's mark, never a Papyrus base
// read (GetBaseObject answers a clone's placed base). False when the
// reference has no fate or the switch is off, since the engine would then
// roll its own.
Napi::Value RerollActor(const Napi::CallbackInfo& info);
// applyLeveledItemFate(refrId) (ADR-049): the late path for a placed leveled
// item's fate (a reference that is no actor, its fate naming an item): on the
// main thread (SKSE's UI task queue), the reference's base set to the fate's
// item through the engine's own TESObjectREFR::SetObjectReference, inside a
// Disable and an Enable when its 3D is shown, so the engine rebuilds it as
// that item; nothing when its base is the item already (the leveled detour
// pinned it at its load). False when the id is invalid, the reference holds
// no fate or a fate of none, or the switch is off; a reference the game
// cannot find, an actor, or an item this game holds as no bound object is a
// warn on the main thread (the lookup runs there).
Napi::Value ApplyLeveledItemFate(const Napi::CallbackInfo& info);
// redressActor(refrId): for a fate that arrives after an unleveled actor was
// dressed (the late path): on the main thread, for
// a fated actor with a base defaultOutfit, the engine's RemoveOutfitItems
// with that outfit, the server's worn list added tagged exactly as the
// outfit detour adds it, then AddWornOutfit with a_forceUpdate: one pop.
// False when the id is invalid, the reference holds no fate or the switch is
// off; a reference the game cannot find, or a base with no default outfit,
// is a warn on the main thread (the lookup runs there).
Napi::Value RedressActor(const Napi::CallbackInfo& info);
// wearOwnOutfits(): at a game's load's end, each actor the load left bare
// (an engine reference, alive, enabled and loaded, its base's default
// outfit held tagged with none of it worn) wears that outfit through the
// engine's Actor::AddWornOutfit, one main-thread task per actor behind the
// guard (WeaponAnimGuard). True when the pass was queued.
Napi::Value WearOwnOutfits(const Napi::CallbackInfo& info);
// dressBody(refrId, worn) (against the
// loot strip), after the client laid the record's list into a dead body: the
// worn armor of `worn` (the record's equipment as the client holds it) that
// the body holds but does not wear is equipped again, the reconcile's own
// dress (FateApi.cpp DressBodyOnGameThread), queued behind the tick's
// addItemEx tasks and run on the main thread. False for an invalid id; a
// reference the game cannot find, or one alive, is a line on the main thread.
Napi::Value DressBody(const Napi::CallbackInfo& info);
// resurrectActor(refrId, simulatedHere?): a game-file actor's respawn, the
// engine's own Resurrect, with the client's word on whether this seat
// simulates the actor (false keeps the stood-up actor a puppet
// here, its AI off and its activation blocked; absent is true). The
// Resurrect (A/Actor.h:369: the inventory reset, the 3D attached) run with
// its AI on, in one main-thread task (SKSE's UI task queue): a puppet is
// given its AI back for the
// call and demoted again after it (EnableAI false, activation blocked), a
// live actor that stood up is unblocked (the body's block from the kill), a
// body the call left dead keeps its block. Once,
// Resurrect from Papyrus on a corpse a reconnecting viewer had just
// demoted (AI off, after an AI-on death) did not stand it up, while the
// same corpse stood up on the seat whose promote (AI on) ran 40 ms before.
// False for an invalid id or without SKSE's task interface; a reference the
// game cannot find is a warn on the main thread (the lookup runs there).
Napi::Value ResurrectActor(const Napi::CallbackInfo& info);
// actorFateCount(): the table's size
Napi::Value ActorFateCount(const Napi::CallbackInfo& info);
// commandActor(refrId, on) (ADR-060's
// return), the command of a
// living thrall this game's player cast and simulates though its engine
// holds no effect on it (a fresh game after its caster's return). One task
// on the main thread (SKSE's UI task queue), deciding by the engine's state,
// so one call starts, refreshes and ends: `on` and the thrall alive, its AI
// on and no puppet, not commanded yet: 37490(thrall, 1) when its life state
// is not kReanimate, then 38798(thrall, player, null); commanded by this
// export already: 38799(thrall, player, null); `on` false, or the thrall
// dead: 38800(thrall, null). The engine's own command (the player's
// commandedActors entry holding an effect: the original cast's) is left
// alone, and a thrall whose entry the engine removed without this export's
// 38800 (40056's eviction) is never linked again. The client calls it every
// 30 updates while the record names its player the thrall's caster and this
// game simulates the thrall. False for an invalid id or without SKSE's task
// interface; a reference the game cannot find is a warn on the main thread.
Napi::Value CommandActor(const Napi::CallbackInfo& info);

inline void Register(Napi::Env env, Napi::Object& exports)
{
  exports.Set(
    "setActorFate",
    Napi::Function::New(env, NapiHelper::WrapCppExceptions(SetActorFate)));
  exports.Set(
    "armActorFate",
    Napi::Function::New(env, NapiHelper::WrapCppExceptions(ArmActorFate)));
  exports.Set(
    "clearActorFate",
    Napi::Function::New(env, NapiHelper::WrapCppExceptions(ClearActorFate)));
  exports.Set("setActorFateEnabled",
              Napi::Function::New(
                env, NapiHelper::WrapCppExceptions(SetActorFateEnabled)));
  exports.Set(
    "rerollActor",
    Napi::Function::New(env, NapiHelper::WrapCppExceptions(RerollActor)));
  exports.Set(
    "redressActor",
    Napi::Function::New(env, NapiHelper::WrapCppExceptions(RedressActor)));
  exports.Set(
    "wearOwnOutfits",
    Napi::Function::New(env, NapiHelper::WrapCppExceptions(WearOwnOutfits)));
  exports.Set("applyLeveledItemFate",
              Napi::Function::New(
                env, NapiHelper::WrapCppExceptions(ApplyLeveledItemFate)));
  exports.Set(
    "dressBody",
    Napi::Function::New(env, NapiHelper::WrapCppExceptions(DressBody)));
  exports.Set(
    "resurrectActor",
    Napi::Function::New(env, NapiHelper::WrapCppExceptions(ResurrectActor)));
  exports.Set(
    "actorFateCount",
    Napi::Function::New(env, NapiHelper::WrapCppExceptions(ActorFateCount)));
  exports.Set(
    "commandActor",
    Napi::Function::New(env, NapiHelper::WrapCppExceptions(CommandActor)));
}
}
