#pragma once
#include "ChangeFormGuard.h"
#include "FormIndex.h"
#include "Grid.h"
#include "Inventory.h"
#include "JsonUtils.h"
#include "LocationalData.h"
#include "MessageBase.h"
#include "MpChangeForms.h"
#include "MpForm.h"
#include "SpSnippetMessage.h"
#include "libespm/Loader.h"
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <simdjson.h>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

#include "CreateActorMessage.h"
#include "ScriptStateApplyMessage.h"
#include "UpdatePropertyMessage.h"

struct GridPosInfo
{
  uint32_t worldOrCell = 0;
  int16_t x = 0;
  int16_t y = 0;

  friend bool operator==(const GridPosInfo& lhs, const GridPosInfo& rhs)
  {
    return std::make_tuple(lhs.worldOrCell, lhs.x, lhs.y) ==
      std::make_tuple(rhs.worldOrCell, rhs.x, rhs.y);
  }
};

class MpActor;
class WorldState;
class OccupantDestroyEventSink;
class OccupantDisableEventSink;

class FormCallbacks;

class FormCallbacks;

enum class VisitPropertiesMode
{
  OnlyPublic,
  All
};

enum class SetPosMode
{
  // Will save pos from time to time
  CalledByUpdateMovement,

  // Will save pos immediately
  Other
};

// Corresponding string is a constant name without "kVariable_" prefix
// Keep in sync with MpObjectReference::GetAnimationVariableBool
enum class AnimationVariableBool
{
  kInvalidVariable,
  kVariable_bInJumpState,
  kVariable__skymp_isWeapDrawn,
  kVariable_IsBlocking,
  kVariable_IsSneaking,
  kNumVariables
};

using SetAngleMode = SetPosMode;

// the level a container's leveled item entry
// rolls at when no actor's fate level says otherwise
constexpr uint32_t kPlayerCharacterLevelDefault = 1;

class MpObjectReference
  : public MpForm
  , public FormIndex
  , protected ChangeFormGuard
{
  friend class OccupantDestroyEventSink;
  friend class OccupantDisableEventSink;

public:
  static const char* Type() { return "ObjectReference"; }
  const char* GetFormType() const override { return "ObjectReference"; }

  MpObjectReference(const LocationalData& locationalData,
                    const FormCallbacks& callbacks, uint32_t baseId,
                    std::string baseType,
                    std::optional<NiPoint3> primitiveBoundsDiv2 = std::nullopt,
                    uint32_t primitiveType = 0);

  const NiPoint3& GetPos() const;
  const NiPoint3& GetAngle() const;
  const FormDesc& GetCellOrWorld() const;
  const uint32_t& GetBaseId() const;
  const std::string& GetBaseType() const;
  // the deaths: a dead NPC, a game-file actor
  // or a server-made copy alike, a container to the
  // player beside it; a player's dead actor is none
  bool IsCorpse();
  const Inventory& GetInventory() const;
  // a container whose inventory the server
  // has written (the base's roll at its first open, EnsureBaseContainerAdded;
  // a script's or a gamemode's AddItem or SetInventory before one). Every
  // player whose grid loads it hears that record at the subscribe
  // (VisitProperties); an untouched container sends nothing, since both
  // engines hold the base's default
  bool HasRecordedInventory() const;
  // an item's world reference that holds its own stack's rows, the extras of
  // a dropped stack (MpActor::DropItem): public as a container's record is,
  // so every game whose grid loads the reference shows the stack as it was
  bool CarriesItemRows() const;
  // a dropped stack's rows given to its world copy, told to every game that
  // already holds the copy (a later one hears them at its subscribe,
  // CarriesItemRows)
  void SetCarriedRows(const Inventory& rows);
  // whether the record's pose holds play (a
  // seat's streamed move, a script's, one persisted across a restart): a
  // game-file reference whose position or angle stands off its REFR's DATA,
  // read as WorldState's AttachEspmRecord reads it. A game-file prop's
  // record rides behind its create word only then (PartOne's onSubscribe);
  // an untouched one's is the game file's placement, which every engine
  // loads and settles itself, as HasRecordedInventory leaves an untouched
  // container to the base's default. A server-made reference, or one with
  // no REFR placement (an actor's ACHR among them), reads as recorded: its
  // create word's pose is the one to keep
  bool PoseRecorded() const;
  const bool& IsHarvested() const;
  const bool& IsOpen() const;
  const bool& IsDisabled() const;
  const bool& IsDeleted() const;
  const uint32_t& GetCount() const;
  float GetTotalItemWeight() const;
  // the wall-clock reloot's time: an override, the world's setting for the
  // base's type, or a door's own close; none for anything else, whose record
  // returns at its cell's reset alone (ADR-095 decision 1)
  std::optional<std::chrono::system_clock::duration> GetRelootTime() const;
  bool GetAnimationVariableBool(const char* name) const;
  bool IsPointInsidePrimitive(const NiPoint3& point) const;
  bool HasPrimitive() const;
  FormCallbacks GetCallbacks() const;
  bool HasScript(const char* name) const;
  bool IsActivationBlocked() const;
  bool GetTeleportFlag() const;

  virtual void VisitProperties(CreateActorMessage& message,
                               VisitPropertiesMode mode);
  // `reportedByHost`: the activation is a client's report for an actor it
  // simulates (the door): a hosted
  // NPC's door is then its host engine's to walk through; a script's or a
  // runtime actor's activation keeps the server's own door transit
  // `openerContents`: the opener's engine's contents of a container on its
  // first activation (Activate's contents, ADR-063), the record of a
  // container the server holds none of; none for every other activation
  virtual void Activate(MpObjectReference& activationSource,
                        bool defaultProcessingOnly = false,
                        bool isSecondActivation = false,
                        bool reportedByHost = false,
                        const Inventory* openerContents = nullptr,
                        bool childrenReported = false);
  // `childrenReported`: the cell's host's engine runs this activation and
  // activates the references whose activation parents name this one itself,
  // reporting each (ActionListener::OnLinkedActivation, the record of each),
  // so ActivateChilds is not run here: it would move each a second time (a
  // door's isOpen toggled back by the report; ADR-063)
  // A load door's far side as the game files place it (its XTEL): the
  // destination door's cell or worldspace and the landing, its rotation in
  // degrees. None for a reference whose base is no DOOR or that has no
  // teleport; a teleport naming no destination door record throws, as the
  // door's activation always did
  struct DoorDestination
  {
    uint32_t worldOrCell = 0;
    NiPoint3 pos;
    NiPoint3 rot;
  };
  std::optional<DoorDestination> TeleportDestination() const;
  // a game-file NPC's
  // crossing of this load door, reported by `sender`'s game, is that game's
  // engine's own transit (an SpSnippet of ObjectReference.Activate with
  // default processing), never the server's teleport, judged first by the
  // move verdict for `sender` (WorldState::npcDoorVerdict). Two reporters
  // reach it: the walker's simulator (from ProcessActivateNormal), and a
  // game that does not simulate it (the arrival, from
  // ActionListener::OnActivate), which the verdict admits only while no game
  // simulates the walker and the far side is the sender's own cell. An
  // arrival's refusal is a line once a minute per door, walker, sender and
  // reason; its acceptance is the door's activation as a simulator's is (the
  // gamemode's activate event, which may refuse it, the door's swing, its
  // linked activations and OnActivate) and is noted on the walker
  // (MpActor::NoteDoorArrival), so a second arrival of the walker, from any
  // game, is refused until the sighting moves the record, or for
  // kDoorArrivalHoldMs. Returns false, doing nothing, when this is no load
  // door.
  bool WalkThroughDoor(MpActor& walker, MpActor* sender);
  // how long an accepted arrival holds off the walker's next one while the
  // record stands where it stood: five of the roster's 2 s ticks
  // (HostService.sightingsMs) for the sighting to move it; past it, a
  // crossing its engine never made may be asked again. UNMEASURED
  // placeholder
  static constexpr uint64_t kDoorArrivalHoldMs = 10'000;
  // A FURN the engine lets the player sleep in
  bool IsSleepFurniture() const;
  virtual void Disable();
  virtual void Enable();

  // whether the record holds an edit the saving
  // policy skipped (the position moved inside IsLocationSavingNeeded's 30 s),
  // and the save request for it; WorldState::FlushSaveStorage asks every form
  // at a stop
  using ChangeFormGuard::HasUnsavedEdit;
  void FlushUnsavedEdit();
  void SetPos(const NiPoint3& newPos,
              SetPosMode setPosMode = SetPosMode::Other);
  void SetAngle(const NiPoint3& newAngle,
                SetAngleMode setAngleMode = SetAngleMode::Other);
  void SetHarvested(bool harvested);
  void SetOpen(bool open);
  // the reference's lock as the server holds it
  // (the record's, else the game files' XLOC with the key made global; none
  // for a reference the files leave unlocked), its write (the record and the
  // `lock` property to every listener), and the word to a player whose
  // activation met the lock without its key (the engine's own activation on
  // the player's locked reference runs the minigame).
  // ADR-073 decision 12 (step 3): the lock is keyed as the engine keys
  // it, a load door pair's one lock where the engine shares it (LockPairId):
  // GetLock reads this record, else the other side's, else this side's XLOC,
  // else the other side's; SetLock writes both records and sends the `lock`
  // property to both doors' listeners.
  std::optional<MpChangeFormREFR::Lock> GetLock() const;
  // ADR-073 step 3 (ADR-065: the save is the state): true when an
  // owner's engine wrote this reference's lock, or its load door pair's, so
  // the record holds a lock fact of its own. A lock GetLock reads from the
  // game file's XLOC alone is the engine's load default, which the owner's
  // schedule may already have changed (a shop's door unlocked by day), so
  // no seat is sent it: each keeps its own engine's lock until an owner's
  // report (its standing lock at bind, or a write) records one
  bool LockRecorded() const;
  // `resend`: sent to its listeners even when the record held it already (a
  // reset's relock, sent after whatever was served before it)
  void SetLock(const MpChangeFormREFR::Lock& lock, bool resend = false);
  // The record's lock dropped, this side's and its load door pair's (a cell's
  // reset returns the game files' lock): GetLock reads the XLOC again, and no
  // seat is sent it, each keeping its own engine's lock until an owner's
  // report records one
  void ForgetLock();
  // The record's lock returned to the game files' lock (this side's XLOC,
  // else its load door pair's) and sent as any lock write is, so a game that
  // takes the lock from the record alone locks its copy; dropped where the
  // files hold none
  void ReturnLockToFiles(bool resend = false);
  void SendLockPrompt(MpActor& to);
  // whether `actorId` was prompted on this reference's lock
  // within `windowMs`, while no game had written the lock (the activation's
  // prompt on an unrecorded lock, ProcessActivateNormal). Its engine's word
  // on that lock is then the lock's (ActionListener::OnLockEngineWrite):
  // with no owner's write, the activator's own engine decides
  bool PromptedOnUnrecordedLock(uint32_t actorId, uint64_t windowMs) const;
  // The other side of a load door (its XTEL) when the engine shares one lock
  // between the two: a door with no lock of its own reads and writes its
  // linked door's (assumed from a decompile of 1.6.1170:
  // TESObjectREFR::GetLock 20223 looks up the linked door through the
  // teleport data when the door has no ExtraLock, and the lock bookkeeping
  // 19512 forwards to it).
  // None for a reference with no XTEL, and for a pair whose two sides
  // both carry an XLOC in the game files (two locks).
  std::optional<uint32_t> LockPairId() const;
  // The record's lock (none read as unlocked) as the `lock` property, to
  // `to` alone, for this reference and its pair's other side, each where
  // `to` is among its listeners: the record sent back to a game whose engine
  // wrote the lock without owning it (ADR-063: a non-owner renders).
  void SendLockTo(MpActor& to);
  // traps follow the interaction, ADR-068's DestructionStage
  // row: the reference's destruction as the server recorded it (the stage
  // the engine reached, the destroyed flag), none while nobody reported one
  // (the game files' state); the write is the record's alone (saved), the
  // relay and the late subscriber's serve are ActionListener's and
  // PartOne's
  std::optional<MpChangeFormREFR::Destruction> GetDestruction() const;
  void SetDestruction(const MpChangeFormREFR::Destruction& destruction);
  // ADR-068 rung 3 (the script record): the last record the
  // reference's owner reported of the scripts attached to it, with the
  // sequence and the view the server stamped (ScriptStateRecord.h), none
  // while nobody reported one; the write is the record's alone (saved). The
  // read is the record in place, valid until the reference's next edit
  const std::optional<ScriptStateRecord>& GetScriptState() const;
  void SetScriptState(std::optional<ScriptStateRecord> record);
  // ADR-068 rung 4 (the state rows): the object's sequence at the ref
  // state's last record (MpChangeFormREFR::refStateSeq), none while no
  // script moved its enabled or deleted state
  std::optional<uint32_t> GetRefStateSeq() const;
  // the ref state's record as its owner's call moved it (ActionListener's
  // record branch; wire-rules ref_state): the deleted flag and the object's
  // sequence written, then Enable or Disable as the record now says (an
  // actor's grid changes are MpActor's), and a world object put on the grid
  // (an attach by record, a re-enable), where a recorded one stays while
  // disabled so every seat that loads its cell is served its state
  void SetRefState(bool disabled, bool deleted, uint32_t seq);
  // a game-file world object whose ref state is recorded keeps its place on
  // the grid while disabled (ForceSubscriptionsUpdate): its create word and
  // its served state reach every seat that loads its cell; so does a spell
  // channel copy once its creator first enabled it (IsCreatedCopy), so the
  // creator's Disable(true) fades on every screen and a later seat is served
  // its state
  bool KeepsGridWhileDisabled() const;
  // ADR-073 decision 13, the spell channel: a copy the server
  // placed for a reference a seat's script created, marked by its script
  // placement's self, the creator's actor (a runtime form, no plugin)
  bool IsCreatedCopy() const;
  // a channel copy's enabled state as its creator's engine set it, kept
  // quietly (the creator's Enable and Disable are relayed as the natives
  // themselves, so the receivers' engines fade): disabled and its sequence
  // written; a copy with no sequence yet (placed disabled, never enabled)
  // stays off the grid, and an enabled one is put on it
  void SetCreatedRefState(bool disabled, std::optional<uint32_t> seq);
  // the reference starts disabled as the game files place it (initially
  // disabled, or under an enable parent that disables it), written when the
  // loader attaches it by its record (WorldState::AttachEspmRecord's
  // `recorded`), so its first recorded call applies to the engine's own
  // start; no save request, no grid change, no sequence
  void MarkDisabledByFiles();
  // the apply built from the record, stamped with the sequence and the view
  // the record was taken at (false without a record); served ahead of a
  // grant (ApplyHostDecisions) and behind the create word (onSubscribe)
  bool BuildScriptStateApply(ScriptStateApplyMessage& out) const;
  void PutItem(MpActor& actor, const Inventory::Entry& entry);
  void TakeItem(MpActor& actor, const Inventory::Entry& entry);
  // a mover whose put or take the server
  // refused (a reach, a missing item, no hold on the container) hears both
  // inventories again
  void ResyncAfterRefusedMove(MpActor& ac);
  // The container's record as `viewer`'s game is sent it: the record, or the
  // view WorldState::containerViewFor gives that game (a hold's
  // prisoner-belongings chest names the viewer's own stacks as its own
  // player's). Every send of a container's record goes through these: to
  // one game (`to`, the actor whose user hears it), or to each listener's
  // game, each its own view, one dump shared by every game a view leaves as
  // the record
  Inventory InventoryFor(const MpActor& viewer) const;
  void SendInventoryTo(MpActor& to);
  void SendInventoryToActorListeners();
  // the container's holder (ADR-067 decision 6: one at a time; the live view's
  // set kept), read by the tests and released by a player's disconnect
  // (PartOne)
  bool IsContainerOccupant(const MpActor* actor) const;
  void RemoveContainerOccupant(MpActor& actor);
  // the container's holder, nullptr for none
  MpActor* GetContainerHolder() const;
  // a holder gone has no menu open here any more: one disabled, in another
  // cell or world, or out of the occupation reach (a barter's holder
  // measured against its merchant, any other against the container) leaves
  void PruneContainerHolds();
  // ADR-063 (a container's opener owns it): a barter's hold of its
  // merchant's container, judged by ActionListener's barter hold: the
  // barterer holds it as an open does, with no container menu opened (no
  // isOpen, no contents sent; the barter's own menu is open), its hold
  // measured against `merchant` (PruneContainerHolds), and released by the
  // container's second activation as a container's close is
  void TakeBarterHold(MpActor& barterer, uint32_t merchant);
  // whether `actor` holds the container by a barter (TakeBarterHold), and
  // the merchant that barter trades with, none for no barter's hold
  bool IsBarterHolder(const MpActor& actor) const;
  std::optional<uint32_t> GetBarterMerchant(const MpActor& actor) const;
  // ADR-063: the restock day of a merchant's container, the shared clock's
  // day of its last reset by its holder's engine; none while never
  // restocked
  std::optional<uint32_t> GetVendorResetDay() const;
  // ADR-063: a container's reset as its owner's engine reported it (the
  // server never rolls one): its contents set to `contents` exactly, its
  // wall-clock reloot dropped, and sent to every game that watches it
  // (inventory); RecordRestock, a merchant's container's, also stamps its
  // restock day `day` and sends it (vendorResetDay)
  void RecordContents(const Inventory& contents);
  void RecordRestock(const Inventory& contents, uint32_t day);
  // a furniture's recorded user, or nullptr: set at a use's activation
  // (ProcessActivateNormal's FURN branch), cleared by its closing
  // activation and by the occupant's destroy or disable; read by the owner
  // of the furniture's graph events (wire-rules object_animation)
  MpActor* GetOccupant() const noexcept { return occupant; }
  // whether `activationSource`'s activation of
  // this reference is a player's read of a world book, which
  // ProcessActivateNormal's book branch answers with the open, or with the
  // Take when the player's open book is this one: a BOOK that teaches no
  // spell, activated by an actor a user plays, in its own game's report (not
  // a host's). ActionListener::OnActivate asks it before physics' pickup
  // rule, which judges a book's Take alone (RefusePropPickup)
  bool IsBookReadBy(const MpObjectReference& activationSource,
                    bool reportedByHost) const;
  // the read's Take: the player's open book is this one, so its activation is
  // the Book Menu's Take, the engine's pickup and no activation of its own
  // (Activate runs the pickup alone)
  bool IsBookTakeBy(const MpObjectReference& activationSource,
                    bool reportedByHost) const;
  // a player's pickup of a game-file item runs in its own engine: the taker
  // this reference is granted to, 0 for none or a lapsed grant
  // (GrantPickupToEngine, TakeByEngine)
  uint32_t GetPickupGrantee() const;
  // the most of `itemBaseId` a take of this placement can add: its count,
  // times the most one roll of its leveled item list (XLIB) can give of that
  // base when it has one and no recorded roll (a recorded roll is one item)
  uint32_t PickupMost(uint32_t itemBaseId) const;
  // ADR-049: a placed leveled item's roll, the server's one roll for it,
  // kept on its record (leveledPick, the loader's level in fateLevel) and
  // sent in its fate entry ahead of every engine's own roll. The recorded
  // pick in the running load order; none before its roll, or for a pick
  // whose plugin the server does not load
  std::optional<uint32_t> GetLeveledPick() const;
  // whether the server rolls this reference: a game-file placement, no
  // actor, an item base, a leveled item list (XLIB, an LVLI) every roll of
  // which gives exactly one item (LeveledListUtils::RollsOneItem); read
  // once
  bool IsRollablePlacement() const;
  // rolls a rollable placement with no recorded pick at the level its zone
  // gives `loaderLevel` (WorldState::RollLevelAt) and records the pick with
  // `loaderLevel`; true when it rolled now
  bool RollLeveledPickIfUnrolled(uint16_t loaderLevel);
  // rolls a rollable placement again at its record's loader level (its
  // cell's reset) and records the pick; true when it rolled
  bool RerollLeveledPick();
  // how long a grant waits for its taker's report before another taker's
  // activation may be granted it
  static constexpr std::chrono::milliseconds kPickupGrant{ 10000 };
  void SetRelootTime(std::chrono::system_clock::duration newRelootTime);
  void SetChanceNoneOverride(uint8_t chanceNone);
  void SetCellOrWorld(const FormDesc& worldOrCell);
  void SetAnimationVariableBool(AnimationVariableBool animationVariableBool,
                                bool value);
  void SetActivationBlocked(bool blocked);
  void ForceSubscriptionsUpdate();
  // the trigger volume's shape: 0 or 1 the box the vertices make, 2 a
  // sphere of the bounds' radius (libespm REFR XPRM type)
  void SetPrimitive(const NiPoint3& boundsDiv2, uint32_t primitiveType = 0);
  void UpdateHoster(uint32_t newHosterId);
  void TellHostedByOther(MpActor& game);
  // ADR-073 decision 6: the word on the actor for every game that hears it
  // (`riddenBy`): the idx of the player whose game rides it, 0 for none.
  // RiderMessage is that word for one game.
  void TellRider(uint32_t riderIdx);
  UpdatePropertyMessage RiderMessage(uint32_t riderIdx);
  void SetPropertyValueDump(const std::string& propertyName,
                            const std::string& valueDump,
                            bool isVisibleByOwner, bool isVisibleByNeighbor);
  void SetTeleportFlag(bool value);
  void SetPosAndAngleSilent(const NiPoint3& pos, const NiPoint3& rot);
  void Delete();
  void SetCount(uint32_t count);

  // If you want to completely remove ObjectReference from the grid you need
  // toUnsubscribeFromAll and then RemoveFromGridAndUnsubscribeAll. Do not use
  // any of these functions without another in new code if you have no good
  // reason for this.
  void UnsubscribeFromAll();
  void RemoveFromGridAndUnsubscribeAll();

  void SetInventory(const Inventory& inv);
  void AddItem(uint32_t baseId, uint32_t count);
  void AddItems(const std::vector<Inventory::Entry>& entries);
  // the leveled roll's gap: AddItem for several plain items at once,
  // as a leveled
  // roll lands them: one change-form edit (Inventory::AddPlainItems), so one
  // save request and one inventory update to the owner's game, then
  // OnItemAdded raised once per entry in their order, each as AddItem raises
  // it; never a record edit, a change-form copy and an inventory
  // serialization per item (the deferred channel keeps only the last of
  // them)
  void AddPlainItems(const std::vector<Inventory::Entry>& entries);
  void RemoveItem(uint32_t baseId, uint32_t count, MpObjectReference* target);
  void RemoveItems(const std::vector<Inventory::Entry>& entries,
                   MpObjectReference* target = nullptr);
  void RemoveAllItems(MpObjectReference* target = nullptr);
  void RelootContainer();
  void RegisterProfileId(int32_t profileId);
  void RegisterPrivateIndexedProperty(
    const std::string& propertyName,
    const std::string& propertyValueStringified);

  static void Subscribe(MpObjectReference* emitter,
                        MpObjectReference* listener);
  static void Unsubscribe(MpObjectReference* emitter,
                          MpObjectReference* listener);

  void SetLastAnimation(const std::string& lastAnimation);
  // the reference's last behavior graph event as the record holds it (an
  // accepted script call's or ObjectAnimation's), none before any: the view
  // a script record is stamped with (ADR-068 rung 3, amendment A)
  std::optional<std::string> GetLastAnimation() const;
  // the graph variables a script set
  // on this world object as the record keeps them (MpChangeForm's
  // graphVariables), empty when none; and one more kept where the record's
  // slot rule puts it (wire-rules natives::variable_slot, the names
  // compared without case), false when nothing changed (a call older than
  // the one kept)
  std::vector<MpChangeFormREFR::GraphVariable> GetGraphVariables() const;
  bool KeepGraphVariable(MpChangeFormREFR::GraphVariable variable);
  void SetNodeTextureSet(const std::string& node,
                         const espm::LookupResult& textureSet,
                         bool firstPerson);
  void SetNodeScale(const std::string& node, float scale, bool firstPerson);
  void SetDisplayName(const std::optional<std::string>& newName);

  const std::set<MpObjectReference*>& GetListeners() const;
  const std::set<MpObjectReference*>& GetEmitters() const;

  // uses GetRelootTime if nullopt passed, and schedules nothing when that is
  // none
  void RequestReloot(
    std::optional<std::chrono::system_clock::duration> time = std::nullopt);
  void DoReloot();
  std::shared_ptr<std::chrono::time_point<std::chrono::system_clock>>
  GetNextRelootMoment() const;

  virtual MpChangeForm GetChangeForm() const;
  virtual void ApplyChangeForm(const MpChangeForm& changeForm);
  const DynamicFields& GetDynamicFields() const;

  // ADR-056: the world's quest stages, as
  // the world's journal reference keeps them in its change form
  // (PartOne::WorldJournal); empty when none; false when unchanged
  std::vector<QuestStageDone> GetQuestStages() const;
  bool SetQuestStages(std::vector<QuestStageDone> stages);

  // ADR-068 rung 4: the world's alias fills and created items' marks
  // and its world globals, on the same journal; empty when none; false when
  // unchanged
  std::vector<MpChangeFormREFR::AliasFill> GetAliasFills() const;
  bool SetAliasFills(std::vector<MpChangeFormREFR::AliasFill> fills);
  std::vector<PlayerGlobal> GetWorldGlobals() const;
  bool SetWorldGlobals(std::vector<PlayerGlobal> globals);
  // a script's writes to forms nobody owns, on the same journal, in the
  // order they were made; empty when none; false when unchanged
  std::vector<MpChangeFormREFR::WorldFormWrite> GetWorldForms() const;
  bool SetWorldForms(std::vector<MpChangeFormREFR::WorldFormWrite> writes);
  // the hour each unhosted cell's last host left it, on the same journal;
  // empty when none; false when unchanged
  std::vector<MpChangeFormREFR::CellLeftHour> GetCellLeftHours() const;
  bool SetCellLeftHours(std::vector<MpChangeFormREFR::CellLeftHour> hours);

  // the map markers in this reference's
  // change form, a player's (its discoveries and its own quests' markers) or,
  // since ADR-073 step 4's S6, the world journal's (a
  // world quest's markers, served to every player at its login); empty when
  // none. Recording one again keeps the wider travel flag
  // (wire-rules markers' map_marker_travel_after) and returns whether
  // anything changed; setting the whole list returns false when unchanged
  std::vector<MapMarker> GetMapMarkers() const;
  bool RecordMapMarker(const FormDesc& refr, bool canTravel);
  bool SetMapMarkers(std::vector<MapMarker> markers);

  // ADR-068 rung 5: the world's quest runs, on the same journal; and
  // the condition-read script variables, the journal's the world's keys, a
  // player's actor's its own; empty when none; false when unchanged
  std::vector<MpChangeFormREFR::QuestRun> GetQuestRuns() const;
  bool SetQuestRuns(std::vector<MpChangeFormREFR::QuestRun> runs);
  std::vector<MpChangeFormREFR::ScriptVariable> GetScriptVariables() const;
  bool SetScriptVariables(
    std::vector<MpChangeFormREFR::ScriptVariable> variables);

  // ADR-057: the spell whose
  // accepted cast made the server place this reference, none for every
  // other form; the record's mark for the sweep at load
  std::optional<FormDesc> GetPlacedBySpell() const;
  void SetPlacedBySpell(const FormDesc& spell);
  // ADR-068 rung 4 (the script set, W3): the script's self and the base
  // whose placement made the server place this reference, none for every
  // other form
  std::optional<MpChangeFormREFR::PlacedByScript> GetPlacedByScript() const;
  void SetPlacedByScript(const FormDesc& self, const FormDesc& base);

  // This method removes ObjectReference from a current grid and doesn't attach
  // to another grid
  void SetCellOrWorldObsolete(const FormDesc& worldOrCell);

  using Visitor = std::function<void(MpObjectReference*)>;
  void VisitNeighbours(const Visitor& visitor);

  void SendInventoryUpdate();
  const std::vector<MpActor*>& GetActorListeners() const noexcept;

  // the games an act on this reference reached: how many, whether its owner
  // was one of them, and the owner's actor (0 for none)
  struct OwnerSend
  {
    size_t sent = 0;
    bool toOwner = false;
    uint32_t owner = 0;
  };

  // An act on this reference to its owner, the game whose engine runs its
  // scripts (WorldState::HostOf: an actor's simulator, else its cell's
  // host), wherever that game's player stands, and with `listeners` to the
  // other players listening to it; never to `except`, the game that ran it
  // already. `send` delivers to one game and is told whether it is the
  // owner's.
  OwnerSend SendToOwnerAndActorListeners(
    const MpActor* except, bool listeners,
    const std::function<void(MpActor& to, bool owner)>& send) const;

  // A change to this game-file reference's record to each game that holds no
  // form of it to apply a property to, its owner and every game that has its
  // cell loaded, when that game's player is none of its listeners: its engine
  // takes the change as the call that makes it (`function` with `args`, run
  // on the game-file reference). The record is written before; a listener
  // had the property already
  void CallOutOfRange(
    const char* function,
    const std::vector<std::optional<
      std::variant<bool, double, std::string, SpSnippetObjectArgument>>>& args)
    const;

  static const char* GetPropertyPrefixPrivate() noexcept { return "private."; }
  static const char* GetPropertyPrefixPrivateIndexed() noexcept
  {
    return "private.indexed.";
  }

  void SendPapyrusEvent(const char* eventName,
                        const VarValue* arguments = nullptr,
                        size_t argumentsCount = 0) override;

protected:
  void Init(WorldState* parent, uint32_t formId, bool hasChangeForm) override;

  void EnsureBaseContainerAdded(espm::Loader& espm);

  void SendMessageToActorListeners(const IMessageBase& msg,
                                   bool reliable) const;

private:
  // the last prompt on an unrecorded lock, its actor and when
  uint32_t unrecordedPromptTo = 0;
  std::chrono::steady_clock::time_point unrecordedPromptAt{};

  // ADR-049: `pcLevel` is the level a leveled
  // item entry rolls at (an actor's fate level, else 1)
  void AddContainerObject(const espm::CONT::ContainerObject& containerObject,
                          std::map<uint32_t, uint32_t>* itemsToAdd,
                          uint32_t pcLevel = kPlayerCharacterLevelDefault);
  void InitScripts();
  void MoveOnGrid(GridImpl<MpObjectReference*>& grid);
  void InitListenersAndEmitters();
  void SendOpenContainer(uint32_t refId);

  void CheckInteractionAbility(MpObjectReference& ac);
  bool IsLocationSavingNeeded() const;
  void ProcessActivateNormal(MpObjectReference& activationSource,
                             bool reportedByHost = false,
                             const Inventory* openerContents = nullptr);
  bool ProcessActivateSecond(MpObjectReference& activationSource);
  void GivePickupItemsToActivationSource(MpObjectReference& activationSource,
                                         const espm::LookupResult& base);
  // a player's activation of a game-file item: granted to that taker, whose
  // game is told to run the activation's default processing, the engine's
  // own pickup; true when the activation is answered here (granted, or
  // refused for another taker's grant)
  bool GrantPickupToEngine(MpObjectReference& activationSource, espm::Type t,
                           bool reportedByHost);
  // the granted taker's report of what its engine's pickup added
  void TakeByEngine(MpActor& ac, const Inventory::Entry& e);
  // whether a taken item of `itemBaseId` is this reference's: its recorded
  // roll alone when the server rolled it (ADR-049), else its base or a base
  // its leveled item list (XLIB) can roll
  bool StandsForItem(uint32_t itemBaseId) const;
  // the items this placement holds: its count (XCNT, or the change form's),
  // one at least
  uint32_t PickupCount() const;
  // this placement's leveled item list (XLIB) as the browser finds it; no
  // record for a placement with none
  espm::LookupResult LeveledPlacementList() const;
  void ActivateChilds();
  // ADR-067 decision 6: a container's or a
  // corpse's holder, one at a time (the live view's shared set,
  // kept as the set it was and holding one); furniture keeps the one
  // occupant below
  void AddContainerOccupant(MpActor& actor);
  void PruneContainerOccupants(float reach);
  // ADR-063: a merchant's container travels with the merchant
  // (Subscribe, Unsubscribe): a game that sees a merchant is subscribed to
  // each container its factions name that the server holds, and released at
  // its last merchant of it unless the container's grid pairs them
  static void CarryMerchantContainers(MpActor& merchant, MpActor& game);
  static void ReleaseMerchantContainers(MpActor& merchant, MpActor& game);
  // whether `game` sees one of this container's merchants
  bool SeesMerchantGame(MpActor& game) const;
  // whether the grid pairs this reference and `other` (the squares around
  // this one in its cell or world)
  bool GridPairs(MpObjectReference& other);
  bool CheckIfObjectCanStartOccupyThis(MpObjectReference& activationSource,
                                       float occupationReach);

  bool everSubscribedOrListened = false;
  std::unique_ptr<std::set<MpObjectReference*>> listeners;
  std::vector<MpActor*> actorListenerArray;

  // Should be empty for non-actor refs
  std::unique_ptr<std::set<MpObjectReference*>> emitters;

  // The following keys were originally formIds, but changed to pointers for
  // the sake of performance. Luckily, the server never releases objects, so
  // the pointers are always valid.
  // TODO: ensure primitivesWeAreInside is freed correctly
  std::unique_ptr<std::map<MpObjectReference*, bool /* wasInside */>>
    emittersWithPrimitives;
  std::unique_ptr<std::set<MpObjectReference*>> primitivesWeAreInside;

  std::string baseType;
  uint32_t baseId = 0;
  MpActor* occupant = nullptr;
  std::shared_ptr<OccupantDestroyEventSink> occupantDestroySink;
  std::shared_ptr<OccupantDisableEventSink> occupantDisableSink;
  // the container's holder (one at most, ADR-067 decision 6; the shared set
  // kept) and its sinks; the sinks leave with the actor on its normal way
  // out (the closing activation, the pruning), never from inside their own
  // callback
  std::set<MpActor*> containerOccupants;
  std::map<MpActor*,
           std::pair<std::shared_ptr<OccupantDestroyEventSink>,
                     std::shared_ptr<OccupantDisableEventSink>>>
    containerOccupantSinks;
  // a barter's holders (TakeBarterHold) by the merchant each trades with,
  // whose distance the prune measures; leaves with its holder
  std::map<MpActor*, uint32_t> barterMerchants;
  std::optional<std::chrono::system_clock::duration> relootTimeOverride;
  std::unique_ptr<uint8_t> chanceNoneOverride;
  bool activationBlocked = false;
  uint32_t pickupGrantee = 0;
  std::chrono::steady_clock::time_point pickupGrantUntil{};
  // IsRollablePlacement's answer, read once
  mutable std::optional<bool> rollablePlacement;
  // the roll of a rollable placement at `loaderLevel`, recorded; true when
  // the list gave one item
  bool RecordLeveledPick(uint16_t loaderLevel, const char* why);

  struct Impl;
  std::shared_ptr<Impl> pImpl;

protected:
  void BeforeDestroy() override;
  UpdatePropertyMessage CreatePropertyMessage_(MpObjectReference* self,
                                               const char* name,
                                               const std::string& valueDump);
  UpdatePropertyMessage PreparePropertyMessage_(MpObjectReference* self,
                                                const char* name,
                                                const std::string& valueDump);

  const std::shared_ptr<FormCallbacks> callbacks;
};
