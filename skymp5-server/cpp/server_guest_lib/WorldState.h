#pragma once
#include "ConditionsEvaluator.h" // ConditionsEvaluatorSettings
#include "FormIndex.h"
#include "Grid.h"
#include "GridElement.h"
#include "MpChangeForms.h"
#include "MpForm.h"
#include "MpObjectReference.h"
#include "NiPoint3.h"
#include "PartOneListener.h"
#include "ZoneLevel.h"
#include "condition_functions/ConditionFunctionMap.h"
#include "libespm/Loader.h"
#include "papyrus-vm/VirtualMachine.h"
#include "script_objects/MpFormGameObject.h"
#include <MakeID.h>
#include <Timer.h>
#include <algorithm>
#include <chrono>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <spdlog/spdlog.h>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

#ifdef AddForm
#  undef AddForm
#endif

class MpActor;
class FormCallbacks;
class MpChangeForm;
namespace Viet {
template <typename T, typename FormDescType, typename FilterType>
class ISaveStorage;
}
class IScriptStorage;
class GameModeEvent;

// The game clock at one instant, as the engine's six time globals hold it.
// PartOne computes it in Rust.
struct GameTimeNow
{
  uint32_t year = 0;
  uint32_t month = 0; // from 0, Morning Star
  uint32_t day = 1;   // from 1
  float hour = 0.f;
  float daysPassed = 0.f;
  float timeScale = 0.f;
};

class WorldState
{
  friend class MpObjectReference;
  friend class MpActor;

public:
  using FormCallbacksFactory = std::function<FormCallbacks()>;

  struct NpcSettingsEntry
  {
    bool spawnInInterior = false;
    bool spawnInExterior = false;
    bool overriden = false;
  };

public:
  WorldState();
  WorldState(const WorldState&) = delete;
  WorldState& operator=(const WorldState&) = delete;

  void Clear();

  const std::chrono::steady_clock::time_point& GetStartPoint() const;

  void AttachEspm(espm::Loader* espm,
                  const FormCallbacksFactory& formCallbacksFactory);
  void AttachSaveStorage(
    std::shared_ptr<
      Viet::ISaveStorage<MpChangeForm, FormDesc, std::vector<FormDesc>>>
      saveStorage);
  void AttachScriptStorage(std::shared_ptr<IScriptStorage> scriptStorage);

  void AddForm(std::unique_ptr<MpForm> form, uint32_t formId,
               bool skipChecks = false,
               const MpChangeForm* optionalChangeFormToApply = nullptr);

  // every game-file
  // actor whose ChangeForm the save holds, loaded onto the grid at its saved
  // position as the save attaches (a deferred record is invisible to every
  // seat until something loads it)
  void LoadDeferredActors();

  void LoadChangeForm(const MpChangeForm& changeForm,
                      const FormCallbacks& callbacks);

  void Tick();

  // an actor whose effects run is advanced
  // on every Tick until none is left (MpActor::AdvanceEffects)
  void TrackEffects(uint32_t actorFormId);

  void RequestReloot(MpObjectReference& ref,
                     std::chrono::system_clock::duration time);

  void RequestSave(MpObjectReference& ref);
  // at a stop, every record's unsaved edit is
  // requested and the save storage driven until nothing is pending or in
  // flight, within the budget; true when drained. `requested` receives the
  // number of forms whose unsaved edit the flush requested. A process that
  // exits on SIGTERM without it loses up to 30 s of a moving record (the
  // movement policy) and the batch in flight (at a restart,
  // a walking resident back 800 to 1,200 units)
  bool FlushSaveStorage(std::chrono::milliseconds budget,
                        size_t* requested = nullptr);
  bool HasEspmFile(std::string_view filename) const noexcept;

  template <typename T>
  Viet::Promise<Viet::Void> SetTimer(T&& duration,
                                     uint32_t* outTimerId = nullptr)
  {
    return timerRegular.SetTimer(std::forward<T>(duration), outTimerId);
  }

  template <typename T>
  Viet::Promise<Viet::Void> SetEffectTimer(T&& duration,
                                           uint32_t* outTimerId = nullptr)
  {
    return timerEffects.SetTimer(std::forward<T>(duration), outTimerId);
  }

  bool RemoveTimer(uint32_t timerId);
  Viet::Promise<Viet::Void> SetTimer(
    std::reference_wrapper<const std::chrono::system_clock::time_point>
      wrapper);
  Viet::Promise<Viet::Void> SetEffectTimer(
    std::reference_wrapper<const std::chrono::system_clock::time_point>
      wrapper);
  bool RemoveEffectTimer(uint32_t timerId);

  // Loads a requested form, likely resulting in whole chunk
  // loading if not yet loaded. `sighted`: a host's engine has the actor
  // attached and enabled (the roster), so
  // the loader's disabled filters (initially disabled, an enable parent
  // that disables) do not apply to it
  const std::shared_ptr<MpForm>& LookupFormById(
    uint32_t formId, std::stringstream* optionalOutTrace = nullptr,
    bool sighted = false);

  // No loading
  MpForm* LookupFormByIdx(int idx);

  // No loading version of LookupFormById
  const std::shared_ptr<MpForm>& LookupFormByIdNoLoad(uint32_t formId);

  // ADR-068 rung 4 (the state rows, amendment B read 2): attaches a
  // game-file reference for its first recorded ref state, the loader's type
  // and disabled filters yielding as for a reference whose saved record
  // carries refStateSeq (LoadForm), so a marker, a collision box or an
  // initially disabled activator a host's script enables or disables is the
  // server's to record and serve; true when the reference stands attached
  // (already, or now). An ACHR's actor attaches as an actor; a deleted
  // record, a leveled actor's placement and an NPC under npcEnabled false
  // stay skipped
  bool AttachForRecord(uint32_t formId);
  // whether the server holds anything of a game-file reference: its form, or
  // a saved record a later load attaches. A reference it holds nothing of has
  // nothing a reset returns (ADR-095 decision 1), and is never loaded for one
  bool HoldsRecord(uint32_t formId) const;
  // ADR-063 (a container's opener owns it): a merchant container's restock
  // day as the server records it (MpChangeFormREFR's vendorResetDay), read
  // without loading the reference: the loaded reference's, else the saved
  // record a later load applies (a game-file reference's after a restart,
  // before anything loads it); none for a form the server holds no record
  // of, no reference or a container never restocked
  std::optional<uint32_t> RecordedVendorResetDay(uint32_t formId) const;
  // ADR-063 (a container's opener owns it): a merchant's container, the
  // reference a vendor faction's VENC names (FACT, a form id of its own
  // file, resolved here), 0 for a faction that names none or no FACT; read
  // once per faction
  uint32_t MerchantContainerOf(uint32_t faction);
  // whether a vendor faction of the load order names `container` its
  // merchant container (every FACT's VENC, read once)
  bool IsMerchantContainer(uint32_t container);
  // the merchants each container travels with: noted as a merchant actor
  // meets a game (MpObjectReference::Subscribe), so the container's own
  // grid pass finds the games that see one of its merchants
  void NoteMerchantContainers(uint32_t merchant,
                              const std::vector<uint32_t>& containers);
  std::vector<uint32_t> MerchantsOfContainer(uint32_t container) const;

  void SendPapyrusEvent(MpForm* form, const char* eventName,
                        const VarValue* arguments, size_t argumentsCount);

  const std::set<MpObjectReference*>& GetNeighborsByPosition(
    uint32_t cellOrWorld, int16_t cellX, int16_t cellY);

  std::shared_ptr<std::vector<uint32_t>> GetAllForms(uint32_t modIndex);
  // The ids of the loaded forms of one mod index, read afresh at each call
  // (GetAllForms keeps its first answer): 0xff, the runtime forms, holds every
  // player's actor, each loaded with its ChangeForm at the start
  std::vector<uint32_t> LoadedFormIds(uint32_t modIndex) const;

  // See LookupFormById comment
  template <class F>
  F& GetFormAt(uint32_t formId)
  {
    const std::shared_ptr<MpForm>& form = LookupFormById(formId);
    if (!form) {
      throw std::runtime_error(
        fmt::format("Form with id {:#x} doesn't exist", formId));
    }

    F* typedForm = nullptr;

    if constexpr (std::is_same_v<F, MpActor>) {
      typedForm = form->AsActor();
    } else if constexpr (std::is_same_v<F, MpObjectReference>) {
      typedForm = form->AsObjectReference();
    } else {
      typedForm = dynamic_cast<F*>(form.get());
    }

    if (!typedForm) {
      if constexpr (std::is_same_v<F, MpActor>) {
        if (auto ref = std::dynamic_pointer_cast<MpObjectReference>(form)) {
          auto pos = ref->GetPos();
          spdlog::warn(
            "Specified Form is ObjectReference, but we tried to treat it as "
            "Actor, likely because of a client bug. formId={:#x}, "
            "baseId={:#x}, pos is {:.2f} {:.2f} {:.2f} at {}",
            formId, ref->GetBaseId(), pos.x, pos.y, pos.z,
            ref->GetCellOrWorld().ToString());
        }
      }
      throw std::runtime_error(
        fmt::format("Form with id {:#x} is not {} (actually it is {})", formId,
                    F::Type(), MpForm::GetFormType(&*form)));
    }

    return *typedForm;
  };

  template <class FormType = MpForm>
  void DestroyForm(uint32_t formId,
                   std::shared_ptr<FormType>* outDestroyedForm = nullptr)
  {
    auto it = forms.find(formId);
    if (it == forms.end()) {
      throw std::runtime_error(
        static_cast<const std::stringstream&>(std::stringstream()
                                              << "Form with id " << std::hex
                                              << formId << " doesn't exist")
          .str());
    }

    auto& form = it->second;
    if (!dynamic_cast<FormType*>(form.get())) {
      std::stringstream s;
      s << "Expected form " << std::hex << formId << " to be "
        << MpForm::GetFormType<FormType>() << ", but got "
        << MpForm::GetFormType(form.get());
      throw std::runtime_error(s.str());
    }

    if (outDestroyedForm)
      *outDestroyedForm = std::dynamic_pointer_cast<FormType>(it->second);

    it->second->BeforeDestroy();

    if (auto formIndex = dynamic_cast<FormIndex*>(form.get())) {
      // the idx's unreliable slot points at this form: cleared with it, or
      // the next form given the idx is found through a freed pointer
      if (formIndex->idx < refrByIdxUnreliable.size()) {
        refrByIdxUnreliable[formIndex->idx] = nullptr;
      }
      if (formIdxManager && !formIdxManager->DestroyID(formIndex->idx))
        throw std::runtime_error("DestroyID failed");
    }

    forms.erase(it);
  };

  espm::Loader& GetEspm() const;
  bool HasEspm() const;
  espm::CompressedFieldsCache& GetEspmCache();
  IScriptStorage* GetScriptStorage() const;
  VirtualMachine& GetPapyrusVm();
  const std::set<uint32_t>& GetActorsByProfileId(int32_t profileId) const;
  const std::set<uint32_t>& GetActorsByPrivateIndexedProperty(
    const std::string& privateIndexedPropertyMapKey) const;
  std::string MakePrivateIndexedPropertyMapKey(
    const std::string& propertyName,
    const std::string& propertyValueStringified);
  uint32_t GenerateFormId();
  void SetRelootTime(const std::string& recordType,
                     std::chrono::system_clock::duration time);
  std::optional<std::chrono::system_clock::duration> GetRelootTime(
    const std::string& recordType) const;

  // Utility function to check if the provided baseId has the certain keyword
  bool HasKeyword(uint32_t baseId, const char* keyword);

  // the CELL a reference is in: the record's
  // worldOrCell for an interior; for an exterior, the CELL at the
  // reference's 4096-unit grid square (floor, as the engine's grid and
  // GetParentCell count it) from libespm's index of every exterior CELL;
  // none when no file has a CELL there (unhostable, never 0).
  std::optional<uint32_t> CellOf(const MpObjectReference& ref) const;
  std::optional<uint32_t> CellOf(uint32_t cellOrWorld,
                                 const NiPoint3& pos) const;
  // The encounter zone a game-file reference at `pos` in `cellOrWorld` rolls
  // in: its placement's own (XEZN), else its cell's, else, outdoors, its
  // worldspace's; none without one
  std::optional<EncounterZoneLevels> EncounterZoneOf(
    uint32_t refId, uint32_t cellOrWorld, const NiPoint3& pos) const;
  // ADR-049 decision 1: the level a game-file placement at `pos` in
  // `cellOrWorld` rolls its leveled list at for the loader's level: its
  // encounter zone's level for it (ZoneRollLevel, as the engine's
  // GetCalcLevel 20205 computes it through the zone, fn 18198), the loader's
  // own without a zone. A leveled actor's template chain and a placed
  // leveled item roll at it alike
  uint16_t RollLevelAt(uint32_t refId, uint32_t cellOrWorld,
                       const NiPoint3& pos, uint16_t loaderLevel) const;
  // The player actor whose game simulates the reference where it stands:
  // its cell's host, or the actor's follower in a cell nobody hosts, or
  // nullptr.
  MpActor* HostOf(const MpObjectReference& ref);
  // Whether `cellOrWorld` is an interior CELL record (libespm CELL::Interior).
  bool IsInteriorCell(uint32_t cellOrWorld);
  // Whether `formId` is a persistent placed reference in the game files
  // (the record header's PersistentReference flag); false for a server-made
  // form or an id no file has. The door rule asked it until a decision memo
  // (every actor's door alike); CellHostTest reads it as that
  // memo's premise.
  bool IsPersistentReference(uint32_t formId);
  // ADR-049: the game files' records at the
  // chunks around (x, y) of `cellOrWorld` (its grid squares, 4096 units),
  // loaded once each: the grid's own loader (GetNeighborsByPosition, a 3x3)
  // factored out for the fate pass, which loads the ring the engine is about
  // to attach so the actors there are rolled before any engine rolls them.
  void LoadChunksAround(uint32_t cellOrWorld, int16_t x, int16_t y,
                        int16_t radius);

  // Only for tests
  auto& GetGrids() { return grids; }

  void SetNpcSettings(
    std::unordered_map<std::string, NpcSettingsEntry>&& settings);
  void SetForbiddenRelootTypes(const std::set<std::string>& types);
  void SetEnableConsoleCommandsForAllSetting(bool enable);

public:
  EspmFileList espmFiles;
  std::unordered_map<int32_t, std::set<uint32_t>> actorIdByProfileId;
  std::unordered_map<std::string, std::set<uint32_t>>
    actorIdByPrivateIndexedProperty;
  std::shared_ptr<spdlog::logger> logger;
  std::vector<std::shared_ptr<PartOneListener>> listeners;
  // ADR-035: who hosts a cell, installed by
  // PartOne from the cell host table (wire-rules cells): the player actor's
  // form id, or 0 while nobody does. The per-actor `hosters` map retired
  // with the Host (14) election; an actor no user plays is its cell's host's.
  std::function<uint32_t(uint32_t cell)> cellHostOf;
  // and who simulates an actor standing in a cell: the host, else the
  // actor's follower (ADR-047), else 0; installed by PartOne; HostOf
  // reads this when installed and cellHostOf otherwise
  std::function<uint32_t(uint32_t actor, uint32_t cell)> simulatorOf;
  // and the player actors whose games report a cell loaded (wire-rules cells
  // loaders_of), installed by PartOne
  std::function<std::vector<uint32_t>(uint32_t cell)> cellLoadersOf;
  // physics rung 3: the player actor whose
  // game streams a prop's live row (awake or held), else 0, from the prop
  // table (wire-rules props); installed by PartOne. ForceSubscriptionsUpdate
  // keeps that owner and the prop a pair where the grid would part them, as
  // it keeps an actor's simulator; none installed, the grid alone
  std::function<uint32_t(uint32_t refr)> propLiveOwnerOf;
  // and whether a grab holds a body: its live row's grab, from the prop
  // table (wire-rules props' held); installed by PartOne. The condition
  // GetActorValue(Grabbed) reads it, since the engine sets that mark only in
  // the grabber's game, whose stream the row follows
  std::function<bool(uint32_t refr)> propHeldOf;
  // "The body's rest", physics rung 5a, ADR-071
  // decision 5: a dead actor's row is owned by the death's simulator: a
  // body's word to the prop table (wire-rules props), from MpActor's settle.
  // Died at a death this process records (`simulator` the engine that
  // simulated the actor then, HostedBy(), 0 for none; `nowMs` the settle's
  // clock): the row the simulator's at a new epoch. Rested at the dwell's
  // rest alone, never at the settle window's end (no clock returns a row): a
  // live row the host's again at a new epoch. Ended at the stand-up
  // (ClearBodyRest): the row gone, the epoch up. Returns the epoch after the
  // word, 0 when nothing changed; installed by PartOne (BodyDied, BodyRested,
  // BodyEnded); none installed, a body has no row
  enum class BodyWord
  {
    Died,
    Rested,
    Ended
  };
  std::function<uint32_t(const MpActor& body, BodyWord word,
                         uint32_t simulator, uint64_t nowMs)>
    bodyWord;
  // the door hand-off, and the
  // arrival: whether `sender`'s game may walk a game-file NPC through a
  // teleport door into `destWorldOrCell` at `destPos` (PartOne's move
  // verdict for that sender: the hand-off asks it for the NPC's simulator, the
  // arrival for a game that does not simulate the NPC;
  // MpObjectReference::WalkThroughDoor), installed by PartOne; none
  // installed, a simulator's crossing is allowed
  std::function<bool(const MpActor& sender, MpActor& actor,
                     uint32_t destWorldOrCell, const NiPoint3& destPos)>
    npcDoorVerdict;
  // ADR-060: a player's load door, once the player's
  // record moved: the thralls it commands go through with it
  // (PartOne::TakeThrallsThroughDoor), installed by PartOne; none installed,
  // none go
  std::function<void(MpActor& commander, uint32_t door,
                     uint32_t fromWorldOrCell, const NiPoint3& fromPos,
                     uint32_t destWorldOrCell, const NiPoint3& destPos,
                     const NiPoint3& destRot)>
    commanderDoor;
  // a container's record as one game is sent it
  // (MpObjectReference::InventoryFor): a hold's prisoner-belongings chest
  // shows `viewer`'s own stacks in it named by the player's base, which that
  // game reads as its own player, and every other stack as recorded, the
  // chest's own (PartOne::BelongingsChestView); none for a record every game
  // hears alike. Installed by PartOne; none installed, every game hears the
  // record
  std::function<std::optional<Inventory>(const MpObjectReference& container,
                                         const MpActor& viewer)>
    containerViewFor;
  // the experience a skill's step from `level`
  // costs, from the AVIF table PartOne loads at AttachEspm; installed by
  // PartOne. A server set of a skill's base (the console's SetAV, a script's
  // Actor.SetActorValue) moves the record's progress entry with the base
  // through this (MpActor::SetActorValueBaseByServer); none installed, the
  // base moves alone and a line says so
  std::function<float(uint8_t skillAv, uint8_t level)> skillLevelCost;
  // skill books: a skill book's one level for
  // `actor`'s skill at `skillAv` through PartOne's leveling table and record
  // write (ApplySkillBook); installed by PartOne. True when the record took
  // it (the book is spent for this character); none installed, or leveling
  // off, false and the read stands nowhere. `sendRecord` false holds the
  // record's send for the caller (a world book's read at its open, whose
  // record goes at the open's end, S2)
  std::function<bool(MpActor& actor, uint8_t skillAv, bool sendRecord)>
    applySkillBook;
  // ADR-049 decision 1: the level the next
  // game-file actors loaded roll their template chain and outfit at (the
  // player whose arrival loads them), set by PartOne around the fate pass's
  // chunk loads; none, the old rule's roll (level 0, outfit at 1)
  std::optional<uint16_t> fateLoaderLevel;
  // the rule for the roll's
  // level, the server setting npcRollLevel: "loader", "party-mean" (the
  // default), "party-min", or "fixed" with npcRollLevelFixed the number
  // (PartOne::FateRollLevel)
  std::string npcRollLevel = "party-mean";
  uint16_t npcRollLevelFixed = 0;
  // a game-file actor's fate rolled anew (the respawn), installed by PartOne
  // to send the fate again
  std::function<void(MpActor&)> onActorFate;
  // ADR-049: a placed leveled item's roll made anew (its cell's reset, the
  // owner's Reset), installed by PartOne to send its fate entry to every
  // game
  std::function<void(MpObjectReference&)> onPlacementFate;
  // an actor's death state written (MpActor::SendAndSetDeathState: the
  // death true, the respawn false), installed by PartOne for the cell host
  // table
  std::function<void(MpActor&, bool)> onDeathState;
  // where an actor's respawn stands it, asked ahead of its spawn point
  // (MpActor::SendAndSetDeathState), installed by PartOne: a prisoner whose
  // term stands and who died in its jail's cell is answered with its jail's
  // landing; none keeps the spawn point
  std::function<std::optional<LocationalData>(MpActor&)> respawnPointOf;
  // an actor's death, where it died, before any move the death makes
  // (MpActor::SendAndSetDeathState), installed by PartOne: a prisoner's
  // cell at its death decides its respawn (PartOne::NoteJailDeath)
  std::function<void(MpActor&)> onDying;
  // an actor's grid square changed at a position write, before the grid's
  // own 3x3 loads around it (MpObjectReference::SetPos): PartOne's fate pass
  // runs here for a player, so the ring is rolled at that player's level
  // before any of it is loaded or subscribed
  std::function<void(MpActor&)> onSquareChange;
  // ADR-068 rung 4: a
  // player's actor's new subscription to a reference the loader keeps as a
  // primitive (a trigger with an XPRM box, MpObjectReference::Subscribe),
  // which gets no create word; installed by PartOne, which serves the
  // reference's records there as it serves them behind a create word
  std::function<void(MpObjectReference& primitive, MpActor& listener)>
    onPrimitiveSubscribe;
  // an
  // actor's coming subscription to an actor listener
  // (MpObjectReference::Subscribe, ahead of the listener's place in its sets
  // and of its create word); installed by PartOne, which rolls a game-file
  // actor with no roll yet there, for a player listener, at the level of the
  // game hosting the actor's cell, else of that listener
  // (PartOne::EnsureFated), so no create word carries an unrolled record
  std::function<void(MpActor& actor, MpActor& listener)> onActorSubscribe;
  // ADR-068 rung 4 (amendment B, read 8): a game-file reference just
  // attached (LoadForm, its saved record applied, before its first
  // subscription), installed by PartOne for the quest aliases' created items
  // the reference holds (PartOne::AddCreatedItems)
  std::function<void(MpObjectReference&)> onAttach;
  // ADR-068 rung 4: the object's sequence now (the script calls' one
  // sequence per object, PartOne's ScriptCalls), installed by PartOne, which
  // a game-file world object's Enable or Disable stamps as its recorded ref
  // state whatever the cause (MpObjectReference)
  std::function<uint32_t(uint32_t refrId)> objectSeqOf;
  // ADR-050 decision 3: the roll's level for a server-made
  // NPC placed at a reference (PlaceAtMe), by the same rule as the ring's
  // (PartOne::FateRollLevel with the placer as the loader)
  std::function<uint16_t(MpObjectReference&)> fateRollLevelAt;
  // ADR-048's B: a host's death report for a
  // game-file actor is taken when the server can check its cause
  // (ActionListener::OnActorDeath); false refuses every report (A: the
  // server's number alone kills)
  bool npcDeathReports = true;
  // M4: the server's lock state on doors and
  // containers; false (the default until its T3) leaves every lock to the
  // client's strip as before, the records untouched
  bool locksEnabled = false;
  // M5: perks as the server's transactions;
  // false (the default) drops every pick and lets no perk state leave the
  // server, the console's and the natives' writes included
  bool perksEnabled = false;
  // the permit, M5: the races the
  // race menu offers only to listed profiles, keyed as server-settings.json's
  // restrictedRaces names them ("<shortid>:<plugin>"), each with its profile
  // ids (PartOne::SetRestrictedRacesSettings). Resolved against the load
  // order when judged, since the settings are read before the game files
  // load; the rule is wire-rules appearance::race_allowed, the client's menu
  // hides from CreateActor's restrictedRaces and permittedRaces
  std::map<FormDesc, std::vector<int32_t>> restrictedRaces;
  // the restricted races as form ids in the load order (a race from a
  // plugin the server does not load restricts nothing), and the ones a
  // profile may wear
  std::vector<uint32_t> RestrictedRaceIds() const;
  std::vector<uint32_t> PermittedRaceIds(int32_t profileId) const;
  // ADR-050 decision 2, deaths by the engine:
  // the server's number for a hit on a hosted NPC goes to its host as a
  // cause (DamageCause) and the kill at zero waits for the host's report up
  // to kPendingDeathMs; false restores the absolute values and the kill at
  // once (a bisect switch, server setting npcEngineDeaths)
  bool npcEngineDeaths = true;
  // "The body's rest", ADR-067 decision 4: a
  // corpse is a physics object under the prop rule. After a death this
  // process records, the body's owner (its prop row's, the simulator at the
  // death, through bodyWord; physics rung 5a) moves the record with its
  // ragdoll's samples for bodySettleMs (server setting), or
  // until they hold still for the dwell (MpActor::kBodyRestUnits,
  // kBodyRestDegrees, kBodyRestDwellMs, no sooner than kBodyRestMinMs);
  // the body is then at rest and every later sample is refused until a
  // later claim. The ids whose window runs; PartOne::TickBodies ends the
  // ones past it
  uint32_t bodySettleMs = 15000;
  std::unordered_set<uint32_t> settlingBodies;
  // ADR-096: a melee hit's defender is placed where the hitting game saw it,
  // its recorded positions rewound by that game's round trip and this
  // smoothing (server setting hitInterpolationMs): the client's figures
  // glide to each sample over followMargin times the smoothed sample
  // spacing (skymp5-client movementApply.ts, 1.15 x 0.14 s), the rewind
  // capped at kMaxHitRewindMs
  uint32_t hitInterpolationMs = 160;
  static constexpr uint32_t kMaxHitRewindMs = 1000;
  // the spacing of an actor's position reports (skymp5-client
  // sendInputsService.ts), the span the samples' tolerance is read over
  static constexpr uint32_t kPositionSpacingMs = 130;
  // the sneak attack multiplier for bows, staffs and crossbows, which the
  // game names no setting for: measured against the engine
  // and set here (server setting sneakRangedMult); 0 keeps SkyMP's 1.3
  float sneakRangedMult = 0.f;
  // the actors whose server number reached zero and whose host's report is
  // awaited (MpActor::BeginPendingDeath; PartOne::TickDeaths kills the ones
  // past the window)
  std::unordered_set<uint32_t> pendingDeaths;
  std::unordered_map<uint32_t, std::map<uint32_t, float>>
    activationChildsByActivationParent;
  // the references a world object's script activates through its own object
  // properties (a pillar puzzle lever's success and failure targets), keyed
  // by the object: no XAPR names the object, so neither the engine nor the
  // server fires them with its activation; only the script does, on the game
  // running it, and that game's report of one is a link the server knows
  std::unordered_map<uint32_t, std::set<uint32_t>> scriptActivationLinks;
  std::vector<std::optional<std::chrono::system_clock::time_point>>
    lastMovUpdateByIdx;

  bool isPapyrusHotReloadEnabled = false;

  // The server's game clock now (ADR-021), installed by PartOne;
  // Papyrus's time natives read it.
  std::function<GameTimeNow()> gameTime;

  // Whether two player actors are in a fight with each other (ADR-023's
  // record, installed by PartOne); IsHostileToActor answers from
  // it for an effect between players (ADR-039)
  std::function<bool(uint32_t, uint32_t)> fightBetween;

  bool npcEnabled = false;
  std::unordered_map<std::string, NpcSettingsEntry> npcSettings;
  NpcSettingsEntry defaultSetting;
  bool enableConsoleCommandsForAll = false;
  // ADR-058, the record keeps a prop's
  // rest: a dropped item's copy is a prop the world keeps, so the save's
  // loader takes 0xff item references and MpActor::DropItem neither trims the
  // dropper's queue nor deletes the copy two minutes later (upstream's two
  // clutter policies, which a restart's load shows:
  // "Skipping FF item 2 (type is MISC)"); false (server-settings.json
  // propsPersist) restores both. Set by PartOne::SetPropsPersist.
  bool propsPersist = true;

  ConditionsEvaluatorSettings conditionsEvaluatorSettings;
  ConditionFunctionMap conditionFunctionMap;
  std::vector<GameModeEvent*> currentGameModeEventsStack;

private:
  // `recorded` (ADR-068 rung 4): the reference has a recorded ref
  // state, so the type filter (a REFR of a base the server does not load)
  // and the two disabled filters yield to it
  bool AttachEspmRecord(const espm::CombineBrowser& br,
                        const espm::RecordHeader* record,
                        const espm::IdMapping& mapping,
                        std::stringstream* optionalOutTrace = nullptr,
                        bool sighted = false, bool recorded = false);

  bool LoadForm(uint32_t formId, std::stringstream* optionalOutTrace = nullptr,
                bool sighted = false, bool recorded = false);
  void TickSaveStorage(const std::chrono::system_clock::time_point& now);
  void TickTimers(const std::chrono::system_clock::time_point& now);
  void TickEffects(const std::chrono::system_clock::time_point& now);
  [[nodiscard]] bool NpcSourceFilesOverriden() const noexcept;
  [[nodiscard]] bool IsNpcAllowed(uint32_t refrId) const noexcept;
  [[nodiscard]] uint32_t GetFileIdx(uint32_t formId) const noexcept;
  [[nodiscard]] bool IsRelootForbidden(std::string type) const noexcept;

private:
  void LoadChunkIfNeeded(uint32_t cellOrWorld, int16_t x, int16_t y);

  struct GridInfo
  {
    std::shared_ptr<GridImpl<MpObjectReference*>> grid =
      std::make_shared<GridImpl<MpObjectReference*>>();
    std::map<int16_t, std::map<int16_t, bool>> loadedChunks;
  };

  std::unordered_map<uint32_t, std::shared_ptr<MpForm>> forms;
  std::unordered_map<std::string, size_t> loadOrderMap;
  std::unordered_map<uint32_t, GridInfo> grids;
  std::unique_ptr<MakeID> formIdxManager;
  std::vector<MpObjectReference*> refrByIdxUnreliable;
  espm::Loader* espm = nullptr;
  FormCallbacksFactory formCallbacksFactory;
  std::unique_ptr<espm::CompressedFieldsCache> espmCache;

  struct Impl;
  std::shared_ptr<Impl> pImpl;
  Viet::Timer timerEffects, timerRegular;
  std::chrono::steady_clock::time_point worldStartTime;
};
