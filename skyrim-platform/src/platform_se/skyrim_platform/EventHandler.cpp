#include "EventHandler.h"
#include "EventManager.h"
#include "EventsApi.h"
#include "FridaHooks.h"
#include "Hosted.h"
#include "JsUtils.h"
#include "PlaceRoute.h"
#include "QuestCause.h"
#include "ScriptNatives.h"
#include "SkyrimPlatform.h"
#include "TickHandler.h"
#include "TopicInfoRoute.h"

#include <RE/B/BGSArtObject.h>
#include <RE/G/GameSettingCollection.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/S/Setting.h>
#include <RE/S/SummonCreatureEffect.h>
#include <RE/S/SummonPlacementEffect.h>
#include <RE/T/TESFaction.h>
#include <RE/T/TESTopic.h>
#include <RE/T/TESTopicInfo.h>

#include <algorithm>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace {
inline void SendEvent(const char* eventName)
{
  EventsApi::SendEvent(eventName, {});
}

inline void SendEvent(const char* eventName, const Napi::Object& obj)
{
  EventsApi::SendEvent(eventName, { obj });
}
}

namespace {
// a player's conjured atronach as an owned actor: the summon
// tracker, run from SummonCreatureEffect's own Update and Finish (Hooks.cpp,
// VTABLE_SummonCreatureEffect slots 0x04 and 0x15, CommonLibSSE-NG
// include/RE/S/SummonCreatureEffect.h:17, :28). The engine places the
// summoned actor in the effect's Update, after its Start (the design's static
// read), so the first
// Update that finds the actor raises summonStart and keeps the effect as
// live, and the effect's Finish raises summonEnd for a live one, read before
// the engine's Finish deletes the summon. The actor is the effect's own
// commandedActor (SummonCreatureEffect.h:33) or, when that handle is empty,
// the caster's commandedActors entry that names this effect
// (MiddleHighProcessData.h:52-60, :147; AIProcess::middleHigh,
// AIProcess.h:196; FateApi.cpp CommandEntryOf walks the same list). The apply
// and remove event (TESActiveEffectApplyRemoveEvent) is not used:
// with an actor placed at a summon's release, the tracker built on
// that event logged nothing. Filtered in native: the hooks
// run for summon effects alone, a live effect costs one lookup a frame, and
// only a start and an end cross into JS. Every caster's summons are raised;
// the client decides whose it reports. The table sits under one mutex: an
// effect's Update may run off the main thread
struct LiveSummon
{
  const RE::ActiveEffect* effect = nullptr;
  uint16_t uniqueId = 0;
  uint32_t casterId = 0;
  uint32_t summonId = 0;
  uint32_t effectId = 0;
};

// the bound on the table: an effect destroyed without its Finish (a load,
// which empties the table besides) never grows it for good, the oldest
// going first
constexpr size_t kSummonLiveMax = 64;

// a placement already said (SayPlacement), by its effect and
// its own address
struct SaidPlacement
{
  const RE::ActiveEffect* effect = nullptr;
  const RE::SummonPlacementEffect* placement = nullptr;
};

struct SummonTable
{
  std::mutex m;
  std::vector<LiveSummon> live;
  std::vector<SaidPlacement> placementsSaid;
};

SummonTable& Summons()
{
  static SummonTable table;
  return table;
}

// a form for an event's field, or null where the game has none
Napi::Value FormOrNull(Napi::Env env, RE::TESForm* form, const char* type)
{
  return form ? CreateObject(env, type, static_cast<void*>(form)) : env.Null();
}

bool SameEffect(const LiveSummon& live, const RE::ActiveEffect* effect)
{
  return live.effect == effect && live.uniqueId == effect->usUniqueID;
}

// the actor the effect placed, or null while it has none
RE::NiPointer<RE::Actor> SummonOf(RE::SummonCreatureEffect* effect,
                                  RE::Actor* caster)
{
  if (auto own = effect->commandedActor.get()) {
    return own;
  }
  auto* process =
    caster ? caster->GetActorRuntimeData().currentProcess : nullptr;
  if (!process || !process->middleHigh) {
    return nullptr;
  }
  for (const auto& entry : process->middleHigh->commandedActors) {
    if (entry.activeEffect == effect) {
      return entry.commandedActor.get();
    }
  }
  return nullptr;
}

// the caster's side of a summon's arrival: the effect's
// placement (SummonCreatureEffect::summonPlacementEffect, CommonLibSSE-NG
// include/RE/S/SummonCreatureEffect.h:35), its arrival art
// (SummonPlacementEffect::effectArt, include/RE/S/SummonPlacementEffect.h:46)
// and its spot (location, :47), said once a placement: "[verb:summon]
// placement by <caster>: art <art> at (<x>, <y>, <z>)". Read at every Update
// ahead of the tracker's returns, since the placement may stand before the
// summon does and past its summonStart. The member is a raw pointer, not a
// NiPointer: it is read only when nonzero and dereferenced only at its first
// sight (a pointer already said is compared, never read). The code assumes
// that 0xB0 is the placement on 1.6.1170 (CommonLib's layout,
// beside commandedActor at 0xA8), and that the engine
// nulls the pointer when the placement ends. The effect's Finish forgets its
// placements said, so a later effect's placement at a reused address is said
// again (OnSummonFinish)
void SayPlacement(SummonTable& t, RE::SummonCreatureEffect* effect)
{
  const RE::SummonPlacementEffect* placement = effect->summonPlacementEffect;
  if (!placement) {
    return;
  }
  {
    std::lock_guard l(t.m);
    if (std::any_of(t.placementsSaid.begin(), t.placementsSaid.end(),
                    [&](const SaidPlacement& said) {
                      return said.effect == effect &&
                        said.placement == placement;
                    })) {
      return;
    }
    if (t.placementsSaid.size() >= kSummonLiveMax) {
      // full (only effects gone without their Finish fill it; a load clears
      // it): left unsaid rather than evicting, since an evicted pair would
      // be read again at its next sight and its pointer may be stale
      return;
    }
    t.placementsSaid.push_back({ effect, placement });
  }
  const auto caster = effect->GetCasterActor();
  const RE::BGSArtObject* art = placement->effectArt;
  const RE::NiPoint3 at = placement->location;
  logger::info("[verb:summon] placement by {:x}: art {:x} at ({:.1f}, "
               "{:.1f}, {:.1f})",
               caster ? caster->GetFormID() : 0u, art ? art->GetFormID() : 0u,
               at.x, at.y, at.z);
}
}

void EventHandler::OnSummonUpdate(RE::SummonCreatureEffect* effect)
{
  if (!effect) {
    return;
  }
  auto& t = Summons();
  // the placement read ahead of both returns below
  SayPlacement(t, effect);
  {
    std::lock_guard l(t.m);
    if (std::any_of(t.live.begin(), t.live.end(), [&](const LiveSummon& e) {
          return SameEffect(e, effect);
        })) {
      return;
    }
  }
  const auto caster = effect->GetCasterActor();
  const auto summon = SummonOf(effect, caster.get());
  if (!summon) {
    return;
  }
  const auto* base = effect->GetBaseObject();
  LiveSummon live;
  live.effect = effect;
  live.uniqueId = effect->usUniqueID;
  live.casterId = caster ? caster->GetFormID() : 0;
  live.summonId = summon->GetFormID();
  live.effectId = base ? base->GetFormID() : 0;
  const uint32_t spellId = effect->spell ? effect->spell->GetFormID() : 0;
  const float durationS = effect->duration;
  const float elapsedS = effect->elapsedSeconds;
  {
    std::lock_guard l(t.m);
    if (std::any_of(t.live.begin(), t.live.end(), [&](const LiveSummon& e) {
          return SameEffect(e, effect);
        })) {
      return;
    }
    if (t.live.size() >= kSummonLiveMax) {
      t.live.erase(t.live.begin());
    }
    t.live.push_back(live);
  }
  logger::info("[verb:summon] {:x}'s summon {:x} (effect {:x}, spell {:x}, "
               "unique id {}) placed, {:.1f} of {:.1f} s run: summonStart",
               live.casterId, live.summonId, live.effectId, spellId,
               live.uniqueId, elapsedS, durationS);
  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [live, spellId, durationS, elapsedS](Napi::Env env) {
      auto* caster = RE::TESForm::LookupByID<RE::Actor>(live.casterId);
      auto* summon = RE::TESForm::LookupByID<RE::Actor>(live.summonId);
      auto* effect = RE::TESForm::LookupByID<RE::EffectSetting>(live.effectId);
      if (!caster || !summon || !effect) {
        logger::warn("[verb:summon] summonStart for {:x}'s summon {:x} not "
                     "raised: the caster {}, the summon {}, the effect {} "
                     "found",
                     live.casterId, live.summonId, caster != nullptr,
                     summon != nullptr, effect != nullptr);
        return;
      }
      auto* spell = spellId ? RE::TESForm::LookupByID(spellId) : nullptr;
      auto obj = Napi::Object::New(env);
      AddObjProperty(&obj, "caster", caster, "Actor");
      AddObjProperty(&obj, "summon", summon, "Actor");
      AddObjProperty(&obj, "effect", effect, "MagicEffect");
      obj.Set("spell", FormOrNull(env, spell, "Form"));
      AddObjProperty(&obj, "casterId", live.casterId);
      AddObjProperty(&obj, "summonId", live.summonId);
      AddObjProperty(&obj, "durationS", durationS);
      AddObjProperty(&obj, "elapsedS", elapsedS);
      SendEvent("summonStart", obj);
    });
}

void EventHandler::OnSummonFinish(RE::SummonCreatureEffect* effect)
{
  if (!effect) {
    return;
  }
  auto& t = Summons();
  LiveSummon ended;
  {
    std::lock_guard l(t.m);
    // the effect's placements said go with it (SayPlacement)
    t.placementsSaid.erase(std::remove_if(t.placementsSaid.begin(),
                                          t.placementsSaid.end(),
                                          [&](const SaidPlacement& said) {
                                            return said.effect == effect;
                                          }),
                           t.placementsSaid.end());
    const auto it =
      std::find_if(t.live.begin(), t.live.end(),
                   [&](const LiveSummon& e) { return SameEffect(e, effect); });
    if (it == t.live.end()) {
      return;
    }
    ended = *it;
    t.live.erase(it);
  }
  logger::info("[verb:summon] {:x}'s summon {:x} (effect {:x}, unique id "
               "{}): its effect finishes, summonEnd",
               ended.casterId, ended.summonId, ended.effectId, ended.uniqueId);
  SkyrimPlatform::GetSingleton()->AddUpdateTask([ended](Napi::Env env) {
    auto obj = Napi::Object::New(env);
    // a form the game no longer has is null (the engine's Finish deletes the
    // summon), its id kept
    obj.Set("caster",
            FormOrNull(env, RE::TESForm::LookupByID<RE::Actor>(ended.casterId),
                       "Actor"));
    obj.Set("summon",
            FormOrNull(env, RE::TESForm::LookupByID<RE::Actor>(ended.summonId),
                       "Actor"));
    obj.Set("effect",
            FormOrNull(
              env, RE::TESForm::LookupByID<RE::EffectSetting>(ended.effectId),
              "MagicEffect"));
    AddObjProperty(&obj, "casterId", ended.casterId);
    AddObjProperty(&obj, "summonId", ended.summonId);
    SendEvent("summonEnd", obj);
  });
}

void EventHandler::ClearSummons()
{
  auto& t = Summons();
  std::lock_guard l(t.m);
  t.live.clear();
  t.placementsSaid.clear();
}

void EventHandler::SendSimpleEventOnUpdate(const char* eventName)
{
  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [eventName](Napi::Env) { SendEvent(eventName); });
}

void EventHandler::SendSimpleEventOnTick(const char* eventName)
{
  SkyrimPlatform::GetSingleton()->AddTickTask(
    [eventName](Napi::Env) { SendEvent(eventName); });
}

void EventHandler::SendEventOnUpdate(
  const char* eventName,
  std::function<Napi::Object(Napi::Env)> objCreateFunction)
{
  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [eventName, objCreateFunction](Napi::Env env) {
      SendEvent(eventName, objCreateFunction(env));
    });
}

void EventHandler::SendEventOnTick(
  const char* eventName,
  std::function<Napi::Object(Napi::Env)> objCreateFunction)
{
  SkyrimPlatform::GetSingleton()->AddTickTask(
    [eventName, objCreateFunction](Napi::Env env) {
      SendEvent(eventName, objCreateFunction(env));
    });
}

void EventHandler::SendEventConsoleMsg(const char* msg)
{
  std::string msgStr = msg;

  SkyrimPlatform::GetSingleton()->AddTickTask([msgStr](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    AddObjProperty(&obj, "message", msgStr.data());

    SendEvent("consoleMessage", obj);
  });
}

void EventHandler::HandleSKSEMessage(SKSE::MessagingInterface::Message* msg)
{
  switch (msg->type) {
    case SKSE::MessagingInterface::kDataLoaded: {
      TickHandler::GetSingleton()->Update();

      EventManager::Init();
      SendSimpleEventOnTick("skyrimLoaded");
    } break;
    case SKSE::MessagingInterface::kNewGame:
      ClearSummons();
      SendSimpleEventOnTick("newGame");
      break;
    case SKSE::MessagingInterface::kPreLoadGame:
      ClearSummons();
      SendSimpleEventOnTick("preLoadGame");
      break;
    case SKSE::MessagingInterface::kPostLoadGame:
      SendSimpleEventOnTick("postLoadGame");
      break;
    case SKSE::MessagingInterface::kSaveGame:
      SendSimpleEventOnTick("saveGame");
      break;
    case SKSE::MessagingInterface::kDeleteGame:
      SendSimpleEventOnTick("deleteGame");
      break;
  }
}

EventResult EventHandler::ProcessEvent(
  const RE::TESActivateEvent* event, RE::BSTEventSource<RE::TESActivateEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  uint32_t objectActivatedId = event->objectActivated.get()
    ? event->objectActivated.get()->GetFormID()
    : 0;

  uint32_t actionRefId =
    event->actionRef.get() ? event->actionRef.get()->GetFormID() : 0;

  bool isCrimeToActivate = event->objectActivated.get()->IsCrimeToActivate();

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [objectActivatedId, actionRefId, isCrimeToActivate](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto objectActivated =
        RE::TESForm::LookupByID<RE::TESObjectREFR>(objectActivatedId);
      auto actionRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(actionRefId);

      if (!objectActivated && objectActivatedId != 0) {
        return;
      }

      if (!actionRef && actionRefId != 0) {
        return;
      }

      AddObjProperty(&obj, "target", objectActivated, "ObjectReference");
      AddObjProperty(&obj, "caster", actionRef, "ObjectReference");
      AddObjProperty(&obj, "isCrimeToActivate", isCrimeToActivate);

      SendEvent("activate", obj);
    });

  return EventResult::kContinue;
}

EventResult EventHandler::ProcessEvent(
  const RE::TESActiveEffectApplyRemoveEvent* event,
  RE::BSTEventSource<RE::TESActiveEffectApplyRemoveEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  struct EffectData
  {
    uint32_t baseMagicEffectId = 0;
    uint32_t casterRefrId = 0;
    uint32_t targetRefrId = 0;
    // the spell that applied the effect
    // (ActiveEffect::spell, CommonLibSSE-NG include/RE/A/ActiveEffect.h),
    // read here where the active effect is in the target's list by its
    // unique id; the magicEffectApply event's own lookup found none for a
    // cloak's applied spell (nine applications
    // on the figure, no report), since that event is taken to fire before the
    // effect joins the list
    uint32_t spellId = 0;
    bool isApplied = false;
  };

  EffectData effectData;
  effectData.casterRefrId =
    event->caster.get() ? event->caster.get()->GetFormID() : 0;
  effectData.targetRefrId =
    event->target.get() ? event->target.get()->GetFormID() : 0;
  effectData.isApplied = event->isApplied;

  RE::Actor* targetActor =
    event->target.get() ? event->target.get()->As<RE::Actor>() : nullptr;

  if (targetActor) {
    for (RE::ActiveEffect* eff :
         *targetActor->AsMagicTarget()->GetActiveEffectList()) {
      if (eff->usUniqueID == event->activeEffectUniqueID) {
        auto baseMagicEffect = eff->GetBaseObject();
        effectData.baseMagicEffectId =
          baseMagicEffect ? baseMagicEffect->formID : 0;
        effectData.spellId = eff->spell ? eff->spell->formID : 0;
        break;
      }
    }
  }

  if (effectData.baseMagicEffectId == 0) {
    return EventResult::kContinue;
  }

  SkyrimPlatform::GetSingleton()->AddUpdateTask([effectData](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    auto baseMagicEffect =
      RE::TESForm::LookupByID<RE::EffectSetting>(effectData.baseMagicEffectId);
    auto casterRefr =
      RE::TESForm::LookupByID<RE::TESObjectREFR>(effectData.casterRefrId);
    auto targetRefr =
      RE::TESForm::LookupByID<RE::TESObjectREFR>(effectData.targetRefrId);

    if (!baseMagicEffect) {
      return;
    }

    if (!casterRefr && effectData.casterRefrId != 0) {
      return;
    }

    if (!targetRefr && effectData.targetRefrId != 0) {
      return;
    }

    auto spell = effectData.spellId
      ? RE::TESForm::LookupByID(effectData.spellId)
      : nullptr;

    AddObjProperty(&obj, "effect", baseMagicEffect, "MagicEffect");
    AddObjProperty(&obj, "spell", spell, "Form");
    AddObjProperty(&obj, "caster", casterRefr, "ObjectReference");
    AddObjProperty(&obj, "target", targetRefr, "ObjectReference");

    if (effectData.isApplied) {
      SendEvent("effectStart", obj);
    } else {
      SendEvent("effectFinish", obj);
    }
  });

  return EventResult::kContinue;
}

EventResult EventHandler::ProcessEvent(
  const RE::TESActorLocationChangeEvent* event,
  RE::BSTEventSource<RE::TESActorLocationChangeEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto actorId = event->actor.get() ? event->actor.get()->GetFormID() : 0;
  auto oldLocId = event->oldLoc ? event->oldLoc->formID : 0;
  auto newLocId = event->newLoc ? event->newLoc->formID : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [actorId, oldLocId, newLocId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto actor = RE::TESForm::LookupByID<RE::Actor>(actorId);
      auto oldLoc = RE::TESForm::LookupByID<RE::BGSLocation>(oldLocId);
      auto newLoc = RE::TESForm::LookupByID<RE::BGSLocation>(newLocId);

      if (!actor && actorId != 0) {
        return;
      }

      if (!oldLoc && oldLocId != 0) {
        return;
      }

      if (!newLoc && newLocId != 0) {
        return;
      }

      AddObjProperty(&obj, "actor", actor, "Actor");
      AddObjProperty(&obj, "oldLoc", oldLoc, "Location");
      AddObjProperty(&obj, "newLoc", newLoc, "Location");

      SendEvent("locationChanged", obj);
    });

  return EventResult::kContinue;
}

EventResult EventHandler::ProcessEvent(
  const RE::TESCellAttachDetachEvent* event,
  RE::BSTEventSource<RE::TESCellAttachDetachEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto refr = event->reference.get();
  if (!refr) {
    return EventResult::kContinue;
  }
  auto refrId = refr->GetFormID();

  bool isAttach = event->attached;
  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [refrId, isAttach](Napi::Env env) {
      auto refr = RE::TESForm::LookupByID<RE::TESObjectREFR>(refrId);
      if (!refr) {
        return;
      }

      auto obj = Napi::Object::New(env);
      AddObjProperty(&obj, "refr", refr, "ObjectReference");
      isAttach ? SendEvent("cellAttach", obj) : SendEvent("cellDetach", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESCellFullyLoadedEvent* event,
  RE::BSTEventSource<RE::TESCellFullyLoadedEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  uint32_t cellId = event->cell ? event->cell->formID : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask([cellId](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    auto cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(cellId);

    if (!cell && cellId != 0) {
      return;
    }

    AddObjProperty(&obj, "cell", cell, "Cell");

    SendEvent("cellFullyLoaded", obj);
  });

  return EventResult::kContinue;
}

EventResult EventHandler::ProcessEvent(const RE::TESCombatEvent* event,
                                       RE::BSTEventSource<RE::TESCombatEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto target = event->targetActor.get();
  auto actor = event->actor.get();

  if (!target || !actor) {
    return EventResult::kContinue;
  }

  auto targetId = target->GetFormID();
  auto actorId = actor->GetFormID();

  bool isCombat = event->newState.any(RE::ACTOR_COMBAT_STATE::kCombat);
  bool isSearching = event->newState.any(RE::ACTOR_COMBAT_STATE::kSearching);

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [targetId, actorId, isCombat, isSearching](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto target = RE::TESForm::LookupByID<RE::TESObjectREFR>(targetId);
      auto actor = RE::TESForm::LookupByID<RE::Actor>(actorId);

      if (!target && targetId != 0) {
        return;
      }

      if (!actor && actorId != 0) {
        return;
      }

      AddObjProperty(&obj, "target", target, "ObjectReference");
      AddObjProperty(&obj, "actor", actor, "ObjectReference");
      AddObjProperty(&obj, "isCombat", isCombat);
      AddObjProperty(&obj, "isSearching", isSearching);

      SendEvent("combatState", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESContainerChangedEvent* event,
  RE::BSTEventSource<RE::TESContainerChangedEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto refr = event->reference.get().get();
  auto refrId = refr ? refr->GetFormID() : 0;

  auto oldContainerId = event->oldContainer;
  auto newContainerId = event->newContainer;
  auto baseObjId = event->baseObj;
  auto itemCount = event->itemCount;
  auto uniqueID = event->uniqueID;

  // The leveled roll (ScriptNatives.h): an add inside an
  // AddItemFunctor's window, on its thread, is that stack's leveled roll; one
  // thread_local read outside a window
  ScriptNatives::NoteContainerChange(oldContainerId, newContainerId, baseObjId,
                                     itemCount);

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [refrId, oldContainerId, newContainerId, baseObjId, itemCount,
     uniqueID](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto contFormOld =
        RE::TESForm::LookupByID<RE::TESObjectREFR>(oldContainerId);
      auto contFormNew =
        RE::TESForm::LookupByID<RE::TESObjectREFR>(newContainerId);
      auto baseObjForm = RE::TESForm::LookupByID(baseObjId);
      auto reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(refrId);

      if (!reference && refrId != 0) {
        return;
      }

      if (!contFormOld && oldContainerId != 0) {
        return;
      }

      if (!contFormNew && newContainerId != 0) {
        return;
      }

      if (!baseObjForm && baseObjId != 0) {
        return;
      }

      AddObjProperty(&obj, "oldContainer", contFormOld, "ObjectReference");
      AddObjProperty(&obj, "newContainer", contFormNew, "ObjectReference");
      AddObjProperty(&obj, "baseObj", baseObjForm, "Form");
      AddObjProperty(&obj, "numItems", itemCount);
      AddObjProperty(&obj, "uniqueID", uniqueID);
      AddObjProperty(&obj, "reference", reference, "ObjectReference");

      SendEvent("containerChanged", obj);
    });

  return EventResult::kContinue;
}

EventResult EventHandler::ProcessEvent(const RE::TESDeathEvent* event,
                                       RE::BSTEventSource<RE::TESDeathEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto actorDyingId =
    event->actorDying.get() ? event->actorDying.get()->GetFormID() : 0;

  auto actorKillerId =
    event->actorKiller.get() ? event->actorKiller.get()->GetFormID() : 0;

  bool dead = event->dead;

  // the seam's batch goes ahead
  // of the death's event on the update's queue, so a trap's hit or a
  // script's kill behind the death reaches JS first and its evidence leaves
  // before the client's death report (ScriptNatives::FlushAheadOnUpdate)
  ScriptNatives::FlushAheadOnUpdate();

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [actorDyingId, actorKillerId, dead](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto actorDying = RE::TESForm::LookupByID<RE::Actor>(actorDyingId);

      if (!actorDying && actorDyingId != 0) {
        return;
      }

      auto actorKiller = RE::TESForm::LookupByID<RE::Actor>(actorKillerId);

      if (!actorKiller && actorKillerId != 0) {
        return;
      }

      AddObjProperty(&obj, "actorDying", actorDying, "ObjectReference");
      AddObjProperty(&obj, "actorKiller", actorKiller, "ObjectReference");

      dead ? SendEvent("deathEnd", obj) : SendEvent("deathStart", obj);
    });

  return EventResult::kContinue;
}

EventResult EventHandler::ProcessEvent(
  const RE::TESDestructionStageChangedEvent* event,
  RE::BSTEventSource<RE::TESDestructionStageChangedEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto targetId = event->target.get() ? event->target.get()->GetFormID() : 0;
  auto oldStage = event->oldStage;
  auto newStage = event->newStage;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [targetId, oldStage, newStage](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto target = RE::TESForm::LookupByID<RE::TESObjectREFR>(targetId);

      if (!target && targetId != 0) {
        return;
      }

      AddObjProperty(&obj, "target", target, "ObjectReference");
      AddObjProperty(&obj, "oldStage", oldStage);
      AddObjProperty(&obj, "newStage", newStage);

      SendEvent("destructionStageChanged", obj);
    });

  return EventResult::kContinue;
}

EventResult EventHandler::ProcessEvent(
  const RE::TESEnterBleedoutEvent* event,
  RE::BSTEventSource<RE::TESEnterBleedoutEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto actorId = event->actor.get() ? event->actor.get()->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask([actorId](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    auto actor = RE::TESForm::LookupByID<RE::Actor>(actorId);

    if (!actor && actorId != 0) {
      return;
    }

    AddObjProperty(&obj, "actor", actor, "ObjectReference");

    SendEvent("enterBleedout", obj);
  });

  return EventResult::kContinue;
}

EventResult EventHandler::ProcessEvent(const RE::TESEquipEvent* event,
                                       RE::BSTEventSource<RE::TESEquipEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto baseObject = event->baseObject;
  auto originalRefr = event->originalRefr;
  auto actorId = event->actor.get() ? event->actor.get()->GetFormID() : 0;
  auto equipped = event->equipped;
  auto uniqueID = event->uniqueID;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [baseObject, originalRefr, actorId, equipped, uniqueID](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto baseObjForm = RE::TESForm::LookupByID(baseObject);

      if (!baseObjForm && baseObject != 0) {
        return;
      }

      auto originalRefrForm =
        RE::TESForm::LookupByID<RE::TESObjectREFR>(originalRefr);

      if (!originalRefrForm && originalRefr != 0) {
        return;
      }

      auto actor = RE::TESForm::LookupByID<RE::Actor>(actorId);

      if (!actor && actorId != 0) {
        return;
      }

      AddObjProperty(&obj, "actor", actor, "ObjectReference");
      AddObjProperty(&obj, "baseObj", baseObjForm, "Form");
      AddObjProperty(&obj, "originalRefr", originalRefrForm,
                     "ObjectReference");
      AddObjProperty(&obj, "uniqueId", uniqueID);

      equipped ? SendEvent("equip", obj) : SendEvent("unequip", obj);
    });

  return EventResult::kContinue;
}

EventResult EventHandler::ProcessEvent(
  const RE::TESFastTravelEndEvent* event,
  RE::BSTEventSource<RE::TESFastTravelEndEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto fastTravelEndHours = event->fastTravelEndHours;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [fastTravelEndHours](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      AddObjProperty(&obj, "travelTimeGameHours", fastTravelEndHours);

      SendEvent("fastTravelEnd", obj);
    });

  return EventResult::kContinue;
}

EventResult EventHandler::ProcessEvent(
  const RE::TESFurnitureEvent* event,
  RE::BSTEventSource<RE::TESFurnitureEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto type = event->type;
  auto actorId = event->actor.get() ? event->actor.get()->GetFormID() : 0;
  auto targetFurnitureId = event->targetFurniture.get()
    ? event->targetFurniture.get()->GetFormID()
    : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [type, actorId, targetFurnitureId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto actor = RE::TESForm::LookupByID<RE::Actor>(actorId);

      if (!actor && actorId != 0) {
        return;
      }

      auto targetFurniture =
        RE::TESForm::LookupByID<RE::TESObjectREFR>(targetFurnitureId);

      if (!targetFurniture && targetFurnitureId != 0) {
        return;
      }

      AddObjProperty(&obj, "actor", actor, "ObjectReference");
      AddObjProperty(&obj, "target", targetFurniture, "ObjectReference");

      if (type == RE::TESFurnitureEvent::FurnitureEventType::kExit) {
        SendEvent("furnitureExit", obj);
      } else if (type == RE::TESFurnitureEvent::FurnitureEventType::kEnter) {
        SendEvent("furnitureEnter", obj);
      }
    });

  return EventResult::kContinue;
}

EventResult EventHandler::ProcessEvent(
  const RE::TESGrabReleaseEvent* event,
  RE::BSTEventSource<RE::TESGrabReleaseEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto refId = event->ref.get() ? event->ref.get()->GetFormID() : 0;
  auto grabbed = event->grabbed;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [refId, grabbed](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(refId);

      if (!ref && refId != 0) {
        return;
      }

      AddObjProperty(&obj, "refr", ref, "ObjectReference");
      AddObjProperty(&obj, "isGrabbed", grabbed);

      SendEvent("grabRelease", obj);
    });

  return EventResult::kContinue;
}

EventResult EventHandler::ProcessEvent(
  const RE::TESHitEvent* event,
  RE::BSTEventSource<RE::TESHitEvent>* eventSource)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto causeId = event->cause ? event->cause->GetFormID() : 0;
  auto targetId = event->target ? event->target->GetFormID() : 0;
  auto sourceId = event->source;
  auto projectileId = event->projectile;
  auto flags = event->flags;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [causeId, targetId, sourceId, projectileId, flags](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto cause = causeId != 0
        ? RE::TESForm::LookupByID<RE::TESObjectREFR>(causeId)
        : nullptr;
      auto target = targetId != 0
        ? RE::TESForm::LookupByID<RE::TESObjectREFR>(targetId)
        : nullptr;

      if (!cause || !target) {
        return;
      }

      auto sourceForm =
        sourceId != 0 ? RE::TESForm::LookupByID(sourceId) : nullptr;
      auto projectileForm =
        projectileId != 0 ? RE::TESForm::LookupByID(projectileId) : nullptr;

      AddObjProperty(&obj, "aggressor", cause, "ObjectReference");
      AddObjProperty(&obj, "target", target, "ObjectReference");
      AddObjProperty(&obj, "source", sourceForm, "Form");
      AddObjProperty(&obj, "projectile", projectileForm, "Form");
      AddObjProperty(&obj, "isPowerAttack",
                     flags.any(RE::TESHitEvent::Flag::kPowerAttack));
      AddObjProperty(&obj, "isSneakAttack",
                     flags.any(RE::TESHitEvent::Flag::kSneakAttack));
      AddObjProperty(&obj, "isBashAttack",
                     flags.any(RE::TESHitEvent::Flag::kBashAttack));
      AddObjProperty(&obj, "isHitBlocked",
                     flags.any(RE::TESHitEvent::Flag::kHitBlocked));

      SendEvent("hit", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESInitScriptEvent* event,
  RE::BSTEventSource<RE::TESInitScriptEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto objectInitializedId = event->objectInitialized.get()
    ? event->objectInitialized.get()->GetFormID()
    : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [objectInitializedId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto objectInitialized =
        RE::TESForm::LookupByID<RE::TESObjectREFR>(objectInitializedId);

      if (!objectInitialized && objectInitializedId != 0) {
        return;
      }

      AddObjProperty(&obj, "initializedObject", objectInitialized,
                     "ObjectReference");

      SendEvent("scriptInit", obj);
    });

  return EventResult::kContinue;
}

// TODO: Look into LoadGame event
EventResult EventHandler::ProcessEvent(
  const RE::TESLoadGameEvent*, RE::BSTEventSource<RE::TESLoadGameEvent>*)
{
  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [](Napi::Env) { SendEvent("loadGame"); });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESLockChangedEvent* event,
  RE::BSTEventSource<RE::TESLockChangedEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto lockedObjectId =
    event->lockedObject.get() ? event->lockedObject.get()->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [lockedObjectId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto lockedObject =
        RE::TESForm::LookupByID<RE::TESObjectREFR>(lockedObjectId);

      if (!lockedObject && lockedObjectId != 0) {
        return;
      }

      AddObjProperty(&obj, "lockedObject", lockedObject, "ObjectReference");

      SendEvent("lockChanged", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESMagicEffectApplyEvent* event,
  RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  uint32_t casterId =
    event->caster.get() ? event->caster.get()->GetFormID() : 0;
  uint32_t targetId =
    event->target.get() ? event->target.get()->GetFormID() : 0;
  uint32_t effectId = event->magicEffect;

  // the spell that applied the effect, from
  // the target's active effects (the newest of this effect by this caster:
  // ActiveEffect's spell, caster and elapsedSeconds, CommonLibSSE-NG
  // include/RE/A/ActiveEffect.h:100-108; MagicTarget::GetActiveEffectList
  // through the actor's MagicTarget, include/RE/M/MagicTarget.h:84, as the
  // apply-remove sink above does). The event itself names only the effect, and
  // an effect reaches an actor by spells the caster never equipped (a
  // cloak's, a script's, Core Impact Framework's), so the applying spell is
  // what a report of the apply needs. Read here, at the event, before the
  // list changes.
  uint32_t spellId = 0;
  if (auto target = event->target.get()) {
    if (auto* actor = target->As<RE::Actor>()) {
      if (auto* list = actor->AsMagicTarget()->GetActiveEffectList()) {
        float newest = -1.f;
        for (RE::ActiveEffect* eff : *list) {
          if (!eff || !eff->spell) {
            continue;
          }
          auto* base = eff->GetBaseObject();
          if (!base || base->formID != effectId) {
            continue;
          }
          auto effCaster = eff->caster.get();
          if (effCaster && effCaster->GetFormID() != casterId) {
            continue;
          }
          if (newest < 0.f || eff->elapsedSeconds < newest) {
            newest = eff->elapsedSeconds;
            spellId = eff->spell->formID;
          }
        }
      }
    }
  }

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [casterId, targetId, effectId, spellId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto effect = RE::TESForm::LookupByID(effectId);
      auto spell = spellId ? RE::TESForm::LookupByID(spellId) : nullptr;

      auto casterRefr = RE::TESForm::LookupByID<RE::TESObjectREFR>(casterId);
      auto targetRefr = RE::TESForm::LookupByID<RE::TESObjectREFR>(targetId);

      if (!casterRefr && casterId != 0) {
        return;
      }

      if (!targetRefr && targetId != 0) {
        return;
      }

      AddObjProperty(&obj, "effect", effect, "MagicEffect");
      AddObjProperty(&obj, "spell", spell, "Form");
      AddObjProperty(&obj, "caster", casterRefr, "ObjectReference");
      AddObjProperty(&obj, "target", targetRefr, "ObjectReference");

      SendEvent("magicEffectApply", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESMagicWardHitEvent* event,
  RE::BSTEventSource<RE::TESMagicWardHitEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto spellId = event->spell;
  auto casterId = event->caster.get() ? event->caster.get()->GetFormID() : 0;
  auto targetId = event->target.get() ? event->target.get()->GetFormID() : 0;
  auto status = static_cast<int>(event->status);

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [spellId, casterId, targetId, status](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto spell = RE::TESForm::LookupByID(spellId);
      auto caster = RE::TESForm::LookupByID<RE::Actor>(casterId);
      auto target = RE::TESForm::LookupByID<RE::Actor>(targetId);

      if (!caster && casterId != 0) {
        return;
      }

      if (!target && targetId != 0) {
        return;
      }

      AddObjProperty(&obj, "caster", caster, "ObjectReference");
      AddObjProperty(&obj, "target", target, "ObjectReference");
      AddObjProperty(&obj, "spell", spell, "Spell");
      AddObjProperty(&obj, "status", status);

      SendEvent("wardHit", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESMoveAttachDetachEvent* event,
  RE::BSTEventSource<RE::TESMoveAttachDetachEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto movedRefId =
    event->movedRef.get() ? event->movedRef.get()->GetFormID() : 0;
  bool isCellAttached = event->isCellAttached;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [movedRefId, isCellAttached](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto movedRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(movedRefId);

      if (!movedRef && movedRefId != 0) {
        return;
      }

      AddObjProperty(&obj, "movedRef", movedRef, "ObjectReference");
      AddObjProperty(&obj, "isCellAttached", isCellAttached);

      SendEvent("moveAttachDetach", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESObjectLoadedEvent* event,
  RE::BSTEventSource<RE::TESObjectLoadedEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  uint32_t formId = event->formID;
  bool loaded = event->loaded;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [formId, loaded](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto object = RE::TESForm::LookupByID(formId);

      if (!object && formId != 0) {
        return;
      }

      AddObjProperty(&obj, "object", object, "Form");
      AddObjProperty(&obj, "isLoaded", loaded);

      SendEvent("objectLoaded", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESObjectREFRTranslationEvent* event,
  RE::BSTEventSource<RE::TESObjectREFRTranslationEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto refId = event->refr.get() ? event->refr.get()->GetFormID() : 0;
  auto eventType = event->type;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [refId, eventType](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(refId);

      if (!reference && refId != 0) {
        return;
      }

      AddObjProperty(&obj, "reference", reference, "ObjectReference");

      switch (eventType) {
        case RE::TESObjectREFRTranslationEvent::EventType::kFailed: {
          SendEvent("translationFailed", obj);
          break;
        }
        case RE::TESObjectREFRTranslationEvent::EventType::kAlmostCompleted: {
          SendEvent("translationAlmostCompleted", obj);
          break;
        }
        case RE::TESObjectREFRTranslationEvent::EventType::kCompleted: {
          SendEvent("translationCompleted", obj);
          break;
        }
      }
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESOpenCloseEvent* event,
  RE::BSTEventSource<RE::TESOpenCloseEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto activeRefId =
    event->activeRef.get() ? event->activeRef.get()->GetFormID() : 0;
  auto refId = event->ref.get() ? event->ref.get()->GetFormID() : 0;
  bool opened = event->opened;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [activeRefId, refId, opened](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto activeRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(activeRefId);
      if (!activeRef && activeRefId != 0) {
        return;
      }

      auto ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(refId);
      if (!ref && refId != 0) {
        return;
      }

      AddObjProperty(&obj, "cause", activeRef, "ObjectReference");
      AddObjProperty(&obj, "target", ref, "ObjectReference");

      if (opened) {
        SendEvent("open", obj);
      } else {
        SendEvent("close", obj);
      }
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESPackageEvent* event, RE::BSTEventSource<RE::TESPackageEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  uint32_t actorId = event->actor.get() ? event->actor.get()->GetFormID() : 0;
  uint32_t packageId = event->package;
  auto type = event->type;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [actorId, packageId, type](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto actor = RE::TESForm::LookupByID<RE::Actor>(actorId);
      if (!actor && actorId != 0) {
        return;
      }

      auto package = RE::TESForm::LookupByID(packageId);
      if (!package && packageId != 0) {
        return;
      }

      AddObjProperty(&obj, "actor", actor, "ObjectReference");
      AddObjProperty(&obj, "package", package, "Package");

      switch (type) {
        case RE::TESPackageEvent::EventType::kStart:
          SendEvent("packageStart", obj);
          break;
        case RE::TESPackageEvent::EventType::kChange:
          SendEvent("packageChange", obj);
          break;
        case RE::TESPackageEvent::EventType::kEnd:
          SendEvent("packageEnd", obj);
          break;
      }
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESPerkEntryRunEvent* event,
  RE::BSTEventSource<RE::TESPerkEntryRunEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto causeId = event->cause.get() ? event->cause.get()->GetFormID() : 0;
  auto targetId = event->target.get() ? event->target.get()->GetFormID() : 0;
  auto perkId = event->perkId;
  auto flag = event->flag;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [causeId, targetId, perkId, flag](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto cause = RE::TESForm::LookupByID<RE::TESObjectREFR>(causeId);
      auto target = RE::TESForm::LookupByID<RE::TESObjectREFR>(targetId);
      auto perk = RE::TESForm::LookupByID<RE::BGSPerk>(perkId);

      if ((!cause && causeId != 0) || (!target && targetId != 0)) {
        return;
      }

      AddObjProperty(&obj, "cause", cause, "ObjectReference");
      AddObjProperty(&obj, "target", target, "ObjectReference");
      AddObjProperty(&obj, "perk", perk, "Perk");
      AddObjProperty(&obj, "flag", flag);

      SendEvent("perkEntryRun", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESPlayerBowShotEvent* event,
  RE::BSTEventSource<RE::TESPlayerBowShotEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto weaponId = event->weapon;
  auto ammoId = event->ammo;
  auto shotPower = event->shotPower;
  auto isSunGazing = event->isSunGazing;

  // the aim as the arrow leaves, read now as for a spell cast (CommonLibSSE-NG
  // Actor::GetAimAngle and
  // GetAimHeading read the behavior graph's aim while the bow is drawn)
  float aimAngle = 0.f;
  float aimHeading = 0.f;
  if (auto player = RE::PlayerCharacter::GetSingleton()) {
    aimAngle = player->GetAimAngle();
    aimHeading = player->GetAimHeading();
  }

  SkyrimPlatform::GetSingleton()->AddUpdateTask([weaponId, ammoId, shotPower,
                                                 isSunGazing, aimAngle,
                                                 aimHeading](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    auto weapon = RE::TESForm::LookupByID<RE::TESObjectWEAP>(weaponId);
    auto ammo = RE::TESForm::LookupByID<RE::TESAmmo>(ammoId);

    if (!weapon && weaponId != 0) {
      return;
    }

    if (!ammo && ammoId != 0) {
      return;
    }

    AddObjProperty(&obj, "weapon", weapon, "Weapon");
    AddObjProperty(&obj, "ammo", ammo, "Ammo");
    AddObjProperty(&obj, "power", shotPower);
    AddObjProperty(&obj, "isSunGazing", isSunGazing);
    AddObjProperty(&obj, "aimAngle", aimAngle);
    AddObjProperty(&obj, "aimHeading", aimHeading);

    SendEvent("playerBowShot", obj);
  });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESQuestInitEvent* event,
  RE::BSTEventSource<RE::TESQuestInitEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  uint32_t questId = event->questId;

  SkyrimPlatform::GetSingleton()->AddUpdateTask([questId](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    auto quest = RE::TESForm::LookupByID<RE::TESQuest>(questId);

    if (!quest && questId != 0) {
      return;
    }

    AddObjProperty(&obj, "quest", quest, "Quest");

    SendEvent("questInit", obj);
  });

  return EventResult::kContinue;
}

namespace {
// the scene dialogue's topic type as PlaceRoute.h holds it and as the engine
// names it (CommonLibSSE-NG include/RE/D/DialogueTypes.h:14)
static_assert(PlaceRoute::kSceneDialogue ==
              RE::DIALOGUE_TYPES::kSceneDialogue);

// ADR-063: whether a quest event's root self is a scene's line, a topic info
// whose topic's type is the scene dialogue's (PlaceRoute::SceneLine;
// TESTopicInfo::parentTopic, include/RE/T/TESTopicInfo.h:135; TESTopic::data,
// include/RE/T/TESTopic.h:167), raised as rootSceneLine so the client names
// the stage it set by the scene's place, as the scene's own fragment's. Read
// on the update task's thread, as the quest itself is read there
bool RootIsSceneLine(uint32_t rootSelf)
{
  const auto* info = rootSelf != 0
    ? RE::TESForm::LookupByID<RE::TESTopicInfo>(rootSelf)
    : nullptr;
  return info && info->parentTopic &&
    PlaceRoute::SceneLine(info->parentTopic->data.type.underlying());
}
}

EventResult EventHandler::ProcessEvent(
  const RE::TESQuestStageEvent* event,
  RE::BSTEventSource<RE::TESQuestStageEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto questId = event->formID;
  auto stage = event->stage;
  // ADR-068 rung 5 (QuestCause.h): the stage's cause, read on
  // the setter's thread as the event is sent: its setter's mark, or the
  // start or stop it rides (a start-up or shut-down stage), else the seat's
  // own with no root (a stage the engine set by itself)
  const auto verdict = QuestCause::OfStage(questId, stage);
  const bool world = verdict && verdict->world;
  std::string root = verdict ? verdict->root : std::string();
  // the root frame's self
  const uint32_t rootSelf = verdict ? verdict->rootSelf : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [questId, stage, world, rootSelf, root = std::move(root)](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto quest = RE::TESForm::LookupByID<RE::TESQuest>(questId);
      if (!quest && questId != 0) {
        return;
      }

      AddObjProperty(&obj, "quest", quest, "Quest");
      AddObjProperty(&obj, "stage", stage);
      AddObjProperty(&obj, "cause", world ? "world" : "seat");
      AddObjProperty(&obj, "root", root);
      AddObjProperty(&obj, "rootSelf", rootSelf);
      if (RootIsSceneLine(rootSelf)) {
        AddObjProperty(&obj, "rootSceneLine", true);
      }

      SendEvent("questStage", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESQuestStartStopEvent* event,
  RE::BSTEventSource<RE::TESQuestStartStopEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  uint32_t formId = event->formID;
  bool started = event->started;
  // ADR-068 rung 5 (QuestCause.h): the word's cause, its mark
  // taken once on the sender's thread as the event is sent (assumed inside
  // the mark's window), else the seat's own with no root (a start or a stop
  // no script's call made: the template save's load, the Story Manager, the
  // platform's own apply); a quest command the player typed in the console
  // is marked the world's by skymp5-client first (markQuestCause)
  const auto verdict = QuestCause::TakeWord(
    formId, started ? QuestCause::kStart : QuestCause::kStop);
  const bool world = verdict && verdict->world;
  std::string root = verdict ? verdict->root : std::string();
  const uint32_t rootSelf = verdict ? verdict->rootSelf : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [formId, started, world, rootSelf, root = std::move(root)](Napi::Env env) {
      auto obj = Napi::Object::New(env);
      auto quest = RE::TESForm::LookupByID(formId);
      if (!quest && formId != 0) {
        return;
      }

      AddObjProperty(&obj, "quest", quest, "Quest");
      AddObjProperty(&obj, "cause", world ? "world" : "seat");
      AddObjProperty(&obj, "root", root);
      AddObjProperty(&obj, "rootSelf", rootSelf);
      if (RootIsSceneLine(rootSelf)) {
        AddObjProperty(&obj, "rootSceneLine", true);
      }

      if (started) {
        SendEvent("questStart", obj);
      } else {
        SendEvent("questStop", obj);
      }
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(const RE::TESResetEvent* event,
                                       RE::BSTEventSource<RE::TESResetEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto objectId = event->object.get() ? event->object.get()->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask([objectId](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    auto object = RE::TESForm::LookupByID<RE::TESObjectREFR>(objectId);

    if (!object && objectId != 0) {
      return;
    }

    AddObjProperty(&obj, "object", object, "ObjectReference");

    SendEvent("reset", obj);
  });

  return EventResult::kStop;
}
EventResult EventHandler::ProcessEvent(const RE::TESSellEvent* event,
                                       RE::BSTEventSource<RE::TESSellEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto sellerId = event->seller.get() ? event->seller.get()->GetFormID() : 0;
  auto targetId = event->target.get() ? event->target.get()->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [sellerId, targetId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto seller = RE::TESForm::LookupByID<RE::Actor>(sellerId);
      auto target = RE::TESForm::LookupByID<RE::Actor>(targetId);

      AddObjProperty(&obj, "seller", seller, "ObjectReference");
      AddObjProperty(&obj, "target", target, "ObjectReference");

      SendEvent("sell", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESSceneActionEvent* event,
  RE::BSTEventSource<RE::TESSceneActionEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto sceneId = event->sceneId;
  auto questId = event->questId;
  auto actorAliasId = event->actorAliasId;
  auto actionIndex = event->actionIndex;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [sceneId, questId, actorAliasId, actionIndex](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto scene = RE::TESForm::LookupByID<RE::BGSScene>(sceneId);
      if (!scene && sceneId != 0)
        return;

      auto quest = RE::TESForm::LookupByID<RE::TESQuest>(questId);
      if (!quest && questId != 0)
        return;

      AddObjProperty(&obj, "actorAliasId", actorAliasId);
      AddObjProperty(&obj, "actionIndex", actionIndex);
      AddObjProperty(&obj, "scene", scene, "Scene");
      AddObjProperty(&obj, "quest", quest, "Quest");

      SendEvent("sceneAction", obj);
    });

  return EventResult::kContinue;
}

// the voice slice, ADR-050: a line begins (type 0; its end is the engine's
// own on every seat) whose speaker this game owns (TopicInfoRoute.h,
// ADR-063): an actor this game hosts (Hosted.h), or a reference that is no
// actor in a cell this game hosts (FridaHooks.h IsCellHosted), which the
// engine voices through its say for a non-actor speaker. Both are read
// natively, the cell only for a reference's begin: every other line, the
// player's own included, never crosses into JavaScript. The topic info and
// its parent topic are read here, on the dispatching thread, as every sink's
// lookup is; JavaScript gets ids alone (no game call in its handler: the
// sender maps the id on its next update, and tells an actor from a
// reference there)
EventResult EventHandler::ProcessEvent(
  const RE::TESTopicInfoEvent* event,
  RE::BSTEventSource<RE::TESTopicInfoEvent>*)
{
  if (!event || event->type != 0) {
    return EventResult::kContinue;
  }
  auto* speaker = event->speaker.get();
  if (!speaker) {
    return EventResult::kContinue;
  }
  const bool isActor = speaker->GetFormType() == RE::FormType::ActorCharacter;
  const RE::TESObjectCELL* cell = isActor ? nullptr : speaker->GetParentCell();
  if (TopicInfoRoute::Of(true, isActor, isActor && Hosted::Is(speaker->formID),
                         cell && Frida::IsCellHosted(cell->GetFormID())) ==
      TopicInfoRoute::Speaker::kNone) {
    return EventResult::kContinue;
  }
  const uint32_t speakerId = speaker->formID;
  const uint32_t infoId = event->topicInfoFormID;
  auto* info = RE::TESForm::LookupByID<RE::TESTopicInfo>(infoId);
  const uint32_t topicId =
    info && info->parentTopic ? info->parentTopic->formID : 0;

  SkyrimPlatform::GetSingleton()->AddTickTask(
    [speakerId, infoId, topicId](Napi::Env env) {
      auto obj = Napi::Object::New(env);
      AddObjProperty(&obj, "speakerId", speakerId);
      AddObjProperty(&obj, "topicInfo", infoId);
      AddObjProperty(&obj, "topic", topicId);
      SendEvent("topicInfo", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESSleepStartEvent* event,
  RE::BSTEventSource<RE::TESSleepStartEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto sleepStartTime = event->sleepStartTime;
  auto desiredSleepEndTime = event->desiredSleepEndTime;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [sleepStartTime, desiredSleepEndTime](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      AddObjProperty(&obj, "startTime", sleepStartTime);
      AddObjProperty(&obj, "desiredStopTime", desiredSleepEndTime);

      SendEvent("sleepStart", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESSleepStopEvent* event,
  RE::BSTEventSource<RE::TESSleepStopEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  bool interrupted = event->interrupted;

  SkyrimPlatform::GetSingleton()->AddUpdateTask([interrupted](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    AddObjProperty(&obj, "isInterrupted", interrupted);

    SendEvent("sleepStop", obj);
  });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESSpellCastEvent* event,
  RE::BSTEventSource<RE::TESSpellCastEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  const auto casterId = event->object ? event->object->GetFormID() : 0;
  const auto spellId = event->spell;

  // The event names no
  // hand, and with the same spell in both hands the right one used to win,
  // so a left-hand cast was reported, relayed and stopped as the right
  // one's (the other screen's figure streamed from its right hand and never
  // stopped). Which hand casts this spell is read now, while it casts, from
  // each hand's caster (MagicCaster's currentSpell and state,
  // CommonLibSSE-NG include/RE/M/MagicCaster.h:29-41, :89-90). A hand's
  // caster holds its equipped spell as currentSpell while idle too, so the
  // state tells the hands apart: any state but kNone is this cast's hand.
  // Charging and casting alone missed a bolt's release moment, and a
  // left-hand Firebolt with Firebolt in both hands went out as the right
  // hand's
  bool leftCasting = false;
  bool rightCasting = false;
  if (auto* actor = event->object ? event->object->As<RE::Actor>() : nullptr) {
    const auto casting = [&](RE::MagicSystem::CastingSource source) {
      auto* magicCaster = actor->GetMagicCaster(source);
      return magicCaster && magicCaster->currentSpell &&
        magicCaster->currentSpell->GetFormID() == spellId &&
        magicCaster->state != RE::MagicCaster::State::kNone;
    };
    leftCasting = casting(RE::MagicSystem::CastingSource::kLeftHand);
    rightCasting = casting(RE::MagicSystem::CastingSource::kRightHand);
  }

  // With the same spell in both hands both read as casting once the second
  // begins, so the second hand's cast went out as the right hand's and the
  // server replaced the right hand's stream with it instead of opening the
  // left's. The hand that
  // began casting since this actor's last cast event is this cast's; when
  // both or neither began (both buttons in one frame), the hand other than
  // the one this actor's last cast was given.
  bool preferLeft = leftCasting && !rightCasting;
  {
    struct Seen
    {
      bool left = false;
      bool right = false;
      bool lastLeft = false;
    };
    static std::mutex m;
    static std::unordered_map<uint32_t, Seen> seen;
    std::lock_guard l(m);
    auto& s = seen[casterId];
    if (leftCasting && rightCasting) {
      const bool newLeft = !s.left;
      const bool newRight = !s.right;
      preferLeft = newLeft != newRight ? newLeft : !s.lastLeft;
    }
    s.left = leftCasting;
    s.right = rightCasting;
    s.lastLeft = preferLeft;
  }
  // the hand whose start action the engine's action entry performed and no
  // cast event has claimed yet, the oldest first, over the readings above:
  // with the spell in
  // both hands the casters' states still named the right hand for a
  // left-hand Firebolt (the state read
  // widened), where the action's own event name (MLh_, MRh_, DualMagic_)
  // cannot be wrong; one pending start per hand, so two hands casting the
  // same spell each get their own (no longer one stream from the
  // left hand)
  const auto actionHand = Frida::TakeCastStart(3000);
  if (actionHand >= 0) {
    preferLeft = actionHand == 0;
  }

  SkyrimPlatform::GetSingleton()->AddUpdateTask([casterId, spellId,
                                                 preferLeft](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    auto* caster = RE::TESForm::LookupByID<RE::Actor>(casterId);
    auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(spellId);
    // A staff's cast names the staff's enchantment, a MagicItem that is no
    // SpellItem, so the SpellItem lookup above finds nothing for it. Such a
    // cast is the hand's that holds a staff whose own enchantment it is
    // (CommonLibSSE-NG Actor.h:541 GetEquippedObject, TESObjectWEAP.h:253
    // IsStaff, TESEnchantableForm.h:26 formEnchanting); a melee weapon's
    // enchantment raises this event at its hits, which are no casts, and is
    // dropped. Assumes a staff made at a staff enchanter is a game-file staff
    // whose record names its enchantment (staffs are ConstructibleObjectMenu
    // recipes)
    auto* enchantment =
      spell ? nullptr : RE::TESForm::LookupByID<RE::EnchantmentItem>(spellId);

    if (!caster && casterId != 0) {
      return;
    }

    if (!((spell && spell->IsMagicItem()) || enchantment)) {
      spdlog::error(
        "ProcessEvent TESSpellCastEvent error! spell not a MagicItem");
      return;
    }

    if (!caster) {
      spdlog::error(
        "ProcessEvent TESSpellCastEvent error! caster == nullptr)");
      return;
    }

    const auto staffHolds = [&](bool leftHand) {
      if (!enchantment) {
        return false;
      }
      auto* held = caster->GetEquippedObject(leftHand);
      auto* weapon = held ? held->As<RE::TESObjectWEAP>() : nullptr;
      return weapon && weapon->IsStaff() &&
        weapon->formEnchanting == enchantment;
    };

    const bool isLeftHand =
      (spell &&
       caster->GetActorRuntimeData()
           .selectedSpells[RE::Actor::SlotTypes::kLeftHand] == spell) ||
      staffHolds(true);
    const bool isRightHand =
      (spell &&
       caster->GetActorRuntimeData()
           .selectedSpells[RE::Actor::SlotTypes::kRightHand] == spell) ||
      staffHolds(false);
    // a staff's cast has no spell, and an empty slot holds no spell either
    const bool isVoise = spell &&
      caster->GetActorRuntimeData()
          .selectedSpells[RE::Actor::SlotTypes::kUnknown] == spell;
    const bool isInstant = spell &&
      caster->GetActorRuntimeData()
          .selectedSpells[RE::Actor::SlotTypes::kPowerOrShout] == spell;

    const bool isCastValid = isLeftHand || isRightHand || isVoise || isInstant;

    // A hosted creature's cast (a flame
    // atronach: its bolt on its host's screen alone, no cast reported):
    // whether the engine raises this event for a hosted creature's cast at
    // all, and what its slots hold when it does, read from the log (filtered
    // in native to the hosted set)
    if (Hosted::Is(casterId)) {
      const auto& runtime = caster->GetActorRuntimeData();
      // SlotTypes is a struct around an anonymous enum (CommonLibSSE-NG
      // include/RE/A/Actor.h:143-152), so the slot goes as its index
      const auto slot = [&](std::size_t s) {
        return runtime.selectedSpells[s]
          ? runtime.selectedSpells[s]->GetFormID()
          : 0u;
      };
      spdlog::info("[verb:npc-stream] spellCast event for hosted {:x}: spell "
                   "{:x}, slots left {:x} right {:x} voice {:x} instant {:x}; "
                   "{}",
                   casterId, spellId, slot(RE::Actor::SlotTypes::kLeftHand),
                   slot(RE::Actor::SlotTypes::kRightHand),
                   slot(RE::Actor::SlotTypes::kUnknown),
                   slot(RE::Actor::SlotTypes::kPowerOrShout),
                   isCastValid ? "reported" : "dropped, the spell in no slot");
    }

    if (!isCastValid) {
      return;
    }

    auto castingSource = RE::MagicSystem::CastingSource::kLeftHand;

    // the same spell in both hands: the hand chosen above
    const bool leftOfBoth = isLeftHand && isRightHand && preferLeft;

    if (isRightHand && !leftOfBoth) {
      castingSource = RE::MagicSystem::CastingSource::kRightHand;
    } else if (leftOfBoth) {
      castingSource = RE::MagicSystem::CastingSource::kLeftHand;
    } else if (isVoise) {
      castingSource = RE::MagicSystem::CastingSource::kOther;
    } else if (isInstant) {
      castingSource = RE::MagicSystem::CastingSource::kInstant;
    }

    const auto magicCaster = caster->GetMagicCaster(castingSource);

    const bool isDualCasting =
      magicCaster ? magicCaster->GetIsDualCasting() : false;

    const auto magicTarget = caster->GetMagicTarget();

    RE::TESObjectREFR* handleTarget =
      magicTarget != nullptr ? magicTarget->GetTargetStatsObject() : nullptr;

    AddObjProperty(&obj, "caster", caster, "Actor");
    AddObjProperty(&obj, "target", handleTarget, "ObjectReference");
    // a staff's cast goes as its enchantment's own Papyrus type, which has the
    // effect reads the client's cast path asks of a spell (getNumEffects,
    // getNthEffectMagicEffect, getNthEffectArea)
    if (spell) {
      AddObjProperty(&obj, "spell", spell, "Spell");
    } else {
      AddObjProperty(&obj, "spell", enchantment, "Enchantment");
      spdlog::info("[verb:spell-cast] {:x} casts staff enchantment {:x} from "
                   "its {} hand",
                   casterId, spellId, isLeftHand ? "left" : "right");
    }
    AddObjProperty(&obj, "isDualCasting", isDualCasting);
    AddObjProperty(&obj, "castingSource",
                   static_cast<uint32_t>(castingSource));
    AddObjProperty(&obj, "aimAngle", caster->GetAimAngle());
    AddObjProperty(&obj, "aimHeading", caster->GetAimHeading());

    SendEvent("spellCast", obj);
  });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESSwitchRaceCompleteEvent* event,
  RE::BSTEventSource<RE::TESSwitchRaceCompleteEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto subjectId = event->subject ? event->subject->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask([subjectId](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    auto subject = RE::TESForm::LookupByID<RE::Actor>(subjectId);

    if (!subject && subjectId != 0) {
      return;
    }

    AddObjProperty(&obj, "subject", subject, "ObjectReference");

    SendEvent("switchRaceComplete", obj);
  });
  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESTrackedStatsEvent* event,
  RE::BSTEventSource<RE::TESTrackedStatsEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto statName = std::string(
    event->stat.c_str()); // Properly convert BSFixedString to std::string
  auto newValue = event->value;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [statName, newValue](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      AddObjProperty(&obj, "statName", statName.c_str());
      AddObjProperty(&obj, "newValue", newValue);

      SendEvent("trackedStats", obj);
    });
  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESTriggerEnterEvent* event,
  RE::BSTEventSource<RE::TESTriggerEnterEvent>* eventSource)
{
  if (!event) {
    return EventResult::kContinue;
  }

  uint32_t causeId =
    event->caster.get() ? event->caster.get()->GetFormID() : 0;
  uint32_t targetId =
    event->target.get() ? event->target.get()->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [causeId, targetId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto cause = RE::TESForm::LookupByID<RE::TESObjectREFR>(causeId);
      if (!cause && causeId != 0) {
        return;
      }

      auto target = RE::TESForm::LookupByID<RE::TESObjectREFR>(targetId);
      if (!target && targetId != 0) {
        return;
      }

      AddObjProperty(&obj, "cause", cause, "ObjectReference");
      AddObjProperty(&obj, "target", target, "ObjectReference");

      SendEvent("triggerEnter", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESTriggerEvent* event, RE::BSTEventSource<RE::TESTriggerEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto casterId = event->caster.get() ? event->caster.get()->GetFormID() : 0;
  auto targetId = event->target.get() ? event->target.get()->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [casterId, targetId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto caster = RE::TESForm::LookupByID<RE::TESObjectREFR>(casterId);
      auto target = RE::TESForm::LookupByID<RE::TESObjectREFR>(targetId);

      if (!caster && casterId != 0) {
        return;
      }
      if (!target && targetId != 0) {
        return;
      }

      AddObjProperty(&obj, "cause", caster, "ObjectReference");
      AddObjProperty(&obj, "target", target, "ObjectReference");

      SendEvent("trigger", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESTriggerLeaveEvent* event,
  RE::BSTEventSource<RE::TESTriggerLeaveEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  uint32_t casterId =
    event->caster.get() ? event->caster.get()->GetFormID() : 0;
  uint32_t targetId =
    event->target.get() ? event->target.get()->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [casterId, targetId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto caster = RE::TESForm::LookupByID<RE::TESObjectREFR>(casterId);
      auto target = RE::TESForm::LookupByID<RE::TESObjectREFR>(targetId);

      if (!caster && casterId != 0) {
        return;
      }
      if (!target && targetId != 0) {
        return;
      }

      AddObjProperty(&obj, "cause", caster, "ObjectReference");
      AddObjProperty(&obj, "target", target, "ObjectReference");

      SendEvent("triggerLeave", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESUniqueIDChangeEvent* event,
  RE::BSTEventSource<RE::TESUniqueIDChangeEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto oldBaseID = event->oldBaseID;
  auto newBaseID = event->newBaseID;
  auto oldUniqueID = event->oldUniqueID;
  auto newUniqueID = event->newUniqueID;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [oldBaseID, newBaseID, oldUniqueID, newUniqueID](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      AddObjProperty(&obj, "oldBaseID", oldBaseID);
      AddObjProperty(&obj, "newBaseID", newBaseID);
      AddObjProperty(&obj, "oldUniqueID", oldUniqueID);
      AddObjProperty(&obj, "newUniqueID", newUniqueID);

      SendEvent("uniqueIdChange", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESWaitStartEvent* event,
  RE::BSTEventSource<RE::TESWaitStartEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto waitStartTime = event->waitStartTime;
  auto desiredWaitEndTime = event->desiredWaitEndTime;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [waitStartTime, desiredWaitEndTime](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      AddObjProperty(&obj, "startTime", waitStartTime);
      AddObjProperty(&obj, "desiredStopTime", desiredWaitEndTime);

      SendEvent("waitStart", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::TESWaitStopEvent* event, RE::BSTEventSource<RE::TESWaitStopEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto interrupted = event->interrupted;

  SkyrimPlatform::GetSingleton()->AddUpdateTask([interrupted](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    AddObjProperty(&obj, "isInterrupted", interrupted);

    SendEvent("waitStop", obj);
  });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const SKSE::ActionEvent* event,
  RE::BSTEventSource<SKSE::ActionEvent>* source)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto actorId = event->actor ? event->actor->GetFormID() : 0;
  auto sourceFormId = event->sourceForm ? event->sourceForm->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [actorId, sourceFormId, event](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto actor = RE::TESForm::LookupByID<RE::Actor>(actorId);
      if (!actor && actorId != 0) {
        return;
      }

      auto sourceForm = RE::TESForm::LookupByID(sourceFormId);
      if (!sourceForm && sourceFormId != 0) {
        return;
      }

      AddObjProperty(&obj, "actor", actor, "Actor");
      AddObjProperty(&obj, "source", sourceForm, "Form");
      AddObjProperty(&obj, "slot", static_cast<int>(event->slot.get()));
      AddObjProperty(&obj, "type", static_cast<int>(event->type.get()));

      // Define the output event name based on the type of action event
      std::string eventName;
      switch (event->type.get()) {
        case SKSE::ActionEvent::Type::kWeaponSwing:
          eventName = "actionWeaponSwing";
          break;
        case SKSE::ActionEvent::Type::kBeginDraw:
          eventName = "actionBeginDraw";
          break;
        case SKSE::ActionEvent::Type::kEndDraw:
          eventName = "actionEndDraw";
          break;
        case SKSE::ActionEvent::Type::kBowDraw:
          eventName = "actionBowDraw";
          break;
        case SKSE::ActionEvent::Type::kBowRelease:
          eventName = "actionBowRelease";
          break;
        case SKSE::ActionEvent::Type::kBeginSheathe:
          eventName = "actionBeginSheathe";
          break;
        case SKSE::ActionEvent::Type::kEndSheathe:
          eventName = "actionEndSheathe";
          break;
        case SKSE::ActionEvent::Type::kSpellCast:
          eventName = "actionSpellCast";
          break;
        case SKSE::ActionEvent::Type::kSpellFire:
          eventName = "actionSpellFire";
          break;
        case SKSE::ActionEvent::Type::kVoiceCast:
          eventName = "actionVoiceCast";
          break;
        case SKSE::ActionEvent::Type::kVoiceFire:
          eventName = "actionVoiceFire";
          break;
      }

      SendEvent(eventName.c_str(), obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const SKSE::CameraEvent* event,
  RE::BSTEventSource<SKSE::CameraEvent>* eventSource)
{
  if (!event) {
    return EventResult::kContinue;
  }

  uint32_t oldStateId = (event && event->oldState)
    ? to_underlying(event->oldState->id)
    : uint32_t(-1);
  uint32_t newStateId = (event && event->newState)
    ? to_underlying(event->newState->id)
    : uint32_t(-1);

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [oldStateId, newStateId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      if (oldStateId == uint32_t(-1)) {
        obj.Set("oldStateId", env.Null());
      } else {
        AddObjProperty(&obj, "oldStateId", oldStateId);
      }

      if (newStateId == uint32_t(-1)) {
        obj.Set("newStateId", env.Null());
      } else {
        AddObjProperty(&obj, "newStateId", newStateId);
      }

      SendEvent("cameraStateChanged", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const SKSE::CrosshairRefEvent* event,
  RE::BSTEventSource<SKSE::CrosshairRefEvent>* eventSource)
{
  if (!event) {
    return EventResult::kContinue;
  }

  uint32_t crosshairRefId =
    event->crosshairRef.get() ? event->crosshairRef.get()->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [crosshairRefId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto crosshairRef =
        RE::TESForm::LookupByID<RE::TESObjectREFR>(crosshairRefId);

      if (!crosshairRef && crosshairRefId != 0) {
        return;
      }

      AddObjProperty(&obj, "reference", crosshairRef, "ObjectReference");

      SendEvent("crosshairRefChanged", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const SKSE::NiNodeUpdateEvent* event,
  RE::BSTEventSource<SKSE::NiNodeUpdateEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  uint32_t referenceId = event->reference ? event->reference->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask([referenceId](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    auto reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(referenceId);

    if (!reference && referenceId != 0) {
      return;
    }

    AddObjProperty(&obj, "reference", reference, "ObjectReference");

    SendEvent("niNodeUpdate", obj);
  });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const SKSE::ModCallbackEvent* event,
  RE::BSTEventSource<SKSE::ModCallbackEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto senderId = event->sender ? event->sender->GetFormID() : 0;
  auto eventName = event->eventName;
  auto strArg = event->strArg;
  auto numArg = event->numArg;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [senderId, eventName, strArg, numArg](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto sender = RE::TESForm::LookupByID(senderId);
      if (!sender && senderId != 0) {
        return;
      }

      AddObjProperty(&obj, "sender", sender, "Form");
      AddObjProperty(&obj, "eventName", eventName);
      AddObjProperty(&obj, "strArg", strArg);
      AddObjProperty(&obj, "numArg", numArg);

      SendEvent("modEvent", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::MenuOpenCloseEvent* event,
  RE::BSTEventSource<RE::MenuOpenCloseEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto menuName = event->menuName;
  bool opening = event->opening;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [menuName, opening](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      AddObjProperty(&obj, "name", menuName);

      if (opening) {
        SendEvent("menuOpen", obj);
      } else {
        SendEvent("menuClose", obj);
      }
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(RE::InputEvent* const* event,
                                       RE::BSTEventSource<RE::InputEvent*>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  struct EventDataBase
  {
    virtual ~EventDataBase() = default;
    virtual const char* GetSPEventName() = 0;
    virtual Napi::Object ToJavaScriptObject(Napi::Env env) = 0;

    void Send(Napi::Env env)
    {
      auto obj = ToJavaScriptObject(env);
      SendEvent(GetSPEventName(), obj);
    }
  };

  struct ButtonEventData : public EventDataBase
  {
    explicit ButtonEventData(const RE::ButtonEvent& buttonEvent)
    {
      device = to_underlying(buttonEvent.device.get());
      idCode = buttonEvent.idCode;
      userEvent = buttonEvent.userEvent.c_str();
      value = buttonEvent.value;
      heldDownSecs = buttonEvent.heldDownSecs;
      isPressed = buttonEvent.IsPressed();
      isUp = buttonEvent.IsUp();
      isDown = buttonEvent.IsDown();
      isHeld = buttonEvent.IsHeld();
      isRepeating = buttonEvent.IsRepeating();
    }

    const char* GetSPEventName() override { return "buttonEvent"; }

    Napi::Object ToJavaScriptObject(Napi::Env env) override
    {
      auto obj = Napi::Object::New(env);
      AddObjProperty(&obj, "device", device);
      AddObjProperty(&obj, "code", idCode);
      AddObjProperty(&obj, "userEventName", userEvent.data());
      AddObjProperty(&obj, "value", value);
      AddObjProperty(&obj, "heldDuration", heldDownSecs);
      AddObjProperty(&obj, "isPressed", isPressed);
      AddObjProperty(&obj, "isUp", isUp);
      AddObjProperty(&obj, "isDown", isDown);
      AddObjProperty(&obj, "isHeld", isHeld);
      AddObjProperty(&obj, "isRepeating", isRepeating);
      return obj;
    }

    int32_t device = RE::INPUT_DEVICE::kNone;
    uint32_t idCode = 0;
    std::string userEvent;
    float value = 0.f;
    float heldDownSecs = 0.f;
    bool isPressed = false;
    bool isUp = false;
    bool isDown = false;
    bool isHeld = false;
    bool isRepeating = false;
  };

  struct MouseMoveEventData : public EventDataBase
  {
    explicit MouseMoveEventData(const RE::MouseMoveEvent& mouseMoveEvent)
    {
      device = to_underlying(mouseMoveEvent.device.get());
      idCode = mouseMoveEvent.idCode;
      userEvent = mouseMoveEvent.userEvent.c_str();
      inputX = mouseMoveEvent.mouseInputX;
      inputY = mouseMoveEvent.mouseInputY;
    }

    const char* GetSPEventName() override { return "mouseMove"; }

    Napi::Object ToJavaScriptObject(Napi::Env env) override
    {
      auto obj = Napi::Object::New(env);
      AddObjProperty(&obj, "device", device);
      AddObjProperty(&obj, "code", idCode);
      AddObjProperty(&obj, "userEventName", userEvent.data());
      AddObjProperty(&obj, "inputX", inputX);
      AddObjProperty(&obj, "inputY", inputY);
      return obj;
    }

    int32_t device = RE::INPUT_DEVICE::kNone;
    uint32_t idCode = 0;
    std::string userEvent;
    float inputX = 0.f;
    float inputY = 0.f;
  };

  struct DeviceConnectEventData : public EventDataBase
  {
    explicit DeviceConnectEventData(
      const RE::DeviceConnectEvent& deviceConnectEvent)
    {
      device = to_underlying(deviceConnectEvent.device.get());
      isConnected = deviceConnectEvent.connected;
    }

    const char* GetSPEventName() override { return "deviceConnect"; }

    Napi::Object ToJavaScriptObject(Napi::Env env) override
    {
      auto obj = Napi::Object::New(env);
      AddObjProperty(&obj, "device", device);
      AddObjProperty(&obj, "isConnected", isConnected);
      return obj;
    }

    int32_t device = RE::INPUT_DEVICE::kNone;
    bool isConnected = false;
  };

  struct ThumbstickEventData : public EventDataBase
  {
    explicit ThumbstickEventData(const RE::ThumbstickEvent& thumbstickEvent)
    {
      device = to_underlying(thumbstickEvent.device.get());
      idCode = thumbstickEvent.idCode;
      userEvent = thumbstickEvent.userEvent.c_str();
      xValue = thumbstickEvent.xValue;
      yValue = thumbstickEvent.yValue;
      isLeft = thumbstickEvent.IsLeft();
      isRight = thumbstickEvent.IsRight();
    }

    const char* GetSPEventName() override { return "thumbstickEvent"; }

    Napi::Object ToJavaScriptObject(Napi::Env env) override
    {
      auto obj = Napi::Object::New(env);
      AddObjProperty(&obj, "device", device);
      AddObjProperty(&obj, "code", idCode);
      AddObjProperty(&obj, "userEventName", userEvent.data());
      AddObjProperty(&obj, "inputX", xValue);
      AddObjProperty(&obj, "inputY", yValue);
      AddObjProperty(&obj, "isLeft", isLeft);
      AddObjProperty(&obj, "isRight", isRight);
      return obj;
    }

    int32_t device = RE::INPUT_DEVICE::kNone;
    uint32_t idCode = 0;
    std::string userEvent;
    float xValue = 0.f;
    float yValue = 0.f;
    bool isLeft = false;
    bool isRight = false;
  };

  struct KinectEventData : public EventDataBase
  {
    explicit KinectEventData(const RE::KinectEvent& kinectEvent)
    {
      device = to_underlying(kinectEvent.device.get());
      idCode = kinectEvent.idCode;
      userEvent = kinectEvent.userEvent.c_str();
      heard = kinectEvent.heard.c_str();
    }

    const char* GetSPEventName() override { return "kinectEvent"; }

    Napi::Object ToJavaScriptObject(Napi::Env env) override
    {
      auto obj = Napi::Object::New(env);
      AddObjProperty(&obj, "device", device);
      AddObjProperty(&obj, "code", idCode);
      AddObjProperty(&obj, "userEventName", userEvent.data());
      AddObjProperty(&obj, "heard", heard.data());
      return obj;
    }

    int32_t device = RE::INPUT_DEVICE::kNone;
    uint32_t idCode = 0;
    std::string userEvent;
    std::string heard;
  };

  for (auto eventItem = *event; eventItem; eventItem = eventItem->next) {
    if (!eventItem) {
      break;
    }

    switch (eventItem->eventType.get()) {
      case RE::INPUT_EVENT_TYPE::kButton: {
        auto buttonEvent = static_cast<RE::ButtonEvent*>(eventItem);
        auto eventData = std::make_shared<ButtonEventData>(*buttonEvent);
        SkyrimPlatform::GetSingleton()->AddUpdateTask(
          [eventData](Napi::Env env) { eventData->Send(env); });
        break;
      }
      case RE::INPUT_EVENT_TYPE::kMouseMove: {
        auto mouseMoveEvent = static_cast<RE::MouseMoveEvent*>(eventItem);
        auto eventData = std::make_shared<MouseMoveEventData>(*mouseMoveEvent);
        SkyrimPlatform::GetSingleton()->AddUpdateTask(
          [eventData](Napi::Env env) { eventData->Send(env); });
        break;
      }
      case RE::INPUT_EVENT_TYPE::kDeviceConnect: {
        auto deviceConnectEvent =
          static_cast<RE::DeviceConnectEvent*>(eventItem);
        auto eventData =
          std::make_shared<DeviceConnectEventData>(*deviceConnectEvent);
        SkyrimPlatform::GetSingleton()->AddUpdateTask(
          [eventData](Napi::Env env) { eventData->Send(env); });
        break;
      }
      case RE::INPUT_EVENT_TYPE::kThumbstick: {
        auto thumbstickEvent = static_cast<RE::ThumbstickEvent*>(eventItem);
        auto eventData =
          std::make_shared<ThumbstickEventData>(*thumbstickEvent);
        SkyrimPlatform::GetSingleton()->AddUpdateTask(
          [eventData](Napi::Env env) { eventData->Send(env); });
        break;
      }
      case RE::INPUT_EVENT_TYPE::kKinect: {
        auto kinectEvent = static_cast<RE::KinectEvent*>(eventItem);
        auto eventData = std::make_shared<KinectEventData>(*kinectEvent);
        SkyrimPlatform::GetSingleton()->AddUpdateTask(
          [eventData](Napi::Env env) { eventData->Send(env); });
        break;
      }
    }
  }

  return EventResult::kContinue;
}

EventResult EventHandler::ProcessEvent(
  const RE::BGSFootstepEvent* event,
  RE::BSTEventSource<RE::BGSFootstepEvent>* source)
{
  if (!event) {
    return EventResult::kContinue;
  }

  // Copy only necessary data from the event
  auto tagCopy = event->tag;

  SkyrimPlatform::GetSingleton()->AddUpdateTask([tagCopy](Napi::Env env) {
    auto obj = Napi::Object::New(env);
    AddObjProperty(&obj, "tag", tagCopy);
    SendEvent("footstep", obj);
  });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::PositionPlayerEvent* event,
  RE::BSTEventSource<RE::PositionPlayerEvent>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto eventType = static_cast<int>(event->type.underlying());

  SkyrimPlatform::GetSingleton()->AddUpdateTask([eventType](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    AddObjProperty(&obj, "eventType", eventType);

    SendEvent("positionPlayer", obj);
  });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::ActorKill::Event* event,
  RE::BSTEventSource<RE::ActorKill::Event>* source)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto killerId = event->killer ? event->killer->GetFormID() : 0;
  auto victimId = event->victim ? event->victim->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [killerId, victimId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto killer = RE::TESForm::LookupByID<RE::Actor>(killerId);
      auto victim = RE::TESForm::LookupByID<RE::Actor>(victimId);

      if (!killer && killerId != 0) {
        return;
      }
      if (!victim && victimId != 0) {
        return;
      }

      AddObjProperty(&obj, "killer", killer, "Actor");
      AddObjProperty(&obj, "victim", victim, "Actor");

      SendEvent("actorKill", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::BooksRead::Event* event, RE::BSTEventSource<RE::BooksRead::Event>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  uint32_t bookId = event->book ? event->book->formID : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask([bookId](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    auto book = RE::TESForm::LookupByID(bookId);

    if (!book && bookId != 0) {
      return;
    }

    AddObjProperty(&obj, "book", book, "Book");

    SendEvent("bookRead", obj);
  });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::PoisonedWeapon::Event*,
  RE::BSTEventSource<RE::PoisonedWeapon::Event>*)
{
  // the engine sends this empty event when its
  // player answers Yes in the poison box, after poisoning the weapon in the
  // right hand (a static read): that entry and its
  // ExtraPoison (CommonLibSSE-NG include/RE/E/ExtraPoison.h) say which
  // weapon, which poison and how many doses. The engine sends no equip event
  // for a poison, so this is how the player's poisoning reaches the server.
  RE::FormID weaponId = 0;
  RE::FormID poisonId = 0;
  uint32_t count = 0;
  auto* player = RE::PlayerCharacter::GetSingleton();
  auto* entry = player ? player->GetEquippedEntryData(false) : nullptr;
  if (entry && entry->object) {
    weaponId = entry->object->formID;
  }
  if (entry && entry->extraLists) {
    for (auto* list : *entry->extraLists) {
      auto* extra = list ? list->GetByType<RE::ExtraPoison>() : nullptr;
      if (extra && extra->poison) {
        poisonId = extra->poison->formID;
        count = extra->count;
        break;
      }
    }
  }

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [weaponId, poisonId, count](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto weapon = RE::TESForm::LookupByID(weaponId);
      auto poison = RE::TESForm::LookupByID(poisonId);

      AddObjProperty(&obj, "weapon", weapon, "Weapon");
      AddObjProperty(&obj, "poison", poison, "Potion");
      AddObjProperty(&obj, "count", count);

      SendEvent("poisonApplied", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::CriticalHit::Event* event,
  RE::BSTEventSource<RE::CriticalHit::Event>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto aggressorId = event->aggressor ? event->aggressor->GetFormID() : 0;
  auto weaponId = event->weapon ? event->weapon->GetFormID() : 0;
  bool isSneakHit = event->sneakHit;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [aggressorId, weaponId, isSneakHit](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto aggressor = RE::TESForm::LookupByID<RE::Actor>(aggressorId);
      auto weapon = RE::TESForm::LookupByID<RE::TESObjectWEAP>(weaponId);

      if (!aggressor && aggressorId != 0) {
        return;
      }

      if (!weapon && weaponId != 0) {
        return;
      }

      AddObjProperty(&obj, "aggressor", aggressor, "ObjectReference");
      AddObjProperty(&obj, "weapon", weapon, "Weapon");
      AddObjProperty(&obj, "isSneakHit", isSneakHit);

      SendEvent("criticalHit", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::DisarmedEvent::Event* event,
  RE::BSTEventSource<RE::DisarmedEvent::Event>* eventSource)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto sourceId = event->source ? event->source->GetFormID() : 0;
  auto targetId = event->target ? event->target->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [sourceId, targetId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto source = RE::TESForm::LookupByID<RE::Actor>(sourceId);
      auto target = RE::TESForm::LookupByID<RE::Actor>(targetId);

      if (!source || !target) {
        return;
      }

      AddObjProperty(&obj, "source", source, "Actor");
      AddObjProperty(&obj, "target", target, "Actor");

      SendEvent("disarmedEvent", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::DragonSoulsGained::Event* event,
  RE::BSTEventSource<RE::DragonSoulsGained::Event>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto souls = event->souls;

  SkyrimPlatform::GetSingleton()->AddUpdateTask([souls](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    AddObjProperty(&obj, "souls", souls);

    SendEvent("dragonSoulsGained", obj);
  });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::ItemHarvested::Event* event,
  RE::BSTEventSource<RE::ItemHarvested::Event>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto produceItemId =
    event->produceItem ? event->produceItem->GetFormID() : 0;
  auto harvesterId = event->harvester ? event->harvester->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [produceItemId, harvesterId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto produceItem = RE::TESForm::LookupByID(produceItemId);
      auto harvester = RE::TESForm::LookupByID<RE::Actor>(harvesterId);

      if (!produceItem && produceItemId != 0) {
        return;
      }

      if (!harvester && harvesterId != 0) {
        return;
      }

      AddObjProperty(&obj, "produceItem", produceItem, "Form");
      AddObjProperty(&obj, "harvester", harvester, "Actor");

      SendEvent("itemHarvested", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::LevelIncrease::Event* event,
  RE::BSTEventSource<RE::LevelIncrease::Event>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto playerId = event->player ? event->player->GetFormID() : 0;
  auto newLevel = event->newLevel;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [playerId, newLevel](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto player = RE::TESForm::LookupByID<RE::Actor>(playerId);

      if (!player && playerId != 0) {
        return;
      }

      AddObjProperty(&obj, "player", player, "Actor");
      AddObjProperty(&obj, "newLevel", newLevel);

      SendEvent("levelIncrease", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::LocationDiscovery::Event* event,
  RE::BSTEventSource<RE::LocationDiscovery::Event>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto worldspaceID = event->worldspaceID;
  auto name = event->mapMarkerData->locationName.fullName;
  auto type = static_cast<uint16_t>(event->mapMarkerData->type.get());
  bool isVisible =
    event->mapMarkerData->flags.any(RE::MapMarkerData::Flag::kVisible);
  bool canTravelTo =
    event->mapMarkerData->flags.any(RE::MapMarkerData::Flag::kCanTravelTo);
  bool isShowAllHidden =
    event->mapMarkerData->flags.any(RE::MapMarkerData::Flag::kShowAllHidden);

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [worldspaceID, name, type, isVisible, canTravelTo,
     isShowAllHidden](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      AddObjProperty(&obj, "worldSpaceId", worldspaceID);
      AddObjProperty(&obj, "name", name);
      AddObjProperty(&obj, "markerType", type);
      AddObjProperty(&obj, "isVisible", isVisible);
      AddObjProperty(&obj, "canTravelTo", canTravelTo);
      AddObjProperty(&obj, "isShowAllHidden", isShowAllHidden);

      SendEvent("locationDiscovery", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::ShoutAttack::Event* event,
  RE::BSTEventSource<RE::ShoutAttack::Event>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto shoutId = event->shout ? event->shout->formID : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask([shoutId](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    auto shout = RE::TESForm::LookupByID<RE::TESShout>(shoutId);
    if (!shout && shoutId != 0) {
      return;
    }

    AddObjProperty(&obj, "shout", shout, "Shout");

    SendEvent("shoutAttack", obj);
  });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::SkillIncrease::Event* event,
  RE::BSTEventSource<RE::SkillIncrease::Event>* eventSource)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto playerId = event->player->GetFormID();
  auto actorValue = to_underlying(event->actorValue);

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [playerId, actorValue](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto player = RE::TESForm::LookupByID<RE::Actor>(playerId);
      if (!player) {
        return;
      }

      AddObjProperty(&obj, "player", player, "Actor");
      AddObjProperty(&obj, "actorValue", actorValue);

      SendEvent("skillIncrease", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::SoulsTrapped::Event* event,
  RE::BSTEventSource<RE::SoulsTrapped::Event>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto trapperId = event->trapper ? event->trapper->formID : 0;
  auto targetId = event->target ? event->target->formID : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [trapperId, targetId](Napi::Env env) {
      auto obj = Napi::Object::New(env);

      auto trapper = RE::TESForm::LookupByID<RE::Actor>(trapperId);
      auto target = RE::TESForm::LookupByID<RE::Actor>(targetId);

      if ((!trapper && trapperId != 0) || (!target && targetId != 0)) {
        return;
      }

      AddObjProperty(&obj, "trapper", trapper, "Actor");
      AddObjProperty(&obj, "target", target, "Actor");

      SendEvent("soulsTrapped", obj);
    });

  return EventResult::kContinue;
}
EventResult EventHandler::ProcessEvent(
  const RE::SpellsLearned::Event* event,
  RE::BSTEventSource<RE::SpellsLearned::Event>*)
{
  if (!event) {
    return EventResult::kContinue;
  }

  auto spellId = event->spell ? event->spell->GetFormID() : 0;

  SkyrimPlatform::GetSingleton()->AddUpdateTask([spellId](Napi::Env env) {
    auto obj = Napi::Object::New(env);

    auto spell = RE::TESForm::LookupByID<RE::SpellItem>(spellId);

    if (!spell && spellId != 0) {
      return;
    }

    AddObjProperty(&obj, "spell", spell, "Spell");

    SendEvent("spellsLearned", obj);
  });

  return EventResult::kContinue;
}

// The arrest is the arrested player's own game's, reported before its engine
// strips and moves the player (the strip's containerChanged events are update
// tasks raised inside GoToPrison, after this one, assuming the update queue
// runs in order; not yet traced). The sentence is the engine's own rule as
// read from the binary (GoToPrison 40655, a decompiler reading): the
// faction's crime gold over the GMST iCrimeDaysInPrisonMod, truncated, at
// least 1, at most the GMST iCrimeMaxNumberofDaysinJail, both read from the
// game's settings here
void EventHandler::OnArrest(RE::PlayerCharacter* player,
                            RE::TESFaction* faction)
{
  if (!player || !faction) {
    return;
  }
  auto* settings = RE::GameSettingCollection::GetSingleton();
  auto* perDaySetting =
    settings ? settings->GetSetting("iCrimeDaysInPrisonMod") : nullptr;
  auto* maxSetting =
    settings ? settings->GetSetting("iCrimeMaxNumberofDaysinJail") : nullptr;
  const int32_t perDay = perDaySetting ? perDaySetting->GetSInt() : 0;
  const int32_t maxDays = maxSetting ? maxSetting->GetSInt() : 0;
  const uint32_t gold = player->GetCrimeGoldValue(faction);
  uint32_t days = perDay > 0 ? gold / static_cast<uint32_t>(perDay) : 1;
  if (days < 1) {
    days = 1;
  }
  if (maxDays > 0 && days > static_cast<uint32_t>(maxDays)) {
    days = static_cast<uint32_t>(maxDays);
  }
  const uint32_t factionId = faction->formID;
  logger::info("[verb:jail] arrested by {:x}: {} crime gold over {} a day, "
               "capped at {}: {} day(s)",
               factionId, gold, perDay, maxDays, days);
  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [factionId, days](Napi::Env env) {
      auto* faction = RE::TESForm::LookupByID<RE::TESFaction>(factionId);
      if (!faction) {
        return;
      }
      auto obj = Napi::Object::New(env);
      AddObjProperty(&obj, "faction", faction, "Faction");
      AddObjProperty(&obj, "factionId", factionId);
      AddObjProperty(&obj, "days", days);
      SendEvent("arrest", obj);
    });
}

// this game's player escaped a jail by the engine's own SetEscaping (40660,
// FridaHooks.cpp's replacement), raised on an update task after the call: the
// hold whose sentence it left
void EventHandler::OnEscape(uint32_t factionId)
{
  SkyrimPlatform::GetSingleton()->AddUpdateTask([factionId](Napi::Env env) {
    auto* faction = RE::TESForm::LookupByID<RE::TESFaction>(factionId);
    if (!faction) {
      return;
    }
    auto obj = Napi::Object::New(env);
    AddObjProperty(&obj, "faction", faction, "Faction");
    AddObjProperty(&obj, "factionId", factionId);
    SendEvent("escape", obj);
  });
}

// The bed's serve of the sentence would skip its days on this game's clock
// alone (ServePrisonTime 40657 loops the sleep step), which the shared clock
// never takes; it does not run, and the scripts hear what was asked
void EventHandler::OnServePrisonTime(RE::PlayerCharacter* player)
{
  if (!player) {
    return;
  }
  const auto& data = player->GetPlayerRuntimeData();
  const uint32_t factionId =
    data.currentPrisonFaction ? data.currentPrisonFaction->formID : 0;
  const uint32_t days =
    data.jailSentence > 0 ? static_cast<uint32_t>(data.jailSentence) : 0;
  logger::info("[verb:jail] the serve of {} day(s) for {:x} asked: not run, "
               "the sentence runs on the shared clock (ADR-079)",
               days, factionId);
  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [factionId, days](Napi::Env env) {
      auto obj = Napi::Object::New(env);
      AddObjProperty(&obj, "factionId", factionId);
      AddObjProperty(&obj, "days", days);
      SendEvent("servePrisonTime", obj);
    });
}

namespace {
// the faction whose fine the engine's PayFine is paying on this thread, or
// none: the crime gold change it makes is its fine's, reported once after it
thread_local const RE::TESFaction* finePaying = nullptr;

void SendCrimeGold(uint32_t factionId, uint32_t paidGold)
{
  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [factionId, paidGold](Napi::Env env) {
      auto* faction = RE::TESForm::LookupByID<RE::TESFaction>(factionId);
      if (!faction) {
        return;
      }
      auto obj = Napi::Object::New(env);
      AddObjProperty(&obj, "faction", faction, "Faction");
      AddObjProperty(&obj, "factionId", factionId);
      if (paidGold > 0) {
        AddObjProperty(&obj, "paidGold", paidGold);
      }
      SendEvent("crimeGold", obj);
    });
}
}

// The player's crime gold for a faction changed in this game's engine; the
// scripts read it and report it
void EventHandler::OnCrimeGoldChanged(const RE::TESFaction* faction)
{
  if (!faction || faction == finePaying) {
    return;
  }
  SendCrimeGold(faction->formID, 0);
}

void EventHandler::OnFineBegin(const RE::TESFaction* faction)
{
  finePaying = faction;
}

// The engine's fine is paid: the faction's crime gold as it now stands, and
// the gold PayFine took from the player (its gold before the call less its
// gold after), which the engine removes with no destination container
void EventHandler::OnFinePaid(const RE::TESFaction* faction,
                              std::uint32_t paidGold)
{
  finePaying = nullptr;
  if (!faction) {
    return;
  }
  SendCrimeGold(faction->formID, paidGold);
}

// The player's engine picked a world reference up (PlayerCharacter's
// PickUpObject): the reference, the base and count its inventory gained,
// and the owner the engine marked the stack with, 0 for none; raised on an
// update task after the engine's move, by ids alone, since the reference
// may be gone by then
void EventHandler::OnPickUpObject(std::uint32_t refId, std::uint32_t baseId,
                                  std::uint32_t count, std::uint32_t ownerId)
{
  logger::info("[verb:pickup] PickUpObject of {:x}: {} of {:x} into the "
               "player's inventory, owner {:x}",
               refId, count, baseId, ownerId);
  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [refId, baseId, count, ownerId](Napi::Env env) {
      auto obj = Napi::Object::New(env);
      AddObjProperty(&obj, "refId", refId);
      AddObjProperty(&obj, "baseId", baseId);
      AddObjProperty(&obj, "count", count);
      AddObjProperty(&obj, "ownerId", ownerId);
      SendEvent("pickUpObject", obj);
    });
}
