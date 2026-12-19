#include "MpActor.h"
#include "ActiveMagicEffectsMap.h"
#include "ActorValues.h"
#include "ActorValuesMessage.h"
#include "ChangeFormGuard.h"
#include "ChangeValuesMessage.h"
#include "Condition.h"
#include "ConditionsEvaluator.h"
#include "CraftService.h"
#include "CropRegeneration.h"
#include "DamageCauseMessage.h"
#include "EvaluateTemplate.h"
#include "FormCallbacks.h"
#include "GetBaseActorValues.h"
#include "LeveledListUtils.h"
#include "LocationalDataUtils.h"
#include "MathUtils.h"
#include "MpChangeForms.h"
#include "MsgType.h"
#include "PerkStateMessage.h"
#include "PlayerGlobalsMessage.h"
#include "ServerState.h"
#include "SpSnippet.h"
#include "SpSnippetFunctionGen.h"
#include "WorldState.h"
#include "condition_functions/HasKeyword.h"
#include "gamemode_events/DeathEvent.h"
#include "gamemode_events/DropItemEvent.h"
#include "gamemode_events/EatItemEvent.h"
#include "gamemode_events/ReadBookEvent.h"
#include "gamemode_events/RespawnEvent.h"
#include "libespm/NPC_.h"
#include "libespm/Property.h"
#include "libespm/ScriptData.h"
#include "libespm/espm.h"
#include "papyrus-vm/Utils.h"
#include "script_objects/EspmGameObject.h"
#include "wire_bridge_cxx/rules.h"
#include <NiPoint3.h>
#include <TimeUtils.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <functional>
#include <limits>
#include <nlohmann/json.hpp>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <utility>

#include "ChangeValuesMessage.h"
#include "HostedActorStateMessage.h"
#include "MagicEffectsMessage.h"
#include "TeleportMessage.h"
#include "UpdateEquipmentMessage.h"

// for PlaceAtMe used in MpActor::DropItem
#include "script_classes/PapyrusObjectReference.h"
#include "script_objects/MpFormGameObject.h"

struct MpActor::Impl
{
  // TODO: consider optimizing data structure and/or general refactoring
  std::set<std::shared_ptr<DestroyEventSink>> destroyEventSinks;
  std::set<std::shared_ptr<DisableEventSink>> disableEventSinks;

  std::map<uint32_t, Viet::Promise<VarValue>> snippetPromises;
  uint32_t snippetIndex = 0;
  uint32_t respawnTimerIndex = 0;
  bool isRespawning = false;
  bool placedDead = false;
  // a summon (PartOne::OnSummonStart)
  bool isSummon = false;
  // the arrest its own game reported, while its game's report of the strip
  // is taken as the server's own (MpActor::OpenArrestWindow)
  std::optional<MpActor::ArrestWindow> arrestWindow;
  // the bases the server's own removal took from the
  // record that it has not held since (MpActor::TellRemovalByServer)
  std::set<uint32_t> removedByServer;
  // the server's removal from a body a seat held open
  // left its fate for the shut (MpActor::SendFateHeldForShut)
  bool fateHeldForShut = false;
  // ADR-050 decision 2: the server's number reached zero, the host's report
  // awaited (MpActor::BeginPendingDeath)
  bool pendingDeath = false;
  uint32_t pendingDeathAggressor = 0;
  uint64_t pendingDeathSinceMs = 0;
  // the last death's time on the server's clock
  std::chrono::steady_clock::time_point diedAt{};
  // the last reanimate hit the server accepted on
  // this body, the window a placed corpse's stand-up is read within; its
  // spell and caster, whose effects the stand-up applies (the look, ADR-060)
  std::chrono::steady_clock::time_point reanimateAcceptedAt{};
  uint32_t reanimateSpell = 0;
  uint32_t reanimateCaster = 0;
  // the last door arrival asked of a game for this
  // actor (MpObjectReference::WalkThroughDoor)
  std::optional<MpActor::DoorArrival> doorArrival;
  // the death the server's ash followed (KillThrall's
  // kill) and the games it reached, each a player's form id and login
  // generation (MpActor::NoteAshOn)
  std::chrono::steady_clock::time_point ashKilledAt{};
  std::vector<std::pair<uint32_t, uint32_t>> ashGames;
  bool deadStamped = false;
  uint32_t deadStampHost = 0;
  uint32_t deadStampLogin = 0;
  std::chrono::steady_clock::time_point deadStampAt{};
  uint32_t loginGeneration = 0;
  std::chrono::steady_clock::time_point hostStoodUpAt{};
  // the body's rest (ADR-067): the corpse as a physics object.
  // Who owns the ragdoll is the prop table's row (physics rung 5a,
  // WorldState::bodyWord), not this; the window runs from the recorded death
  // on the TickDeaths clock; the owner's accepted samples are counted and
  // the dwell's anchor kept (the last sample past the rest bounds, and when
  // it came), so a dwell held long enough is the rest; restAtMs is 0 until
  // then
  uint64_t bodyDiedAtMs = 0;
  bool bodyAtRest = false;
  uint64_t bodyRestAtMs = 0;
  uint32_t bodySamples = 0;
  NiPoint3 bodyDwellPos;
  NiPoint3 bodyDwellRot;
  uint64_t bodyDwellSinceMs = 0;
  // the killer credited at the last Kill
  std::optional<uint32_t> lastKillerId;
  std::optional<UpdateActionMessage> lastAction;
  // slice 5: the host's reading of the gaze and the face
  uint32_t hostedGazeTarget = 0;
  uint32_t hostedGazeSlot = 0;
  uint32_t hostedEmotionType = 0;
  uint32_t hostedEmotionValue = 0;
  // the host's running effects with a look
  std::vector<uint32_t> hostedEffects;
  // the host's detection of each player (SetHostedDetects)
  std::vector<std::pair<uint32_t, int32_t>> hostedDetects;
  bool isBlockActive = false;
  std::chrono::steady_clock::time_point lastAttributesUpdateTimePoint;
  std::vector<std::pair<uint32_t, std::chrono::steady_clock::time_point>>
    lastHitTimesLRU;
  std::chrono::steady_clock::time_point lastHitTakenTimePoint;
  // the last bed this player activated (0 when
  // none since its last rest) and when, and the Rested bonus's grant
  uint32_t lastBedId = 0;
  std::chrono::steady_clock::time_point lastBedTimePoint;
  uint64_t restedGrant = 0;
  // the world book whose Book Menu the server
  // opened in this player's game (0 when none), and whether its read at the
  // open held the record's send for the open's end (books.md, S2)
  uint32_t openBookId = 0;
  bool openBookRecordHeld = false;
  // the login's markers not sent yet
  bool mapMarkersPending = false;
  // the server opened the race menu and
  // the RaceMenu look from it has not come yet
  bool raceMenuLookDue = false;
  // the last ingredient eaten and when
  uint32_t lastEatenId = 0;
  std::chrono::steady_clock::time_point lastEatenTimePoint;
  // values the server set that the
  // client has not reported yet, and whether the record a login sent waits
  // for a report that shows it applied
  std::vector<std::pair<uint8_t, float>> heldActorValues;
  // ADR-049: whether this actor came from a
  // saved change form (its roll kept) or was rolled by this process
  bool fromSave = false;
  // ADR-049: whether a saved change form was applied over the
  // game files' actor (WorldState's deferred load of a game-file actor's
  // record: Init saw none, so fromSave stays false and the fate pass asks)
  bool recordApplied = false;
  bool actorValuesLoginPending = false;
  using RestorationTimePoints =
    std::unordered_map<espm::ActorValue,
                       std::chrono::steady_clock::time_point>;
  RestorationTimePoints restorationTimePoints = {
    { espm::ActorValue::Health, std::chrono::steady_clock::time_point{} },
    { espm::ActorValue::Stamina, std::chrono::steady_clock::time_point{} },
    { espm::ActorValue::Magicka, std::chrono::steady_clock::time_point{} },
    { espm::ActorValue::HealRate, std::chrono::steady_clock::time_point{} },
    { espm::ActorValue::MagickaRate, std::chrono::steady_clock::time_point{} },
    { espm::ActorValue::StaminaRate, std::chrono::steady_clock::time_point{} },
    { espm::ActorValue::HealRateMult_or_CombatHealthRegenMultMod,
      std::chrono::steady_clock::time_point{} },
    { espm::ActorValue::MagickaRateMult_or_CombatHealthRegenMultPowerMod,
      std::chrono::steady_clock::time_point{} },
    { espm::ActorValue::StaminaRateMult,
      std::chrono::steady_clock::time_point{} },
  };
  uint32_t blockActiveCount = 0;
  std::vector<std::pair<uint32_t, MpObjectReference*>> droppedItemsQueue;
  std::optional<AnimationData> animationData;

  // ADR-050: the host's reading of this
  // actor's combat target and running package, 0 for none
  uint32_t hostedCombatTarget = 0;
  uint32_t hostedPackage = 0;
  // ADR-063: the furniture the host's engine has this actor occupy (a game
  // file's reference, 0 for none) and its marker (0xffffffff for none)
  uint32_t hostedFurniture = 0;
  uint32_t hostedFurnitureMarker = 0xffffffff;

  // TGM and TIM for the session
  bool godMode = false;
  bool immortal = false;

  // ADR-048's B: the hits this actor took,
  // by aggressor, newest last, and its host's height samples for it within
  // MpActor::kHeightWindow; a death report's evidence
  std::vector<std::pair<uint32_t, std::chrono::steady_clock::time_point>>
    hitsTaken;
  std::deque<std::pair<std::chrono::steady_clock::time_point, float>> heights;
  // ADR-093 item 6: the recorded positions, MpActor::kPositionsKept of them
  std::deque<std::pair<std::chrono::steady_clock::time_point, NiPoint3>>
    positions;

  // the percentages the server raised that
  // the client has not reported yet (wire-rules attributes); the former
  // 5 s blanket drop of reports after a drink lives here now, per value
  rust::Vec<skymp::rules::PercentHold> heldPercentages;
};

namespace {

// defined below with the running effects (the file's one wall clock)
uint64_t WallNowMs();

void RestoreActorValuePatched(MpActor* actor, espm::ActorValue actorValue,
                              float value)
{
  actor->RestoreActorValue(actorValue, value);
}

}

bool MpActor::TakeReportedPercentage(espm::ActorValue av, float reported)
{
  return skymp::rules::percentages_report(
    pImpl->heldPercentages, static_cast<uint8_t>(av), reported, WallNowMs());
}

MpActor::MpActor(const LocationalData& locationalData_,
                 const FormCallbacks& callbacks_, uint32_t optBaseId)
  : MpObjectReference(locationalData_, callbacks_,
                      optBaseId == 0 ? 0x7 : optBaseId, "NPC_")
{
  pImpl.reset(new Impl);
  asActor = this;
}

void MpActor::IncreaseBlockCount() noexcept
{
  ++pImpl->blockActiveCount;
}

void MpActor::ResetBlockCount() noexcept
{
  pImpl->blockActiveCount = 0;
}

uint32_t MpActor::GetBlockCount() const noexcept
{
  return pImpl->blockActiveCount;
}

bool MpActor::GetConsoleCommandsAllowedFlag() const
{
  return GetChangeForm().consoleCommandsAllowed;
}

void MpActor::SetConsoleCommandsAllowedFlag(bool newValue)
{
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.consoleCommandsAllowed = newValue;
  });
}

uint8_t MpActor::GetStaffRank() const
{
  const auto& changeForm = ChangeForm();
  if (changeForm.staffRank.has_value()) {
    return *changeForm.staffRank;
  }
  return changeForm.consoleCommandsAllowed ? 2 : 0;
}

std::optional<uint8_t> MpActor::GetRecordedStaffRank() const
{
  return ChangeForm().staffRank;
}

void MpActor::SetStaffRank(uint8_t rank)
{
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.staffRank = static_cast<uint8_t>(rank > 3 ? 3 : rank);
  });
}

void MpActor::EquipBestWeapon()
{
  if (!GetParent()->HasEspm()) {
    return;
  }

  auto& loader = GetParent()->GetEspm();
  auto& cache = GetParent()->GetEspmCache();

  const Equipment eq = GetEquipment();

  Equipment newEq;
  newEq.numChanges = eq.numChanges + 1;
  for (auto& entry : eq.inv.entries) {
    bool isEquipped = entry.GetWorn() != Inventory::Worn::None;
    bool isWeap =
      espm::GetRecordType(entry.baseId, GetParent()) == espm::WEAP::kType;
    if (isEquipped && isWeap) {
      continue;
    }
    newEq.inv.AddItems({ entry });
  }

  const Inventory& inv = GetInventory();
  Inventory::Entry bestEntry;
  int16_t bestDamage = -1;
  for (auto& entry : inv.entries) {
    if (entry.baseId) {
      auto lookupRes = loader.GetBrowser().LookupById(entry.baseId);
      if (auto weap = espm::Convert<espm::WEAP>(lookupRes.rec)) {
        if (!bestEntry.count ||
            weap->GetData(cache).weapData->damage > bestDamage) {
          bestEntry = entry;
          bestDamage = weap->GetData(cache).weapData->damage;
        }
      }
    }
  }

  if (bestEntry.count > 0) {
    bestEntry.SetWorn(Inventory::Worn::Right);
    newEq.inv.AddItems({ bestEntry });
  }

  SetEquipment(newEq);

  UpdateEquipmentMessage msg;
  msg.data = newEq;
  msg.idx = GetIdx();
  // the word is a game's, so a
  // listener with a user hears it, directly (UpdateHoster's rule).
  // GetActorToSendTo handed an offline listener's copy, the actor's own
  // among them (it listens to itself), to its cell's host, which at a roll
  // ahead of a create word (PartOne::EnsureFated) had no copy of the actor
  // yet: an UpdateEquipment for an idx its game did not know
  for (auto listener : GetActorListeners()) {
    if (listener->GetUserId() == Networking::InvalidUserId) {
      continue;
    }
    listener->SendToUser(msg, true);
  }
}

void MpActor::AddSpell(const uint32_t spellId)
{
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.learnedSpells.LearnSpell(spellId);
  });
}

void MpActor::RemoveSpell(const uint32_t spellId)
{
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.learnedSpells.ForgetSpell(spellId);
  });
}

bool MpActor::IsBookRead(const uint32_t baseId) const
{
  return ChangeForm().readBooks.IsRead(baseId);
}

void MpActor::MarkBookRead(const uint32_t baseId)
{
  EditChangeForm(
    [&](MpChangeForm& changeForm) { changeForm.readBooks.MarkRead(baseId); });
}

void MpActor::SetLastAnimEvent(
  const std::optional<AnimationData>& animationData)
{
  pImpl->animationData = animationData;
}

std::optional<AnimationData> MpActor::GetLastAnimEvent() const
{
  return pImpl->animationData;
}

void MpActor::SetJudgedPercentages(std::optional<float> health,
                                   std::optional<float> magicka,
                                   std::optional<float> stamina)
{
  if (!health && !magicka && !stamina) {
    return;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    if (health) {
      changeForm.actorValues.healthPercentage = *health;
    }
    if (magicka) {
      changeForm.actorValues.magickaPercentage = *magicka;
    }
    if (stamina) {
      changeForm.actorValues.staminaPercentage = *stamina;
    }
  });
  SetLastAttributesPercentagesUpdate(std::chrono::steady_clock::now());
}

void MpActor::SetChangeFormRecord(std::optional<ChangeFormRecord> record)
{
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.changeFormRecord = std::move(record);
  });
}

std::optional<ChangeFormRecord> MpActor::GetChangeFormRecord() const
{
  return ChangeForm().changeFormRecord;
}

bool MpActor::BuildChangeFormApply(ChangeFormApplyMessage& out) const
{
  const auto& record = ChangeForm().changeFormRecord;
  if (!record) {
    return false;
  }
  out.formId = GetFormId();
  out.formType = record->formType;
  out.flags = record->flags;
  out.version = record->version;
  out.body = record->bodyHex;
  out.remap = record->remap;
  return true;
}

void MpActor::SendChangeFormRecordTo(MpActor& listener)
{
  ChangeFormApplyMessage apply;
  if (BuildChangeFormApply(apply)) {
    listener.SendToUser(apply, true);
  }
}

void MpActor::SetHostedState(uint32_t combatTarget, uint32_t package)
{
  pImpl->hostedCombatTarget = combatTarget;
  pImpl->hostedPackage = package;
}

void MpActor::SetHostedGaze(uint32_t target, uint32_t slot,
                            uint32_t emotionType, uint32_t emotionValue)
{
  pImpl->hostedGazeTarget = target;
  pImpl->hostedGazeSlot = slot;
  pImpl->hostedEmotionType = emotionType;
  pImpl->hostedEmotionValue = emotionValue;
}

uint32_t MpActor::GetHostedGazeTarget() const
{
  return pImpl->hostedGazeTarget;
}

uint32_t MpActor::GetHostedGazeSlot() const
{
  return pImpl->hostedGazeSlot;
}

uint32_t MpActor::GetHostedEmotionType() const
{
  return pImpl->hostedEmotionType;
}

uint32_t MpActor::GetHostedEmotionValue() const
{
  return pImpl->hostedEmotionValue;
}

bool MpActor::SetHostedEffects(const std::vector<uint32_t>& effects)
{
  if (pImpl->hostedEffects == effects) {
    return false;
  }
  pImpl->hostedEffects = effects;
  return true;
}

const std::vector<uint32_t>& MpActor::GetHostedEffects() const
{
  return pImpl->hostedEffects;
}

void MpActor::SetHostedDetects(
  std::vector<std::pair<uint32_t, int32_t>> detects)
{
  pImpl->hostedDetects = std::move(detects);
}

int32_t MpActor::HostedDetectionOf(uint32_t player) const
{
  for (const auto& [who, level] : pImpl->hostedDetects) {
    if (who == player) {
      return level;
    }
  }
  return -1000;
}

void MpActor::SendHostedEffectsTo(MpActor& listener)
{
  // the effects and the furniture are the record's to serve; with neither
  // there is nothing a later game would miss
  const bool seated = pImpl->hostedFurniture != 0;
  if ((pImpl->hostedEffects.empty() && !seated) || &listener == this ||
      listener.GetUserId() == Networking::InvalidUserId ||
      HostedBy() == &listener) {
    return;
  }
  // the record as one state: the judged percentages, the recorded target,
  // package, gaze and face, and the effects (a puppet's seat reads the gaze,
  // the face and the effects; the values stay the ChangeValues'). The
  // percentages are clamped into the wire's 0 to 1, which the edge checks on
  // the way out too (wire-bridge encode, validate_server)
  const auto pct = [](float v) {
    return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 0.f;
  };
  const ActorValues& values = GetActorValues();
  HostedActorStateMessage msg;
  msg.idx = GetIdx();
  msg.health = pct(values.healthPercentage);
  msg.magicka = pct(values.magickaPercentage);
  msg.stamina = pct(values.staminaPercentage);
  msg.combatTarget = pImpl->hostedCombatTarget;
  msg.package = pImpl->hostedPackage;
  msg.gazeTarget = pImpl->hostedGazeTarget;
  msg.gazeSlot = pImpl->hostedGazeSlot;
  msg.emotionType = pImpl->hostedEmotionType;
  msg.emotionValue = pImpl->hostedEmotionValue;
  msg.effects = pImpl->hostedEffects;
  if (seated) {
    msg.furniture = pImpl->hostedFurniture;
    msg.furnitureMarker = pImpl->hostedFurnitureMarker;
  }
  listener.SendToUser(msg, true);
  spdlog::info(
    "[verb:npc-puppet] effects {:x}: the record's {} served to {:x} "
    "at its subscription, furniture {:x} marker {}",
    GetFormId(), pImpl->hostedEffects.size(), listener.GetFormId(),
    pImpl->hostedFurniture, pImpl->hostedFurnitureMarker);
}

uint32_t MpActor::GetHostedCombatTarget() const
{
  return pImpl->hostedCombatTarget;
}

uint32_t MpActor::GetHostedPackage() const
{
  return pImpl->hostedPackage;
}

bool MpActor::SetHostedFurniture(uint32_t furniture, uint32_t marker)
{
  if (pImpl->hostedFurniture == furniture &&
      pImpl->hostedFurnitureMarker == marker) {
    return false;
  }
  pImpl->hostedFurniture = furniture;
  pImpl->hostedFurnitureMarker = marker;
  return true;
}

std::pair<uint32_t, uint32_t> MpActor::GetHostedFurniture() const
{
  return { pImpl->hostedFurniture, pImpl->hostedFurnitureMarker };
}

void MpActor::SetRaceMenuOpen(bool isOpen)
{
  if (isOpen) {
    pImpl->raceMenuLookDue = true;
  }
  EditChangeForm(
    [&](MpChangeForm& changeForm) { changeForm.isRaceMenuOpen = isOpen; });
}

void MpActor::SetAppearance(const Appearance* newAppearance)
{
  EditChangeForm([&](MpChangeForm& changeForm) {
    if (newAppearance)
      changeForm.appearanceDump = newAppearance->ToJson();
    else
      changeForm.appearanceDump.clear();
  });
}

void MpActor::SetEquipment(const Equipment& newEquipment)
{
  EditChangeForm(
    [&](MpChangeForm& changeForm) { changeForm.equipment = newEquipment; });
}

void MpActor::DropWornBeyondInventory(uint32_t baseId)
{
  const uint32_t held = GetInventory().GetItemCount(baseId);
  Equipment kept = GetEquipment();
  uint32_t left = held;
  uint32_t dropped = 0;
  for (auto& entry : kept.inv.entries) {
    if (entry.baseId != baseId || entry.GetWorn() == Inventory::Worn::None) {
      continue;
    }
    const uint32_t keep = std::min(entry.count, left);
    dropped += entry.count - keep;
    entry.count = keep;
    left -= keep;
  }
  if (dropped == 0) {
    return;
  }
  auto& entries = kept.inv.entries;
  entries.erase(std::remove_if(entries.begin(), entries.end(),
                               [&](const Inventory::Entry& entry) {
                                 return entry.baseId == baseId &&
                                   entry.GetWorn() != Inventory::Worn::None &&
                                   entry.count == 0;
                               }),
                entries.end());
  SetEquipment(kept);
  spdlog::info("[verb:npc-fate] {:x}'s worn {:x} off its record's equipment: "
               "{} worn beyond the {} its inventory holds",
               GetFormId(), baseId, dropped, held);
}

void MpActor::DropWornNotHeld()
{
  std::set<uint32_t> bases;
  for (const auto& entry : GetEquipment().inv.entries) {
    if (entry.GetWorn() != Inventory::Worn::None) {
      bases.insert(entry.baseId);
    }
  }
  for (const uint32_t baseId : bases) {
    DropWornBeyondInventory(baseId);
  }
}

void MpActor::TellRemovalByServer(const std::vector<Inventory::Entry>& removed,
                                  const char* why)
{
  if (IsCreatedAsPlayer() || removed.empty() ||
      !ChangeForm().baseContainerAdded) {
    return;
  }
  // the bases the record no longer holds: a hosted report wearing one,
  // while the record still lacks it, was read before its engine ran the
  // fate below (ActionListener::OnUpdateEquipment leaves it out). Not for a
  // server-made NPC (an id at or above 0xff000000, IsEspmForm false): each
  // game keeps its fate by the remote id for the copy's next spawn and runs
  // no late path on a copy it holds (skymp5-client actorFateService,
  // ADR-050 decision 3), so its host's copy keeps the piece, and leaving
  // the host's report out would take the piece from the watchers alone.
  // Remembering nothing, its host's report adds the piece back to the
  // record as the engine's own and every seat agrees, as before the
  // removal (an open question)
  const Inventory& held = GetInventory();
  size_t gone = 0;
  if (IsEspmForm()) {
    for (const auto& entry : removed) {
      if (entry.baseId != 0 && !held.HasItem(entry.baseId)) {
        pImpl->removedByServer.insert(entry.baseId);
        ++gone;
      }
    }
  }
  // a body no one holds open: the shut's own send (SetOpen), the record to
  // every listener with a user, so a seat's view applies it at its next aim
  // instead of a list an earlier shut left there (formView's body apply
  // adds a missing count back, sync/inventory.ts applyBodyInventory).
  // Directly, as UpdateHoster's loop sends: SendMessageToActorListeners
  // goes through GetActorToSendTo, which hands a listener with no user (the
  // body itself, an NPC in reach) to its cell's host, so the host's game
  // took one list per such listener. Never while open (ADR-067 decision 6:
  // no seat sees the contents change under its menu); the shut sends it
  const bool open = IsOpen();
  const bool corpse = IsCorpse();
  const bool body = corpse && !open;
  if (body) {
    const auto inventoryMessage =
      CreatePropertyMessage_(this, "inventory", held.ToJson().dump());
    for (auto listener : GetActorListeners()) {
      if (listener->GetUserId() == Networking::InvalidUserId) {
        continue;
      }
      listener->SendToUser(inventoryMessage, true);
    }
  }
  // the fate again, the call a respawn makes (RespawnWithDelay): FateOf is
  // the record's worn list and rows, each game's table takes it, and a game
  // whose key changed runs its late path on its copy, the host's included
  // (a dead copy reconciles its rows and dresses the record's worn armor; a
  // living one is reconciled and redressed, one pop). Assumed until a
  // lab run reads it: the late path's reconcile takes the removed piece off
  // the copy on the host and on a watcher in reach alike. An NPC with no
  // fate level (never rolled, a record from before the fate) is in no
  // game's table, and no game is told. A body a seat holds open keeps its
  // fate for the shut (SendFateHeldForShut, from SetOpen): the late path on
  // the opener's seat would change the body's contents under its loot
  // menu, the rule the inventory above keeps (ADR-067 decision 6); FateOf
  // reads the record at the shut, a take made meanwhile included. Only a
  // body is held: a living NPC can carry a stale isOpen (a body that stood
  // up while open, through Respawn, which never shuts it), has no loot menu
  // and is never shut, so holding its fate would keep the piece on the
  // host's copy while RemovedByServer takes it from the watchers: the seats
  // disagree on the living path
  WorldState* worldState = GetParent();
  const bool fated =
    GetFateLevel().has_value() && worldState && worldState->onActorFate;
  const bool heldForShut = fated && open && corpse;
  if (heldForShut) {
    pImpl->fateHeldForShut = true;
  } else if (fated) {
    worldState->onActorFate(*this);
  }
  spdlog::info("[verb:npc-fate] {:x}: the server's {} took {} row(s) from "
               "its record, {} base(s) it no longer holds; its fate sent "
               "again to every game: {}; its inventory to its listeners: {}; "
               "its fate held for the body's shut: {}",
               GetFormId(), why, removed.size(), gone, fated && !heldForShut,
               body, heldForShut);
}

void MpActor::SendFateHeldForShut()
{
  if (!pImpl->fateHeldForShut) {
    return;
  }
  pImpl->fateHeldForShut = false;
  WorldState* worldState = GetParent();
  if (!GetFateLevel().has_value() || !worldState || !worldState->onActorFate) {
    return;
  }
  worldState->onActorFate(*this);
  spdlog::info("[verb:npc-fate] {:x}'s body shut: the fate the server's "
               "removal held while it was open sent to every "
               "game",
               GetFormId());
}

bool MpActor::RemovedByServer(uint32_t baseId) const
{
  return pImpl->removedByServer.count(baseId) > 0;
}

void MpActor::ForgetRemovedByServer(const std::vector<Inventory::Entry>& added)
{
  if (pImpl->removedByServer.empty()) {
    return;
  }
  for (const auto& entry : added) {
    if (entry.count > 0 && pImpl->removedByServer.erase(entry.baseId) > 0) {
      spdlog::info("[verb:npc-fate] {:x}'s record holds {:x} again: no "
                   "longer the server's removal",
                   GetFormId(), entry.baseId);
    }
  }
}

void MpActor::SetHealthRespawnPercentage(float percentage)
{
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.healthRespawnPercentage = percentage;
  });
}

void MpActor::SetMagickaRespawnPercentage(float percentage)
{
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.magickaRespawnPercentage = percentage;
  });
}

void MpActor::SetStaminaRespawnPercentage(float percentage)
{
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.staminaRespawnPercentage = percentage;
  });
}

void MpActor::AddToFaction(Faction faction, bool lazyLoad)
{
  if (factionsLoaded == false && lazyLoad)
    LoadFactions();

  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    if (!changeForm.factions.has_value()) {
      changeForm.factions = std::vector<Faction>();
      changeForm.factions.value().push_back(faction);
    } else {
      for (const auto& fact : changeForm.factions.value()) {
        if (faction.formDesc == fact.formDesc) {
          return;
        }
      }
      changeForm.factions.value().push_back(faction);
    }
  });
}

bool MpActor::IsInFaction(FormDesc factionForm, bool lazyLoad)
{
  if (factionsLoaded == false && lazyLoad)
    LoadFactions();

  const auto& factions = GetChangeForm().factions;

  if (!factions.has_value()) {
    return false;
  }

  for (const auto& faction : factions.value()) {
    if (faction.formDesc == factionForm) {
      return true;
    }
  }
  return false;
}

std::vector<Faction> MpActor::GetFactions(int minFactionRank,
                                          int maxFactionRank, bool lazyLoad)
{
  if (factionsLoaded == false && lazyLoad)
    LoadFactions();

  std::vector<Faction> result = std::vector<Faction>();

  if (minFactionRank < -128 || minFactionRank > 127 || maxFactionRank < -128 ||
      maxFactionRank > 127 || minFactionRank > maxFactionRank) {
    spdlog::warn(
      "Actor.GetFactions - minRank > maxRank or out of range (-128/127)");
    return result;
  }

  const auto& factions = GetChangeForm().factions;

  if (!factions.has_value()) {
    return result;
  }

  for (const auto& faction : factions.value()) {
    if (faction.rank >= minFactionRank && faction.rank <= maxFactionRank) {
      result.push_back(faction);
    }
  }

  return result;
}

void MpActor::RemoveFromFaction(FormDesc factionForm, bool lazyLoad)
{
  if (factionsLoaded == false && lazyLoad)
    LoadFactions();

  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    if (!changeForm.factions.has_value()) {
      return;
    }

    auto& factions = changeForm.factions.value();
    factions.erase(std::remove_if(factions.begin(), factions.end(),
                                  [&](const Faction& faction) {
                                    return faction.formDesc == factionForm;
                                  }),
                   factions.end());
  });
}

std::vector<Faction> MpActor::GetFactionRanks()
{
  if (!factionsLoaded) {
    LoadFactions();
  }
  const auto& factions = ChangeForm().factions;
  return factions ? *factions : std::vector<Faction>();
}

void MpActor::SetFactionRank(const FormDesc& factionForm, int8_t rank)
{
  if (!factionsLoaded) {
    LoadFactions();
  }
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    if (!changeForm.factions.has_value()) {
      changeForm.factions = std::vector<Faction>();
    }
    for (auto& faction : *changeForm.factions) {
      if (faction.formDesc == factionForm) {
        faction.rank = rank;
        return;
      }
    }
    Faction added;
    added.formDesc = factionForm;
    added.rank = rank;
    changeForm.factions->push_back(added);
  });
}

std::vector<uint32_t> MpActor::GetMerchantContainers() const
{
  auto* worldState = GetParent();
  if (!worldState || !worldState->HasEspm() || IsCreatedAsPlayer()) {
    return {};
  }
  std::vector<uint32_t> factions;
  if (const auto& recorded = ChangeForm().factions) {
    for (const auto& faction : *recorded) {
      try {
        factions.push_back(faction.formDesc.ToFormId(worldState->espmFiles));
      } catch (const std::exception&) {
        // a faction of a plugin the running order lacks names nothing
      }
    }
  } else {
    if (!baseFactionIds) {
      std::string error;
      baseFactionIds =
        EvaluateTemplateNoThrow<espm::NPC_::UseFactions>(
          worldState, GetBaseId(), GetTemplateChain(),
          [](const auto& npcLookup, const auto& npcData) {
            std::vector<uint32_t> ids;
            for (const auto& faction : npcData.factions) {
              ids.push_back(npcLookup.ToGlobalId(faction.formId));
            }
            return ids;
          },
          &error)
          .value_or(std::vector<uint32_t>());
    }
    factions = *baseFactionIds;
  }
  std::vector<uint32_t> containers;
  for (uint32_t faction : factions) {
    const uint32_t container = worldState->MerchantContainerOf(faction);
    if (container != 0 &&
        std::find(containers.begin(), containers.end(), container) ==
          containers.end()) {
      containers.push_back(container);
    }
  }
  return containers;
}

void MpActor::RemoveFromAllFactions()
{
  if (!factionsLoaded) {
    LoadFactions();
  }
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.factions = std::vector<Faction>();
  });
}

std::optional<FormDesc> MpActor::GetCrimeFactionRecord() const
{
  return ChangeForm().crimeFaction;
}

void MpActor::SetCrimeFactionRecord(const FormDesc& faction)
{
  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) { changeForm.crimeFaction = faction; });
}

std::vector<MpChangeFormREFR::Relationship> MpActor::GetRelationships() const
{
  const auto& relationships = ChangeForm().relationships;
  return relationships ? *relationships
                       : std::vector<MpChangeFormREFR::Relationship>();
}

void MpActor::SetRelationshipRank(const FormDesc& other, int8_t rank)
{
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    if (!changeForm.relationships.has_value()) {
      changeForm.relationships = std::vector<MpChangeFormREFR::Relationship>();
    }
    for (auto& relationship : *changeForm.relationships) {
      if (relationship.other == other) {
        relationship.rank = rank;
        return;
      }
    }
    changeForm.relationships->push_back({ other, rank });
  });
}

std::vector<MpChangeFormREFR::AiVariable> MpActor::GetAiVariables() const
{
  const auto& variables = ChangeForm().aiVariables;
  return variables ? *variables : std::vector<MpChangeFormREFR::AiVariable>();
}

void MpActor::SetAiVariable(uint8_t index, float value)
{
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    if (!changeForm.aiVariables.has_value()) {
      changeForm.aiVariables = std::vector<MpChangeFormREFR::AiVariable>();
    }
    auto& variables = *changeForm.aiVariables;
    for (auto& variable : variables) {
      if (variable.index == index) {
        variable.value = value;
        return;
      }
    }
    variables.push_back({ index, value });
    std::sort(variables.begin(), variables.end());
  });
}

void MpActor::VisitProperties(CreateActorMessage& message,
                              VisitPropertiesMode mode)
{
  const auto baseId = GetBaseId();
  const uint32_t raceId = GetAppearance() ? GetAppearance()->raceId : 0;

  BaseActorValues baseActorValues;
  WorldState* worldState = GetParent();
  // this "if" is needed for unit testing: tests can call VisitProperties
  // without espm attached, which will cause tests to fail
  if (worldState && worldState->HasEspm()) {
    baseActorValues = GetBaseActorValues(worldState, baseId, raceId,
                                         ChangeForm().templateChain);
  }

  MpChangeForm changeForm = GetChangeForm();

  MpObjectReference::VisitProperties(message, mode);

  if (mode == VisitPropertiesMode::All && IsRaceMenuOpen()) {
    message.props.isRaceMenuOpen = true;
  }

  // the permit: the player's own
  // CreateActor names the races the server restricts and the ones its
  // profile may wear, so its race menu can hide the rest (a courtesy: the
  // rule is the server's at UpdateAppearance). Nothing travels while the
  // server restricts no race
  if (mode == VisitPropertiesMode::All && worldState &&
      !worldState->restrictedRaces.empty()) {
    message.props.restrictedRaces = worldState->RestrictedRaceIds();
    message.props.permittedRaces =
      worldState->PermittedRaceIds(GetProfileId());
  }

  if (mode == VisitPropertiesMode::All) {
    baseActorValues.VisitBaseActorValuesAndPercentages(baseActorValues,
                                                       changeForm, message);
  }

  // another game's figure of this player
  // carries the player's recorded maxima as its base values, instead of the
  // million the client used to set, so a script there reads Skyrim's number
  // (Finger of Death's threshold, Nature's Balance's swap). Nothing travels
  // before the first record: the figure keeps the engine's defaults
  if (mode == VisitPropertiesMode::OnlyPublic) {
    if (const auto maxima = RecordedMaxima()) {
      message.props.health = maxima->health;
      message.props.magicka = maxima->magicka;
      message.props.stamina = maxima->stamina;
    }
  }

  message.props.learnedSpells = changeForm.learnedSpells.GetLearnedSpells();

  if (!changeForm.templateChain.empty()) {
    std::vector<uint32_t> templateChain;
    templateChain.reserve(changeForm.templateChain.size());

    for (auto& element : changeForm.templateChain) {
      templateChain.push_back(element.ToFormId(GetParent()->espmFiles));
    }

    message.props.templateChain = std::move(templateChain);
  }

  // Hilde's tanning missing on
  // a seat that joined two minutes into it: a hosted NPC's last action
  // rides to a late joiner as the CreateActor's custom property "lastAction"
  // (the record's own JSON-valued property channel, as isHostedByOther
  // travels; no wire row, so the legacy capture and SCHEMA_VERSION stand),
  // and its puppet replays it once as the view's first action. No player
  // guard: OnUpdateAction records an action for a hosted actor alone, never
  // for the sender's own, and a created actor's base of 0 (the lab's and the
  // tests' placed NPCs) reads as a player's to IsCreatedAsPlayer
  if (pImpl->lastAction) {
    const auto& last = *pImpl->lastAction;
    nlohmann::json value{
      { "action", last.action },
      { "idle", last.idle },
      { "eventName", last.eventName },
      { "type", last.type },
      { "actorAnimationVariables",
        { { "booleans", last.actorAnimationVariables.booleans },
          { "floats", last.actorAnimationVariables.floats },
          { "integers", last.actorAnimationVariables.integers } } }
    };
    CustomPropsEntry entry;
    entry.propName = "lastAction";
    entry.propValueJsonDump = value.dump();
    message.customPropsJsonDumps.push_back(std::move(entry));
  }

  // the record keeps
  // _skymp_isWeapDrawn from every movement sample, but it reached another
  // game only in relayed samples, and the client builds a create's movement
  // sheathed. Another game's create of a living actor the record has drawn
  // carries the custom property "isWeapDrawn" (true), on the same JSON-valued
  // channel as lastAction (no wire row); a sheathed or dead one, and a
  // player's own create, carry none, the client's default
  if (mode == VisitPropertiesMode::OnlyPublic && IsWeaponDrawn() &&
      !IsDead()) {
    CustomPropsEntry entry;
    entry.propName = "isWeapDrawn";
    entry.propValueJsonDump = "true";
    message.customPropsJsonDumps.push_back(std::move(entry));
  }
}

void MpActor::Enable()
{
  if (!ChangeForm().isDisabled) {
    return;
  }
  MpObjectReference::Enable();
}

void MpActor::Disable()
{
  if (ChangeForm().isDisabled) {
    return;
  }

  for (auto& sink : pImpl->disableEventSinks) {
    sink->BeforeDisable(*this);
  }

  MpObjectReference::Disable();

  for (auto [snippetIdx, promise] : pImpl->snippetPromises) {
    spdlog::warn("Disabling actor {:x} with pending snippet promise",
                 GetFormId());
    try {
      promise.Resolve(VarValue::None());
    } catch (std::exception& e) {
      // Not sure if this is possible, but better safe than sorry
      spdlog::error("Exception while resolving pending snippet promise: {}",
                    e.what());
    }
  }

  pImpl->snippetPromises.clear();
}

void MpActor::SendToUser(const IMessageBase& message, bool reliable)
{
  if (callbacks->sendToUser) {
    callbacks->sendToUser(this, message, reliable);
  } else {
    throw std::runtime_error("sendToUser is nullptr");
  }
}

void MpActor::SendToUserDeferred(const IMessageBase& message, bool reliable,
                                 int deferredChannelId,
                                 bool overwritePreviousChannelMessages)
{
  if (callbacks->sendToUserDeferred) {
    callbacks->sendToUserDeferred(this, message, reliable, deferredChannelId,
                                  overwritePreviousChannelMessages);
  } else {
    throw std::runtime_error("sendToUserDeferred is nullptr");
  }
}

Networking::UserId MpActor::GetUserId() const
{
  if (callbacks->getUserId) {
    return callbacks->getUserId(const_cast<MpActor*>(this));
  } else {
    throw std::runtime_error("getUserId is nullptr");
  }
}

MpActor& MpActor::GetActorToSendTo()
{
  // Only send to hoster if actor is offline (no active user)
  // This fixes December 2023 Update "invisible chat" bug
  bool isOffline = GetUserId() == Networking::InvalidUserId;

  auto worldState = GetParent();

  if (isOffline && worldState) {
    // the game hosting this actor's cell
    if (MpActor* host = worldState->HostOf(*this)) {
      // Send messages such as Teleport, ChangeValues to our host
      return *host;
    }
  }

  return *this;
}

bool MpActor::OnEquip(uint32_t baseId)
{
  const auto& espm = GetParent()->GetEspm();
  auto lookupRes = espm.GetBrowser().LookupById(baseId);

  if (!lookupRes.rec) {
    return false;
  }

  const auto recordType = lookupRes.rec->GetType();

  const bool isSpell = recordType == "SPEL";
  const bool isBook = recordType == "BOOK";
  const bool isIngredient = recordType == "INGR";
  const bool isPotion = recordType == "ALCH";

  bool isTorch = false;
  if (espm::utils::Is<espm::LIGH>(recordType)) {
    auto& compressedFieldsCache = GetParent()->GetEspmCache();
    auto light = espm::Convert<espm::LIGH>(lookupRes.rec);
    auto res = light->GetData(compressedFieldsCache);
    isTorch = res.data.flags & espm::LIGH::Flags::CanBeCarried;
  }

  const bool isScroll = recordType == "SCRL";
  const bool isWeapon = recordType == "WEAP";
  const bool isArmor = recordType == "ARMO";
  const bool isAmmo = recordType == "AMMO";

  if (!(isSpell || isIngredient || isPotion || isBook || isTorch || isScroll ||
        isWeapon || isArmor || isAmmo)) {
    return false;
  }

  const bool hasItem = isSpell
    ? ChangeForm().learnedSpells.IsSpellLearned(baseId)
    : GetInventory().GetItemCount(baseId) > 0;

  if (!hasItem) {
    return false;
  }

  // a poison's OnEquip is its player putting it
  // on the right-hand weapon, never a drink. The game's box is its only use
  // of a poison for its player; the engine sends no equip event for it, and
  // the client reports the game's PoisonedWeapon event as this.
  if (isPotion) {
    bool isPoison = false;
    try {
      isPoison = espm::GetData<espm::ALCH>(baseId, GetParent()).isPoison;
    } catch (std::exception& e) {
      spdlog::warn("MpActor::OnEquip {:x} - {:x}: {}", GetFormId(), baseId,
                   e.what());
    }
    if (isPoison) {
      return ApplyPoison(baseId);
    }
  }

  bool spellLearned = false;
  if (isIngredient || isPotion) {
    // observers see a drink's effects
    // through MagicEffects, as every effect, and no longer through the
    // drinker's figure drinking it in their games (which also had a poison
    // "drunk" there)
    EatItem(baseId, recordType);
  } else if (isBook) {
    spellLearned = ReadBook(baseId);
  }

  if (isIngredient || isPotion || spellLearned) {
    RemoveItem(baseId, 1, nullptr);
  }

  const VarValue args[] = {
    VarValue(std::make_shared<EspmGameObject>(lookupRes)), VarValue::None()
  };

  SendPapyrusEvent("OnObjectEquipped", args, std::size(args));

  return true;
}

namespace {
// the doses a poison gives a weapon without
// perks, the game's 1.0 floored (a static read of the box's callback;
// CONFIRMED in game). Perks change
// it through the kModPoisonDoseCount entry point, which waits for M5.
constexpr uint32_t kPoisonDoses = 1;

bool TakesPoison(WorldState& worldState, uint32_t weaponId)
{
  const auto lookup = worldState.GetEspm().GetBrowser().LookupById(weaponId);
  if (!lookup.rec || lookup.rec->GetType() != espm::WEAP::kType) {
    return false;
  }
  const auto weap = espm::GetData<espm::WEAP>(weaponId, &worldState);
  return weap.weapDNAM &&
    weap.weapDNAM->animType != espm::WEAP::AnimType::Other &&
    weap.weapDNAM->animType != espm::WEAP::AnimType::Staff;
}
}

bool MpActor::ApplyPoison(uint32_t poisonId)
{
  auto* worldState = GetParent();
  if (!worldState || GetInventory().GetItemCount(poisonId) == 0) {
    spdlog::warn("MpActor::ApplyPoison {:x} - E_POISON_NOT_HELD: {:x}",
                 GetFormId(), poisonId);
    return false;
  }
  return PoisonRightHandWeapon(Inventory::Entry(poisonId, 1));
}

bool MpActor::PoisonRightHandWeapon(const Inventory::Entry& spent)
{
  auto* worldState = GetParent();
  if (!worldState) {
    return false;
  }
  const uint32_t poisonId = spent.baseId;

  // the weapon worn in the right hand, as the player's game reported it
  std::optional<uint32_t> weaponId;
  for (const auto& entry : GetEquipment().inv.entries) {
    if (WornHand(*worldState, entry) == Inventory::Worn::Right &&
        TakesPoison(*worldState, entry.baseId)) {
      weaponId = entry.baseId;
      break;
    }
  }
  if (!weaponId) {
    spdlog::warn("MpActor::ApplyPoison {:x} - E_POISON_NO_WEAPON: {:x} with "
                 "no weapon that takes it in the right hand",
                 GetFormId(), poisonId);
    return false;
  }

  Inventory inv = GetInventory();
  const auto isWeapon = [&](const Inventory::Entry& e) {
    return e.baseId == *weaponId && e.count > 0;
  };
  // a brewed poison's mark counts as a poison as well
  if (std::any_of(inv.entries.begin(), inv.entries.end(),
                  [&](const Inventory::Entry& e) {
                    return isWeapon(e) &&
                      (e.poisonId.has_value() || e.createdPoison.has_value());
                  })) {
    spdlog::warn("MpActor::ApplyPoison {:x} - E_POISON_ALREADY: {:x} carries "
                 "a poison",
                 GetFormId(), *weaponId);
    return false;
  }
  auto it = std::find_if(inv.entries.begin(), inv.entries.end(), isWeapon);
  if (it == inv.entries.end()) {
    spdlog::warn("MpActor::ApplyPoison {:x} - E_POISON_NO_WEAPON: {:x} is "
                 "not in the server's inventory",
                 GetFormId(), *weaponId);
    return false;
  }

  // one copy takes the mark: the game poisons the worn copy only. A copy
  // alone takes it where it stands, so the inventory keeps its order (as the
  // legacy stack's drink leaves it, which difftest compares); a stack gives
  // one copy to an entry of its own
  Inventory::Entry marked = *it;
  marked.count = 1;
  if (spent.createdBase) {
    // a brewed poison marks the weapon by its definition
    marked.createdPoison = spent.createdBase;
    marked.poisonId.reset();
  } else {
    marked.poisonId = poisonId;
  }
  marked.poisonCount = kPoisonDoses;
  if (it->count == 1) {
    *it = marked;
  } else {
    it->count -= 1;
    inv.AddItems({ marked });
  }
  Inventory::Entry one = spent;
  one.count = 1;
  inv.RemoveItems({ one });
  SetInventory(inv);

  spdlog::info("MpActor::ApplyPoison {:x} - poison {:x}{} on {:x}, {} "
               "dose(s)",
               GetFormId(), poisonId, spent.createdBase ? " (brewed)" : "",
               *weaponId, kPoisonDoses);
  return true;
}

std::optional<uint32_t> MpActor::SpendPoisonDose(
  uint32_t weaponId, std::optional<CreatedForm>* created)
{
  Inventory inv = GetInventory();
  auto it = std::find_if(
    inv.entries.begin(), inv.entries.end(), [&](const Inventory::Entry& e) {
      // a brewed poison's mark counts when the caller takes its definition
      const bool poisoned = e.poisonId.has_value() ||
        (created != nullptr && e.createdPoison.has_value());
      return e.baseId == weaponId && e.count > 0 && poisoned &&
        e.poisonCount.value_or(0) > 0;
    });
  if (it == inv.entries.end()) {
    return std::nullopt;
  }

  const uint32_t poisonId = it->poisonId.value_or(0);
  if (!it->poisonId && created != nullptr) {
    *created = it->createdPoison;
  }
  Inventory::Entry spent = *it;
  spent.count = 1;
  const uint32_t left = *it->poisonCount - 1;
  if (left > 0) {
    spent.poisonCount = left;
  } else {
    spent.poisonId.reset();
    spent.createdPoison.reset();
    spent.poisonCount.reset();
  }
  // a copy alone changes where it stands unless it rejoins a stack of its
  // own kind, so the inventory keeps its order (see ApplyPoison)
  const bool joinsStack = std::any_of(
    inv.entries.begin(), inv.entries.end(),
    [&](const Inventory::Entry& e) { return e.EqualExceptCount(spent); });
  if (it->count == 1 && !joinsStack) {
    *it = spent;
  } else {
    if (it->count > 1) {
      it->count -= 1;
    } else {
      inv.entries.erase(it);
    }
    inv.AddItems({ spent });
  }
  SetInventory(inv);
  return poisonId;
}

void MpActor::AddEventSink(std::shared_ptr<DestroyEventSink> sink)
{
  pImpl->destroyEventSinks.insert(sink);
}

void MpActor::RemoveEventSink(std::shared_ptr<DestroyEventSink> sink)
{
  pImpl->destroyEventSinks.erase(sink);
}

void MpActor::AddEventSink(std::shared_ptr<DisableEventSink> sink)
{
  pImpl->disableEventSinks.insert(sink);
}

void MpActor::RemoveEventSink(std::shared_ptr<DisableEventSink> sink)
{
  pImpl->disableEventSinks.erase(sink);
}

MpChangeForm MpActor::GetChangeForm() const
{
  auto res = MpObjectReference::GetChangeForm();
  res.recType = MpChangeForm::ACHR;
  return res;
}

void MpActor::ApplyChangeForm(const MpChangeForm& newChangeForm)
{
  if (newChangeForm.recType != MpChangeForm::ACHR) {
    throw std::runtime_error(
      "Expected record type to be ACHR, but found REFR");
  }
  MpObjectReference::ApplyChangeForm(newChangeForm);
  EditChangeForm(
    [&](MpChangeForm& changeForm) {
      changeForm = static_cast<const MpChangeForm&>(newChangeForm);

      // Actor without appearance would not be visible so we force player to
      // choose appearance
      if (changeForm.appearanceDump.empty()) {
        changeForm.isRaceMenuOpen = true;
      }

      // ActorValues does not refelect real base actor values set in esp/esm
      // game files since new update
      // this check is added only for test as a workaround. It is to be redone
      // in the nearest future. TODO
      if (GetParent() && GetParent()->HasEspm()) {
        EnsureTemplateChainEvaluated(GetParent()->GetEspm(),
                                     Mode::NoRequestSave);
        // The game files give the base values; the percentages are the
        // actor's own state and come from the record, or every restart
        // heals every actor
        const ActorValues recorded = changeForm.actorValues;
        changeForm.actorValues = GetBaseActorValues(
          GetParent(), GetBaseId(), GetRaceId(), changeForm.templateChain);
        changeForm.actorValues.healthPercentage = recorded.healthPercentage;
        changeForm.actorValues.magickaPercentage = recorded.magickaPercentage;
        changeForm.actorValues.staminaPercentage = recorded.staminaPercentage;
      }

      // A placement that starts dead stays the server's corpse through a
      // load: a record saved alive (its health floored at one point by a
      // host's dead samples) yields to the mark the attach set
      // (MarkPlacedDead), as the engine's Resurrect refuses such a reference
      // on every seat. A reanimation does not outlive a restart. The record's
      // inventory and position stand.
      if (pImpl->placedDead) {
        changeForm.isDead = true;
        changeForm.actorValues.healthPercentage = 0.f;
        changeForm.actorValues.magickaPercentage = 0.f;
        changeForm.actorValues.staminaPercentage = 0.f;
      }
    },
    Mode::NoRequestSave);
  ReapplyMagicEffects();
  // what the record laid in holds is no longer the
  // server's removal (AddItem's rule; a load meets an empty set, the set
  // being the session's)
  ForgetRemovedByServer(GetInventory().entries);

  // a race menu the record keeps open is shown again at the login
  if (ChangeForm().isRaceMenuOpen) {
    pImpl->raceMenuLookDue = true;
  }

  // We do the same in PartOne::SetUserActor for player characters
  if (IsDead() && !IsRespawning()) {
    spdlog::info("MpActor::ApplyChangeForm {:x} - respawning dead actor",
                 GetFormId());
    RespawnWithDelay();
  }

  // Mirrors MpObjectReference impl
  // Perform all required grid operations
  newChangeForm.isDisabled ? Disable() : Enable();
  SetCellOrWorldObsolete(newChangeForm.worldOrCellDesc);
  SetPos(newChangeForm.position);

  // an NPC's record saved with a worn piece its
  // inventory lacks (a body's line: "1 of 13913 leave, worn here 1;
  // the record holds 0", the record loaded at
  // 23:48:23) comes in with its worn set inside its inventory, so no seat
  // is dressed in a piece the body does not hold. A record whose base
  // container is not laid in yet holds no whole inventory to read against
  if (!IsCreatedAsPlayer() && ChangeForm().baseContainerAdded) {
    DropWornNotHeld();
  }

  // ADR-049: the record is the world's state from here on
  pImpl->recordApplied = true;
}

uint32_t MpActor::NextSnippetIndex(
  std::optional<Viet::Promise<VarValue>> promise)
{
  auto res = pImpl->snippetIndex++;
  if (promise) {
    pImpl->snippetPromises[res] = *promise;
  }
  return res;
}

void MpActor::ResolveSnippet(uint32_t snippetIdx, VarValue v)
{
  auto it = pImpl->snippetPromises.find(snippetIdx);
  if (it != pImpl->snippetPromises.end()) {
    auto& promise = it->second;
    promise.Resolve(v);
    pImpl->snippetPromises.erase(it);
  }
}

void MpActor::SetPercentage(espm::ActorValue av, float percentage)
{
  if (IsDead() || pImpl->isRespawning) {
    return;
  }
  if (av == espm::ActorValue::Health && percentage <= 0.f) {
    if (pImpl->immortal || !MayDie(nullptr)) {
      // TIM, one point left instead of death;
      // the same point for an essential or protected base
      percentage = 1.f / std::max(GetMaximumValues().health, 1.f);
    } else {
      Kill(nullptr);
      return;
    }
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    switch (av) {
      case espm::ActorValue::Health:
        changeForm.actorValues.healthPercentage = percentage;
        break;
      case espm::ActorValue::Magicka:
        changeForm.actorValues.magickaPercentage = percentage;
        break;
      case espm::ActorValue::Stamina:
        changeForm.actorValues.staminaPercentage = percentage;
        break;
      default:
        break;
    }
  });

  // Updating timestamp. Note: calling this multiple times for different AVs
  // is fine but might be slightly inefficient if batched.
  SetLastAttributesPercentagesUpdate(std::chrono::steady_clock::now());
}

void MpActor::SetPercentages(const ActorValues& actorValues,
                             MpActor* aggressor)
{
  if (IsDead() || pImpl->isRespawning) {
    return;
  }
  float health = ImmortalHealth(actorValues.healthPercentage);
  if (health == 0.f) {
    if (MayDie(aggressor)) {
      // ADR-050 decision 2: a hosted NPC's
      // death is its host's engine's, from the cause this number sent; the
      // record reads zero now and the kill waits for the report (or the
      // window, PartOne::TickDeaths)
      auto worldState = GetParent();
      if (worldState && worldState->npcEngineDeaths && HostedBy()) {
        BeginPendingDeath(aggressor);
      } else {
        Kill(aggressor);
        return;
      }
    } else {
      // essential, or protected and not a player's hand: one point left
      health = 1.f / std::max(GetMaximumValues().health, 1.f);
    }
  }
  // a value the server raises holds against the client's reports until one
  // reaches it; a lowered one needs no
  // hold, the crop takes a stale higher report
  const ActorValues before = GetChangeForm().actorValues;
  const auto nowMs = WallNowMs();
  const auto raise = [&](espm::ActorValue av, float was, float is) {
    if (is > was + skymp::rules::attributes_applied_within()) {
      skymp::rules::percentages_hold(pImpl->heldPercentages,
                                     static_cast<uint8_t>(av), is, nowMs);
    }
  };
  raise(espm::ActorValue::Health, before.healthPercentage, health);
  raise(espm::ActorValue::Magicka, before.magickaPercentage,
        actorValues.magickaPercentage);
  raise(espm::ActorValue::Stamina, before.staminaPercentage,
        actorValues.staminaPercentage);
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.actorValues.healthPercentage = health;
    changeForm.actorValues.magickaPercentage = actorValues.magickaPercentage;
    changeForm.actorValues.staminaPercentage = actorValues.staminaPercentage;
  });
  SetLastAttributesPercentagesUpdate(std::chrono::steady_clock::now());
}

void MpActor::NetSendChangeValues(
  const ActorValues& actorValues,
  const std::optional<std::vector<espm::ActorValue>>& avFilter)
{
  ChangeValuesMessage message;
  message.idx = GetIdx();

  static const std::vector<espm::ActorValue> kDefaultAvFilter = {
    espm::ActorValue::Health, espm::ActorValue::Magicka,
    espm::ActorValue::Stamina
  };

  const std::vector<espm::ActorValue>& avFilterRef =
    avFilter.has_value() ? *avFilter : kDefaultAvFilter;

  int numUpdatedValues = 0;

  if (avFilterRef.empty()) {
    // If no filter is provided, send all actor values
    message.data.health = actorValues.healthPercentage;
    message.data.magicka = actorValues.magickaPercentage;
    message.data.stamina = actorValues.staminaPercentage;
  } else {
    // Filter actor values based on the provided filter
    for (const auto& av : avFilterRef) {
      switch (av) {
        case espm::ActorValue::Health:
          message.data.health = actorValues.healthPercentage;
          numUpdatedValues++;
          break;
        case espm::ActorValue::Magicka:
          message.data.magicka = actorValues.magickaPercentage;
          numUpdatedValues++;
          break;
        case espm::ActorValue::Stamina:
          message.data.stamina = actorValues.staminaPercentage;
          numUpdatedValues++;
          break;
        default:
          break;
      }
    }
  }

  if (numUpdatedValues > 0) {
    GetActorToSendTo().SendToUser(message, true);
  }
}

void MpActor::NetSetPercentages(
  const ActorValues& actorValues, MpActor* aggressor,
  const std::optional<std::vector<espm::ActorValue>>& avFilter)
{
  // an immortal actor's game hears its one point, never nothing, which its
  // own game would take for a death
  ActorValues values = actorValues;
  values.healthPercentage = ImmortalHealth(values.healthPercentage);
  static const std::vector<espm::ActorValue> kAll = {
    espm::ActorValue::Health, espm::ActorValue::Magicka,
    espm::ActorValue::Stamina
  };
  const std::vector<espm::ActorValue>& touched =
    avFilter.has_value() && !avFilter->empty() ? *avFilter : kAll;
  const bool healthTouched =
    std::find(touched.begin(), touched.end(), espm::ActorValue::Health) !=
    touched.end();
  auto worldState = GetParent();
  MpActor* host = HostedBy();
  // ADR-050 decision 2, deaths by the engine:
  // a hosted NPC's health reaches its host as a CAUSE (the resulting
  // percentage, the aggressor), which the host's engine applies through its
  // own damage entry; its other values as before; every other listener
  // hears the resulting values at once (the attacker's bar moves within a
  // round trip, not at the host's next sample)
  if (host && healthTouched && worldState && worldState->npcEngineDeaths) {
    DamageCauseMessage cause;
    cause.idx = GetIdx();
    cause.attacker = aggressor ? aggressor->GetFormId() : 0;
    cause.health = values.healthPercentage;
    cause.killMove = false;
    host->SendToUser(cause, true);
    std::vector<espm::ActorValue> rest;
    for (const auto av : touched) {
      if (av != espm::ActorValue::Health) {
        rest.push_back(av);
      }
    }
    if (!rest.empty()) {
      NetSendChangeValues(values, rest);
    }
    SendValuesToOtherListeners(values, touched, host);
  } else {
    NetSendChangeValues(values, avFilter);
  }
  SetPercentages(values, aggressor);
}

MpActor* MpActor::HostedBy()
{
  if (IsCreatedAsPlayer() || GetUserId() != Networking::InvalidUserId) {
    return nullptr;
  }
  auto worldState = GetParent();
  if (!worldState) {
    return nullptr;
  }
  return worldState->HostOf(*this);
}

void MpActor::SendValuesToOtherListeners(
  const ActorValues& values, const std::vector<espm::ActorValue>& touched,
  MpActor* host)
{
  ChangeValuesMessage out;
  out.idx = GetIdx();
  for (const auto av : touched) {
    switch (av) {
      case espm::ActorValue::Health:
        out.data.health = values.healthPercentage;
        break;
      case espm::ActorValue::Magicka:
        out.data.magicka = values.magickaPercentage;
        break;
      case espm::ActorValue::Stamina:
        out.data.stamina = values.staminaPercentage;
        break;
      default:
        break;
    }
  }
  // every listener with a user but the host (OnHostedActorState's loop)
  for (auto listener : GetActorListeners()) {
    if (listener == host ||
        listener->GetUserId() == Networking::InvalidUserId) {
      continue;
    }
    listener->SendToUser(out, true);
  }
}

void MpActor::KillOrDefer(MpActor* killer, bool killMove)
{
  auto worldState = GetParent();
  MpActor* host = HostedBy();
  if (!host || !worldState || !worldState->npcEngineDeaths || IsDead()) {
    Kill(killer);
    return;
  }
  DamageCauseMessage cause;
  cause.idx = GetIdx();
  cause.attacker = killer ? killer->GetFormId() : 0;
  cause.health = 0.f;
  cause.killMove = killMove;
  host->SendToUser(cause, true);
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.actorValues.healthPercentage = 0.f;
  });
  SetLastAttributesPercentagesUpdate(std::chrono::steady_clock::now());
  BeginPendingDeath(killer);
}

void MpActor::BeginPendingDeath(MpActor* aggressor)
{
  if (pImpl->pendingDeath || IsDead()) {
    return;
  }
  pImpl->pendingDeath = true;
  pImpl->pendingDeathAggressor = aggressor ? aggressor->GetFormId() : 0;
  pImpl->pendingDeathSinceMs = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
  if (auto worldState = GetParent()) {
    worldState->pendingDeaths.insert(GetFormId());
  }
  MpActor* host = HostedBy();
  spdlog::info("[verb:npc-fate] death pending on {:x}: the server's number "
               "reached zero (aggressor {:x}); its host {:x} reports within "
               "{} ms or the kill is the server's word",
               GetFormId(), pImpl->pendingDeathAggressor,
               host ? host->GetFormId() : 0u, kPendingDeathMs);
}

bool MpActor::HasPendingDeath() const
{
  return pImpl->pendingDeath;
}

uint64_t MpActor::PendingDeathSinceMs() const
{
  return pImpl->pendingDeathSinceMs;
}

void MpActor::RecordPendingDeathAt(uint64_t sinceMs)
{
  pImpl->pendingDeathSinceMs = sinceMs;
}

uint32_t MpActor::PendingDeathAggressor() const
{
  return pImpl->pendingDeathAggressor;
}

float MpActor::ImmortalHealth(float healthPercentage)
{
  if (!pImpl->immortal || healthPercentage > 0.f) {
    return healthPercentage;
  }
  return 1.f / std::max(GetMaximumValues().health, 1.f);
}

std::chrono::steady_clock::time_point
MpActor::GetLastAttributesPercentagesUpdate()
{
  return pImpl->lastAttributesUpdateTimePoint;
}

std::chrono::steady_clock::time_point MpActor::GetLastHitTime(
  std::optional<uint32_t> targetId) const
{
  if (!targetId) {
    if (pImpl->lastHitTimesLRU.empty()) {
      return std::chrono::steady_clock::time_point();
    }
    return pImpl->lastHitTimesLRU.back().second;
  }

  for (const auto& entry : pImpl->lastHitTimesLRU) {
    if (entry.first == *targetId) {
      return entry.second;
    }
  }
  return std::chrono::steady_clock::time_point();
}

void MpActor::SetLastBed(uint32_t bedId,
                         std::chrono::steady_clock::time_point timePoint)
{
  pImpl->lastBedId = bedId;
  pImpl->lastBedTimePoint = timePoint;
}

std::pair<uint32_t, std::chrono::steady_clock::time_point>
MpActor::GetLastBed() const
{
  return { pImpl->lastBedId, pImpl->lastBedTimePoint };
}

void MpActor::SetOpenBook(uint32_t refrId)
{
  pImpl->openBookId = refrId;
  pImpl->openBookRecordHeld = false;
}

uint32_t MpActor::GetOpenBook() const
{
  return pImpl->openBookId;
}

void MpActor::ReadBookAtOpen(uint32_t baseId)
{
  ReadBookEvent readBookEvent(this, baseId,
                              ReadBookEvent::RecordSend::kAtOpenEnd);
  readBookEvent.Fire(GetParent());
  pImpl->openBookRecordHeld =
    pImpl->openBookId != 0 && readBookEvent.RecordHeld();
}

void MpActor::EndOpenBook()
{
  const uint32_t refrId = pImpl->openBookId;
  const bool held = pImpl->openBookRecordHeld;
  SetOpenBook(0);
  if (!held) {
    return;
  }
  // its game's engine raised the skill at the Book Menu's open, after the
  // open reply; this record replaces that number with the server's
  // (actorValuesService.ts apply: SetActorValueBase, SetPlayerSkill), as the
  // inventory read's does
  spdlog::info("[verb:books] {:x} ends its open of book {:x}: the skill "
               "book's record goes to its game",
               GetFormId(), refrId);
  SendActorValueRecord();
}

uint64_t MpActor::NextRestedGrant()
{
  return ++pImpl->restedGrant;
}

uint64_t MpActor::GetRestedGrant() const
{
  return pImpl->restedGrant;
}

void MpActor::SetMapMarkersPending(bool pending)
{
  pImpl->mapMarkersPending = pending;
}

bool MpActor::TakeMapMarkersPending()
{
  return std::exchange(pImpl->mapMarkersPending, false);
}

bool MpActor::IsMapMarkersPending() const
{
  return pImpl->mapMarkersPending;
}

std::vector<IngredientEffects> MpActor::GetIngredientEffects() const
{
  const auto& effects = ChangeForm().ingredientEffects;
  return effects ? *effects : std::vector<IngredientEffects>();
}

bool MpActor::RecordIngredientEffects(const FormDesc& ingredient, uint8_t mask)
{
  // what is recorded for it now (no entry counts as nothing known)
  uint8_t recordedMask = 0;
  if (const auto& recorded = ChangeForm().ingredientEffects) {
    for (const auto& entry : *recorded) {
      if (entry.ingredient == ingredient) {
        recordedMask = entry.mask;
      }
    }
  }
  const uint8_t newMask =
    skymp::rules::ingredient_effects_union(recordedMask, mask);
  if (newMask == recordedMask) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    if (!changeForm.ingredientEffects) {
      changeForm.ingredientEffects.emplace();
    }
    auto& effects = *changeForm.ingredientEffects;
    for (auto& entry : effects) {
      if (entry.ingredient == ingredient) {
        entry.mask = newMask;
        return;
      }
    }
    effects.push_back(IngredientEffects{ ingredient, newMask });
  });
  return true;
}

std::vector<FormDesc> MpActor::GetKnownEnchantments() const
{
  const auto& known = ChangeForm().knownEnchantments;
  return known ? *known : std::vector<FormDesc>();
}

bool MpActor::RecordKnownEnchantment(const FormDesc& enchantment)
{
  const auto& known = ChangeForm().knownEnchantments;
  if (known &&
      std::find(known->begin(), known->end(), enchantment) != known->end()) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    if (!changeForm.knownEnchantments) {
      changeForm.knownEnchantments.emplace();
    }
    changeForm.knownEnchantments->push_back(enchantment);
  });
  return true;
}

std::vector<MpChangeFormREFR::PlayerRelation> MpActor::GetPlayerRelations()
  const
{
  const auto& relations = ChangeForm().playerRelations;
  return relations ? *relations
                   : std::vector<MpChangeFormREFR::PlayerRelation>();
}

void MpActor::SetPlayerRelations(
  std::vector<MpChangeFormREFR::PlayerRelation> relations)
{
  if (relations == GetPlayerRelations()) {
    return;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    if (relations.empty()) {
      changeForm.playerRelations.reset();
    } else {
      changeForm.playerRelations = std::move(relations);
    }
  });
}

CrimeRecord MpActor::GetCrimeRecord() const
{
  const auto& record = ChangeForm().crimeRecord;
  return record ? *record : CrimeRecord();
}

bool MpActor::SetCrimeGold(const FormDesc& faction, uint32_t violent,
                           uint32_t nonViolent)
{
  const auto record = GetCrimeRecord();
  const CrimeGold* held = record.Find(faction);
  if ((held && held->violent == violent && held->nonViolent == nonViolent) ||
      (!held && violent == 0 && nonViolent == 0)) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    if (!changeForm.crimeRecord) {
      changeForm.crimeRecord.emplace();
    }
    changeForm.crimeRecord->Set(faction, violent, nonViolent);
  });
  return true;
}

std::vector<espm::Effects::Effect> MpActor::EffectsOfCreated(
  const CreatedForm& form)
{
  std::vector<espm::Effects::Effect> effects;
  effects.reserve(form.effects.size());
  for (const auto& created : form.effects) {
    espm::Effects::Effect effect;
    effect.effectId = created.mgef;
    effect.magnitude = created.magnitude;
    effect.areaOfEffect = created.area;
    effect.duration = created.duration;
    effects.push_back(effect);
  }
  return effects;
}

bool MpActor::OnEquipCreated(uint32_t templateId, const CreatedForm& form)
{
  if (form.kind != CreatedForm::kPotion && form.kind != CreatedForm::kPoison) {
    spdlog::warn("MpActor::OnEquipCreated {:x} - E_CREATED_KIND: kind {} of "
                 "{:x} is no potion or poison",
                 GetFormId(), form.kind, templateId);
    return false;
  }
  const Inventory inv = GetInventory();
  const auto it = std::find_if(
    inv.entries.begin(), inv.entries.end(), [&](const Inventory::Entry& e) {
      return e.baseId == templateId && e.count > 0 && e.createdBase &&
        e.createdBase->SameAs(form);
    });
  if (it == inv.entries.end()) {
    spdlog::warn("MpActor::OnEquipCreated {:x} - E_CREATED_NOT_HELD: no "
                 "stack of {:x} with that definition ({} effect(s))",
                 GetFormId(), templateId, form.effects.size());
    return false;
  }
  const Inventory::Entry held = *it;
  if (form.kind == CreatedForm::kPoison) {
    return PoisonRightHandWeapon(held);
  }
  // the effects the record's stack holds, the crafter's engine's numbers,
  // run through the effect rule as a game-file potion's are
  // (EatItemEvent), with the template as their source; the template's own
  // record never runs
  Inventory::Entry one = held;
  one.count = 1;
  RemoveItems({ one });
  ApplyEffects(templateId, EffectsOfCreated(*held.createdBase), 1.f, 0, false);
  spdlog::info("MpActor::OnEquipCreated {:x} - drank a brewed potion of {:x} "
               "({} effect(s))",
               GetFormId(), templateId, held.createdBase->effects.size());
  return true;
}

void MpActor::SetJailTerm(std::optional<JailTerm> term)
{
  EditChangeForm([&](MpChangeForm& changeForm) {
    if (!changeForm.crimeRecord) {
      changeForm.crimeRecord.emplace();
    }
    changeForm.crimeRecord->jail = std::move(term);
  });
}

bool MpActor::AddJailBelonging(const Inventory::Entry& entry)
{
  const auto& record = ChangeForm().crimeRecord;
  if (!record || !record->jail) {
    return false;
  }
  const FormDesc faction = record->jail->faction;
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.crimeRecord->AddBelongings(faction, { entry });
  });
  return true;
}

uint32_t MpActor::TakeJailBelonging(const FormDesc& faction,
                                    const Inventory::Entry& entry)
{
  const auto& record = ChangeForm().crimeRecord;
  const Inventory* held = record ? record->BelongingsIn(faction) : nullptr;
  if (!held || entry.count == 0) {
    return 0;
  }
  uint32_t own = 0;
  for (const auto& e : held->entries) {
    if (e.EqualExceptCount(entry)) {
      own += e.count;
    }
  }
  const uint32_t off = std::min(own, entry.count);
  if (off == 0) {
    return 0;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    Inventory::Entry taken = entry;
    taken.count = off;
    changeForm.crimeRecord->RemoveBelongings(faction, { taken });
  });
  return off;
}

void MpActor::DropJailBelongings(const FormDesc& faction)
{
  const auto& record = ChangeForm().crimeRecord;
  if (!record || !record->BelongingsIn(faction)) {
    return;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.crimeRecord->DropBelongings(faction);
  });
}

void MpActor::OpenArrestWindow(ArrestWindow window)
{
  pImpl->arrestWindow = std::move(window);
}

const MpActor::ArrestWindow* MpActor::GetArrestWindow() const
{
  if (!pImpl->arrestWindow ||
      std::chrono::steady_clock::now() > pImpl->arrestWindow->until) {
    return nullptr;
  }
  return &*pImpl->arrestWindow;
}

bool MpActor::ArrestStripTakes(uint32_t containerId) const
{
  const auto* window = GetArrestWindow();
  return window && containerId != 0 &&
    (containerId == window->evidenceChest ||
     containerId == window->belongingsChest);
}

ShoutRecord MpActor::GetShoutRecord() const
{
  const auto& record = ChangeForm().shoutRecord;
  return record ? *record : ShoutRecord();
}

namespace {
template <class Record>
auto& ShoutListOf(Record& record, MpActor::ShoutEntry kind)
{
  switch (kind) {
    case MpActor::ShoutEntry::Shout:
      return record.shouts;
    case MpActor::ShoutEntry::WordKnown:
      return record.wordsKnown;
    default:
      return record.wordsUnlocked;
  }
}
}

bool MpActor::RecordShoutEntry(ShoutEntry kind, const FormDesc& form)
{
  const ShoutRecord current = GetShoutRecord();
  const auto& list = ShoutListOf(current, kind);
  if (std::find(list.begin(), list.end(), form) != list.end()) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    if (!changeForm.shoutRecord) {
      changeForm.shoutRecord.emplace();
    }
    ShoutListOf(*changeForm.shoutRecord, kind).push_back(form);
  });
  return true;
}

bool MpActor::ForgetShoutEntry(ShoutEntry kind, const FormDesc& form)
{
  const ShoutRecord current = GetShoutRecord();
  const auto& list = ShoutListOf(current, kind);
  if (std::find(list.begin(), list.end(), form) == list.end()) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    if (!changeForm.shoutRecord) {
      return;
    }
    auto& entries = ShoutListOf(*changeForm.shoutRecord, kind);
    entries.erase(std::remove(entries.begin(), entries.end(), form),
                  entries.end());
  });
  return true;
}

bool MpActor::HasShoutEntry(ShoutEntry kind, uint32_t formId) const
{
  const auto& record = ChangeForm().shoutRecord;
  auto* worldState = GetParent();
  if (!record || !worldState) {
    return false;
  }
  const auto& list = ShoutListOf(*record, kind);
  const auto form = FormDesc::FromFormId(formId, worldState->espmFiles);
  return std::find(list.begin(), list.end(), form) != list.end();
}

std::pair<uint32_t, std::chrono::steady_clock::time_point>
MpActor::GetLastEaten() const
{
  return { pImpl->lastEatenId, pImpl->lastEatenTimePoint };
}

std::vector<Favorite> MpActor::GetFavorites() const
{
  const auto& favorites = ChangeForm().favorites;
  return favorites ? *favorites : std::vector<Favorite>();
}

bool MpActor::SetFavorites(std::vector<Favorite> favorites)
{
  if (favorites == GetFavorites()) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.favorites = std::move(favorites);
  });
  return true;
}

std::vector<PlayerGlobal> MpActor::GetPlayerGlobals() const
{
  const auto& globals = ChangeForm().playerGlobals;
  return globals ? *globals : std::vector<PlayerGlobal>();
}

bool MpActor::SetPlayerGlobals(std::vector<PlayerGlobal> globals)
{
  if (globals == GetPlayerGlobals()) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.playerGlobals = std::move(globals);
  });
  for (MpObjectReference* listener : GetListeners()) {
    MpActor* viewer = listener ? listener->AsActor() : nullptr;
    if (viewer && viewer != this) {
      SendFigureGlobalsTo(*viewer);
    }
  }
  return true;
}

std::optional<ActorValueRecord> MpActor::GetActorValueRecord() const
{
  return ChangeForm().actorValueRecord;
}

bool MpActor::SetActorValueRecord(ActorValueRecord record)
{
  const auto had = GetActorValueRecord();
  if (had == record) {
    return false;
  }
  const bool perks = !had || had->perks != record.perks;
  const bool values = !had || had->bases != record.bases;
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.actorValueRecord = std::move(record);
  });
  if (perks || values) {
    for (MpObjectReference* listener : GetListeners()) {
      MpActor* viewer = listener ? listener->AsActor() : nullptr;
      if (viewer && viewer != this) {
        SendFigureStateTo(*viewer, perks, values);
      }
    }
  }
  return true;
}

const std::vector<std::pair<uint8_t, float>>& MpActor::GetHeldActorValues()
  const
{
  return pImpl->heldActorValues;
}

void MpActor::SetHeldActorValues(std::vector<std::pair<uint8_t, float>> held)
{
  pImpl->heldActorValues = std::move(held);
}

bool MpActor::IsActorValuesLoginPending() const
{
  return pImpl->actorValuesLoginPending;
}

void MpActor::SetActorValuesLoginPending(bool pending)
{
  pImpl->actorValuesLoginPending = pending;
}

bool MpActor::SetActorValueBaseByServer(uint8_t av, float value)
{
  if (!skymp::rules::actor_values_set_ok(av, value)) {
    return false;
  }
  auto held = GetHeldActorValues();
  auto heldIt = std::find_if(held.begin(), held.end(),
                             [&](const auto& h) { return h.first == av; });
  if (heldIt != held.end()) {
    heldIt->second = value;
  } else {
    held.emplace_back(av, value);
  }
  SetHeldActorValues(std::move(held));

  auto record = GetActorValueRecord();
  if (!record) {
    return true; // enters the record with the player's first report
  }
  auto& bases = record->bases;
  auto baseIt = std::find_if(bases.begin(), bases.end(),
                             [&](const auto& b) { return b.first == av; });
  if (baseIt != bases.end()) {
    baseIt->second = value;
  } else {
    bases.emplace_back(av, value);
  }
  // a skill's number is its progress entry's
  // level and the base is that level shown, so a set of a skill moves the
  // progress with the base (the level set, no experience toward the next,
  // the table's cost of the next step); else the skill's next use recomputes
  // the base from the old progress and the set snaps back
  const int16_t skillIndex = skymp::rules::actor_values_skill_index(av);
  if (skillIndex >= 0) {
    const float cost = (GetParent() && GetParent()->skillLevelCost)
      ? GetParent()->skillLevelCost(
          av, static_cast<uint8_t>(std::clamp(value, 0.f, 255.f)))
      : 0.f;
    if (cost > 0.f) {
      auto& skills = record->skills;
      auto skillIt = std::find_if(
        skills.begin(), skills.end(), [&](const ActorValueRecord::Skill& s) {
          return s.skill == static_cast<uint8_t>(skillIndex);
        });
      if (skillIt == skills.end()) {
        skills.push_back(ActorValueRecord::Skill{
          static_cast<uint8_t>(skillIndex), value, 0.f, cost });
      } else {
        skillIt->level = value;
        skillIt->xp = 0.f;
        skillIt->threshold = cost;
      }
    } else {
      spdlog::warn("[verb:leveling] E_SKILL_SET_NO_COST: {:x} skill av {} set "
                   "to {} with no level cost (no skill table installed); the "
                   "base moves alone",
                   GetFormId(), av, value);
    }
  }
  SetActorValueRecord(std::move(*record));
  SendActorValueRecord();
  return true;
}

std::optional<float> MpActor::GetRecordedActorValueBase(uint8_t av) const
{
  if (auto record = GetActorValueRecord()) {
    for (const auto& [a, base] : record->bases) {
      if (a == av) {
        return base;
      }
    }
  }
  for (const auto& [a, value] : GetHeldActorValues()) {
    if (a == av) {
      return value;
    }
  }
  return std::nullopt;
}

namespace {
ActorValuesMessage ActorValuesOf(const ActorValueRecord& record)
{
  ActorValuesMessage message;
  for (const auto& [av, base] : record.bases) {
    message.bases.push_back(ActorValuesMessage::Base{ av, base });
  }
  for (const auto& skill : record.skills) {
    message.skills.push_back(ActorValuesMessage::Skill{
      skill.skill, skill.level, skill.xp, skill.threshold });
  }
  message.xp = record.xp;
  message.threshold = record.threshold;
  message.level = record.level;
  for (const auto& [skill, count] : record.legendary) {
    message.legendary.push_back(ActorValuesMessage::Legendary{ skill, count });
  }
  return message;
}
}

void MpActor::SendActorValueRecord()
{
  const auto record = GetActorValueRecord();
  if (!record) {
    return;
  }
  SendToUser(ActorValuesOf(*record), true);
}

void MpActor::SendFigureStateTo(MpActor& listener, bool perks, bool values)
{
  const auto record = GetActorValueRecord();
  if (!record) {
    return;
  }
  auto* worldState = GetParent();
  perks = perks && worldState && worldState->perksEnabled;
  if (perks) {
    PerkStateMessage message;
    message.perks = record->perks;
    message.actor = GetFormId();
    listener.SendToUser(message, true);
  }
  if (values) {
    auto message = ActorValuesOf(*record);
    message.actor = GetFormId();
    listener.SendToUser(message, true);
  }
  if (perks || values) {
    spdlog::info("[verb:the-player] {:x}'s {} sent to {:x}'s game for its "
                 "figure: {} perk(s), {} base(s)",
                 GetFormId(),
                 perks && values ? "perks and actor values"
                   : perks       ? "perks"
                                 : "actor values",
                 listener.GetFormId(), record->perks.size(),
                 record->bases.size());
  }
}

void MpActor::SendFigureGlobalsTo(MpActor& listener)
{
  auto* worldState = GetParent();
  if (!IsCreatedAsPlayer() || !worldState) {
    return;
  }
  // a player with none recorded is named too, with no value: the listener's
  // game then knows the figure's player keeps the game files' values
  PlayerGlobalsMessage message;
  message.actor = GetFormId();
  for (const auto& global : GetPlayerGlobals()) {
    try {
      message.values.push_back(
        { global.global.ToFormId(worldState->espmFiles), global.value });
    } catch (const std::exception&) {
      // a recorded global whose plugin this load order lacks
    }
  }
  listener.SendToUser(message, true);
  spdlog::info("[verb:player-globals] {:x}'s own globals sent to {:x}'s game "
               "for its figure: {} value(s)",
               GetFormId(), listener.GetFormId(), message.values.size());
}

bool MpActor::HasPerk(uint32_t perk) const
{
  const auto record = GetActorValueRecord();
  return record &&
    std::binary_search(record->perks.begin(), record->perks.end(), perk);
}

bool MpActor::AddPerkByServer(uint32_t perk, bool asPick)
{
  if (perk == 0 || HasPerk(perk)) {
    return false;
  }
  auto record = GetActorValueRecord().value_or(ActorValueRecord{});
  if (record.perks.size() >= skymp::rules::perks_max()) {
    spdlog::warn("[verb:perks] E_PERK_FULL: {:x} holds {} perk(s), the "
                 "wire's most; {:x} not added",
                 GetFormId(), record.perks.size(), perk);
    return false;
  }
  record.perks.insert(
    std::upper_bound(record.perks.begin(), record.perks.end(), perk), perk);
  if (asPick && record.perkPicks < std::numeric_limits<uint16_t>::max()) {
    ++record.perkPicks;
  }
  SetActorValueRecord(record);
  return true;
}

bool MpActor::RemovePerkByServer(uint32_t perk)
{
  auto record = GetActorValueRecord();
  if (!record) {
    return false;
  }
  const auto range =
    std::equal_range(record->perks.begin(), record->perks.end(), perk);
  if (range.first == range.second) {
    return false;
  }
  record->perks.erase(range.first, range.second);
  SetActorValueRecord(*record);
  return true;
}

uint16_t MpActor::PerkPoints() const
{
  const auto record = GetActorValueRecord();
  if (!record) {
    return 0;
  }
  return skymp::rules::perk_points(record->level, record->perkPicks);
}

void MpActor::SendPerkState()
{
  // the switch off: no state leaves the server (the console's SetLevel or a
  // gamemode's Actor.AddPerk would otherwise strip a seat's own perks)
  if (auto* worldState = GetParent();
      !worldState || !worldState->perksEnabled) {
    return;
  }
  PerkStateMessage message;
  if (const auto record = GetActorValueRecord()) {
    message.perks = record->perks;
  }
  message.points = PerkPoints();
  SendToUser(message, true);
}

std::string MpActor::GetRaceMenuPreset() const
{
  const auto& preset = ChangeForm().raceMenuPreset;
  return preset ? *preset : std::string();
}

bool MpActor::SetRaceMenuPreset(std::string preset)
{
  if (preset == GetRaceMenuPreset()) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.raceMenuPreset = std::move(preset);
  });
  return true;
}

bool MpActor::TakeRaceMenuLookDue()
{
  return std::exchange(pImpl->raceMenuLookDue, false);
}

std::chrono::steady_clock::time_point MpActor::GetLastHitTakenTime() const
{
  return pImpl->lastHitTakenTimePoint;
}

void MpActor::SetLastHitTakenTime(
  std::chrono::steady_clock::time_point timePoint)
{
  pImpl->lastHitTakenTimePoint = timePoint;
}

void MpActor::SetLastAttributesPercentagesUpdate(
  std::chrono::steady_clock::time_point timePoint)
{
  pImpl->lastAttributesUpdateTimePoint = timePoint;
}

void MpActor::SetLastHitTime(uint32_t targetId,
                             std::chrono::steady_clock::time_point timePoint)
{
  constexpr size_t kMaxHitMemory = 16;

  auto& hits = pImpl->lastHitTimesLRU;

  auto it =
    std::find_if(hits.begin(), hits.end(), [targetId](const auto& entry) {
      return entry.first == targetId;
    });

  if (it != hits.end()) {
    it->second = timePoint;
    std::rotate(it, it + 1, hits.end());
    return;
  }

  if (kMaxHitMemory > 0) {
    if (pImpl->lastHitTimesLRU.size() >= kMaxHitMemory) {
      pImpl->lastHitTimesLRU.erase(pImpl->lastHitTimesLRU.begin());
    }
    pImpl->lastHitTimesLRU.push_back({ targetId, timePoint });
  }
}

size_t MpActor::CountRecentHits(std::chrono::duration<float> timeWindow) const
{
  size_t count = 0;
  if (pImpl->lastHitTimesLRU.size() > 0) {
    const auto now = std::chrono::steady_clock::now();
    for (const auto& entry : pImpl->lastHitTimesLRU) {
      if (now - entry.second < timeWindow) {
        count++;
      }
    }
  }
  return count;
}

std::chrono::duration<float> MpActor::GetDurationOfAttributesPercentagesUpdate(
  std::chrono::steady_clock::time_point now)
{
  std::chrono::duration<float> timeAfterRegeneration =
    now - pImpl->lastAttributesUpdateTimePoint;
  return timeAfterRegeneration;
}

const bool& MpActor::IsRaceMenuOpen() const
{
  return ChangeForm().isRaceMenuOpen;
}

const bool& MpActor::IsDead() const
{
  return ChangeForm().isDead;
}

const bool& MpActor::IsRespawning() const
{
  return pImpl->isRespawning;
}

void MpActor::MarkPlacedDead()
{
  pImpl->placedDead = true;
  pImpl->isRespawning = false;
  EditChangeForm(
    [&](MpChangeForm& changeForm) {
      changeForm.isDead = true;
      changeForm.actorValues.healthPercentage = 0.f;
      changeForm.actorValues.magickaPercentage = 0.f;
      changeForm.actorValues.staminaPercentage = 0.f;
    },
    Mode::NoRequestSave);
}

bool MpActor::IsPlacedDead() const
{
  return pImpl->placedDead;
}

bool MpActor::IsSpellLearned(const uint32_t spellId) const
{
  return ChangeForm().learnedSpells.IsSpellLearned(spellId) ||
    IsSpellLearnedFromBase(spellId);
}

bool MpActor::IsSpellLearnedFromBase(const uint32_t spellId) const
{
  const auto known = KnownBaseSpells();
  return std::find(known.begin(), known.end(), spellId) != known.end();
}

std::vector<uint32_t> MpActor::KnownBaseSpells() const
{
  std::vector<uint32_t> known;
  const auto npcData = espm::GetData<espm::NPC_>(GetBaseId(), GetParent());
  const auto npc = GetParent()->GetEspm().GetBrowser().LookupById(GetBaseId());

  // the race the actor wears: the one its appearance records (a player's
  // race menu choice, the vampire race a turn records in its place) where
  // the load order holds that race, else its base record's
  uint32_t raceId = npc.ToGlobalId(npcData.race);
  if (const auto appearance = GetAppearance()) {
    const auto worn =
      GetParent()->GetEspm().GetBrowser().LookupById(appearance->raceId);
    if (espm::Convert<espm::RACE>(worn.rec)) {
      raceId = appearance->raceId;
    }
  }

  const auto raceData = espm::GetData<espm::RACE>(raceId, GetParent());
  const auto race = GetParent()->GetEspm().GetBrowser().LookupById(raceId);

  for (auto npcSpellRaw : npcData.spells) {
    known.push_back(npc.ToGlobalId(npcSpellRaw));
  }

  // ADR-050: the list of the
  // template the chain names for spells (NPC_'s UseSpelllist flag) where the
  // server has evaluated the chain; a chain not evaluated, or one that walks
  // into a leveled list, answers nothing here and the base's own list stands
  // (a hosted actor's cast of a spell outside this set is recorded, not
  // refused: ActionListener::OnSpellCast)
  std::string chainError;
  EvaluateTemplateNoThrow<espm::NPC_::UseSpelllist>(
    GetParent(), GetBaseId(), GetTemplateChain(),
    [&known](const auto& lookup, const auto& data) {
      for (auto raw : data.spells) {
        known.push_back(lookup.ToGlobalId(raw));
      }
      return true;
    },
    &chainError);

  for (auto raceSpellRaw : raceData.spells) {
    known.push_back(race.ToGlobalId(raceSpellRaw));
  }

  return known;
}

std::vector<uint32_t> MpActor::GetSpellList() const
{
  return ChangeForm().learnedSpells.GetLearnedSpells();
}

std::unique_ptr<const Appearance> MpActor::GetAppearance() const
{
  auto& changeForm = ChangeForm();
  if (changeForm.appearanceDump.size() > 0) {
    simdjson::dom::parser p;
    auto doc = p.parse(changeForm.appearanceDump).value();

    std::unique_ptr<const Appearance> res;
    res.reset(new Appearance(Appearance::FromJson(doc)));
    return res;
  }
  return nullptr;
}

const std::string& MpActor::GetAppearanceAsJson()
{
  return ChangeForm().appearanceDump;
}

namespace {
bool IsValidAnimEventName(const std::string& eventName)
{
  return std::all_of(eventName.begin(), eventName.end(),
                     [](char c) { return std::isalnum(c) || (c == '_'); });
}
}

std::string MpActor::GetLastAnimEventAsJson() const
{
  std::optional<AnimationData> anim = GetLastAnimEvent();

  if (!anim) {
    return "";
  }

  // Don't want bad anims to break JSON syntax
  if (!IsValidAnimEventName(anim->animEventName)) {
    return "";
  }

  std::string res = R"({"animEventName":)";
  res += '"' + anim->animEventName + '"';
  res += R"(,"numChanges":)";
  res += std::to_string(anim->numChanges);
  res += "}";
  return res;
}

const Equipment& MpActor::GetEquipment() const
{
  return ChangeForm().equipment;
}

uint32_t MpActor::GetRaceId() const
{
  const auto appearance = GetAppearance();

  if (appearance) {
    return appearance->raceId;
  }

  return EvaluateTemplate<espm::NPC_::UseTraits>(
    GetParent(), GetBaseId(), GetTemplateChain(),
    [](const auto& npcLookupResult, const auto& npcData) {
      return npcLookupResult.ToGlobalId(npcData.race);
    });
}

bool MpActor::IsWeaponDrawn() const
{
  return GetAnimationVariableBool("_skymp_isWeapDrawn");
}

espm::ObjectBounds MpActor::GetBounds() const
{
  return espm::GetData<espm::NPC_>(GetBaseId(), GetParent()).objectBounds;
}

const std::vector<FormDesc>& MpActor::GetTemplateChain() const
{
  return ChangeForm().templateChain;
}

bool MpActor::IsCreatedAsPlayer() const
{
  return GetFormId() >= 0xff000000 && GetBaseId() <= 0x7;
}

const ActorValues& MpActor::GetActorValues() const
{
  return ChangeForm().actorValues;
}

const ActiveMagicEffectsMap& MpActor::GetActiveMagicEffects() const
{
  return ChangeForm().activeMagicEffects;
}

int32_t MpActor::GetProfileId() const
{
  return ChangeForm().profileId;
}

float MpActor::GetHealthRespawnPercentage() const
{
  return ChangeForm().healthRespawnPercentage;
}

float MpActor::GetMagickaRespawnPercentage() const
{
  return ChangeForm().magickaRespawnPercentage;
}

float MpActor::GetStaminaRespawnPercentage() const
{
  return ChangeForm().staminaRespawnPercentage;
}

void MpActor::SendAndSetDeathState(bool isDead, bool shouldTeleport)
{
  spdlog::trace(
    "MpActor::SendAndSetDeathState {:x} - isDead: {}, shouldTeleport: {}",
    GetFormId(), isDead, shouldTeleport);

  if (isDead) {
    RecordDeathAt(std::chrono::steady_clock::now());
    // "The body's rest", ADR-067: an NPC's
    // corpse settles under its simulator from here, for the window
    if (IsFateRespawned()) {
      BeginBodySettle(static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count()));
    }
  }

  // a death tells the world where it died before any move below
  if (isDead) {
    if (auto worldState = GetParent(); worldState && worldState->onDying) {
      worldState->onDying(*this);
    }
  }

  auto position = GetSpawnPoint();
  // a respawn asks the world for its spot first: a prisoner serving its
  // term and killed in its jail's cell stands again there
  // (PartOne::JailRespawnPoint)
  if (!isDead) {
    if (auto worldState = GetParent();
        worldState && worldState->respawnPointOf) {
      if (auto spot = worldState->respawnPointOf(*this)) {
        position = *spot;
      }
    }
  }

  auto respawnMsg = GetDeathStateMsg(position, isDead, shouldTeleport);
  GetActorToSendTo().SendToUser(respawnMsg, true);

  // ADR-048's seam (the research note
  // on the death path): a game-file actor's death is the server's word
  // on every seat. The container above reaches the host alone; the other
  // games learned a death from the host's relayed sample, which a puppet
  // applied with no record behind it. Now the word itself goes to
  // every listening game, as the respawn's "false" already does
  // (RespawnEvent), and the client takes a puppet's death from it alone.
  // ADR-050 decision 3: a server-made NPC's copies hear it too.
  // A player's death goes the same way to every other listening game, where
  // its figure stands: the figure had died only by its player's relayed
  // movement samples, so a sample the server dropped left it alive. The
  // player's own game listens to itself and hears its death by the container
  // above alone (its own death is a knock, never a kill, DeathService).
  if (isDead) {
    const auto word = CreatePropertyMessage_(this, "isDead", "true");
    const bool player = IsCreatedAsPlayer();
    for (MpActor* listener : GetActorListeners()) {
      if (player && listener == this) {
        continue;
      }
      listener->GetActorToSendTo().SendToUser(word, true);
    }
  }

  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.isDead = isDead;
    changeForm.actorValues.healthPercentage =
      isDead ? 0.f : GetHealthRespawnPercentage();
    changeForm.actorValues.magickaPercentage =
      isDead ? 0.f : GetMagickaRespawnPercentage();
    changeForm.actorValues.staminaPercentage =
      isDead ? 0.f : GetStaminaRespawnPercentage();
  });

  if (shouldTeleport) {
    SetCellOrWorldObsolete(position.cellOrWorldDesc);
    SetPos(position.pos);
    SetAngle(position.rot);
  }

  // the cell host
  // table hears a player's death and respawn here (PartOne installs it)
  if (auto worldState = GetParent(); worldState && worldState->onDeathState) {
    worldState->onDeathState(*this, isDead);
  }
}

DeathStateContainerMessage MpActor::GetDeathStateMsg(
  const LocationalData& position, bool isDead, bool shouldTeleport)
{
  DeathStateContainerMessage res;
  res.tIsDead =
    PreparePropertyMessage_(this, "isDead", isDead ? "true" : "false");

  if (shouldTeleport) {
    res.tTeleport = TeleportMessage();
    res.tTeleport->idx = GetIdx();
    std::copy(&position.pos[0], &position.pos[0] + 3,
              std::begin(res.tTeleport->pos));
    std::copy(&position.rot[0], &position.rot[0] + 3,
              std::begin(res.tTeleport->rot));
    res.tTeleport->worldOrCell =
      position.cellOrWorldDesc.ToFormId(GetParent()->espmFiles);
  }

  if (!isDead) {
    constexpr float kAttributePercentageFull = 1.f;
    res.tChangeValues = ChangeValuesMessage();
    res.tChangeValues->idx = GetIdx();
    res.tChangeValues->data.health = kAttributePercentageFull;
    res.tChangeValues->data.magicka = kAttributePercentageFull;
    res.tChangeValues->data.stamina = kAttributePercentageFull;
  }

  return res;
}

void MpActor::EatItem(uint32_t baseId, espm::Type t)
{
  bool isIngredient = t == "INGR";
  bool isAlchemyItem = t == "ALCH";

  // a report of what the eat taught
  // must follow it
  if (isIngredient) {
    pImpl->lastEatenId = baseId;
    pImpl->lastEatenTimePoint = std::chrono::steady_clock::now();
  }

  EatItemEvent eatItemEvent(this, baseId, isIngredient, isAlchemyItem);
  eatItemEvent.Fire(GetParent());
}

bool MpActor::ReadBook(const uint32_t baseId)
{
  ReadBookEvent readBookEvent(this, baseId);
  readBookEvent.Fire(GetParent());
  return readBookEvent.SpellLearned();
}

std::optional<uint16_t> MpActor::GetFateLevel() const
{
  return ChangeForm().fateLevel;
}

uint32_t MpActor::GetFateBaseId() const
{
  auto worldState = GetParent();
  if (!worldState || !worldState->HasEspm()) {
    return GetBaseId();
  }
  const auto& chain = ChangeForm().templateChain;
  std::vector<uint32_t> ids(chain.size());
  std::transform(chain.begin(), chain.end(), ids.begin(),
                 [&](const FormDesc& desc) {
                   return desc.ToFormId(worldState->espmFiles);
                 });
  const uint32_t pick = LeveledListUtils::FirstLeveledPick(
    worldState->GetEspm().GetBrowser(), ids);
  return pick ? pick : GetBaseId();
}

bool MpActor::CanRollFate() const
{
  auto worldState = GetParent();
  if (!worldState || !worldState->HasEspm() || pImpl->fromSave || IsDead() ||
      ChangeForm().fateLevel.has_value()) {
    return false;
  }
  // ADR-050 decision 3: a server-made NPC, a placed base
  // under a 0xff id, is fated through the same roll as a game-file actor
  // (PapyrusObjectReference::PlaceAtMe rolls it before its create word);
  // only a player's actor (the player base) and a baseless one are refused
  return GetBaseId() > 0x7;
}

bool MpActor::RollFateIfUnrolled(uint16_t level)
{
  if (!CanRollFate()) {
    return false;
  }
  auto worldState = GetParent();
  // ADR-049 (the fix for run
  // 50's naked bandits): a record that predates the fate (no fateLevel; 1,181
  // in the canonical world, 330 with worn entries) and holds a worn item is
  // the NPC's roll: its fateLevel is set at the first loader's level and
  // nothing is rolled, so its recorded outfit stands (TES3MP's rule: the
  // server holds the last recorded state). A worn piece counts while the
  // inventory still holds it (FateOf's own rule). A record holding no worn
  // item is rolled beside what it holds, below, as before
  if (pImpl->recordApplied) {
    const Inventory inventory = GetInventory();
    size_t worn = 0;
    for (const auto& entry : GetEquipment().inv.entries) {
      if (entry.GetWorn() != Inventory::Worn::None && entry.baseId != 0 &&
          inventory.HasItem(entry.baseId)) {
        ++worn;
      }
    }
    if (worn > 0) {
      EditChangeForm(
        [&](MpChangeForm& changeForm) { changeForm.fateLevel = level; });
      spdlog::info("MpActor::RollFateIfUnrolled {:x} - npc-fate: its record "
                   "holds {} worn item(s) and no fate level; adopted as its "
                   "roll at level {}, nothing rolled (ADR-049)",
                   GetFormId(), worn, level);
      return true;
    }
  }
  // the level is this roll's alone: a roll can run inside the fate pass's
  // chunk load (a create word there, PartOne::EnsureFated), whose own level
  // stands again after it, a throw's unwinding included
  struct LoaderLevelRestore
  {
    std::optional<uint16_t>& slot;
    const std::optional<uint16_t> outer;
    ~LoaderLevelRestore() { slot = outer; }
  } restore{ worldState->fateLoaderLevel, worldState->fateLoaderLevel };
  worldState->fateLoaderLevel = level;
  // the inventory stays: Init rolled nothing for this actor (CanRollFate
  // held there too), so what it holds was put, and the roll lands beside
  // it (the reset here took a put with
  // the level-0 roll it replaced)
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.templateChain.clear();
    changeForm.baseContainerAdded = false;
  });
  EnsureTemplateChainEvaluated(worldState->GetEspm());
  EnsureBaseContainerAdded(worldState->GetEspm());
  EquipBestWeapon();
  return true;
}

void MpActor::EnsureTemplateChainEvaluated(espm::Loader& loader,
                                           ChangeFormGuard::Mode mode)
{
  auto worldState = GetParent();
  if (!worldState) {
    return;
  }

  // ADR-049 decision 1: the level of the
  // player whose arrival loads the actor, set around the fate pass's chunk
  // loads; none, the old rule's roll (0: every entry allowed)
  const std::optional<uint16_t> fateLevel = worldState->fateLoaderLevel;
  // a game-file placement rolls at its encounter zone's level for that
  // level, as the engine's GetCalcLevel (20205) does through the zone
  // (fn 18198; WorldState::RollLevelAt)
  const uint32_t kPcLevel = !fateLevel ? 0
    : GetFormId() < 0xff000000
    ? worldState->RollLevelAt(GetFormId(),
                              GetCellOrWorld().ToFormId(worldState->espmFiles),
                              GetPos(), *fateLevel)
    : *fateLevel;

  auto baseId = GetBaseId();
  if (baseId == 0x7 || baseId == 0) {
    return;
  }

  const auto& templateChain = ChangeForm().templateChain;

  if (!templateChain.empty()) {

    std::string errorTraits;
    std::string errorStats;
    std::string errorFactions;
    std::string errorSpelllist;
    std::string errorAIData;
    std::string errorAIPackages;
    std::string errorUnused;
    std::string errorBaseData;
    std::string errorInventory;
    std::string errorScript;
    std::string errorDefPackList;
    std::string errorAttackData;
    std::string errorKeywords;

    auto doNothing = [](const auto&, const auto&) { return 1; };

    EvaluateTemplateNoThrow<espm::NPC_::UseTraits>(
      worldState, baseId, templateChain, doNothing, &errorTraits);

    EvaluateTemplateNoThrow<espm::NPC_::UseStats>(
      worldState, baseId, templateChain, doNothing, &errorStats);

    EvaluateTemplateNoThrow<espm::NPC_::UseFactions>(
      worldState, baseId, templateChain, doNothing, &errorFactions);

    EvaluateTemplateNoThrow<espm::NPC_::UseSpelllist>(
      worldState, baseId, templateChain, doNothing, &errorSpelllist);

    EvaluateTemplateNoThrow<espm::NPC_::UseAIData>(
      worldState, baseId, templateChain, doNothing, &errorAIData);

    EvaluateTemplateNoThrow<espm::NPC_::UseAIPackages>(
      worldState, baseId, templateChain, doNothing, &errorAIPackages);

    EvaluateTemplateNoThrow<espm::NPC_::Unused>(
      worldState, baseId, templateChain, doNothing, &errorUnused);

    EvaluateTemplateNoThrow<espm::NPC_::UseBaseData>(
      worldState, baseId, templateChain, doNothing, &errorBaseData);

    EvaluateTemplateNoThrow<espm::NPC_::UseInventory>(
      worldState, baseId, templateChain, doNothing, &errorInventory);

    EvaluateTemplateNoThrow<espm::NPC_::UseScript>(
      worldState, baseId, templateChain, doNothing, &errorScript);

    EvaluateTemplateNoThrow<espm::NPC_::UseDefPackList>(
      worldState, baseId, templateChain, doNothing, &errorDefPackList);

    EvaluateTemplateNoThrow<espm::NPC_::UseAttackData>(
      worldState, baseId, templateChain, doNothing, &errorAttackData);

    EvaluateTemplateNoThrow<espm::NPC_::UseKeywords>(
      worldState, baseId, templateChain, doNothing, &errorKeywords);

    if (errorTraits.empty() && errorStats.empty() && errorFactions.empty() &&
        errorSpelllist.empty() && errorAIData.empty() &&
        errorAIPackages.empty() && errorUnused.empty() &&
        errorBaseData.empty() && errorInventory.empty() &&
        errorScript.empty() && errorDefPackList.empty() &&
        errorAttackData.empty() && errorKeywords.empty()) {
      return;
    }

    spdlog::info(
      "MpActor::EnsureTemplateChainEvaluate {:x} - One of EvaluateTemplate "
      "errored, forgetting previous template chain. Likely, an update on "
      "esp/esm side.",
      GetFormId());
  }

  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) {
      auto headNpc = loader.GetBrowser().LookupById(baseId);
      std::vector<uint32_t> res = LeveledListUtils::EvaluateTemplateChain(
        loader.GetBrowser(), headNpc, kPcLevel);
      std::vector<FormDesc> templateChain(res.size());
      std::transform(
        res.begin(), res.end(), templateChain.begin(), [&](uint32_t formId) {
          return FormDesc::FromFormId(formId, worldState->espmFiles);
        });
      changeForm.templateChain = std::move(templateChain);
      changeForm.fateLevel = fateLevel;
    },
    mode);
}

namespace {
// ADR-060, "whatever
// happens in single player": whether a body stands by a reanimation, a
// thrall's reanimate state on its record (RunningEffect's `reanimate` key,
// the server's own fact). Its death rolls no death item, as the engine's:
// Actor::KillImpl (Address Library 37896) reads the life state before it
// marks the actor dying and skips the death item's add (37198) when that
// state was kReanimate (4); a Resurrect (37321) or a respawn stands the
// actor alive with no such state, so its next death rolls again. Assumed
// (a static read, its Frida trace unrun)
bool StandsByReanimation(const MpChangeForm& changeForm)
{
  const auto& running = changeForm.runningEffects;
  return running &&
    std::any_of(running->begin(), running->end(),
                [](const RunningEffect& r) { return r.reanimate; });
}
}

void MpActor::AddDeathItem()
{
  auto map = EvaluateDeathItem();
  for (auto& p : map) {
    AddItem(p.first, p.second);
  }
}

std::vector<MpActor::StandingApplier> MpActor::StandingAppliers()
{
  std::vector<StandingApplier> out;
  const auto& record = ChangeForm();
  if (record.factions.has_value() && GetParent() && GetParent()->HasEspm()) {
    const auto recorded = *record.factions;
    const auto base = BaseFactions();
    for (const auto& faction : recorded) {
      const bool asBase =
        std::any_of(base.begin(), base.end(), [&](const Faction& b) {
          return b.formDesc == faction.formDesc && b.rank == faction.rank;
        });
      if (!asBase) {
        out.push_back({ "SetFactionRank", faction.formDesc,
                        static_cast<int32_t>(faction.rank) });
      }
    }
    for (const auto& faction : base) {
      const bool kept =
        std::any_of(recorded.begin(), recorded.end(), [&](const Faction& r) {
          return r.formDesc == faction.formDesc;
        });
      if (!kept) {
        out.push_back({ "RemoveFromFaction", faction.formDesc, std::nullopt });
      }
    }
  }
  if (record.crimeFaction.has_value()) {
    out.push_back({ "SetCrimeFaction", *record.crimeFaction, std::nullopt });
  }
  if (record.relationships.has_value()) {
    for (const auto& relationship : *record.relationships) {
      out.push_back({ "SetRelationshipRank", relationship.other,
                      static_cast<int32_t>(relationship.rank) });
    }
  }
  return out;
}

std::vector<Faction> MpActor::BaseFactions()
{
  return EvaluateTemplate<espm::NPC_::UseFactions>(
    GetParent(), GetBaseId(), GetTemplateChain(),
    [&](const auto& npcLookupResult, const auto& npcData) {
      std::vector<Faction> factions = std::vector<Faction>();
      for (auto npcFaction : npcData.factions) {
        Faction faction = Faction();
        faction.formDesc =
          FormDesc::FromFormId(npcLookupResult.ToGlobalId(npcFaction.formId),
                               GetParent()->espmFiles);
        faction.rank = npcFaction.rank;
        factions.push_back(faction);
      }
      return factions;
    });
}

void MpActor::LoadFactions()
{
  // ADR-068 rung 4 (the standing): a record that holds a list was
  // loaded from the base before and edited since (every edit loads first),
  // so the base's SNAM rows are read into a record that holds none; read
  // again, they would bring back every faction a script removed
  if (ChangeForm().factions.has_value()) {
    factionsLoaded = true;
    return;
  }
  std::vector<Faction> factions = EvaluateTemplate<espm::NPC_::UseFactions>(
    GetParent(), GetBaseId(), GetTemplateChain(),
    [&](const auto& npcLookupResult, const auto& npcData) {
      std::vector<Faction> factions = std::vector<Faction>();
      for (auto npcFaction : npcData.factions) {
        Faction faction = Faction();
        faction.formDesc =
          FormDesc::FromFormId(npcLookupResult.ToGlobalId(npcFaction.formId),
                               GetParent()->espmFiles);
        faction.rank = npcFaction.rank;
        factions.push_back(faction);
      }
      return factions;
    });
  for (Faction faction : factions) {
    AddToFaction(faction, false);
  }
  factionsLoaded = true;
}

std::map<uint32_t, uint32_t> MpActor::EvaluateDeathItem()
{
  auto worldState = GetParent();
  if (!worldState) {
    return {};
  }

  constexpr int kPlayerCharacterLevel = 1;

  auto& loader = worldState->GetEspm();

  auto base = loader.GetBrowser().LookupById(GetBaseId());
  if (!base.rec) {
    spdlog::error("EvaluateDeathItem {:x} - No base form", GetFormId());
    return {};
  }

  auto npc = espm::Convert<espm::NPC_>(base.rec);
  if (!npc) {
    spdlog::error(
      "EvaluateDeathItem {:x} - Expected base type to be NPC_, but got {}",
      GetFormId(), base.rec->GetType().ToString());
    return {};
  }

  uint32_t baseId = base.ToGlobalId(base.rec->GetId());
  auto& templateChain = ChangeForm().templateChain;

  uint32_t deathItemId = EvaluateTemplate<espm::NPC_::UseTraits>(
    worldState, baseId, templateChain,
    [](const auto& npcLookupResult, const auto& npcData) {
      return npcLookupResult.ToGlobalId(npcData.deathItem);
    });

  if (deathItemId == 0) {
    spdlog::info("EvaluateDeathItem {:x} - No death item found, skipping add",
                 GetFormId());
    return {};
  }

  espm::LookupResult deathItemLookupRes =
    loader.GetBrowser().LookupById(deathItemId);
  if (!deathItemLookupRes.rec) {
    spdlog::error("EvaluateDeathItem {:x} - Death item {:x} not found in espm",
                  GetFormId(), deathItemId);
    return {};
  }

  auto deathItemLvli = espm::Convert<espm::LVLI>(deathItemLookupRes.rec);
  if (!deathItemLvli) {
    spdlog::error("EvaluateDeathItem {:x} - Expected death item type to be "
                  "LVLI, but got {}",
                  GetFormId(), deathItemLookupRes.rec->GetType().ToString());
    return {};
  }

  const auto kCountMult = 1;
  auto map = LeveledListUtils::EvaluateListRecurse(
    loader.GetBrowser(), deathItemLookupRes, kCountMult,
    kPlayerCharacterLevel);
  return map;
}

void MpActor::ModifyActorValuePercentage(espm::ActorValue av,
                                         float percentageDelta)
{
  ActorValues currentActorValues = GetChangeForm().actorValues;
  switch (av) {
    case espm::ActorValue::Health:
      currentActorValues.healthPercentage =
        CropValue(currentActorValues.healthPercentage + percentageDelta);
      break;
    case espm::ActorValue::Stamina:
      currentActorValues.staminaPercentage =
        CropValue(currentActorValues.staminaPercentage + percentageDelta);
      break;
    case espm::ActorValue::Magicka:
      currentActorValues.magickaPercentage =
        CropValue(currentActorValues.magickaPercentage + percentageDelta);
      break;
    default:
      return;
  }

  static MpActor* const kNullAggressor = nullptr;

  NetSetPercentages(currentActorValues, kNullAggressor,
                    std::vector<espm::ActorValue>{ av });
}

void MpActor::BeforeDestroy()
{
  for (auto& sink : pImpl->destroyEventSinks) {
    sink->BeforeDestroy(*this);
  }

  MpObjectReference::BeforeDestroy();

  UnsubscribeFromAll();
}

void MpActor::Init(WorldState* worldState, uint32_t formId, bool hasChangeForm)
{
  pImpl->fromSave = hasChangeForm;
  MpObjectReference::Init(worldState, formId, hasChangeForm);

  if (worldState->HasEspm()) {
    auto& espm = worldState->GetEspm();
    EnsureTemplateChainEvaluated(espm);
    // an actor the fate pass will roll keeps
    // no roll of its own until then. Init's roll ran at level 0 and the
    // fate's re-roll reset the inventory to replace it, taking every item
    // put before the first loader arrived with it (the probe's 10 gold; a
    // script's gift). The engine's own shape: the base's rows resolve once,
    // at the first load, at the loader's level. So a fate-able actor waits
    // for RollFateIfUnrolled, which adds the roll beside what the inventory
    // holds; an actor from a save, a dead one or a player's keeps the old
    // rule here (a body's first open rolls it, EnsureBaseContainerAdded)
    if (!CanRollFate()) {
      EnsureBaseContainerAdded(espm); // template chain needed here

      // TODO: implement "gearedUpWeapons" flag
      EquipBestWeapon();
    }
  }
}

void MpActor::Kill(MpActor* killer, bool shouldTeleport)
{
  spdlog::trace("MpActor::Kill {:x} - killer is {:x}", GetFormId(),
                killer ? killer->GetFormId() : 0);
  // ADR-050 decision 2: one death, one word (the host's report and the
  // pending death's timeout may both ask)
  if (IsDead()) {
    spdlog::trace("MpActor::Kill {:x} - already dead, nothing", GetFormId());
    return;
  }
  // read before the death changes anything, as the engine's KillImpl reads
  // the life state before it marks the actor dying (StandsByReanimation)
  const bool reanimated = StandsByReanimation(ChangeForm());
  if (pImpl->pendingDeath) {
    pImpl->pendingDeath = false;
    if (auto worldState = GetParent()) {
      worldState->pendingDeaths.erase(GetFormId());
    }
  }
  pImpl->lastKillerId = killer ? killer->GetFormId() : 0u;

  auto& changeForm = ChangeForm();
  const float healthPercentageBeforeDeath =
    changeForm.actorValues.healthPercentage;
  const float magickaPercentageBeforeDeath =
    changeForm.actorValues.magickaPercentage;
  const float staminaPercentageBeforeDeath =
    changeForm.actorValues.staminaPercentage;

  // Keep in sync with MpActor::SetIsDead
  SendAndSetDeathState(true, shouldTeleport);

  DeathEvent deathEvent(this, killer, healthPercentageBeforeDeath,
                        magickaPercentageBeforeDeath,
                        staminaPercentageBeforeDeath);
  deathEvent.Fire(GetParent());

  // a thrall's death rolls no death item: its body keeps what it carried
  if (reanimated) {
    spdlog::info("[verb:npc-fate] {:x} dies from its reanimation: no death "
                 "item rolled, as the engine's kill from kReanimate (ADR-060, "
                 "assumed)",
                 GetFormId());
  } else {
    AddDeathItem();
  }
}

void MpActor::RespawnWithDelay(bool shouldTeleport)
{
  spdlog::trace("MpActor::RespawnWithDelay {:x} - isRespawning: {}",
                GetFormId(), pImpl->isRespawning);

  if (pImpl->isRespawning) {
    return;
  }
  // a dead-at-start placement
  // never stands again by a clock; the engine never raises its own either.
  // A reanimation stands it through the host's sample (Respawn(false)),
  // which is no respawn
  if (pImpl->placedDead) {
    spdlog::trace("MpActor::RespawnWithDelay {:x} - placed dead, no respawn",
                  GetFormId());
    return;
  }
  // a disabled
  // actor is out of the world by the server's own word (the gamemode's or
  // the lab's Disable), so its death schedules no return; an ice
  // wolf, disabled and then killed, stood
  // again enabled at 23:01:25. Its enable starts the clock (Enable below). A
  // player's actor is never taken out this way
  if (IsDisabled() && !IsCreatedAsPlayer()) {
    spdlog::info("[verb:npc-fate] {:x} died disabled: no respawn "
                 "scheduled; its enable starts the clock",
                 GetFormId());
    return;
  }
  // the deaths: a game-file actor's body keeps
  // to the engine's reset clock in game hours, never a wall delay; the
  // deadline lives on the record and PartOne's sweep ends it
  // a summon never respawns;
  // its end is its effect's own, its caster's engine reporting the dispel
  // (the end report, or the engine's Finish after its death), the server's
  // backstop behind it
  if (pImpl->isSummon) {
    spdlog::info("[verb:summon] {:x} died: no respawn scheduled, its "
                 "effect's end dispels it",
                 GetFormId());
    return;
  }
  if (IsFateRespawned()) {
    StampFateDeath();
    return;
  }
  pImpl->isRespawning = true;

  ++pImpl->respawnTimerIndex;
  auto respawnTimerIndex = pImpl->respawnTimerIndex;

  uint32_t formId = GetFormId();
  if (auto worldState = GetParent()) {
    float respawnTime = GetRespawnTime();
    auto time = Viet::TimeUtils::To<std::chrono::milliseconds>(respawnTime);
    worldState->SetTimer(time).Then([worldState, this, formId, shouldTeleport,
                                     respawnTimerIndex,
                                     respawnTime](Viet::Void) {
      if (worldState->LookupFormById(formId).get() == this) {
        bool isLatestRespawn = respawnTimerIndex == pImpl->respawnTimerIndex;
        if (isLatestRespawn) {
          // taken out of the world while the timer ran; its enable
          // schedules the return anew
          if (IsDisabled() && !IsCreatedAsPlayer()) {
            spdlog::info("[verb:npc-fate] {:x} disabled before its respawn: "
                         "the respawn is dropped",
                         GetFormId());
            pImpl->isRespawning = false;
            return;
          }
          spdlog::info("MpActor::RespawnWithDelay {:x} - finally, respawn "
                       "after {} seconds",
                       GetFormId(), respawnTime);
          RebuildAndRespawn(shouldTeleport, false);
        }
      }
    });
  }
}

void MpActor::Respawn(bool shouldTeleport)
{
  if (IsDead() == false) {
    return;
  }
  pImpl->isRespawning = false;

  // the deaths: every respawn passes here,
  // its cell's reset's, the console's Resurrect, the lab's respawn-ref; the
  // body's stamp ends with it, so the next death counts from its own day
  // every stand-up ends the death the host's dead-sample stamp belonged to,
  // and the pending start that
  // anchored its window: a stale start from this life would anchor the next
  // death's window far too early and admit the stamps it means to refuse
  pImpl->deadStamped = false;
  pImpl->pendingDeathSinceMs = 0;
  // "The body's rest", ADR-067: a body that
  // stands again is no body; its rest ends with the death
  ClearBodyRest();
  // a death that bypassed Kill (SetIsDead during a pending death) left the
  // pending phase armed, and BeginPendingDeath would refuse the next one for
  // good
  if (pImpl->pendingDeath) {
    pImpl->pendingDeath = false;
    if (auto worldState = GetParent()) {
      worldState->pendingDeaths.erase(GetFormId());
    }
  }
  if (ChangeForm().fateDiedAt.has_value()) {
    EditChangeForm(
      [&](MpChangeForm& changeForm) { changeForm.fateDiedAt.reset(); },
      Mode::NoRequestSave);
  }
  RespawnEvent respawnEvent(this, shouldTeleport);
  respawnEvent.Fire(GetParent());
}

void MpActor::RebuildAndRespawn(bool shouldTeleport, bool rebuildAlways)
{
  auto worldState = GetParent();
  if (!worldState) {
    return;
  }
  // This is implemented here, not in MpActor::Respawn because we don't
  // want inventory to be re-added in case of artificial resurrect from
  // the gamemode

  // This will do nothing if death item resolved to no items
  auto deathItem = EvaluateDeathItem();
  if (deathItem.empty() && !rebuildAlways) {
    spdlog::info("MpActor::RespawnWithDelay {:x} - death item "
                 "resolved to no items, keeping inventory",
                 GetFormId());
  } else {
    spdlog::info("MpActor::RespawnWithDelay {:x} - death item "
                 "resolved to {} items, re-adding base inventory",
                 GetFormId(), deathItem.size());

    if (!worldState->HasEspm()) {
      spdlog::error("MpActor::RespawnWithDelay {:x} - no espm attached",
                    GetFormId());
    } else {
      Inventory inventory = GetInventory();
      Inventory inventoryToKeep;
      for (auto& entry : inventory.entries) {
        if (worldState->HasKeyword(entry.baseId, "SweetCantDrop")) {
          inventoryToKeep.entries.push_back(entry);
        }
      }
      // ADR-049 decision 2: the
      // respawn re-rolls the chain and the outfit at the record's
      // level, as the engine re-rolls at a cell reset, and the fate
      // is sent again
      const auto fateLevel = ChangeForm().fateLevel;
      EditChangeForm(
        [&](MpChangeForm& changeForm) {
          changeForm.inv = inventoryToKeep;
          changeForm.baseContainerAdded = false;
          if (fateLevel.has_value()) {
            changeForm.templateChain.clear();
          }
        },
        Mode::NoRequestSave);
      if (fateLevel.has_value()) {
        worldState->fateLoaderLevel = fateLevel;
        EnsureTemplateChainEvaluated(worldState->GetEspm(),
                                     Mode::NoRequestSave);
      }
      EnsureBaseContainerAdded(worldState->GetEspm());
      worldState->fateLoaderLevel.reset();
      if (fateLevel.has_value() && worldState->onActorFate) {
        worldState->onActorFate(*this);
      }
      spdlog::info("MpActor::RespawnWithDelay {:x} - {} inventory "
                   "entries with keyword kept",
                   GetFormId(), inventoryToKeep.entries.size());
    }
  }

  Respawn(shouldTeleport);
}

bool MpActor::IsSummon() const
{
  return pImpl->isSummon;
}

void MpActor::SetSummon()
{
  pImpl->isSummon = true;
}

bool MpActor::IsFateRespawned() const
{
  // every actor that is not a player's: a game-file actor (its id under
  // 0xff000000) and a server-made actor with an NPC base alike. Without it,
  // two server-made bandits in Bleak Falls Temple (base
  // EncBandit01Melee2HBerserkNordM, profileId -1, the lab's placement)
  // died to headshots and stood again 25 s later by the players' rule,
  // while the game-file bandit beside them lay for the reset hours
  return !IsCreatedAsPlayer();
}

void MpActor::StampFateDeath()
{
  auto worldState = GetParent();
  if (!worldState) {
    return;
  }
  // the death stamps the day once; a dead body loaded from the record (a
  // restart, MpActor::ApplyChangeForm's "respawning dead actor") passes here
  // again with the day already held, and says so: the load's line is its
  // own, the death's line counts deaths alone
  const bool loaded = ChangeForm().fateDiedAt.has_value();
  if (!loaded) {
    const float day =
      worldState->gameTime ? worldState->gameTime().daysPassed : 0.f;
    EditChangeForm(
      [&](MpChangeForm& changeForm) { changeForm.fateDiedAt = day; });
  }
  const float diedAt = *ChangeForm().fateDiedAt;
  bool unique = false;
  if (worldState->HasEspm() && GetBaseType() == "NPC_") {
    unique = espm::GetData<espm::NPC_>(GetBaseId(), worldState).isUnique;
  }
  if (unique) {
    if (loaded) {
      spdlog::info("[verb:npc-fate] {:x} lies dead since day {:.4f} (loaded "
                   "from the record): a unique base, the body stays (the "
                   "engine's rule)",
                   GetFormId(), diedAt);
    } else {
      spdlog::info("[verb:npc-fate] {:x} died at day {:.4f}: a unique base, "
                   "the body stays (the engine's rule)",
                   GetFormId(), diedAt);
    }
    return;
  }
  if (loaded) {
    spdlog::info("[verb:npc-fate] {:x} lies dead since day {:.4f} (loaded "
                 "from the record); the body lies until its cell's reset",
                 GetFormId(), diedAt);
  } else {
    spdlog::info("[verb:npc-fate] {:x} died at day {:.4f}; the body lies "
                 "until its cell's reset",
                 GetFormId(), diedAt);
  }
}

void MpActor::RespawnFated()
{
  if (!IsDead()) {
    return;
  }
  // the server's own stand-up ends the death; the host's dead-sample stamp
  // belongs to that death, not the next one; the pending start that anchored
  // the window ends with it
  pImpl->deadStamped = false;
  pImpl->pendingDeathSinceMs = 0;
  if (pImpl->pendingDeath) {
    pImpl->pendingDeath = false;
    if (auto worldState = GetParent()) {
      worldState->pendingDeaths.erase(GetFormId());
    }
  }
  // "canon-4's merge review": the
  // held change-form record describes the body this stand-up ends; served
  // to a later arrival it would lay a corpse over the living copy (the
  // apply's dead premise refuses it, but the record is stale either way)
  const bool hadRecord = ChangeForm().changeFormRecord.has_value();
  if (hadRecord) {
    SetChangeFormRecord(std::nullopt);
  }
  spdlog::info("[verb:npc-fate] {:x} stands again at its placement, rolled "
               "anew{}",
               GetFormId(), hadRecord ? "; the body's record dropped" : "");
  RebuildAndRespawn(true, true);
}

void MpActor::RecordDeathAt(std::chrono::steady_clock::time_point at)
{
  pImpl->diedAt = at;
}

std::optional<std::chrono::milliseconds> MpActor::DiedAgo(
  std::chrono::steady_clock::time_point now) const
{
  if (pImpl->diedAt == std::chrono::steady_clock::time_point()) {
    return std::nullopt;
  }
  return std::chrono::duration_cast<std::chrono::milliseconds>(now -
                                                               pImpl->diedAt);
}

void MpActor::NoteReanimateAccepted(std::chrono::steady_clock::time_point at,
                                    uint32_t spell, uint32_t caster)
{
  pImpl->reanimateAcceptedAt = at;
  pImpl->reanimateSpell = spell;
  pImpl->reanimateCaster = caster;
  // the held change-form record describes the corpse this raise ends, as a
  // stand-up's does: served to a later arrival or at a cell's load it would
  // lay a corpse over the raised body, and a watching game whose lay is
  // refused takes each serve as a fresh try
  if (ChangeForm().changeFormRecord.has_value()) {
    SetChangeFormRecord(std::nullopt);
    spdlog::info("[verb:npc-fate] {:x} raised: the body's record dropped",
                 GetFormId());
  }
}

uint32_t MpActor::ReanimateAcceptedSpell() const
{
  return pImpl->reanimateSpell;
}

void MpActor::NoteAshOn(const MpActor& game,
                        std::chrono::steady_clock::time_point killedAt)
{
  if (pImpl->ashKilledAt != killedAt) {
    pImpl->ashKilledAt = killedAt;
    pImpl->ashGames.clear();
  }
  const std::pair<uint32_t, uint32_t> key{ game.GetFormId(),
                                           game.LoginGeneration() };
  auto& games = pImpl->ashGames;
  if (std::find(games.begin(), games.end(), key) == games.end()) {
    games.push_back(key);
  }
}

bool MpActor::IsAshOn(const MpActor& game,
                      std::chrono::steady_clock::time_point now) const
{
  if (!IsDead() ||
      pImpl->ashKilledAt == std::chrono::steady_clock::time_point()) {
    return false;
  }
  // the death the ash followed, read as KillThrall's later moments read it:
  // a body raised again, or dead anew, holds no ash of that death
  const auto died = DiedAgo(now);
  if (!died ||
      *died < std::chrono::duration_cast<std::chrono::milliseconds>(
                now - pImpl->ashKilledAt)) {
    return false;
  }
  const std::pair<uint32_t, uint32_t> key{ game.GetFormId(),
                                           game.LoginGeneration() };
  const auto& games = pImpl->ashGames;
  return std::find(games.begin(), games.end(), key) != games.end();
}

uint32_t MpActor::ReanimateAcceptedCaster() const
{
  return pImpl->reanimateCaster;
}

void MpActor::NoteDoorArrival(const DoorArrival& arrival)
{
  pImpl->doorArrival = arrival;
}

std::optional<MpActor::DoorArrival> MpActor::GetDoorArrival() const
{
  return pImpl->doorArrival;
}

std::optional<std::chrono::milliseconds> MpActor::ReanimateAcceptedAgo(
  std::chrono::steady_clock::time_point now) const
{
  if (pImpl->reanimateAcceptedAt == std::chrono::steady_clock::time_point()) {
    return std::nullopt;
  }
  return std::chrono::duration_cast<std::chrono::milliseconds>(
    now - pImpl->reanimateAcceptedAt);
}

void MpActor::NoteHostSampledDead(uint32_t hostId, uint32_t hostLogin,
                                  std::chrono::steady_clock::time_point at)
{
  pImpl->deadStamped = true;
  pImpl->deadStampHost = hostId;
  pImpl->deadStampLogin = hostLogin;
  pImpl->deadStampAt = at;
}

std::optional<std::string> MpActor::DeadStampGap(
  uint32_t hostId, uint32_t hostLogin,
  std::chrono::steady_clock::time_point now) const
{
  if (!pImpl->deadStamped) {
    return std::string("no dead sample from any host yet");
  }
  if (pImpl->deadStampHost != hostId) {
    return fmt::format("the dead sample is another host's ({:x})",
                       pImpl->deadStampHost);
  }
  if (pImpl->deadStampLogin != hostLogin) {
    return std::string("the dead sample is this host's earlier login");
  }
  // a stamp counts only as the DEATH's: taken no more than kPendingDeathMs
  // before the recorded death (a bleedout's zero long before a later death
  // is not that death's witness); a body dead since before this process has
  // no recorded death, and any stamp of the witness counts
  const auto diedAgo = DiedAgo(now);
  if (!diedAgo) {
    return std::nullopt;
  }
  // the window's anchor is the earlier of the recorded death and the pending
  // death's start: the host's engine dies at the DamageCause sent beside
  // BeginPendingDeath and its flip lands within half a second of it, while
  // TickDeaths records the death 3 to 4 s later
  auto anchor = now - *diedAgo;
  if (pImpl->pendingDeathSinceMs != 0) {
    const auto pendingAt = std::chrono::steady_clock::time_point(
      std::chrono::milliseconds(pImpl->pendingDeathSinceMs));
    if (pendingAt < anchor) {
      anchor = pendingAt;
    }
  }
  if (pImpl->deadStampAt + std::chrono::milliseconds(kPendingDeathMs) <
      anchor) {
    const auto early = std::chrono::duration_cast<std::chrono::milliseconds>(
      anchor - pImpl->deadStampAt);
    return fmt::format("the dead sample is {} ms before the death (its "
                       "pending start where there was one), past its {} ms "
                       "window",
                       early.count(), kPendingDeathMs);
  }
  return std::nullopt;
}

void MpActor::ClearHostSampledDead()
{
  pImpl->deadStamped = false;
}

void MpActor::SetLoginGeneration(uint32_t serial)
{
  pImpl->loginGeneration = serial;
}

uint32_t MpActor::LoginGeneration() const
{
  return pImpl->loginGeneration;
}

void MpActor::NoteHostStoodUp(std::chrono::steady_clock::time_point at)
{
  pImpl->hostStoodUpAt = at;
}

std::optional<std::chrono::milliseconds> MpActor::HostStoodUpAgo(
  std::chrono::steady_clock::time_point now) const
{
  if (pImpl->hostStoodUpAt == std::chrono::steady_clock::time_point()) {
    return std::nullopt;
  }
  return std::chrono::duration_cast<std::chrono::milliseconds>(
    now - pImpl->hostStoodUpAt);
}

// The body's rest (ADR-067 decision 4)

namespace {
// the body's live row's owner (awake or held), else 0: nobody's row, the
// cell's host by default (physics rung 5a; PartOne::PropLiveOwner)
uint32_t BodyLiveOwner(const WorldState* worldState, uint32_t refr)
{
  return worldState && worldState->propLiveOwnerOf
    ? worldState->propLiveOwnerOf(refr)
    : 0u;
}
}

void MpActor::BeginBodySettle(uint64_t nowMs)
{
  pImpl->bodyDiedAtMs = nowMs;
  pImpl->bodyAtRest = false;
  pImpl->bodyRestAtMs = 0;
  pImpl->bodySamples = 0;
  pImpl->bodyDwellSinceMs = 0;
  auto worldState = GetParent();
  if (!worldState) {
    return;
  }
  worldState->settlingBodies.insert(GetFormId());
  // physics rung 5a (ADR-071 decision 5): the body is a row of the prop
  // table, the death's simulator's. Asked here, ahead of onDeathState, so
  // the simulator is the one that played the death, before any release a
  // death's hook makes
  if (worldState->bodyWord) {
    MpActor* simulator = HostedBy();
    const uint32_t simulatorId = simulator ? simulator->GetFormId() : 0u;
    const uint32_t epoch = worldState->bodyWord(
      *this, WorldState::BodyWord::Died, simulatorId, nowMs);
    spdlog::info("[verb:npc-fate] body {:x}: its row at epoch {}, {:x}'s "
                 "(the death's simulator {:x}; 0 is nobody's, the cell's "
                 "host by default)",
                 GetFormId(), epoch, BodyLiveOwner(worldState, GetFormId()),
                 simulatorId);
  }
}

bool MpActor::HasBodySettle() const
{
  return pImpl->bodyDiedAtMs != 0;
}

bool MpActor::IsBodySettling() const
{
  return IsDead() && pImpl->bodyDiedAtMs != 0 && !pImpl->bodyAtRest;
}

bool MpActor::IsBodyAtRest() const
{
  return pImpl->bodyAtRest;
}

uint64_t MpActor::BodyRestAtMs() const
{
  return pImpl->bodyRestAtMs;
}

uint64_t MpActor::BodyDiedAtMs() const
{
  return pImpl->bodyDiedAtMs;
}

uint32_t MpActor::BodySampleCount() const
{
  return pImpl->bodySamples;
}

namespace {
// the wire's angles are degrees (the client's getAngleX/Y/Z); a turn's
// wrap counts as no turn
bool BodyAnglesAgree(const NiPoint3& a, const NiPoint3& b, float degrees)
{
  const float d[3] = { a.x - b.x, a.y - b.y, a.z - b.z };
  for (const float delta : d) {
    if (std::fabs(std::remainder(delta, 360.f)) > degrees) {
      return false;
    }
  }
  return true;
}
}

namespace {
// within the rest bounds of the dwell's anchor
bool BodyWithinDwell(const NiPoint3& pos, const NiPoint3& rot,
                     const NiPoint3& anchorPos, const NiPoint3& anchorRot)
{
  return (pos - anchorPos).Length() <= MpActor::kBodyRestUnits &&
    BodyAnglesAgree(rot, anchorRot, MpActor::kBodyRestDegrees);
}
}

bool MpActor::BodySampleRests(const NiPoint3& pos, const NiPoint3& rot,
                              uint64_t nowMs) const
{
  if (!IsBodySettling() || pImpl->bodySamples == 0) {
    return false;
  }
  return BodyWithinDwell(pos, rot, pImpl->bodyDwellPos, pImpl->bodyDwellRot) &&
    nowMs >= pImpl->bodyDwellSinceMs + kBodyRestDwellMs &&
    nowMs >= pImpl->bodyDiedAtMs + kBodyRestMinMs;
}

bool MpActor::NoteBodySample(const NiPoint3& pos, const NiPoint3& rot,
                             uint64_t nowMs, uint32_t sender)
{
  if (!IsBodySettling()) {
    return false;
  }
  const bool rests = BodySampleRests(pos, rot, nowMs);
  const bool first = pImpl->bodySamples == 0;
  ++pImpl->bodySamples;
  // the dwell starts again at a sample past its anchor's bounds (the first
  // sample is the first anchor)
  if (first ||
      !BodyWithinDwell(pos, rot, pImpl->bodyDwellPos, pImpl->bodyDwellRot)) {
    pImpl->bodyDwellPos = pos;
    pImpl->bodyDwellRot = rot;
    pImpl->bodyDwellSinceMs = nowMs;
  }
  if (first) {
    // the sample's sender, the body's owner by construction (the live
    // row's, else the cell's host's), never a bare 0 for a host-owned body
    spdlog::info("[verb:npc-fate] body {:x} settling under {:x}: ({:.0f}, "
                 "{:.0f}, {:.0f})",
                 GetFormId(), sender, pos.x, pos.y, pos.z);
    return false;
  }
  if (!rests) {
    return false;
  }
  // the dwell is the core's judgment of its owner's samples, the body's
  // asleep sample: the row returns to the host, as a prop's does at its
  // owner's own asleep sample (physics rung 5a)
  SettleBody(nowMs, "still for the dwell", true);
  return true;
}

bool MpActor::SettleBodyIfDue(uint64_t nowMs)
{
  if (!IsBodySettling()) {
    return false;
  }
  auto worldState = GetParent();
  const uint64_t settleMs = worldState ? worldState->bodySettleMs : 15000u;
  if (nowMs < pImpl->bodyDiedAtMs + settleMs) {
    return false;
  }
  // a clock ends the settle, never the row (wire-rules props: no timer
  // hands a body back): its owner keeps it until its departure, its unload
  // or the stand-up, and E_BODY_AT_REST refuses its samples meanwhile
  SettleBody(nowMs, "the settle window ended", false);
  return true;
}

void MpActor::SettleBody(uint64_t nowMs, const char* why, bool returnsRow)
{
  pImpl->bodyAtRest = true;
  pImpl->bodyRestAtMs = nowMs;
  auto worldState = GetParent();
  if (worldState) {
    worldState->settlingBodies.erase(GetFormId());
  }
  // the rest pose is the record's final sample: saved at once, as a prop's
  // is at sleep (ADR-058), not at the movement path's 30 s
  FlushUnsavedEdit();
  const uint32_t owner = BodyLiveOwner(worldState, GetFormId());
  uint32_t returnedAt = 0;
  if (returnsRow && worldState && worldState->bodyWord) {
    returnedAt =
      worldState->bodyWord(*this, WorldState::BodyWord::Rested, 0, nowMs);
  }
  const auto& at = GetPos();
  spdlog::info(
    "[verb:npc-fate] body {:x} at rest at ({:.0f}, {:.0f}, {:.0f}) "
    "after {} ms, {} samples; {} (owner {:x}{})",
    GetFormId(), at.x, at.y, at.z,
    nowMs >= pImpl->bodyDiedAtMs ? nowMs - pImpl->bodyDiedAtMs : 0u,
    pImpl->bodySamples, why, owner,
    returnedAt != 0
      ? fmt::format("; the row the host's again at epoch {}", returnedAt)
      : std::string());
}

void MpActor::ClearBodyRest()
{
  const bool settled = pImpl->bodyDiedAtMs != 0 || pImpl->bodyAtRest;
  if (settled) {
    pImpl->bodyDiedAtMs = 0;
    pImpl->bodyAtRest = false;
    pImpl->bodyRestAtMs = 0;
    pImpl->bodySamples = 0;
    pImpl->bodyDwellSinceMs = 0;
  }
  if (auto worldState = GetParent()) {
    if (settled) {
      worldState->settlingBodies.erase(GetFormId());
    }
    // physics rung 5a: a body that stands again is no body; its row goes
    // and the epoch rises, so a word or a sample under the dead tenure is
    // stale and the next death starts above it. Said whether or not this
    // process saw the death (a corpse dead before it has no settle record
    // and may carry a drag's row, which the live-body kind's one-writer rule
    // would hold against the standing actor's host); with no row it ends
    // nothing
    if (worldState->bodyWord) {
      worldState->bodyWord(*this, WorldState::BodyWord::Ended, 0, 0);
    }
  }
}

void MpActor::NoteHitBy(uint32_t aggressorId,
                        std::chrono::steady_clock::time_point now)
{
  constexpr size_t kHitsKept = 8;
  auto& hits = pImpl->hitsTaken;
  hits.erase(
    std::remove_if(hits.begin(), hits.end(),
                   [&](const auto& hit) { return hit.first == aggressorId; }),
    hits.end());
  hits.emplace_back(aggressorId, now);
  if (hits.size() > kHitsKept) {
    hits.erase(hits.begin());
  }
}

std::optional<std::chrono::milliseconds> MpActor::HitByAgo(
  uint32_t aggressorId, std::chrono::steady_clock::time_point now) const
{
  std::optional<std::chrono::milliseconds> ago;
  for (const auto& [by, at] : pImpl->hitsTaken) {
    if (aggressorId != 0 && by != aggressorId) {
      continue;
    }
    const auto since =
      std::chrono::duration_cast<std::chrono::milliseconds>(now - at);
    if (!ago || since < *ago) {
      ago = since;
    }
  }
  return ago;
}

void MpActor::NotePosition(const NiPoint3& pos,
                           std::chrono::steady_clock::time_point now)
{
  auto& positions = pImpl->positions;
  positions.emplace_back(now, pos);
  while (positions.size() > kPositionsKept) {
    positions.pop_front();
  }
}

NiPoint3 MpActor::PositionAt(std::chrono::steady_clock::time_point at,
                             float topSpeed) const
{
  const auto& positions = pImpl->positions;
  if (positions.empty()) {
    return GetPos();
  }
  if (at <= positions.front().first) {
    return positions.front().second;
  }
  if (at >= positions.back().first) {
    return positions.back().second;
  }
  for (size_t i = 1; i < positions.size(); ++i) {
    const auto& [t1, p1] = positions[i];
    if (at > t1) {
      continue;
    }
    const auto& [t0, p0] = positions[i - 1];
    const auto span = std::chrono::duration<float>(t1 - t0).count();
    if (span <= 0.f) {
      return p1;
    }
    const float reach =
      topSpeed * (span + std::chrono::duration<float>(kJumpSlack).count());
    if ((p1 - p0).Length() > reach) {
      return at < t1 ? p0 : p1;
    }
    const float k = std::chrono::duration<float>(at - t0).count() / span;
    return p0 + (p1 - p0) * k;
  }
  return positions.back().second;
}

float MpActor::TravelBetween(std::chrono::steady_clock::time_point from,
                             std::chrono::steady_clock::time_point to,
                             float topSpeed) const
{
  const float most =
    topSpeed * std::max(0.f, std::chrono::duration<float>(to - from).count());
  return std::min(
    (PositionAt(to, topSpeed) - PositionAt(from, topSpeed)).Length(), most);
}

float MpActor::TravelSinceRecord(std::chrono::steady_clock::time_point now,
                                 std::chrono::milliseconds span,
                                 float topSpeed) const
{
  const auto& positions = pImpl->positions;
  if (positions.size() < 2) {
    return 0.f;
  }
  const auto& [t1, p1] = positions.back();
  const auto& [t0, p0] = positions[positions.size() - 2];
  const float gap = std::chrono::duration<float>(t1 - t0).count();
  if (gap <= 0.f) {
    return 0.f;
  }
  const float speed = std::min((p1 - p0).Length() / gap, topSpeed);
  const auto age = std::min<std::chrono::steady_clock::duration>(
    std::max<std::chrono::steady_clock::duration>(now - t1, {}), span);
  return speed * std::chrono::duration<float>(age).count();
}

std::optional<std::chrono::steady_clock::time_point> MpActor::LastPositionAt()
  const
{
  if (pImpl->positions.empty()) {
    return std::nullopt;
  }
  return pImpl->positions.back().first;
}

std::optional<uint32_t> MpActor::LastHitBy(
  std::chrono::steady_clock::time_point now,
  std::chrono::milliseconds window) const
{
  std::optional<uint32_t> by;
  std::optional<std::chrono::milliseconds> ago;
  for (const auto& [aggressor, at] : pImpl->hitsTaken) {
    const auto since =
      std::chrono::duration_cast<std::chrono::milliseconds>(now - at);
    if (since > window) {
      continue;
    }
    if (!ago || since < *ago) {
      ago = since;
      by = aggressor;
    }
  }
  return by;
}

std::optional<uint32_t> MpActor::LastKillerId() const
{
  return pImpl->lastKillerId;
}

void MpActor::SetLastAction(const UpdateActionMessage& action)
{
  pImpl->lastAction = action;
}

std::optional<UpdateActionMessage> MpActor::GetLastAction() const
{
  return pImpl->lastAction;
}

void MpActor::RecordHeight(float z, std::chrono::steady_clock::time_point now)
{
  auto& heights = pImpl->heights;
  heights.emplace_back(now, z);
  while (!heights.empty() && now - heights.front().first > kHeightWindow) {
    heights.pop_front();
  }
}

std::optional<float> MpActor::DropTo(
  float z, std::chrono::steady_clock::time_point now) const
{
  std::optional<float> top;
  for (const auto& [at, height] : pImpl->heights) {
    if (now - at > kHeightWindow) {
      continue;
    }
    if (!top || height > *top) {
      top = height;
    }
  }
  if (!top) {
    return std::nullopt;
  }
  return *top - z;
}

bool MpActor::MayDie(MpActor* aggressor)
{
  if (!IsFateRespawned()) {
    return true;
  }
  auto worldState = GetParent();
  if (!worldState || !worldState->HasEspm() || GetBaseType() != "NPC_") {
    return true;
  }
  const auto npc = espm::GetData<espm::NPC_>(GetBaseId(), worldState);
  if (npc.isEssential) {
    return false;
  }
  if (npc.isProtected) {
    return aggressor && aggressor->IsCreatedAsPlayer();
  }
  return true;
}

void MpActor::Teleport(const LocationalData& position)
{
  TeleportMessage msg;
  msg.idx = GetIdx();
  std::copy(&position.pos[0], &position.pos[0] + 3, std::begin(msg.pos));
  std::copy(&position.rot[0], &position.rot[0] + 3, std::begin(msg.rot));
  msg.worldOrCell = position.cellOrWorldDesc.ToFormId(GetParent()->espmFiles);
  GetActorToSendTo().SendToUser(msg, true);

  SetCellOrWorldObsolete(position.cellOrWorldDesc);
  SetPos(position.pos);
  SetAngle(position.rot);

  // the movement reports its game sent before this arrive after it; the
  // next one tells the movement rule to wait for the arrival
  // (ActionListener::OnUpdateMovement)
  SetTeleportFlag(true);
}

void MpActor::SetSpawnPoint(const LocationalData& position)
{
  EditChangeForm(
    [&](MpChangeForm& changeForm) { changeForm.spawnPoint = position; });
}

LocationalData MpActor::GetSpawnPoint() const
{
  auto formId = GetFormId();

  if (!IsCreatedAsPlayer()) {
    if (formId < 0xff000000) {
      return GetEditorLocationalData();
    }
  }
  return ChangeForm().spawnPoint;
}

LocationalData MpActor::GetEditorLocationalData() const
{
  auto formId = GetFormId();
  auto worldState = GetParent();

  if (!worldState || !worldState->HasEspm()) {
    throw std::runtime_error("MpActor::GetEditorLocation can only be used "
                             "with actors attached to a valid world state");
  }

  auto data = espm::GetData<espm::ACHR>(formId, worldState);
  auto lookupRes = worldState->GetEspm().GetBrowser().LookupById(formId);

  // TODO: Angles are probably messed up here (radians/degrees)

  NiPoint3 pos;
  NiPoint3 rot;
  uint32_t worldOrCell = 0x0000003c;

  if (!lookupRes.rec) {
    spdlog::error("MpActor::GetEditorLocationalData {:x} - lookupRes.rec was "
                  "nullptr, using current location as spawn point",
                  formId);

    pos = this->GetPos();
    rot = this->GetAngle();
    worldOrCell = this->GetCellOrWorld().ToFormId(worldState->espmFiles);
  } else if (!data.loc) {
    spdlog::error("MpActor::GetEditorLocationalData {:x} - data.loc was "
                  "nullptr, using current location as spawn point",
                  formId);

    pos = this->GetPos();
    rot = this->GetAngle();
    worldOrCell = this->GetCellOrWorld().ToFormId(worldState->espmFiles);
  } else {
    pos = LocationalDataUtils::GetPos(data.loc);
    rot = LocationalDataUtils::GetRot(data.loc);
    worldOrCell = LocationalDataUtils::GetWorldOrCell(
      worldState->GetEspm().GetBrowser(), lookupRes);
  }

  return LocationalData{
    pos, rot, FormDesc::FromFormId(worldOrCell, worldState->espmFiles)
  };
}

const float MpActor::GetRespawnTime() const
{
  return ChangeForm().spawnDelay;
}

void MpActor::SetRespawnTime(float time)
{
  EditChangeForm(
    [&](MpChangeForm& changeForm) { changeForm.spawnDelay = time; });
}

void MpActor::SetIsDead(bool isDead)
{
  spdlog::trace("MpActor::SetIsDead {:x} - isDead: {}", GetFormId(), isDead);

  constexpr bool kShouldTeleport = false;

  if (isDead) {
    if (IsDead() == false) {
      // as Kill reads it, before the death changes anything
      const bool reanimated = StandsByReanimation(ChangeForm());
      auto& changeForm = ChangeForm();
      const float healthPercentageBeforeDeath =
        changeForm.actorValues.healthPercentage;
      const float magickaPercentageBeforeDeath =
        changeForm.actorValues.magickaPercentage;
      const float staminaPercentageBeforeDeath =
        changeForm.actorValues.staminaPercentage;

      // Keep in sync with MpActor::Kill
      SendAndSetDeathState(isDead, kShouldTeleport);

      DeathEvent deathEvent(this, nullptr, healthPercentageBeforeDeath,
                            magickaPercentageBeforeDeath,
                            staminaPercentageBeforeDeath);
      deathEvent.Fire(GetParent());

      if (!reanimated) {
        AddDeathItem();
      }

      spdlog::trace("MpActor::SetIsDead {:x} - actor is now dead",
                    GetFormId());
    } else {
      spdlog::trace("MpActor::SetIsDead {:x} - actor is already dead",
                    GetFormId());
    }
  } else {
    // same as SendAndSetDeathState but resets isRespawning flag
    Respawn(kShouldTeleport);
    spdlog::trace("MpActor::SetIsDead {:x} - actor is now alive", GetFormId());
  }
}

void MpActor::RestoreActorValue(espm::ActorValue av, float value)
{
  ModifyActorValuePercentage(
    av, std::abs(value) / GetMaximumValues().GetValue(av));
}

void MpActor::DamageActorValue(espm::ActorValue av, float value)
{
  ModifyActorValuePercentage(
    av, -std::abs(value) / GetMaximumValues().GetValue(av));
}

BaseActorValues MpActor::GetBaseValues()
{
  return GetBaseActorValues(GetParent(), GetBaseId(), GetRaceId(),
                            ChangeForm().templateChain);
}

BaseActorValues MpActor::GetMaximumValues()
{
  // a player's recorded base health,
  // magicka and stamina (the engine's own, raised by level-ups) are the
  // maximum its percentages count against; the race's and the base NPC's
  // values before the first record. CommonLibSSE-NG include/RE/A/
  // ActorValues.h: kHealth 24, kMagicka 25, kStamina 26.
  BaseActorValues values = GetBaseValues();
  if (auto health = GetRecordedActorValueBase(24); health && *health > 0.f) {
    values.health = *health;
  }
  if (auto magicka = GetRecordedActorValueBase(25);
      magicka && *magicka > 0.f) {
    values.magicka = *magicka;
  }
  if (auto stamina = GetRecordedActorValueBase(26);
      stamina && *stamina > 0.f) {
    values.stamina = *stamina;
  }
  // and the running buffs on each (a
  // Fortify Health's 20 while it runs)
  values.health += GetEffectModifier(espm::ActorValue::Health);
  values.magicka += GetEffectModifier(espm::ActorValue::Magicka);
  values.stamina += GetEffectModifier(espm::ActorValue::Stamina);
  return values;
}

std::optional<BaseActorValues> MpActor::RecordedMaxima()
{
  const auto recorded = [this](uint8_t av) {
    const auto base = GetRecordedActorValueBase(av);
    return base && *base > 0.f;
  };
  if (!recorded(24) && !recorded(25) && !recorded(26)) {
    return std::nullopt;
  }
  return GetMaximumValues();
}

void MpActor::SendMaximaToListeners()
{
  const auto maxima = RecordedMaxima();
  if (!maxima) {
    return;
  }
  // the same three props CreateActor carries to an observer, as property
  // updates (the owner's own values travel by ChangeValues and its record)
  SendMessageToActorListeners(
    CreatePropertyMessage_(this, "health", fmt::format("{}", maxima->health)),
    true);
  SendMessageToActorListeners(
    CreatePropertyMessage_(this, "magicka",
                           fmt::format("{}", maxima->magicka)),
    true);
  SendMessageToActorListeners(
    CreatePropertyMessage_(this, "stamina",
                           fmt::format("{}", maxima->stamina)),
    true);
}

void MpActor::DropItem(const uint32_t baseId, const Inventory::Entry& entry)
{
  constexpr float kDeletionTimeSeconds = 2 * 60;
  constexpr size_t kDroppedItemsQueueMax = 10;

  static std::atomic<bool> g_dropItemDisabledGlobally = false;
  static std::atomic<int> g_numDrops = 0;

  if (g_dropItemDisabledGlobally) {
    return;
  }

  if (g_numDrops > 1'000'000) {
    spdlog::warn(
      "MpActor::DropItem - Too many item drops, server restart needed");
    return;
  }

  constexpr uint32_t kGold001 = 0x0000000f;
  if (baseId == kGold001) {
    spdlog::warn("MpActor::DropItem {:x} - Attempt to drop Gold001 by actor",
                 GetFormId());
    return;
  }

  const int count = entry.count;

  // A drop of what the record does not hold is refused by name, no throw,
  // the dropper resynced, as a take or a put is. The drop names its stack
  // with its extras, created forms and owner, and the record's own rows
  // that stand for it are the ones taken (CraftService::HeldRows, a craft
  // report's match: the base, the created definitions and the lasting
  // extras, rows with the stack's own owner first), so
  // RemoveItems is never handed a row the record lacks, which would throw
  const auto rows = CraftService::HeldRows(GetInventory(), { entry });
  if (!rows) {
    spdlog::warn("[verb:containers] E_DROP_NOT_HELD: {:x} drops {} of {:x}{} "
                 "but its record holds {} such; refused, the dropper "
                 "resynced",
                 GetFormId(), count, baseId,
                 entry.createdBase ? " (a brewed potion or poison)"
                   : (entry.enchantmentId || entry.createdEnchantment ||
                      entry.health || entry.soul || entry.poisonId ||
                      entry.createdPoison || entry.ownerId)
                   ? " with extras"
                   : "",
                 entry.createdBase ? 0u : GetInventory().GetItemCount(baseId));
    ResyncAfterRefusedMove(*this);
    return;
  }

  DropItemEvent dropEvent(GetFormId(), baseId, count);
  bool success = dropEvent.Fire(GetParent());

  if (!success) {
    spdlog::info("MpActor::DropItem {:x} - blocked by MpApiDropItem "
                 "(baseId={:x}, count={})",
                 GetFormId(), baseId, count);
    return;
  }

  auto worldState = GetParent();

  espm::LookupResult lookupRes =
    worldState->GetEspm().GetBrowser().LookupById(baseId);
  lookupRes.rec->GetId();

  std::string editorId =
    lookupRes.rec->GetEditorId(worldState->GetEspmCache());

  spdlog::trace("MpActor::DropItem - dropping {}", editorId);
  RemoveItems(*rows);

  // the drop's stream at T3: a
  // copy placed at the actor's own position wakes Dynamic inside the dropper's
  // capsule on its seat and is thrown out of reach; a step ahead along the
  // actor's heading it lands at the feet, as the engine's own drop does. The
  // feet's z is the ground's: a copy spawned there sat half inside the
  // terrain and fell through to the cell's floor on both seats (it sank
  // about 150 units below the ground, the stream
  // faithful to the fall), so it spawns a lift above the feet and falls onto
  // the ground, as the engine's own drop falls from the hand. The copy is
  // CREATED there (PapyrusObjectReference::PlaceAt), not placed at the actor
  // and moved: the create word carries the position the clients spawn at,
  // and a move after it never reached the dropper's copy, which spawned
  // inside the capsule and was ejected at the first Havok step (595 units a
  // second).
  constexpr float kDropAheadUnits = 64.f;
  constexpr float kDropLiftUnits = 48.f;
  constexpr float kDegToRad = 3.14159265f / 180.f;
  const float yaw = GetAngle().z * kDegToRad;
  const NiPoint3 pos = GetPos();
  const LocationalData dropPoint = {
    { pos.x + std::sin(yaw) * kDropAheadUnits,
      pos.y + std::cos(yaw) * kDropAheadUnits, pos.z + kDropLiftUnits },
    { 0, 0, GetAngle().z }, // PlaceAtMe's own rot (its degrees/radians TODO)
    GetCellOrWorld()
  };
  MpObjectReference* placedObject =
    &PapyrusObjectReference::PlaceAt(*this, lookupRes, dropPoint);

  placedObject->SetCount(count);

  // A dropped stack's extras, created forms and owner stay with its copy as
  // the copy's own rows, given back whole at its pickup
  // (MpObjectReference::GivePickupItemsToActivationSource); the copy's change
  // form keeps them through a restart as any reference's rows. The charge an
  // enchanted item has left is its engine's of the moment (ExtraCharge,
  // RE/E/ExtraCharge.h), which the record's rows do not hold and HeldRows
  // does not compare: the drop reports it, and the copy's rows take it as
  // reported, unvalidated. A report of no charge, or of none above 0, leaves
  // the rows as the record holds them, as TESModPlatform's AddItemEx makes an
  // ExtraCharge only from a charge above 0
  std::vector<Inventory::Entry> carriedRows = *rows;
  const bool reportsCharge = entry.chargePercent &&
    std::isfinite(*entry.chargePercent) && *entry.chargePercent > 0.f;
  if (reportsCharge) {
    for (auto& r : carriedRows) {
      r.chargePercent = entry.chargePercent;
    }
  }
  const bool carries = std::any_of(
    carriedRows.begin(), carriedRows.end(), [](const Inventory::Entry& r) {
      return r.health || r.enchantmentId || r.maxCharge || r.chargePercent ||
        r.soul || r.poisonId || r.name || r.createdBase ||
        r.createdEnchantment || r.createdPoison || r.ownerId;
    });
  if (carries) {
    Inventory carried;
    carried.AddItems(carriedRows);
    placedObject->SetCarriedRows(carried);
    spdlog::info("[verb:craft] {:x} drops {} of {:x} with its extras{}: copy "
                 "{:x} holds them for its pickup",
                 GetFormId(), count, baseId,
                 reportsCharge
                   ? fmt::format(" (charge {} left)", *entry.chargePercent)
                   : std::string(),
                 placedObject->GetFormId());
  }

  uint32_t droppedItemFormId = placedObject->GetFormId();

  // ADR-058: a dropped item's copy is a
  // prop the world keeps; upstream's two clutter policies below (the
  // dropper's queue of ten and the deletion two minutes after the drop)
  // hold only when props do not persist (server-settings.json
  // propsPersist false)
  if (!worldState->propsPersist) {
    // Filter our dropped items queue
    pImpl->droppedItemsQueue.erase(
      std::remove_if(
        pImpl->droppedItemsQueue.begin(), pImpl->droppedItemsQueue.end(),
        [worldState](const std::pair<uint32_t, MpObjectReference*>& pair) {
          auto [referenceFormId, reference] = pair;
          bool referenceAlive =
            reference == worldState->LookupFormById(referenceFormId).get();
          if (!referenceAlive) {
            return true;
          }
          if (reference->IsDeleted() || reference->IsHarvested()) {
            return true;
          }
          return false;
        }),
      pImpl->droppedItemsQueue.end());

    while (!pImpl->droppedItemsQueue.empty() &&
           pImpl->droppedItemsQueue.size() >= kDroppedItemsQueueMax) {
      auto [referenceFormId, reference] = pImpl->droppedItemsQueue.front();
      bool referenceAlive =
        reference == worldState->LookupFormById(referenceFormId).get();
      if (referenceAlive) {
        if (!reference->IsDeleted()) {
          spdlog::trace("MpActor::DropItem - deleting previously dropped {}",
                        editorId);
          reference->Delete();
        } else {
          spdlog::warn("MpActor::DropItem - reference in queue was deleted");
        }
      } else {
        spdlog::warn("MpActor::DropItem - reference in queue was invalidated");
      }
      pImpl->droppedItemsQueue.erase(pImpl->droppedItemsQueue.begin());
    }

    pImpl->droppedItemsQueue.push_back(
      std::make_pair(droppedItemFormId, placedObject));

    auto time =
      Viet::TimeUtils::To<std::chrono::milliseconds>(kDeletionTimeSeconds);

    uint32_t formId = GetFormId();

    // TODO: make timer group for better performance
    worldState->SetTimer(time).Then([placedObject, worldState,
                                     droppedItemFormId, editorId, this,
                                     formId](Viet::Void) {
      bool actorStillAlive = this == worldState->LookupFormById(formId).get();
      if (!actorStillAlive) {
        return;
      }
      bool formStillAlive =
        placedObject == worldState->LookupFormById(droppedItemFormId).get();
      if (!formStillAlive) {
        return;
      }

      if (placedObject->IsDeleted()) {
        return;
      }

      spdlog::trace("MpActor::DropItem - deleting previously dropped {}",
                    editorId);

      // Item deleted, not in queue anymore
      auto it = std::remove(this->pImpl->droppedItemsQueue.begin(),
                            this->pImpl->droppedItemsQueue.end(),
                            std::make_pair(droppedItemFormId, placedObject));
      this->pImpl->droppedItemsQueue.erase(
        it, this->pImpl->droppedItemsQueue.end());

      placedObject->Delete();
      ++g_numDrops;
    });
  }
}

void MpActor::SetIsBlockActive(bool active)
{
  pImpl->isBlockActive = active;
}

bool MpActor::IsBlockActive() const
{
  return pImpl->isBlockActive;
}

const float kAngleToRadians = std::acos(-1.f) / 180.f;

NiPoint3 MpActor::GetViewDirection() const
{
  return { std::sin(GetAngle().z * kAngleToRadians),
           std::cos(GetAngle().z * kAngleToRadians), 0 };
}

void MpActor::SetActorValue(espm::ActorValue actorValue, float value)
{
  ActorValues currentActorValues = GetChangeForm().actorValues;
  switch (actorValue) {
    case espm::ActorValue::HealRate:
      currentActorValues.healRate = value;
      break;
    case espm::ActorValue::MagickaRate:
      currentActorValues.magickaRate = value;
      break;
    case espm::ActorValue::StaminaRate:
      currentActorValues.staminaRate = value;
      break;
    case espm::ActorValue::Health:
      currentActorValues.health = value;
      break;
    case espm::ActorValue::Magicka:
      currentActorValues.magicka = value;
      break;
    case espm::ActorValue::Stamina:
      currentActorValues.stamina = value;
      break;
    case espm::ActorValue::HealRateMult_or_CombatHealthRegenMultMod:
      currentActorValues.healRateMult = value;
      break;
    case espm::ActorValue::StaminaRateMult:
      currentActorValues.staminaRateMult = value;
      break;
    case espm::ActorValue::MagickaRateMult_or_CombatHealthRegenMultPowerMod:
      currentActorValues.magickaRateMult = value;
      break;
    default:
      break;
  }

  std::vector<espm::ActorValue> avFilter = { actorValue };
  NetSendChangeValues(currentActorValues, avFilter);
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.actorValues = currentActorValues;
  });
}

namespace {
// an item's or a spell's effect as the
// effect rule takes it, from its MGEF record (libespm MGEF: the archetype,
// the actor values, the second's weight, the flags) and the item's own
// magnitude and duration; none for an archetype the rule leaves alone
std::optional<skymp::rules::EffectFacts> EffectFactsOf(
  WorldState* worldState, uint32_t source, const espm::Effects::Effect& effect)
{
  espm::MGEF::DATA mgef;
  try {
    mgef = espm::GetData<espm::MGEF>(effect.effectId, worldState).data;
  } catch (std::exception& e) {
    spdlog::warn("EffectFactsOf - effect {:x} of {:x}: {}", effect.effectId,
                 source, e.what());
    return std::nullopt;
  }
  skymp::rules::EffectFacts facts{};
  switch (mgef.effectType) {
    case espm::MGEF::EffectType::ValueMod:
      facts.kind = skymp::rules::EffectKind::Value;
      break;
    case espm::MGEF::EffectType::PeakValueMod:
      facts.kind = skymp::rules::EffectKind::PeakValue;
      break;
    case espm::MGEF::EffectType::Dual:
      facts.kind = skymp::rules::EffectKind::DualValue;
      break;
    // states that change no value and run
    // for their duration, which the server's rules read and every game shows
    case espm::MGEF::EffectType::Invisibility:
    case espm::MGEF::EffectType::Light:
    case espm::MGEF::EffectType::Etherealize:
      facts.kind = skymp::rules::EffectKind::State;
      break;
    // ADR-060, the reanimate's look: the
    // thrall's state from its stand-up, which every game shows (its hit
    // shader for the seconds left) until its death
    case espm::MGEF::EffectType::Reanimate:
      facts.kind = skymp::rules::EffectKind::Reanimate;
      break;
    // Absorb (a vampire's drain): an
    // absorb moves its value off its bearer and onto its caster (wire-rules
    // magic::EffectKind::Absorb; CommonLibSSE-NG include/RE/A/AbsorbEffect.h)
    case espm::MGEF::EffectType::Absorb:
      facts.kind = skymp::rules::EffectKind::Absorb;
      break;
    default:
      return std::nullopt;
  }
  if (mgef.primaryAV == espm::ActorValue::None &&
      facts.kind != skymp::rules::EffectKind::State &&
      facts.kind != skymp::rules::EffectKind::Reanimate) {
    return std::nullopt;
  }
  constexpr uint32_t kNoSecond = std::numeric_limits<uint32_t>::max();
  facts.effect = effect.effectId;
  facts.source = source;
  facts.av = static_cast<uint32_t>(mgef.primaryAV);
  facts.second_av = facts.kind == skymp::rules::EffectKind::DualValue &&
      mgef.secondaryAV != espm::ActorValue::None
    ? static_cast<uint32_t>(mgef.secondaryAV)
    : kNoSecond;
  facts.second_weight = mgef.secondAVWeight;
  facts.magnitude = effect.magnitude;
  facts.duration_s = static_cast<float>(effect.duration);
  facts.recover = mgef.IsFlagSet(espm::MGEF::Flags::Recover);
  facts.detrimental = mgef.IsFlagSet(espm::MGEF::Flags::Detrimental);
  facts.no_duration = mgef.IsFlagSet(espm::MGEF::Flags::NoDuration);
  return facts;
}

// The change form's running effects as the rule's entries; one whose
// plugin is no longer loaded is dropped
rust::Vec<skymp::rules::EffectEntry> EffectEntriesOf(
  const MpChangeForm& changeForm, const std::vector<std::string>& files)
{
  rust::Vec<skymp::rules::EffectEntry> entries;
  if (!changeForm.runningEffects) {
    return entries;
  }
  constexpr uint32_t kNoSecond = std::numeric_limits<uint32_t>::max();
  for (const auto& r : *changeForm.runningEffects) {
    try {
      skymp::rules::EffectEntry e{};
      e.facts.effect = r.effect.ToFormId(files);
      e.facts.source = r.source.ToFormId(files);
      // a thrall's reanimate is kept as a state with its key
      e.facts.kind = r.kind == 1 ? skymp::rules::EffectKind::PeakValue
        : r.kind == 2            ? skymp::rules::EffectKind::DualValue
        : r.kind == 3 ? (r.reanimate ? skymp::rules::EffectKind::Reanimate
                                     : skymp::rules::EffectKind::State)
        : r.kind == 4 ? skymp::rules::EffectKind::Absorb
                      : skymp::rules::EffectKind::Value;
      e.facts.av = static_cast<uint32_t>(r.av);
      e.facts.second_av =
        r.secondAv < 0 ? kNoSecond : static_cast<uint32_t>(r.secondAv);
      e.facts.second_weight = r.secondWeight;
      e.facts.magnitude = r.magnitude;
      e.facts.duration_s = r.durationS;
      e.facts.recover = r.recover;
      e.facts.detrimental = r.detrimental;
      e.facts.no_duration = r.noDuration;
      // a caster kept is a form, 0xff000000's FormDesc {0, ""} too; none is
      // the optional's own
      e.caster = r.caster.has_value() ? r.caster->ToFormId(files) : 0;
      e.elapsed_s = r.elapsedS;
      entries.push_back(e);
    } catch (std::exception& ex) {
      spdlog::warn("EffectEntriesOf - dropping {}: {}", r.effect.ToString(),
                   ex.what());
    }
  }
  return entries;
}

// The server's wall clock in Unix milliseconds, what a running effect's
// asOfMs counts against: the world's clock (ADR-021)
uint64_t WallNowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now().time_since_epoch())
      .count());
}

// The rule's entries as the change form keeps them, their seconds run
// counted as of `asOfMs`
std::optional<std::vector<RunningEffect>> RunningEffectsOf(
  const rust::Vec<skymp::rules::EffectEntry>& entries,
  const std::vector<std::string>& files, uint64_t asOfMs)
{
  if (entries.empty()) {
    return std::nullopt;
  }
  constexpr uint32_t kNoSecond = std::numeric_limits<uint32_t>::max();
  std::vector<RunningEffect> running;
  running.reserve(entries.size());
  for (const auto& e : entries) {
    RunningEffect r;
    r.effect = FormDesc::FromFormId(e.facts.effect, files);
    r.source = FormDesc::FromFormId(e.facts.source, files);
    r.caster = e.caster
      ? std::optional<FormDesc>(FormDesc::FromFormId(e.caster, files))
      : std::nullopt;
    // a thrall's reanimate is kept as a state with its key (a
    // server that predates the key reads a plain state)
    r.reanimate = e.facts.kind == skymp::rules::EffectKind::Reanimate;
    r.kind = e.facts.kind == skymp::rules::EffectKind::PeakValue       ? 1
      : e.facts.kind == skymp::rules::EffectKind::DualValue            ? 2
      : e.facts.kind == skymp::rules::EffectKind::State || r.reanimate ? 3
      : e.facts.kind == skymp::rules::EffectKind::Absorb               ? 4
                                                                       : 0;
    r.av = static_cast<int32_t>(e.facts.av);
    r.secondAv = e.facts.second_av == kNoSecond
      ? -1
      : static_cast<int32_t>(e.facts.second_av);
    r.secondWeight = e.facts.second_weight;
    r.magnitude = e.facts.magnitude;
    r.durationS = e.facts.duration_s;
    r.elapsedS = e.elapsed_s;
    r.asOfMs = asOfMs;
    r.recover = e.facts.recover;
    r.detrimental = e.facts.detrimental;
    r.noDuration = e.facts.no_duration;
    running.push_back(std::move(r));
  }
  return running;
}

// Each change's points by Health, Magicka and Stamina (CommonLibSSE-NG
// include/RE/A/ActorValues.h: kHealth 24, kMagicka 25, kStamina 26); a
// change of any other actor value counts through GetEffectModifier where
// it matters (the regeneration rates). A god actor loses nothing of a current
// value, while a buff's
// maximum still moves.
// Another actor's change (an Absorb's caster's gain, wire-rules
// magic::AvChange::actor) is kept out of `deltas` and summed into `others`
// by that actor's form id, if given; this actor's own (`self`) counts here.
using OtherDeltas =
  std::map<uint32_t, std::pair<std::array<float, 3>, std::array<bool, 3>>>;
template <class Changes>
void SumAttributeChanges(const Changes& changes, std::array<float, 3>& deltas,
                         std::array<bool, 3>& touched, bool god,
                         uint32_t self = 0, OtherDeltas* others = nullptr)
{
  for (const auto& c : changes) {
    const int i = c.av == 24 ? 0 : c.av == 25 ? 1 : c.av == 26 ? 2 : -1;
    if (i < 0) {
      continue;
    }
    if (c.actor != 0 && c.actor != self) {
      if (others) {
        auto& other = (*others)[c.actor];
        other.first[i] += c.current + c.modifier;
        other.second[i] = true;
      }
      continue;
    }
    deltas[i] += (god && c.current < 0.f ? 0.f : c.current) + c.modifier;
    touched[i] = true;
  }
}

// The running effects as MagicEffects, and `shownOnce` (effects applied at
// once, 0 seconds left) beside them
// The sums the running buffs in `entries` put on each actor value they
// touch, by actor value, those at 0 left out (wire-rules magic::modifier)
std::vector<MagicEffectsMessage::Modifier> EffectModifiersOf(
  const rust::Vec<skymp::rules::EffectEntry>& entries)
{
  constexpr uint32_t kNoSecond = std::numeric_limits<uint32_t>::max();
  std::set<uint32_t> avs;
  for (const auto& e : entries) {
    avs.insert(e.facts.av);
    if (e.facts.second_av != kNoSecond) {
      avs.insert(e.facts.second_av);
    }
  }
  std::vector<MagicEffectsMessage::Modifier> res;
  for (uint32_t av : avs) {
    const float amount = skymp::rules::effect_modifier(entries, av);
    if (amount != 0.f) {
      MagicEffectsMessage::Modifier modifier;
      modifier.av = av;
      modifier.amount = amount;
      res.push_back(modifier);
    }
  }
  return res;
}

MagicEffectsMessage MagicEffectsOf(
  uint32_t idx, const rust::Vec<skymp::rules::EffectEntry>& entries,
  const std::vector<MagicEffectsMessage::Effect>& shownOnce)
{
  MagicEffectsMessage msg;
  msg.idx = idx;
  msg.modifiers = EffectModifiersOf(entries);
  for (const auto& e : entries) {
    MagicEffectsMessage::Effect effect;
    effect.effect = e.facts.effect;
    effect.source = e.facts.source;
    effect.magnitude = e.facts.magnitude;
    // a state with no clock, a thrall's reanimate, which ends with its
    // actor's death alone, is sent as -1, no end: its record's seconds left
    // would read 0 past them, which a game shows for a moment (MagicEffects'
    // remaining; the platform review of
    // that field)
    effect.remaining = e.facts.kind == skymp::rules::EffectKind::Reanimate
      ? -1.f
      : std::max(e.facts.duration_s - e.elapsed_s, 0.f);
    // who applied it: a thrall's caster
    // tells the game that simulates it whether its engine commands it
    effect.caster = e.caster;
    msg.effects.push_back(effect);
  }
  for (const auto& effect : shownOnce) {
    msg.effects.push_back(effect);
  }
  return msg;
}
}

// TODO: only used in legacy MGEF implementation, remove when MGEF is rewritten
void MpActor::SetActorValues(const ActorValues& actorValues)
{
  NetSendChangeValues(actorValues, std::nullopt);
  EditChangeForm(
    [&](MpChangeForm& changeForm) { changeForm.actorValues = actorValues; });
}

void MpActor::ApplyMagicEffect(espm::Effects::Effect& effect,
                               bool durationOverriden)
{
  WorldState* worldState = GetParent();
  auto data = espm::GetData<espm::MGEF>(effect.effectId, worldState).data;

  if (data.effectType == espm::MGEF::EffectType::CureDisease) {
    spdlog::trace("Curing all diseases");
    auto spells = ChangeForm().learnedSpells.GetLearnedSpells();
    for (auto spellId : spells) {
      auto spellData = espm::GetData<espm::SPEL>(spellId, worldState);
      if (spellData.spellItem->type == espm::SPEL::SpellType::Disease) {
        spdlog::trace("Curing disease {:x}", spellId);
        RemoveSpell(spellId);
      }
    }
    return;
  }

  const espm::ActorValue av = data.primaryAV;
  const espm::MGEF::EffectType type = data.effectType;
  spdlog::trace("Actor value in ApplyMagicEffect(): {}",
                static_cast<std::underlying_type_t<espm::ActorValue>>(av));

  const bool isValue = av == espm::ActorValue::Health ||
    av == espm::ActorValue::Stamina || av == espm::ActorValue::Magicka;
  const bool isRate = av == espm::ActorValue::HealRate ||
    av == espm::ActorValue::StaminaRate || av == espm::ActorValue::MagickaRate;
  const bool isMult =
    av == espm::ActorValue::HealRateMult_or_CombatHealthRegenMultMod ||
    av == espm::ActorValue::StaminaRateMult ||
    av == espm::ActorValue::MagickaRateMult_or_CombatHealthRegenMultPowerMod;

  if (isValue) { // other types are unsupported
    RestoreActorValuePatched(this, av, effect.magnitude);
  }

  if (isRate || isMult) {
    MpChangeForm changeForm = GetChangeForm();
    BaseActorValues baseValues = GetBaseActorValues(
      GetParent(), GetBaseId(), GetRaceId(), changeForm.templateChain);
    const ActiveMagicEffectsMap& activeEffects = changeForm.activeMagicEffects;
    const float baseValue = baseValues.GetValue(av);
    const uint32_t formId = GetFormId();
    auto now = std::chrono::system_clock::now();
    std::chrono::system_clock::time_point endTime;
    std::chrono::milliseconds duration;
    if (durationOverriden) {
      std::optional effect = GetChangeForm().activeMagicEffects.Get(av);
      if (!effect.has_value()) {
        spdlog::error(
          "MpActor with formId {:x} has no magic effect affecting "
          "actor value {}",
          GetFormId(),
          static_cast<std::underlying_type_t<espm::ActorValue>>(av));
        return;
      }
      endTime = effect.value().get().endTime;
      duration =
        std::chrono::duration_cast<std::chrono::milliseconds>(endTime - now);
    } else {
      endTime =
        now + Viet::TimeUtils::To<std::chrono::milliseconds>(effect.duration);
      duration =
        Viet::TimeUtils::To<std::chrono::milliseconds>(effect.duration);
    }
    uint32_t timerId;
    worldState->SetEffectTimer(duration, &timerId)
      .Then([formId, actorValue = av, worldState](Viet::Void) {
        auto& actor = worldState->GetFormAt<MpActor>(formId);
        actor.RemoveMagicEffect(actorValue);
      });

    ActiveMagicEffectsMap::Entry entry{ timerId, effect, endTime };
    if (activeEffects.Has(av)) {
      const ActiveMagicEffectsMap::Entry& entry =
        activeEffects.Get(av).value().get();
      worldState->RemoveEffectTimer(entry.timerId);
    }
    EditChangeForm([av, pEntry = &entry](MpChangeForm& changeForm) {
      changeForm.activeMagicEffects.Add(av, *pEntry);
    });
    if (isRate) {
      SetActorValue(av, effect.magnitude);
    } else {
      float mult = 1.f;
      if (type == espm::MGEF::EffectType::PeakValueMod) {
        mult = MathUtils::PercentToMultPos(effect.magnitude);
      }

      if (type == espm::MGEF::EffectType::ValueMod) {
        mult = MathUtils::PercentToMultNeg(effect.magnitude);
      }
      if (MathUtils::IsNearlyEqual(1.f, mult)) {
        spdlog::error(
          "Unknown espm::MGEF::EffectType: {}",
          static_cast<std::underlying_type_t<espm::MGEF::EffectType>>(type));
      }
      spdlog::trace("Final multiplicator is {}", mult);
      // TODO: proper fix (or effects system) instead of monkey-patching 4x
      // higher mult
      // https://github.com/skyrim-multiplayer/skymp/pull/1852
      spdlog::trace("The result of baseValue * mult is: {}*{}={}", baseValue,
                    mult, baseValue * (mult * 4));
      SetActorValue(av, baseValue * (mult * 4));
    }
  }
}

void MpActor::ApplyMagicEffects(std::vector<espm::Effects::Effect>& effects,
                                bool durationOverriden)
{
  for (auto& effect : effects) {
    ApplyMagicEffect(effect, durationOverriden);
  }
}

void MpActor::RemoveMagicEffect(const espm::ActorValue actorValue)
{
  try {
    const ActorValues baseActorValues = GetBaseActorValues(
      GetParent(), GetBaseId(), GetRaceId(), ChangeForm().templateChain);
    const float baseActorValue = baseActorValues.GetValue(actorValue);
    SetActorValue(actorValue, baseActorValue);
    EditChangeForm([actorValue](MpChangeForm& changeForm) {
      changeForm.activeMagicEffects.Remove(actorValue);
    });
  } catch (std::exception& e) {
    spdlog::error("MpActor::RemoveMagicEffect {:x} - {}", GetFormId(),
                  e.what());
  }
}

void MpActor::RemoveAllMagicEffects()
{
  try {
    const ActorValues baseActorValues = GetBaseActorValues(
      GetParent(), GetBaseId(), GetRaceId(), ChangeForm().templateChain);
    SetActorValues(baseActorValues);
    EditChangeForm(
      [](MpChangeForm& changeForm) { changeForm.activeMagicEffects.Clear(); });
  } catch (std::exception& e) {
    spdlog::error("MpActor::RemoveAllMagicEffects {:x} - {}", GetFormId(),
                  e.what());
  }
}

void MpActor::ReapplyMagicEffects()
{
  // an older record's legacy effects (one
  // per actor value: a regeneration potion's, with its end time) become
  // running effects with the time they have left; the rates and multipliers
  // the legacy path set go back to the game files' (the running buffs' sum
  // counts them now), and the legacy map is cleared. Then the actor's
  // running effects resume, after a restart as after a migration.
  WorldState* worldState = GetParent();
  if (!worldState) {
    return;
  }
  if (!ChangeForm().activeMagicEffects.Empty()) {
    const auto& files = worldState->espmFiles;
    auto entries = EffectEntriesOf(ChangeForm(), files);
    const auto now = std::chrono::system_clock::now();
    for (const auto& [av, legacy] :
         ChangeForm().activeMagicEffects.GetEntries()) {
      try {
        const espm::Effects::Effect& effect = legacy.data;
        const float remaining =
          std::chrono::duration<float>(legacy.endTime - now).count();
        if (remaining <= 0.f) {
          continue;
        }
        const auto facts = EffectFactsOf(worldState, effect.effectId, effect);
        if (!facts) {
          continue;
        }
        auto applied = skymp::rules::apply_effect(
          *facts, 1.f, 0, skymp::rules::EffectArrival::Once);
        if (!applied.has_entry) {
          continue;
        }
        applied.entry.elapsed_s =
          std::max(applied.entry.facts.duration_s - remaining, 0.f);
        // its changes are not made again: the legacy path made them, in its
        // own way, which the reset below undoes
        std::ignore = skymp::rules::admit_effect(entries, applied.entry);
      } catch (std::exception& e) {
        spdlog::warn("MpActor::ReapplyMagicEffects {:x} - {}", GetFormId(),
                     e.what());
      }
    }
    auto running = RunningEffectsOf(entries, files, WallNowMs());
    const BaseActorValues base = GetBaseValues();
    EditChangeForm([&](MpChangeForm& changeForm) {
      changeForm.runningEffects = running;
      changeForm.activeMagicEffects.Clear();
      changeForm.actorValues.healRate = base.healRate;
      changeForm.actorValues.magickaRate = base.magickaRate;
      changeForm.actorValues.staminaRate = base.staminaRate;
      changeForm.actorValues.healRateMult = base.healRateMult;
      changeForm.actorValues.magickaRateMult = base.magickaRateMult;
      changeForm.actorValues.staminaRateMult = base.staminaRateMult;
    });
  }
  if (!HasRunningEffects()) {
    return;
  }
  // The world's clock runs while the server is down (ADR-021), and so
  // do the effects: they run on by the time since they were last counted
  // (an older record's, written before that time was kept, from now). An
  // effect that ended meanwhile gives back what it gave; a poison's course
  // lands at once, as it would have.
  uint64_t asOfMs = 0;
  for (const auto& r : *ChangeForm().runningEffects) {
    asOfMs = std::max(asOfMs, r.asOfMs);
  }
  const uint64_t nowMs = WallNowMs();
  if (asOfMs != 0 && nowMs > asOfMs) {
    AdvanceEffects(static_cast<float>(nowMs - asOfMs) / 1000.f);
  }
  // ADR-060 as amended: a restart is
  // every commander's departure, since the cells rule's commands live in
  // memory alone, and a saved record is applied here once a process, at its
  // load (WorldState::AddForm at the boot, a game-file form's first attach).
  // A thrall its record brings back alive dies by the server's word as
  // ThrallExpired's does, whatever its Reanimate state's record duration (a
  // full thrall's as a timed one's), at the world's next tick once the load
  // is done (KillThrall: a raise that runs the ash script turns to ash on
  // the games listening then, none at the boot; Dead Thrall's body stays,
  // to be raised again)
  if (!IsDead()) {
    for (const auto& e :
         EffectEntriesOf(ChangeForm(), worldState->espmFiles)) {
      if (e.facts.kind != skymp::rules::EffectKind::Reanimate) {
        continue;
      }
      const uint32_t formId = GetFormId();
      const uint32_t raise = e.facts.source;
      const float recordSeconds = e.facts.duration_s;
      worldState->SetTimer(std::chrono::milliseconds(0))
        .Then([worldState, formId, raise, recordSeconds](Viet::Void) {
          auto& form = worldState->LookupFormByIdNoLoad(formId);
          MpActor* actor = form ? form->AsActor() : nullptr;
          if (actor && !actor->IsDead()) {
            spdlog::info("[verb:npc-fate] {:x}'s commander's session ended "
                         "at the server's restart: the thrall dies by the "
                         "server's word (raise {:x}, the record's {:.0f} s; "
                         "ADR-060 as amended)",
                         formId, raise, recordSeconds);
            actor->KillThrall(0);
          }
        });
      break;
    }
  }
  if (HasRunningEffects()) {
    worldState->TrackEffects(GetFormId());
  }
}

std::vector<MpActor::RunningEffectView> MpActor::GetRunningEffects() const
{
  std::vector<RunningEffectView> res;
  WorldState* worldState = GetParent();
  if (!worldState || !HasRunningEffects()) {
    return res;
  }
  for (const auto& e : EffectEntriesOf(ChangeForm(), worldState->espmFiles)) {
    RunningEffectView view;
    view.effect = e.facts.effect;
    view.source = e.facts.source;
    view.magnitude = e.facts.magnitude;
    view.secondsLeft = std::max(e.facts.duration_s - e.elapsed_s, 0.f);
    res.push_back(view);
  }
  return res;
}

MpActor::ReanimateCasterView MpActor::GetReanimateCaster() const
{
  ReanimateCasterView view;
  WorldState* worldState = GetParent();
  if (!worldState || !HasRunningEffects()) {
    return view;
  }
  for (const auto& e : EffectEntriesOf(ChangeForm(), worldState->espmFiles)) {
    if (e.facts.kind == skymp::rules::EffectKind::Reanimate && e.caster != 0) {
      view.caster = e.caster;
      view.recordSeconds = e.facts.duration_s;
      break;
    }
  }
  return view;
}

namespace {
// ADR-060 as amended (wire-rules
// ash): the ash script on one of the raise `spell`'s effects, read from the
// records: the first effect of the spell's own list whose MGEF's VMAD runs
// it (skymp::rules::is_ash_script), that effect's id, and the script's
// properties as wire-rules ash reads them, an object's id global through
// the MGEF's own file (an id inside a record counts against that file's
// masters) and a property the VMAD marks removed left out, so the script's
// own value holds. Nothing for a raise none of whose effects runs it (Dead
// Thrall 0x7E8DF's: Skyrim.esm lists 0x7E8E0 and 0x8BB2A, neither scripted
// so). The server's effect reader keeps no script effect on the record
// (EffectFactsOf), so the spell is read, never the record's effects
struct AshScriptRead
{
  uint32_t effect = 0;
  rust::Vec<skymp::rules::ScriptProperty> properties;
};

std::optional<AshScriptRead> AshScriptOf(WorldState& worldState,
                                         uint32_t spell)
{
  if (spell == 0 || !worldState.HasEspm()) {
    return std::nullopt;
  }
  auto& browser = worldState.GetEspm().GetBrowser();
  auto& cache = worldState.GetEspmCache();
  for (const auto& effect : MpActor::EffectsOf(&worldState, spell)) {
    const auto mgefLookup = browser.LookupById(effect.effectId);
    if (!mgefLookup.rec || mgefLookup.rec->GetType() != espm::MGEF::kType) {
      continue;
    }
    espm::ScriptData scriptData;
    mgefLookup.rec->GetScriptData(&scriptData, cache);
    for (const auto& script : scriptData.scripts) {
      if (!skymp::rules::is_ash_script(rust::Str(script.scriptName))) {
        continue;
      }
      AshScriptRead read;
      read.effect = effect.effectId;
      for (const auto& property : script.properties) {
        if (property.status ==
            static_cast<uint8_t>(espm::Property::Status::Removed)) {
          continue;
        }
        skymp::rules::ScriptProperty row{};
        row.name = rust::String(property.name);
        row.kind = static_cast<uint32_t>(property.type);
        if (property.type == espm::Property::Type::Object &&
            property.value.formId != 0) {
          row.form = mgefLookup.ToGlobalId(property.value.formId);
        } else if (property.type == espm::Property::Type::Float) {
          row.number = property.value.floatingPoint;
        } else if (property.type == espm::Property::Type::Bool) {
          row.flag = property.value.boolean != 0;
        }
        read.properties.push_back(std::move(row));
      }
      return read;
    }
  }
  return std::nullopt;
}

// one call of the ash as the server's timer keeps it (skymp::rules::AshCall)
struct AshCallRow
{
  uint32_t atMs = 0;
  skymp::rules::AshStep step = skymp::rules::AshStep::CriticalStage;
  double number = 0.0;
};

// `calls` on `thrall`, at once, to every game listening to it but
// `commander`'s (gone with its session; 0 for none): each the native
// TurnToAsh calls (wire-rules ash::Step) with no sequence, SpSnippet::Serve,
// the server's own word, which every client runs as it comes
// (spSnippetService's takeSeq) and none keeps; the record notes each game
// for the death at `killedAt` (MpActor::NoteAshOn). `names`
// gets the calls' names for the line. The number of games
size_t SendAshCalls(MpActor& thrall, const std::vector<AshCallRow>& calls,
                    uint32_t shader, uint32_t pile, uint32_t commander,
                    std::chrono::steady_clock::time_point killedAt,
                    std::string& names)
{
  using Arg = std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>;
  SpSnippetObjectArgument victim;
  victim.formId = thrall.GetFormId();
  victim.type = "ObjectReference";
  SpSnippetObjectArgument pileBase;
  pileBase.formId = pile;
  pileBase.type = "Form";
  std::vector<MpActor*> games;
  for (MpActor* listener : thrall.GetActorListeners()) {
    if (listener && listener != &thrall &&
        listener->GetFormId() != commander &&
        listener->GetUserId() != Networking::InvalidUserId) {
      games.push_back(listener);
      thrall.NoteAshOn(*listener, killedAt);
    }
  }
  for (const auto& call : calls) {
    const char* cls = "Actor";
    const char* fn = "SetCriticalStage";
    uint32_t self = thrall.GetFormId();
    std::vector<Arg> args;
    switch (call.step) {
      case skymp::rules::AshStep::CriticalStage:
        args = { Arg(call.number) };
        break;
      case skymp::rules::AshStep::ShaderPlay:
        cls = "EffectShader";
        fn = "Play";
        self = shader;
        args = { Arg(victim), Arg(call.number) };
        break;
      case skymp::rules::AshStep::AlphaZero:
        fn = "SetAlpha";
        args = { Arg(0.0), Arg(true) };
        break;
      case skymp::rules::AshStep::AttachAshPile:
        fn = "AttachAshPile";
        args = { pile != 0 ? Arg(pileBase) : Arg(std::nullopt) };
        break;
      case skymp::rules::AshStep::ShaderStop:
        cls = "EffectShader";
        fn = "Stop";
        self = shader;
        args = { Arg(victim) };
        break;
      default:
        continue;
    }
    SpSnippet snippet(cls, fn, args, self);
    for (MpActor* game : games) {
      snippet.Serve(game);
    }
    names += fmt::format("{}{}.{}", names.empty() ? "" : ", ", cls, fn);
  }
  return games.size();
}
}

void MpActor::KillThrall(uint32_t commander)
{
  if (IsDead()) {
    return;
  }
  WorldState* worldState = GetParent();
  const uint32_t formId = GetFormId();
  // the raise: the spell the record's Reanimate state names (its source),
  // read ahead of the death, whose effects tick empties the record; the
  // accepted hit's spell when the record names none
  uint32_t raise = 0;
  if (worldState && HasRunningEffects()) {
    for (const auto& e :
         EffectEntriesOf(ChangeForm(), worldState->espmFiles)) {
      if (e.facts.kind == skymp::rules::EffectKind::Reanimate) {
        raise = e.facts.source;
        break;
      }
    }
  }
  if (raise == 0) {
    raise = ReanimateAcceptedSpell();
  }
  std::optional<AshScriptRead> ash;
  if (worldState && raise != 0) {
    try {
      ash = AshScriptOf(*worldState, raise);
    } catch (std::exception& e) {
      spdlog::warn("[verb:npc-fate] {:x}'s raise {:x}: its ash script "
                   "unread, the body stays: {}",
                   formId, raise, e.what());
    }
  }
  Kill(nullptr);
  if (!ash || !worldState) {
    spdlog::info("[verb:npc-fate] {:x}'s body stays where it fell, to be "
                 "raised again: its raise {:x} runs no ash script (ADR-060 "
                 "as amended)",
                 formId, raise);
    return;
  }
  const auto plan = skymp::rules::ash_plan(ash->properties);
  // vanilla's TargetIsImmune (ReanimateAshPile's OnEffectStart): a thrall
  // is a commanded actor by construction, so IsSummoned decides, the actor
  // carrying the script's ActorTypeFamiliar or ActorTypeDaedra
  for (const uint32_t keyword : { plan.familiar, plan.daedra }) {
    if (ConditionFunctions::HasKeyword::ActorHasKeyword(*this, keyword)) {
      spdlog::info("[verb:npc-fate] {:x}'s body stays: it carries {:x}, "
                   "which its raise {:x}'s ash script (effect {:x}) holds "
                   "immune (ADR-060 as amended)",
                   formId, keyword, raise, ash->effect);
      return;
    }
  }
  if (plan.calls.empty()) {
    spdlog::info("[verb:npc-fate] {:x}'s body stays: its raise {:x}'s ash "
                 "script (effect {:x}) sets AshPileCreated (ADR-060 as "
                 "amended)",
                 formId, raise, ash->effect);
    return;
  }
  // the calls by their moment, in TurnToAsh's order: the first at once, the
  // later ones on the world's timer, each looking the body up again and
  // played only on the death it followed (a body raised again, or dead
  // anew, drops them)
  std::vector<std::vector<AshCallRow>> moments;
  for (const auto& c : plan.calls) {
    if (moments.empty() || moments.back().front().atMs != c.at_ms) {
      moments.emplace_back();
    }
    moments.back().push_back(AshCallRow{ c.at_ms, c.step, c.number });
  }
  const uint32_t shader = plan.shader;
  const uint32_t pile = plan.pile;
  const uint32_t effect = ash->effect;
  const auto killedAt = std::chrono::steady_clock::now();
  // the commander's own engine ends the effect and runs the script itself
  // (this function's premise, assumed in MpActor.h), so its game draws the
  // ash too, at its present login (NoteAshOn)
  if (commander != 0) {
    auto& commanderForm = worldState->LookupFormByIdNoLoad(commander);
    if (MpActor* game = commanderForm ? commanderForm->AsActor() : nullptr) {
      NoteAshOn(*game, killedAt);
    }
  }
  for (const auto& group : moments) {
    const uint32_t atMs = group.front().atMs;
    if (atMs == 0) {
      std::string names;
      const size_t games =
        SendAshCalls(*this, group, shader, pile, commander, killedAt, names);
      spdlog::info("[verb:npc-fate] {:x} turns to ash (raise {:x}, effect "
                   "{:x} runs ReanimateAshPile), at 0 ms: {} relayed to {} "
                   "game(s) (ADR-060 as amended)",
                   formId, raise, effect, names, games);
      continue;
    }
    worldState->SetTimer(std::chrono::milliseconds(atMs))
      .Then([worldState, formId, raise, effect, shader, pile, commander,
             killedAt, atMs, group](Viet::Void) {
        auto& form = worldState->LookupFormByIdNoLoad(formId);
        MpActor* actor = form ? form->AsActor() : nullptr;
        const auto now = std::chrono::steady_clock::now();
        std::optional<std::chrono::milliseconds> died;
        if (actor) {
          died = actor->DiedAgo(now);
        }
        if (!actor || !actor->IsDead() || !died ||
            *died < std::chrono::duration_cast<std::chrono::milliseconds>(
                      now - killedAt)) {
          spdlog::info("[verb:npc-fate] {:x}'s ash at {} ms dropped: the "
                       "body stood again or died anew",
                       formId, atMs);
          return;
        }
        std::string names;
        const size_t games = SendAshCalls(*actor, group, shader, pile,
                                          commander, killedAt, names);
        spdlog::info("[verb:npc-fate] {:x} turns to ash (raise {:x}, "
                     "effect {:x} runs ReanimateAshPile), at {} ms: {} "
                     "relayed to {} game(s) (ADR-060 as amended)",
                     formId, raise, effect, atMs, names, games);
      });
  }
}

std::vector<espm::Effects::Effect> MpActor::EffectsOf(WorldState* worldState,
                                                      uint32_t source)
{
  if (!worldState || !worldState->HasEspm()) {
    return {};
  }
  const auto lookup = worldState->GetEspm().GetBrowser().LookupById(source);
  if (!lookup.rec) {
    return {};
  }
  auto effects =
    espm::Effects(lookup.rec).GetData(worldState->GetEspmCache()).effects;
  for (auto& effect : effects) {
    // an id inside a record counts against that file's masters
    effect.effectId = lookup.ToGlobalId(effect.effectId);
  }
  return effects;
}

bool MpActor::IsHostileArea(WorldState* worldState,
                            const espm::Effects::Effect& effect)
{
  if (effect.areaOfEffect == 0) {
    return false;
  }
  try {
    const auto mgef = espm::GetData<espm::MGEF>(effect.effectId, worldState);
    return mgef.data.IsFlagSet(espm::MGEF::Flags::Detrimental) ||
      mgef.data.IsFlagSet(espm::MGEF::Flags::Hostile);
  } catch (std::exception& e) {
    spdlog::warn("IsHostileArea - effect {:x}: {}", effect.effectId, e.what());
    return false;
  }
}

bool MpActor::IsConditionGated(WorldState* worldState,
                               const espm::Effects::Effect& effect)
{
  if (effect.hasConditions) {
    return true;
  }
  try {
    return espm::GetData<espm::MGEF>(effect.effectId, worldState).callsHasPerk;
  } catch (std::exception& e) {
    spdlog::warn("IsConditionGated - effect {:x}: {}", effect.effectId,
                 e.what());
    return false;
  }
}

bool MpActor::EffectConditionsHold(WorldState* worldState,
                                   const espm::Effects::Effect& effect,
                                   uint32_t source, const MpActor& victim,
                                   const MpActor& caster, bool dualCast,
                                   std::string* failedRow)
{
  if (!worldState) {
    return false;
  }
  std::vector<Condition> conditions;
  const auto& map = worldState->conditionFunctionMap;
  auto& browser = worldState->GetEspm().GetBrowser();
  // A form parameter sits in the owning record's own index space (the
  // file's masters, then itself), as the record's EFIDs do: mapped here to
  // the global id through the record, for the functions that declare one
  // (ConditionFunction::IsFormParameter,
  // Hailstone's Shatter names its MGEF as 0x030B2C7F)
  const auto mapForms = [&](Condition& condition,
                            const espm::LookupResult& owner) {
    const auto& fn = map.GetConditionFunction(condition.functionIndex);
    if (!fn || !owner.rec) {
      return;
    }
    if (fn->IsFormParameter(1)) {
      const auto raw =
        ConditionsEvaluator::ExtractParameter(condition.parameter1);
      condition.parameter1 = fmt::format("0x{:X}", owner.ToGlobalId(raw));
    }
    if (fn->IsFormParameter(2)) {
      const auto raw =
        ConditionsEvaluator::ExtractParameter(condition.parameter2);
      condition.parameter2 = fmt::format("0x{:X}", owner.ToGlobalId(raw));
    }
  };
  const auto spellRecord = browser.LookupById(source);
  for (const auto& ctda : effect.conditions) {
    auto condition = Condition::FromCtda(ctda);
    mapForms(condition, spellRecord);
    conditions.push_back(std::move(condition));
  }
  try {
    const auto mgefRecord = browser.LookupById(effect.effectId);
    const auto mgef = espm::GetData<espm::MGEF>(effect.effectId, worldState);
    for (const auto& ctda : mgef.conditions) {
      auto condition = Condition::FromCtda(ctda);
      mapForms(condition, mgefRecord);
      conditions.push_back(std::move(condition));
    }
  } catch (std::exception& e) {
    spdlog::warn("EffectConditionsHold - effect {:x}: {}; refused",
                 effect.effectId, e.what());
    return false;
  }
  if (conditions.empty()) {
    return true;
  }
  for (const auto& condition : conditions) {
    if (!map.GetConditionFunction(condition.functionIndex)) {
      // the refusal stands per hit; the line is worth once per effect and
      // function (139 of these in an hour, two per
      // tick of a stream, for riders gated on HasPerk, which the server
      // refuses by design until it holds perks), then debug
      static std::set<std::pair<uint32_t, uint16_t>> seen;
      const bool first =
        seen.insert({ effect.effectId, condition.functionIndex }).second;
      const auto line = fmt::format(
        "MpActor::EffectConditionsHold - E_CONDITION_UNKNOWN: function {} "
        "({}) on effect {:x} of {:x}, cast by {:x} at {:x}; refused ("
        "ADR-039){}",
        condition.function.empty() ? "?" : condition.function,
        condition.functionIndex, effect.effectId, source, caster.GetFormId(),
        victim.GetFormId(), first ? "; logged once, later ones at debug" : "");
      if (first) {
        spdlog::warn("{}", line);
      } else {
        spdlog::debug("{}", line);
      }
      return false;
    }
  }
  bool holds = false;
  ConditionEvaluatorContext context;
  context.damageSourceFormId = source;
  context.effectVictimFormId = victim.GetFormId();
  context.effectCasterFormId = caster.GetFormId();
  context.effectWasDualCast = dualCast;
  ConditionsEvaluator::EvaluateConditions(
    map, worldState->conditionsEvaluatorSettings,
    ConditionsEvaluatorCaller::kMagicEffect, conditions, victim, caster,
    [&](bool result, std::vector<std::string>&) { holds = result; }, context);
  if (!holds) {
    // the rows that fail, named (the pile's "refusal line naming its row"):
    // every row false on its own, in the record's order; the
    // line's first clause is kept as it was (tests and readers count it)
    const auto rows = ConditionsEvaluator::FailingRows(map, conditions, victim,
                                                       caster, context);
    if (failedRow) {
      *failedRow = rows;
    }
    spdlog::info("MpActor::EffectConditionsHold - effect {:x} of {:x} by {:x} "
                 "at {:x}: its conditions fail; not applied (ADR-039); "
                 "failing: {}",
                 effect.effectId, source, caster.GetFormId(),
                 victim.GetFormId(),
                 rows.empty() ? "no row on its own (a group)" : rows);
  }
  return holds;
}

void MpActor::ApplyEffects(uint32_t source,
                           const std::vector<espm::Effects::Effect>& effects,
                           float scale, uint32_t caster, bool stream,
                           bool dualCast, float streamSeconds, bool reached)
{
  WorldState* worldState = GetParent();
  if (!worldState || IsDead()) {
    return;
  }
  // ADR-039: another actor's effect is applied only
  // if its conditions hold for this actor; a self effect keeps the gate
  // below (ADR-029's default: the caster's own game runs it)
  std::shared_ptr<MpActor> casterActor;
  if (caster != 0 && caster != GetFormId()) {
    casterActor =
      std::dynamic_pointer_cast<MpActor>(worldState->LookupFormById(caster));
  }
  const auto& files = worldState->espmFiles;
  const BaseActorValues maxBefore = GetMaximumValues();
  auto entries = EffectEntriesOf(ChangeForm(), files);
  const size_t entriesBefore = entries.size();
  const auto modifiersBefore = EffectModifiersOf(entries);
  std::vector<MagicEffectsMessage::Effect> shownOnce;
  std::array<float, 3> deltas{};
  std::array<bool, 3> touched{};
  OtherDeltas others;
  const bool showReached = reached && stream;
  for (const auto& effect : effects) {
    if (showReached) {
      // the caster's game applied it to report the hit, so every game shows
      // it whatever the conditions read here
      if (const auto shown = EffectFactsOf(worldState, source, effect)) {
        MagicEffectsMessage::Effect once;
        once.effect = shown->effect;
        once.source = source;
        once.magnitude = shown->magnitude * scale;
        once.caster = caster;
        shownOnce.push_back(once);
      }
    }
    if (casterActor) {
      if (!EffectConditionsHold(worldState, effect, source, *this,
                                *casterActor, dualCast)) {
        continue;
      }
    } else if (IsConditionGated(worldState, effect)) {
      // a self effect, until the server evaluates its conditions: a perk's
      // extras stay out, whether the spell gates them or their own record
      continue;
    }
    auto facts = EffectFactsOf(worldState, source, effect);
    if (!facts) {
      continue;
    }
    if (streamSeconds > 0.f) {
      // a Self concentration cast: the effect runs for the cast's span at
      // its magnitude a second
      facts->duration_s = streamSeconds;
      facts->no_duration = false;
    }
    // the target's resistances take their share of a hostile effect before
    // anything is applied
    const float resisted = scale * ResistanceFactorOf(source, effect);
    const auto applied =
      skymp::rules::apply_effect(*facts, resisted, caster,
                                 stream ? skymp::rules::EffectArrival::Stream
                                        : skymp::rules::EffectArrival::Once);
    SumAttributeChanges(applied.changes, deltas, touched, pImpl->godMode,
                        GetFormId(), &others);
    if (applied.has_entry) {
      SumAttributeChanges(skymp::rules::admit_effect(entries, applied.entry),
                          deltas, touched, pImpl->godMode, GetFormId(),
                          &others);
    } else if (!applied.changes.empty() && !stream) {
      // an effect without duration: shown once (a stream's hits show
      // through the caster's figure's stream instead)
      MagicEffectsMessage::Effect once;
      once.effect = facts->effect;
      once.source = source;
      once.magnitude = facts->magnitude * resisted;
      once.caster = caster;
      shownOnce.push_back(once);
    }
  }
  // a buff replaced at the bound keeps the count but moves the sums
  const bool setChanged = entries.size() != entriesBefore ||
    EffectModifiersOf(entries) != modifiersBefore;
  auto running = RunningEffectsOf(entries, files, WallNowMs());
  EditChangeForm(
    [&](MpChangeForm& changeForm) { changeForm.runningEffects = running; });
  if (running) {
    worldState->TrackEffects(GetFormId());
  }
  // the set and its sums first, then the values: on the one ordered
  // channel, the actor's own game moves its maximum before it takes the
  // percentage, as the server did
  if (setChanged || !shownOnce.empty()) {
    SendMessageToActorListeners(MagicEffectsOf(GetIdx(), entries, shownOnce),
                                true);
  }
  ApplyAttributeDeltas(deltas, touched, maxBefore, caster);
  PayOthers(others);
}

void MpActor::AdvanceEffects(float dtSeconds)
{
  WorldState* worldState = GetParent();
  if (!worldState || !HasRunningEffects()) {
    return;
  }
  if (IsDead()) {
    // a death ends the effects; the respawn restores the attributes. Every
    // game drops them with the emptied set, so a shader played for seconds
    // left stops at the death (the
    // reanimate's look: a full thrall's runs for its record's 999 days)
    EditChangeForm(
      [&](MpChangeForm& changeForm) { changeForm.runningEffects.reset(); });
    const rust::Vec<skymp::rules::EffectEntry> none;
    SendMessageToActorListeners(MagicEffectsOf(GetIdx(), none, {}), true);
    return;
  }
  const auto& files = worldState->espmFiles;
  const BaseActorValues maxBefore = GetMaximumValues();
  auto entries = EffectEntriesOf(ChangeForm(), files);
  const size_t entriesBefore = entries.size();
  const auto changes = skymp::rules::advance_effects(entries, dtSeconds);
  auto running = RunningEffectsOf(entries, files, WallNowMs());
  EditChangeForm(
    [&](MpChangeForm& changeForm) { changeForm.runningEffects = running; });
  std::array<float, 3> deltas{};
  std::array<bool, 3> touched{};
  OtherDeltas others;
  SumAttributeChanges(changes, deltas, touched, pImpl->godMode, GetFormId(),
                      &others);
  if (entries.size() != entriesBefore) {
    // an effect ended: every game drops it (each counts the seconds down
    // itself, so a running one needs no message), before the values, as in
    // ApplyEffects
    SendMessageToActorListeners(MagicEffectsOf(GetIdx(), entries, {}), true);
  }
  ApplyAttributeDeltas(deltas, touched, maxBefore, 0);
  PayOthers(others);
}

// Absorb: each other actor's share of
// this actor's effects (an absorb's caster gains what this actor lost), on
// that actor's own values and to every game, after this actor's own; a
// caster gone or dead gains nothing, as the engine's absorb on a null actor
// does nothing (assumed from AbsorbEffect's ModifyOnUpdate, a decompile read)
void MpActor::PayOthers(
  const std::map<uint32_t,
                 std::pair<std::array<float, 3>, std::array<bool, 3>>>& gains)
{
  WorldState* worldState = GetParent();
  if (!worldState) {
    return;
  }
  for (const auto& [id, gain] : gains) {
    const auto& form = worldState->LookupFormByIdNoLoad(id);
    MpActor* other = form ? form->AsActor() : nullptr;
    if (!other || other == this || other->IsDead()) {
      continue;
    }
    const BaseActorValues maxBefore = other->GetMaximumValues();
    other->ApplyAttributeDeltas(gain.first, gain.second, maxBefore, 0);
  }
}

void MpActor::SendMagicEffectsTo(MpActor& listener)
{
  WorldState* worldState = GetParent();
  if (!worldState || !HasRunningEffects()) {
    return;
  }
  const auto entries = EffectEntriesOf(ChangeForm(), worldState->espmFiles);
  listener.SendToUser(MagicEffectsOf(GetIdx(), entries, {}), true);
}

bool MpActor::IsGodMode() const noexcept
{
  return pImpl->godMode;
}

const std::set<MpObjectReference*>& MpActor::OccupiedContainers()
  const noexcept
{
  return occupiedContainers;
}

void MpActor::MarkContainerOccupied(MpObjectReference* container,
                                    bool occupied)
{
  if (occupied) {
    occupiedContainers.insert(container);
  } else {
    occupiedContainers.erase(container);
  }
}

void MpActor::SetGodMode(bool on) noexcept
{
  pImpl->godMode = on;
}

bool MpActor::IsImmortal() const noexcept
{
  return pImpl->immortal;
}

void MpActor::SetImmortal(bool on) noexcept
{
  pImpl->immortal = on;
}

bool MpActor::HasRunningEffects() const
{
  const auto& running = ChangeForm().runningEffects;
  return running && !running->empty();
}

bool MpActor::HasRunningEffectOfType(espm::MGEF::EffectType type) const
{
  WorldState* worldState = GetParent();
  if (!worldState || !HasRunningEffects()) {
    return false;
  }
  for (const auto& e : EffectEntriesOf(ChangeForm(), worldState->espmFiles)) {
    try {
      if (espm::GetData<espm::MGEF>(e.facts.effect, worldState)
            .data.effectType == type) {
        return true;
      }
    } catch (std::exception&) {
      // a record no longer loaded is no such effect
    }
  }
  return false;
}

bool MpActor::EndRunningEffectsOfTypes(
  std::initializer_list<espm::MGEF::EffectType> types)
{
  WorldState* worldState = GetParent();
  if (!worldState || !HasRunningEffects()) {
    return false;
  }
  std::vector<uint32_t> ending;
  for (const auto& e : EffectEntriesOf(ChangeForm(), worldState->espmFiles)) {
    try {
      const auto type =
        espm::GetData<espm::MGEF>(e.facts.effect, worldState).data.effectType;
      if (std::find(types.begin(), types.end(), type) != types.end()) {
        ending.push_back(e.facts.effect);
      }
    } catch (std::exception&) {
    }
  }
  return EndRunningEffectIds(ending);
}

bool MpActor::EndRunningEffectsOfSource(uint32_t source)
{
  WorldState* worldState = GetParent();
  if (!worldState || !HasRunningEffects()) {
    return false;
  }
  std::vector<uint32_t> ending;
  for (const auto& e : EffectEntriesOf(ChangeForm(), worldState->espmFiles)) {
    if (e.facts.source == source) {
      ending.push_back(e.facts.effect);
    }
  }
  return EndRunningEffectIds(ending);
}

bool MpActor::EndRunningEffectIds(const std::vector<uint32_t>& ending)
{
  WorldState* worldState = GetParent();
  if (!worldState || ending.empty()) {
    return false;
  }
  const auto& files = worldState->espmFiles;
  auto entries = EffectEntriesOf(ChangeForm(), files);
  const BaseActorValues maxBefore = GetMaximumValues();
  const auto changes = skymp::rules::remove_effects(
    entries, rust::Slice<const uint32_t>(ending.data(), ending.size()));
  auto running = RunningEffectsOf(entries, files, WallNowMs());
  EditChangeForm(
    [&](MpChangeForm& changeForm) { changeForm.runningEffects = running; });
  std::array<float, 3> deltas{};
  std::array<bool, 3> touched{};
  SumAttributeChanges(changes, deltas, touched, pImpl->godMode);
  // the set first, then the values, as AdvanceEffects does
  SendMessageToActorListeners(MagicEffectsOf(GetIdx(), entries, {}), true);
  ApplyAttributeDeltas(deltas, touched, maxBefore, 0);
  return true;
}

namespace {
// The constant effects of a race's abilities (RACE SPLO: each an Ability
// spell of constant cast type, a Nord's Resist Frost 000AA020 above all)
// as the rule's facts, read once per race from the records: the engine
// keeps them on the actor from its first frame, the client's ActorValues
// report carries bases alone, and the server applied none of them (Hailstone).
// Empty for a race the
// records lack.
const rust::Vec<skymp::rules::EffectFacts>& RaceAbilityFactsOf(
  WorldState* worldState, uint32_t raceId)
{
  static std::unordered_map<uint32_t, rust::Vec<skymp::rules::EffectFacts>>
    cache;
  static const rust::Vec<skymp::rules::EffectFacts> none;
  if (!worldState || raceId == 0) {
    return none;
  }
  if (const auto it = cache.find(raceId); it != cache.end()) {
    return it->second;
  }
  rust::Vec<skymp::rules::EffectFacts> facts;
  try {
    const auto race = worldState->GetEspm().GetBrowser().LookupById(raceId);
    const auto raceData = espm::GetData<espm::RACE>(raceId, worldState);
    for (const auto rawSpell : raceData.spells) {
      const auto spellId = race.ToGlobalId(rawSpell);
      const auto spell = espm::GetData<espm::SPEL>(spellId, worldState);
      if (!spell.spellItem ||
          spell.spellItem->type != espm::SPEL::SpellType::Ability ||
          spell.spellItem->castType != espm::SPEL::CastType::ConstantEffect) {
        continue;
      }
      for (const auto& effect : MpActor::EffectsOf(worldState, spellId)) {
        if (auto f = EffectFactsOf(worldState, spellId, effect)) {
          facts.push_back(*f);
        }
      }
    }
  } catch (std::exception& e) {
    spdlog::warn("RaceAbilityFactsOf - race {:x}: {}", raceId, e.what());
  }
  return cache.emplace(raceId, std::move(facts)).first->second;
}
}

float MpActor::GetCurrentActorValue(espm::ActorValue av)
{
  if (av == espm::ActorValue::Health || av == espm::ActorValue::Magicka ||
      av == espm::ActorValue::Stamina) {
    const auto maximum = GetMaximumValues();
    const auto& values = GetActorValues();
    if (av == espm::ActorValue::Health) {
      return maximum.health * values.healthPercentage;
    }
    if (av == espm::ActorValue::Magicka) {
      return maximum.magicka * values.magickaPercentage;
    }
    return maximum.stamina * values.staminaPercentage;
  }
  const auto index = static_cast<int32_t>(av);
  if (index < 0 || index > 0xff) {
    return 0.f;
  }
  const auto base = GetRecordedActorValueBase(static_cast<uint8_t>(index));
  return base.value_or(0.f) + GetEffectModifier(av);
}

float MpActor::ResistanceFactorOf(uint32_t source,
                                  const espm::Effects::Effect& effect)
{
  // The engine's own resistance never runs on a player's Health, Magicka
  // or Stamina damage from another actor (the player's AddTarget refuses
  // those effects; the server's number is imposed, R0), so the server
  // applies it: only a Hostile effect is resisted (MGEF flag 0x1), a
  // spell flagged IgnoreResistance is not, Magic Resistance applies to a
  // spell's or an enchantment's effect and not to a poison's or a
  // potion's (an ALCH source), the element's own value is the MGEF's
  // ResistanceAV read on this actor, and the player's cap is 85
  // (fPlayerMaxResistance's executable default, which the masters do not
  // set: ActionListener BlockSettingsOf);
  // an NPC's cap is 100, immunity. Assumed, untraced: the
  // engine's order and cap for a dual value modifier's second value.
  WorldState* worldState = GetParent();
  if (!worldState) {
    return 1.f;
  }
  espm::MGEF::DATA mgef;
  try {
    mgef = espm::GetData<espm::MGEF>(effect.effectId, worldState).data;
  } catch (std::exception&) {
    return 1.f;
  }
  if (!mgef.IsFlagSet(espm::MGEF::Flags::Hostile)) {
    return 1.f;
  }
  bool magicResists = true;
  const auto sourceRecord =
    worldState->GetEspm().GetBrowser().LookupById(source);
  if (sourceRecord.rec && sourceRecord.rec->GetType() == "ALCH") {
    magicResists = false;
  }
  if (sourceRecord.rec && sourceRecord.rec->GetType() == "SPEL") {
    try {
      const auto spell = espm::GetData<espm::SPEL>(source, worldState);
      if (spell.spellItem &&
          (static_cast<uint32_t>(spell.spellItem->flags) &
           static_cast<uint32_t>(espm::SPEL::SpellFlags::IgnoreResistance)) !=
            0) {
        return 1.f;
      }
    } catch (std::exception&) {
    }
  }
  const float cap = IsCreatedAsPlayer() ? 85.f : 100.f;
  const float magic =
    magicResists ? GetCurrentActorValue(espm::ActorValue::MagicResist) : 0.f;
  const float element = mgef.resistValue >= 0
    ? GetCurrentActorValue(static_cast<espm::ActorValue>(mgef.resistValue))
    : 0.f;
  return skymp::rules::resistance_factor(element, magic, cap);
}

float MpActor::GetEffectModifier(espm::ActorValue av) const
{
  WorldState* worldState = GetParent();
  if (!worldState) {
    return 0.f;
  }
  const auto avIndex = static_cast<uint32_t>(av);
  // the race's constant abilities stand under every running effect
  float modifier = skymp::rules::ability_modifier(
    RaceAbilityFactsOf(worldState, GetRaceId()), avIndex);
  if (HasRunningEffects()) {
    const auto entries = EffectEntriesOf(ChangeForm(), worldState->espmFiles);
    modifier += skymp::rules::effect_modifier(entries, avIndex);
  }
  return modifier;
}

void MpActor::ApplyAttributeDeltas(const std::array<float, 3>& deltas,
                                   const std::array<bool, 3>& touched,
                                   const BaseActorValues& maxBefore,
                                   uint32_t caster)
{
  if (!touched[0] && !touched[1] && !touched[2]) {
    return;
  }
  const BaseActorValues maxAfter = GetMaximumValues();
  ActorValues values = GetChangeForm().actorValues;
  std::vector<espm::ActorValue> avs;
  // a buff's change moves the value with the maximum: the points against
  // the maximum before, the share against the maximum after
  auto move = [](float& percentage, float before, float after, float delta) {
    if (before <= 0.f || after <= 0.f) {
      return;
    }
    percentage = std::clamp((percentage * before + delta) / after, 0.f, 1.f);
  };
  if (touched[0]) {
    move(values.healthPercentage, maxBefore.health, maxAfter.health,
         deltas[0]);
    avs.push_back(espm::ActorValue::Health);
  }
  if (touched[1]) {
    move(values.magickaPercentage, maxBefore.magicka, maxAfter.magicka,
         deltas[1]);
    avs.push_back(espm::ActorValue::Magicka);
  }
  if (touched[2]) {
    move(values.staminaPercentage, maxBefore.stamina, maxAfter.stamina,
         deltas[2]);
    avs.push_back(espm::ActorValue::Stamina);
  }
  MpActor* aggressor = nullptr;
  if (caster) {
    if (const auto& form = GetParent()->LookupFormByIdNoLoad(caster)) {
      aggressor = form->AsActor();
    }
  }
  NetSetPercentages(values, aggressor, avs);
  // a buff that moved a maximum moves the figure's base in the other games
  // too (c1 drinks, c2's figure follows)
  if (maxAfter.health != maxBefore.health ||
      maxAfter.magicka != maxBefore.magicka ||
      maxAfter.stamina != maxBefore.stamina) {
    SendMaximaToListeners();
  }
}

bool MpActor::IsBothHandsWeapon(WorldState& worldState, uint32_t baseId)
{
  // Skyrim.esm EQUP 0x13f45 BothHands, the slot a two-handed weapon's
  // record names in its ETYP (its PNAM parents 0x13f43 LeftHand and 0x13f42
  // RightHand; DraugrGreatsword 0x236a5 and DraugrBow 0x302ca name it)
  constexpr uint32_t kBothHandsSlot = 0x00013f45;
  if (baseId == 0 || !worldState.HasEspm()) {
    return false;
  }
  const auto res = worldState.GetEspm().GetBrowser().LookupById(baseId);
  const auto* weap = espm::Convert<espm::WEAP>(res.rec);
  if (!weap) {
    return false;
  }
  const auto slot = weap->GetData(worldState.GetEspmCache()).equipSlotId;
  return slot != 0 && res.ToGlobalId(slot) == kBothHandsSlot;
}

Inventory::Worn MpActor::WornHand(WorldState& worldState,
                                  const Inventory::Entry& entry)
{
  // a two-hander reported worn and wornLeft, or wornLeft alone, reads Left
  // to GetWorn
  const auto worn = entry.GetWorn();
  if (worn != Inventory::Worn::Left ||
      !IsBothHandsWeapon(worldState, entry.baseId)) {
    return worn;
  }
  return Inventory::Worn::Right;
}

std::array<std::optional<Inventory::Entry>, 2> MpActor::GetEquippedWeapon()
  const
{
  std::array<std::optional<Inventory::Entry>, 2> wornEntries;
  // 0 -> left hand, 1 -> right hand; a two-hander the right's (WornHand),
  // once, so a sum over both hands counts it once
  auto& espmBrowser = GetParent()->GetEspm().GetBrowser();
  for (const auto& entry : GetEquipment().inv.entries) {
    const auto hand = WornHand(*GetParent(), entry);
    if (hand != Inventory::Worn::None) {
      espm::LookupResult res = espmBrowser.LookupById(entry.baseId);
      auto* record = espm::Convert<espm::WEAP>(res.rec);
      if (record) {
        if (hand == Inventory::Worn::Left) {
          wornEntries[0] = entry;
        }
        if (hand == Inventory::Worn::Right) {
          wornEntries[1] = entry;
        }
      }
    }
  }
  return wornEntries;
}

std::array<std::optional<Inventory::Entry>, 2> MpActor::GetEquippedScroll()
  const
{
  std::array<std::optional<Inventory::Entry>, 2> wornEntries;
  // 0 -> left hand, 1 -> right hand
  auto& espmBrowser = GetParent()->GetEspm().GetBrowser();
  for (const auto& entry : GetEquipment().inv.entries) {
    if (entry.GetWorn() != Inventory::Worn::None) {
      espm::LookupResult res = espmBrowser.LookupById(entry.baseId);
      auto* record = espm::Convert<espm::SCRL>(res.rec);
      if (record) {
        if (entry.GetWorn() == Inventory::Worn::Left) {
          wornEntries[0] = std::move(entry);
        }
        if (entry.GetWorn() == Inventory::Worn::Right) {
          wornEntries[1] = std::move(entry);
        }
      }
    }
  }
  return wornEntries;
}

std::array<std::optional<Inventory::Entry>, 2> MpActor::GetEquippedLight()
  const
{
  std::array<std::optional<Inventory::Entry>, 2> wornEntries;
  // 0 -> left hand, 1 -> right hand
  auto& espmBrowser = GetParent()->GetEspm().GetBrowser();
  for (const auto& entry : GetEquipment().inv.entries) {
    if (entry.GetWorn() != Inventory::Worn::None) {
      espm::LookupResult res = espmBrowser.LookupById(entry.baseId);
      auto* record = espm::Convert<espm::LIGH>(res.rec);
      if (record) {
        if (entry.GetWorn() == Inventory::Worn::Left) {
          wornEntries[0] = std::move(entry);
        }
        if (entry.GetWorn() == Inventory::Worn::Right) {
          wornEntries[1] = std::move(entry);
        }
      }
    }
  }
  return wornEntries;
}

std::array<std::optional<Inventory::Entry>, 2> MpActor::GetEquippedShield()
  const
{
  std::array<std::optional<Inventory::Entry>, 2> wornEntries;
  // 0 -> left hand, 1 -> right hand
  auto& espmBrowser = GetParent()->GetEspm().GetBrowser();
  auto& espmCache = GetParent()->GetEspmCache();
  constexpr uint32_t kBodShield = 0x00000200;

  for (const auto& entry : GetEquipment().inv.entries) {
    if (entry.GetWorn() != Inventory::Worn::None) {
      espm::LookupResult res = espmBrowser.LookupById(entry.baseId);
      auto* record = espm::Convert<espm::ARMO>(res.rec);
      if (record) {
        auto data = record->GetData(espmCache);
        bool isShield = false;

        if (data.bod2.present) {
          isShield = (data.bod2.bodyPartFlags & kBodShield) != 0;
        } else if (data.bodt.present) {
          isShield = (data.bodt.bodyPartFlags & kBodShield) != 0;
        } else {
          continue;
        }

        if (!isShield) {
          continue;
        }

        // In Skyrim, in the equipment data, the shield has the worn flag and
        // not the wornLeft, although it is actually in the left hand.
        if (entry.GetWorn() == Inventory::Worn::Right) {
          wornEntries[0] = std::move(entry);
        }
      }
    }
  }
  return wornEntries;
}
