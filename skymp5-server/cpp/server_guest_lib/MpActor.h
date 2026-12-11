#pragma once
#include "ActorValueRecord.h"
#include "AnimationData.h"
#include "Appearance.h"
#include "ChangeFormApplyMessage.h"
#include "ChangeFormRecord.h"
#include "CrimeRecord.h"
#include "Equipment.h"
#include "Favorite.h"
#include "GetBaseActorValues.h"
#include "IngredientEffects.h"
#include "MapMarker.h"
#include "MpObjectReference.h"
#include "PlayerGlobal.h"
#include "ShoutRecord.h"
#include "UpdateActionMessage.h"
#include "libespm/espm.h"
#include <array>
#include <chrono>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <set>

#include "DeathStateContainerMessage.h"

class WorldState;
struct ActorValues;
class RespawnEvent;
class ActiveMagicEffectsMap;

class MpActor : public MpObjectReference
{
public:
  friend class RespawnEvent;

  static const char* Type() { return "Actor"; }
  const char* GetFormType() const override { return "Actor"; }

  MpActor(const LocationalData& locationalData_,
          const FormCallbacks& calbacks_, uint32_t optBaseId = 0);

  const bool& IsRaceMenuOpen() const;
  const bool& IsDead() const;
  const bool& IsRespawning() const;
  // a placement
  // that starts dead in the game files, loaded as the server's corpse: dead
  // on the record with no death event, no death item and no respawn (the
  // engine's own rule for it), its loot the corpse path's one roll
  void MarkPlacedDead();
  bool IsPlacedDead() const;

  bool IsSpellLearned(uint32_t spellId) const; // including from base
  bool IsSpellLearnedFromBase(uint32_t spellId) const;
  // the record's own spell set as global ids: the base's SPLO list, the
  // template the chain names for spells (NPC_'s UseSpelllist) and the list of
  // the race it wears (its appearance's, else its base's). The abilities a
  // creature bears from its birth (its cloak) are among them, which no cast
  // event ever names
  std::vector<uint32_t> KnownBaseSpells() const;
  std::vector<uint32_t> GetSpellList() const;

  std::unique_ptr<const Appearance> GetAppearance() const;
  const std::string& GetAppearanceAsJson();
  std::string GetLastAnimEventAsJson() const;
  const Equipment& GetEquipment() const;
  std::array<std::optional<Inventory::Entry>, 2> GetEquippedWeapon() const;
  // the hand an equipment entry fills. A host reports a two-handed weapon it
  // holds as one entry worn and wornLeft at once (its engine reads it in
  // both hands), or wornLeft alone, which Inventory::Entry::GetWorn reads as
  // Left; a weapon whose record's ETYP is the BothHands slot
  // (IsBothHandsWeapon) fills the right hand (and the left with it) and
  // reads Right here. Every other entry reads as GetWorn reads it: a shield,
  // a torch, a left-hand one-hander keep Left
  static Inventory::Worn WornHand(WorldState& worldState,
                                  const Inventory::Entry& entry);
  static bool IsBothHandsWeapon(WorldState& worldState, uint32_t baseId);
  std::array<std::optional<Inventory::Entry>, 2> GetEquippedScroll() const;
  std::array<std::optional<Inventory::Entry>, 2> GetEquippedLight() const;
  std::array<std::optional<Inventory::Entry>, 2> GetEquippedShield() const;
  uint32_t GetRaceId() const;
  bool IsWeaponDrawn() const;
  espm::ObjectBounds GetBounds() const;
  const std::vector<FormDesc>& GetTemplateChain() const;
  // ADR-049: the level the server's roll of
  // this actor used (none for a record rolled before the rule), and the
  // NPC_ an engine's leveled roll is pinned to: the chain's first leveled
  // pick, else the placed base
  std::optional<uint16_t> GetFateLevel() const;
  uint32_t GetFateBaseId() const;
  // An actor this process rolled without a fate (loaded by the grid's own
  // 3x3 before any fate pass reached it) is rolled anew at `level`, chain
  // and outfit, and stamped; one loaded from a save keeps its roll (ADR-049
  // decision 1: a record rolled before the rule keeps it), as does a dead
  // one and one already fated. Returns whether it rolled.
  bool RollFateIfUnrolled(uint16_t level);
  // the roll's preconditions: a living
  // game-file or placed actor this process has not fated and did not load from
  // a save; Init leaves such an actor's base unrolled for the fate pass
  bool CanRollFate() const;
  bool IsCreatedAsPlayer() const;
  const ActorValues& GetActorValues() const;
  const ActiveMagicEffectsMap& GetActiveMagicEffects() const;
  int32_t GetProfileId() const;

  float GetHealthRespawnPercentage() const;
  float GetMagickaRespawnPercentage() const;
  float GetStaminaRespawnPercentage() const;

  // a percentage the server RAISED holds
  // against the client's reports until one reaches it (the client's next
  // report may predate the server's message and read as a fall); false
  // from TakeReportedPercentage means the report is stale and dropped
  bool TakeReportedPercentage(espm::ActorValue av, float reported);

  void SetRaceMenuOpen(bool isOpen);
  void SetAppearance(const Appearance* newAppearance);
  void SetEquipment(const Equipment& newEquipment);
  // the loot strip: the record's
  // worn set never names more of an item than its inventory holds. A take
  // from a body (TakeItemEvent) removed the inventory's row and left the
  // equipment's worn entry, so the fate's worn list (PartOne's FateOf) kept
  // naming the taken item and every seat's reconcile added it back. Called
  // after `baseId` left this actor's inventory: its worn entries shrink to
  // what the inventory still holds, an unworn copy leaving first. The
  // equipment's numChanges stays: a copy's view re-applies a changed one whole
  // (sync/equipment.ts applyEquipment: removeAllItems, then the worn alone),
  // which on a body would empty its loot
  void DropWornBeyondInventory(uint32_t baseId);
  // every worn entry beyond what the inventory holds
  // dropped, DropWornBeyondInventory for each worn base: a record saved with
  // a worn piece its inventory lacks (a body loaded so at the
  // server's start) is brought inside it at its load (ApplyChangeForm)
  void DropWornNotHeld();
  // the
  // server's own removal from this NPC's record (the console's RemoveItem,
  // a Papyrus RemoveItem or RemoveAllItems on the server's VM), already
  // made, told to every game through the channels that carry the record
  // there. The fate again, to every game, the host's included, as a
  // respawn sends it (ADR-046 decision 1: the record's worn list on every
  // engine's actor), so each game's fate table matches the record and its
  // late path brings the copy's rows and worn set to it (skymp5-client
  // actorFateService, FateApi's reconcile); and, for a body no one holds
  // open, the shut's own "inventory" property to its listeners with a user,
  // so no seat's view keeps a list from before the removal; a body a seat
  // holds open gets neither until its shut (SendFateHeldForShut, ADR-067
  // decision 6). Each base the record no longer holds is remembered as the
  // server's removal until the record holds it again (RemovedByServer),
  // except on a server-made NPC (an id at or above 0xff000000), whose seats
  // run no late path on a copy they hold. A take is its taker's engine's
  // and never comes here. Nothing for a player's actor, nothing removed, or
  // a record whose base container is not laid in
  void TellRemovalByServer(const std::vector<Inventory::Entry>& removed,
                           const char* why);
  // the body's shut (MpObjectReference::SetOpen) sends
  // the fate the server's removal held while a seat had it open, to every
  // game, the host's included; nothing when no fate is held
  void SendFateHeldForShut();
  // whether the server's own removal took `baseId` from
  // this NPC's record and nothing has given the record one since; a hosted
  // report wearing it was read before its engine ran the fate
  bool RemovedByServer(uint32_t baseId) const;
  // the record holds each of `added` again (MpObjectReference's adders and
  // SetInventory, MpActor::ApplyChangeForm)
  void ForgetRemovedByServer(const std::vector<Inventory::Entry>& added);

  void SetHealthRespawnPercentage(float percentage);
  void SetMagickaRespawnPercentage(float percentage);
  void SetStaminaRespawnPercentage(float percentage);

  void AddToFaction(Faction faction, bool lazyLoad = true);
  bool IsInFaction(FormDesc factionForm, bool lazyLoad = true);
  std::vector<Faction> GetFactions(int minFactionID, int maxFactionID,
                                   bool lazyLoad = true);
  void RemoveFromFaction(FormDesc factionForm, bool lazyLoad = true);
  // ADR-068 rung 4 (the standing, W3): the NPC's factions and ranks
  // (the base's SNAM rows loaded at the first read), a faction's rank set
  // (added when the record lacks it), every faction dropped, the crime
  // faction the record keeps (none: the base's; the empty desc: removed),
  // the relationship ranks toward other actors; and the base's own rows, for
  // the serve's difference
  std::vector<Faction> GetFactionRanks();
  void SetFactionRank(const FormDesc& factionForm, int8_t rank);
  // ADR-063: the merchant containers this actor's factions name (FACT
  // VENC, global ids, each once): the factions its record holds once a
  // standing row wrote them, else its base's through its template chain (as
  // LoadFactions reads them, read once and kept); none for a player's actor
  // or without game files. Reads only: nothing is loaded into the record
  std::vector<uint32_t> GetMerchantContainers() const;
  void RemoveFromAllFactions();
  std::optional<FormDesc> GetCrimeFactionRecord() const;
  void SetCrimeFactionRecord(const FormDesc& faction);
  std::vector<MpChangeFormREFR::Relationship> GetRelationships() const;
  void SetRelationshipRank(const FormDesc& other, int8_t rank);
  // ADR-062's SetAV row as amended: the AI variables the NPC's
  // simulator's scripts set (Variable01 to Variable10 by index), recorded so
  // they reach every copy and the next game that simulates it
  std::vector<MpChangeFormREFR::AiVariable> GetAiVariables() const;
  void SetAiVariable(uint8_t index, float value);
  std::vector<Faction> BaseFactions();
  // the standing's appliers a late seat runs to stand where the record does
  // (the serve behind the create word): SetFactionRank for each recorded
  // rank the base's rows lack, RemoveFromFaction for each base faction the
  // record dropped, SetCrimeFaction for a recorded crime faction (form 0 for
  // its removal), SetRelationshipRank for each recorded relationship; none
  // for an NPC whose factions the server never loaded and whose standing no
  // script moved
  struct StandingApplier
  {
    const char* function = "";
    FormDesc form;
    std::optional<int32_t> rank;
  };
  std::vector<StandingApplier> StandingAppliers();

  void VisitProperties(CreateActorMessage& message,
                       VisitPropertiesMode mode) override;
  void Disable() override;
  // a dead actor
  // enabled again resumes its return (the fated clock from the enable when
  // it died out of the world, from its death otherwise)
  void Enable() override;

  void SendToUser(const IMessageBase& message, bool reliable);
  void SendToUserDeferred(const IMessageBase& message, bool reliable,
                          int deferredChannelId,
                          bool overwritePreviousChannelMessages);

  Networking::UserId GetUserId() const;

  // Returns the actor to send messages to: the host of this actor's cell
  // while no user plays it.
  // If this actor is offline and has a hoster, returns the hoster.
  // Otherwise returns this actor.
  MpActor& GetActorToSendTo();

  [[nodiscard]] bool OnEquip(uint32_t baseId);
  // the poison `poisonId` put on the weapon
  // worn in the player's right hand (the game's box, reported as the
  // poison's OnEquip): one poison spent and one copy of that weapon marked
  // with it and the server's dose count; false, nothing changed, without
  // the poison, without such a weapon (bare hands and staves take none, as
  // the game refuses them), or with that weapon already poisoned
  bool ApplyPoison(uint32_t poisonId);
  // ApplyPoison's work for one copy of a poison stack `spent` (a game-file
  // poison's plain row, or a brewed poison's row, whose definition marks the
  // weapon as createdPoison): the copy taken and one copy of the right hand's
  // weapon marked, by ApplyPoison's rules
  bool PoisonRightHandWeapon(const Inventory::Entry& spent);
  // The poison a copy of `weaponId` carries, one dose spent (the mark
  // cleared at none); nullopt when no copy carries one. With `created`
  // given, a copy marked with a brewed poison counts too: its definition is
  // written there and 0 returned
  std::optional<uint32_t> SpendPoisonDose(
    uint32_t weaponId, std::optional<CreatedForm>* created = nullptr);
  // A brewed potion drunk or a brewed poison put on the right hand's weapon
  // (OnEquip with its definition; `templateId` the game-file template its
  // stack names): one copy of the record's stack of that definition taken, a
  // potion's effects run from the stack's own definition through the effect
  // rule (never the template's record), a poison marking the weapon
  // (PoisonRightHandWeapon). False, nothing changed, without such a stack or
  // a weapon that takes the poison
  bool OnEquipCreated(uint32_t templateId, const CreatedForm& form);
  // A created form's effects as the effect rule takes a record's
  static std::vector<espm::Effects::Effect> EffectsOfCreated(
    const CreatedForm& form);

  // TODO: consider removing the entire DestroyEventSink feature because it's
  // only used in unit tests
  class DestroyEventSink
  {
  public:
    virtual ~DestroyEventSink() = default;
    virtual void BeforeDestroy(MpActor& actor) = 0;
  };

  void AddEventSink(std::shared_ptr<DestroyEventSink> sink);
  void RemoveEventSink(std::shared_ptr<DestroyEventSink> sink);

  class DisableEventSink
  {
  public:
    virtual ~DisableEventSink() = default;
    virtual void BeforeDisable(MpActor& actor) = 0;
  };

  void AddEventSink(std::shared_ptr<DisableEventSink> sink);
  void RemoveEventSink(std::shared_ptr<DisableEventSink> sink);

  MpChangeForm GetChangeForm() const override;
  void ApplyChangeForm(const MpChangeForm& changeForm) override;

  uint32_t NextSnippetIndex(
    std::optional<Viet::Promise<VarValue>> promise = std::nullopt);

  void ResolveSnippet(uint32_t snippetIdx, VarValue v);
  void SetPercentages(const ActorValues& actorValues,
                      MpActor* aggressor = nullptr);
  void SetPercentage(espm::ActorValue av, float percentage);
  void NetSendChangeValues(
    const ActorValues& actorValues,
    const std::optional<std::vector<espm::ActorValue>>& avFilter);
  void NetSetPercentages(
    const ActorValues& actorValues, MpActor* aggressor,
    const std::optional<std::vector<espm::ActorValue>>& avFilter);

  std::chrono::steady_clock::time_point GetLastAttributesPercentagesUpdate();
  std::chrono::steady_clock::time_point GetLastHitTime(
    std::optional<uint32_t> targetId) const;
  // The last hit this actor took, as the server saw it (an epoch time point
  // when none): with the hits it dealt, the rest rule's sign of a fight.
  std::chrono::steady_clock::time_point GetLastHitTakenTime() const;
  void SetLastHitTakenTime(std::chrono::steady_clock::time_point timePoint);
  // the last bed this player activated and when
  // (a bed id of 0 when none since its last rest), and the Rested bonus's
  // grant, which its timed removal checks
  void SetLastBed(uint32_t bedId,
                  std::chrono::steady_clock::time_point timePoint);
  std::pair<uint32_t, std::chrono::steady_clock::time_point> GetLastBed()
    const;
  // the world
  // book whose Book Menu the server opened in this player's game (0 when
  // none), so its next activation of that book is the menu's Take
  // (MpObjectReference::ProcessActivateNormal); ended at the take, at the
  // menu's closing activation, at a take physics' pickup rule refuses and at
  // its activation of anything else that reaches ProcessActivateNormal
  // (EndOpenBook), and forgotten at its disconnect. Setting it forgets any
  // held record (ReadBookAtOpen)
  void SetOpenBook(uint32_t refrId);
  uint32_t GetOpenBook() const;
  // the open book's read at the server's open,
  // where this player's engine reads it at its Book Menu's open
  // (TESObjectBOOK::Read at BookMenu::OpenBookMenu's end, assumed): the
  // inventory read's branch
  // (ReadBookEvent), the skill's raise R0 and once a book a character
  // (readBooks), decided by the base's DATA, with the record's send held for
  // the open's end, since that engine raises the skill itself after the open
  // reply and a record sent first would be raised again on top
  void ReadBookAtOpen(uint32_t baseId);
  // the open's end on its game's word (the four ends SetOpenBook names):
  // forgets the open, and a skill book's held record goes to its game, whose
  // engine has read the book by then (the menu's open comes before the close
  // or the Take its game reports)
  void EndOpenBook();
  uint64_t NextRestedGrant();
  uint64_t GetRestedGrant() const;
  // the map markers this player discovered
  // or its own quests revealed are its change form's
  // (MpObjectReference::GetMapMarkers). The pending flag is set at login and
  // taken by the first movement after it, when the client's world is up to
  // show them.
  void SetMapMarkersPending(bool pending);
  bool TakeMapMarkersPending();
  // whether the player logged in and has not moved yet (its first movement
  // takes the flag, ActionListener::OnUpdateMovement)
  bool IsMapMarkersPending() const;
  // the ingredient effects this player
  // learned, kept in its change form (recording only adds bits, and returns
  // whether anything changed), and the last ingredient it ate and when (0
  // when none), which a report must follow
  std::vector<IngredientEffects> GetIngredientEffects() const;
  bool RecordIngredientEffects(const FormDesc& ingredient, uint8_t mask);
  // The game-file enchantments this player learned by disenchanting, kept
  // in its change form; recording only adds, and returns whether anything
  // changed
  std::vector<FormDesc> GetKnownEnchantments() const;
  bool RecordKnownEnchantment(const FormDesc& enchantment);

  // what the player knows of shouts, the
  // server's record (R0)
  enum class ShoutEntry
  {
    Shout,
    WordKnown,
    WordUnlocked
  };
  ShoutRecord GetShoutRecord() const;

  // the player's bounty per hold and its jail term, the server's record (R0,
  // CrimeRecord.h)
  CrimeRecord GetCrimeRecord() const;
  // One hold's bounty as the player's own game holds it; false when the
  // record held it already
  bool SetCrimeGold(const FormDesc& faction, uint32_t violent,
                    uint32_t nonViolent);
  // Starts or ends the player's jail term
  void SetJailTerm(std::optional<JailTerm> term);
  // A faction's relation to the players' faction is each player's own
  // (wire-rules player_relations): the writes its record keeps, in their
  // order, each with the shared clock's day it was made at
  std::vector<MpChangeFormREFR::PlayerRelation> GetPlayerRelations() const;
  void SetPlayerRelations(
    std::vector<MpChangeFormREFR::PlayerRelation> relations);
  // Adds to the player's own stacks in its term's hold's prisoner-belongings
  // chest what its game's strip put there; false without a term
  bool AddJailBelonging(const Inventory::Entry& entry);
  // Takes off the player's own stacks in the hold's prisoner-belongings
  // chest what was taken from that chest, from its stacks equal to the entry
  // but the count, with or without a term; how many came off
  uint32_t TakeJailBelonging(const FormDesc& faction,
                             const Inventory::Entry& entry);
  // The player's own stacks in the hold's chest gone from its record, as a
  // served release's give-back leaves them
  void DropJailBelongings(const FormDesc& faction);

  // The moments of an arrest the player's own game reported
  // (PartOne::OnArrest): until the window closes, the puts its game reports
  // into the faction's two chests are its engine's strip
  // (PartOne::OnArrestStripPut), its own, never refused back into its game.
  // Not kept in the record: a relaunch mid-arrest has no strip left to
  // report
  struct ArrestWindow
  {
    uint32_t evidenceChest = 0;   // the faction's stolen-goods chest (STOL)
    uint32_t belongingsChest = 0; // its prisoner-belongings chest (PLCN)
    std::vector<uint32_t> outfit; // the items of its jail outfit (JOUT)
    // the interior cell its jail marker's teleport lands in, which the
    // prisoner's engine resets at the arrest (0 for an exterior landing)
    uint32_t jailCell = 0;
    std::chrono::steady_clock::time_point until{};
  };
  void OpenArrestWindow(ArrestWindow window);
  // the window while it is open, else none
  const ArrestWindow* GetArrestWindow() const;
  // whether the open window names this container as one of the faction's
  // two chests
  bool ArrestStripTakes(uint32_t containerId) const;
  // Adds the form to the record's list; false when it was there already
  bool RecordShoutEntry(ShoutEntry kind, const FormDesc& form);
  // ADR-068 rung 5 (a player's own RemoveShout): takes the form off
  // the record's list; false when it was not there
  bool ForgetShoutEntry(ShoutEntry kind, const FormDesc& form);
  // Whether the record's list holds the form (a form id in the server's
  // load order)
  bool HasShoutEntry(ShoutEntry kind, uint32_t formId) const;
  std::pair<uint32_t, std::chrono::steady_clock::time_point> GetLastEaten()
    const;
  // the player's favorites, kept in its change
  // form; a kept report replaces them (returns whether anything changed)
  std::vector<Favorite> GetFavorites() const;
  bool SetFavorites(std::vector<Favorite> favorites);

  // the globals the player's game wrote
  // for its player, as its change form keeps them; false when unchanged
  std::vector<PlayerGlobal> GetPlayerGlobals() const;
  bool SetPlayerGlobals(std::vector<PlayerGlobal> globals);
  // the player's RaceMenu look, its preset
  // JSON, kept in its change form; empty when none (returns whether anything
  // changed)
  std::string GetRaceMenuPreset() const;
  bool SetRaceMenuPreset(std::string preset);
  // the player's actor values and
  // progress, kept in its change form (returns whether anything changed);
  // the values the server set that its client has not reported yet; and
  // whether the record a login sent waits for a report that shows it applied
  std::optional<ActorValueRecord> GetActorValueRecord() const;
  bool SetActorValueRecord(ActorValueRecord record);
  const std::vector<std::pair<uint8_t, float>>& GetHeldActorValues() const;
  void SetHeldActorValues(std::vector<std::pair<uint8_t, float>> held);
  bool IsActorValuesLoginPending() const;
  void SetActorValuesLoginPending(bool pending);
  // A base the server sets (R0: a Papyrus native, the gamemode): recorded,
  // held until the player's report carries it, and sent to the player.
  // Before the player's first report there is no record to send: the value
  // waits in the hold and enters the record with that report, which is then
  // sent back. False when wire-rules refuses the value (actor_values_set_ok).
  bool SetActorValueBaseByServer(uint8_t av, float value);
  // The base the server knows for an actor value: the record's, else a value
  // it set and holds; none before either
  std::optional<float> GetRecordedActorValueBase(uint8_t av) const;
  // The record to the player, as after a login but without waiting for a
  // report to show it applied
  void SendActorValueRecord();
  // M5: the perks the record holds (sorted), the
  // server's writes to it (the console's and the natives', R0, no rule) and
  // the whole set with the points left to the player (PerkState)
  bool HasPerk(uint32_t perk) const;
  // asPick: the perk is a player's pick the rule accepted, so it spends a
  // point (the picks counter); the console's, a quest's or a gamemode's add
  // spends nothing
  bool AddPerkByServer(uint32_t perk, bool asPick = false);
  bool RemovePerkByServer(uint32_t perk);
  uint16_t PerkPoints() const;
  void SendPerkState();
  // This player's perks (while perks are on) and actor values to the game of
  // `listener`, which shows its figure, named by this actor, so the figure
  // there holds them (ADR-094): at the figure's sight (PartOne's subscribe)
  // and when the record's perks or bases change (SetActorValueRecord)
  void SendFigureStateTo(MpActor& listener, bool perks = true,
                         bool values = true);
  // This player's recorded own globals to the game of `listener`, which
  // shows its figure, named by this actor (PlayerGlobals' `actor`), so a
  // script that game runs for this player reads this player's values: at the
  // figure's sight (PartOne's subscribe) and when the record changes
  // (SetPlayerGlobals). A player with none recorded is named with no value:
  // its values are the game files'. An actor that is no player sends nothing
  void SendFigureGlobalsTo(MpActor& listener);
  // The server takes a RaceMenu look only from a race menu it opened, the
  // rule SkyMP keeps for an appearance (ActionListener::OnUpdateAppearance):
  // one look per opening, whether it comes before or after the appearance
  // that closes the menu, and one per login while the record keeps the menu
  // open. Answers whether one is due and takes it.
  bool TakeRaceMenuLookDue();
  size_t CountRecentHits(std::chrono::duration<float> timeWindow) const;

  void SetLastAttributesPercentagesUpdate(
    std::chrono::steady_clock::time_point timePoint =
      std::chrono::steady_clock::now());
  void SetLastHitTime(uint32_t targetId,
                      std::chrono::steady_clock::time_point timePoint);

  std::chrono::duration<float> GetDurationOfAttributesPercentagesUpdate(
    std::chrono::steady_clock::time_point now);

  void Kill(MpActor* killer = nullptr, bool shouldTeleport = false);
  // the killer the server credited at this actor's last death (nothing
  // before any death; 0 for a death with none), the read of H-52b's credit
  std::optional<uint32_t> LastKillerId() const;
  // ADR-050 decision 2, deaths by the engine:
  // the game hosting this NPC (nullptr for a player's actor, an unhosted
  // actor or a player's own)
  MpActor* HostedBy();
  // a kill the server decided for a hosted NPC: the cause (health 0,
  // killMove) to the host and the kill deferred to its report, else Kill
  void KillOrDefer(MpActor* killer, bool killMove);
  // the server's number reached zero: the host's death report is awaited
  // for kPendingDeathMs, then the kill is the server's word (TickDeaths)
  void BeginPendingDeath(MpActor* aggressor);
  bool HasPendingDeath() const;
  void SendValuesToOtherListeners(const ActorValues& values,
                                  const std::vector<espm::ActorValue>& touched,
                                  MpActor* host);
  uint64_t PendingDeathSinceMs() const;
  // tests backdate the pending start, as they backdate the death with
  // RecordDeathAt
  void RecordPendingDeathAt(uint64_t sinceMs);
  uint32_t PendingDeathAggressor() const;
  static constexpr uint64_t kPendingDeathMs = 3000;
  void Respawn(bool shouldTeleport = true);
  void RespawnWithDelay(bool shouldTeleport = true);
  // the deaths: every actor that is not a
  // player's, a game-file actor (an id under 0xff000000) or a server-made
  // actor with an NPC base, keeps to one clock, its cell's host's engine's
  // (ADR-095 decision 1): its body lies until its cell's reset, which the
  // host reports as its owner's ObjectReference.Reset on it, and then stands
  // at its placement (a server-made actor at its spawn point) rolled anew
  // (RespawnFated); a unique base stays dead, the engine's rule
  bool IsFateRespawned() const;
  // a summon never respawns and
  // never outlives the server that placed it; its end is its effect's own
  // (the caster's engine reporting the dispel), the server's backstop
  // behind it, and the load sweep takes its record (its placement's self a
  // runtime form)
  bool IsSummon() const;
  void SetSummon();
  // the death's game day stamped on the record (fateDiedAt), kept until the
  // body stands again; nothing is scheduled by it
  void StampFateDeath();
  void RespawnFated();
  // the engine's rule for a game-file base: essential never dies, protected
  // dies to a player's own hand alone; a player's or a runtime actor may
  bool MayDie(MpActor* aggressor);
  // ADR-048's B, the host's checked death
  // report: what the server saw of this actor lately, the evidence a
  // report is checked against. The hits it took, by aggressor, from the
  // hit reports the server numbered (OnWeaponHit, OnSpellHit); its heights
  // from its host's movement samples, the last kHeightWindow of them
  void NoteHitBy(uint32_t aggressorId,
                 std::chrono::steady_clock::time_point now);
  // how long since `aggressorId` last hit this actor (any aggressor when
  // 0); nothing when the server saw no such hit
  std::optional<std::chrono::milliseconds> HitByAgo(
    uint32_t aggressorId, std::chrono::steady_clock::time_point now) const;
  // the aggressor of the latest hit the server numbered within `window`;
  // nothing when none (a death report naming
  // no killer after a lethal single blow takes its killer from the server's
  // own number)
  std::optional<uint32_t> LastHitBy(std::chrono::steady_clock::time_point now,
                                    std::chrono::milliseconds window) const;
  void RecordHeight(float z, std::chrono::steady_clock::time_point now);
  // ADR-096: the positions the server recorded for this actor (its own
  // game's reports for a player, its host's for an NPC), the last
  // kPositionsKept with when each came (about 2 s at the reports' 130 ms),
  // for the melee hit rule
  static constexpr size_t kPositionsKept = 16;
  void NotePosition(const NiPoint3& pos,
                    std::chrono::steady_clock::time_point now);
  // where the actor stood at `at` by its recorded positions: the two around
  // it interpolated, the oldest before them and the newest after; its
  // current position with none recorded. Two records farther apart than
  // `topSpeed` (units a second) covers over their gap and one report spacing
  // more (kJumpSlack, the arrival's jitter) straddle a jump (a load door, a
  // teleport, a lag spike): the record at or before `at` stands, never a
  // place between them
  NiPoint3 PositionAt(std::chrono::steady_clock::time_point at,
                      float topSpeed) const;
  static constexpr std::chrono::milliseconds kJumpSlack{ 130 };
  // how far it moved between `from` and `to` by those positions, never more
  // than `topSpeed` covers in that time
  float TravelBetween(std::chrono::steady_clock::time_point from,
                      std::chrono::steady_clock::time_point to,
                      float topSpeed) const;
  // how far it may have moved since its newest record, at the speed its two
  // newest records give (never past `topSpeed`), over that record's age up
  // to `span`; 0 with fewer than two
  float TravelSinceRecord(std::chrono::steady_clock::time_point now,
                          std::chrono::milliseconds span,
                          float topSpeed) const;
  // when the newest of those positions came; nothing before the first
  std::optional<std::chrono::steady_clock::time_point> LastPositionAt() const;
  // the highest sample within the window minus `z`; nothing without samples
  std::optional<float> DropTo(float z,
                              std::chrono::steady_clock::time_point now) const;
  static constexpr std::chrono::seconds kHeightWindow{ 4 };
  // when this actor
  // last died on the server's clock, the grace a host's live sample of a
  // dead record is read against (ActionListener::OnHostedActorState); every
  // death passes SendAndSetDeathState, which records it; tests backdate it
  void RecordDeathAt(std::chrono::steady_clock::time_point at);
  std::optional<std::chrono::milliseconds> DiedAgo(
    std::chrono::steady_clock::time_point now) const;
  // a placed corpse's reanimation: when the server last accepted a
  // reanimate hit on this body (ActionListener::OnHit, ahead of
  // ClaimReanimated). A placement that starts dead has no death to
  // grace and no engine stand-up of its own to record, so its host's live
  // sample stands it on the record only within kReanimateWindowMs of an
  // accepted reanimate: the cast's rule, not the sample's
  // (ActionListener::OnHostedActorState). The spell and its caster are kept
  // beside the time (0 for none): the stand-up applies the spell's effects,
  // which the hit could not (a dead target takes none), so the thrall's
  // state is the record's and every game shows it (the look, ADR-060)
  void NoteReanimateAccepted(std::chrono::steady_clock::time_point at,
                             uint32_t spell = 0, uint32_t caster = 0);
  std::optional<std::chrono::milliseconds> ReanimateAcceptedAgo(
    std::chrono::steady_clock::time_point now) const;
  uint32_t ReanimateAcceptedSpell() const;
  uint32_t ReanimateAcceptedCaster() const;
  // the arrival through a door, MpObjectReference::WalkThroughDoor: the game
  // the server last asked to
  // walk this actor through a load door while no game simulated it, where
  // the record stood then and when. A second arrival of the actor, from any
  // game, is refused while the record stands there still, for at most
  // MpObjectReference::kDoorArrivalHoldMs: the roster's sighting in the
  // destination is what moves the record, and a late duplicate would put
  // the walker back at the landing
  struct DoorArrival
  {
    uint32_t sender = 0;
    uint32_t worldOrCell = 0;
    NiPoint3 pos;
    std::chrono::steady_clock::time_point at{};
  };
  void NoteDoorArrival(const DoorArrival& arrival);
  std::optional<DoorArrival> GetDoorArrival() const;
  // the host's round trip, the cast's flight on its engine and the sampler's
  // cadence, with room; a bound of the server's policy, not an engine number
  static constexpr uint64_t kReanimateWindowMs = 10'000;
  // whether this
  // body's host has sampled it dead (at or under one point) in this server
  // process. A death before this process has no stamp, and the host's engine
  // loads the corpse alive for a frame before the kill word lands, so its
  // first live sample is a race, not a resurrection; a live sample stands
  // such a body only after a dead one from its host (the engine's own
  // respawn or reanimation) or within a reanimate's window
  // the host's dead-sample stamp names its WITNESS (the host's form id and
  // its login generation) and its time: a live sample stands a dead body only
  // when the same game, in the same login, sampled the body dead no more than
  // kPendingDeathMs before the recorded death (or at any time for a body dead
  // since before this process), or an accepted reanimate is in its window
  // (a fresh process's first sample stood Hilde up)
  void NoteHostSampledDead(uint32_t hostId, uint32_t hostLogin,
                           std::chrono::steady_clock::time_point at);
  // nothing when the stamp counts for this witness now; else why not (the
  // lab reads the reason in the guard's line)
  std::optional<std::string> DeadStampGap(
    uint32_t hostId, uint32_t hostLogin,
    std::chrono::steady_clock::time_point now) const;
  void ClearHostSampledDead();
  // a player's login generation, a process-wide serial set at every
  // SetUserActor: the witness's second half (a relaunch, a reconnect or a
  // recreated actor is a new generation)
  void SetLoginGeneration(uint32_t serial);
  uint32_t LoginGeneration() const;
  // when this
  // body last stood again by its host's engine on the server's word
  // (ActionListener::OnHostedActorState's resurrection branch). A reanimated
  // body dies again when its spell ends, a death the engine alone plays, so
  // the host's report of it names no hit, drop or activation; the server
  // takes that report as the reanimation's end within kReanimatedEndMs of
  // the stand-up (Reanimate Corpse and its kin last 60 s; Dead Thrall's end
  // is a hit's) when a reanimate was accepted on the body
  void NoteHostStoodUp(std::chrono::steady_clock::time_point at);
  std::optional<std::chrono::milliseconds> HostStoodUpAgo(
    std::chrono::steady_clock::time_point now) const;
  static constexpr uint64_t kReanimatedEndMs = 90'000;
  // "The body's rest", ADR-067 decision 4, physics rung 5a, ADR-071 decision
  // 5: a corpse is a physics object, a
  // row of the prop table (wire-rules props) from its death to its stand-up,
  // told through WorldState::bodyWord. The death writes the row: the
  // simulator's at the death (HostedBy(): the cell's host, a follow's player
  // or a dialogue's claimant), or nobody's when none simulates it, no user
  // plays it (a departed host in its grace) or its game has the cell
  // unloaded, so the cell's host's by default. For
  // WorldState::bodySettleMs from the recorded death the row's owner
  // (PartOne::PropOwnerOf) moves the record with its ragdoll's samples (R2:
  // recorded, not judged, inside the movement bounds), and every other
  // seat's are refused (E_PROP_NOT_OWNER); a departure or an unload of the
  // owner returns the row to the host with its word, as any prop's. The body
  // is AT REST when its accepted samples have stayed within
  // kBodyRestUnits and kBodyRestDegrees of one sample (the dwell's anchor,
  // the last one past those bounds) for kBodyRestDwellMs, no sooner than
  // kBodyRestMinMs after the recorded death, which also returns the row to
  // the host at a new epoch; or when the window ends (PartOne::TickBodies),
  // which ends the settle and never the row (no clock returns a row). From
  // then every sample is refused (E_BODY_AT_REST) until a later claim (a
  // drag or a push: rung 5). A resurrection (Respawn, every stand-up's path)
  // clears it and ends the row. Begun by SendAndSetDeathState for a
  // game-file or server-made NPC; a body dead since before this process or
  // placed dead has no window and no row and keeps the host's samples as
  // before (TODO: its rest at load, with the prop claim). Times are the
  // TickDeaths clock (monotonic ms)
  void BeginBodySettle(uint64_t nowMs);
  // a death of this process recorded for this body (settling or at rest)
  bool HasBodySettle() const;
  // dead, a death of this process recorded and not at rest yet
  bool IsBodySettling() const;
  bool IsBodyAtRest() const;
  // when the rest was set; 0 while not at rest
  uint64_t BodyRestAtMs() const;
  uint64_t BodyDiedAtMs() const;
  uint32_t BodySampleCount() const;
  // whether `pos` and `rot` at `nowMs` end the dwell: within the rest bounds
  // of its anchor, the anchor kBodyRestDwellMs old and the death
  // kBodyRestMinMs (the rest's test, read before the relay so the resting
  // sample goes reliably)
  bool BodySampleRests(const NiPoint3& pos, const NiPoint3& rot,
                       uint64_t nowMs) const;
  // the owner's accepted sample, after the record took it: counted, the
  // dwell's anchor moved to it when it left the anchor's bounds; true when
  // it put the body at rest (and returned its row to the host). `sender`
  // is the sample's sender, by construction the body's owner (the movement
  // path's PartOne::PropOwnerOf gate), which the settling line names
  bool NoteBodySample(const NiPoint3& pos, const NiPoint3& rot, uint64_t nowMs,
                      uint32_t sender);
  // the window's end: true when the body came to rest now; its row stays
  // as it stood (a clock returns no row)
  bool SettleBodyIfDue(uint64_t nowMs);
  // the stand-up: the settle cleared and the body's row ended
  void ClearBodyRest();
  static constexpr float kBodyRestUnits = 2.f;
  static constexpr float kBodyRestDegrees = 2.f;
  // the dwell and its floor ("The body's rest
  // as a dwell"): the engine's reference holds the death point a moment
  // before the ragdoll carries it, so two samples in a row agreed there and
  // the record kept a place the body had slid 430 to 710 units from
  // in a lab run. The owner's rule
  // (skymp5-client changeFormService.ts CORPSE_REST_DWELL_MS 1000 and
  // CORPSE_REST_MIN_MS 3000) is the same with a margin above these, so the
  // server rests at or before the owner's final sample, which the owner
  // sends reliably and then sends no more
  static constexpr uint64_t kBodyRestDwellMs = 750;
  static constexpr uint64_t kBodyRestMinMs = 2500;
  void Teleport(const LocationalData& position);
  void SetSpawnPoint(const LocationalData& position);
  LocationalData GetSpawnPoint() const;
  LocationalData GetEditorLocationalData() const;
  const float GetRespawnTime() const;
  void SetRespawnTime(float time);

  void SetIsDead(bool isDead);

  void RestoreActorValue(espm::ActorValue av, float value);
  void DamageActorValue(espm::ActorValue av, float value);
  void SetActorValue(espm::ActorValue actorValue, float value);

  // TODO: only used in legacy MGEF implementation, remove when MGEF is
  // rewritten
  void SetActorValues(const ActorValues& actorValues);

  BaseActorValues GetBaseValues();
  BaseActorValues GetMaximumValues();
  // the maxima the other games set as
  // this player's figure's base Health, Magicka and Stamina (the recorded
  // bases 24, 25, 26 with the running buffs: GetMaximumValues), present once
  // a record exists; before it the figure keeps the engine's defaults
  std::optional<BaseActorValues> RecordedMaxima();
  // ... and their trip to every game that sees the figure, when they change
  void SendMaximaToListeners();

  void DropItem(const uint32_t baseId, const Inventory::Entry& entry);
  void SetIsBlockActive(bool isBlockActive);
  bool IsBlockActive() const;
  NiPoint3 GetViewDirection() const;
  void IncreaseBlockCount() noexcept;
  void ResetBlockCount() noexcept;
  uint32_t GetBlockCount() const noexcept;
  void ApplyMagicEffect(espm::Effects::Effect& effect,
                        bool durationOverriden = false);
  void ApplyMagicEffects(std::vector<espm::Effects::Effect>& effects,
                         bool durationOverriden = false);
  void RemoveMagicEffect(const espm::ActorValue actorValue);
  void RemoveAllMagicEffects();
  void ReapplyMagicEffects();

  // the effect rule (wire-rules magic)
  // over the actor's running effects, kept in its change form. `source`'s
  // effects (its record's list) apply at `scale` times their magnitudes,
  // by `caster` (0 for none); `stream` for a concentration spell's hit,
  // which counts at once. Archetypes other than value, peak value and dual
  // value modifiers and the states (self-cast's, a thrall's reanimate) are
  // left alone. `streamSeconds` above 0 runs every effect for that many
  // seconds at its magnitude a second, the record's own duration set aside:
  // a Self concentration cast's stream
  // `reached` marks a stream's hit of a spell the caster's cast reaches
  // through its records (a cloak's spell): no figure streams it, so each of
  // its effects is shown once to every game that sees this actor before its
  // conditions are asked, since they can name state only the caster's game
  // holds (whom it grips); the conditions still gate the numbers
  void ApplyEffects(uint32_t source,
                    const std::vector<espm::Effects::Effect>& effects,
                    float scale, uint32_t caster, bool stream,
                    bool dualCast = false, float streamSeconds = 0.f,
                    bool reached = false);
  // Runs the actor's effects for `dtSeconds` of the server's wall clock
  // (WorldState's effects tick; at a load, the time since the record's); a
  // death ends them all, every game told with the emptied set
  void AdvanceEffects(float dtSeconds);
  bool HasRunningEffects() const;
  // One running effect as a gamemode reads it (mp.get(actor,
  // "runningEffects")): its MGEF, its source, its magnitude and the
  // seconds it has left
  struct RunningEffectView
  {
    uint32_t effect = 0;
    uint32_t source = 0;
    float magnitude = 0.f;
    float secondsLeft = 0.f;
  };
  std::vector<RunningEffectView> GetRunningEffects() const;
  // ADR-060's return: the caster the
  // record's Reanimate state names, 0 for none (no such state, or one with
  // no caster), and that state's record duration, seconds, as the effect
  // rule keeps them. The thrall's record is the dormant row its caster's
  // return reads (wire-rules cells.rs returning)
  struct ReanimateCasterView
  {
    uint32_t caster = 0;
    float recordSeconds = 0.f;
  };
  ReanimateCasterView GetReanimateCaster() const;
  // ADR-060 as amended: a thrall
  // whose commander's session ended (its departure's ThrallExpired, or the
  // server's restart) dies by the server's word, a full thrall as a timed
  // one, and what the death leaves is its raise's own. The raise is the
  // spell the record's Reanimate state names (the accepted hit's spell when
  // it names none); a raise one of whose effects runs the ash script
  // (wire-rules ash: ReanimateAshPile, read from the records) turns the body
  // to ash on every game listening to it but `commander`'s (0 for none), by
  // TurnToAsh's own calls at the script's own moments (wire-rules
  // ash::plan), unless the actor carries one of the script's immunity
  // keywords; any other raise (Dead Thrall's) leaves the body to be raised
  // again. The ash is the server's own word, sent with no sequence and kept
  // nowhere on the wire; the record notes the games it reached (NoteAshOn).
  // A dead actor is left alone
  void KillThrall(uint32_t commander);
  // the games
  // this body turned to ash on at its present death, each a player's actor
  // at one login (LoginGeneration): those KillThrall's calls reached, at
  // each of its moments, and that death's commander, whose own engine ends
  // the effect (KillThrall's premise above, assumed). A game that loads
  // the body later, a relog included, sees a plain corpse (wire-rules ash:
  // one-shots), so the note names games, not the body. It lapses when the
  // body stands again or dies anew, as the ash's own later moments do.
  // ActionListener::ClaimReanimated reads it
  void NoteAshOn(const MpActor& game,
                 std::chrono::steady_clock::time_point killedAt);
  bool IsAshOn(const MpActor& game,
               std::chrono::steady_clock::time_point now) const;
  // The running buffs' sum on `av`: the temporary modifier the maximum and
  // the regeneration rates count
  float GetEffectModifier(espm::ActorValue av) const;
  // The actor value as the engine's GetActorValue answers it: Health,
  // Magicka and Stamina as the maximum times the kept percentage; any
  // other as the player's recorded base (0 with no record) plus the
  // modifier above
  float GetCurrentActorValue(espm::ActorValue av);
  // The share of a hostile effect's magnitude this actor takes, by its
  // resistances: 1 for an
  // effect that is not hostile, a spell that ignores resistance, or an
  // effect whose resist value this actor does not carry
  float ResistanceFactorOf(uint32_t source,
                           const espm::Effects::Effect& effect);
  // Whether a running effect's MGEF is of `type` (an ethereal actor takes no
  // damage)
  bool HasRunningEffectOfType(espm::MGEF::EffectType type) const;
  // Ends the running effects whose MGEF is of one of `types` before their
  // time, a buff's modifier given back, every game told; whether any ended
  bool EndRunningEffectsOfTypes(
    std::initializer_list<espm::MGEF::EffectType> types);
  // Ends the running effects `source` (a spell, a potion) carries before
  // their time, the same way; whether any ended (the bond's proc on the actor
  // that did not
  // act, its own Invisibility spell spared)
  bool EndRunningEffectsOfSource(uint32_t source);
  // The effect list of a record that carries one (a potion, a poison, a
  // spell, an enchantment, a scroll, an ingredient: EFID, EFIT and their
  // CTDA), each MGEF id as the load order numbers it; empty for none
  // IsHostileArea: an effect
  // with an area whose record is detrimental, the hostile part of a Self
  // burst, which the engine keeps off the burst's own caster
  static bool IsHostileArea(WorldState* worldState,
                            const espm::Effects::Effect& effect);
  static std::vector<espm::Effects::Effect> EffectsOf(WorldState* worldState,
                                                      uint32_t source);
  // whether an effect waits on
  // conditions the server does not evaluate yet: the spell's own gate on
  // its entry, or a perk the effect record's conditions name, the way
  // vanilla gates its perks' riders (the Impact perk's stagger,
  // Disintegrate's 200 Health). The server keeps no perks before M5, so
  // such a rider stays out
  static bool IsConditionGated(WorldState* worldState,
                               const espm::Effects::Effect& effect);
  // ADR-039: whether the effect's conditions (the
  // spell's on its entry and the effect record's own) hold for `victim`
  // when `caster` applies it: Subject the actor the effect lands on, Target
  // the caster (the engine's reading for a magic effect's conditions,
  // as the code assumes; CK wiki "Condition
  // Functions"). A function the server cannot evaluate refuses the effect
  // and logs E_CONDITION_UNKNOWN; no conditions hold trivially. A refusal
  // names the rows that fail on their own (failedRow, the text its line
  // carries after "failing:"; the pile's "refusal line naming its row")
  static bool EffectConditionsHold(WorldState* worldState,
                                   const espm::Effects::Effect& effect,
                                   uint32_t source, const MpActor& victim,
                                   const MpActor& caster,
                                   bool dualCast = false,
                                   std::string* failedRow = nullptr);
  // TGM and TIM, the server's flags for the
  // player's session (cleared at its departure). A god actor takes no
  // damage from another actor and spends no arrow; an immortal actor's
  // health stops at one point instead of reaching nothing
  bool IsGodMode() const noexcept;
  void SetGodMode(bool on) noexcept;
  // the
  // containers this actor stands in, kept by the container's add and remove,
  // so a disconnect can release them (a disconnect neither destroys nor
  // disables the actor, and the occupant sinks fire on those alone)
  const std::set<MpObjectReference*>& OccupiedContainers() const noexcept;
  void MarkContainerOccupied(MpObjectReference* container, bool occupied);
  bool IsImmortal() const noexcept;
  void SetImmortal(bool on) noexcept;
  // MagicEffects to `listener`'s player: the effects running on this actor,
  // for a game that first sees it (MpObjectReference::Subscribe)
  void SendMagicEffectsTo(MpActor& listener);

  bool GetConsoleCommandsAllowedFlag() const;
  void SetConsoleCommandsAllowedFlag(bool newValue);
  // the player's staff rank (0 player,
  // 1 moderator, 2 admin, 3 owner): the recorded one, else admin when
  // consoleCommandsAllowed is set, else player
  uint8_t GetStaffRank() const;
  std::optional<uint8_t> GetRecordedStaffRank() const;
  void SetStaffRank(uint8_t rank);

  void EquipBestWeapon();

  void AddSpell(uint32_t spellId);
  void RemoveSpell(uint32_t spellId);

  // skill books: the books this actor has
  // read, each raising its skill once (the record's readBooks)
  bool IsBookRead(uint32_t baseId) const;
  void MarkBookRead(uint32_t baseId);

  void SetLastAnimEvent(const std::optional<AnimationData>& animationData);
  std::optional<AnimationData> GetLastAnimEvent() const;

  // the last action a host
  // performed on this NPC (UpdateAction's fields), memory by design, carried
  // by CreateActor to a seat that joins the cell after the action began
  void SetLastAction(const UpdateActionMessage& action);
  std::optional<UpdateActionMessage> GetLastAction() const;

  // ADR-050, slice 2: the percentages a
  // host's state report writes once wire-rules hosted_state judged them
  // (each present value written as given: no kill, no respawn check, the
  // judging done; the attributes stamp refreshed), and the host's reading of
  // the actor's combat target (a form id the server knows, 0 for none) and
  // running package (0 for none), memory by design (R2 records for
  // npc-handoff and the lab, forgotten at a restart)
  void SetJudgedPercentages(std::optional<float> health,
                            std::optional<float> magicka,
                            std::optional<float> stamina);
  void SetHostedState(uint32_t combatTarget, uint32_t package);
  uint32_t GetHostedCombatTarget() const;
  uint32_t GetHostedPackage() const;
  // ADR-063: the furniture the simulator's engine reports the actor
  // occupying (a game file's reference, 0 for none) and its marker
  // (0xffffffff for none), recorded in memory (R2); true when the report
  // changed the record
  bool SetHostedFurniture(uint32_t furniture, uint32_t marker);
  std::pair<uint32_t, uint32_t> GetHostedFurniture() const;
  // slice 5: the host's reading of the actor's gaze and face, recorded (R2)
  void SetHostedGaze(uint32_t target, uint32_t slot, uint32_t emotionType,
                     uint32_t emotionValue);
  uint32_t GetHostedGazeTarget() const;
  uint32_t GetHostedGazeSlot() const;
  uint32_t GetHostedEmotionType() const;
  uint32_t GetHostedEmotionValue() const;
  // Ownership (ADR-063, ADR-073 decision 1):
  // the running effects whose look the host's engine draws on the actor, as
  // its last report carrying them named them (R2: the host's word, the
  // wire's shape checked; in memory, the next host's first report replaces
  // it); true when the set changed. A later subscriber hears it as a
  // HostedActorState after the actor's creation (MpObjectReference::
  // Subscribe), never the host itself, and nothing when the set is empty
  bool SetHostedEffects(const std::vector<uint32_t>& effects);
  const std::vector<uint32_t>& GetHostedEffects() const;
  void SendHostedEffectsTo(MpActor& listener);
  // the actor's detection of each player, as its host's last report carrying
  // it named it: {the player's actor, the level its engine holds of that
  // player's figure} (R2: the host's word, the wire's shape checked; in
  // memory, replaced whole by the next report carrying it). The gate of a
  // crime witness's claim (ActionListener::OnActorClaim, purpose 4)
  void SetHostedDetects(std::vector<std::pair<uint32_t, int32_t>> detects);
  // the level of `player` in the last such report, -1000 when it named none
  int32_t HostedDetectionOf(uint32_t player) const;

  // ADR-065 system 1: the latest change
  // form the actor's owner reported, kept on its change form (persisted,
  // none until a report); the apply built from it (false without a
  // record), and its trip to one listening game as ChangeFormApply, the
  // sender's hex and rows untranslated (the receiver re-encodes). Served
  // after the create word (PartOne's onSubscribe), at a cell's load
  // (PartOne::OnCellLoaded) and at once to a listener present when the
  // record arrives (ActionListener::OnChangeForm)
  void SetChangeFormRecord(std::optional<ChangeFormRecord> record);
  std::optional<ChangeFormRecord> GetChangeFormRecord() const;
  bool BuildChangeFormApply(ChangeFormApplyMessage& out) const;
  void SendChangeFormRecordTo(MpActor& listener);

private:
  std::set<MpObjectReference*> occupiedContainers;
  // the two EndRunningEffects above: removes the MGEFs named, gives a buff's
  // modifier back, tells every game; false for none
  bool EndRunningEffectIds(const std::vector<uint32_t>& ending);
  // `healthPercentage`, or one point for an
  // immortal actor whose health would reach nothing
  float ImmortalHealth(float healthPercentage);

  // Health, Magicka and Stamina moved by
  // `deltas` (points, against the maximum before the change, `maxBefore`,
  // and the maximum after it), each only where `touched`; a kill, if any,
  // by `caster`
  void ApplyAttributeDeltas(const std::array<float, 3>& deltas,
                            const std::array<bool, 3>& touched,
                            const BaseActorValues& maxBefore, uint32_t caster);
  // Absorb: Health, Magicka and Stamina
  // points other actors gain from this actor's effects, by form id, each
  // moved on that actor through its own ApplyAttributeDeltas
  void PayOthers(
    const std::map<
      uint32_t, std::pair<std::array<float, 3>, std::array<bool, 3>>>& gains);
  // "The body's rest": the body at rest now,
  // by `why`: the state, the record's save at once, the one log line; the
  // row returned to the host when `returnsRow` (the dwell's rest alone,
  // physics rung 5a)
  void SettleBody(uint64_t nowMs, const char* why, bool returnsRow);

  struct Impl;
  std::shared_ptr<Impl> pImpl;
  bool factionsLoaded = false;
  // the base's factions through the template chain, global ids, read once
  // (GetMerchantContainers); the base never changes
  mutable std::optional<std::vector<uint32_t>> baseFactionIds;

  void SendAndSetDeathState(bool isDead, bool shouldTeleport);
  void RebuildAndRespawn(bool shouldTeleport, bool rebuildAlways);

  DeathStateContainerMessage GetDeathStateMsg(const LocationalData& position,
                                              bool isDead,
                                              bool shouldTeleport);

  void EatItem(uint32_t baseId, espm::Type t);

  bool ReadBook(uint32_t baseId);

  void ModifyActorValuePercentage(espm::ActorValue av, float percentageDelta);

  void EnsureTemplateChainEvaluated(
    espm::Loader& loader,
    ChangeFormGuard::Mode mode = ChangeFormGuard::Mode::RequestSave);

  std::map<uint32_t, uint32_t> EvaluateDeathItem();
  void AddDeathItem();
  void LoadFactions();

protected:
  void BeforeDestroy() override;
  void Init(WorldState* parent, uint32_t formId, bool hasChangeForm) override;
};
