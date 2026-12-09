#include "WorldState.h"
#include "EvaluateTemplate.h"
#include "FormCallbacks.h"
#include "LeveledListUtils.h"
#include "LocationalDataUtils.h"
#include "MpActor.h"
#include "MpChangeForms.h"
#include "MpObjectReference.h"
#include "condition_functions/ConditionFunctionFactory.h"
#include "libespm/ACHR.h"
#include "libespm/CELL.h"
#include "libespm/Convert.h"
#include "libespm/ECZN.h"
#include "libespm/FACT.h"
#include "libespm/GMST.h"
#include "libespm/GroupUtils.h"
#include "libespm/REFR.h"
#include "libespm/RecordFlags.h"
#include "libespm/WRLD.h"
#include "papyrus-vm/Reader.h"
#include "papyrus-vm/Utils.h"
#include "script_classes/PapyrusClassesFactory.h"
#include "script_compatibility_policies/PapyrusCompatibilityPolicyFactory.h"
#include "script_storages/IScriptStorage.h"
#include <ScopedTask.h>
#include <Timer.h>
#include <algorithm>
#include <antigo/Context.h>
#include <cctype>
#include <cmath>
#include <deque>
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <iterator>
#include <optional>
#include <save_storages/AsyncSaveStorage.h> // UpsertFailedException
#include <save_storages/ISaveStorage.h>
#include <set>
#include <thread>
#include <unordered_map>

namespace {

struct RelootTimeForTypesEntry
{
  std::string recordType;
  std::chrono::system_clock::duration time;

  Viet::Timer timer;
};
}

struct WorldState::Impl
{
  std::vector<std::optional<MpChangeForm>> changesByIdx;
  bool changesByIdxEmpty = true;

  std::shared_ptr<
    Viet::ISaveStorage<MpChangeForm, FormDesc, std::vector<FormDesc>>>
    saveStorage;
  std::shared_ptr<IScriptStorage> scriptStorage;
  bool saveStorageBusy = false;
  std::shared_ptr<VirtualMachine> vm;
  uint32_t nextId = 0xff000000;
  std::shared_ptr<IPapyrusCompatibilityPolicy> policy;
  std::unordered_map<uint32_t, MpChangeForm> changeFormsForDeferredLoad;
  // a vendor faction's merchant container (VENC, global), 0 for none
  std::unordered_map<uint32_t, uint32_t> merchantContainerOfFaction;
  // the merchants noted for each merchant container
  std::unordered_map<uint32_t, std::set<uint32_t>> merchantsOfContainer;
  // every merchant container a vendor faction of the load order names
  std::optional<std::set<uint32_t>> merchantContainers;
  bool chunkLoadingInProgress = false;
  bool formLoadingInProgress = false;
  std::vector<RelootTimeForTypesEntry> relootTimeForTypes;
  std::set<std::string> forbiddenRelootTypes;
  std::vector<std::unique_ptr<IPapyrusClassBase>> classes;
  std::array<std::shared_ptr<std::vector<uint32_t>>, 0x100>
    allFormsByModIndexCache;
  // the records LoadForm could not attach, each id once: a lookup of one the
  // loader never attaches repeats (a STAT a script call names; the hall
  // door's FX, whose MSTT the loader holds since physics
  // rung 4); GetAllForms drops each from its list
  std::set<uint32_t> attachEspmRecordFailures;
  // actors with running effects and when
  // they were last advanced
  std::set<uint32_t> actorsWithEffects;
  std::optional<std::chrono::system_clock::time_point> lastEffectsTick;
};

WorldState::WorldState()
  : worldStartTime(std::chrono::steady_clock::now())
{
  logger.reset(new spdlog::logger("empty logger"));

  pImpl.reset(new Impl);
  pImpl->policy = PapyrusCompatibilityPolicyFactory::Create(this);

  // the condition functions the server knows, from the one factory, so every
  // world carries the server's set from its construction: the unit binary's
  // PartOne as the addon's (ScampServer sets the same). An effect's
  // conditions are judged against them, and a function missing here refuses
  // the effect (ADR-039); an empty map judged every
  // function unknown
  conditionFunctionMap = ConditionFunctionFactory::CreateConditionFunctions();
}

void WorldState::Clear()
{
  forms.clear();
  grids.clear();
  formIdxManager.reset();
}

const std::chrono::steady_clock::time_point& WorldState::GetStartPoint() const
{
  return worldStartTime;
}

void WorldState::AttachEspm(espm::Loader* espm_,
                            const FormCallbacksFactory& formCallbacksFactory_)
{
  espm = espm_;
  formCallbacksFactory = formCallbacksFactory_;
  espmCache.reset(new espm::CompressedFieldsCache);
  espmFiles = EspmFileList(espm->GetFileNames(), espm->GetLightFlags());
}

void WorldState::AttachSaveStorage(
  std::shared_ptr<
    Viet::ISaveStorage<MpChangeForm, FormDesc, std::vector<FormDesc>>>
    saveStorage)
{
  spdlog::info("AttachSaveStorage - db fixes installed");

  pImpl->saveStorage = saveStorage;
}

void WorldState::AttachScriptStorage(
  std::shared_ptr<IScriptStorage> scriptStorage)
{
  pImpl->scriptStorage = scriptStorage;
}

void WorldState::AddForm(std::unique_ptr<MpForm> form, uint32_t formId,
                         bool skipChecks,
                         const MpChangeForm* optionalChangeFormToApply)
{
  if (!skipChecks && forms.find(formId) != forms.end()) {
    throw std::runtime_error(
      fmt::format("Form with id {:x} already exists", formId));
  }

  // Assign formIndex before Init
  if (auto refr = form->AsObjectReference()) {
    if (!formIdxManager) {
      formIdxManager.reset(new MakeID(FormIndex::g_invalidIdx - 1));
    }

    if (!formIdxManager->CreateID(refr->idx)) {
      throw std::runtime_error("CreateID failed");
    }

    if (refrByIdxUnreliable.size() <= refr->GetIdx()) {
      refrByIdxUnreliable.resize(refr->GetIdx() + 1, nullptr);
    }
    refrByIdxUnreliable[refr->GetIdx()] = refr;
  }

  // MpObjectReference::Init requests save for newly created forms. That's why
  // we want formIndex to be assigned before init.
  form->Init(this, formId, optionalChangeFormToApply != nullptr);

  auto it = forms.insert({ formId, std::move(form) }).first;

  if (optionalChangeFormToApply) {
    auto refr = it->second->AsObjectReference();
    if (!refr) {
      forms.erase(it); // Rollback changes due to exception
      throw std::runtime_error(
        "Unable to apply ChangeForm, cast to ObjectReference failed");
    }
    refr->ApplyChangeForm(*optionalChangeFormToApply);
  }
}

void WorldState::Tick()
{
  const auto now = std::chrono::system_clock::now();
  TickSaveStorage(now);
  TickTimers(now);
  TickEffects(now);
}

void WorldState::TrackEffects(uint32_t actorFormId)
{
  pImpl->actorsWithEffects.insert(actorFormId);
}

void WorldState::TickEffects(const std::chrono::system_clock::time_point& now)
{
  // a quarter second between advances: a running effect's steps are a
  // second's share each (wire-rules magic), and this keeps the change forms
  // the effects edit from being written every frame
  constexpr auto kEffectsTick = std::chrono::milliseconds(250);
  if (pImpl->lastEffectsTick && now - *pImpl->lastEffectsTick < kEffectsTick) {
    return;
  }
  const float dtSeconds = pImpl->lastEffectsTick
    ? std::chrono::duration<float>(now - *pImpl->lastEffectsTick).count()
    : 0.f;
  pImpl->lastEffectsTick = now;
  if (dtSeconds <= 0.f) {
    return;
  }
  // a long pause (a stalled server) counts at most two seconds, so a
  // stall does not land a poison's whole course at once
  const float dt = std::min(dtSeconds, 2.f);
  const std::vector<uint32_t> ids(pImpl->actorsWithEffects.begin(),
                                  pImpl->actorsWithEffects.end());
  for (uint32_t id : ids) {
    const auto& form = LookupFormByIdNoLoad(id);
    MpActor* actor = form ? form->AsActor() : nullptr;
    if (!actor || !actor->HasRunningEffects()) {
      pImpl->actorsWithEffects.erase(id);
      continue;
    }
    try {
      actor->AdvanceEffects(dt);
    } catch (std::exception& e) {
      spdlog::error("WorldState::TickEffects {:x} - {}", id, e.what());
    }
  }
}

void WorldState::LoadChangeForm(const MpChangeForm& changeForm,
                                const FormCallbacks& callbacks)
{
  Viet::ScopedTask<bool> task([](bool& st) { st = false; },
                              pImpl->formLoadingInProgress);
  pImpl->formLoadingInProgress = true;

  std::unique_ptr<MpObjectReference> form;

  const auto baseId = changeForm.baseDesc.ToFormId(espmFiles);
  const auto formId = changeForm.formDesc.ToFormId(espmFiles);

  std::string baseType = "STAT";
  if (espm) {
    const auto rec = espm->GetBrowser().LookupById(baseId).rec;

    if (!rec) {
      spdlog::warn("Skipping ChangeForm {:x}: unable to find base record {:x}",
                   formId, baseId);
      return;
    }
    baseType = rec->GetType().ToString();
  }

  if (espm) {
    if (!changeForm.appearanceDump.empty()) {
      simdjson::dom::parser p;
      auto res = p.parse(changeForm.appearanceDump);
      if (res.error()) {
        spdlog::warn(
          "Skipping ChangeForm {:x}: unable to parse appearanceDump", formId);
        return;
      }

      Appearance appearance;
      try {
        appearance = Appearance::FromJson(res.value());
      } catch (std::exception& e) {
        spdlog::warn("Skipping ChangeForm {:x}: Appearance::FromJson failed "
                     "on appearanceDump: {}",
                     formId, e.what());
        return;
      }

      const auto rec = espm->GetBrowser().LookupById(appearance.raceId).rec;

      if (!rec || rec->GetType().ToString() != "RACE") {
        spdlog::warn("Skipping ChangeForm {:x}: bad raceId in appearanceDump",
                     formId);
        return;
      }
    }
  }

  if (formId < 0xff000000) {
    auto it = forms.find(formId);
    if (it != forms.end()) {
      auto refr = std::dynamic_pointer_cast<MpObjectReference>(it->second);
      if (refr) {
        refr->ApplyChangeForm(changeForm);
      }
    } else {
      pImpl->changeFormsForDeferredLoad[formId] = changeForm;
    }
    return;
  }

  switch (changeForm.recType) {
    case MpChangeForm::ACHR:
      form.reset(new MpActor(LocationalData(), callbacks, baseId));
      break;
    case MpChangeForm::REFR:
      form.reset(new MpObjectReference(LocationalData(), callbacks, baseId,
                                       baseType.data()));
      break;
    default:
      throw std::runtime_error("Unknown ChangeForm type: " +
                               std::to_string(changeForm.recType));
  }

  auto formRawPtr = reinterpret_cast<MpObjectReference*>(form.get());
  AddForm(std::move(form), formId, false, &changeForm);
  auto idx = formRawPtr->GetIdx();

  // EnsureBaseContainerAdded forces saving here.
  // We do not want characters to save when they are load partially
  // This behaviour results in
  // https://github.com/skyrim-multiplayer/issue-tracker/issues/64

  // So we expect that RequestSave does nothing in this case:

  if (pImpl->changesByIdx.size() > idx &&
      pImpl->changesByIdx[idx] != std::nullopt) {
    assert(false);

    // For Release configuration we just manually remove formId from changes
    pImpl->changesByIdx[idx] = std::nullopt;
  }
}

void WorldState::RequestReloot(MpObjectReference& ref,
                               std::chrono::system_clock::duration time)
{
  auto refPtr = &ref;

  std::optional<Viet::Promise<Viet::Void>> timer;

  constexpr auto kEpsilon = std::chrono::milliseconds(1);

  for (auto& entry : pImpl->relootTimeForTypes) {
    auto diff = entry.time - time;
    if (diff < kEpsilon && diff > -kEpsilon) {
      timer = entry.timer.SetTimer(time, nullptr);
      break;
    }
  }

  if (timer == std::nullopt) {
    timer = SetTimer(time);
  }

  timer->Then([this, refPtr, formId = ref.GetFormId()](Viet::Void) {
    auto& form = LookupFormById(formId);
    auto reference = form->AsObjectReference();
    // Check if the reference is still the same, not re-created with the same
    // id for example
    if (reference && reference == refPtr) {
      reference->DoReloot();
    }
  });
}

void WorldState::RequestSave(MpObjectReference& ref)
{
  if (pImpl->formLoadingInProgress) {
    return;
  }

  auto idx = ref.GetIdx();

  [[unlikely]] if (idx == FormIndex::g_invalidIdx) {
    return spdlog::error("RequestSave {:x} - Invalid index", ref.GetFormId());
  }

  if (pImpl->changesByIdx.size() <= idx) {
    pImpl->changesByIdx.resize(idx + 1);
  }

  pImpl->changesByIdx[idx] = ref.GetChangeForm();
  pImpl->changesByIdxEmpty = false;
}

const std::shared_ptr<MpForm>& WorldState::LookupFormById(
  uint32_t formId, std::stringstream* optionalOutTrace, bool sighted)
{
  static const std::shared_ptr<MpForm> kNullForm;

  if (optionalOutTrace) {
    *optionalOutTrace << "searching for " << std::hex << formId << std::endl;
  }

  auto it = forms.find(formId);
  if (it == forms.end()) {
    if (formId < 0xff000000) {
      if (LoadForm(formId, optionalOutTrace, sighted)) {
        it = forms.find(formId);
        if (it != forms.end()) {
          if (optionalOutTrace) {
            *optionalOutTrace << "found after successful LoadForm" << std::hex
                              << formId << std::endl;
          }
          return it->second;
        }
        if (optionalOutTrace) {
          *optionalOutTrace << "not found after successful LoadForm"
                            << std::hex << formId << std::endl;
        }
        return kNullForm;
      } else {
        if (optionalOutTrace) {
          *optionalOutTrace << "LoadForm returned false " << std::hex << formId
                            << std::endl;
        }
      }
    }
    if (optionalOutTrace) {
      *optionalOutTrace << "not found " << std::hex << formId << std::endl;
    }
    return kNullForm;
  }

  if (optionalOutTrace) {
    *optionalOutTrace << "found " << std::hex << formId << std::endl;
  }
  return it->second;
}

const std::shared_ptr<MpForm>& WorldState::LookupFormByIdNoLoad(
  uint32_t formId)
{
  static const std::shared_ptr<MpForm> kNullForm;

  auto it = forms.find(formId);
  if (it == forms.end()) {
    return kNullForm;
  }

  return it->second;
}

bool WorldState::AttachEspmRecord(const espm::CombineBrowser& br,
                                  const espm::RecordHeader* record,
                                  const espm::IdMapping& mapping,
                                  std::stringstream* optionalOutTrace,
                                  bool sighted, bool recorded)
{
  auto& cache = GetEspmCache();
  // this place is a hotpath.
  // we want to use reinterpret_cast<> instead of espm::Convert<>
  // in order to reduce amount of generated assembly code
  auto* refr = reinterpret_cast<const espm::REFR*>(record);
  auto data = refr->GetData(cache);

  uint32_t baseId = espm::utils::GetMappedId(data.baseId, mapping);
  espm::LookupResult base = br.LookupById(baseId);
  if (!base.rec) {
    logger->info("baseId {} {}", baseId, static_cast<const void*>(base.rec));
    if (optionalOutTrace) {
      *optionalOutTrace << fmt::format(
        "AttachEspmRecord - base record not found {:x} \n", baseId);
    }
    return false;
  }

  espm::Type t = base.rec->GetType();
  bool isNpc = t == "NPC_";
  bool isFurniture = t == "FURN";
  bool isActivator = t == "ACTI";
  bool isMovableStatic = t == "MSTT";
  bool isDoor = t == "DOOR";
  bool isContainer = t == "CONT";
  bool isFlor = t == "FLOR" &&
    reinterpret_cast<const espm::FLOR*>(base.rec)->GetData(cache).resultItem;
  bool isTree = t == "TREE" &&
    reinterpret_cast<const espm::TREE*>(base.rec)->GetData(cache).resultItem;

  // ADR-068 rung 4 (amendment B, read 2): a REFR whose ref state is
  // recorded attaches whatever its base (an XMarker, a collision marker, a
  // talking activator a script enables), so the server holds what it
  // records; an ACHR keeps its rule, an actor's base or nothing (a leveled
  // actor's placement never attaches as an object). Since physics rung 4
  // (ADR-071) the server holds every movable static
  // (MSTT) and never its class: whether one is a world body is each seat's
  // read of its loaded 3D (the root's BSX kDynamic), and the server's kind
  // gate, listener check, step budget and tether bound what a seat says
  const bool recordedRefr = recorded && record->GetType() == "REFR";
  if (!recordedRefr && !isNpc && !isFurniture && !isActivator &&
      !isMovableStatic && !espm::utils::IsItem(t) && !isDoor && !isContainer &&
      !isFlor && !isTree) {
    if (optionalOutTrace) {
      *optionalOutTrace << fmt::format(
        "AttachEspmRecord - the server skips base type {} \n", t.ToString());
    }
    return false;
  }

  bool startsDead = false;
  if (isNpc) {
    auto* achr = reinterpret_cast<const espm::ACHR*>(record);
    // A dead placement (a Bleak Falls
    // floor body with different loot on each screen): a placement that
    // starts dead (ACHR flag 0x200) is a corpse the server owns like one it
    // killed. The record loads dead (MpActor::MarkPlacedDead after the
    // attach: no death event, no death item, no respawn), its inventory is
    // the corpse path's one roll, and every seat loots the same list.
    // Upstream skipped these ("TODO: Load dead references").
    startsDead = achr->StartsDead();
    if (startsDead && optionalOutTrace) {
      *optionalOutTrace << fmt::format(
        "AttachEspmRecord - a dead-at-start actor loads as a corpse\n");
    }
  }

  // TODO: Load disabled references
  enum
  {
    InitiallyDisabled = 0x800,
    DeletedRecord = 0x20
  };

  // a sighting (the roster) says the host's
  // engine has the actor attached and enabled, which a quest may have done
  // to a placement the files disable: the two disabled filters yield to it;
  // so does a recorded ref state (ADR-068 rung 4), whose record says
  // whether it stands enabled
  const bool initiallyDisabled = (refr->GetFlags() & InitiallyDisabled) != 0;
  if (!sighted && !recorded && initiallyDisabled) {
    if (optionalOutTrace) {
      *optionalOutTrace << fmt::format(
        "AttachEspmRecord - the server skips initially disabled references\n");
    }
    return false;
  }

  if (refr->GetFlags() & DeletedRecord) {
    if (optionalOutTrace) {
      *optionalOutTrace << fmt::format(
        "AttachEspmRecord - the server skips deleted references\n");
    }
    return false;
  }

  // a reference
  // with an enable parent (XESP) starts enabled only as its parent does (the
  // opposite under flag 1), so the child of an initially disabled marker
  // never shows in a game started from the files: Riverwood's E3 demo thief
  // 0xe93d2 under marker 0x93638. The server loaded it, both games held a
  // puppet with no 3D, and its word flapped with the cell's host. One level
  // of parents, read at load. Assumed: the flag's semantics beyond the
  // Creation Kit's description (UESP, REFR XESP); the lab's e93d2 is the
  // measured case.
  // a recorded reference attaches whatever its parent says, and starts
  // disabled as the files start it (below)
  bool disabledByParent = false;
  if (!sighted && data.enableParentId != 0) {
    const uint32_t parentId =
      espm::utils::GetMappedId(data.enableParentId, mapping);
    const espm::LookupResult parent = br.LookupById(parentId);
    if (parent.rec) {
      const bool parentDisabled =
        (parent.rec->GetFlags() & InitiallyDisabled) != 0;
      const bool opposite = (data.enableParentFlags & 1) != 0;
      disabledByParent = parentDisabled != opposite;
      if (disabledByParent && !recorded) {
        if (optionalOutTrace) {
          *optionalOutTrace << fmt::format(
            "AttachEspmRecord - the server skips a reference its enable "
            "parent {:x} disables\n",
            parentId);
        }
        return false;
      }
    }
  }

  if (!npcEnabled && isNpc) {
    if (optionalOutTrace) {
      *optionalOutTrace << fmt::format(
        "AttachEspmRecord - the server skips npcs: npcEnabled = false\n");
    }
    return false;
  }

  uint32_t formId = espm::utils::GetMappedId(record->GetId(), mapping);

  if (isNpc) {
    if (NpcSourceFilesOverriden() && !IsNpcAllowed(formId)) {
      spdlog::trace("Skip NPC loading, it is not allowed. refrId {:#x}",
                    formId);
      if (optionalOutTrace) {
        *optionalOutTrace
          << fmt::format("Skip NPC loading, it is not allowed. refrId {:#x}",
                         formId)
          << std::endl;
      }
      return false;
    }
    // upstream skipped essential, protected
    // and unique actors, the crime factions' members (0x26953) and the
    // playable races here; the bans are lifted, since the game hosting the
    // cell runs the actor under its own engine and the grant decides whose,
    // so a village's residents, its guards and the humanoid bandits load
    // under npcEnabled (dead-at-start and initially disabled stay skipped)
  }

  auto locationalData = data.loc;

  uint32_t worldOrCell =
    espm::utils::GetMappedId(GetWorldOrCell(br, record), mapping);
  if (!worldOrCell) {
    logger->error("Anomaly: refr without world/cell");
    if (optionalOutTrace) {
      *optionalOutTrace << fmt::format("Anomaly: refr without world/cell")
                        << std::endl;
    }
    return false;
  }

  if (isNpc && NpcSourceFilesOverriden()) {
    bool isInterior = false, isExterior = false,
         spawnInInterior = defaultSetting.spawnInInterior,
         spawnInExterior = defaultSetting.spawnInExterior;
    espm::LookupResult res = br.LookupById(worldOrCell);
    auto* cellRecord = espm::Convert<espm::CELL>(res.rec);
    if (cellRecord) {
      isInterior = true;
    }
    auto* worldRecord = espm::Convert<espm::WRLD>(res.rec);
    if (worldRecord) {
      isExterior = true;
    }
    uint32_t npcFileIdx = GetFileIdx(formId);
    if (npcFileIdx >= espmFiles.size()) {
      spdlog::error("NPC's idx is greater than espmFiles.size(). NPC's"
                    "formId "
                    "{:#x}, espmFiles size: {}",
                    formId, espmFiles.size());
      if (optionalOutTrace) {
        *optionalOutTrace
          << fmt::format("NPC's idx is greater than espmFiles.size(). NPC's"
                         "formId "
                         "{:#x}, espmFiles size: {}",
                         formId, espmFiles.size())
          << std::endl;
      }
      return false;
    }
    auto it = npcSettings.find(espmFiles[npcFileIdx]);
    if (it != npcSettings.end()) {
      spawnInInterior = it->second.spawnInInterior;
      spawnInExterior = it->second.spawnInExterior;
      spdlog::trace(
        "found npc setting spawnInInterior: {}, spawnInExterior: {}",
        spawnInInterior, spawnInExterior);
    } else {
      spdlog::trace("npc setting has not been found. Use default "
                    "spawnInInterior: {} and spawnInExterior: {}",
                    spawnInInterior, spawnInExterior);
    }

    if (spawnInInterior && isInterior || spawnInExterior && isExterior) {
    }

    if ((!spawnInInterior || !isInterior) &&
        (!spawnInExterior || !isExterior)) {
      spdlog::trace(
        "Unable to spawn npc because of "
        "rules applied in server settings: spawnInInterior={}, "
        "spawnInExterior={}, NPC location: exterior={}, interior={}",
        spawnInInterior, spawnInExterior, isExterior, isInterior);
      if (optionalOutTrace) {
        *optionalOutTrace
          << fmt::format(
               "Unable to spawn npc because of "
               "rules applied in server settings: spawnInInterior={}, "
               "spawnInExterior={}, NPC location: exterior={}, interior={}",
               spawnInInterior, spawnInExterior, isExterior, isInterior)
          << std::endl;
      }
      return false;
    }
  }

  if (!locationalData) {
    logger->error("Anomaly: refr without locationalData");
    if (optionalOutTrace) {
      *optionalOutTrace << fmt::format("Anomaly: refr without locationalData")
                        << std::endl;
    }
    return false;
  }

  std::optional<NiPoint3> primitiveBoundsDiv2;
  if (data.boundsDiv2) {
    primitiveBoundsDiv2 =
      NiPoint3(data.boundsDiv2[0], data.boundsDiv2[1], data.boundsDiv2[2]);
  }

  auto typeStr = t.ToString();
  std::unique_ptr<MpForm> form;
  LocationalData formLocationalData = {
    LocationalDataUtils::GetPos(locationalData),
    LocationalDataUtils::GetRot(locationalData),
    FormDesc::FromFormId(worldOrCell, espmFiles)
  };

  MpChangeFormREFR* changeForm = nullptr;
  if (!isNpc) {
    form.reset(new MpObjectReference(
      formLocationalData, formCallbacksFactory(), baseId, typeStr.data(),
      primitiveBoundsDiv2, data.primitiveType));
  } else {
    form.reset(
      new MpActor(formLocationalData, formCallbacksFactory(), baseId));
  }
  AddForm(std::move(form), formId, true, changeForm);
  if (isNpc && startsDead) {
    // after Init rolled its inventory and before any saved ChangeForm
    // applies over it (ApplyChangeForm's respawn of a dead record yields
    // to the mark); through the map, never the pointer moved into AddForm:
    // its insert drops a duplicate id and the form with it, and the first
    // cut wrote the mark into the freed actor (the Windows coverage run's
    // access violation)
    auto it = forms.find(formId);
    MpActor* actor = it != forms.end() ? it->second->AsActor() : nullptr;
    if (actor && !actor->IsPlacedDead()) {
      actor->MarkPlacedDead();
    }
  }

  // ADR-068 rung 4 (amendment B, read 2): a reference attached by its
  // record starts as the game files start it, disabled when they place it
  // initially disabled or under a parent that disables it, so its first
  // recorded call (a host's Enable of an ambush marker) moves the record
  // from the engine's own start, never a fold against an enabled read; a
  // saved record (LoadForm's deferred apply) then replaces the start
  if (recorded && !sighted && (initiallyDisabled || disabledByParent)) {
    auto it = forms.find(formId);
    if (MpObjectReference* attached =
          it != forms.end() ? it->second->AsObjectReference() : nullptr) {
      attached->MarkDisabledByFiles();
    }
  }

  // Do not TriggerFormInitEvent here, doing it later after changeForm apply

  if (optionalOutTrace) {
    *optionalOutTrace << fmt::format("AttachEspmRecord returned true")
                      << std::endl;
  }
  return true;
}

bool WorldState::LoadForm(uint32_t formId, std::stringstream* optionalOutTrace,
                          bool sighted, bool recorded)
{
  ANTIGO_CONTEXT_INIT(ctx);
  ctx.AddUnsigned(formId);

  // a record attached already (a lookup by id, a sighting or a deferred save
  // load ahead of its square's chunk) is never attached twice: the chunk load
  // the attach's own ForceSubscriptionsUpdate runs reaches the record's own
  // square, AddForm's insert then dropped the duplicate silently, leaked its
  // idx and applied the deferred ChangeForm a second time, re-entrantly
  if (forms.find(formId) != forms.end()) {
    if (optionalOutTrace) {
      *optionalOutTrace << "LoadForm - already loaded" << std::endl;
    }
    return true;
  }

  auto& br = GetEspm().GetBrowser();

  auto lookupRes = br.LookupById(formId);

  if (!lookupRes.rec) {
    return false;
  }

  auto mapping = br.GetCombMapping(lookupRes.fileIdx);

  // ADR-068 rung 4 (amendment B, read 2): a saved record that carries
  // a recorded ref state attaches its reference by its record, the held and
  // the unheld subject of a script's Enable or Disable sharing one path
  if (!recorded) {
    auto deferred = pImpl->changeFormsForDeferredLoad.find(formId);
    recorded = deferred != pImpl->changeFormsForDeferredLoad.end() &&
      deferred->second.refStateSeq.has_value();
  }

  bool attached = AttachEspmRecord(br, lookupRes.rec, *mapping,
                                   optionalOutTrace, sighted, recorded);
  if (optionalOutTrace) {
    *optionalOutTrace << "AttachEspmRecord " << (attached ? "true" : "false")
                      << std::endl;
  }

  if (!attached) {
    pImpl->attachEspmRecordFailures.insert(formId);
  } else {
    // a record a later attach by record took is no failure (GetAllForms)
    pImpl->attachEspmRecordFailures.erase(formId);
  }

  if (attached) {
    auto& refr = GetFormAt<MpObjectReference>(formId);
    auto it = pImpl->changeFormsForDeferredLoad.find(formId);
    if (it != pImpl->changeFormsForDeferredLoad.end()) {
      auto copy = it->second; // crashes without copying
      refr.ApplyChangeForm(copy);
    }

    // ADR-068 rung 4: the created items it holds go in before its
    // first create word (PartOne::AddCreatedItems)
    if (onAttach) {
      onAttach(refr);
    }

    refr.ForceSubscriptionsUpdate();
  }

  return attached;
}

void WorldState::TickSaveStorage(const std::chrono::system_clock::time_point&)
{
  if (!pImpl->saveStorage) {
    return;
  }

  try {
    pImpl->saveStorage->Tick();
  } catch (
    Viet::AsyncSaveStorage<MpChangeForm, FormDesc,
                           std::vector<FormDesc>>::UpsertFailedException& e) {
    spdlog::error(
      "TickSaveStorage - received UpsertFailedException {}, re-saving",
      e.what());

    // No SetTimer here because timers may also break in theory. we faced such
    // problems earlier
    pImpl->saveStorageBusy = false;

    auto& forms = e.GetAffectedForms();
    size_t numRequested = 0;

    for (size_t i = 0; i < forms.size(); ++i) {
      auto& changeForm = forms[i];
      if (changeForm == std::nullopt) {
        continue;
      }

      MpForm* form = LookupFormByIdx(static_cast<int>(i));
      MpObjectReference* refr = form ? form->AsObjectReference() : nullptr;
      if (!refr) {
        continue;
      }

      auto formId = changeForm->formDesc.ToFormId(espmFiles);

      if (refr->GetFormId() != formId) {
        spdlog::error("TickSaveStorage - formIds not matching {:x} <=> {:x}",
                      refr->GetFormId(), formId);
        continue;
      }

      RequestSave(*refr);
      numRequested++;
    }

    spdlog::info("TickSaveStorage - requested re-save for {} forms in buffer "
                 "with size {}",
                 numRequested, forms.size());

  } catch (std::exception& e) {
    spdlog::error(
      "TickSaveStorage - received std::exception {}, can't request re-save",
      e.what());
    pImpl->saveStorageBusy = false;
  }

  if (pImpl->saveStorageBusy) {
    return;
  }

  if (pImpl->changesByIdxEmpty) {
    return;
  }

  pImpl->saveStorageBusy = true;

  auto pImpl_ = pImpl;

  auto previousSize = pImpl->changesByIdx.size();

  try {
    pImpl->saveStorage->Upsert(std::move(pImpl->changesByIdx),
                               [pImpl_] { pImpl_->saveStorageBusy = false; });
    pImpl->changesByIdxEmpty = true;
  } catch (std::exception& e) {
    pImpl->saveStorageBusy = false;
    spdlog::error("TickSaveStorage - Upsert failed with {}", e.what());
  }

  pImpl->changesByIdx.clear();

  bool recycleSuccess =
    pImpl->saveStorage->GetRecycledChangeFormsBuffer(pImpl->changesByIdx);

  if (!recycleSuccess) {
    // Just resize to previous size, at least not to resize every RequestSave
    pImpl->changesByIdx.resize(previousSize);
  }
}

bool WorldState::FlushSaveStorage(std::chrono::milliseconds budget,
                                  size_t* requested)
{
  if (!pImpl->saveStorage) {
    if (requested) {
      *requested = 0;
    }
    return true;
  }
  size_t n = 0;
  for (auto& [formId, form] : forms) {
    MpObjectReference* refr = form ? form->AsObjectReference() : nullptr;
    if (refr && refr->HasUnsavedEdit()) {
      refr->FlushUnsavedEdit();
      ++n;
    }
  }
  if (requested) {
    *requested = n;
  }
  const auto deadline = std::chrono::steady_clock::now() + budget;
  while (true) {
    TickSaveStorage(std::chrono::system_clock::now());
    if (!pImpl->saveStorageBusy && pImpl->changesByIdxEmpty) {
      return true;
    }
    if (std::chrono::steady_clock::now() >= deadline) {
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

void WorldState::TickTimers(const std::chrono::system_clock::time_point&)
{
  timerEffects.TickTimers();
  timerRegular.TickTimers();

  for (auto& entry : pImpl->relootTimeForTypes) {
    entry.timer.TickTimers();
  }
}

void WorldState::SendPapyrusEvent(MpForm* form, const char* eventName,
                                  const VarValue* arguments,
                                  size_t argumentsCount)
{
  std::vector<VarValue> args = { arguments, arguments + argumentsCount };

  if (spdlog::should_log(spdlog::level::trace)) {
    std::vector<std::string> argsStrings(args.size());
    for (size_t i = 0; i < args.size(); ++i) {
      argsStrings[i] = args[i].ToString();
    }

    if (!strcmp(eventName, "OnTrigger")) {
      static std::once_flag g_once;
      std::call_once(g_once, [&] {
        spdlog::trace("WorldState::SendPapyrusEvent {:x} - {} [{}]",
                      form->GetFormId(), eventName,
                      fmt::join(argsStrings, ", "));
        spdlog::trace("WorldState::SendPapyrusEvent {:x} - Muting {} globally "
                      "to keep logs clear",
                      form->GetFormId(), eventName);
      });
    } else {
      spdlog::trace("WorldState::SendPapyrusEvent {:x} - {} [{}]",
                    form->GetFormId(), eventName,
                    fmt::join(argsStrings, ", "));
    }
  }

  VirtualMachine::OnEnter onEnter = [&](const StackData& stackData) {
    pImpl->policy->BeforeSendPapyrusEvent(
      form, eventName, arguments, argumentsCount,
      stackData.stackIdHolder.GetStackId());
  };
  auto& vm = GetPapyrusVm();
  return vm.SendEvent(form->ToGameObject(), eventName, args, onEnter);
}

bool WorldState::HoldsRecord(uint32_t formId) const
{
  return forms.find(formId) != forms.end() ||
    pImpl->changeFormsForDeferredLoad.count(formId) != 0;
}

std::optional<uint32_t> WorldState::RecordedVendorResetDay(
  uint32_t formId) const
{
  const auto it = forms.find(formId);
  if (it != forms.end()) {
    const MpObjectReference* refr =
      it->second ? it->second->AsObjectReference() : nullptr;
    return refr ? refr->GetVendorResetDay() : std::nullopt;
  }
  const auto deferred = pImpl->changeFormsForDeferredLoad.find(formId);
  if (deferred != pImpl->changeFormsForDeferredLoad.end()) {
    return deferred->second.vendorResetDay;
  }
  return std::nullopt;
}

uint32_t WorldState::MerchantContainerOf(uint32_t faction)
{
  const auto known = pImpl->merchantContainerOfFaction.find(faction);
  if (known != pImpl->merchantContainerOfFaction.end()) {
    return known->second;
  }
  uint32_t container = 0;
  if (HasEspm()) {
    const auto lookup = GetEspm().GetBrowser().LookupById(faction);
    if (const auto* fact = espm::Convert<espm::FACT>(lookup.rec)) {
      const uint32_t venc = fact->GetData(GetEspmCache()).merchantContainer;
      container = venc != 0 ? lookup.ToGlobalId(venc) : 0;
    }
  }
  pImpl->merchantContainerOfFaction[faction] = container;
  return container;
}

bool WorldState::IsMerchantContainer(uint32_t container)
{
  if (!HasEspm()) {
    return false;
  }
  if (!pImpl->merchantContainers) {
    auto& containers = pImpl->merchantContainers.emplace();
    auto& browser = GetEspm().GetBrowser();
    const auto byFile = browser.GetRecordsByType("FACT");
    for (size_t i = 0; i < byFile.size(); ++i) {
      const auto* mapping = browser.GetCombMapping(i);
      if (!mapping || !byFile[i]) {
        continue;
      }
      for (const auto* rec : *byFile[i]) {
        const auto* fact = espm::Convert<espm::FACT>(rec);
        if (!fact) {
          continue;
        }
        const uint32_t venc = fact->GetData(GetEspmCache()).merchantContainer;
        if (venc != 0) {
          containers.insert(espm::utils::GetMappedId(venc, *mapping));
        }
      }
    }
    spdlog::info("[verb:barter] {} merchant container(s) read from the load "
                 "order's FACT records",
                 containers.size());
  }
  return pImpl->merchantContainers->count(container) != 0;
}

void WorldState::NoteMerchantContainers(
  uint32_t merchant, const std::vector<uint32_t>& containers)
{
  for (uint32_t container : containers) {
    pImpl->merchantsOfContainer[container].insert(merchant);
  }
}

std::vector<uint32_t> WorldState::MerchantsOfContainer(
  uint32_t container) const
{
  const auto it = pImpl->merchantsOfContainer.find(container);
  if (it == pImpl->merchantsOfContainer.end()) {
    return {};
  }
  return std::vector<uint32_t>(it->second.begin(), it->second.end());
}

bool WorldState::AttachForRecord(uint32_t formId)
{
  if (forms.find(formId) != forms.end()) {
    return true;
  }
  if (!espm || formId >= 0xff000000) {
    return false;
  }
  return LoadForm(formId, nullptr, false, true);
}

// a game-file
// actor's ChangeForm the save holds waits in changeFormsForDeferredLoad
// until something loads the form (LoadChangeForm above). The chunk loader
// loads the game files' exterior placements alone, so a resident the game
// files place indoors stayed unloaded from the restore until a player's
// activation looked it up (OnActivate's LookupFormById), invisible to every
// seat while both engines ran it by their own schedules. Loaded here, it
// stands on the grid at its saved position from the first second, and every
// seat in reach gets its CreateActor with the hosted word.
void WorldState::LoadDeferredActors()
{
  if (!espm) {
    return;
  }
  std::vector<uint32_t> ids;
  for (const auto& [formId, changeForm] : pImpl->changeFormsForDeferredLoad) {
    if (changeForm.recType == MpChangeForm::ACHR && formId < 0xff000000 &&
        forms.find(formId) == forms.end()) {
      ids.push_back(formId);
    }
  }
  size_t loaded = 0;
  for (uint32_t formId : ids) {
    if (LoadForm(formId)) {
      ++loaded;
    }
  }
  if (!ids.empty()) {
    logger->info("LoadDeferredActors - {} of {} saved game-file actors loaded "
                 "onto the grid",
                 loaded, ids.size());
  }
}

const std::set<MpObjectReference*>& WorldState::GetNeighborsByPosition(
  uint32_t cellOrWorld, int16_t cellX, int16_t cellY)
{
  if (espm && !pImpl->chunkLoadingInProgress) {
    Viet::ScopedTask<bool> task([](bool& st) { st = false; },
                                pImpl->chunkLoadingInProgress);
    pImpl->chunkLoadingInProgress = true;
    for (int16_t x = cellX - 1; x <= cellX + 1; ++x) {
      for (int16_t y = cellY - 1; y <= cellY + 1; ++y) {
        LoadChunkIfNeeded(cellOrWorld, x, y);
      }
    }
  }

  auto& neighbours =
    grids[cellOrWorld].grid->GetNeighboursByPosition(cellX, cellY);
  return neighbours;
}

void WorldState::LoadChunkIfNeeded(uint32_t cellOrWorld, int16_t x, int16_t y)
{
  if (!espm) {
    return;
  }
  const bool loaded = grids[cellOrWorld].loadedChunks[x][y];
  if (loaded) {
    return;
  }
  auto& br = espm->GetBrowser();
  for (size_t i = 0; i < espmFiles.size(); ++i) {
    auto combMapping = br.GetCombMapping(i);
    auto rawMapping = br.GetRawMapping(i);
    uint32_t mappedCellOrWorld =
      espm::utils::GetMappedId(cellOrWorld, *rawMapping);
    auto records = br.GetRecordsAtPos(mappedCellOrWorld, x, y);
    for (auto rec : *records[i]) {
      auto mappedId = espm::utils::GetMappedId(rec->GetId(), *combMapping);
      assert(mappedId < 0xff000000);
      LoadForm(mappedId);
    }
  }
  // Do not keep a "loaded" reference across LoadForm: it would be
  // invalidated
  grids[cellOrWorld].loadedChunks[x][y] = true;
}

void WorldState::LoadChunksAround(uint32_t cellOrWorld, int16_t x, int16_t y,
                                  int16_t radius)
{
  if (!espm || pImpl->chunkLoadingInProgress) {
    return;
  }
  Viet::ScopedTask<bool> task([](bool& st) { st = false; },
                              pImpl->chunkLoadingInProgress);
  pImpl->chunkLoadingInProgress = true;
  for (int16_t dx = -radius; dx <= radius; ++dx) {
    for (int16_t dy = -radius; dy <= radius; ++dy) {
      LoadChunkIfNeeded(cellOrWorld, static_cast<int16_t>(x + dx),
                        static_cast<int16_t>(y + dy));
    }
  }
}

std::vector<uint32_t> WorldState::LoadedFormIds(uint32_t modIndex) const
{
  std::vector<uint32_t> ids;
  for (const auto& p : forms) {
    if ((p.first >> 24) == modIndex) {
      ids.push_back(p.first);
    }
  }
  return ids;
}

std::shared_ptr<std::vector<uint32_t>> WorldState::GetAllForms(
  uint32_t modIndex)
{
  if (modIndex >= std::size(pImpl->allFormsByModIndexCache)) {
    spdlog::error("WorldState::GetAllForms - Invalid mod index {}", modIndex);
    return nullptr;
  }

  auto& resCache = pImpl->allFormsByModIndexCache[modIndex];

  if (!resCache) {
    // Deduplicate form IDs
    // TODO: Consider cleaning changeFormsForDeferredLoad after adding a form
    // so we don't need de-duplicate in runtime
    std::unordered_set<uint32_t> formIds;
    for (const auto& p : forms) {
      if ((p.first >> 24) == modIndex) {
        formIds.insert(p.first);
      }
    }
    for (const auto& p : pImpl->changeFormsForDeferredLoad) {
      if ((p.first >> 24) == modIndex) {
        formIds.insert(p.first);
      }
    }

    for (auto failedToAttachFormId : pImpl->attachEspmRecordFailures) {
      formIds.erase(failedToAttachFormId);
    }

    resCache =
      std::make_shared<std::vector<uint32_t>>(formIds.begin(), formIds.end());
  }

  return resCache;
}

MpForm* WorldState::LookupFormByIdx(int idx)
{
  if (formIdxManager) {
    if (idx >= 0 && idx < refrByIdxUnreliable.size()) {
      auto refr = refrByIdxUnreliable[idx];
      if (refr && refr->GetIdx() == idx) {
        return refr;
      }
    }
  }
  return nullptr;
}

espm::Loader& WorldState::GetEspm() const
{
  if (!espm) {
    throw std::runtime_error("No espm attached");
  }
  return *espm;
}

bool WorldState::HasEspm() const
{
  return !!espm;
}

espm::CompressedFieldsCache& WorldState::GetEspmCache()
{
  if (!espmCache) {
    throw std::runtime_error("No espm cache found");
  }
  return *espmCache;
}

IScriptStorage* WorldState::GetScriptStorage() const
{
  return pImpl->scriptStorage.get();
}

struct LazyState
{
  std::shared_ptr<PexScript> pex;
  std::vector<uint8_t> pexBin;

  // With Papyrus hotreload enabled, this variable hold references to
  // previous versions of pex files. This prevents the invalidation of
  // string/identifier types of VarValue
  std::vector<std::shared_ptr<PexScript>> oldPexHolder;
};

PexScript::Lazy CreatePexScriptLazy(
  const CIString& required, std::shared_ptr<IScriptStorage> scriptStorage,
  std::shared_ptr<spdlog::logger> logger, bool enableHotReload)
{
  auto lazyState = std::make_shared<LazyState>();

  PexScript::Lazy lazy;
  lazy.source = required.data();
  lazy.fn = [lazyState, scriptStorage, required, logger, enableHotReload]() {
    if (enableHotReload) {
      auto requiredPex = scriptStorage->GetScriptPex(required.data());
      if (requiredPex != lazyState->pexBin) {
        lazyState->oldPexHolder.push_back(lazyState->pex);
        lazyState->pex.reset();
        lazyState->pexBin = requiredPex;
        logger->info("Papyrus script {} has been reloaded", required);
      }
    }

    if (!lazyState->pex) {
      auto requiredPex = scriptStorage->GetScriptPex(required.data());
      if (requiredPex.empty()) {
        throw std::runtime_error(
          "'" + std::string({ required.begin(), required.end() }) +
          "' is listed but failed to "
          "load from the storage");
      }
      auto pexStructure = Reader({ requiredPex }).GetSourceStructures();
      lazyState->pex = pexStructure[0];
    }
    return lazyState->pex;
  };

  return lazy;
}

VirtualMachine& WorldState::GetPapyrusVm()
{
  if (!pImpl->vm) {
    std::vector<PexScript::Lazy> pexStructures;
    std::vector<std::string> scriptNames;

    auto scriptStorage = pImpl->scriptStorage;
    if (!scriptStorage) {
      logger->error("Required scriptStorage to be non-null");
      pImpl->vm.reset(
        new VirtualMachine(std::vector<std::shared_ptr<PexScript>>()));
      return *pImpl->vm;
    }

    auto& scripts = scriptStorage->ListScripts(false);
    for (auto& required : scripts) {
      auto lazy = CreatePexScriptLazy(required, scriptStorage, this->logger,
                                      this->isPapyrusHotReloadEnabled);
      pexStructures.push_back(lazy);
    }

    if (!pexStructures.empty()) {
      pImpl->vm.reset(new VirtualMachine(pexStructures));

      pImpl->vm->SetMissingScriptHandler(
        [scriptStorage, this](std::string className) {
          std::optional<PexScript::Lazy> result;

          CIString classNameCi = { className.begin(), className.end() };
          if (scriptStorage->ListScripts(true).count(classNameCi)) {
            result =
              CreatePexScriptLazy(classNameCi, scriptStorage, this->logger,
                                  this->isPapyrusHotReloadEnabled);
          }
          return result;
        });

      pImpl->classes =
        PapyrusClassesFactory::CreateAndRegister(*pImpl->vm, pImpl->policy);
    }
  }

  return *pImpl->vm;
}

const std::set<uint32_t>& WorldState::GetActorsByProfileId(
  int32_t profileId) const
{
  static const std::set<uint32_t> kEmptySet;

  auto it = actorIdByProfileId.find(profileId);
  if (it == actorIdByProfileId.end()) {
    return kEmptySet;
  }
  return it->second;
}

const std::set<uint32_t>& WorldState::GetActorsByPrivateIndexedProperty(
  const std::string& privateIndexedPropertyMapKey) const
{
  static const std::set<uint32_t> kEmptySet;

  auto it = actorIdByPrivateIndexedProperty.find(privateIndexedPropertyMapKey);
  if (it == actorIdByPrivateIndexedProperty.end()) {
    return kEmptySet;
  }
  return it->second;
}

std::string WorldState::MakePrivateIndexedPropertyMapKey(
  const std::string& propertyName, const std::string& propertyValueStringified)
{
  return propertyName + '=' + propertyValueStringified;
}

uint32_t WorldState::GenerateFormId()
{
  while (LookupFormById(pImpl->nextId)) {
    ++pImpl->nextId;
  }
  return pImpl->nextId++;
}

void WorldState::SetRelootTime(const std::string& recordType,
                               std::chrono::system_clock::duration time)
{
  auto it = std::find_if(pImpl->relootTimeForTypes.begin(),
                         pImpl->relootTimeForTypes.end(),
                         [&recordType](const RelootTimeForTypesEntry& entry) {
                           return entry.recordType == recordType;
                         });

  if (it != pImpl->relootTimeForTypes.end()) {
    it->time = time;
  } else {
    pImpl->relootTimeForTypes.push_back({ recordType, time });
  }
}

std::optional<std::chrono::system_clock::duration> WorldState::GetRelootTime(
  const std::string& recordType) const
{
  auto it = std::find_if(pImpl->relootTimeForTypes.begin(),
                         pImpl->relootTimeForTypes.end(),
                         [&recordType](const RelootTimeForTypesEntry& entry) {
                           return entry.recordType == recordType;
                         });

  if (it == pImpl->relootTimeForTypes.end()) {
    return std::nullopt;
  }
  return it->time;
}

bool WorldState::HasKeyword(uint32_t baseId, const char* keyword)
{
  auto lookupRes = GetEspm().GetBrowser().LookupById(baseId);

  if (!lookupRes.rec) {
    return false;
  }

  const auto keywordIds = lookupRes.rec->GetKeywordIds(GetEspmCache());

  for (auto keywordId : keywordIds) {
    auto keywordIdGlobal = lookupRes.ToGlobalId(keywordId);
    auto rec = GetEspm().GetBrowser().LookupById(keywordIdGlobal).rec;
    if (rec && !Utils::stricmp(rec->GetEditorId(GetEspmCache()), keyword)) {
      return true;
    }
  }

  return false;
}

bool WorldState::NpcSourceFilesOverriden() const noexcept
{
  return !npcSettings.empty() || defaultSetting.overriden;
}

bool WorldState::IsNpcAllowed(uint32_t refrId) const noexcept
{
  if (npcSettings.empty() && defaultSetting.overriden) {
    return true;
  }
  uint32_t npcFileIdx = GetFileIdx(refrId);
  for (const auto& [fileName, _] : npcSettings) {
    auto it = std::find(espmFiles.begin(), espmFiles.end(), fileName);
    if (it == espmFiles.end()) {
      return false;
    }
    auto idx = std::distance(espmFiles.begin(), it);
    if (npcFileIdx == idx) {
      return true;
    }
  }
  return false;
}

// the load order position of the file a form belongs to (light plugins
// numbered as the engine numbers them); past the last file for none
uint32_t WorldState::GetFileIdx(uint32_t formId) const noexcept
{
  const int position = FormDesc::FilePosition(formId, espmFiles);
  return position < 0 ? static_cast<uint32_t>(espmFiles.size())
                      : static_cast<uint32_t>(position);
}

void WorldState::SetNpcSettings(
  std::unordered_map<std::string, NpcSettingsEntry>&& settings)
{
  npcSettings = settings;
}

bool WorldState::RemoveTimer(uint32_t timerId)
{
  return timerRegular.RemoveTimer(timerId);
}

bool WorldState::RemoveEffectTimer(uint32_t timerId)
{
  return timerEffects.RemoveTimer(timerId);
}

void WorldState::SetForbiddenRelootTypes(const std::set<std::string>& types)
{
  pImpl->forbiddenRelootTypes = types;
}

void WorldState::SetEnableConsoleCommandsForAllSetting(bool enable)
{
  enableConsoleCommandsForAll = enable;
}

bool WorldState::IsRelootForbidden(std::string type) const noexcept
{
  return pImpl->forbiddenRelootTypes.find(type) !=
    pImpl->forbiddenRelootTypes.end();
}

bool WorldState::HasEspmFile(std::string_view filename) const noexcept
{
  return std::find(espmFiles.begin(), espmFiles.end(), filename) !=
    espmFiles.end();
}

std::optional<uint32_t> WorldState::CellOf(uint32_t cellOrWorld,
                                           const NiPoint3& pos) const
{
  if (!espm) {
    return std::nullopt;
  }
  const auto& browser = espm->GetBrowser();
  const auto res = browser.LookupById(cellOrWorld);
  if (!res.rec) {
    return std::nullopt;
  }
  if (res.rec->GetType() == espm::CELL::kType) {
    return cellOrWorld;
  }
  if (res.rec->GetType() != espm::WRLD::kType) {
    return std::nullopt;
  }
  // the exterior cell at the grid square: 4096 units a side, counted from
  // the world's origin, so negative positions floor (the engine's grid, and
  // GetParentCell's reading)
  const auto gridX = static_cast<int16_t>(std::floor(pos.x / 4096.f));
  const auto gridY = static_cast<int16_t>(std::floor(pos.y / 4096.f));
  const auto cell = browser.FindExteriorCell(cellOrWorld, gridX, gridY);
  if (!cell.rec) {
    return std::nullopt;
  }
  return cell.ToGlobalId(cell.rec->GetId());
}

// The zone the engine finds for a reference: its own (ExtraEncounterZone,
// from its XEZN), else its cell's, else, outdoors, its worldspace's, the
// order TESObjectCELL::GetOwner walks for a cell (CommonLibSSE-NG
// src/RE/T/TESObjectCELL.cpp:88-96)
std::optional<EncounterZoneLevels> WorldState::EncounterZoneOf(
  uint32_t refId, uint32_t cellOrWorld, const NiPoint3& pos) const
{
  if (!espm) {
    return std::nullopt;
  }
  const auto& browser = espm->GetBrowser();
  espm::CompressedFieldsCache cache;
  const auto zoneOf =
    [&](const espm::LookupResult& from,
        uint32_t localZoneId) -> std::optional<EncounterZoneLevels> {
    if (localZoneId == 0) {
      return std::nullopt;
    }
    const uint32_t zoneId = from.ToGlobalId(localZoneId);
    const auto* zone =
      espm::Convert<espm::ECZN>(browser.LookupById(zoneId).rec);
    if (!zone) {
      return std::nullopt;
    }
    const auto data = zone->GetData(cache);
    return EncounterZoneLevels{ zoneId, data.minLevel, data.flags,
                                data.maxLevel };
  };
  if (refId < 0xff000000) {
    const auto ref = browser.LookupById(refId);
    if (ref.rec &&
        (ref.rec->GetType() == espm::REFR::kType ||
         ref.rec->GetType() == espm::ACHR::kType)) {
      const auto data =
        reinterpret_cast<const espm::REFR*>(ref.rec)->GetData(cache);
      if (auto zone = zoneOf(ref, data.encounterZoneId)) {
        return zone;
      }
    }
  }
  if (const auto cellId = CellOf(cellOrWorld, pos)) {
    const auto cell = browser.LookupById(*cellId);
    if (const auto* record = espm::Convert<espm::CELL>(cell.rec)) {
      if (auto zone = zoneOf(cell, record->GetData(cache).encounterZoneId)) {
        return zone;
      }
    }
  }
  const auto world = browser.LookupById(cellOrWorld);
  if (const auto* record = espm::Convert<espm::WRLD>(world.rec)) {
    return zoneOf(world, record->GetData(cache).encounterZoneId);
  }
  return std::nullopt;
}

uint16_t WorldState::RollLevelAt(uint32_t refId, uint32_t cellOrWorld,
                                 const NiPoint3& pos,
                                 uint16_t loaderLevel) const
{
  const auto zone = EncounterZoneOf(refId, cellOrWorld, pos);
  return zone ? ZoneRollLevel(loaderLevel, *zone) : loaderLevel;
}

std::optional<uint32_t> WorldState::CellOf(const MpObjectReference& ref) const
{
  return CellOf(ref.GetCellOrWorld().ToFormId(espmFiles), ref.GetPos());
}

namespace {
// the permit: a restricted race's
// form id in the server's load order, plugin names compared as the engine
// compares them (case-insensitively), light plugins numbered as the engine
// numbers them (FormDesc::ToFormId's EspmFileList overload, ADR-043); 0 for
// a plugin the server does not load, which ToFormId would throw on
uint32_t RaceIdInLoadOrder(const FormDesc& race, const EspmFileList& files)
{
  const auto same = [&](const std::string& file) {
    return file.size() == race.file.size() &&
      std::equal(file.begin(), file.end(), race.file.begin(),
                 [](char a, char b) {
                   return std::tolower(static_cast<unsigned char>(a)) ==
                     std::tolower(static_cast<unsigned char>(b));
                 });
  };
  const auto it = std::find_if(files.begin(), files.end(), same);
  if (it == files.end()) {
    static std::set<std::string> warned;
    if (!files.empty() && warned.insert(race.file).second) {
      spdlog::warn("[verb:character-creation] restrictedRaces names {}:{}, a "
                   "plugin the server does not load; it restricts nothing",
                   race.shortFormId, race.file);
    }
    return 0;
  }
  return FormDesc(race.shortFormId, *it).ToFormId(files);
}
}

std::vector<uint32_t> WorldState::RestrictedRaceIds() const
{
  std::vector<uint32_t> ids;
  for (const auto& [race, profiles] : restrictedRaces) {
    if (const auto id = RaceIdInLoadOrder(race, espmFiles)) {
      ids.push_back(id);
    }
  }
  return ids;
}

std::vector<uint32_t> WorldState::PermittedRaceIds(int32_t profileId) const
{
  std::vector<uint32_t> ids;
  for (const auto& [race, profiles] : restrictedRaces) {
    if (std::find(profiles.begin(), profiles.end(), profileId) ==
        profiles.end()) {
      continue;
    }
    if (const auto id = RaceIdInLoadOrder(race, espmFiles)) {
      ids.push_back(id);
    }
  }
  return ids;
}

MpActor* WorldState::HostOf(const MpObjectReference& ref)
{
  if (!cellHostOf && !simulatorOf) {
    return nullptr;
  }
  const auto cell = CellOf(ref);
  if (!cell) {
    return nullptr;
  }
  const uint32_t host =
    simulatorOf ? simulatorOf(ref.GetFormId(), *cell) : cellHostOf(*cell);
  if (!host) {
    return nullptr;
  }
  const auto& form = LookupFormByIdNoLoad(host);
  return form ? form->AsActor() : nullptr;
}

bool WorldState::IsInteriorCell(uint32_t cellOrWorld)
{
  if (!espm) {
    return false;
  }
  const auto res = espm->GetBrowser().LookupById(cellOrWorld);
  if (!res.rec || res.rec->GetType() != espm::CELL::kType) {
    return false;
  }
  const auto* cellRecord = espm::Convert<espm::CELL>(res.rec);
  return cellRecord &&
    (cellRecord->GetData(GetEspmCache()).flags & espm::CELL::Interior) != 0;
}

bool WorldState::IsPersistentReference(uint32_t formId)
{
  if (!espm || formId >= 0xff000000) {
    return false;
  }
  const auto res = espm->GetBrowser().LookupById(formId);
  if (!res.rec) {
    return false;
  }
  return (res.rec->GetFlags() & espm::RecordFlags::PersistentReference) != 0;
}
