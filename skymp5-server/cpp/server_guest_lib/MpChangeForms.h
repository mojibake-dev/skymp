#pragma once
#include "ActiveMagicEffectsMap.h"
#include "ActorValueRecord.h"
#include "ActorValues.h"
#include "Appearance.h"
#include "ChangeFormRecord.h"
#include "CrimeRecord.h"
#include "DynamicFields.h"
#include "Equipment.h"
#include "Faction.h"
#include "Favorite.h"
#include "FormDesc.h"
#include "IngredientEffects.h"
#include "Inventory.h"
#include "LocationalData.h"
#include "MapMarker.h"
#include "NiPoint3.h"
#include "PlayerGlobal.h"
#include "Quest.h"
#include "QuestStageDone.h"
#include "RunningEffect.h"
#include "ScriptStateRecord.h"
#include "ShoutRecord.h"
#include "UnresolvedForm.h"
#include <cstdint>
#include <map>
#include <optional>
#include <ostream>
#include <set>
#include <string>
#include <tuple>

class MpObjectReference;
class WorldState;

struct LearnedSpells
{
  using Data = std::set<uint32_t>;

  void LearnSpell(Data::key_type baseId);

  void ForgetSpell(Data::key_type baseId);

  [[nodiscard]] size_t Count() const noexcept;

  [[nodiscard]] bool IsSpellLearned(Data::key_type baseId) const;

  std::vector<Data::key_type> GetLearnedSpells() const;

  friend bool operator==(const LearnedSpells& lhs, const LearnedSpells& rhs)
  {
    return lhs._learnedSpellIds == rhs._learnedSpellIds;
  }

  friend bool operator!=(const LearnedSpells& lhs, const LearnedSpells& rhs)
  {
    return !(lhs == rhs);
  }

  friend bool operator<(const LearnedSpells& lhs, const LearnedSpells& rhs)
  {
    return lhs._learnedSpellIds < rhs._learnedSpellIds;
  }

private:
  Data _learnedSpellIds{};
};

// skill books: the skill books this actor has
// read, by base id, so each raises its skill once per character (the game's
// kHasBeenRead sits on the base form of the reader's game, which no seat
// keeps for us). Stored as "readBooks" beside learnedSpells; a record without
// it reads empty (the migration).
struct ReadBooks
{
  using Data = std::set<uint32_t>;

  void MarkRead(Data::key_type baseId);

  [[nodiscard]] bool IsRead(Data::key_type baseId) const;

  [[nodiscard]] size_t Count() const noexcept;

  std::vector<Data::key_type> GetReadBooks() const;

  friend bool operator==(const ReadBooks& lhs, const ReadBooks& rhs)
  {
    return lhs._bookIds == rhs._bookIds;
  }

  friend bool operator!=(const ReadBooks& lhs, const ReadBooks& rhs)
  {
    return !(lhs == rhs);
  }

  friend bool operator<(const ReadBooks& lhs, const ReadBooks& rhs)
  {
    return lhs._bookIds < rhs._bookIds;
  }

private:
  Data _bookIds{};
};

class MpChangeFormREFR
{
public:
  enum RecType
  {
    REFR = 0,
    ACHR = 1,
  };

  int recType = RecType::REFR;
  FormDesc formDesc;
  FormDesc baseDesc;
  NiPoint3 position = { 0, 0, 0 };
  NiPoint3 angle = { 0, 0, 0 };
  FormDesc worldOrCellDesc;
  Inventory inv;
  LearnedSpells learnedSpells;
  ReadBooks readBooks;

  bool isHarvested = false;
  bool isOpen = false;
  bool baseContainerAdded = false;
  uint64_t nextRelootDatetime = 0;
  bool isDisabled = false;
  int32_t profileId = -1;
  bool isDeleted = false;
  uint32_t count = 0;

  bool isRaceMenuOpen = false;
  bool isDead = false;
  ActiveMagicEffectsMap activeMagicEffects;
  bool consoleCommandsAllowed = false;

  // 'appearanceDump' can be empty. it means nullopt.
  // "unexisting" appearance and appearance with zero entries are different
  // values in skymp due to poor design
  std::string appearanceDump;

  Equipment equipment;

  // TODO: inconsistency! save not only percentages but whole structure OR
  // have only percentages in change form struct
  ActorValues actorValues;

  float healthRespawnPercentage = 1.f;
  float magickaRespawnPercentage = 1.f;
  float staminaRespawnPercentage = 1.f;

  // Used only for player characters. See GetSpawnPoint
  LocationalData spawnPoint = { { 133857, -61130, 14662 },
                                { 0.f, 0.f, 72.f },
                                FormDesc::Tamriel() };

  float spawnDelay = 25.0f;

  std::vector<FormDesc> templateChain;

  // ADR-049 decision 4: the level the
  // server's roll of this actor used, present once rolled under the first
  // loader's level; absent for a record rolled before the rule (read as the
  // old roll, level 0 on the wire). An optional field, formVersion kept.
  // A placed leveled item keeps the loader's level of its roll here too.
  std::optional<uint16_t> fateLevel;

  // ADR-049: a placed leveled item's roll (its placement names a leveled
  // item list, XLIB): the item the server's one roll chose, sent in the
  // placement's fate entry ahead of every engine's own roll, the one base its
  // pickup takes. Absent until the first pass that loads it rolls it, and in
  // older records, read as not rolled yet. A FormDesc, written as
  // "<hex>:<plugin>"; an optional field, formVersion kept (ADR-043 decision
  // 2).
  std::optional<FormDesc> leveledPick;

  // the deaths: the game day a game-file
  // actor's body fell, from the server's clock; the body lies until its
  // cell's reset (ADR-095 decision 1). Absent while alive. An optional
  // field, formVersion kept.
  std::optional<float> fateDiedAt;

  // ADR-063 (a container's opener owns it): a merchant's container's restock
  // day, the shared clock's whole days passed at the last reset its holder's
  // engine reported with the container's contents (ActionListener's
  // RecordRestock), one a day. Absent while never restocked. An optional
  // field, formVersion kept.
  std::optional<uint32_t> vendorResetDay;

  // Used for PlayAnimation (object reference)
  std::optional<std::string> lastAnimation;

  // the behavior graph
  // variables a world object's owner's script set through the seam
  // (SetAnimationVariableBool, Int and Float, wire-rules natives
  // Keep::Variable), each with the call's sequence and placed by the
  // record's slot rule (natives::variable_slot: at most sixteen, a new name
  // past them in the oldest's place), served beside the view in the script
  // record's apply, since a stack whose only act is a variable takes no new
  // record. `k` is ScriptVar's folded kind and the one value it carries: 3
  // `i`, 4 `f`, 5 `b` (ScriptStateTypes.h's ScriptStateValue idiom). Saved
  // under "graphVariables"; absent in older records and on references no
  // script set one, read as none (an optional key, formVersion kept)
  struct GraphVariable
  {
    std::string name;
    uint32_t k = 0;
    std::optional<int32_t> i;
    std::optional<float> f;
    std::optional<bool> b;
    uint32_t seq = 0;
    auto ToTuple() const { return std::make_tuple(name, k, i, f, b, seq); }
    friend bool operator==(const GraphVariable& lhs, const GraphVariable& rhs)
    {
      return lhs.ToTuple() == rhs.ToTuple();
    }
    friend bool operator<(const GraphVariable& lhs, const GraphVariable& rhs)
    {
      return lhs.ToTuple() < rhs.ToTuple();
    }
  };
  std::optional<std::vector<GraphVariable>> graphVariables;

  // Used for SetNodeTextureSet (node, texture set desc)
  std::optional<std::map<std::string, std::string>> setNodeTextureSet;

  // Used for SetNodeScale (node, scale value)
  std::optional<std::map<std::string, float>> setNodeScale;

  // Used for SetDisplayName (object reference)
  std::optional<std::string> displayName;

  // Used for Faction (FACT) synchronization
  std::optional<std::vector<Faction>> factions;

  // Used for Quest (QUST) synchronization
  std::optional<std::vector<Quest>> quests;

  // Map markers the player discovered
  std::optional<std::vector<MapMarker>> mapMarkers;

  // Ingredient effects the player learned
  std::optional<std::vector<IngredientEffects>> ingredientEffects;

  // The player's favorites
  std::optional<std::vector<Favorite>> favorites;

  // The player's RaceMenu look, its preset JSON as RaceMenu saved it
  std::optional<std::string> raceMenuPreset;

  // The player's actor values and progress
  std::optional<ActorValueRecord> actorValueRecord;

  // The player's staff rank for console commands (TES3MP's: 0 player, 1
  // moderator, 2
  // admin, 3 owner); absent in older records, where consoleCommandsAllowed
  // reads as admin and anything else as player
  std::optional<uint8_t> staffRank;

  // The effects running on the actor, each with the seconds it has run; absent
  // in older records, which keep
  // their legacy per-actor-value effects in activeMagicEffects
  std::optional<std::vector<RunningEffect>> runningEffects;

  // The shouts the player has and the words of power it knows and has
  // unlocked; absent in older records, read as
  // none
  std::optional<ShoutRecord> shoutRecord;

  // The player's bounty per hold and the jail term it serves
  // (CrimeRecord.h); absent in older records, read as none
  std::optional<CrimeRecord> crimeRecord;

  // The global variables the player's game wrote for its player; absent in
  // older records, read as none
  std::optional<std::vector<PlayerGlobal>> playerGlobals;

  // The game-file enchantments the player learned at the arcane enchanter by
  // disenchanting: the engine's known flag on each (TESForm::SetPlayerKnows,
  // CommonLibSSE-NG TESForm.h:349), taught again after every login; absent
  // in older records, read as none
  std::optional<std::vector<FormDesc>> knownEnchantments;

  // The world's quest stages (ADR-056):
  // per quest the stages done, world-wide; absent in older records, read as
  // none. Lives on the world's journal reference (PartOne::WorldJournal, a
  // server-made reference at a fixed id), never on a player's actor
  std::optional<std::vector<QuestStageDone>> questStages;

  // The spell whose accepted cast made the server place this reference
  // (ADR-057), so a restart sweeps
  // it (no cast ledger survives one); absent on every other form and in
  // older records, read as none
  std::optional<FormDesc> placedBySpell;

  // the reference's lock as the server holds it
  // (the XLOC's level byte, the key's base form id or 0, locked now, picks
  // broken on it); absent in older records and in records that never touched
  // the lock, read as the game files' state
  struct Lock
  {
    uint8_t level = 0;
    uint32_t key = 0;
    bool locked = false;
    uint32_t broken = 0;
    auto ToTuple() const
    {
      return std::make_tuple(level, key, locked, broken);
    }
    friend bool operator==(const Lock& lhs, const Lock& rhs)
    {
      return lhs.ToTuple() == rhs.ToTuple();
    }
    friend bool operator<(const Lock& lhs, const Lock& rhs)
    {
      return lhs.ToTuple() < rhs.ToTuple();
    }
  };
  std::optional<Lock> lock;

  // traps follow the interaction, ADR-068's DestructionStage
  // row: the reference's destruction as the server recorded it from the
  // first seat to report each step (wire-rules destruction: the stage only
  // rises, destroyed only goes true); absent in older records and on
  // references nobody reported, read as the game files' state (stage 0, not
  // destroyed)
  struct Destruction
  {
    uint8_t stage = 0;
    bool destroyed = false;
    auto ToTuple() const { return std::make_tuple(stage, destroyed); }
    friend bool operator==(const Destruction& lhs, const Destruction& rhs)
    {
      return lhs.ToTuple() == rhs.ToTuple();
    }
    friend bool operator<(const Destruction& lhs, const Destruction& rhs)
    {
      return lhs.ToTuple() < rhs.ToTuple();
    }
  };
  std::optional<Destruction> destruction;

  // ADR-065 system 1: the latest change
  // form the actor's owner reported, as the engine packed it, with its hash,
  // the sender's remap rows, the epoch, the sender and the time
  // (ChangeFormRecord.h); absent in older records and on actors nobody
  // reported, read as none
  std::optional<ChangeFormRecord> changeFormRecord;

  // ADR-068 rung 3 (the script record): the last record the
  // reference's owner reported of the scripts attached to it, with the
  // object's sequence and the reference's view the server stamped then
  // (ScriptStateRecord.h); absent in older records and on references nobody
  // reported, read as none
  std::optional<ScriptStateRecord> scriptState;

  // ADR-068 rung 4 (the state rows; its design's
  // rung4-state-rows section 1(c)): the object's sequence at
  // the ref state's last record (an Enable, a Disable or a Delete its owner's
  // script reported through the seam, or one of the server's own), which
  // marks isDisabled and isDeleted as recorded: a reference whose record
  // carries it is attached by its record (WorldState::LoadForm lets the
  // loader's type and disabled filters yield), served behind its create word
  // as DestructionStage's disabled and deleted words, and seeds the object's
  // sequence after a restart; absent in older records and on references no
  // script moved, read as none
  std::optional<uint32_t> refStateSeq;

  // ADR-068 rung 4 (the standing, W3): the crime faction the NPC's
  // simulator's script set (SetCrimeFaction), the empty FormDesc for its
  // removal (SetCrimeFaction(None); an empty desc names no plugin's form, so
  // it marks the removal and nothing else); absent while the base's (CRIF)
  // stands, and in older records
  std::optional<FormDesc> crimeFaction;

  // ADR-068 rung 4 (the standing, W3): the relationship ranks the NPC's
  // simulator's scripts set toward other actors (SetRelationshipRank, the
  // engine's int8); absent in older records and on NPCs no script moved,
  // read as none
  struct Relationship
  {
    FormDesc other;
    int8_t rank = 0;
    auto ToTuple() const { return std::make_tuple(other, rank); }
    friend bool operator==(const Relationship& lhs, const Relationship& rhs)
    {
      return lhs.ToTuple() == rhs.ToTuple();
    }
    friend bool operator<(const Relationship& lhs, const Relationship& rhs)
    {
      return lhs.ToTuple() < rhs.ToTuple();
    }
  };
  std::optional<std::vector<Relationship>> relationships;

  // ADR-062's SetAV row as amended (ADR-068 rung 4's state rows): the
  // AI variables an NPC's simulator's scripts set, Variable01 to Variable10
  // by their index 1 to 10 (wire-rules ai_variables), so the next game that
  // simulates the NPC holds the values its packages' and idles' conditions
  // read; absent in older records and on NPCs no script moved, read as none
  struct AiVariable
  {
    uint8_t index = 0;
    float value = 0.f;
    auto ToTuple() const { return std::make_tuple(index, value); }
    friend bool operator==(const AiVariable& lhs, const AiVariable& rhs)
    {
      return lhs.ToTuple() == rhs.ToTuple();
    }
    friend bool operator<(const AiVariable& lhs, const AiVariable& rhs)
    {
      return lhs.ToTuple() < rhs.ToTuple();
    }
  };
  std::optional<std::vector<AiVariable>> aiVariables;

  // ADR-068 rung 4 (the script set, W3): the script's self and the base
  // whose PlaceAtMe or PlaceActorAtMe made the server place this reference
  // (wire-rules placements' SelfRef anchor), its pose the reporter's; absent
  // on every other form and in older records, read as none
  struct PlacedByScript
  {
    FormDesc self;
    FormDesc base;
    auto ToTuple() const { return std::make_tuple(self, base); }
    friend bool operator==(const PlacedByScript& lhs,
                           const PlacedByScript& rhs)
    {
      return lhs.ToTuple() == rhs.ToTuple();
    }
    friend bool operator<(const PlacedByScript& lhs, const PlacedByScript& rhs)
    {
      return lhs.ToTuple() < rhs.ToTuple();
    }
  };
  std::optional<PlacedByScript> placedByScript;

  // ADR-068 rung 4 (amendment B, read 8): the world's quest alias fills
  // and the created items' marks, per (quest, alias), on the world's journal
  // (PartOne::WorldJournal) beside questStages, never on a player. The ref
  // half (AliasFill 79): `refr` the reference a seat's ForceRefTo named, the
  // empty FormDesc for a Clear (an empty desc names no plugin's form, and a
  // fill never names a server form: wire-validate refuses one). The created
  // half (the server's, R0 from the game files): `created` the alias's ALCO
  // base, `container` the reference it went into, `added` once it did, so a
  // take, a second load or a restart never adds it again. Absent in older
  // records, read as none
  struct AliasFill
  {
    FormDesc quest;
    uint32_t alias = 0;
    std::optional<FormDesc> refr;
    std::optional<FormDesc> created;
    std::optional<FormDesc> container;
    bool added = false;
    auto ToTuple() const
    {
      return std::make_tuple(quest, alias, refr, created, container, added);
    }
    friend bool operator==(const AliasFill& lhs, const AliasFill& rhs)
    {
      return lhs.ToTuple() == rhs.ToTuple();
    }
    friend bool operator<(const AliasFill& lhs, const AliasFill& rhs)
    {
      return lhs.ToTuple() < rhs.ToTuple();
    }
  };
  std::optional<std::vector<AliasFill>> aliasFills;

  // ADR-068 rung 4 (WorldGlobal 80): the world's globals the world
  // streamer's game reported (wire-rules world_globals, the latest value
  // winning), on the world's journal (PartOne::WorldJournal), never on a
  // player; absent in older records, read as none
  std::optional<std::vector<PlayerGlobal>> worldGlobals;

  // A script's writes to forms nobody owns (wire-rules world_forms: a
  // faction's relation to another faction, an actor base's essential flag),
  // the ones that still stand in the order they were made, each the call as
  // its script made it, on the world's journal (PartOne::WorldJournal),
  // never on a player; absent in older records, read as none
  struct WorldFormWrite
  {
    // the call's self: a FACT or an NPC_
    FormDesc form;
    // 1 Faction.SetAlly, 2 Faction.SetEnemy, 3 Faction.SetReaction, 4
    // ActorBase.SetEssential
    uint8_t call = 0;
    // the other faction; none for SetEssential
    FormDesc other;
    // SetAlly's and SetEnemy's two flags; SetEssential's flag is the first
    bool first = false;
    bool second = false;
    // SetReaction's value, 0 to 3
    int32_t value = 0;

    auto ToTuple() const
    {
      return std::make_tuple(form, call, other, first, second, value);
    }
    friend bool operator==(const WorldFormWrite& lhs,
                           const WorldFormWrite& rhs)
    {
      return lhs.ToTuple() == rhs.ToTuple();
    }
    friend bool operator<(const WorldFormWrite& lhs, const WorldFormWrite& rhs)
    {
      return lhs.ToTuple() < rhs.ToTuple();
    }
  };
  std::optional<std::vector<WorldFormWrite>> worldForms;

  // A faction's relation to the players' faction is each player's own
  // (wire-rules player_relations): the writes naming it that the player's
  // own game made, or that another game's script made for the player and
  // forwarded, still standing, in the order they were made, each with the
  // shared clock's day it was made at, on the player's own record and never
  // the world's journal; absent in older records, read as none
  struct PlayerRelation
  {
    WorldFormWrite write;
    // the shared clock's day (days passed) at the write
    double day = 0.0;

    auto ToTuple() const { return std::make_tuple(write, day); }
    friend bool operator==(const PlayerRelation& lhs,
                           const PlayerRelation& rhs)
    {
      return lhs.ToTuple() == rhs.ToTuple();
    }
    friend bool operator<(const PlayerRelation& lhs, const PlayerRelation& rhs)
    {
      return lhs.ToTuple() < rhs.ToTuple();
    }
  };
  std::optional<std::vector<PlayerRelation>> playerRelations;

  // The Calendar hour at which each unhosted cell's last host left it
  // (wire-rules clock::calendar_hour), kept until the cell's next grant
  // carries it (HostGrant's leftHour), on the world's journal
  // (PartOne::WorldJournal), never on a player; absent in older records,
  // read as none
  struct CellLeftHour
  {
    FormDesc cell;
    uint32_t hour = 0;

    auto ToTuple() const { return std::make_tuple(cell, hour); }
    friend bool operator==(const CellLeftHour& lhs, const CellLeftHour& rhs)
    {
      return lhs.ToTuple() == rhs.ToTuple();
    }
    friend bool operator<(const CellLeftHour& lhs, const CellLeftHour& rhs)
    {
      return lhs.ToTuple() < rhs.ToTuple();
    }
  };
  std::optional<std::vector<CellLeftHour>> cellLeftHours;

  // ADR-068 rung 5 (QuestStage 57's word; its design's
  // rung5-quests section 1(b)): the world's quest runs, each
  // quest recorded running or stopped by its last start or stop word, with
  // the record's sequence for it (wire-rules quest_runs: an equal word
  // folded, a seat's churn held out), served at a login around the stages.
  // On the world's journal (PartOne::WorldJournal) beside questStages, never
  // on a player; absent in older records, read as none (an optional key,
  // formVersion kept)
  struct QuestRun
  {
    FormDesc quest;
    bool running = false;
    uint32_t seq = 0;
    auto ToTuple() const { return std::make_tuple(quest, running, seq); }
    friend bool operator==(const QuestRun& lhs, const QuestRun& rhs)
    {
      return lhs.ToTuple() == rhs.ToTuple();
    }
    friend bool operator<(const QuestRun& lhs, const QuestRun& rhs)
    {
      return lhs.ToTuple() < rhs.ToTuple();
    }
  };
  std::optional<std::vector<QuestRun>> questRuns;

  // ADR-068 rung 5 (ScriptVariables 81): the
  // condition-read script variables as recorded, the latest write per key in
  // the server's order with the record's sequence for the key (wire-rules
  // script_variables). On the world's journal, the world's keys, served to
  // every seat; on a player's actor, its own keys (a player-class quest's:
  // the marked quests' scalar variables and the two names of its game-time
  // registration), served to that player alone and relayed to nobody. `k` is
  // the folded kind and the one value it carries: 3 `i`, 4 `f`, 5 `b`
  // (GraphVariable's idiom). Absent in older records and on forms no seat
  // reported, read as none (an optional key, formVersion kept)
  struct ScriptVariable
  {
    FormDesc form;
    std::string script;
    std::string var;
    uint32_t k = 0;
    std::optional<int32_t> i;
    std::optional<float> f;
    std::optional<bool> b;
    uint32_t seq = 0;
    auto ToTuple() const
    {
      return std::make_tuple(form, script, var, k, i, f, b, seq);
    }
    friend bool operator==(const ScriptVariable& lhs,
                           const ScriptVariable& rhs)
    {
      return lhs.ToTuple() == rhs.ToTuple();
    }
    friend bool operator<(const ScriptVariable& lhs, const ScriptVariable& rhs)
    {
      return lhs.ToTuple() < rhs.ToTuple();
    }
  };
  std::optional<std::vector<ScriptVariable>> scriptVariables;

  // Please update 'ActorTest.cpp' when adding new Actor-related rows

  DynamicFields dynamicFields;

  // The shape of the record this change form was read from (ADR-043 decision
  // 2): 1 is the raw shape, every form a
  // runtime id of the order it was saved under; 2 stores every form as
  // "<hex>:<plugin>". A record without the key reads as 1; a form built in
  // memory is current. Not part of the record's equality.
  static constexpr int32_t kFormVersion = 2;
  int32_t formVersion = kFormVersion;

  // The stored forms the running order could not resolve, kept for the next
  // save (ADR-043 decision 1)
  std::vector<UnresolvedForm> unresolved;

  auto ToTuple() const
  {
    return std::make_tuple(
      recType, formDesc, baseDesc, position.x, position.y, position.z, angle.x,
      angle.y, angle.z, worldOrCellDesc, inv.ToJson(), isHarvested, isOpen,
      baseContainerAdded, nextRelootDatetime, isDisabled, profileId, isDeleted,
      count, isRaceMenuOpen, isDead, consoleCommandsAllowed, appearanceDump,
      equipment.ToJson(), actorValues.ToTuple(), healthRespawnPercentage,
      magickaRespawnPercentage, staminaRespawnPercentage, spawnPoint,
      dynamicFields, spawnDelay, learnedSpells, readBooks, templateChain,
      fateLevel, leveledPick, fateDiedAt, vendorResetDay, lastAnimation,
      graphVariables, setNodeTextureSet, setNodeScale, displayName, mapMarkers,
      ingredientEffects, favorites, raceMenuPreset, actorValueRecord,
      staffRank, runningEffects, shoutRecord, playerGlobals, knownEnchantments,
      questStages, placedBySpell, lock, destruction, changeFormRecord,
      scriptState, refStateSeq, crimeFaction, relationships, placedByScript,
      aliasFills, worldGlobals, questRuns, scriptVariables, unresolved,
      crimeRecord, aiVariables, worldForms, cellLeftHours, playerRelations);
  }

  // The record boundary (ADR-043; the map
  // of every stored form to its plugin). With `files`,
  // the running load order, ToJson writes every stored form as
  // "<hex>:<plugin>" and marks the record kFormVersion; JsonToChangeForm
  // resolves them back to runtime ids, keeping what does not resolve in
  // `unresolved`. A raw-shape record (no mark) read with `files` is re-based
  // from `rawOrder`, the order it was saved under, or from `files` when none
  // is known, and comes back with formVersion 1 so the caller writes it
  // again. Without `files` both keep today's raw shape (the tests, the
  // legacy path); a plugin-relative record cannot be read that way.
  static nlohmann::json ToJson(const MpChangeFormREFR& changeForm,
                               const EspmFileList* files = nullptr);
  static MpChangeFormREFR JsonToChangeForm(
    simdjson::dom::element& element, const EspmFileList* files = nullptr,
    const EspmFileList* rawOrder = nullptr);
};

#define MpChangeForm MpChangeFormREFR

inline bool operator==(const MpChangeFormREFR& lhs,
                       const MpChangeFormREFR& rhs)
{
  return lhs.ToTuple() == rhs.ToTuple();
}

inline bool operator!=(const MpChangeFormREFR& lhs,
                       const MpChangeFormREFR& rhs)
{
  return !(lhs == rhs);
}

inline bool operator<(const MpChangeFormREFR& lhs, const MpChangeFormREFR& rhs)
{
  return lhs.ToTuple() < rhs.ToTuple();
}
