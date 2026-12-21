#include "MpObjectReference.h"
#include "ChangeFormGuard.h"
#include "EvaluateTemplate.h"
#include "FormCallbacks.h"
#include "GetWeightFromRecord.h"
#include "Inventory.h"
#include "LeveledListUtils.h"
#include "LocationalDataUtils.h"
#include "MathUtils.h"
#include "MessageBase.h"
#include "MpActor.h"
#include "MpChangeForms.h"
#include "MsgType.h"
#include "PlayerRelations.h"
#include "Primitive.h"
#include "ScriptVariablesHolder.h"
#include "UpdatePropertyMessage.h"
#include "WorldState.h"
#include "gamemode_events/ActivateEvent.h"
#include "gamemode_events/PutItemEvent.h"
#include "gamemode_events/TakeItemEvent.h"
#include "libespm/CompressedFieldsCache.h"
#include "libespm/Convert.h"
#include "libespm/FURN.h"
#include "libespm/GroupUtils.h"
#include "libespm/Utils.h"
#include "papyrus-vm/Reader.h"
#include "papyrus-vm/Utils.h" // stricmp
#include "papyrus-vm/VirtualMachine.h"
#include "script_objects/EspmGameObject.h"
#include "script_storages/IScriptStorage.h"
#include "wire_bridge_cxx/rules.h"
#include <ScopedTask.h>
#include <TimeUtils.h>
#include <algorithm>
#include <antigo/Context.h>
#include <antigo/ResolvedContext.h>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <string>
#include <tuple>

#include "LockPromptMessage.h"
#include "OpenContainerMessage.h"
#include "SetInventoryMessage.h"
#include "SpSnippet.h"

#include "script_classes/PapyrusObjectReference.h" // kOriginalNameExpression

constexpr uint32_t kPlayerCharacterLevel = 1;

UpdatePropertyMessage MpObjectReference::CreatePropertyMessage_(
  MpObjectReference* self, const char* name, const std::string& valueDump)
{
  return PreparePropertyMessage_(self, name, valueDump);
}

UpdatePropertyMessage MpObjectReference::PreparePropertyMessage_(
  MpObjectReference* self, const char* name, const std::string& valueDump)
{
  UpdatePropertyMessage res;

  std::string baseRecordType;

  auto& loader = self->GetParent()->GetEspm();
  auto base = loader.GetBrowser().LookupById(GetBaseId());
  if (base.rec) {
    baseRecordType = base.rec->GetType().ToString();
  }

  res.idx = self->GetIdx();
  res.propName = name;
  res.refrId = self->GetFormId();
  res.dataDump = valueDump;

  // See 'perf: improve game framerate #1186'
  // Client needs to know if it is DOOR or not,
  // and whether a game-file id is an actor's (NPC_), whose properties reach
  // its form model like a copy's; without the type the client takes the id
  // for a plain engine reference and keeps only inventory, isOpen,
  // isHarvested and disabled, so the hosted word of a handoff never arrived
  // (a grant of Riverwood left Sigrid's
  // AI off on every screen). A server-made actor's id (0xff...) needs no
  // type: the client binds every such id to its model (RespawnTest's shape
  // kept for players)
  if (baseRecordType == "DOOR" ||
      (baseRecordType == "NPC_" && self->GetFormId() < 0xff000000)) {
    res.baseRecordType = baseRecordType;
  }

  return res;
}

// TODO: de-duplicate code of
// OccupantDisableEventSink/OccupantDisableEventSink, the only difference is
// base classes

class OccupantDestroyEventSink : public MpActor::DestroyEventSink
{
public:
  OccupantDestroyEventSink(WorldState& wst_,
                           MpObjectReference* untrustedRefPtr_)
    : wst(wst_)
    , untrustedRefPtr(untrustedRefPtr_)
    , refId(untrustedRefPtr_->GetFormId())
  {
  }

  void BeforeDestroy(MpActor& actor) override
  {
    if (!RefStillValid()) {
      return;
    }

    if (untrustedRefPtr->occupant == &actor) {
      untrustedRefPtr->SetOpen(false);
      untrustedRefPtr->occupant = nullptr;
    }
    // the set alone here; the sink's own removal waits for a
    // normal way out, so nothing frees this object under its callback
    untrustedRefPtr->barterMerchants.erase(&actor);
    if (untrustedRefPtr->containerOccupants.erase(&actor) &&
        untrustedRefPtr->containerOccupants.empty()) {
      untrustedRefPtr->SetOpen(false);
    }
  }

private:
  bool RefStillValid() const
  {
    return untrustedRefPtr == wst.LookupFormById(refId).get();
  }

  WorldState& wst;
  MpObjectReference* const untrustedRefPtr;
  const uint32_t refId;
};

class OccupantDisableEventSink : public MpActor::DisableEventSink
{
public:
  OccupantDisableEventSink(WorldState& wst_,
                           MpObjectReference* untrustedRefPtr_)
    : wst(wst_)
    , untrustedRefPtr(untrustedRefPtr_)
    , refId(untrustedRefPtr_->GetFormId())
  {
  }

  void BeforeDisable(MpActor& actor) override
  {
    if (!RefStillValid()) {
      return;
    }

    if (untrustedRefPtr->occupant == &actor) {
      untrustedRefPtr->SetOpen(false);
      untrustedRefPtr->occupant = nullptr;
    }
    untrustedRefPtr->barterMerchants.erase(&actor);
    if (untrustedRefPtr->containerOccupants.erase(&actor) &&
        untrustedRefPtr->containerOccupants.empty()) {
      untrustedRefPtr->SetOpen(false);
    }
  }

private:
  bool RefStillValid() const
  {
    return untrustedRefPtr == wst.LookupFormById(refId).get();
  }

  WorldState& wst;
  MpObjectReference* const untrustedRefPtr;
  const uint32_t refId;
};

namespace {
std::pair<int16_t, int16_t> GetGridPos(const NiPoint3& pos) noexcept
{
  return { int16_t(pos.x / 4096), int16_t(pos.y / 4096) };
}
}

struct AnimGraphHolder
{
  AnimGraphHolder() { boolVariables.fill(false); }

  std::array<bool, static_cast<size_t>(AnimationVariableBool::kNumVariables)>
    boolVariables;
};

struct ScriptState
{
  std::map<std::string, std::shared_ptr<ScriptVariablesHolder>> varHolders;
};

struct PrimitiveData
{
  NiPoint3 boundsDiv2;
  GeoProc::GeoPolygonProc polygonProc;
  // libespm REFR XPRM type: 2 is a sphere, judged by distance; the rest by
  // the box the vertices make (a rotated
  // box of the sphere's extents reaches 2,920 units on its diagonals where
  // the engine's sphere fires at 2,065)
  uint32_t type = 0;
};

struct MpObjectReference::Impl
{
public:
  bool onInitEventSent = false;
  bool scriptsInited = false;
  std::unique_ptr<ScriptState> scriptState;
  AnimGraphHolder animGraphHolder;
  std::optional<PrimitiveData> primitive;
  bool teleportFlag = false;
  bool setPropertyCalled = false;
};

namespace {
ChangeFormGuard::Mode MakeMode(bool isLocationSaveNeeded,
                               SetPosMode setPosMode)
{
  if (isLocationSaveNeeded) {
    return ChangeFormGuard::Mode::RequestSave;
  }

  switch (setPosMode) {
    case SetPosMode::CalledByUpdateMovement:
      return ChangeFormGuard::Mode::Deferred;
    case SetPosMode::Other:
      return ChangeFormGuard::Mode::RequestSave;
    default:
      spdlog::critical("Invalid SetPosMode");
      std::terminate();
      return ChangeFormGuard::Mode::RequestSave;
  }
}

MpChangeForm MakeChangeForm(const LocationalData& locationalData)
{
  MpChangeForm changeForm;
  changeForm.position = locationalData.pos;
  changeForm.angle = locationalData.rot;
  changeForm.worldOrCellDesc = locationalData.cellOrWorldDesc;
  return changeForm;
}
}

MpObjectReference::MpObjectReference(
  const LocationalData& locationalData_, const FormCallbacks& callbacks_,
  uint32_t baseId_, std::string baseType_,
  std::optional<NiPoint3> primitiveBoundsDiv2, uint32_t primitiveType)
  : callbacks(new FormCallbacks(callbacks_))
  , baseId(baseId_)
  , baseType(baseType_)
  , ChangeFormGuard(MakeChangeForm(locationalData_), this)
{
  pImpl.reset(new Impl);
  asObjectReference = this;

  if (primitiveBoundsDiv2)
    SetPrimitive(*primitiveBoundsDiv2, primitiveType);
}

const NiPoint3& MpObjectReference::GetPos() const
{
  return ChangeForm().position;
}

const NiPoint3& MpObjectReference::GetAngle() const
{
  return ChangeForm().angle;
}

const FormDesc& MpObjectReference::GetCellOrWorld() const
{
  return ChangeForm().worldOrCellDesc;
}

const uint32_t& MpObjectReference::GetBaseId() const
{
  return baseId;
}

const std::string& MpObjectReference::GetBaseType() const
{
  return baseType;
}

const Inventory& MpObjectReference::GetInventory() const
{
  return ChangeForm().inv;
}

bool MpObjectReference::CarriesItemRows() const
{
  const std::string& type = GetBaseType();
  return type.size() == 4 && espm::utils::IsItem(espm::Type(type.c_str())) &&
    !GetInventory().IsEmpty();
}

void MpObjectReference::SetCarriedRows(const Inventory& rows)
{
  SetInventory(rows);
  SendMessageToActorListeners(
    CreatePropertyMessage_(this, "inventory", rows.ToJson().dump()), true);
}

bool MpObjectReference::HasRecordedInventory() const
{
  // baseContainerAdded is set by every write of the record (SetInventory,
  // AddItem, AddItems, EnsureBaseContainerAdded), so it is the record's mark
  return GetBaseType() == "CONT" && ChangeForm().baseContainerAdded;
}

bool MpObjectReference::PoseRecorded() const
{
  // the record's own float rounding through a save and a load, far under
  // any move a seat records (a sample's dead band is 2 units and 2 degrees,
  // the client's SAMPLE_UNITS and SAMPLE_DEGREES)
  constexpr float kUnits = 0.01f;
  constexpr float kDegrees = 0.01f;
  auto worldState = GetParent();
  if (!worldState || !worldState->HasEspm() || !IsEspmForm()) {
    return true;
  }
  const auto lookupRes =
    worldState->GetEspm().GetBrowser().LookupById(GetFormId());
  const auto refr = espm::Convert<espm::REFR>(lookupRes.rec);
  if (!refr) {
    return true;
  }
  const auto data = refr->GetData(worldState->GetEspmCache());
  if (!data.loc) {
    return true;
  }
  const NiPoint3& placed = LocationalDataUtils::GetPos(data.loc);
  if ((GetPos() - placed).Length() > kUnits) {
    return true;
  }
  // the turn compared within one turn (a script's SetAngle may stand past
  // 360, the same angle; SendPropRecord's fmod)
  const NiPoint3 turned = LocationalDataUtils::GetRot(data.loc);
  const auto& angle = GetAngle();
  return std::abs(std::remainder(angle.x - turned.x, 360.f)) > kDegrees ||
    std::abs(std::remainder(angle.y - turned.y, 360.f)) > kDegrees ||
    std::abs(std::remainder(angle.z - turned.z, 360.f)) > kDegrees;
}

const bool& MpObjectReference::IsHarvested() const
{
  return ChangeForm().isHarvested;
}

const bool& MpObjectReference::IsOpen() const
{
  return ChangeForm().isOpen;
}

const bool& MpObjectReference::IsDisabled() const
{
  return ChangeForm().isDisabled;
}

const bool& MpObjectReference::IsDeleted() const
{
  return ChangeForm().isDeleted;
}

const uint32_t& MpObjectReference::GetCount() const
{
  return ChangeForm().count;
}

std::optional<std::chrono::system_clock::duration>
MpObjectReference::GetRelootTime() const
{
  if (relootTimeOverride) {
    return *relootTimeOverride;
  }

  if (auto time = GetParent()->GetRelootTime(baseType)) {
    return *time;
  }

  // a door's close is its own, no reset. An emptied container, a harvested
  // flora and a taken item come back at their cell's reset alone, the
  // host's engine's one clock (ADR-095 decision 1), never by the hour
  if (!std::strcmp(baseType.data(), "DOOR")) {
    return std::chrono::seconds(3);
  }
  return std::nullopt;
}

bool MpObjectReference::GetAnimationVariableBool(const char* name) const
{
  AnimationVariableBool variable = AnimationVariableBool::kInvalidVariable;

  if (!Utils::stricmp(name, "bInJumpState")) {
    variable = AnimationVariableBool::kVariable_bInJumpState;
  } else if (!Utils::stricmp(name, "_skymp_isWeapDrawn")) {
    variable = AnimationVariableBool::kVariable__skymp_isWeapDrawn;
  } else if (!Utils::stricmp(name, "IsBlocking")) {
    variable = AnimationVariableBool::kVariable_IsBlocking;
  } else if (!Utils::stricmp(name, "IsSneaking")) {
    variable = AnimationVariableBool::kVariable_IsSneaking;
  }

  if (variable == AnimationVariableBool::kInvalidVariable) {
    spdlog::warn("MpObjectReference::GetAnimationVariableBool - unknown "
                 "variable name: {}",
                 name);
    return false;
  }

  return pImpl->animGraphHolder.boolVariables[static_cast<size_t>(variable)];
}

bool MpObjectReference::IsPointInsidePrimitive(const NiPoint3& point) const
{
  if (pImpl->primitive) {
    if (pImpl->primitive->type == 2) {
      return (point - GetPos()).Length() <= pImpl->primitive->boundsDiv2.x;
    }
    return Primitive::IsInside(point, pImpl->primitive->polygonProc);
  }
  return false;
}

bool MpObjectReference::HasPrimitive() const
{
  return pImpl->primitive.has_value();
}

FormCallbacks MpObjectReference::GetCallbacks() const
{
  if (!callbacks)
    return FormCallbacks::DoNothing();
  return *callbacks;
}

bool MpObjectReference::HasScript(const char* name) const
{
  return ToGameObject()->HasScript(name);
}

bool MpObjectReference::IsActivationBlocked() const
{
  return activationBlocked;
}

bool MpObjectReference::GetTeleportFlag() const
{
  return pImpl->teleportFlag;
}

void MpObjectReference::VisitProperties(CreateActorMessage& message,
                                        VisitPropertiesMode mode)
{
  if (IsHarvested()) {
    message.props.isHarvested = true;
  }

  if (IsOpen()) {
    message.props.isOpen = true;
  }

  // ADR-063: a merchant's container's restock day, which a game lays as its
  // vendor's last reset day before a barter fills its menu
  if (const auto day = GetVendorResetDay()) {
    message.props.vendorResetDay = *day;
  }

  // the lock the client applies to its reference,
  // a recorded one alone (LockRecorded: an XLOC seed is the engine's load
  // default, which each seat's own engine already holds or has moved past)
  if (const auto lock = LockRecorded() ? GetLock() : std::nullopt) {
    LockProp prop;
    prop.level = lock->level;
    prop.key = lock->key;
    prop.locked = lock->locked;
    message.props.lock = prop;
  }

  if (auto actor = AsActor(); actor && actor->IsDead()) {
    message.props.isDead = true;
  } else if (actor && !actor->IsCreatedAsPlayer()) {
    // the deaths: an NPC's life is
    // said explicitly, so a seat that binds a corpse the server has stood up
    // (a reconnect after the sweep) resurrects it (formView's two-second
    // read); a copy's or a player's absent isDead keeps its meaning
    message.props.isDead = false;
  }

  // an actor's inventory is its owner's alone
  // (mode All); a container's record is public, so every player whose grid
  // loads the container hears it in its CreateActor at the subscribe, and the
  // engine copy and its crosshair label are the server's before any open
  // (upstream's ROADMAP: "Incorrect 'empty' label on a container"). An
  // emptied record travels as an empty list, an untouched container not at
  // all (both engines hold the base's default). The opener's and the
  // occupants' sends stay as they are.
  if ((mode == VisitPropertiesMode::All && !GetInventory().IsEmpty()) ||
      HasRecordedInventory() || CarriesItemRows()) {
    message.props.inventory = GetInventory();
  }

  if (IsEspmForm() && IsDisabled()) {
    message.props.isDisabled = true;
  }

  if (ChangeForm().lastAnimation.has_value()) {
    message.props.lastAnimation = *ChangeForm().lastAnimation;
  }

  if (ChangeForm().setNodeScale.has_value()) {
    std::vector<SetNodeScaleEntry> setNodeScale;
    for (auto& [nodeName, scale] : *ChangeForm().setNodeScale) {
      SetNodeScaleEntry setNodeScaleEntry;
      setNodeScaleEntry.nodeName = nodeName;
      setNodeScaleEntry.scale = scale;
      setNodeScale.push_back(setNodeScaleEntry);
    }
    message.props.setNodeScale = std::move(setNodeScale);
  }

  if (ChangeForm().setNodeTextureSet.has_value()) {
    std::vector<SetNodeTextureSetEntry> setNodeTextureSet;
    for (auto& [nodeName, textureSetId] : *ChangeForm().setNodeTextureSet) {
      SetNodeTextureSetEntry setNodeTextureSetEntry;
      setNodeTextureSetEntry.nodeName = nodeName;
      setNodeTextureSetEntry.textureSetId =
        FormDesc::FromString(textureSetId).ToFormId(GetParent()->espmFiles);
      setNodeTextureSet.push_back(setNodeTextureSetEntry);
    }
    message.props.setNodeTextureSet = std::move(setNodeTextureSet);
  }

  if (ChangeForm().displayName.has_value()) {
    const std::string& raw = *ChangeForm().displayName;
    if (raw != PapyrusObjectReference::kOriginalNameExpression) {
      message.props.displayName = raw;
    }
  }

  // Property flags (isVisibleByOwner, isVisibleByNeighbor) are expected to be
  // checked by a caller (PartOne.cpp in this case)
  ChangeForm().dynamicFields.ForEachValueDump(
    [&](const std::string& propName, const std::string& valueDump) {
      CustomPropsEntry customPropsEntry;
      customPropsEntry.propName = propName;
      customPropsEntry.propValueJsonDump = valueDump;
      message.customPropsJsonDumps.push_back(customPropsEntry);
    });
}

void MpObjectReference::Activate(MpObjectReference& activationSource,
                                 bool defaultProcessingOnly,
                                 bool isSecondActivation, bool reportedByHost,
                                 const Inventory* openerContents,
                                 bool childrenReported)
{
  if (spdlog::should_log(spdlog::level::trace)) {
    for (auto& script : ListActivePexInstances()) {
      spdlog::trace("MpObjectReference::Activate {:x} - found script {}",
                    GetFormId(), script->GetSourcePexName());
    }
  }

  if (auto worldState = activationSource.GetParent(); worldState->HasEspm()) {
    CheckInteractionAbility(activationSource);

    // Pillars puzzle Bleak Falls Barrow
    bool workaroundBypassParentsCheck = &activationSource == this;

    // Block if only activation parents can activate this. The rule is the
    // engine's own for a player's activation; an activation a host reports is
    // one its engine already ran, its own checks included (a script's
    // Activate through a property link names no XAPR parent), so it is
    // recorded and relayed, never refused here
    auto refrId = GetFormId();
    if (!workaroundBypassParentsCheck && !reportedByHost && IsEspmForm() &&
        !AsActor()) {
      auto lookupRes = worldState->GetEspm().GetBrowser().LookupById(refrId);
      auto data = espm::GetData<espm::REFR>(refrId, worldState);
      auto it = std::find_if(
        data.activationParents.begin(), data.activationParents.end(),
        [&](const espm::REFR::ActivationParentInfo& info) {
          return lookupRes.ToGlobalId(info.refrId) ==
            activationSource.GetFormId();
        });
      if (it == data.activationParents.end()) {
        if (data.isParentActivationOnly) {
          throw std::runtime_error(
            "Only activation parents can activate this object");
        }
      }
    }
  }

  if (isSecondActivation) {
    bool processed = ProcessActivateSecond(activationSource);
    if (processed) {
      auto arg = activationSource.ToVarValue();
      SendPapyrusEvent("SkympOnActivateClose", &arg, 1);
    }
  } else if (IsBookTakeBy(activationSource, reportedByHost)) {
    // the Book Menu's Take reaches the
    // server as the book's next activation, but in the engine it is a pickup
    // (PlayerCharacter::PickUpObject from the menu, as the code assumes;
    // none has read the pickup), never an activation: the open was the
    // book's one activation, and its ActivateEvent, linked activations and
    // OnActivate fired there. So the Take runs the pickup alone; a gamemode
    // that blocks a book's activation blocks it at the open, which then never
    // happens
    if (!activationBlocked || defaultProcessingOnly) {
      ProcessActivateNormal(activationSource, reportedByHost, openerContents);
    }
  } else {
    ActivateEvent activateEvent(GetFormId(), activationSource.GetFormId());

    bool activationBlockedByMpApi = !activateEvent.Fire(GetParent());

    if (!activationBlockedByMpApi &&
        (!activationBlocked || defaultProcessingOnly)) {
      ProcessActivateNormal(activationSource, reportedByHost, openerContents);
      if (!childrenReported) {
        ActivateChilds();
      }
    } else {
      spdlog::trace(
        "Activation of form {:#x} has been blocked. Reasons: "
        "blocked by MpApi={}, form is blocked={}, defaultProcessingOnly={}",
        GetFormId(), activationBlockedByMpApi, activationBlocked,
        defaultProcessingOnly);
    }

    if (!defaultProcessingOnly && !activationBlockedByMpApi) {
      auto arg = activationSource.ToVarValue();
      SendPapyrusEvent("OnActivate", &arg, 1);
    }
  }
}

namespace {
// ADR-068 rung 4: a game-file world object's Enable or Disable stamps
// its ref state recorded, whatever the cause (the server's own VM, the
// console, labState), at the object's sequence now (WorldState's
// objectSeqOf, the script calls' one sequence), so the state is attached,
// saved and served like a script's; an actor's grid is its own
void StampRefState(MpObjectReference& refr, ChangeFormGuard& guard)
{
  auto* worldState = refr.GetParent();
  if (!refr.IsEspmForm() || refr.AsActor() || !worldState) {
    return;
  }
  const uint32_t seq =
    worldState->objectSeqOf ? worldState->objectSeqOf(refr.GetFormId()) : 0;
  guard.EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.refStateSeq = std::max(changeForm.refStateSeq.value_or(0), seq);
  });
}
}

void MpObjectReference::Disable()
{
  if (ChangeForm().isDisabled) {
    return;
  }

  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) { changeForm.isDisabled = true; });
  StampRefState(*this, *this);

  if (!IsEspmForm() || AsActor()) {
    RemoveFromGridAndUnsubscribeAll();
  }
}

void MpObjectReference::Enable()
{
  if (!ChangeForm().isDisabled) {
    return;
  }

  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) { changeForm.isDisabled = false; });
  StampRefState(*this, *this);

  if (!IsEspmForm() || AsActor()) {
    ForceSubscriptionsUpdate();
  }
}

void MpObjectReference::SetPos(const NiPoint3& newPos, SetPosMode setPosMode)
{
  auto oldGridPos = GetGridPos(ChangeForm().position);
  auto newGridPos = GetGridPos(newPos);

  EditChangeForm(
    [&newPos](MpChangeFormREFR& changeForm) { changeForm.position = newPos; },
    MakeMode(IsLocationSavingNeeded(), setPosMode));
  // ADR-093 item 6: an actor's recorded positions, for the melee hit rule
  if (MpActor* actor = AsActor()) {
    actor->NotePosition(newPos, std::chrono::steady_clock::now());
  }

  if (oldGridPos != newGridPos || !everSubscribedOrListened) {
    // ADR-049: a player's fate pass before
    // the grid loads its 3x3, so the ring rolls at the player's level
    if (auto* worldState = GetParent();
        worldState && worldState->onSquareChange) {
      if (MpActor* actor = AsActor()) {
        worldState->onSquareChange(*actor);
      }
    }
    ForceSubscriptionsUpdate();
  }

  if (!IsDisabled()) {
    if (emittersWithPrimitives) {
      if (!primitivesWeAreInside) {
        primitivesWeAreInside.reset(new std::set<MpObjectReference*>);
      }

      for (auto& [emitterRefr, wasInside] : *emittersWithPrimitives) {
        bool inside = emitterRefr->IsPointInsidePrimitive(newPos);
        if (wasInside != inside) {
          wasInside = inside;
          auto me = ToVarValue();

          auto wst = GetParent();
          auto id = emitterRefr->GetFormId();
          auto myId = GetFormId();
          wst->SetTimer(std::chrono::seconds(0))
            .Then([wst, id, inside, me, myId, this](Viet::Void) {
              if (wst->LookupFormById(myId).get() != this) {
                wst->logger->error("Refr pointer expired", id);
                return;
              }
              auto& emitter = wst->LookupFormById(id);
              MpObjectReference* emitterRefr =
                emitter ? emitter->AsObjectReference() : nullptr;
              if (!emitterRefr) {
                wst->logger->error("Emitter not found in timer ({0:x})", id);
                return;
              }
              emitterRefr->SendPapyrusEvent(
                inside ? "OnTriggerEnter" : "OnTriggerLeave", &me, 1);
            });

          if (inside) {
            primitivesWeAreInside->insert(emitterRefr);
          } else {
            primitivesWeAreInside->erase(emitterRefr);
          }
        }
      }
    }

    if (primitivesWeAreInside) {
      auto me = ToVarValue();

      // May be modified inside loop, so copying
      const auto set = *primitivesWeAreInside;

      for (MpObjectReference* emitterRefr : set) {
        emitterRefr->SendPapyrusEvent("OnTrigger", &me, 1);
      }
    }
  }
}

void MpObjectReference::SetAngle(const NiPoint3& newAngle,
                                 SetAngleMode setAngleMode)
{
  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) { changeForm.angle = newAngle; },
    MakeMode(IsLocationSavingNeeded(), setAngleMode));
}

void MpObjectReference::SetHarvested(bool harvested)
{
  if (harvested != ChangeForm().isHarvested) {
    EditChangeForm([&](MpChangeFormREFR& changeForm) {
      changeForm.isHarvested = harvested;
    });
    SendMessageToActorListeners(
      CreatePropertyMessage_(this, "isHarvested",
                             harvested ? "true" : "false"),
      true);
  }
}

void MpObjectReference::SetOpen(bool open)
{
  if (open != ChangeForm().isOpen) {
    EditChangeForm(
      [&](MpChangeFormREFR& changeForm) { changeForm.isOpen = open; });
    SendMessageToActorListeners(
      CreatePropertyMessage_(this, "isOpen", open ? "true" : "false"), true);
    // a door's owner, or a game with its cell loaded, out of its listeners
    // opens or shuts its own copy by the call (a container's open is its
    // menu, the opener's alone)
    if (baseType == "DOOR") {
      CallOutOfRange("SetOpen", { open });
    }
    const bool container = baseType == "CONT" || IsCorpse();
    // ADR-067 decision 1: a container's contents sync at
    // its open (the record to the opener, ProcessActivateNormal) and at its
    // close: the record to every listener of the reference, the same
    // property the open sends, so a watcher's engine copy and the next
    // opener's crosshair hold the record without a reload. The shut is here
    // and not in RemoveContainerOccupant since a holder's destroy or
    // disable (the sinks above), a reloot and a script shut it here too.
    // Never while open: no two seats see one container's contents change
    // under them (decision 6 holds the menu to one seat). An untouched
    // container (no record, baseContainerAdded unset: every engine holds
    // the base's own roll) sends none, as the subscribe-time send does
    // (HasRecordedInventory), else a script's shut would blank the copies.
    const bool synced = container && !open && ChangeForm().baseContainerAdded;
    if (synced) {
      SendInventoryToActorListeners();
    }
    // a fate the server's removal held while the body
    // was open goes to every game at its shut, after the record above
    if (!open) {
      if (auto actor = AsActor()) {
        actor->SendFateHeldForShut();
      }
    }
    // the lab reads a container's state here,
    // a chest's and a corpse's alike (the body's
    // open never printed, the claim could not hold)
    if (container) {
      if (open) {
        spdlog::info("[verb:containers] {:x} open with {} occupant(s)",
                     GetFormId(), containerOccupants.size());
      } else {
        spdlog::info("[verb:containers] {:x} shut with {} occupant(s); "
                     "inventory sent to {} listener(s)",
                     GetFormId(), containerOccupants.size(),
                     synced ? GetActorListeners().size() : 0);
      }
    }
  }
}

namespace {
// a placed reference's lock in the game files, its
// XLOC (the level byte, the key made global; a reference that carries one
// starts locked), none for a form the files give no XLOC
std::optional<MpChangeFormREFR::Lock> XlocLock(WorldState& worldState,
                                               uint32_t formId)
{
  if (!worldState.HasEspm() || formId == 0 || formId >= 0xff000000) {
    return std::nullopt;
  }
  const auto lookupRes = worldState.GetEspm().GetBrowser().LookupById(formId);
  const auto refr = espm::Convert<espm::REFR>(lookupRes.rec);
  if (!refr) {
    return std::nullopt;
  }
  const auto data = refr->GetData(worldState.GetEspmCache());
  if (!data.hasLock) {
    return std::nullopt;
  }
  MpChangeFormREFR::Lock lock;
  lock.level = data.lockLevel;
  lock.key = data.lockKey ? lookupRes.ToGlobalId(data.lockKey) : 0;
  lock.locked = true;
  return lock;
}

std::string LockDump(const MpChangeFormREFR::Lock& lock)
{
  const nlohmann::json value = { { "level", lock.level },
                                 { "key", lock.key },
                                 { "locked", lock.locked } };
  return value.dump();
}
}

std::optional<uint32_t> MpObjectReference::LockPairId() const
{
  auto worldState = GetParent();
  if (!worldState || !worldState->HasEspm() || !IsEspmForm()) {
    return std::nullopt;
  }
  auto& br = worldState->GetEspm().GetBrowser();
  const auto lookupRes = br.LookupById(GetFormId());
  const auto refr = espm::Convert<espm::REFR>(lookupRes.rec);
  if (!refr) {
    return std::nullopt;
  }
  const auto data = refr->GetData(worldState->GetEspmCache());
  if (!data.teleport || data.teleport->destinationDoor == 0) {
    return std::nullopt;
  }
  const uint32_t pair = lookupRes.ToGlobalId(data.teleport->destinationDoor);
  if (pair == 0 || pair == GetFormId()) {
    return std::nullopt;
  }
  // both sides locked by the game files: two locks, each its own
  if (data.hasLock && XlocLock(*worldState, pair)) {
    return std::nullopt;
  }
  return pair;
}

std::optional<MpChangeFormREFR::Lock> MpObjectReference::GetLock() const
{
  auto worldState = GetParent();
  if (!worldState || !worldState->locksEnabled) {
    return std::nullopt;
  }
  if (ChangeForm().lock.has_value()) {
    return ChangeForm().lock;
  }
  const auto pair = LockPairId();
  if (pair) {
    // the other side's record where the server holds it loaded: SetLock
    // keeps both sides' records, so this finds a write whose mirror missed
    // this side (one made before the pair rule, or with this side unloaded)
    const auto& pairForm = worldState->LookupFormByIdNoLoad(*pair);
    const MpObjectReference* pairRef =
      pairForm ? pairForm->AsObjectReference() : nullptr;
    if (pairRef && pairRef->ChangeForm().lock.has_value()) {
      return pairRef->ChangeForm().lock;
    }
  }
  if (!IsEspmForm()) {
    return std::nullopt;
  }
  if (auto own = XlocLock(*worldState, GetFormId())) {
    return own;
  }
  if (pair) {
    return XlocLock(*worldState, *pair);
  }
  return std::nullopt;
}

void MpObjectReference::SetLock(const MpChangeFormREFR::Lock& lock,
                                bool resend)
{
  const auto before = GetLock();
  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) { changeForm.lock = lock; });
  // ADR-073 decision 12: keyed as the engine keys it, the pair's one
  // lock on both sides' records (the other side loaded for the write, as an
  // activation's child is)
  MpObjectReference* pairRef = nullptr;
  if (const auto pair = LockPairId(); pair && GetParent()) {
    const auto& pairForm = GetParent()->LookupFormById(*pair);
    pairRef = pairForm ? pairForm->AsObjectReference() : nullptr;
    if (pairRef) {
      pairRef->EditChangeForm(
        [&](MpChangeFormREFR& changeForm) { changeForm.lock = lock; });
    }
  }
  if (resend || !before || !(*before == lock)) {
    const std::string dump = LockDump(lock);
    SendMessageToActorListeners(CreatePropertyMessage_(this, "lock", dump),
                                true);
    if (pairRef) {
      pairRef->SendMessageToActorListeners(
        pairRef->CreatePropertyMessage_(pairRef, "lock", dump), true);
    }
    // the owner, or a game with its cell loaded, out of the listeners locks
    // or unlocks its own copy by the call (Lock(abLock, abAsOwner false), the
    // pair following on its engine)
    CallOutOfRange("Lock", { lock.locked, false });
    spdlog::info(
      "[verb:locks] {:x} {} (level {}, key {:x}, {} broken){}", GetFormId(),
      lock.locked ? "locked" : "unlocked", lock.level, lock.key, lock.broken,
      pairRef ? fmt::format(", with its pair {:x}", pairRef->GetFormId())
              : std::string());
  }
}

void MpObjectReference::ForgetLock()
{
  EditChangeForm(
    [](MpChangeFormREFR& changeForm) { changeForm.lock.reset(); });
  const auto pair = LockPairId();
  auto worldState = GetParent();
  if (!pair || !worldState) {
    return;
  }
  const auto& pairForm = worldState->LookupFormByIdNoLoad(*pair);
  MpObjectReference* pairRef =
    pairForm ? pairForm->AsObjectReference() : nullptr;
  if (pairRef) {
    pairRef->EditChangeForm(
      [](MpChangeFormREFR& changeForm) { changeForm.lock.reset(); });
  }
}

void MpObjectReference::ReturnLockToFiles(bool resend)
{
  auto worldState = GetParent();
  std::optional<MpChangeFormREFR::Lock> files;
  if (worldState && IsEspmForm()) {
    files = XlocLock(*worldState, GetFormId());
    if (!files) {
      if (const auto pair = LockPairId()) {
        files = XlocLock(*worldState, *pair);
      }
    }
  }
  if (files) {
    SetLock(*files, resend);
    return;
  }
  ForgetLock();
}

bool MpObjectReference::LockRecorded() const
{
  if (ChangeForm().lock.has_value()) {
    return true;
  }
  const auto pair = LockPairId();
  auto worldState = GetParent();
  if (!pair || !worldState) {
    return false;
  }
  const auto& pairForm = worldState->LookupFormByIdNoLoad(*pair);
  const MpObjectReference* pairRef =
    pairForm ? pairForm->AsObjectReference() : nullptr;
  return pairRef && pairRef->ChangeForm().lock.has_value();
}

void MpObjectReference::SendLockTo(MpActor& to)
{
  // an unrecorded lock (the XLOC seed alone) is no fact to send back: the
  // seat keeps its own engine's (LockRecorded)
  if (!LockRecorded()) {
    return;
  }
  // no lock on the record reads unlocked (Lock's defaults)
  const std::string dump =
    LockDump(GetLock().value_or(MpChangeFormREFR::Lock{}));
  const auto listens = [&](const MpObjectReference& ref) {
    const auto& listeners = ref.GetActorListeners();
    return std::find(listeners.begin(), listeners.end(), &to) !=
      listeners.end();
  };
  size_t sent = 0;
  if (listens(*this)) {
    to.SendToUser(CreatePropertyMessage_(this, "lock", dump), true);
    ++sent;
  }
  if (const auto pair = LockPairId(); pair && GetParent()) {
    const auto& pairForm = GetParent()->LookupFormByIdNoLoad(*pair);
    MpObjectReference* pairRef =
      pairForm ? pairForm->AsObjectReference() : nullptr;
    if (pairRef && listens(*pairRef)) {
      to.SendToUser(pairRef->CreatePropertyMessage_(pairRef, "lock", dump),
                    true);
      ++sent;
    }
  }
  if (sent == 0) {
    spdlog::info("[verb:locks] {:x}'s record for {:x} not sent back: it "
                 "listens to neither side",
                 to.GetFormId(), GetFormId());
  }
}

bool MpObjectReference::PromptedOnUnrecordedLock(uint32_t actorId,
                                                 uint64_t windowMs) const
{
  if (actorId == 0 || unrecordedPromptTo != actorId) {
    return false;
  }
  const auto since = std::chrono::duration_cast<std::chrono::milliseconds>(
    std::chrono::steady_clock::now() - unrecordedPromptAt);
  return since.count() >= 0 &&
    static_cast<uint64_t>(since.count()) <= windowMs;
}

void MpObjectReference::SendLockPrompt(MpActor& to)
{
  LockPromptMessage prompt;
  prompt.refr = GetFormId();
  to.SendToUser(prompt, true);
}

std::optional<MpChangeFormREFR::Destruction>
MpObjectReference::GetDestruction() const
{
  return ChangeForm().destruction;
}

void MpObjectReference::SetDestruction(
  const MpChangeFormREFR::Destruction& destruction)
{
  if (ChangeForm().destruction == destruction) {
    return;
  }
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.destruction = destruction;
  });
}

const std::optional<ScriptStateRecord>& MpObjectReference::GetScriptState()
  const
{
  return ChangeForm().scriptState;
}

void MpObjectReference::SetScriptState(std::optional<ScriptStateRecord> record)
{
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.scriptState = std::move(record);
  });
}

namespace {
// the wire's bounds on a serve's graph variables
// (wire-schema cap::GRAPH_VARS and a name's cap::ANIM_EVENT bytes)
constexpr size_t kGraphVarsServed = 16;
constexpr size_t kGraphVarNameBytes = 128;
}

bool MpObjectReference::BuildScriptStateApply(
  ScriptStateApplyMessage& out) const
{
  const auto& record = ChangeForm().scriptState;
  if (!record) {
    return false;
  }
  out.formId = GetFormId();
  out.fnv1a = record->fnv1a;
  out.seq = record->seq;
  out.event = record->event;
  out.scripts = record->scripts;
  // the last graph state an
  // owner's record gave, as its engine saved it
  out.graph = record->graph;
  // ADR-097 decision 2: the object's one-time record, so the game that runs
  // its scripts sets each player's image before that player's stack starts
  out.pre.reset();
  out.made.reset();
  out.doneFor.reset();
  if (const auto& oneTime = record->oneTime) {
    out.pre = oneTime->pre;
    out.made = oneTime->made;
    out.doneFor = oneTime->doneFor;
  }
  // the reference's graph variables as kept now, at the serve, each with
  // its own sequence, never stamped at the record's take (a stack whose only
  // act sets a variable takes no new record). A name comes from a script
  // call's string argument, which the wire lets run to 16 KiB where a graph
  // variable's stops at 128 bytes, so a variable the serve could not carry
  // (a name empty, past 128 bytes or cut by a NUL; past the sixteenth) is
  // left out rather than make the whole apply unservable (OnScriptState's
  // guard on the view)
  out.graphVars.reset();
  if (const auto& kept = ChangeForm().graphVariables) {
    for (const auto& v : *kept) {
      if (out.graphVars && out.graphVars->size() >= kGraphVarsServed) {
        break;
      }
      if (v.name.empty() || v.name.size() > kGraphVarNameBytes ||
          v.name.find('\0') != std::string::npos) {
        continue;
      }
      ScriptStateGraphVar served;
      served.name = v.name;
      served.k = v.k;
      served.i = v.i;
      served.f = v.f;
      served.b = v.b;
      served.seq = v.seq;
      if (!out.graphVars) {
        out.graphVars.emplace();
      }
      out.graphVars->push_back(std::move(served));
    }
  }
  return true;
}

namespace {
// a container's holder stands within this of it, a barter's holder within
// this of its merchant; one farther has no menu open here any more
constexpr float kContainerOccupationReach = 512.f;

// ADR-067 decision 6: a move in or out of a
// container is its holder's alone. A mover not in it (its hold released by
// its close or the prune, a corpse's loot menu its engine opened before the
// server's word, a forged message) is refused, and as every refused move
// it hears both inventories again, since its engine moved the
// item already. A refusal and not a throw: the throw reached the tick's
// catch (ScampServer::Tick) as an error line and left the mover's engine
// holding the phantom.
bool ContainerMoveByOccupant(MpActor& actor, MpObjectReference& container)
{
  if (container.IsContainerOccupant(&actor)) {
    return true;
  }
  // ADR-063 (one engine owns each piece of the world; a quest item such as
  // Gorm's letter): a living NPC's own inventory is the game's that
  // simulates it, its cell's host or its claimant (a dialogue's talk lease
  // included: wire-rules cells simulator_of reads the claim first), so a
  // move its scripts make there (a quest's RemoveItem to its player) is
  // that engine's own and taken. A player's actor is its own game's, never
  // its cell host's, and a corpse's and a container's stay their holder's
  if (MpActor* living = container.AsActor();
      living && !living->IsDead() && !living->IsCreatedAsPlayer()) {
    if (WorldState* worldState = container.GetParent();
        worldState && worldState->HostOf(container) == &actor) {
      spdlog::info("[verb:containers] {:x} moves an item of {:x}, the actor "
                   "its game simulates (ADR-063)",
                   actor.GetFormId(), container.GetFormId());
      return true;
    }
  }
  spdlog::warn("[verb:containers] E_CONTAINER_OCCUPANT: {:x} doesn't occupy "
               "{:x}; the move refused, the mover resynced",
               actor.GetFormId(), container.GetFormId());
  container.ResyncAfterRefusedMove(actor);
  return false;
}
}

void MpObjectReference::PutItem(MpActor& ac, const Inventory::Entry& e)
{
  // a barter's trade, as TakeItem's
  if (!IsBarterHolder(ac)) {
    CheckInteractionAbility(ac);
  }
  if (!ContainerMoveByOccupant(ac, *this)) {
    return;
  }
  // the take's twin: a put of what the mover's record does
  // not hold is refused by name, no throw, the mover resynced
  const auto held = ac.GetInventory().GetItemCount(e.baseId);
  if (held < e.count) {
    spdlog::warn("[verb:containers] E_PUT_NOT_HELD: {:x} puts {} of {:x} "
                 "into {:x} but its record holds {}; refused, the mover "
                 "resynced",
                 ac.GetFormId(), e.count, e.baseId, GetFormId(), held);
    ResyncAfterRefusedMove(ac);
    return;
  }

  PutItemEvent putItemEvent(&ac, this, e);
  try {
    putItemEvent.Fire(GetParent());
  } catch (...) {
    ResyncAfterRefusedMove(ac);
    throw;
  }
}

void MpObjectReference::TakeItem(MpActor& ac, const Inventory::Entry& e)
{
  // a barter's trade is judged by its merchant's cell and reach
  // (ActionListener's ContainerMoveWithinReach), the container standing in a
  // cell of its own or not
  if (!IsBarterHolder(ac)) {
    CheckInteractionAbility(ac);
  }
  // a game-file item placed in the world is taken by its taker's engine
  // (GrantPickupToEngine); a take from it is that engine's report
  if (IsEspmForm() && GetParent() && GetParent()->HasEspm()) {
    const auto base =
      GetParent()->GetEspm().GetBrowser().LookupById(GetBaseId());
    if (base.rec && espm::utils::IsItem(base.rec->GetType())) {
      return TakeByEngine(ac, e);
    }
  }
  if (!ContainerMoveByOccupant(ac, *this)) {
    return;
  }
  // the longbow: the
  // mover's engine moved an item the server's record never had (a
  // late-fated actor's own container roll in its loot window), RemoveItems
  // threw into the tick's catch with no code and the engine kept the
  // phantom. The record is the truth: a take the record cannot cover is
  // refused by name and the mover hears both inventories again
  const auto held = GetInventory().GetItemCount(e.baseId);
  if (held < e.count) {
    spdlog::warn("[verb:containers] E_TAKE_NOT_IN_RECORD: {:x} takes {} of "
                 "{:x} from {:x}, whose record holds {}; refused, the mover "
                 "resynced",
                 ac.GetFormId(), e.count, e.baseId, GetFormId(), held);
    ResyncAfterRefusedMove(ac);
    return;
  }

  TakeItemEvent takeItemEvent(&ac, this, e);
  try {
    takeItemEvent.Fire(GetParent());
  } catch (...) {
    ResyncAfterRefusedMove(ac);
    throw;
  }
  // the take that moved, beside the refusal's line, so a container's record
  // reads whole from the log: what left it, by whom, and what it holds after
  spdlog::info("[verb:containers] {:x} takes {} of {:x} from {:x}: moved, "
               "its record holds {}",
               ac.GetFormId(), e.count, e.baseId, GetFormId(),
               GetInventory().GetItemCount(e.baseId));
}

// two players on one stack, the loser's
// menu a redraw behind: its take of a row the server's chest no longer has
// is refused here, but the engine's own take already moved the item into
// its hand, a phantom it then equips and the server rejects (then her scripts
// stopped). The refused mover hears the truth at
// once: its own inventory (SetInventory) and the container's, so its engine
// reverts both before anything equips
void MpObjectReference::ResyncAfterRefusedMove(MpActor& ac)
{
  // sent at once, not deferred: the engine's own move is already done and
  // the next frame may equip the phantom (pipeline 3580's T0 read the
  // deferred SetInventory nowhere)
  SetInventoryMessage own;
  own.inventory = ac.GetInventory();
  ac.SendToUser(own, true);
  // a living actor's inventory is its owner's alone (VisitProperties sends
  // it in mode All only); only a container's or a corpse's record is the
  // mover's to hear, else a forged move naming another player within reach
  // would read that player's inventory (a client's report is untrusted)
  if (baseType != "CONT" && !IsCorpse()) {
    return;
  }
  SendInventoryTo(ac.GetActorToSendTo());
}

Inventory MpObjectReference::InventoryFor(const MpActor& viewer) const
{
  auto* world = GetParent();
  if (world && world->containerViewFor) {
    if (auto view = world->containerViewFor(*this, viewer)) {
      return std::move(*view);
    }
  }
  return GetInventory();
}

void MpObjectReference::SendInventoryTo(MpActor& to)
{
  to.SendToUser(CreatePropertyMessage_(this, "inventory",
                                       InventoryFor(to).ToJson().dump()),
                true);
}

void MpObjectReference::SendInventoryToActorListeners()
{
  auto* world = GetParent();
  std::optional<std::string> recordDump;
  for (auto listener : GetActorListeners()) {
    MpActor& to = listener->GetActorToSendTo();
    std::optional<Inventory> view;
    if (world && world->containerViewFor) {
      view = world->containerViewFor(*this, to);
    }
    if (!view && !recordDump) {
      recordDump = GetInventory().ToJson().dump();
    }
    to.SendToUser(
      CreatePropertyMessage_(this, "inventory",
                             view ? view->ToJson().dump() : *recordDump),
      true);
  }
}

// ADR-067 decision 6: a container or a corpse holds the one
// player who opened it, and every other player's activation is refused
// while it does (ProcessActivateNormal). The set is the live view's (a
// shared view, every opener in it, the record redrawn under the others'
// menus), kept as the set it was and holding one; its sinks and the prune
// are the hold's releases beside the holder's own close.
bool MpObjectReference::IsContainerOccupant(const MpActor* actor) const
{
  return actor && containerOccupants.count(const_cast<MpActor*>(actor)) > 0;
}

void MpObjectReference::AddContainerOccupant(MpActor& actor)
{
  if (!containerOccupants.insert(&actor).second) {
    return;
  }
  auto destroySink =
    std::make_shared<OccupantDestroyEventSink>(*GetParent(), this);
  auto disableSink =
    std::make_shared<OccupantDisableEventSink>(*GetParent(), this);
  actor.AddEventSink(destroySink);
  actor.AddEventSink(disableSink);
  containerOccupantSinks[&actor] = { destroySink, disableSink };
  actor.MarkContainerOccupied(this, true);
}

void MpObjectReference::RemoveContainerOccupant(MpActor& actor)
{
  containerOccupants.erase(&actor);
  barterMerchants.erase(&actor);
  actor.MarkContainerOccupied(this, false);
  const auto it = containerOccupantSinks.find(&actor);
  if (it != containerOccupantSinks.end()) {
    actor.RemoveEventSink(it->second.first);
    actor.RemoveEventSink(it->second.second);
    containerOccupantSinks.erase(it);
  }
  if (containerOccupants.empty()) {
    SetOpen(false);
  }
}

// an occupant disabled, gone to another cell or out of reach has no menu
// open here any more (the engine closes it as the player walks away). A
// barter's holder stands by its merchant, wherever the container stands
// (ADR-063: under the shop's floor, or in a cell of its own), and is measured
// against the merchant; one whose merchant the server no longer holds leaves
void MpObjectReference::PruneContainerOccupants(float reach)
{
  std::vector<MpActor*> gone;
  for (auto* a : containerOccupants) {
    const MpObjectReference* anchor = this;
    if (const auto merchant = barterMerchants.find(a);
        merchant != barterMerchants.end()) {
      const auto& form = GetParent()->LookupFormByIdNoLoad(merchant->second);
      anchor = form ? form->AsObjectReference() : nullptr;
    }
    const bool far = !anchor ||
      a->GetCellOrWorld() != anchor->GetCellOrWorld() ||
      (a->GetPos() - anchor->GetPos()).SqrLength() > reach * reach;
    if (a->IsDisabled() || far) {
      gone.push_back(a);
    }
  }
  for (auto* a : gone) {
    RemoveContainerOccupant(*a);
  }
}

MpActor* MpObjectReference::GetContainerHolder() const
{
  return containerOccupants.empty() ? nullptr : *containerOccupants.begin();
}

void MpObjectReference::PruneContainerHolds()
{
  PruneContainerOccupants(kContainerOccupationReach);
}

void MpObjectReference::TakeBarterHold(MpActor& barterer, uint32_t merchant)
{
  AddContainerOccupant(barterer);
  barterMerchants[&barterer] = merchant;
}

bool MpObjectReference::IsBarterHolder(const MpActor& actor) const
{
  return GetBarterMerchant(actor).has_value();
}

std::optional<uint32_t> MpObjectReference::GetBarterMerchant(
  const MpActor& actor) const
{
  const auto it = barterMerchants.find(const_cast<MpActor*>(&actor));
  if (it == barterMerchants.end()) {
    return std::nullopt;
  }
  return it->second;
}

std::optional<uint32_t> MpObjectReference::GetVendorResetDay() const
{
  return ChangeForm().vendorResetDay;
}

void MpObjectReference::RecordContents(const Inventory& contents)
{
  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) { changeForm.nextRelootDatetime = 0; });
  SetInventory(contents);
  SendInventoryToActorListeners();
}

void MpObjectReference::RecordRestock(const Inventory& contents, uint32_t day)
{
  RecordContents(contents);
  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) { changeForm.vendorResetDay = day; });
  SendMessageToActorListeners(
    CreatePropertyMessage_(this, "vendorResetDay", std::to_string(day)), true);
}

void MpObjectReference::SetRelootTime(
  std::chrono::system_clock::duration newRelootTime)
{
  relootTimeOverride = newRelootTime;
}

void MpObjectReference::SetChanceNoneOverride(uint8_t newChanceNone)
{
  chanceNoneOverride.reset(new uint8_t(newChanceNone));
}

void MpObjectReference::SetCellOrWorld(const FormDesc& newWorldOrCell)
{
  SetCellOrWorldObsolete(newWorldOrCell);
  ForceSubscriptionsUpdate();
}

void MpObjectReference::SetActivationBlocked(bool blocked)
{
  // TODO: Save
  activationBlocked = blocked;
}

void MpObjectReference::ForceSubscriptionsUpdate()
{
  auto worldState = GetParent();
  if (!worldState || (IsDisabled() && !KeepsGridWhileDisabled())) {
    return;
  }
  InitListenersAndEmitters();

  auto worldOrCell = GetCellOrWorld().ToFormId(worldState->espmFiles);

  auto& gridInfo = worldState->grids[worldOrCell];
  MoveOnGrid(*gridInfo.grid);

  auto& was = *this->listeners;
  auto pos = GetGridPos(GetPos());
  const auto& neighbors =
    worldState->GetNeighborsByPosition(worldOrCell, pos.first, pos.second);
  // an actor's simulator stays its
  // listener where the grid would drop it (a follower two squares away, or
  // outside the interior its actor walked into), else the follow's host
  // would get a DestroyActor for the actor its engine runs
  std::set<MpObjectReference*> now = neighbors;
  if (AsActor()) {
    if (MpActor* simulator = worldState->HostOf(*this)) {
      now.insert(simulator);
    }
    // and the other edge, by the same rule: a
    // played actor's own pass keeps every actor whose simulator it is where
    // that actor stands (HostOf, the insert above read from the other
    // side), since one subscription is both edges, as the prop keep below
    // does. The host of Bleak Falls Temple 0x371de stood on the y =
    // -4096 line, and each of her steps across it unsubscribed 0x383ec,
    // 0x383f7 and 0x383f8, which her engine ran: her game demoted each to
    // an AI-off puppet at the DestroyActor and promoted it at the next
    // CreateActor, seven flips in 25 s. A guest in the host's cell is kept
    // too: HostOf answers the cell's host for a player with no row of its
    // own (wire-rules cells.rs simulator_of), so the guest's pass keeps the
    // host (above) and the host's pass keeps the guest, and the host's
    // engine has a figure of the guest for the NPCs it runs to fight, the
    // way a TES3MP cell's authority sees everyone in its cell. Only a game
    // simulates, so only a played actor's pass asks, and only of a listener
    // the grid would drop. The keep holds on the grid this pass reads alone:
    // a door into another world or cell parts the pair, since a commander's
    // thralls reach its game at the landing by that part and the create
    // word after it (PartOne::TakeThrallsThroughDoor; a
    // door within one world or cell sends the landing itself)
    if (AsActor()->GetUserId() != Networking::InvalidUserId) {
      for (MpObjectReference* listener : was) {
        MpActor* other = listener->AsActor();
        if (other && listener != this && now.count(listener) == 0 &&
            other->GetCellOrWorld() == GetCellOrWorld() &&
            worldState->HostOf(*other) == AsActor()) {
          now.insert(listener);
        }
      }
    }
  }
  // a game draws every actor of every cell it reports loaded (its engine's
  // 5x5 exterior cells) where the grid serves 3x3 squares, so an actor and a
  // played actor stay a pair where the grid would part them while that
  // player's game reports the other's cell loaded (the cells rule's loaders,
  // ADR-047), on both sides, since one subscription is both edges. It keeps
  // only what the grid served: a copy two squares off goes on moving on that
  // game, where a drop left it standing as a puppet no word moved. Like the
  // simulator's keep it holds inside one world or cell: a door into another
  // parts the pair, the game's report of the cells it left coming after
  if (AsActor() && worldState->cellLoadersOf) {
    const auto loads = [&](MpActor& player, MpObjectReference& other) {
      if (player.GetUserId() == Networking::InvalidUserId) {
        return false;
      }
      const auto cell = worldState->CellOf(other);
      if (!cell) {
        return false;
      }
      const auto loaders = worldState->cellLoadersOf(*cell);
      return std::find(loaders.begin(), loaders.end(), player.GetFormId()) !=
        loaders.end();
    };
    for (MpObjectReference* listener : was) {
      MpActor* other = listener->AsActor();
      if (!other || listener == this || now.count(listener) != 0 ||
          other->GetCellOrWorld() != GetCellOrWorld()) {
        continue;
      }
      if (loads(*AsActor(), *listener) || loads(*other, *this)) {
        now.insert(listener);
      }
    }
  }
  // physics rung 3 (the simulator's keep, for a prop):
  // a live prop row's owner and the prop stay a pair where the grid would
  // part them, on both sides, since one subscription is both edges: the
  // prop's pass keeps its owner (a body the third word throws past the 3x3
  // squares around its caster) and the owner's pass keeps every live prop
  // of its it still listens to (a caster that crosses a square while its
  // body flies), else the owner's game would get a DestroyActor for the body
  // its engine flies and no word on it after. It lasts while the row is live
  // (awake or held): at its rest the next grid pass, either side's, parts
  // the pair as the grid would
  if (worldState->propLiveOwnerOf) {
    if (AsActor()) {
      for (MpObjectReference* listener : was) {
        if (!listener->AsActor() && emitters->count(listener) != 0 &&
            worldState->propLiveOwnerOf(listener->GetFormId()) ==
              GetFormId()) {
          now.insert(listener);
        }
      }
    } else if (const uint32_t owner =
                 worldState->propLiveOwnerOf(GetFormId())) {
      const auto& form = worldState->LookupFormByIdNoLoad(owner);
      if (MpActor* actor = form ? form->AsActor() : nullptr) {
        now.insert(actor);
      }
    }
  }

  // ADR-063: a merchant's container and a game stay a pair while the game
  // sees one of its merchants (CarryMerchantContainers), on both sides,
  // since one subscription is both edges: a game's pass keeps a container
  // one of whose merchants it goes on seeing, and a container's pass keeps,
  // and at its load adds, every game that sees one of its merchants,
  // wherever the game stands
  const auto merchantOf = [&](uint32_t merchantId,
                              uint32_t container) -> MpActor* {
    const auto& form = worldState->LookupFormByIdNoLoad(merchantId);
    MpActor* merchant = form ? form->AsActor() : nullptr;
    if (!merchant) {
      return nullptr;
    }
    const auto containers = merchant->GetMerchantContainers();
    return std::find(containers.begin(), containers.end(), container) !=
        containers.end()
      ? merchant
      : nullptr;
  };
  if (MpActor* game = AsActor();
      game && game->GetUserId() != Networking::InvalidUserId) {
    for (MpObjectReference* listener : was) {
      if (now.count(listener) != 0 || listener->AsActor()) {
        continue;
      }
      const uint32_t container = listener->GetFormId();
      for (uint32_t id : worldState->MerchantsOfContainer(container)) {
        MpActor* merchant = merchantOf(id, container);
        if (merchant && now.count(merchant) != 0) {
          now.insert(listener);
          break;
        }
      }
    }
  } else if (!AsActor()) {
    for (uint32_t id : worldState->MerchantsOfContainer(GetFormId())) {
      MpActor* merchant = merchantOf(id, GetFormId());
      if (!merchant) {
        continue;
      }
      for (MpActor* sees : merchant->GetActorListeners()) {
        if (sees && sees != merchant &&
            sees->GetUserId() != Networking::InvalidUserId) {
          now.insert(sees);
        }
      }
    }
  }

  std::vector<MpObjectReference*> toRemove;
  std::set_difference(was.begin(), was.end(), now.begin(), now.end(),
                      std::inserter(toRemove, toRemove.begin()));
  for (auto listener : toRemove) {
    Unsubscribe(this, listener);
    // Unsubscribe from self is NEEDED. See comment below
    if (this != listener)
      Unsubscribe(listener, this);
  }

  std::vector<MpObjectReference*> toAdd;
  std::set_difference(now.begin(), now.end(), was.begin(), was.end(),
                      std::inserter(toAdd, toAdd.begin()));
  for (auto listener : toAdd) {
    Subscribe(this, listener);
    // Note: Self-subscription is OK this check is performed as we don't want
    // to self-subscribe twice! We have already been subscribed to self in
    // the last line of code
    if (this != listener)
      Subscribe(listener, this);
  }

  everSubscribedOrListened = true;
}

void MpObjectReference::SetPrimitive(const NiPoint3& boundsDiv2,
                                     uint32_t primitiveType)
{
  auto vertices = Primitive::GetVertices(GetPos(), GetAngle(), boundsDiv2);
  pImpl->primitive =
    PrimitiveData{ boundsDiv2, Primitive::CreateGeoPolygonProc(vertices),
                   primitiveType };
}

// the host's own game sees this actor as its
// own; every other game, and every game while `newHosterId` is nobody (0, an
// unhosted cell, frozen at its record), sees it hosted by other
void MpObjectReference::UpdateHoster(uint32_t newHosterId)
{
  // an actor from the game files travels
  // under its own id, and since the client binds a view to it the property
  // under that id reaches it (it did not reach the copy of
  // an older client, which is why the flip was once withheld here)
  auto hostedMsg = CreatePropertyMessage_(this, "isHostedByOther", "true");
  auto notHostedMsg = CreatePropertyMessage_(this, "isHostedByOther", "false");
  for (auto listener : this->GetActorListeners()) {
    // the word is a game's, so only a listener with a user hears it, and
    // directly: GetActorToSendTo would hand an offline listener's word (a
    // game-file or server-made NPC in reach, a leftover actor; never the
    // hoster, so "true") to its cell's host, telling the host's own game
    // "hosted by other" about an actor it runs, in whatever order the
    // listener set iterates (unit CellHostTest's stray "true", pipelines
    // 2594 and 2602)
    if (listener->GetUserId() == Networking::InvalidUserId) {
      continue;
    }
    if (newHosterId != 0 && newHosterId == listener->GetFormId()) {
      listener->SendToUser(notHostedMsg, true);
    } else {
      listener->SendToUser(hostedMsg, true);
    }
  }
}

// ADR-073 decision 6: the rider's word, sent as UpdateHoster sends its own
// (reliable, to each listener with a user, the rider's own game among them)
void MpObjectReference::TellRider(uint32_t riderIdx)
{
  const auto msg = RiderMessage(riderIdx);
  for (auto listener : this->GetActorListeners()) {
    if (listener->GetUserId() == Networking::InvalidUserId) {
      continue;
    }
    listener->SendToUser(msg, true);
  }
}

UpdatePropertyMessage MpObjectReference::RiderMessage(uint32_t riderIdx)
{
  return PreparePropertyMessage_(this, "riddenBy", std::to_string(riderIdx));
}

// a handoff through a door (ADR-047's note):
// the word for a game the record's move is about to unsubscribe
// (the old host outside the interior its actor just entered), sent before
// the grid forgets it so its engine demotes the copy it walked through;
// UpdateHoster reaches the listeners the move leaves (CellHostTest's door
// case, pipeline 3532: the old host never heard "hosted by other")
void MpObjectReference::TellHostedByOther(MpActor& game)
{
  if (game.GetUserId() == Networking::InvalidUserId) {
    return;
  }
  game.SendToUser(CreatePropertyMessage_(this, "isHostedByOther", "true"),
                  true);
}

void MpObjectReference::SetPropertyValueDump(const std::string& propertyName,
                                             const std::string& valueDump,
                                             bool isVisibleByOwner,
                                             bool isVisibleByNeighbor)
{
  auto msg = CreatePropertyMessage_(this, propertyName.c_str(), valueDump);
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.dynamicFields.SetValueDump(propertyName, valueDump);
  });
  if (isVisibleByNeighbor) {
    SendMessageToActorListeners(msg, true);
  } else if (isVisibleByOwner) {
    if (auto ac = AsActor()) {
      ac->GetActorToSendTo().SendToUser(msg, true);
    }
  }
  pImpl->setPropertyCalled = true;
}

void MpObjectReference::SetTeleportFlag(bool value)
{
  pImpl->teleportFlag = value;
}

void MpObjectReference::SetPosAndAngleSilent(const NiPoint3& pos,
                                             const NiPoint3& rot)
{
  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) {
      changeForm.position = pos;
      changeForm.angle = rot;
    },
    Mode::NoRequestSave);
}

void MpObjectReference::Delete()
{
  if (IsEspmForm()) {
    spdlog::warn("MpObjectReference::Delete {:x} - Attempt to delete non-FF "
                 "object, ignoring",
                 GetFormId());
    return;
  }

  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) { changeForm.isDeleted = true; });
  RemoveFromGridAndUnsubscribeAll();
}

void MpObjectReference::SetCount(uint32_t newCount)
{
  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) { changeForm.count = newCount; });
}

void MpObjectReference::SetAnimationVariableBool(
  AnimationVariableBool animationVariableBool, bool value)
{
  auto i = static_cast<size_t>(animationVariableBool);
  pImpl->animGraphHolder.boolVariables[i] = value;
}

void MpObjectReference::SetInventory(const Inventory& inv)
{
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.baseContainerAdded = true;
    changeForm.inv = inv;
  });
  if (auto actor = AsActor()) {
    actor->ForgetRemovedByServer(inv.entries); // the record holds them again
  }
  SendInventoryUpdate();
}

namespace {
// the OnItemAdded event AddItem raises for an item it added
void SendItemAdded(MpObjectReference& ref, uint32_t baseId, uint32_t count)
{
  if (auto worldState = ref.GetParent(); worldState->HasEspm()) {
    espm::LookupResult lookupRes =
      worldState->GetEspm().GetBrowser().LookupById(baseId);

    if (lookupRes.rec) {
      auto baseItem = VarValue(std::make_shared<EspmGameObject>(lookupRes));
      auto itemCount = VarValue(static_cast<int32_t>(count));
      auto itemReference =
        VarValue(static_cast<IGameObject*>(nullptr)); // TODO
      auto sourceContainer =
        VarValue(static_cast<IGameObject*>(nullptr)); // TODO
      VarValue args[4] = { baseItem, itemCount, itemReference,
                           sourceContainer };
      ref.SendPapyrusEvent("OnItemAdded", args, 4);
    } else {
      spdlog::warn("MpObjectReference::AddItem - failed to lookup item {:x}",
                   baseId);
    }
  }
}
}

void MpObjectReference::AddItem(uint32_t baseId, uint32_t count)
{
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.baseContainerAdded = true;
    changeForm.inv.AddItem(baseId, count);
  });
  // the record holds it again, so it is no longer the
  // server's removal (MpActor::RemovedByServer)
  if (auto actor = AsActor()) {
    actor->ForgetRemovedByServer({ { baseId, count } });
  }
  SendInventoryUpdate();
  SendItemAdded(*this, baseId, count);
}

void MpObjectReference::AddPlainItems(
  const std::vector<Inventory::Entry>& entries)
{
  if (entries.empty()) {
    return;
  }
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.baseContainerAdded = true;
    changeForm.inv.AddPlainItems(entries);
  });
  if (auto actor = AsActor()) {
    actor->ForgetRemovedByServer(entries); // the record holds them again
  }
  SendInventoryUpdate();
  for (const auto& entry : entries) {
    SendItemAdded(*this, entry.baseId, entry.count);
  }
}

void MpObjectReference::AddItems(const std::vector<Inventory::Entry>& entries)
{
  if (entries.size() > 0) {
    EditChangeForm([&](MpChangeFormREFR& changeForm) {
      changeForm.baseContainerAdded = true;
      changeForm.inv.AddItems(entries);
    });
    if (auto actor = AsActor()) {
      actor->ForgetRemovedByServer(entries); // the record holds them again
    }
    SendInventoryUpdate();
  }

  // for (const auto& entri : entries) {
  //   auto baseItem = VarValue(static_cast<int32_t>(entri.baseId));
  //   auto itemCount = VarValue(static_cast<int32_t>(entri.count));
  //   auto itemReference = VarValue((IGameObject*)nullptr);
  //   auto sourceContainer = VarValue((IGameObject*)nullptr);
  //   VarValue args[4] = { baseItem, itemCount, itemReference,
  //   sourceContainer
  //   }; SendPapyrusEvent("OnItemAdded", args, 4);
  // }
}

void MpObjectReference::RemoveItem(uint32_t baseId, uint32_t count,
                                   MpObjectReference* target)
{
  RemoveItems({ { baseId, count } }, target);
}

void MpObjectReference::RemoveItems(
  const std::vector<Inventory::Entry>& entries, MpObjectReference* target)
{
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.inv.RemoveItems(entries);
  });

  // an NPC's worn set stays inside its inventory whatever removes
  // the item (the server's console RemoveItem, a Papyrus RemoveItem on the
  // server's VM, a drop), as a take from a body already kept it
  // (TakeItemEvent, the loot strip). The body 29602 loaded naming
  // 0x13913 and 0x1b3a2 worn with none held ("1 of 13913 leave, worn here 1;
  // the record holds 0"), and the equipment word dressed a seat's copy in
  // them. A player's worn set is its own game's report, and an inventory
  // whose base container is not laid in yet is not the record's whole
  if (auto actor = AsActor(); actor && !actor->IsCreatedAsPlayer() &&
      ChangeForm().baseContainerAdded) {
    for (const auto& entry : entries) {
      actor->DropWornBeyondInventory(entry.baseId);
    }
  }

  if (target)
    target->AddItems(entries);

  SendInventoryUpdate();

  if (GetBaseType() == "CONT") {
    if (GetInventory().IsEmpty()) {
      spdlog::info("MpObjectReference::RemoveItems - {:x} requesting reloot",
                   this->GetFormId());
      RequestReloot();
    }
  }
}

void MpObjectReference::RemoveAllItems(MpObjectReference* target)
{
  auto prevInv = GetInventory();
  RemoveItems(prevInv.entries, target);
}

void MpObjectReference::RelootContainer()
{
  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) {
      changeForm.baseContainerAdded = false;
    },
    Mode::NoRequestSave);
  EnsureBaseContainerAdded(*GetParent()->espm);
}

void MpObjectReference::RegisterProfileId(int32_t profileId)
{
  auto worldState = GetParent();
  if (!worldState) {
    throw std::runtime_error("Not attached to WorldState");
  }

  if (profileId < 0) {
    throw std::runtime_error(
      "Negative profileId passed to RegisterProfileId, should be >= 0");
  }

  auto currentProfileId = ChangeForm().profileId;
  auto formId = GetFormId();

  if (currentProfileId > 0) {
    worldState->actorIdByProfileId[currentProfileId].erase(formId);
  }

  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) { changeForm.profileId = profileId; });

  if (profileId > 0) {
    worldState->actorIdByProfileId[profileId].insert(formId);
  }
}

void MpObjectReference::RegisterPrivateIndexedProperty(
  const std::string& propertyName, const std::string& propertyValueStringified)
{
  auto worldState = GetParent();
  if (!worldState) {
    throw std::runtime_error("Not attached to WorldState");
  }

  bool (*isNull)(const std::string&) = [](const std::string& s) {
    return s == "null" || s == "undefined" || s == "" || s == "''" ||
      s == "\"\"";
  };

  auto currentValueStringified =
    ChangeForm().dynamicFields.GetValueDump(propertyName);
  auto formId = GetFormId();
  if (!isNull(currentValueStringified)) {
    auto key = worldState->MakePrivateIndexedPropertyMapKey(
      propertyName, currentValueStringified);
    worldState->actorIdByPrivateIndexedProperty[key].erase(formId);
    spdlog::trace("MpObjectReference::RegisterPrivateIndexedProperty {:x} - "
                  "unregister {}",
                  formId, key);
  }

  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.dynamicFields.SetValueDump(propertyName,
                                          propertyValueStringified);
  });

  if (!isNull(propertyValueStringified)) {
    auto key = worldState->MakePrivateIndexedPropertyMapKey(
      propertyName, propertyValueStringified);
    worldState->actorIdByPrivateIndexedProperty[key].insert(formId);
    spdlog::trace(
      "MpObjectReference::RegisterPrivateIndexedProperty {:x} - register {}",
      formId, key);
  }
}

void MpObjectReference::Subscribe(MpObjectReference* emitter,
                                  MpObjectReference* listener)
{
  auto actorEmitter = emitter->AsActor();
  auto actorListener = listener->AsActor();
  if (!actorEmitter && !actorListener) {
    return;
  }
  // one subscription per pair: a pair subscribed already sends no second
  // create word (a merchant's container carried to a game, below, that the
  // game's grid pass also reaches)
  if (emitter->listeners && emitter->listeners->count(listener) != 0) {
    return;
  }

  // an
  // actor's record reaches a game through this subscription, so a roll it
  // has not had yet runs first (PartOne::EnsureFated): ahead of its scripts'
  // OnLoad below and of the create word, which then carries it, the fate
  // ahead of it. The roll's own equipment word (EquipBestWeapon) goes to
  // the listeners with a user it already has, and this listener joins its
  // sets only below, so nothing of the roll reaches a game ahead of its
  // create word
  if (actorEmitter && actorListener && actorEmitter != actorListener) {
    if (auto* worldState = emitter->GetParent();
        worldState && worldState->onActorSubscribe) {
      worldState->onActorSubscribe(*actorEmitter, *actorListener);
    }
  }

  if (!emitter->pImpl->onInitEventSent &&
      listener->GetChangeForm().profileId != -1) {
    emitter->pImpl->onInitEventSent = true;
    emitter->SendPapyrusEvent("OnInit");
    emitter->SendPapyrusEvent("OnCellLoad");
    emitter->SendPapyrusEvent("OnLoad");
  }

  const bool hasPrimitive = emitter->HasPrimitive();

  emitter->InitListenersAndEmitters();
  listener->InitListenersAndEmitters();

  auto [it, inserted] = emitter->listeners->insert(listener);

  if (actorListener && inserted) {
    emitter->actorListenerArray.push_back(actorListener);
  }

  listener->emitters->insert(emitter);

  if (!hasPrimitive) {
    emitter->callbacks->subscribe(emitter, listener);
    // a game that first sees an actor
    // hears the effects already running on it, after the actor's creation;
    // and the effects its host's
    // engine runs on it with a look, as recorded, unless it is that host
    if (actorEmitter && actorListener && actorEmitter != actorListener) {
      actorEmitter->SendMagicEffectsTo(*actorListener);
      actorEmitter->SendHostedEffectsTo(*actorListener);
    }
  }

  if (hasPrimitive) {
    if (!listener->emittersWithPrimitives) {
      listener->emittersWithPrimitives.reset(
        new std::map<MpObjectReference*, bool>);
    }
    listener->emittersWithPrimitives->insert({ emitter, false });
    // ADR-068 rung 4: a
    // primitive gets no create word, so the records a create word carries
    // (its ref state, its destruction, its scripts' record) are served at
    // its new subscription instead (PartOne, WorldState's
    // onPrimitiveSubscribe): the Temple's setStage trigger 0x3ac73, disabled
    // with refStateSeq 1, reached no late joiner
    if (auto* worldState = emitter->GetParent(); worldState &&
        worldState->onPrimitiveSubscribe && inserted && actorListener &&
        !actorEmitter) {
      worldState->onPrimitiveSubscribe(*emitter, *actorListener);
    }
  }

  if (actorEmitter && actorListener && actorEmitter != actorListener) {
    CarryMerchantContainers(*actorEmitter, *actorListener);
  }
}

void MpObjectReference::Unsubscribe(MpObjectReference* emitter,
                                    MpObjectReference* listener)
{
  auto actorEmitter = emitter->AsActor();
  auto actorListener = listener->AsActor();
  bool bothNonActors = !actorEmitter && !actorListener;
  if (bothNonActors) {
    return;
  }

  const bool hasPrimitive = emitter->HasPrimitive();
  // a pair no longer subscribed hears no second DestroyActor (a merchant's
  // container released with the merchant, below, that the game's grid pass
  // also drops)
  const bool subscribed =
    emitter->listeners && emitter->listeners->count(listener) != 0;

  if (!hasPrimitive && subscribed) {
    emitter->callbacks->unsubscribe(emitter, listener);
  }

  size_t numElementsErased =
    emitter->listeners ? emitter->listeners->erase(listener) : 0;

  if (actorListener && numElementsErased > 0) {
    emitter->actorListenerArray.erase(
      std::remove(emitter->actorListenerArray.begin(),
                  emitter->actorListenerArray.end(), actorListener),
      emitter->actorListenerArray.end());
  }

  if (listener->emitters) {
    listener->emitters->erase(emitter);
  }

  if (listener->emittersWithPrimitives && hasPrimitive) {
    listener->emittersWithPrimitives->erase(emitter);
  }

  if (actorEmitter && actorListener && actorEmitter != actorListener &&
      numElementsErased > 0) {
    ReleaseMerchantContainers(*actorEmitter, *actorListener);
  }
}

// ADR-063 (a container's opener owns it): a merchant's container travels
// with the merchant. A barter fills its menu from the container the
// merchant's vendor faction names (FACT VENC), which may stand in a cell of
// its own, so a game that sees the merchant and never loads that cell would
// never hear the container's record (its contents and restock day) before
// its barter fills. A game that sees a merchant is subscribed to each such
// container the server holds (a saved record of one is loaded for it), and
// the pair ends with the game's last merchant of the container, unless the
// container's own grid pairs them. The game's and the container's grid
// passes keep the pair (ForceSubscriptionsUpdate). A game is a played actor
void MpObjectReference::CarryMerchantContainers(MpActor& merchant,
                                                MpActor& game)
{
  auto* worldState = merchant.GetParent();
  if (!worldState || game.GetUserId() == Networking::InvalidUserId) {
    return;
  }
  const auto containers = merchant.GetMerchantContainers();
  if (containers.empty()) {
    return;
  }
  worldState->NoteMerchantContainers(merchant.GetFormId(), containers);
  for (uint32_t id : containers) {
    if (!worldState->HoldsRecord(id)) {
      // nothing recorded of it: every game's own copy is the record, and
      // its first load reaches the merchant's games by its own grid pass
      continue;
    }
    const auto& form = worldState->LookupFormById(id);
    MpObjectReference* container = form ? form->AsObjectReference() : nullptr;
    if (!container || container->AsActor() ||
        container->GetBaseType() != "CONT") {
      continue;
    }
    Subscribe(container, &game);
    Subscribe(&game, container);
  }
}

void MpObjectReference::ReleaseMerchantContainers(MpActor& merchant,
                                                  MpActor& game)
{
  auto* worldState = merchant.GetParent();
  if (!worldState) {
    return;
  }
  for (uint32_t id : merchant.GetMerchantContainers()) {
    const auto& form = worldState->LookupFormByIdNoLoad(id);
    MpObjectReference* container = form ? form->AsObjectReference() : nullptr;
    if (!container || !container->listeners ||
        container->listeners->count(&game) == 0 ||
        container->SeesMerchantGame(game) || container->GridPairs(game)) {
      continue;
    }
    Unsubscribe(container, &game);
    Unsubscribe(&game, container);
  }
}

// whether `game` still sees one of this container's merchants (its
// emitters, the forms it listens to, hold one whose factions name it)
bool MpObjectReference::SeesMerchantGame(MpActor& game) const
{
  auto* worldState = GetParent();
  if (!worldState) {
    return false;
  }
  const auto& sees = game.GetEmitters();
  for (uint32_t id : worldState->MerchantsOfContainer(GetFormId())) {
    const auto& form = worldState->LookupFormByIdNoLoad(id);
    MpActor* merchant = form ? form->AsActor() : nullptr;
    if (!merchant || sees.count(merchant) == 0) {
      continue;
    }
    const auto containers = merchant->GetMerchantContainers();
    if (std::find(containers.begin(), containers.end(), GetFormId()) !=
        containers.end()) {
      return true;
    }
  }
  return false;
}

// whether the grid pairs this reference and `other`: `other` stands in the
// squares around it in its cell or world
bool MpObjectReference::GridPairs(MpObjectReference& other)
{
  auto* worldState = GetParent();
  if (!worldState || other.GetCellOrWorld() != GetCellOrWorld()) {
    return false;
  }
  const auto worldOrCell = GetCellOrWorld().ToFormId(worldState->espmFiles);
  const auto pos = GetGridPos(GetPos());
  const auto& neighbors =
    worldState->GetNeighborsByPosition(worldOrCell, pos.first, pos.second);
  return neighbors.count(&other) != 0;
}

void MpObjectReference::SetLastAnimation(const std::string& lastAnimation)
{
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.lastAnimation = lastAnimation;
  });
}

std::optional<std::string> MpObjectReference::GetLastAnimation() const
{
  return ChangeForm().lastAnimation;
}

std::vector<MpChangeFormREFR::GraphVariable>
MpObjectReference::GetGraphVariables() const
{
  const auto& variables = ChangeForm().graphVariables;
  return variables ? *variables
                   : std::vector<MpChangeFormREFR::GraphVariable>();
}

namespace {
// one graph variable's name against another's without case, as the engine's
// BSFixedString compares a string (CommonLibSSE-NG
// include/RE/B/BSFixedString.h: its strncmp over _strnicmp), so the engine's
// one variable is kept once whatever case each call spelled it in
bool SameVariableName(const std::string& lhs, const std::string& rhs)
{
  return lhs.size() == rhs.size() &&
    std::equal(lhs.begin(), lhs.end(), rhs.begin(), [](char a, char b) {
           return std::tolower(static_cast<unsigned char>(a)) ==
             std::tolower(static_cast<unsigned char>(b));
         });
}
}

bool MpObjectReference::KeepGraphVariable(
  MpChangeFormREFR::GraphVariable variable)
{
  auto kept = GetGraphVariables();
  std::vector<skymp::rules::GraphVariableKept> slots;
  slots.reserve(kept.size());
  for (const auto& entry : kept) {
    slots.push_back(
      { SameVariableName(entry.name, variable.name), entry.seq });
  }
  const auto slot = skymp::rules::graph_variable_slot(
    rust::Slice<const skymp::rules::GraphVariableKept>(slots.data(),
                                                       slots.size()),
    variable.seq);
  if (slot.code == 0 && slot.index < kept.size()) {
    kept[slot.index] = std::move(variable);
  } else if (slot.code == 1) {
    kept.push_back(std::move(variable));
  } else {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.graphVariables = std::move(kept);
  });
  return true;
}

void MpObjectReference::SetNodeTextureSet(const std::string& node,
                                          const espm::LookupResult& textureSet,
                                          bool firstPerson)
{
  // This only changes var in database, SpSnippet is being sent in
  // PapyrusNetImmerse.cpp
  EditChangeForm([&](MpChangeForm& changeForm) {
    if (changeForm.setNodeTextureSet == std::nullopt) {
      changeForm.setNodeTextureSet = std::map<std::string, std::string>();
    }

    uint32_t textureSetId = textureSet.ToGlobalId(textureSet.rec->GetId());

    FormDesc textureSetFormDesc =
      FormDesc::FromFormId(textureSetId, GetParent()->espmFiles);

    changeForm.setNodeTextureSet->insert_or_assign(
      node, textureSetFormDesc.ToString());
  });
}

void MpObjectReference::SetNodeScale(const std::string& node, float scale,
                                     bool firstPerson)
{
  // This only changes var in database, SpSnippet is being sent in
  // PapyrusNetImmerse.cpp
  EditChangeForm([&](MpChangeForm& changeForm) {
    if (changeForm.setNodeScale == std::nullopt) {
      changeForm.setNodeScale = std::map<std::string, float>();
    }
    changeForm.setNodeScale->insert_or_assign(node, scale);
  });
}

void MpObjectReference::SetDisplayName(
  const std::optional<std::string>& newName)
{
  EditChangeForm(
    [&](MpChangeForm& changeForm) { changeForm.displayName = newName; });
}

const std::set<MpObjectReference*>& MpObjectReference::GetListeners() const
{
  static const std::set<MpObjectReference*> kEmptyListeners;
  return listeners ? *listeners : kEmptyListeners;
}

const std::vector<MpActor*>& MpObjectReference::GetActorListeners()
  const noexcept
{
  return actorListenerArray;
}

const std::set<MpObjectReference*>& MpObjectReference::GetEmitters() const
{
  static const std::set<MpObjectReference*> kEmptyEmitters;
  return emitters ? *emitters : kEmptyEmitters;
}

void MpObjectReference::RequestReloot(
  std::optional<std::chrono::system_clock::duration> time)
{
  if (!IsEspmForm()) {
    return;
  }

  if (GetParent()->IsRelootForbidden(baseType)) {
    return;
  }

  if (!time) {
    time = GetRelootTime();
  }
  if (!time) {
    return;
  }

  if (!ChangeForm().nextRelootDatetime) {
    // the record keeps the moment asked for,
    // not a full window from now; ApplyChangeForm asks for the time left at
    // a restart, and the full window here pushed every reloot a window later
    // per restart (M4's row, "the reloot timer that each restart pushes
    // later")
    EditChangeForm([&](MpChangeFormREFR& changeForm) {
      changeForm.nextRelootDatetime = std::chrono::system_clock::to_time_t(
        std::chrono::system_clock::now() + *time);
    });

    GetParent()->RequestReloot(*this, *time);
  }
}

void MpObjectReference::DoReloot()
{
  if (ChangeForm().nextRelootDatetime) {
    EditChangeForm([&](MpChangeFormREFR& changeForm) {
      changeForm.nextRelootDatetime = 0;
    });
    SetOpen(false);
    SetHarvested(false);
    // ADR-063: the server never rolls a container's contents; an owner's
    // report of them is the record (a first open's contents, a reset's
    // landed), so a container's wall-clock reloot (a "reloot" setting for
    // CONT, or a reference's own reloot time) leaves its record as it stands
    if (GetBaseType() == "CONT") {
      spdlog::info("[verb:containers] {:x}'s reloot leaves its contents' "
                   "record: the server rolls none",
                   GetFormId());
    } else {
      RelootContainer();
    }
  }
}

std::shared_ptr<std::chrono::time_point<std::chrono::system_clock>>
MpObjectReference::GetNextRelootMoment() const
{
  std::shared_ptr<std::chrono::time_point<std::chrono::system_clock>> res;
  if (ChangeForm().nextRelootDatetime) {
    res.reset(new std::chrono::time_point<std::chrono::system_clock>(
      std::chrono::system_clock::from_time_t(
        ChangeForm().nextRelootDatetime)));
  }
  return res;
}

MpChangeForm MpObjectReference::GetChangeForm() const
{
  MpChangeForm res = ChangeForm();

  if (GetParent() && !GetParent()->espmFiles.empty()) {
    res.formDesc = FormDesc::FromFormId(GetFormId(), GetParent()->espmFiles);
    res.baseDesc = FormDesc::FromFormId(GetBaseId(), GetParent()->espmFiles);
  } else {
    res.formDesc = res.baseDesc = FormDesc(GetFormId(), "");
  }

  return res;
}

void MpObjectReference::ApplyChangeForm(const MpChangeForm& changeForm)
{
  ANTIGO_CONTEXT_INIT(ctx);

  if (pImpl->setPropertyCalled) {
    GetParent()->logger->critical(
      "ApplyChangeForm called after SetProperty\n{}",
      ctx.Resolve().ToString());
    // std::terminate();
  }

  blockSaving = true;
  Viet::ScopedTask<MpObjectReference> unblockTask(
    [](MpObjectReference& self) { self.blockSaving = false; }, *this);

  const auto currentBaseId = GetBaseId();
  const auto newBaseId = changeForm.baseDesc.ToFormId(GetParent()->espmFiles);
  if (currentBaseId != newBaseId) {
    spdlog::error("Anomaly, baseId should never change ({:x} => {:x})",
                  currentBaseId, newBaseId);
  }

  if (ChangeForm().formDesc != changeForm.formDesc) {
    throw std::runtime_error("Expected formDesc to be " +
                             ChangeForm().formDesc.ToString() +
                             ", but found " + changeForm.formDesc.ToString());
  }

  if (changeForm.profileId >= 0) {
    RegisterProfileId(changeForm.profileId);
  }

  changeForm.dynamicFields.ForEachValueDump(
    [&](const std::string& propertyName, const std::string& valueDump) {
      static const std::string kPrefix = GetPropertyPrefixPrivateIndexed();
      bool startsWith = propertyName.compare(0, kPrefix.size(), kPrefix) == 0;
      if (startsWith) {
        RegisterPrivateIndexedProperty(propertyName, valueDump);
      }
    });

  // See https://github.com/skyrim-multiplayer/issue-tracker/issues/42
  EditChangeForm(
    [&](MpChangeFormREFR& f) {
      f = changeForm;

      // Fix: RequestReloot doesn't work with non-zero 'nextRelootDatetime'
      f.nextRelootDatetime = 0;

      // a container saved open has nobody in
      // it after a load (the occupant set is the session's), so it comes
      // back shut; a door keeps the state its record says
      if (f.isOpen && baseType == "CONT") {
        f.isOpen = false;
        spdlog::info("[verb:containers] {:x} saved open came back shut at "
                     "load",
                     GetFormId());
      }
      // a faction's relation to the players' faction is each player's own
      // (wire-rules player_relations): the world's kept writes naming it,
      // kept before that rule, leave the world's record at load
      if (f.worldForms && !f.worldForms->empty() && GetParent()) {
        auto& writes = *f.worldForms;
        const auto before = writes.size();
        writes.erase(
          std::remove_if(writes.begin(), writes.end(),
                         [&](const MpChangeFormREFR::WorldFormWrite& write) {
                           return NamesPlayersFaction(*GetParent(), write);
                         }),
          writes.end());
        if (writes.size() != before) {
          spdlog::info("[verb:scripts] {:x}: {} kept write(s) naming the "
                       "players' faction left the world's record at load; "
                       "each player's own record keeps its own",
                       GetFormId(), before - writes.size());
        }
      }
    },
    Mode::NoRequestSave);
  // a moment saved for a reference with no wall-clock reloot (the hour's,
  // before one clock) is dropped: its record returns at its cell's reset
  if (changeForm.nextRelootDatetime && GetRelootTime()) {
    auto tp =
      std::chrono::system_clock::from_time_t(changeForm.nextRelootDatetime);

    // Fix: Handle situations when the server is stopped at the 'tp' moment
    if (tp < std::chrono::system_clock::now()) {
      tp = std::chrono::system_clock::now() + std::chrono::milliseconds(1);
    }

    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
      tp - std::chrono::system_clock::now());
    RequestReloot(ms);
  }

  // Perform all required grid operations
  // Mirrors MpActor impl
  if (!AsActor()) {
    changeForm.isDisabled ? Disable() : Enable();
    SetCellOrWorldObsolete(changeForm.worldOrCellDesc);
    SetPos(changeForm.position);
  }
}

const DynamicFields& MpObjectReference::GetDynamicFields() const
{
  return ChangeForm().dynamicFields;
}

std::vector<QuestStageDone> MpObjectReference::GetQuestStages() const
{
  const auto& stages = ChangeForm().questStages;
  return stages ? *stages : std::vector<QuestStageDone>();
}

bool MpObjectReference::SetQuestStages(std::vector<QuestStageDone> stages)
{
  if (stages == GetQuestStages()) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.questStages = std::move(stages);
  });
  return true;
}

std::vector<MpChangeFormREFR::AliasFill> MpObjectReference::GetAliasFills()
  const
{
  const auto& fills = ChangeForm().aliasFills;
  return fills ? *fills : std::vector<MpChangeFormREFR::AliasFill>();
}

bool MpObjectReference::SetAliasFills(
  std::vector<MpChangeFormREFR::AliasFill> fills)
{
  if (fills == GetAliasFills()) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.aliasFills = std::move(fills);
  });
  return true;
}

std::vector<MapMarker> MpObjectReference::GetMapMarkers() const
{
  const auto& markers = ChangeForm().mapMarkers;
  return markers ? *markers : std::vector<MapMarker>();
}

bool MpObjectReference::RecordMapMarker(const FormDesc& refr, bool canTravel)
{
  const auto& recorded = ChangeForm().mapMarkers;
  if (recorded) {
    for (const auto& marker : *recorded) {
      if (marker.refr == refr &&
          skymp::rules::map_marker_travel_after(marker.canTravel, canTravel) ==
            marker.canTravel) {
        return false;
      }
    }
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    if (!changeForm.mapMarkers) {
      changeForm.mapMarkers.emplace();
    }
    auto& markers = *changeForm.mapMarkers;
    for (auto& marker : markers) {
      if (marker.refr == refr) {
        marker.canTravel =
          skymp::rules::map_marker_travel_after(marker.canTravel, canTravel);
        return;
      }
    }
    markers.push_back(MapMarker{ refr, canTravel });
  });
  return true;
}

bool MpObjectReference::SetMapMarkers(std::vector<MapMarker> markers)
{
  if (markers == GetMapMarkers()) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.mapMarkers = std::move(markers);
  });
  return true;
}

std::vector<PlayerGlobal> MpObjectReference::GetWorldGlobals() const
{
  const auto& globals = ChangeForm().worldGlobals;
  return globals ? *globals : std::vector<PlayerGlobal>();
}

bool MpObjectReference::SetWorldGlobals(std::vector<PlayerGlobal> globals)
{
  if (globals == GetWorldGlobals()) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.worldGlobals = std::move(globals);
  });
  return true;
}

std::vector<MpChangeFormREFR::WorldFormWrite>
MpObjectReference::GetWorldForms() const
{
  const auto& writes = ChangeForm().worldForms;
  return writes ? *writes : std::vector<MpChangeFormREFR::WorldFormWrite>();
}

bool MpObjectReference::SetWorldForms(
  std::vector<MpChangeFormREFR::WorldFormWrite> writes)
{
  if (writes == GetWorldForms()) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.worldForms = std::move(writes);
  });
  return true;
}

std::vector<MpChangeFormREFR::CellLeftHour>
MpObjectReference::GetCellLeftHours() const
{
  const auto& hours = ChangeForm().cellLeftHours;
  return hours ? *hours : std::vector<MpChangeFormREFR::CellLeftHour>();
}

bool MpObjectReference::SetCellLeftHours(
  std::vector<MpChangeFormREFR::CellLeftHour> hours)
{
  if (hours == GetCellLeftHours()) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.cellLeftHours = std::move(hours);
  });
  return true;
}

std::vector<MpChangeFormREFR::QuestRun> MpObjectReference::GetQuestRuns() const
{
  const auto& runs = ChangeForm().questRuns;
  return runs ? *runs : std::vector<MpChangeFormREFR::QuestRun>();
}

bool MpObjectReference::SetQuestRuns(
  std::vector<MpChangeFormREFR::QuestRun> runs)
{
  if (runs == GetQuestRuns()) {
    return false;
  }
  EditChangeForm(
    [&](MpChangeForm& changeForm) { changeForm.questRuns = std::move(runs); });
  return true;
}

std::vector<MpChangeFormREFR::ScriptVariable>
MpObjectReference::GetScriptVariables() const
{
  const auto& variables = ChangeForm().scriptVariables;
  return variables ? *variables
                   : std::vector<MpChangeFormREFR::ScriptVariable>();
}

bool MpObjectReference::SetScriptVariables(
  std::vector<MpChangeFormREFR::ScriptVariable> variables)
{
  if (variables == GetScriptVariables()) {
    return false;
  }
  EditChangeForm([&](MpChangeForm& changeForm) {
    changeForm.scriptVariables = std::move(variables);
  });
  return true;
}

std::optional<FormDesc> MpObjectReference::GetPlacedBySpell() const
{
  return ChangeForm().placedBySpell;
}

std::optional<uint32_t> MpObjectReference::GetRefStateSeq() const
{
  return ChangeForm().refStateSeq;
}

void MpObjectReference::SetRefState(bool disabled, bool deleted, uint32_t seq)
{
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.isDeleted = deleted;
    changeForm.refStateSeq = seq;
  });
  if (disabled) {
    Disable();
  } else {
    Enable();
  }
  // the stamp above may name the sequence now; the record's is the call's
  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) { changeForm.refStateSeq = seq; });
  if (!AsActor()) {
    ForceSubscriptionsUpdate();
  }
}

bool MpObjectReference::KeepsGridWhileDisabled() const
{
  return (IsEspmForm() || IsCreatedCopy()) && !AsActor() &&
    ChangeForm().refStateSeq.has_value();
}

bool MpObjectReference::IsCreatedCopy() const
{
  const auto& placed = ChangeForm().placedByScript;
  return placed.has_value() && placed->self.file.empty();
}

void MpObjectReference::SetCreatedRefState(bool disabled,
                                           std::optional<uint32_t> seq)
{
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.isDisabled = disabled;
    if (seq) {
      changeForm.refStateSeq = *seq;
    }
  });
  if (!disabled) {
    ForceSubscriptionsUpdate();
  }
}

std::optional<MpChangeFormREFR::PlacedByScript>
MpObjectReference::GetPlacedByScript() const
{
  return ChangeForm().placedByScript;
}

void MpObjectReference::SetPlacedByScript(const FormDesc& self,
                                          const FormDesc& base)
{
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.placedByScript = MpChangeFormREFR::PlacedByScript{ self, base };
  });
}

void MpObjectReference::MarkDisabledByFiles()
{
  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) { changeForm.isDisabled = true; },
    Mode::NoRequestSave);
}

void MpObjectReference::SetPlacedBySpell(const FormDesc& spell)
{
  if (ChangeForm().placedBySpell == spell) {
    return;
  }
  EditChangeForm(
    [&](MpChangeForm& changeForm) { changeForm.placedBySpell = spell; });
}

void MpObjectReference::SetCellOrWorldObsolete(const FormDesc& newWorldOrCell)
{
  auto worldState = GetParent();
  if (!worldState) {
    return;
  }

  auto worldOrCell =
    ChangeForm().worldOrCellDesc.ToFormId(worldState->espmFiles);

  everSubscribedOrListened = false;
  auto gridIterator = worldState->grids.find(worldOrCell);
  if (gridIterator != worldState->grids.end()) {
    gridIterator->second.grid->Forget(this);
  }

  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.worldOrCellDesc = newWorldOrCell;
  });
}

void MpObjectReference::VisitNeighbours(const Visitor& visitor)
{
  if (IsDisabled()) {
    return;
  }

  auto worldState = GetParent();
  if (!worldState) {
    return;
  }

  auto worldOrCell =
    ChangeForm().worldOrCellDesc.ToFormId(worldState->espmFiles);

  auto gridIterator = worldState->grids.find(worldOrCell);
  if (gridIterator == worldState->grids.end()) {
    return;
  }

  auto& grid = gridIterator->second;
  auto pos = GetGridPos(GetPos());
  auto& neighbours =
    worldState->GetNeighborsByPosition(worldOrCell, pos.first, pos.second);
  for (auto neighbour : neighbours) {
    visitor(neighbour);
  }
}

void MpObjectReference::SendPapyrusEvent(const char* eventName,
                                         const VarValue* arguments,
                                         size_t argumentsCount)
{
  if (!pImpl->scriptsInited) {
    InitScripts();
    pImpl->scriptsInited = true;
  }
  return MpForm::SendPapyrusEvent(eventName, arguments, argumentsCount);
}

void MpObjectReference::Init(WorldState* parent, uint32_t formId,
                             bool hasChangeForm)
{
  MpForm::Init(parent, formId, hasChangeForm);

  // We should queue created form for saving as soon as it is initialized
  const auto mode = (!hasChangeForm && !IsEspmForm()) ? Mode::RequestSave
                                                      : Mode::NoRequestSave;

  EditChangeForm(
    [&](MpChangeFormREFR& changeForm) {
      changeForm.formDesc =
        FormDesc::FromFormId(formId, GetParent()->espmFiles);
    },
    mode);

  auto refrId = GetFormId();
  if (parent->HasEspm() && IsEspmForm() && !AsActor()) {
    auto lookupRes = parent->GetEspm().GetBrowser().LookupById(refrId);
    auto data = espm::GetData<espm::REFR>(refrId, parent);
    for (auto& info : data.activationParents) {
      auto activationParent = lookupRes.ToGlobalId(info.refrId);

      // Using WorldState for that, because we don't want search (potentially
      // load) other references during OnInit
      parent->activationChildsByActivationParent[activationParent].insert(
        { refrId, info.delay });
    }
    // every object property of the reference's attached scripts is a link
    // its scripts may activate, whatever the script or the property is named
    // (ADR-063: what a record carries decides, never a name). It goes into
    // its own table (WorldState::scriptActivationLinks), never the XAPR one:
    // the script picks which of them to activate and when (a puzzle lever's
    // gate on a solved puzzle, its dart ports on a failed one), so
    // ActivateChilds must not fire them with the object's activation. The
    // table lets the host's report of the script's own Activate on one pass
    // ActionListener::OnLinkedActivation's link check.
    if (lookupRes.rec) {
      espm::ScriptData scriptData;
      lookupRes.rec->GetScriptData(&scriptData, parent->GetEspmCache());
      for (const auto& script : scriptData.scripts) {
        if (script.status == 3) {
          continue;
        }
        for (const auto& property : script.properties) {
          if (property.type != espm::Property::Type::Object ||
              !property.value.formId) {
            continue;
          }
          parent->scriptActivationLinks[refrId].insert(
            lookupRes.ToGlobalId(property.value.formId));
        }
      }
    }
  }
}

void MpObjectReference::FlushUnsavedEdit()
{
  if (!HasUnsavedEdit()) {
    return;
  }
  EditChangeForm([](MpChangeForm&) {}, Mode::RequestSave);
}

bool MpObjectReference::IsLocationSavingNeeded() const
{
  auto last = GetLastSaveRequestMoment();
  return !last ||
    std::chrono::system_clock::now() - *last > std::chrono::seconds(30);
}

void MpObjectReference::GivePickupItemsToActivationSource(
  MpObjectReference& activationSource, const espm::LookupResult& base)
{
  auto& loader = GetParent()->GetEspm();
  auto& compressedFieldsCache = GetParent()->GetEspmCache();
  auto t = base.rec->GetType();

  // A dropped stack that carried extras or a created form keeps them as this
  // copy's own rows (MpActor::DropItem), and its pickup gives those rows back
  // as they were dropped: the enchanted weapon with its charge and name, the
  // tempered one with its health, the brewed potion by its definition
  if (espm::utils::IsItem(t) && !GetInventory().IsEmpty()) {
    const auto rows = GetInventory().entries;
    SetInventory(Inventory());
    activationSource.AddItems(rows);
    spdlog::info("[verb:craft] {:x} picks up {:x}: {} row(s) given back with "
                 "their extras",
                 activationSource.GetFormId(), GetFormId(), rows.size());
    return;
  }

  auto mapping = loader.GetBrowser().GetCombMapping(base.fileIdx);
  uint32_t resultItem = 0;
  if (espm::utils::Is<espm::TREE>(t)) {
    auto data =
      espm::Convert<espm::TREE>(base.rec)->GetData(compressedFieldsCache);
    resultItem = espm::utils::GetMappedId(data.resultItem, *mapping);
  }

  if (espm::utils::Is<espm::FLOR>(t)) {
    auto data =
      espm::Convert<espm::FLOR>(base.rec)->GetData(compressedFieldsCache);
    resultItem = espm::utils::GetMappedId(data.resultItem, *mapping);
  }

  if (espm::utils::Is<espm::LIGH>(t)) {
    auto res =
      espm::Convert<espm::LIGH>(base.rec)->GetData(compressedFieldsCache);
    bool isTorch = res.data.flags & espm::LIGH::Flags::CanBeCarried;
    if (!isTorch) {
      return;
    }
    resultItem = espm::utils::GetMappedId(base.rec->GetId(), *mapping);
  }

  if (resultItem == 0) {
    resultItem = espm::utils::GetMappedId(base.rec->GetId(), *mapping);
  }

  auto resultItemLookupRes = loader.GetBrowser().LookupById(resultItem);
  auto leveledItem = espm::Convert<espm::LVLI>(resultItemLookupRes.rec);
  if (leveledItem) {
    const auto kCountMult = 1;
    auto map = LeveledListUtils::EvaluateListRecurse(
      loader.GetBrowser(), resultItemLookupRes, kCountMult,
      kPlayerCharacterLevel, chanceNoneOverride.get());
    for (auto& p : map) {
      activationSource.AddItem(p.first, p.second);
    }
  } else {
    activationSource.AddItem(resultItem, PickupCount());
  }
}

uint32_t MpObjectReference::PickupCount() const
{
  auto& loader = GetParent()->GetEspm();
  auto& compressedFieldsCache = GetParent()->GetEspmCache();
  auto refrRecord =
    espm::Convert<espm::REFR>(loader.GetBrowser().LookupById(GetFormId()).rec);

  uint32_t countRecord =
    refrRecord ? refrRecord->GetData(compressedFieldsCache).count : 1;

  uint32_t countChangeForm = ChangeForm().count;

  constexpr uint32_t kCountDefault = 1;

  return std::max(kCountDefault, std::max(countRecord, countChangeForm));
}

uint32_t MpObjectReference::GetPickupGrantee() const
{
  return std::chrono::steady_clock::now() < pickupGrantUntil ? pickupGrantee
                                                             : 0;
}

// A player's pickup of a game-file item is its own engine's: the owner test,
// the steal alarm and its witnesses, the stolen mark and the move into the
// inventory all run inside the player's PickUpObject (CommonLibSSE-NG
// include/RE/A/Actor.h:402, slot 0CC), reached from the item's Activate
// (TESBoundObject slot 37). The item's activation is blocked on every seat,
// so the server answers the player's activation: it grants the reference to
// that one taker and tells its game to run the activation's default
// processing, which passes the block (ObjectReference.Activate with
// abDefaultProcessingOnly, as a door's walk-through does). The take is
// recorded from the taker's report of what its engine added (TakeByEngine).
// While the grant stands, any other player's activation is refused, so no
// second engine runs a pickup of it. Not granted: a readable book, which
// reaches here only at its Take (its open answers earlier), the Book Menu's
// own pickup, whose grant is the open (IsBookReadBy; TakeByEngine reads the
// open); a server-made copy, whose rows are the record's
// (GivePickupItemsToActivationSource); an actor no user plays.
bool MpObjectReference::GrantPickupToEngine(
  MpObjectReference& activationSource, espm::Type t, bool reportedByHost)
{
  auto actor = activationSource.AsActor();
  if (!actor || reportedByHost ||
      actor->GetUserId() == Networking::InvalidUserId || !IsEspmForm() ||
      !espm::utils::IsItem(t) ||
      IsBookReadBy(activationSource, reportedByHost)) {
    return false;
  }
  const uint32_t grantee = GetPickupGrantee();
  if (grantee != 0 && grantee != actor->GetFormId()) {
    spdlog::info("[verb:pickup] E_PICKUP_GRANTED: {:x} picks up {:x}; it is "
                 "granted to {:x}, whose own engine's pickup is under way; "
                 "refused",
                 actor->GetFormId(), GetFormId(), grantee);
    return true;
  }
  if (grantee != 0) {
    // the taker's own activation again before its report: one grant, one
    // pickup, so its game is not told twice
    spdlog::info("[verb:pickup] {:x} picks up {:x} again; its grant stands, "
                 "its report awaited",
                 actor->GetFormId(), GetFormId());
    return true;
  }
  pickupGrantee = actor->GetFormId();
  pickupGrantUntil = std::chrono::steady_clock::now() + kPickupGrant;

  SpSnippetObjectArgument takerArgument;
  takerArgument.formId = actor->GetFormId();
  takerArgument.type = "ObjectReference";
  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    args{ takerArgument, true };
  SpSnippet("ObjectReference", "Activate", args, GetFormId())
    .Execute(actor, SpSnippetMode::kNoReturnResult);
  spdlog::info("[verb:pickup] {:x} picks up {:x} (base {:x}): granted, its "
               "own engine's pickup runs; the record waits for its report",
               actor->GetFormId(), GetFormId(), GetBaseId());
  return true;
}

espm::LookupResult MpObjectReference::LeveledPlacementList() const
{
  auto& br = GetParent()->GetEspm().GetBrowser();
  const auto refrLookup = br.LookupById(GetFormId());
  auto refrRecord = espm::Convert<espm::REFR>(refrLookup.rec);
  if (!refrRecord) {
    return espm::LookupResult();
  }
  const auto data = refrRecord->GetData(GetParent()->GetEspmCache());
  if (!data.leveledItemBaseId) {
    return espm::LookupResult();
  }
  auto mapping = br.GetCombMapping(refrLookup.fileIdx);
  const uint32_t listId =
    espm::utils::GetMappedId(data.leveledItemBaseId, *mapping);
  return br.LookupById(listId);
}

std::optional<uint32_t> MpObjectReference::GetLeveledPick() const
{
  const auto& pick = ChangeForm().leveledPick;
  auto* worldState = GetParent();
  if (!pick || !worldState) {
    return std::nullopt;
  }
  try {
    if (const uint32_t pickId = pick->ToFormId(worldState->espmFiles)) {
      return pickId;
    }
  } catch (const std::exception& e) {
    spdlog::warn("[verb:npc-fate] {:x}'s recorded roll {} is no form of the "
                 "running load order: {}",
                 GetFormId(), pick->ToString(), e.what());
  }
  return std::nullopt;
}

bool MpObjectReference::IsRollablePlacement() const
{
  if (rollablePlacement) {
    return *rollablePlacement;
  }
  bool rollable = false;
  auto* worldState = GetParent();
  if (worldState && worldState->HasEspm() && GetFormId() < 0xff000000 &&
      !AsActor() && GetBaseId() != 0) {
    auto& br = worldState->GetEspm().GetBrowser();
    const auto base = br.LookupById(GetBaseId());
    if (base.rec && espm::utils::IsItem(base.rec->GetType())) {
      const auto list = LeveledPlacementList();
      rollable = list.rec && list.rec->GetType() == espm::LVLI::kType &&
        LeveledListUtils::RollsOneItem(br, list);
    }
  }
  rollablePlacement = rollable;
  return rollable;
}

bool MpObjectReference::RecordLeveledPick(uint16_t loaderLevel,
                                          const char* why)
{
  auto* worldState = GetParent();
  if (!worldState) {
    return false;
  }
  const uint16_t level = worldState->RollLevelAt(
    GetFormId(), GetCellOrWorld().ToFormId(worldState->espmFiles), GetPos(),
    loaderLevel);
  const auto list = LeveledPlacementList();
  const auto picks = LeveledListUtils::EvaluateListRecurse(
    worldState->GetEspm().GetBrowser(), list, 1, level);
  if (picks.size() != 1 || picks.begin()->second != 1 ||
      picks.begin()->first == 0) {
    spdlog::warn("[verb:npc-fate] {:x}'s leveled list {:x} gave {} item(s) "
                 "at level {}: nothing recorded, the engine's roll stands",
                 GetFormId(), list.ToGlobalId(list.rec->GetId()), picks.size(),
                 level);
    return false;
  }
  const uint32_t pick = picks.begin()->first;
  EditChangeForm([&](MpChangeFormREFR& changeForm) {
    changeForm.leveledPick = FormDesc::FromFormId(pick, worldState->espmFiles);
    changeForm.fateLevel = loaderLevel;
  });
  spdlog::info("[verb:npc-fate] {:x} (base {:x}) {}: {:x} at level {} (the "
               "loader's {})",
               GetFormId(), GetBaseId(), why, pick, level, loaderLevel);
  return true;
}

bool MpObjectReference::RollLeveledPickIfUnrolled(uint16_t loaderLevel)
{
  if (!IsRollablePlacement() || GetLeveledPick()) {
    return false;
  }
  return RecordLeveledPick(loaderLevel, "rolled at its first pass");
}

bool MpObjectReference::RerollLeveledPick()
{
  if (!IsRollablePlacement()) {
    return false;
  }
  return RecordLeveledPick(ChangeForm().fateLevel.value_or(1), "rolled again");
}

bool MpObjectReference::StandsForItem(uint32_t itemBaseId) const
{
  // ADR-049: a placed leveled item the server rolled stands for its
  // recorded roll alone, the base every engine was sent
  if (const auto pick = GetLeveledPick()) {
    return itemBaseId == *pick;
  }
  if (itemBaseId != 0 && itemBaseId == GetBaseId()) {
    return true;
  }
  const auto listLookup = LeveledPlacementList();
  if (!listLookup.rec) {
    return false;
  }
  const auto rolls =
    LeveledListUtils::Reach(GetParent()->GetEspm().GetBrowser(), listLookup);
  return std::find(rolls.begin(), rolls.end(), itemBaseId) != rolls.end();
}

uint32_t MpObjectReference::PickupMost(uint32_t itemBaseId) const
{
  const uint32_t held = PickupCount();
  // ADR-049: a recorded roll is one item a roll, so its count is the held
  const auto listLookup =
    GetLeveledPick() ? espm::LookupResult() : LeveledPlacementList();
  if (!listLookup.rec) {
    return held;
  }
  const uint32_t roll = LeveledListUtils::MostOf(
    GetParent()->GetEspm().GetBrowser(), listLookup, itemBaseId);
  const uint64_t most =
    static_cast<uint64_t>(held) * std::max<uint64_t>(1, roll);
  return static_cast<uint32_t>(
    std::min<uint64_t>(most, std::numeric_limits<uint32_t>::max()));
}

// The taker's report of its engine's pickup (TakeItem from this reference):
// R1, the taker's engine computes the take and the server validates that it
// was granted (the item's grant, or a book's open: the Book Menu's Take is
// that engine's pickup), that the reference is still placed, that the base
// is the reference's own or one its leveled list can roll (the server's
// recorded roll alone, when it rolled the placement: ADR-049), and that the
// count is within what it holds. The stack's owner, the engine's stolen
// mark, is recorded as reported, unvalidated, as a container take's is.
// A refused report resends the taker its own inventory.
void MpObjectReference::TakeByEngine(MpActor& ac, const Inventory::Entry& e)
{
  const auto refuse = [&](const char* code, const std::string& why) {
    spdlog::warn("[verb:pickup] {}: {:x} reports its pickup of {:x} ({} of "
                 "{:x}); {}; refused, the taker resynced",
                 code, ac.GetFormId(), GetFormId(), e.count, e.baseId, why);
    ResyncAfterRefusedMove(ac);
  };
  if (IsHarvested() || IsDisabled() || IsDeleted()) {
    return refuse("E_PICKUP_TAKEN", "the reference is taken already");
  }
  const bool granted = GetPickupGrantee() == ac.GetFormId() ||
    (GetPickupGrantee() == 0 && ac.GetOpenBook() != 0 &&
     ac.GetOpenBook() == GetFormId());
  if (!granted) {
    return refuse("E_PICKUP_NOT_GRANTED",
                  "no grant of it to this taker stands");
  }
  if (!StandsForItem(e.baseId)) {
    const auto pick = GetLeveledPick();
    return refuse("E_PICKUP_BASE",
                  pick ? fmt::format("the reference stands for its recorded "
                                     "roll {:x}",
                                     *pick)
                       : fmt::format("the reference stands for {:x} or a "
                                     "roll of its leveled list",
                                     GetBaseId()));
  }
  const uint32_t most = PickupMost(e.baseId);
  if (e.count == 0 || e.count > most) {
    return refuse("E_PICKUP_COUNT",
                  fmt::format("the reference holds {}", most));
  }
  pickupGrantee = 0;
  pickupGrantUntil = {};
  ac.AddItems({ e });
  SendItemAdded(ac, e.baseId, e.count);
  SetHarvested(true);
  RequestReloot();
  spdlog::info("[verb:pickup] {:x} picks up {:x}: {} of {:x}{} recorded from "
               "its own engine's pickup",
               ac.GetFormId(), GetFormId(), e.count, e.baseId,
               e.ownerId ? fmt::format(", owner {:x}", *e.ownerId)
                         : std::string());
}

bool MpObjectReference::IsCorpse()
{
  // a server-made
  // NPC, a 0xff id with an NPC base, is a corpse to the server as a
  // game-file actor is. The id's range stood here, so a player's E on the
  // body of a server-made NPC matched no branch of
  // ProcessActivateNormal and was dropped with no line. A player's actor is
  // the one dead actor that is no corpse (its death takes the respawn path),
  // told apart as the NPC rule is everywhere else: IsCreatedAsPlayer, a 0xff
  // id with the player base or none (MpActor.cpp).
  auto actor = AsActor();
  return actor && actor->IsDead() && !actor->IsCreatedAsPlayer();
}

bool MpObjectReference::IsBookReadBy(const MpObjectReference& activationSource,
                                     bool reportedByHost) const
{
  // the book branch's own predicate (ProcessActivateNormal): only a player's
  // game ever has a book open
  const auto actorActivator = activationSource.AsActor();
  if (!actorActivator || reportedByHost ||
      actorActivator->GetUserId() == Networking::InvalidUserId) {
    return false;
  }
  auto worldState = GetParent();
  if (!worldState || !worldState->HasEspm() || !GetBaseId()) {
    return false;
  }
  auto base = worldState->GetEspm().GetBrowser().LookupById(GetBaseId());
  if (!base.rec || !espm::utils::Is<espm::BOOK>(base.rec->GetType())) {
    return false;
  }
  return !espm::Convert<espm::BOOK>(base.rec)
            ->GetData(worldState->GetEspmCache())
            .IsFlagSet(espm::BOOK::Flags::TeachesSpell);
}

bool MpObjectReference::IsBookTakeBy(const MpObjectReference& activationSource,
                                     bool reportedByHost) const
{
  const auto actorActivator = activationSource.AsActor();
  return actorActivator && actorActivator->GetOpenBook() == GetFormId() &&
    IsBookReadBy(activationSource, reportedByHost);
}

void MpObjectReference::ProcessActivateNormal(
  MpObjectReference& activationSource, bool reportedByHost,
  const Inventory* openerContents)
{
  auto actorActivator = activationSource.AsActor();
  // the player's activation of anything else
  // ends its open book (the book branch below), before any early return; a
  // skill book's held record goes to its game there (MpActor::EndOpenBook)
  if (actorActivator && actorActivator->GetOpenBook() != 0 &&
      actorActivator->GetOpenBook() != GetFormId()) {
    actorActivator->EndOpenBook();
  }

  auto worldState = GetParent();
  auto& loader = GetParent()->GetEspm();

  auto base = loader.GetBrowser().LookupById(GetBaseId());
  if (!base.rec || !GetBaseId()) {
    return spdlog::error("MpObjectReference::ProcessActivate {:x} - doesn't "
                         "have base form, activationSource is {:x}",
                         GetFormId(), activationSource.GetFormId());
  }

  if (IsDeleted()) {
    return spdlog::warn("MpObjectReference::ProcessActivate {:x} - deleted "
                        "object, activationSource is {:x}",
                        GetFormId(), activationSource.GetFormId());
  }

  if (IsDisabled()) {
    return spdlog::warn("MpObjectReference::ProcessActivate {:x} - disabled "
                        "object, activationSource is {:x}",
                        GetFormId(), activationSource.GetFormId());
  }

  auto t = base.rec->GetType();

  // a player's activation of a locked door or
  // container opens for its key alone (R0); without it the player's game is
  // told to run the engine's own activation on its locked reference (the
  // lockpicking menu, the "requires key" box), and the unlock comes back as
  // a LockReport. A host's report or a non-actor activator (a script, a
  // parent) passes the lock as the engine's own linked activations do.
  if (actorActivator && !reportedByHost) {
    if (const auto lock = GetLock(); lock && lock->locked) {
      skymp::rules::LockStateRow row{};
      row.level = lock->level;
      row.key = lock->key;
      row.locked = lock->locked;
      row.broken = lock->broken;
      const bool hasKey = lock->key != 0 &&
        actorActivator->GetInventory().GetItemCount(lock->key) > 0;
      const auto verdict = skymp::rules::lock_activation(row, hasKey);
      if (verdict.verdict == 1) {
        MpChangeFormREFR::Lock opened = *lock;
        opened.locked = false;
        spdlog::info("[verb:locks] {:x} opens {:x} with its key {:x}",
                     actorActivator->GetFormId(), GetFormId(), lock->key);
        SetLock(opened);
      } else if (verdict.verdict == 2 && !LockRecorded()) {
        // no game has written this lock, so the game file's seed
        // is no server fact (LockRecorded). The player's game decides by its
        // own engine's lock: locked, the engine's lockpicking runs as for any
        // locked reference; unlocked (a shop's door by day, which the
        // owner's schedule opened in that engine), the game reports its
        // engine's lock and activates again (LockService), and the report is
        // taken as the lock's (PromptedOnUnrecordedLock)
        unrecordedPromptTo = actorActivator->GetFormId();
        unrecordedPromptAt = std::chrono::steady_clock::now();
        spdlog::info("[verb:locks] E_ACTIVATE_LOCKED: {:x} activates {:x} "
                     "(level {}, key {:x}); the player's game is prompted, "
                     "and decides by its engine's lock, since no game wrote "
                     "this one (the game file's seed)",
                     actorActivator->GetFormId(), GetFormId(), lock->level,
                     lock->key);
        SendLockPrompt(*actorActivator);
        return;
      } else if (verdict.verdict == 2) {
        spdlog::info("[verb:locks] E_ACTIVATE_LOCKED: {:x} activates {:x} "
                     "(level {}, key {:x}); the player's game is prompted",
                     actorActivator->GetFormId(), GetFormId(), lock->level,
                     lock->key);
        SendLockPrompt(*actorActivator);
        return;
      }
    }
  }

  bool pickable = espm::utils::Is<espm::TREE>(t) ||
    espm::utils::Is<espm::FLOR>(t) || espm::utils::IsItem(t);

  // a world book's "Read" put the book in the
  // bag, since the branch
  // below picks up any item. Vanilla's TESObjectBOOK::Activate opens the
  // Book Menu for the player unless the book teaches a spell (a spell tome is
  // picked up in the world), and the menu's Take is the pickup (the static
  // read, as the code assumes). So a player's own
  // activation of a world book gets flora's reply, the open (its game runs
  // the engine's own activation, whose Book Menu is that game's alone, R3),
  // and takes nothing; its next activation of the same book is the Take
  // (assumed: the shape the client half reports it in, unbuilt until the
  // read), and the pickup below runs as it always has. The open is forgotten
  // at the take, at the menu's closing activation (ProcessActivateSecond),
  // at the player's activation of anything else that reaches this function
  // (its first lines; its menu has closed by then; an activation refused or
  // blocked before it keeps the open) and at its disconnect. Every other
  // activator and every other item keeps the pickup exactly as it was (only
  // a player's game ever has a book open, and nothing else here asks who
  // plays the activator; IsBookReadBy holds the predicate). Physics' pickup
  // rule (ActionListener::OnActivate, RefusePropPickup) asks the same
  // predicate first and judges the Take alone, never the open: a player's
  // open of a book another player holds grabbed or another seat streams
  // awake reaches this branch, and a Take the rule refuses (E_PROP_HELD,
  // E_PROP_MOVING) never does, its open forgotten there and the player's
  // inventory sent back as at a take of a book taken already.
  // the open also reads the book, as the engine
  // reads it at its Book Menu's open (TESObjectBOOK::Read at
  // BookMenu::OpenBookMenu's end, assumed): a
  // skill book raises its skill once a character (the inventory read's
  // ReadBookEvent branch, R0, decided by the base's DATA, never by the
  // player's game), and its record waits for the open's end (EndOpenBook at
  // the take, the close, a refused take, the player's activation of anything
  // else), since that game's engine raises the skill itself after the open
  // reply
  if (pickable && actorActivator &&
      IsBookReadBy(activationSource, reportedByHost)) {
    const bool take = actorActivator->GetOpenBook() == GetFormId();
    actorActivator->EndOpenBook();
    if (IsHarvested()) {
      if (take) {
        // its own game's Book Menu took a copy the server never gave
        // (assumed: the Take is that engine's PickUpObject); the record
        // goes back so that game drops it
        actorActivator->SendInventoryUpdate();
      }
      return spdlog::info("[verb:books] {:x} activates book {:x}, taken "
                          "already; nothing to open or take",
                          actorActivator->GetFormId(), GetFormId());
    }
    if (!take) {
      actorActivator->SetOpenBook(GetFormId());
      spdlog::info("[verb:books] {:x} opens book {:x} (base {:x}) in its own "
                   "game; the take waits for its next activation",
                   actorActivator->GetFormId(), GetFormId(), GetBaseId());
      // SendOpenContainer being used to activate the object
      // TODO: rename SendOpenContainer to SendActivate
      activationSource.SendOpenContainer(GetFormId());
      actorActivator->ReadBookAtOpen(GetBaseId());
      return;
    }
    // the Take is that game's own engine's pickup in its Book Menu, the
    // owner test and the stolen mark with it (PlayerCharacter::PickUpObject),
    // so the record is that engine's report (TakeByEngine), never a copy
    // given here. The open, which this activation ends, becomes a grant of
    // the book to its reader for as long as a pickup's, and the report is
    // recorded against it. A grant another reader's Take holds already is
    // that reader's: this game's Book Menu took a copy the record will not
    // hold, so its inventory goes back for it to drop
    const uint32_t grantee = GetPickupGrantee();
    if (grantee != 0 && grantee != actorActivator->GetFormId()) {
      actorActivator->SendInventoryUpdate();
      return spdlog::info("[verb:books] {:x} takes book {:x} from its Book "
                          "Menu; it is granted to {:x}, whose Take came "
                          "first; its inventory sent back",
                          actorActivator->GetFormId(), GetFormId(), grantee);
    }
    pickupGrantee = actorActivator->GetFormId();
    pickupGrantUntil = std::chrono::steady_clock::now() + kPickupGrant;
    return spdlog::info("[verb:books] {:x} takes book {:x} (base {:x}) from "
                        "its Book Menu; granted to its own engine's pickup, "
                        "the record waits for its report",
                        actorActivator->GetFormId(), GetFormId(), GetBaseId());
  }

  if (pickable && !IsHarvested()) {
    if (GrantPickupToEngine(activationSource, t, reportedByHost)) {
      return;
    }
    GivePickupItemsToActivationSource(activationSource, base);
    SetHarvested(true);
    RequestReloot();

    if ((espm::utils::Is<espm::TREE>(t) || espm::utils::Is<espm::FLOR>(t)) &&
        actorActivator) {
      // SendOpenContainer being used to activate the object
      // TODO: rename SendOpenContainer to SendActivate
      activationSource.SendOpenContainer(GetFormId());
    }

    if (espm::utils::IsItem(t) && !IsEspmForm()) {
      spdlog::info("MpObjectReference::ProcessActivate - Deleting 0xff item");
      Delete();
    }
  } else if (t == espm::DOOR::kType) {
    if (const auto destination = TeleportDestination()) {
      if (!IsOpen()) {
        SetOpen(true);
        RequestReloot();
      }

      // a game-file actor a host reported for (never a runtime actor, a
      // script's activation or a player's: those keep the transit below;
      // unit/PapyrusCompatibilityTest's BrokenOarGrotto door among them)
      MpActor* npcActivator = reportedByHost && actorActivator &&
          actorActivator->GetUserId() == Networking::InvalidUserId &&
          actorActivator->GetFormId() < 0xff000000
        ? actorActivator
        : nullptr;
      if (npcActivator) {
        // the NPC handoff's door: its simulator's
        // report, so its host's engine walks it through (WalkThroughDoor,
        // the one door walk; the arrival shares it)
        WalkThroughDoor(*npcActivator, worldState->HostOf(*npcActivator));
      } else {
        const uint32_t teleportWorldOrCell = destination->worldOrCell;
        const NiPoint3& pos = destination->pos;
        const NiPoint3& rot = destination->rot;
        const FormDesc landing =
          FormDesc::FromFormId(teleportWorldOrCell, worldState->espmFiles);

        // where the activator stood, for the thralls that go with it
        const uint32_t fromWorldOrCell =
          activationSource.GetCellOrWorld().ToFormId(worldState->espmFiles);
        const NiPoint3 fromPos = activationSource.GetPos();

        if (actorActivator) {
          // the server's own teleport (MpActor::Teleport): its game is sent
          // the landing, the record moves there, and the movement reports
          // its game sent from the door's side before the load wait for the
          // arrival instead of taking the record back (ADR-079 decision 7)
          actorActivator->Teleport(LocationalData{ pos, rot, landing });
        } else {
          activationSource.SetCellOrWorldObsolete(landing);
          activationSource.SetPos(pos);
          activationSource.SetAngle(rot);
        }

        // ADR-060: a player's door is this teleport, never
        // its engine's own door transit, which keeps a commanded actor with
        // the player in single player; so the server takes the player's
        // thralls through with it (PartOne::TakeThrallsThroughDoor)
        if (actorActivator && actorActivator->IsCreatedAsPlayer() &&
            worldState->commanderDoor) {
          worldState->commanderDoor(*actorActivator, GetFormId(),
                                    fromWorldOrCell, fromPos,
                                    teleportWorldOrCell, pos, rot);
        }
      }

    } else {
      SetOpen(!IsOpen());
    }
  } else if (actorActivator && (t == espm::CONT::kType || IsCorpse())) {
    // the deaths: a dead NPC's body, a
    // game-file actor's or a server-made copy's, is a
    // container, the CONT branch's own body (occupancy within reach, the
    // record's inventory, OpenContainer; TakeItem and PutItem on the
    // server); a live actor's activation stays the host's engine's. A
    // body's inventory is its fate's roll; a container's contents are never
    // the server's roll (below)
    const bool isContainer = t == espm::CONT::kType;
    if (!isContainer) {
      EnsureBaseContainerAdded(loader);
    }

    // a holder gone out of reach, disabled or to another cell has no menu
    // open here any more and leaves first, so a stale hold never outlives
    // its seat's distance
    PruneContainerHolds();
    // ADR-067 decision 6: one seat holds a container,
    // a chest's or a corpse's, at a time; another seat's activation is
    // refused while it is held, and the holder's close or its leaving reach
    // (the prune above) frees it. With decision 1 (the contents sync at the
    // open and at the close, SetOpen) no two seats see one container's
    // contents change under them. The refused seat hears who holds it: the
    // holder's name as PartOne::GetActorName reads it (the appearance's),
    // "Someone" when it has none.
    if (!containerOccupants.empty() && !IsContainerOccupant(actorActivator)) {
      const MpActor* holder = *containerOccupants.begin();
      spdlog::info("[verb:containers] E_CONTAINER_BUSY: {:x} activates {:x} "
                   "held by {:x}; refused",
                   actorActivator->GetFormId(), GetFormId(),
                   holder->GetFormId());
      const auto appearance = holder->GetAppearance();
      const std::string text = appearance && !appearance->name.empty()
        ? appearance->name + " is searching this"
        : std::string("Someone is using this");
      const std::vector<std::optional<
        std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
        args{ text };
      SpSnippet("Debug", "Notification", args, 0)
        .Execute(actorActivator, SpSnippetMode::kNoReturnResult);
      return;
    }
    AddContainerOccupant(*actorActivator);
    // ADR-063 (the opener owns the container): a container the server holds
    // no record of takes its opener's engine's contents, which the first
    // activation carries (R2, the opener's engine's fill), as its record;
    // the server never rolls them. A container with a record keeps it, and
    // a first open with none reported (an older client) leaves it
    // unrecorded, every engine's own copy standing, since an empty record
    // would wipe them
    if (isContainer && !HasRecordedInventory()) {
      if (openerContents) {
        SetInventory(*openerContents);
        spdlog::info("[verb:containers] {:x} opens {:x} first: its record is "
                     "the opener's contents, {} entries",
                     actorActivator->GetFormId(), GetFormId(),
                     GetInventory().entries.size());
      } else {
        spdlog::info("[verb:containers] {:x} opens {:x} first with no "
                     "contents reported: it stays unrecorded, the server "
                     "rolls none",
                     actorActivator->GetFormId(), GetFormId());
      }
    } else if (isContainer && openerContents) {
      spdlog::debug("[verb:containers] {:x} opens {:x}: its record stands, "
                    "the opener's contents unread",
                    actorActivator->GetFormId(), GetFormId());
    }
    SetOpen(true);
    // the record to the opener; an unrecorded container's own copy stands
    if (!isContainer || HasRecordedInventory()) {
      SendInventoryTo(actorActivator->GetActorToSendTo());
    }
    activationSource.SendOpenContainer(GetFormId());
  } else if (t == espm::ACTI::kType && actorActivator) {
    // SendOpenContainer being used to activate the object
    // TODO: rename SendOpenContainer to SendActivate
    activationSource.SendOpenContainer(GetFormId());
  } else if (t == "FURN" && actorActivator && IsSleepFurniture()) {
    // a vanilla bed opens the sleep menu and never
    // seats the player, so there is nothing to occupy; two players may sleep
    // in one bed, each in its own game. The player's next rest is a sleep if
    // it comes soon, at this bed.
    // SendOpenContainer being used to activate the object
    // TODO: rename SendOpenContainer to SendActivate
    activationSource.SendOpenContainer(GetFormId());
    actorActivator->SetLastBed(GetFormId(), std::chrono::steady_clock::now());
  } else if (t == "FURN" && actorActivator) {

    constexpr float kOccupationReach = 256.f;

    if (CheckIfObjectCanStartOccupyThis(activationSource, kOccupationReach)) {
      if (this->occupant) {
        this->occupant->RemoveEventSink(this->occupantDestroySink);
        this->occupant->RemoveEventSink(this->occupantDisableSink);
      }

      // SendOpenContainer being used to activate the object
      // TODO: rename SendOpenContainer to SendActivate
      activationSource.SendOpenContainer(GetFormId());

      this->occupant = actorActivator;

      this->occupantDestroySink.reset(
        new OccupantDestroyEventSink(*GetParent(), this));
      this->occupant->AddEventSink(this->occupantDestroySink);

      this->occupantDisableSink.reset(
        new OccupantDisableEventSink(*GetParent(), this));
      this->occupant->AddEventSink(this->occupantDisableSink);
    }
  }
}

std::optional<MpObjectReference::DoorDestination>
MpObjectReference::TeleportDestination() const
{
  auto worldState = GetParent();
  if (!worldState || !worldState->HasEspm() || !GetBaseId()) {
    return std::nullopt;
  }
  auto& loader = worldState->GetEspm();
  auto& compressedFieldsCache = worldState->GetEspmCache();
  const auto base = loader.GetBrowser().LookupById(GetBaseId());
  if (!base.rec || base.rec->GetType() != espm::DOOR::kType) {
    return std::nullopt;
  }
  auto lookupRes = loader.GetBrowser().LookupById(GetFormId());
  auto refrRecord = espm::Convert<espm::REFR>(lookupRes.rec);
  if (!refrRecord) {
    return std::nullopt;
  }
  auto teleport = refrRecord->GetData(compressedFieldsCache).teleport;
  if (!teleport) {
    return std::nullopt;
  }

  auto destinationId = lookupRes.ToGlobalId(teleport->destinationDoor);
  auto destination = loader.GetBrowser().LookupById(destinationId);
  auto destinationRecord = espm::Convert<espm::REFR>(destination.rec);
  if (!destinationRecord) {
    throw std::runtime_error("No destination found for this teleport door");
  }

  static const auto kPi = std::acos(-1.f);
  DoorDestination out;
  out.worldOrCell = destination.ToGlobalId(
    GetWorldOrCell(loader.GetBrowser(), destinationRecord));
  out.pos = { teleport->pos[0], teleport->pos[1], teleport->pos[2] };
  out.rot = { teleport->rotRadians[0] / kPi * 180,
              teleport->rotRadians[1] / kPi * 180,
              teleport->rotRadians[2] / kPi * 180 };
  return out;
}

bool MpObjectReference::WalkThroughDoor(MpActor& walker, MpActor* sender)
{
  auto worldState = GetParent();
  const auto destination = TeleportDestination();
  if (!worldState || !destination) {
    return false;
  }
  const uint32_t teleportWorldOrCell = destination->worldOrCell;
  const NiPoint3& destPos = destination->pos;

  // the NPC handoff's door: a hosted NPC's door is its
  // host engine's to walk
  // through. The client blocks every door's activation and reports
  // it, so without this reply the engine stood at the door while
  // the record was teleported indoors by the player's branch of
  // ProcessActivateNormal, the record left the host's grid, both seats
  // demoted the actor, the roster brought the record back out and the loop
  // ran every 4 s. Now the server judges the crossing (the move verdict: a
  // cell nobody hosts is a follow, "let embry cross and hand him to
  // the inn's host": the record moves with the host's report and the
  // word flips to the destination's host, a hand-off pass; a stranger's
  // actor is refused; any actor's door, a non-persistent
  // resident's into her own house too) and asks
  // the host's game to perform the activation for the actor
  // (ObjectReference.Activate with default processing, the engine's
  // own door transit); the record follows the host's next report
  // through MayMoveActor. The door still swings for everyone.
  //
  // the
  // destination's host takes the arrival: the same walk for a walker the
  // reporting game does not simulate. Gorm 0x1aa69's record stood frozen in
  // Highmoon Hall 0x138cc, which nobody hosted, while c2's engine walked him
  // in the dark to the Moorside Inn's street door 0x177af; the engine's
  // ActivateRef 19796 (from the ActivateDoor handler 37878) returned false
  // there on our client's kBlockActivate (confirmed by a trace, see
  // note 3311), and no game reported him. The
  // inn's host reports him now, and the verdict for it (cells.rs judge)
  // accepts only while no game simulates him and the far side is its own
  // cell; its engine walks him through (assumed: WalkThroughDoor's snippet
  // crosses a walker no seat runs at high process, as it crossed loaded
  // ones), and the record follows its roster's sighting inside (PartOne's
  // sighting rule), nothing recorded here. Anything else is a refusal line:
  // another game's engine walks the real one, or nobody watches the far
  // side. An accepted arrival is the walker's activation, as a simulator's
  // is (MpObjectReference::Activate): the gamemode's activate event may
  // refuse it, and the door swings, its linked activations fire and its
  // scripts hear OnActivate; a refused one does none of it, since it is a
  // copy's report and a copy never simulates (ADR-063). Activate's world
  // check and the reach rule are the two parts it skips: the record stands
  // frozen where the engine no longer has the walker
  MpActor* simulator = worldState->HostOf(walker);
  const bool arrival = simulator != sender;
  const auto now = std::chrono::steady_clock::now();
  const uint32_t recordWorldOrCell =
    walker.GetCellOrWorld().ToFormId(worldState->espmFiles);

  // an arrival's refusal, once a minute per door, walker, reporting game and
  // reason (the map shape of PartOne's tellToMoveToRecord): a refused
  // walker's copy waits at the door and its game reports it again, and a
  // lab read that counts the lines per seat or per reason sees each one
  static std::map<std::tuple<uint32_t, uint32_t, uint32_t, std::string>,
                  std::chrono::steady_clock::time_point>
    arrivalRefusalsTold;
  const auto refuseArrival = [&](const std::string& why) {
    auto& last = arrivalRefusalsTold[std::make_tuple(
      GetFormId(), walker.GetFormId(), sender ? sender->GetFormId() : 0u,
      why)];
    if (last != std::chrono::steady_clock::time_point{} &&
        now - last < std::chrono::minutes(1)) {
      return true;
    }
    last = now;
    spdlog::info("MpObjectReference::WalkThroughDoor - npc-handoff: door "
                 "{:x}: {:x} reports {:x}'s arrival into {:x}; refused ({}), "
                 "its simulator {:x}",
                 GetFormId(), sender ? sender->GetFormId() : 0,
                 walker.GetFormId(), teleportWorldOrCell, why,
                 simulator ? simulator->GetFormId() : 0);
    return true;
  };

  if (arrival) {
    if (!sender) {
      return refuseArrival("no game reports it");
    }
    if (walker.IsDead()) {
      return refuseArrival("a body walks nowhere");
    }
    if (IsDisabled() || IsDeleted() || activationBlocked) {
      return refuseArrival("the door takes nobody");
    }
    // the walker's second arrival, from any game, while the record stands
    // where it stood at the accepted one (the brief's guard, keyed on the
    // walker alone), for at most kDoorArrivalHoldMs
    const auto asked = walker.GetDoorArrival();
    if (asked && asked->worldOrCell == recordWorldOrCell &&
        (asked->pos - walker.GetPos()).Length() < 1.f &&
        now - asked->at < std::chrono::milliseconds(kDoorArrivalHoldMs)) {
      return refuseArrival(
        fmt::format("{:x} was asked to walk it through already; the record "
                    "waits for its sighting",
                    asked->sender));
    }
  }

  // the move verdict for the reporting game (PartOne's WouldMoveActor, the
  // Rust cells judge): the simulator's own; for the arrival, Accept only
  // while no game simulates the walker and the far side is the sender's own
  // cell. None installed, a simulator's crossing is allowed as before, and an
  // arrival, which the judge alone admits, is not
  bool allowed = !arrival;
  if (worldState->npcDoorVerdict) {
    allowed = sender &&
      worldState->npcDoorVerdict(*sender, walker, teleportWorldOrCell,
                                 destPos);
  }
  if (allowed && sender && sender->IsCreatedAsPlayer()) {
    if (arrival) {
      // the gamemode hears the walker's activation of the door as it hears
      // a simulator's (Activate), and may refuse it
      ActivateEvent activateEvent(GetFormId(), walker.GetFormId());
      if (!activateEvent.Fire(worldState)) {
        return refuseArrival("the gamemode's activate event");
      }
      if (!IsOpen()) {
        SetOpen(true);
        RequestReloot();
      }
      MpActor::DoorArrival asked;
      asked.sender = sender->GetFormId();
      asked.worldOrCell = recordWorldOrCell;
      asked.pos = walker.GetPos();
      asked.at = now;
      walker.NoteDoorArrival(asked);
    }
    SpSnippetObjectArgument walkerArgument;
    walkerArgument.formId = walker.GetFormId();
    walkerArgument.type = "ObjectReference";
    const std::vector<std::optional<
      std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
      args{ walkerArgument, true };
    SpSnippet("ObjectReference", "Activate", args, GetFormId())
      .Execute(sender, SpSnippetMode::kNoReturnResult);
    if (arrival) {
      spdlog::info("MpObjectReference::WalkThroughDoor - npc-handoff: door "
                   "{:x}: {:x} walks into {:x} on {:x}'s report, no game "
                   "simulating it, so that game walks it through (the "
                   "arrival); the record stood in {:x} and "
                   "follows its sighting",
                   GetFormId(), walker.GetFormId(), teleportWorldOrCell,
                   sender->GetFormId(), recordWorldOrCell);
      // and the rest of a simulator's activation (Activate after its
      // ProcessActivateNormal): the door's linked activations, then its
      // scripts' OnActivate with the walker as the activator
      ActivateChilds();
      auto activator = walker.ToVarValue();
      SendPapyrusEvent("OnActivate", &activator, 1);
    } else {
      spdlog::info("MpObjectReference::ProcessActivateNormal - "
                   "npc-handoff: door {:x}: {:x}'s host {:x} walks it "
                   "through to {:x}; the record follows its report",
                   GetFormId(), walker.GetFormId(), sender->GetFormId(),
                   teleportWorldOrCell);
    }
  } else if (arrival) {
    refuseArrival(allowed ? "no game to walk it" : "the move verdict");
  } else {
    spdlog::info("MpObjectReference::ProcessActivateNormal - "
                 "npc-handoff: door {:x}: {:x} may not cross into {:x} "
                 "({}); the actor stays",
                 GetFormId(), walker.GetFormId(), teleportWorldOrCell,
                 allowed ? "no host to walk it" : "refused");
  }
  return true;
}

bool MpObjectReference::ProcessActivateSecond(
  MpObjectReference& activationSource)
{
  auto actorActivator = activationSource.AsActor();

  auto worldState = GetParent();
  auto& loader = GetParent()->GetEspm();
  auto& compressedFieldsCache = GetParent()->GetEspmCache();

  auto base = loader.GetBrowser().LookupById(GetBaseId());
  if (!base.rec || !GetBaseId()) {
    spdlog::error("MpObjectReference::ProcessActivate {:x} - doesn't "
                  "have base form, activationSource is {:x}",
                  GetFormId(), activationSource.GetFormId());
    return false;
  }

  auto t = base.rec->GetType();

  // a corpse shares
  // the CONT branch's open (ProcessActivateNormal) and must share its close,
  // else its looter's closing activation fell through here, the occupancy
  // was never released, and every other player was refused ("occupant is
  // another object and is nearby") until the looter stood 512 units away
  if ((t == espm::CONT::kType || IsCorpse()) && actorActivator) {
    // this player leaves the container; it shuts with the last
    if (IsContainerOccupant(actorActivator)) {
      RemoveContainerOccupant(*actorActivator);
      return true;
    }
  } else if (t == "FURN" && actorActivator) {
    if (this->occupant == &activationSource) {
      this->occupant->RemoveEventSink(this->occupantDestroySink);
      this->occupant = nullptr;
      return true;
    }
  } else if (espm::utils::Is<espm::BOOK>(t) && actorActivator) {
    // the Book Menu's close, sent as a container's
    // closing activation, ends the open (ProcessActivateNormal's book
    // branch), so the player's next activation of the book opens it again; a
    // skill book's held record goes to its game here (books.md, S2)
    if (actorActivator->GetOpenBook() == GetFormId()) {
      spdlog::info("[verb:books] {:x} closes book {:x}; nothing taken",
                   actorActivator->GetFormId(), GetFormId());
      actorActivator->EndOpenBook();
      return true;
    }
    // ADR-073 decision 7: the client half (skymp5-client remoteServer.ts
    // onBookMenuClose) sends this close for a menu the server no longer has
    // open: the book taken by a second activation before the open reply's
    // menu showed, or the open forgotten at a disconnect (PartOne.cpp) while
    // that game's menu stayed open across its reconnect. The branch says so
    // before it falls to the false below
    spdlog::info("[verb:books] {:x} closes book {:x} with no open here (open "
                 "{:x}); nothing to forget",
                 actorActivator->GetFormId(), GetFormId(),
                 actorActivator->GetOpenBook());
  }

  return false;
}

namespace {
// a game-file reference whose base is a STAT (a marker): nothing for the
// server to activate
bool IsStaticMarker(WorldState& worldState, uint32_t refrId)
{
  if (!worldState.HasEspm()) {
    return false;
  }
  const auto& browser = worldState.GetEspm().GetBrowser();
  const auto lookup = browser.LookupById(refrId);
  const auto* refr = espm::Convert<espm::REFR>(lookup.rec);
  if (!refr) {
    return false;
  }
  const auto data = refr->GetData(worldState.GetEspmCache());
  const auto base = browser.LookupById(lookup.ToGlobalId(data.baseId));
  return base.rec && base.rec->GetType() == "STAT";
}
}

void MpObjectReference::ActivateChilds()
{
  auto worldState = GetParent();
  if (!worldState) {
    return;
  }

  auto myFormId = GetFormId();

  for (auto& pair : worldState->activationChildsByActivationParent[myFormId]) {
    auto childRefrId = pair.first;
    auto delay = pair.second;

    auto delayMs = Viet::TimeUtils::To<std::chrono::milliseconds>(delay);
    worldState->SetTimer(delayMs).Then([worldState, childRefrId,
                                        myFormId](Viet::Void) {
      auto& childForm = worldState->LookupFormById(childRefrId);
      MpObjectReference* childRefr =
        childForm ? childForm->AsObjectReference() : nullptr;
      if (!childRefr) {
        // a static marker child (an XMarker, a scene's spot) is no object
        // the server models and has nothing to activate, so its absence is
        // told at info; any other missing child stays a warning
        if (IsStaticMarker(*worldState, childRefrId)) {
          spdlog::info("MpObjectReference::ActivateChilds {:x} - activation "
                       "child {:x} is a static marker, nothing to activate",
                       myFormId, childRefrId);
          return;
        }
        spdlog::warn("MpObjectReference::ActivateChilds {:x} - Bad/missing "
                     "activation child {:x}",
                     myFormId, childRefrId);
        return;
      }

      // Not sure about activationSource and defaultProcessingOnly in this
      // case I'll try to keep vanilla scripts working
      childRefr->Activate(worldState->GetFormAt<MpObjectReference>(myFormId));
    });
  }
}

bool MpObjectReference::CheckIfObjectCanStartOccupyThis(
  MpObjectReference& activationSource, float occupationReach)
{
  if (!this->occupant) {
    spdlog::info("MpObjectReference::ProcessActivate {:x} - no occupant "
                 "(activationSource = {:x})",
                 GetFormId(), activationSource.GetFormId());
    return true;
  }

  if (this->occupant->IsDisabled()) {
    spdlog::info("MpObjectReference::ProcessActivate {:x} - occupant is "
                 "disabled (activationSource = {:x})",
                 GetFormId(), activationSource.GetFormId());
    return true;
  }

  // a dead or deleted occupant uses nothing.
  // A host's NPC takes a furniture by its reported activation, and nothing
  // reports its leaving (an NPC's furniture exit is no activation), so Bleak
  // Falls Temple's puzzle lever 0xaa8c3 stayed its scene's bandit 0x39fe1's
  // after the darts killed him beside it: every player's pull was refused
  // here ("occupant is another object and is nearby"), the OpenContainer
  // reply never came, and the lever never animated though its script ran
  if (this->occupant->IsDead() || this->occupant->IsDeleted()) {
    spdlog::info("MpObjectReference::ProcessActivate {:x} - occupant is "
                 "dead or deleted (activationSource = {:x})",
                 GetFormId(), activationSource.GetFormId());
    return true;
  }

  auto& occupantPos = this->occupant->GetPos();
  auto distanceToOccupantSqr = (occupantPos - GetPos()).SqrLength();
  if (distanceToOccupantSqr > occupationReach * occupationReach) {
    spdlog::info("MpObjectReference::ProcessActivate {:x} - occupant is too "
                 "far away (activationSource = {:x})",
                 GetFormId(), activationSource.GetFormId());
    return true;
  }

  auto& occupantCellOrWorld = this->occupant->GetCellOrWorld();
  if (occupantCellOrWorld != GetCellOrWorld()) {
    spdlog::info("MpObjectReference::ProcessActivate {:x} - occupant is in "
                 "another cell/world (activationSource = {:x})",
                 GetFormId(), activationSource.GetFormId());
    return true;
  }

  if (this->occupant == &activationSource) {
    auto& loader = GetParent()->GetEspm();
    auto base = loader.GetBrowser().LookupById(GetBaseId());
    auto t = base.rec->GetType();
    auto actorActivator = activationSource.AsActor();
    if (t == "FURN" && actorActivator) {
      spdlog::info("MpObjectReference::ProcessActivate {:x} - occupant is "
                   "already this object (activationSource = {:x}). Blocking "
                   "because it's FURN",
                   GetFormId(), activationSource.GetFormId());
      return false;
    } else {
      spdlog::info("MpObjectReference::ProcessActivate {:x} - occupant is "
                   "already this object (activationSource = {:x})",
                   GetFormId(), activationSource.GetFormId());
      return true;
    }
  }

  spdlog::info("MpObjectReference::ProcessActivate {:x} - occupant is "
               "another object and is nearby (activationSource = {:x})",
               GetFormId(), activationSource.GetFormId());
  return false;
}

bool MpObjectReference::IsSleepFurniture() const
{
  auto worldState = GetParent();
  if (!worldState) {
    return false;
  }
  const auto base = worldState->GetEspm().GetBrowser().LookupById(GetBaseId());
  const auto furniture = espm::Convert<espm::FURN>(base.rec);
  return furniture &&
    (furniture->GetData(worldState->GetEspmCache()).activeMarkers &
     espm::FURN::kCanSleep);
}

void MpObjectReference::RemoveFromGridAndUnsubscribeAll()
{
  auto worldOrCell = GetCellOrWorld().ToFormId(GetParent()->espmFiles);
  auto gridIterator = GetParent()->grids.find(worldOrCell);
  if (gridIterator != GetParent()->grids.end()) {
    gridIterator->second.grid->Forget(this);
  }

  auto listenersCopy = GetListeners();
  for (auto listener : listenersCopy) {
    Unsubscribe(this, listener);
  }

  everSubscribedOrListened = false;
}

void MpObjectReference::UnsubscribeFromAll()
{
  auto emittersCopy = GetEmitters();
  for (auto emitter : emittersCopy)
    Unsubscribe(emitter, this);
}

void MpObjectReference::InitScripts()
{
  auto baseId = GetBaseId();
  if (!baseId || !GetParent()->espm) {
    return;
  }

  auto scriptStorage = GetParent()->GetScriptStorage();
  if (!scriptStorage) {
    return;
  }

  auto& compressedFieldsCache = GetParent()->GetEspmCache();

  std::vector<std::string> scriptNames;

  auto& br = GetParent()->espm->GetBrowser();
  auto base = br.LookupById(baseId);
  auto refr = br.LookupById(GetFormId());
  for (auto record : { base.rec, refr.rec }) {
    if (!record) {
      continue;
    }

    std::optional<espm::ScriptData> scriptData;

    if (record == base.rec && record->GetType() == "NPC_") {
      auto baseId = base.ToGlobalId(base.rec->GetId());
      if (auto actor = AsActor()) {
        auto& templateChain = actor->GetTemplateChain();
        scriptData = EvaluateTemplate<espm::NPC_::UseScript>(
          GetParent(), baseId, templateChain,
          [&compressedFieldsCache](const auto& npcLookupRes,
                                   const auto& npcData) {
            espm::ScriptData scriptData;
            npcLookupRes.rec->GetScriptData(&scriptData,
                                            compressedFieldsCache);
            return scriptData;
          });
      }
    }

    if (!scriptData) {
      scriptData = espm::ScriptData();
      record->GetScriptData(&*scriptData, compressedFieldsCache);
    }

    auto& scriptsInStorage =
      GetParent()->GetScriptStorage()->ListScripts(false);
    for (auto& script : scriptData->scripts) {
      if (scriptsInStorage.count(
            { script.scriptName.begin(), script.scriptName.end() })) {

        if (std::count(scriptNames.begin(), scriptNames.end(),
                       script.scriptName) == 0) {
          scriptNames.push_back(script.scriptName);
        }
      } else if (auto wst = GetParent())
        wst->logger->warn("Script '{}' not found in the script storage",
                          script.scriptName);
    }
  }

  if (!scriptNames.empty()) {
    pImpl->scriptState = std::make_unique<ScriptState>();

    std::vector<VirtualMachine::ScriptInfo> scriptInfo;
    for (auto& scriptName : scriptNames) {
      auto scriptVariablesHolder = std::make_shared<ScriptVariablesHolder>(
        scriptName, base, refr, base.parent, &compressedFieldsCache,
        GetParent());
      scriptInfo.push_back({ scriptName, std::move(scriptVariablesHolder) });
    }

    GetParent()->GetPapyrusVm().AddObject(ToGameObject(), scriptInfo);
  }
}

void MpObjectReference::MoveOnGrid(GridImpl<MpObjectReference*>& grid)
{
  auto newGridPos = GetGridPos(GetPos());
  grid.Move(this, newGridPos.first, newGridPos.second);
}

void MpObjectReference::InitListenersAndEmitters()
{
  if (!listeners) {
    listeners.reset(new std::set<MpObjectReference*>);
    emitters.reset(new std::set<MpObjectReference*>);
    actorListenerArray.clear();
  }
}

void MpObjectReference::SendInventoryUpdate()
{
  constexpr int kChannelSetInventory = 0;
  auto actor = AsActor();
  if (actor) {
    SetInventoryMessage message;
    message.inventory = actor->GetInventory();
    actor->SendToUserDeferred(message, true, kChannelSetInventory, true);
  }
}

void MpObjectReference::SendOpenContainer(uint32_t targetId)
{
  auto actor = AsActor();
  // this reply performs a player's own
  // activation in its game (the client blocks it and waits for the word).
  // A hosted actor's activation already ran in its host's engine, and
  // GetActorToSendTo hands an offline actor's messages to its host, whose
  // game then activated the object with its own player: the host once
  // sat on the bench a resident had taken. The reply
  // is the activating player's alone.
  if (actor && actor->GetUserId() != Networking::InvalidUserId) {
    OpenContainerMessage msg;
    msg.target = targetId;
    actor->SendToUser(msg, true);
  }
}

std::vector<espm::CONT::ContainerObject> GetOutfitObjects(
  WorldState* worldState, const std::vector<FormDesc>& templateChain,
  const espm::LookupResult& lookupRes)
{
  auto& compressedFieldsCache = worldState->GetEspmCache();

  std::vector<espm::CONT::ContainerObject> res;

  if (auto baseNpc = espm::Convert<espm::NPC_>(lookupRes.rec)) {
    auto baseId = lookupRes.ToGlobalId(lookupRes.rec->GetId());
    auto outfitId = EvaluateTemplate<espm::NPC_::UseInventory>(
      worldState, baseId, templateChain,
      [](const auto& npcLookupRes, const auto& npcData) {
        return npcLookupRes.ToGlobalId(npcData.defaultOutfitId);
      });

    auto outfitLookupRes =
      worldState->GetEspm().GetBrowser().LookupById(outfitId);
    auto outfit = espm::Convert<espm::OTFT>(outfitLookupRes.rec);
    auto outfitData =
      outfit ? outfit->GetData(compressedFieldsCache) : espm::OTFT::Data();

    for (uint32_t i = 0; i != outfitData.count; ++i) {
      auto outfitElementId = outfitLookupRes.ToGlobalId(outfitData.formIds[i]);
      res.push_back({ outfitElementId, 1 });
    }
  }
  return res;
}

std::vector<espm::CONT::ContainerObject> GetInventoryObjects(
  WorldState* worldState, const std::vector<FormDesc>& templateChain,
  const espm::LookupResult& lookupRes)
{
  auto& compressedFieldsCache = worldState->GetEspmCache();

  auto baseContainer = espm::Convert<espm::CONT>(lookupRes.rec);
  if (baseContainer) {
    return baseContainer->GetData(compressedFieldsCache).objects;
  }

  auto baseNpc = espm::Convert<espm::NPC_>(lookupRes.rec);
  if (baseNpc) {
    auto baseId = lookupRes.ToGlobalId(lookupRes.rec->GetId());
    return EvaluateTemplate<espm::NPC_::UseInventory>(
      worldState, baseId, templateChain,
      [](const auto&, const auto& npcData) { return npcData.objects; });
  }

  return {};
}

void MpObjectReference::AddContainerObject(
  const espm::CONT::ContainerObject& entry,
  std::map<uint32_t, uint32_t>* itemsToAdd, uint32_t pcLevel)
{
  auto& espm = GetParent()->GetEspm();
  auto formLookupRes = espm.GetBrowser().LookupById(entry.formId);
  auto leveledItem = espm::Convert<espm::LVLI>(formLookupRes.rec);
  if (leveledItem) {
    constexpr uint32_t kCountMult = 1;
    auto map = LeveledListUtils::EvaluateListRecurse(
      espm.GetBrowser(), formLookupRes, kCountMult, pcLevel,
      chanceNoneOverride.get());
    for (auto& p : map) {
      (*itemsToAdd)[p.first] += p.second;
    }
  } else {
    (*itemsToAdd)[entry.formId] += entry.count;
  }
}

void MpObjectReference::EnsureBaseContainerAdded(espm::Loader& espm)
{
  if (ChangeForm().baseContainerAdded) {
    return;
  }

  auto worldState = GetParent();
  if (!worldState) {
    return;
  }

  auto actor = AsActor();
  const std::vector<FormDesc> kEmptyTemplateChain;
  const std::vector<FormDesc>& templateChain =
    actor ? actor->GetTemplateChain() : kEmptyTemplateChain;

  auto lookupRes = espm.GetBrowser().LookupById(GetBaseId());

  std::map<uint32_t, uint32_t> itemsToAdd, itemsToEquip;

  // ADR-049 decision 1: an actor's leveled
  // entries roll at its fate level (the first loader's), else the old 1
  const uint32_t pcLevel = actor && actor->GetFateLevel().has_value()
    ? std::max<uint32_t>(1, *actor->GetFateLevel())
    : kPlayerCharacterLevel;

  auto inventoryObjects =
    GetInventoryObjects(GetParent(), templateChain, lookupRes);
  for (auto& entry : inventoryObjects) {
    AddContainerObject(entry, &itemsToAdd, pcLevel);
  }

  // the outfit rolls
  // ONCE, and what the actor wears is what its inventory holds. Two rolls of
  // a leveled outfit entry (one for the worn set, one for the inventory) gave
  // a placed bandit's record a worn hide helmet its inventory lacked, so the
  // host's faithful hands report was refused ("inventory does not contain
  // item 13913"), and every leveled
  // game-file outfit could do the same
  auto outfitObjects = GetOutfitObjects(GetParent(), templateChain, lookupRes);
  for (auto& entry : outfitObjects) {
    AddContainerObject(entry, &itemsToEquip, pcLevel);
  }
  for (auto& p : itemsToEquip) {
    itemsToAdd[p.first] += p.second;
  }
  if (actor) {
    Equipment eq;
    for (auto& p : itemsToEquip) {
      Inventory::Entry e;
      e.baseId = p.first;
      e.count = p.second;
      e.SetWorn(Inventory::Worn::Right);
      eq.inv.AddItems({ e });
    }
    actor->SetEquipment(eq);
  }

  std::vector<Inventory::Entry> entries;
  for (auto& p : itemsToAdd) {
    entries.push_back({ p.first, p.second });
  }
  AddItems(entries);

  if (!ChangeForm().baseContainerAdded) {
    EditChangeForm([&](MpChangeFormREFR& changeForm) {
      changeForm.baseContainerAdded = true;
    });
  }
}

void MpObjectReference::CheckInteractionAbility(MpObjectReference& refr)
{
  auto& loader = GetParent()->GetEspm();
  auto& compressedFieldsCache = GetParent()->GetEspmCache();

  auto casterWorldId = refr.GetCellOrWorld().ToFormId(GetParent()->espmFiles);
  auto targetWorldId = GetCellOrWorld().ToFormId(GetParent()->espmFiles);

  auto casterWorld = loader.GetBrowser().LookupById(casterWorldId).rec;
  auto targetWorld = loader.GetBrowser().LookupById(targetWorldId).rec;

  if (targetWorld != casterWorld) {
    const char* casterWorldName =
      casterWorld ? casterWorld->GetEditorId(compressedFieldsCache) : "<null>";

    const char* targetWorldName =
      targetWorld ? targetWorld->GetEditorId(compressedFieldsCache) : "<null>";

    throw std::runtime_error(fmt::format(
      "WorldSpace doesn't match: caster is in {} ({:#x}), target is in "
      "{} ({:#x})",
      casterWorldName, casterWorldId, targetWorldName, targetWorldId));
  }
}

void MpObjectReference::SendMessageToActorListeners(const IMessageBase& msg,
                                                    bool reliable) const
{
  for (auto listener : GetActorListeners()) {
    listener->GetActorToSendTo().SendToUser(msg, true);
  }
}

MpObjectReference::OwnerSend MpObjectReference::SendToOwnerAndActorListeners(
  const MpActor* except, bool listeners,
  const std::function<void(MpActor& to, bool owner)>& send) const
{
  OwnerSend out;
  MpActor* owner = nullptr;
  if (auto* world = GetParent()) {
    owner = world->HostOf(*this);
  }
  if (owner && owner->GetUserId() == Networking::InvalidUserId) {
    owner = nullptr;
  }
  out.owner = owner ? owner->GetFormId() : 0;
  if (listeners) {
    for (auto listener : GetActorListeners()) {
      if (listener == except ||
          listener->GetUserId() == Networking::InvalidUserId) {
        continue;
      }
      const bool isOwner = listener == owner;
      send(*listener, isOwner);
      out.toOwner = out.toOwner || isOwner;
      ++out.sent;
    }
  }
  // the owner out of the reference's listeners: its player elsewhere in the
  // cell, its engine running the reference's scripts all the same
  if (owner && !out.toOwner && owner != except) {
    send(*owner, true);
    out.toOwner = true;
    ++out.sent;
  }
  return out;
}

void MpObjectReference::CallOutOfRange(
  const char* function,
  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>& args)
  const
{
  auto* world = GetParent();
  if (!world || GetFormId() >= 0xff000000) {
    return;
  }
  const auto& listeners = GetActorListeners();
  std::vector<MpActor*> to;
  const auto add = [&](MpActor* actor) {
    if (!actor || actor->GetUserId() == Networking::InvalidUserId ||
        std::find(listeners.begin(), listeners.end(), actor) !=
          listeners.end() ||
        std::find(to.begin(), to.end(), actor) != to.end()) {
      return;
    }
    to.push_back(actor);
  };
  MpActor* owner = world->HostOf(*this);
  add(owner);
  if (world->cellLoadersOf) {
    if (const auto cell = world->CellOf(*this)) {
      for (const uint32_t loader : world->cellLoadersOf(*cell)) {
        const auto& form = world->LookupFormByIdNoLoad(loader);
        add(form ? form->AsActor() : nullptr);
      }
    }
  }
  for (MpActor* actor : to) {
    SpSnippet("ObjectReference", function, args, GetFormId())
      .Execute(actor, SpSnippetMode::kNoReturnResult);
    spdlog::info("[verb:owner] {:x}'s {} {:x} stands out of its listeners: "
                 "ObjectReference.{} sent to its game",
                 GetFormId(), actor == owner ? "owner" : "cell's loader",
                 actor->GetFormId(), function);
  }
}

void MpObjectReference::BeforeDestroy()
{
  if (this->occupant && this->occupantDestroySink) {
    this->occupant->RemoveEventSink(this->occupantDestroySink);
  }

  // Move far far away calling OnTriggerExit, unsubscribing, etc
  SetPos({ -1'000'000'000, 0, 0 });

  MpForm::BeforeDestroy();

  // both directions, as PartOne::SetUserActor pairs them and this header
  // asks: RemoveFromGridAndUnsubscribeAll alone leaves the reverse edge (an
  // actor's listener set still naming this form) when the form was Delete()d
  // before its destroy, since Delete's unsubscribe emptied this form's own
  // set and the SetPos above then finds nothing to remove. The overnight
  // train's T0 (a fallen set's forms
  // deleted, then destroyed by the test's Leave) died with SIGSEGV in the
  // caster's own destroy, Unsubscribe reading the freed form.
  UnsubscribeFromAll();
  RemoveFromGridAndUnsubscribeAll();
}

float MpObjectReference::GetTotalItemWeight() const
{
  const auto& entries = GetInventory().entries;
  const auto calculateWeight = [this](float sum,
                                      const Inventory::Entry& entry) {
    const auto& espm = GetParent()->GetEspm();
    const auto* record = espm.GetBrowser().LookupById(entry.baseId).rec;
    if (!record) {
      spdlog::warn(
        "MpObjectReference::GetTotalItemWeight of ({:x}): Record of form "
        "({}) is nullptr",
        GetFormId(), entry.baseId);
      return 0.f;
    }
    float weight = GetWeightFromRecord(record, GetParent()->GetEspmCache());
    if (!espm::utils::IsItem(record->GetType())) {
      spdlog::warn("Unsupported espm type {} has been detected, when "
                   "calculating overall weight.",
                   record->GetType().ToString());
    } else {
      spdlog::trace("Weight: {} for record of type {}", weight,
                    record->GetType().ToString());
    }
    return sum + entry.count * weight;
  };

  return std::accumulate(entries.begin(), entries.end(), 0.f, calculateWeight);
}
