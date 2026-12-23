#include "PartOne.h"
#include "ActorFateMessage.h"
#include "LocationalData.h"
#include "libespm/Property.h"
#include "wire_bridge_cxx/rules.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "CreateActorMessage.h"
#include "CustomPacketMessage.h"
#include "DestroyActorMessage.h"
#include "DestructionStageMessage.h"
#include "HostGrantMessage.h"
#include "HostReleaseMessage.h"
#include "JailTermMessage.h"
#include "PerkStateMessage.h"
#include "PlacedRequestMessage.h"
#include "PropOwnerMessage.h"
#include "PropTransformMessage.h"
#include "RaceMenuPresetMessage.h"
#include "ScriptStateApplyMessage.h"
#include "SetGameTimeMessage.h"
#include "SetRaceMenuOpenMessage.h"
#include "SetWeatherMessage.h"
#include "SpellCastMessage.h"
#include "SummonMessage.h"
#include "TeleportMessage.h"
#include "UpdateGameModeDataMessage.h"
#include "UpdateMovementMessage.h"
#include "WorldGlobalMessage.h"

#include "ActionListener.h"
#include "FormCallbacks.h"
#include "LeveledListUtils.h"
#include "LocationalDataUtils.h"
#include "MessageSerializerFactory.h"
#include "OpenSSLSigner.h"
#include "PacketParser.h"
#include "PlayerRelations.h"
#include "SpSnippet.h"
#include "libespm/ARMO.h"
#include "libespm/AVIF.h"
#include "libespm/CELL.h"
#include "libespm/CLMT.h"
#include "libespm/DIAL.h"
#include "libespm/ENCH.h"
#include "libespm/FACT.h"
#include "libespm/FLST.h"
#include "libespm/GMST.h"
#include "libespm/HAZD.h"
#include "libespm/HDPT.h"
#include "libespm/INFO.h"
#include "libespm/IPCT.h"
#include "libespm/IPDS.h"
#include "libespm/MGEF.h"
#include "libespm/OTFT.h"
#include "libespm/PROJ.h"
#include "libespm/QUST.h"
#include "libespm/REFR.h"
#include "libespm/RecordHeaderAccess.h"
#include "libespm/SCEN.h"
#include "libespm/SHOU.h"
#include "libespm/SMQN.h"
#include "libespm/SPEL.h"
#include "libespm/ScriptData.h"
#include "libespm/Utils.h"
#include "papyrus-vm/Utils.h"
#include "script_classes/PapyrusObjectReference.h"
#include <spdlog/fmt/fmt.h>
#include <spdlog/spdlog.h>

namespace {
// The wall clock, Unix milliseconds: the game clock is a function of it
int64_t UnixNowMs()
{
  return std::chrono::duration_cast<std::chrono::milliseconds>(
           std::chrono::system_clock::now().time_since_epoch())
    .count();
}

// A monotonic clock in milliseconds, for the movement rule
uint64_t SteadyNowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

// how often the placements' clock runs from Tick: a listed cast's 250 ms wait
// lands
// within a tick of it
constexpr std::chrono::milliseconds kPlacementsTick{ 50 };

// ADR-049 decision 3: one actor's fate as the
// wire carries it: the placement, the NPC_ the roll is pinned to (the
// chain's first leveled pick, else the placed base), the roll's level (0 for
// the old rule's) and the worn list, at most the wire's 32 entries
constexpr size_t kFatesPerMessage = 64;
constexpr size_t kFateWornMax = 32;
constexpr size_t kFateInvMax = 32; // wire-schema cap::FATE_INV

ActorFateMessage::Fate FateOf(const WorldState& worldState,
                              const MpActor& actor)
{
  ActorFateMessage::Fate fate;
  fate.refrId = actor.GetFormId();
  fate.baseId = actor.GetFateBaseId();
  fate.level = actor.GetFateLevel().value_or(0);
  // the loot strip: a worn piece
  // is named only while the inventory still holds it. Now a
  // take drops the worn entry it empties (MpActor::DropWornBeyondInventory);
  // a record saved before keeps one (Embershard's bandit b6fdb in 48's world:
  // the shield 12eb6 worn in its record by the host's report accepted at
  // 20:23:28Z, gone from its inventory after its opens at 20:27Z, the next
  // host's report of it refused at 20:40:43Z as "inventory does not
  // contain"), and a seat's reconcile would add it back and dress it
  std::map<uint32_t, uint32_t> unnamed;
  for (const auto& entry : actor.GetInventory().entries) {
    if (entry.baseId != 0) {
      unnamed[entry.baseId] += entry.count;
    }
  }
  for (const auto& entry : actor.GetEquipment().inv.entries) {
    if (entry.GetWorn() != Inventory::Worn::None &&
        fate.worn.size() < kFateWornMax) {
      auto& left = unnamed[entry.baseId];
      if (left == 0) {
        spdlog::debug("PartOne - npc-fate: {:x}'s worn {:x} left out of its "
                      "fate, its inventory holds none",
                      actor.GetFormId(), entry.baseId);
        continue;
      }
      --left;
      fate.worn.push_back(entry.baseId);
    }
  }
  // the record's other rows,
  // the server's own container roll (EnsureBaseContainerAdded), so every
  // seat's copy carries them instead of its engine's roll. The worn set lives
  // in the Equipment record alone (the inventory's entries carry no worn flag
  // of their own), so a base's row is its
  // inventory count less its worn count, and a base whose whole count is
  // worn makes no row (the validator refuses a count of 0)
  std::map<uint32_t, int64_t> rows;
  for (const auto& entry : actor.GetInventory().entries) {
    if (entry.baseId != 0) {
      rows[entry.baseId] += entry.count;
    }
  }
  for (const auto& entry : actor.GetEquipment().inv.entries) {
    if (entry.GetWorn() != Inventory::Worn::None && entry.baseId != 0) {
      rows[entry.baseId] -= entry.count;
    }
  }
  for (const auto& [baseId, net] : rows) {
    if (net <= 0) {
      continue;
    }
    if (fate.inv.size() >= kFateInvMax) {
      spdlog::debug("PartOne - npc-fate: {:x}'s fate carries {} of its {} "
                    "inventory rows (the wire's cap)",
                    actor.GetFormId(), kFateInvMax, rows.size());
      break;
    }
    ActorFateMessage::InvRow row;
    row.baseId = baseId;
    row.count = static_cast<uint32_t>(net);
    fate.inv.push_back(row);
  }
  return fate;
}

// ADR-049: a placed leveled item's fate as the wire carries it, the actor's
// entry unchanged in shape: the placement, the item the server's roll chose
// (its record's leveledPick), the loader's level of that roll, no worn items
// and no inventory rows. A game tells it from an actor's by the reference
// (no Actor) and the base's form type
ActorFateMessage::Fate PlacementFateOf(const MpObjectReference& ref)
{
  ActorFateMessage::Fate fate;
  fate.refrId = ref.GetFormId();
  fate.baseId = ref.GetLeveledPick().value_or(0);
  fate.level = ref.GetChangeForm().fateLevel.value_or(0);
  return fate;
}

SetGameTimeMessage ToMessage(const skymp::rules::GameTime& t)
{
  SetGameTimeMessage message;
  message.year = t.year;
  message.month = t.month;
  message.day = t.day;
  message.hour = t.hour;
  message.daysPassed = t.days_passed;
  message.timeScale = t.time_scale;
  return message;
}
}

PartOneSendTargetWrapper::PartOneSendTargetWrapper(
  Networking::ISendTarget& underlyingSendTarget_)
  : underlyingSendTarget(underlyingSendTarget_)
{
}

void PartOneSendTargetWrapper::Send(Networking::UserId targetUserId,
                                    Networking::PacketData data, size_t length,
                                    bool reliable)
{
  return underlyingSendTarget.Send(targetUserId, data, length, reliable);
}

void PartOneSendTargetWrapper::Send(Networking::UserId targetUserId,
                                    const IMessageBase& message, bool reliable)
{
  std::string stream;

  PartOne::GetMessageSerializerInstance().Serialize(message, stream);

  Send(targetUserId, reinterpret_cast<Networking::PacketData>(stream.data()),
       stream.size(), reliable);
}

class FakeSendTarget : public Networking::ISendTarget
{
public:
  void Send(Networking::UserId targetUserId, Networking::PacketData data,
            size_t length, bool reliable) override
  {
    std::shared_ptr<IMessageBase> message;

    auto deserializeResult =
      PartOne::GetMessageSerializerInstance().Deserialize(data, length);
    nlohmann::json j;
    if (deserializeResult) {
      deserializeResult->message->WriteJson(j);
      message = std::move(deserializeResult->message);
    } else {
      std::string s(reinterpret_cast<const char*>(data + 1), length - 1);
      j = nlohmann::json::parse(s);
    }

    messages.push_back(PartOne::Message{ j, message, targetUserId, reliable });
  }

  std::vector<PartOne::Message> messages;
};

struct PartOne::Impl
{
  simdjson::dom::parser parser;

  // sightings dropped because
  // their cell had no host yet, per cell and one per (reporter, reference),
  // until the grant replays the host's own (PartOne::ReplayHeldSightings),
  // kHeldSightingMs passes (SweepHeldSightings), the reporter leaves
  // (ForgetHeldSightings) or the total cap makes room (HoldSighting)
  struct HeldSighting
  {
    uint32_t reporter = 0;
    uint32_t refrId = 0;
    uint32_t worldOrCell = 0;
    NiPoint3 pos;
    NiPoint3 rot;
    uint64_t heldAtMs = 0;
  };
  std::unordered_map<uint32_t, std::vector<HeldSighting>> heldSightings;

  // the move orders OnActorSighting gave each sighter's copy of an actor,
  // keyed (sighter << 32) | actor: how many and when the last went
  // (PartOne::TakeCopyMoveOrder)
  struct CopyMoveOrders
  {
    uint32_t count = 0;
    uint64_t lastMs = 0;
  };
  std::unordered_map<uint64_t, CopyMoveOrders> copyMoveOrders;

  // every crime faction's evidence chest (FACT's STOL) to its faction, read
  // once from the load order's FACT records at the first ask
  // (CrimeFactionOfEvidenceChest)
  std::optional<std::unordered_map<uint32_t, uint32_t>> evidenceChests;
  // each crime faction's prisoner-belongings chest (FACT's PLCN), the chest
  // to its faction
  std::optional<std::unordered_map<uint32_t, uint32_t>> belongingsChests;
  // every crime faction of the load order (FACT's Track Crime flag), read
  // once at the first ask (CrimeFactions)
  std::optional<std::vector<uint32_t>> crimeFactions;
  // each jail cell's doors that lead nowhere, read once from the files at
  // the first reset (JailDoorsOf)
  std::unordered_map<uint32_t, std::vector<uint32_t>> jailDoors;
  // each dead player with a standing term: whether it died inside its
  // jail's landing interior cell, noted at the death (NoteJailDeath) and
  // read at the respawn
  std::unordered_map<uint32_t, bool> jailDeaths;

  // every player actor's ground speed budget (the rule is Rust's, ADR-020)
  rust::Box<skymp::rules::MovementBudgets> movementBudgets =
    skymp::rules::new_movement_budgets();

  // every player actor's recent bow and crossbow shots (Rust's, ADR-020)
  rust::Box<skymp::rules::RangedShots> rangedShots =
    skymp::rules::new_ranged_shots();

  // every player actor's recent spell casts and open streams (Rust's, ADR-020)
  rust::Box<skymp::rules::SpellCasts> spellCasts =
    skymp::rules::new_spell_casts();

  // every player actor's voice recovery (Rust's,
  // ADR-020)
  rust::Box<skymp::rules::Voices> voices = skymp::rules::new_voices();

  // the server's game clock (Rust's, ADR-020 and
  // ADR-021); players hear it once SetGameTimeSettings has run
  rust::Box<skymp::rules::GameClock> gameClock =
    skymp::rules::new_game_clock("{}");
  bool gameTimeBroadcast = false;

  // the server's weather (Rust's, wire-rules
  // weather): one per worldspace on the game clock; players hear it once
  // weatherEnabled is set. The settings' pools wait for the load order when
  // they name form descriptors (weatherPoolsApplied false until then)
  rust::Box<skymp::rules::WeatherSync> weatherSync =
    skymp::rules::new_weather_sync(120, 0);
  bool weatherEnabled = false;
  nlohmann::json weatherPools = nlohmann::json::object();
  bool weatherPoolsApplied = true;
  // the settings named changeGameMinutes: it holds every worldspace, and no
  // climate's own slot is set
  bool weatherMinutesPinned = false;
  std::chrono::steady_clock::time_point lastWeatherTick{};

  // the perks' rule (Rust's, wire-rules perks):
  // every PERK of the load order with its own conditions, read at AttachEspm
  rust::Box<skymp::rules::PerkTable> perkTable =
    skymp::rules::new_perk_table();
  bool perksEnabled = false;

  // TES3MP's rest switches: server-settings.json's
  // `rest` block, both on unless a server turns one off
  rust::Box<skymp::rules::RestSettings> restSettings =
    skymp::rules::new_rest_settings("{}");

  // the spells the server names as teleports: server-settings.json's
  // `castTeleports`
  rust::Box<skymp::rules::CastTeleports> castTeleports =
    skymp::rules::new_cast_teleports("[]");

  // the headshot rule: server-settings.json's
  // `headshot` block and every shooter's recent claimed bow hits
  rust::Box<skymp::rules::Headshots> headshots =
    skymp::rules::new_headshots("{}");

  // the scripted effects the server runs itself: server-settings.json's
  // `scriptedEffects` list
  rust::Box<skymp::rules::ScriptedEffects> scriptedEffects =
    skymp::rules::new_scripted_effects("[]");

  // the bonds: server-settings.json's
  // `bonds` list and the bonds standing between actors
  rust::Box<skymp::rules::Bonds> bonds = skymp::rules::new_bonds("[]");
  std::chrono::steady_clock::time_point lastBondsTick;
  // per caster, bumped at every bond change: a proc cast still waiting on
  // its timer when the bond ended casts nothing
  std::unordered_map<uint32_t, uint64_t> bondEpochs;

  // a teleport's look, kept from its cast for its landing (the look on other
  // screens), by the caster's
  // form id, until the jump's wait runs out (SteadyNowMs)
  struct KeptTeleportLook
  {
    PartOne::TeleportLook look;
    uint64_t untilMs = 0;
  };
  std::unordered_map<uint32_t, KeptTeleportLook> teleportLooks;

  // the globals the server keeps per player: server-settings.json's
  // `playerGlobals`
  rust::Box<skymp::rules::PlayerGlobalsList> playerGlobals =
    skymp::rules::new_player_globals("[]");

  // the quests whose stages are the world's (ADR-056): server-settings.json's
  // `sharedQuests`
  rust::Box<skymp::rules::SharedQuests> sharedQuests =
    skymp::rules::new_shared_quests("[]");
  // the retired `allowed` of the mode block (ADR-068 rung 5, read 4),
  // kept for the quest scope's measurement line alone
  std::vector<FormDesc> retiredAllowed;

  // ADR-068 rung 5: the run record's churn counter and held quests
  // (wire-rules quest_runs, runtime only), the quest scope's settings
  // (questScope, playerQuests, playerStartedQuests), the condition-read
  // variables (conditionVariables) and every player's race overlay
  // (player_own)
  rust::Box<skymp::rules::QuestRuns> questRuns =
    skymp::rules::new_quest_runs();
  // `questStoryInstances` "world" (false: "seat", the default), the
  // Story Manager's quests composed into questRuns at AttachEspm
  bool questStoryWorld = false;
  // `questPlayerAliasCause` "world" (false: "seat", the
  // default), and the game files' alias scripts, indexed at
  // AttachEspm: whether each rides player aliases alone
  bool questPlayerAliasWorld = false;
  const std::unordered_map<std::string, bool>* playerAliasScripts = nullptr;
  rust::Box<skymp::rules::QuestScope> questScope =
    skymp::rules::new_quest_scope("\"off\"", "[]", "[]");
  rust::Box<skymp::rules::ScriptVariables> scriptVariables =
    skymp::rules::new_script_variables("[]");
  rust::Box<skymp::rules::PlayerOverlays> playerOverlays =
    skymp::rules::new_player_overlays();
  // the playerGlobals setting as written, recomposed with the player class's
  // globals (playerQuestGlobals) while the scope acts
  std::string playerGlobalsJson = "[]";
  // the census's per-quest companions, parsed (each key a quest)
  std::vector<std::pair<FormDesc, std::vector<FormDesc>>> playerQuestGlobals;
  std::vector<
    std::pair<FormDesc, std::vector<std::pair<std::string, std::string>>>>
    playerQuestVariables;
  // (playerQuestCallers is keyed by the world quest whose stages it names)
  std::vector<std::pair<FormDesc, std::vector<uint16_t>>> playerQuestCallers;
  // the class measured (either mode) and composed (acting only), and the
  // stages relayed served (acting only)
  std::vector<FormDesc> questScopeMarked;
  std::vector<FormDesc> playerClassQuests;
  std::vector<std::pair<FormDesc, uint16_t>> servedStages;
  // the R1 bound's script attachments, indexed at AttachEspm (the fresh
  // review's note 3), by the class's name without case
  const std::unordered_map<
    std::string, std::vector<PartOne::ScriptAttachment>>* scriptAttachments =
    nullptr;
  // ADR-073 step 4's S6: a quest marker's causes, indexed at AttachEspm, by
  // the class's name without case
  const std::unordered_map<std::string, std::vector<PartOne::ScriptCause>>*
    scriptCauses = nullptr;
  // each leveled list's reach as a landing
  // first asked for it, by the list's form id (only lists of the game files:
  // the caller checks the form is an LVLI first), cleared at AttachEspm
  std::unordered_map<uint32_t, std::vector<uint32_t>> leveledReach;

  // the objects the server places at an accepted cast of a listed spell,
  // and every set standing (ADR-057): server-settings.json's
  // `spellPlacedObjects`; the rule is
  // Rust's. Per set its forms, by the rule's set id; per placed form its
  // caster, which every CreateActor of the form names (placedBy)
  rust::Box<skymp::rules::Placements> placements =
    skymp::rules::new_placements("[]");
  std::unordered_map<uint64_t, std::vector<uint32_t>> placedSets;
  std::unordered_map<uint32_t, uint32_t> placedCasterByForm;
  // ADR-073 decision 13, the spell channel (wire-rules created):
  // the references a seat's script created and the server's copy of each,
  // whose creator placedCasterByForm names too
  rust::Box<skymp::rules::CreatedRefs> created =
    skymp::rules::new_created_refs();

  // the server's summons (the
  // rule is Rust's, ADR-020): each live summon by its server actor, its
  // backstop (the reported time left plus 5 s) and its dispel's fade
  rust::Box<skymp::rules::Summons> summons = skymp::rules::new_summons();
  // the minions table (ADR-077; PartOne::OwnerOf), the
  // live sprint's stopgap: each live summon a player cast, by its server
  // actor, the player's actor. Written at OnSummonStart for a player's own
  // report alone, never an NPC's (the summon row's caster is
  // the reporting game's player for both, so it cannot say whose the
  // summon is), and gone at the dispel or the forget; runtime only, as the
  // summons are. A thrall's owner is its command row's (CommanderOf), which
  // OwnerOf reads beside it. Its home is the summon rule (ADR-010, ADR-020):
  // the move puts an owner on wire-rules summons.rs's row (0 for an
  // NPC's summon, which OnSummonStart's `npc` names) and the bridge's
  // SummonRow, reads OwnerOf from the live row, and deletes this table and
  // its two erases
  std::unordered_map<uint32_t, uint32_t> minionOwners;

  // ADR-068 rung 4 (the created half): a unique actor's attached
  // reference by its base (an ALUA container, noted at its attach), and the
  // created aliases whose unresolved container this world logged, once each
  std::unordered_map<uint32_t, uint32_t> uniqueActorRefs;
  std::set<std::pair<uint32_t, uint32_t>> unresolvedCreationsLogged;

  // ADR-068 rung 4 (WorldGlobal 80): the world streamer, and the users
  // it marked stale for their silence (apart from the cell hosts' marks,
  // which only a host takes)
  rust::Box<skymp::rules::WorldStreamer> worldStreamer =
    skymp::rules::new_world_streamer();
  std::unordered_set<Networking::UserId> streamerStaleUsers;
  bool worldGlobalsEnabled = false;

  // ADR-068 rung 4 (the script set): each open set's world or cell,
  // where its object is placed at its report
  std::unordered_map<uint64_t, uint32_t> scriptSetWorldOrCell;
  // the leveling table
  rust::Box<skymp::rules::LevelingTable> leveling =
    skymp::rules::new_leveling_table();
  bool levelingEnabled = false;
  std::chrono::steady_clock::time_point lastPlacementsTick;
  // the food effects that lower the needs the server keeps (the needs):
  // server-settings.json's
  // `survivalFood`, its switch and its table
  std::optional<FormDesc> survivalFoodSwitch;
  std::vector<PartOne::SurvivalFoodEffect> survivalFood;
  // the spells the server cures on every player:
  // server-settings.json's `cureSpells`
  std::vector<FormDesc> cureSpells;

  // the fights between players (ADR-023)
  rust::Box<skymp::rules::Fights> fights = skymp::rules::new_fights();
  std::chrono::steady_clock::time_point lastFightsTick;
  // the thralls told to fight their
  // commander's players' fight, by thrall: the commander, the other player
  // and when it was last told (PartOne::KeepThrallsInFight)
  struct ThrallInFight
  {
    uint32_t commander = 0;
    uint32_t opponent = 0;
    uint64_t toldMs = 0;
  };
  std::unordered_map<uint32_t, ThrallInFight> thrallsInFights;
  // ADR-077 decision 4: the members' own pairs
  // with the other side that ended while their sides' fight stood, by the
  // two players (lower id first). No game was told then; TickFights tells
  // each once at the sides' end, or when a party of the players' pair is
  // gone, and forgets the entry
  std::map<std::pair<uint32_t, uint32_t>,
           std::set<std::pair<uint32_t, uint32_t>>>
    sidesEnds;
  // ADR-077 decision 5: a minion's stray hits on the other side while
  // both sides fight one enemy, by striker and struck: the steady times of
  // the hits counted, as the engine's ExtraFriendHits holds the player's
  // hits on the actor it lives on (PartOne::CountFriendHit)
  std::map<std::pair<uint32_t, uint32_t>, std::vector<uint64_t>> friendHits;
  std::chrono::steady_clock::time_point lastJailsTick;
  // the prisoners whose game has been told its term is served since its
  // login, by form id: told once, then its own game's release
  std::unordered_set<uint32_t> jailServedTold;
  // the prisoners seen in their jail's landing cell since their arrest
  // (EscapeIfOut)
  std::unordered_set<uint32_t> jailSeen;

  // the cell host table (ADR-035) and each
  // player's last grid square (worldOrCell, floor x, floor y), so its reach
  // is recomputed only when the square moves
  rust::Box<skymp::rules::Cells> cells = skymp::rules::new_cells();
  // ADR-073 decision 6: each actor's rider as its games were last told (the
  // rider's form id, 0 for none), so a word goes out once per change
  std::unordered_map<uint32_t, uint32_t> riderTold;
  // each actor's last sit state its simulator reported (NoteSitState's lines)
  std::unordered_map<uint32_t, uint8_t> sitStates;
  // `mp host`'s note of how each cell's grant came (GetCellGrantKind): held
  // from a grant or a stop until the cell goes unhosted, so a grant while it
  // is held is a hand-off
  struct CellGrantNote
  {
    bool held = false;
    const char* kind = "none";
  };
  std::unordered_map<uint32_t, CellGrantNote> cellGrantNotes;
  // ADR-060: the actor standing again by its
  // simulator's engine for the length of ResurrectByHost's call, 0 for none:
  // the death state's listener keeps its claims through that stand-up alone
  uint32_t standingUpByHost = 0;
  // the prop owner table (ADR-058): which
  // seat simulates each physics prop, the cell's host by default
  rust::Box<skymp::rules::Props> props = skymp::rules::new_props();
  // the answers to refused prop claims and samples, by (user, prop): one
  // word a second each at most (AnswerPropWord)
  std::unordered_map<uint64_t, std::chrono::steady_clock::time_point>
    propWordsAnswered;
  // the script calls' budgets and sequences (ADR-068, wire-rules
  // natives): runtime only, every budget full and every sequence 0 at a start
  rust::Box<skymp::rules::ScriptCalls> scriptCalls =
    skymp::rules::new_script_calls();
  // the script records' release reads (ADR-068 rung 3, wire-rules
  // script_state): runtime only, no release open at a start
  rust::Box<skymp::rules::ScriptStates> scriptStates =
    skymp::rules::new_script_states();
  // each presser's accepted trigger enters it has not left (ADR-068
  // and wire-rules trigger_entry::Entries): runtime only, none open at a
  // start
  rust::Box<skymp::rules::TriggerEntries> triggerEntries =
    skymp::rules::new_trigger_entries();
  std::chrono::steady_clock::time_point lastCellsTick;
  using Square = std::tuple<uint32_t, int32_t, int32_t>;
  // one serial per login across the process: a dead-sample stamp's witness
  // names it, and a destroyed-and-recreated actor must never bring an old
  // witness back
  uint32_t loginSerial = 0;
  std::unordered_map<uint32_t, Square> lastSquareByPlayer;
  // each player's held overlay head parts
  // (HoldOwnOverlayParts), in memory, never on the change form
  std::unordered_map<uint32_t, std::vector<uint32_t>> ownOverlayParts;
  std::function<int64_t(Networking::UserId)> roundTripSource;
  // the quitting host: each connection's silence
  // and the users the table holds stale for it
  std::function<int64_t(Networking::UserId)> silenceSource;
  std::unordered_set<Networking::UserId> staleUsers;
  // the squares each player has been sent fates for (npc-fate, ADR-049)
  std::unordered_map<uint32_t, std::set<Square>> fatedSquares;
  // the follow, off by the cellFollow setting
  bool followEnabled = true;

  espm::Loader* espm = nullptr;

  std::function<void(PartOneSendTargetWrapper* sendTarget,
                     MpObjectReference* emitter, MpObjectReference* listener)>
    onSubscribe, onUnsubscribe;

  espm::CompressedFieldsCache compressedFieldsCache;

  std::shared_ptr<PacketParser> packetParser;
  std::shared_ptr<ActionListener> actionListener;

  std::shared_ptr<spdlog::logger> logger;

  std::unique_ptr<PartOneSendTargetWrapper> sendTarget;
  FakeSendTarget fakeSendTarget;

  GamemodeApi::State gamemodeApiState;
  std::vector<uint8_t> updateGamemodeDataMsg;

  std::shared_ptr<OpenSSLSigner> sslSigner; // nullptr if no private key set
  std::string sslSignerKeyAlias;            // empty string
  bool enableGamemodeDataUpdatesBroadcast = false;

  PartOne::OnActorStreamIn onActorStreamIn;
};

namespace {
// the cell host table's decisions, applied (defined below, beside
// FlipHostedFlags); a disconnect's claims need them first (ADR-060)
void ApplyHostDecisions(
  PartOne& partOne, const rust::Vec<skymp::rules::HostDecision>& decisions);

// ADR-068 rung 4: the stream words of one election, at once, never
// the deferred queue: false to the seat whose stream ends, true to the new
// streamer, each naming the election's epoch
void SendStreamWords(PartOne& partOne,
                     const skymp::rules::StreamerElection& election)
{
  if (!election.changed) {
    return;
  }
  const auto tell = [&](uint32_t actorId, bool streams) {
    if (actorId == 0) {
      return;
    }
    const auto& form = partOne.worldState.LookupFormByIdNoLoad(actorId);
    MpActor* actor = form ? form->AsActor() : nullptr;
    if (!actor ||
        partOne.serverState.UserByActor(actor) == Networking::InvalidUserId) {
      return;
    }
    WorldGlobalMessage word;
    word.epoch = election.epoch;
    word.stream = streams;
    actor->SendToUser(word, true);
  };
  tell(election.previous, false);
  tell(election.streamer, true);
  spdlog::info("[verb:world-globals] the world streamer is {:x} from epoch "
               "{} ({:x} before)",
               election.streamer, election.epoch, election.previous);
}
}

PartOne::PartOne(Networking::ISendTarget* sendTarget)
{
  Init();
  SetSendTarget(sendTarget);
}

PartOne::PartOne(std::shared_ptr<Listener> listener,
                 Networking::ISendTarget* sendTarget)
{
  Init();
  AddListener(listener);
  SetSendTarget(sendTarget);
}

PartOne::~PartOne()
{
  // worldState may depend on serverState (actorsMap), we should reset it first
  worldState.Clear();
  serverState = {};
}

void PartOne::SetSendTarget(Networking::ISendTarget* sendTarget)
{
  Networking::ISendTarget* underlyingSendTargetToSet =
    sendTarget ? sendTarget : &pImpl->fakeSendTarget;

  pImpl->sendTarget.reset(
    new PartOneSendTargetWrapper(*underlyingSendTargetToSet));
}

void PartOne::AddListener(std::shared_ptr<Listener> listener)
{
  worldState.listeners.push_back(listener);
}

bool PartOne::IsConnected(Networking::UserId userId) const
{
  return serverState.IsConnected(userId);
}

void PartOne::Tick()
{
  TickPacketHistoryPlaybacks();
  TickDeferredMessages();
  TickGameTime();
  TickWeather();
  TickFightsEverySecond();
  TickBondsEverySecond();
  TickPlacementsOften();
  TickCellHostsEverySecond();
  TickJailsEverySecond();
  worldState.Tick();
}

uint32_t PartOne::CreateActor(uint32_t formId, const NiPoint3& pos,
                              float angleZ, uint32_t cellOrWorld,
                              ProfileId profileId)
{
  if (!formId) {
    formId = worldState.GenerateFormId();
  }
  worldState.AddForm(
    std::unique_ptr<MpActor>(
      new MpActor({ pos,
                    { 0, 0, angleZ },
                    FormDesc::FromFormId(cellOrWorld, worldState.espmFiles) },
                  CreateFormCallbacks())),
    formId);
  if (profileId >= 0) {
    auto& ac = worldState.GetFormAt<MpActor>(formId);
    ac.RegisterProfileId(profileId);
  }

  return formId;
}

void PartOne::SetUserActor(Networking::UserId userId, uint32_t actorFormId)
{
  serverState.EnsureUserExists(userId);

  if (actorFormId > 0) {
    auto& actor = worldState.GetFormAt<MpActor>(actorFormId);

    if (actor.IsDisabled()) {
      std::stringstream ss;
      ss << "Actor with id " << std::hex << actorFormId << " is disabled";
      throw std::runtime_error(ss.str());
    }

    // the player's reach is recomputed at
    // its first report (the square forgotten); a user's own actor is never
    // hosted (ActionListener::ActorUpdatableBy), the "players link to each
    // other" fix of old
    pImpl->lastSquareByPlayer.erase(actor.GetFormId());
    pImpl->fatedSquares.erase(actor.GetFormId());

    // Both functions are required here, but it is NOT covered by unit tests
    // properly. If you do something wrong here, players will not be able to
    // interact with items in the same cell after reconnecting.
    actor.UnsubscribeFromAll();
    actor.RemoveFromGridAndUnsubscribeAll();

    serverState.actorsMap.Set(userId, &actor);
    // the login generation: a dead-sample stamp's witness names it, so a
    // relaunch or a reconnect is a new witness (MpActor::DeadStampGap)
    actor.SetLoginGeneration(++pImpl->loginSerial);
    // the looks a player's own engine runs on it are the
    // login's game's to name (ActionListener::OnHostedActorState's own
    // branch), so a new login starts with none recorded until its game's
    // first read
    actor.SetHostedEffects({});

    // The clock first, so the client knows the time before its own
    // CreateActor loads the save
    if (pImpl->gameTimeBroadcast) {
      pImpl->sendTarget->Send(
        userId, ToMessage(pImpl->gameClock->login(userId, UnixNowMs())), true);
    }

    // the saved look holds only head parts its race may wear.
    // RecordRaceLook with the look's own race takes every part the race's
    // list bars off the look and the stored RaceMenu look (into the stash,
    // the server's alone), so the player's own game, the record and every
    // figure of it agree from the login on: the create words below carry
    // the fitted look
    if (const auto look = actor.GetAppearance(); look && look->raceId != 0) {
      const auto fitted = RecordRaceLook(actor, look->raceId);
      if (fitted.look || fitted.preset) {
        const auto now = actor.GetAppearance();
        spdlog::info("[verb:appearance] {:x}'s look fitted to its race {:x} "
                     "at its login: {} head part(s) left of {}, its race's "
                     "list barring the rest",
                     actor.GetFormId(), look->raceId,
                     now ? now->headpartIds.size() : 0,
                     look->headpartIds.size());
      }
    }

    actor.ForceSubscriptionsUpdate();

    // the sky of the place the player stands in
    SendWeatherWord(userId);

    // the perks held and the points left
    if (pImpl->perksEnabled) {
      actor.SendPerkState();
    }

    // show the player's discovered markers
    // once its client's world is up (the first movement after this)
    actor.SetMapMarkersPending(true);

    // the early send: the
    // player's own globals go out at the login itself, not at the first
    // movement report with the other login sends. The client's service
    // holds the message until its first in-game update, which comes a few
    // seconds before the Survival Mode Creation's 5 s check; sent at the
    // first movement (4.2 s after the connect in a
    // test 2 relaunch) the restore lost that race once in two and the
    // Creation's first-login box asked again (one run sent at the login
    // won it; another run lost it).
    GetActionListener().SendPlayerGlobals(actor);

    // ADR-056 decision 3: the world's
    // quest stages follow the globals, the shared list first, then every
    // recorded stage ascending per quest
    GetActionListener().SendQuestStages(actor);

    // ADR-068 rung 4: the world's alias fills after its quest stages,
    // and its world globals after the player's own (the streamer applies
    // the serve before it re-baselines its diff)
    GetActionListener().SendAliasFills(actor);
    GetActionListener().SendWorldGlobals(actor);

    // ADR-068 rung 5: the condition-read variables'
    // watch and record after the world globals, the player's own with them
    GetActionListener().SendScriptVariables(actor);

    // the listed cure spells leave the player's game at the
    // login and every minute after (the engine's own RemoveSpell)
    GetActionListener().SendCures(actor);

    // as at a
    // test 2 relaunch: the login's record holds from the login itself, not
    // from its send at the first movement, so a fresh session's report that
    // lands first is refused instead of recorded over the player's skills
    // (a relaunch probe saw one); the client's
    // echo of the applied record ends the hold
    if (actor.GetActorValueRecord()) {
      actor.SetActorValuesLoginPending(true);
    }

    // We do the same in MpActor::ApplyChangeForm for non-player characters
    if (actor.IsDead() && !actor.IsRespawning()) {
      spdlog::info("PartOne::SetUserActor {} {:x} - respawning dead actor",
                   userId, actorFormId);
      actor.RespawnWithDelay();
    }

    // This is not currently saved client-side, so reset
    actor.SetLastAnimEvent(std::nullopt);

  } else {
    serverState.actorsMap.Erase(userId);
  }
}

uint32_t PartOne::GetUserActor(Networking::UserId userId)
{
  serverState.EnsureUserExists(userId);

  auto actor = serverState.ActorByUser(userId);
  if (!actor) {
    return 0;
  }
  return actor->GetFormId();
}

std::string PartOne::GetUserGuid(Networking::UserId userId)
{
  serverState.EnsureUserExists(userId);
  return serverState.UserGuid(userId);
}

Networking::UserId PartOne::GetUserByActor(uint32_t formId)
{
  auto& form = worldState.LookupFormById(formId);
  if (form) {
    if (auto ac = form.get()->AsActor()) {
      return serverState.UserByActor(ac);
    }
  }
  return Networking::InvalidUserId;
}

void PartOne::DestroyActor(uint32_t actorFormId)
{
  std::shared_ptr<MpActor> destroyedForm;
  worldState.DestroyForm<MpActor>(actorFormId, &destroyedForm);

  serverState.actorsMap.Erase(destroyedForm.get());
}

void PartOne::SetRaceMenuOpen(uint32_t actorFormId, bool open)
{
  auto& actor = worldState.GetFormAt<MpActor>(actorFormId);

  if (actor.IsRaceMenuOpen() == open) {
    return;
  }

  actor.SetRaceMenuOpen(open);

  auto userId = serverState.UserByActor(&actor);
  if (userId == Networking::InvalidUserId) {
    spdlog::warn(
      "PartOne::SetRaceMenuOpen {:x} - actor is not attached to any of users",
      actorFormId);
    return;
  }

  SetRaceMenuOpenMessage message;
  message.open = open;
  pImpl->sendTarget->Send(userId, message, true);
}

void PartOne::SendCustomPacket(Networking::UserId userId,
                               const std::string& jContent)
{
  CustomPacketMessage message;
  message.contentJsonDump = jContent;
  pImpl->sendTarget->Send(userId, message, true);
}

std::string PartOne::GetActorName(uint32_t actorFormId)
{
  auto& ac = worldState.GetFormAt<MpActor>(actorFormId);
  return ac.GetAppearance() ? ac.GetAppearance()->name : "Prisoner";
}

NiPoint3 PartOne::GetActorPos(uint32_t actorFormId)
{
  auto& ac = worldState.GetFormAt<MpActor>(actorFormId);
  return ac.GetPos();
}

uint32_t PartOne::GetActorCellOrWorld(uint32_t actorFormId)
{
  auto& ac = worldState.GetFormAt<MpActor>(actorFormId);
  return ac.GetCellOrWorld().ToFormId(worldState.espmFiles);
}

const std::set<uint32_t>& PartOne::GetActorsByProfileId(ProfileId profileId)
{
  return worldState.GetActorsByProfileId(profileId);
}

void PartOne::SetEnabled(uint32_t actorFormId, bool enabled)
{
  auto& ac = worldState.GetFormAt<MpActor>(actorFormId);
  enabled ? ac.Enable() : ac.Disable();
}

void PartOne::SetOnActorStreamIn(OnActorStreamIn callback)
{
  pImpl->onActorStreamIn = callback;
}

namespace {
const std::unordered_map<std::string, std::vector<PartOne::ScriptAttachment>>&
ScriptAttachmentIndexOf(WorldState& worldState);
const std::unordered_map<std::string, bool>& PlayerAliasScriptIndexOf(
  WorldState& worldState);
const std::unordered_map<std::string, std::vector<PartOne::ScriptCause>>&
ScriptCauseIndexOf(WorldState& worldState);
}

void PartOne::AttachEspm(espm::Loader* espm)
{
  pImpl->espm = espm;
  worldState.AttachEspm(espm, [this] { return CreateFormCallbacks(); });
  LoadSkillTable();
  LoadWeatherPools();
  LoadPerkTable();
  // ADR-068 rung 5: the quest scope's class needs every QUST's
  // aliases, read now that the game files are here (the settings came first)
  ComposeQuestScope();
  // and the Story Manager quests, every SMQN node's NNAMs
  ComposeStoryQuests();
  // and the R1 bound's script attachments, read here and not at a seat's
  // first call
  pImpl->scriptAttachments = &ScriptAttachmentIndexOf(worldState);
  // and ADR-073 step 4's S6: a quest marker's causes, the QUSTs', INFOs'
  // and SCENs' script attachments with their quests
  pImpl->scriptCauses = &ScriptCauseIndexOf(worldState);
  // a leveled list's reach is read again from these game files
  pImpl->leveledReach.clear();
  // and the alias scripts: which ride player aliases alone
  pImpl->playerAliasScripts = &PlayerAliasScriptIndexOf(worldState);
  size_t playerOnly = 0;
  for (const auto& entry : *pImpl->playerAliasScripts) {
    if (entry.second) {
      ++playerOnly;
    }
  }
  spdlog::info("[verb:quest-stage] the game files attach {} script class(es) "
               "to quest aliases, {} of them to player aliases alone "
               "(questPlayerAliasCause {})",
               pImpl->playerAliasScripts->size(), playerOnly,
               pImpl->questPlayerAliasWorld ? "world" : "seat");
}

bool PartOne::FlushSaves(std::chrono::milliseconds budget)
{
  const auto start = std::chrono::steady_clock::now();
  size_t requested = 0;
  const bool drained = worldState.FlushSaveStorage(budget, &requested);
  const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(
    std::chrono::steady_clock::now() - start);
  pImpl->logger->info(
    "FlushSaves - {} unsaved record(s) requested, the storage "
    "{} in {} ms",
    requested, drained ? "drained" : "NOT drained (budget)", took.count());
  return drained;
}

void PartOne::AttachSaveStorage(
  std::shared_ptr<
    Viet::ISaveStorage<MpChangeForm, FormDesc, std::vector<FormDesc>>>
    saveStorage)
{
  worldState.AttachSaveStorage(saveStorage);

  auto start = std::chrono::steady_clock::now();

  int n = 0;
  int numPlayerCharacters = 0;
  saveStorage->IterateSync([&](MpChangeForm changeForm) {
    // Do not let players become NPCs
    if (changeForm.profileId != -1 && !changeForm.isDisabled) {
      changeForm.isDisabled = true;
    }

    bool isFF = changeForm.formDesc.file.empty();

    // ADR-068 rung 4 (amendment B, read 7): a game-file reference a
    // script deleted keeps its record, deleted and disabled at its ref
    // state's sequence, so the loader attaches it by that record and every
    // seat that loads its cell is served the deletion (skipped here, the
    // files' standing copy came back after every restart); a server form's
    // deleted record is still dropped (upstream's skip: its id is reused)
    if (changeForm.isDeleted && isFF) {
      pImpl->logger->info(
        "Skipping deleted form {}, will likely overwrite at some point",
        changeForm.formDesc.ToString());
      return;
    }

    // ADR-058: a dropped item's copy is a
    // prop the record keeps across a restart, so the skip below (upstream's,
    // for items its drop deletes two minutes later anyway) holds only when
    // props do not persist (the restored ingot
    // reached neither seat, "Skipping FF item 2 (type is MISC)")
    if (isFF && !worldState.propsPersist) {
      auto baseId = changeForm.baseDesc.ToFormId(worldState.espmFiles);
      auto lookupRes = GetEspm().GetBrowser().LookupById(baseId);

      if (lookupRes.rec && espm::utils::IsItem(lookupRes.rec->GetType())) {
        pImpl->logger->info("Skipping FF item {} (type is {}), will likely "
                            "overwrite at some point",
                            changeForm.formDesc.ToString(),
                            lookupRes.rec->GetType().ToString());
        return;
      }
    }

    n++;
    worldState.LoadChangeForm(changeForm, CreateFormCallbacks());
    // ADR-057: a spell-placed
    // form never outlives the server that placed it
    SweepSpellPlacedAtLoad(changeForm);
    // ADR-073 decision 13: nor does a spell channel copy
    SweepCreatedAtLoad(changeForm);
    if (changeForm.profileId >= 0) {
      ++numPlayerCharacters;
    }

    if (n % 25 == 0) {
      pImpl->logger->info("Loaded {} ChangeForms", n);
    }
  });

  auto end = std::chrono::steady_clock::now();
  auto duration =
    std::chrono::duration_cast<std::chrono::milliseconds>(end - start);

  pImpl->logger->info("AttachSaveStorage took {} seconds and {} milliseconds, "
                      "loaded {} ChangeForms (Including {} player characters)",
                      duration.count() / 1000, duration.count() % 1000, n,
                      numPlayerCharacters);

  // the saved game-file actors
  // onto the grid now, not at the first lookup that happens to name them
  worldState.LoadDeferredActors();
}

espm::Loader& PartOne::GetEspm() const
{
  return worldState.GetEspm();
}

bool PartOne::HasEspm() const
{
  return !worldState.espmFiles.empty();
}

void PartOne::AttachLogger(std::shared_ptr<spdlog::logger> logger)
{
  pImpl->logger = logger;
  worldState.logger = logger;
}

spdlog::logger& PartOne::GetLogger()
{
  if (!pImpl->logger) {
    throw std::runtime_error("no logger attached");
  }
  return *pImpl->logger;
}

namespace {
// defined with the cell host's decisions below (FlipHostedFlags' caller)
void ApplyHostDecisions(
  PartOne& partOne, const rust::Vec<skymp::rules::HostDecision>& decisions);

class ScopedTask
{
public:
  ScopedTask(std::function<void()> f_)
    : f(f_)
  {
  }
  ~ScopedTask() { f(); }

private:
  const std::function<void()> f;
};
}

void PartOne::HandlePacket(void* partOneInstance, Networking::UserId userId,
                           Networking::PacketType packetType,
                           Networking::PacketData data, size_t length)
{
  auto this_ = reinterpret_cast<PartOne*>(partOneInstance);

  constexpr size_t kMaxSafeGuid = 1024;

  switch (packetType) {
    case Networking::PacketType::ServerSideUserConnect: {
      // Length is trustworthy here because ServerSideUserConnect contents is
      // generated by us at the server side. However, we double-check it to
      // stay protected if the mechanism changes in the future.
      if (length > kMaxSafeGuid) {
        spdlog::error(
          "PartOne::HandlePacket - ServerSideUserConnect packet with "
          "excessive length: {}, truncating",
          length);
        length = kMaxSafeGuid;
      }
      std::string guid(reinterpret_cast<const char*>(data), length);
      return this_->AddUser(userId, UserType::User, guid);
    }
    case Networking::PacketType::ServerSideUserDisconnect: {
      ScopedTask t([userId, this_] {
        if (auto actor = this_->serverState.ActorByUser(userId)) {
          // TODO: apply dependency inversion here: connection handling code
          // should not depend on animation system
          this_->animationSystem.ClearInfo(actor);
          // a departing caster's streams end with it
          this_->pImpl->spellCasts->forget(actor->GetFormId());
          // and the sets its casts placed begin their linger
          this_->pImpl->placements->caster_gone(actor->GetFormId(),
                                                SteadyNowMs());
          // and a teleport's look waiting for its landing
          this_->pImpl->teleportLooks.erase(actor->GetFormId());
          // and the trigger enters it has not left (ADR-068: a
          // leave pairs with its enter; its presence on the host's copy
          // goes with the figure), and the enters it reported or pressed
          // that waited for a grant (the C-entry)
          if (const size_t heldEntries =
                this_->pImpl->triggerEntries->forget(actor->GetFormId())) {
            spdlog::info("[verb:traps] {:x} left: {} held trigger enter(s) "
                         "of its forgotten (C-entry)",
                         actor->GetFormId(), heldEntries);
          }
          // TGM and TIM are the session's
          actor->SetGodMode(false);
          actor->SetImmortal(false);
          // and the containers it stood in let it go (a disconnect neither
          // destroys nor
          // disables the actor, so the occupant sinks never fired and the
          // chest stayed open for everyone else)
          for (auto* container : std::vector<MpObjectReference*>(
                 actor->OccupiedContainers().begin(),
                 actor->OccupiedContainers().end())) {
            spdlog::info("[verb:containers] {:x} released from {:x} by its "
                         "disconnect",
                         actor->GetFormId(), container->GetFormId());
            container->RemoveContainerOccupant(*actor);
          }
          // and the world book its game had open (break
          // 3): the next game holds no Book Menu, so its first activation of
          // that book is an open, never a take
          actor->SetOpenBook(0);
          // every cell it hosts starts its grace; the clock passes them on.
          // And its
          // claims end with a word each, a thrall's command's and a
          // dialogue's (ADR-060): the cell's simulator takes each actor
          // back, never left a puppet nobody simulates; every thrall dies
          // by the server's word first, a full one as a timed one (ADR-060
          // as amended). The decisions are applied under a try
          // that logs (the reanimate notes'
          // read-stage-125536.md 4.2): this task runs in a ScopedTask's
          // destructor, where an exception ends the process, and the
          // transport has freed the leaver's user before it runs, so a
          // direct send to the leaver threw "User with id 2 doesn't exist"
          // and terminated the server;
          // a throw now skips the decisions after it, logged, and the rest
          // of the departure below still runs
          try {
            ApplyHostDecisions(
              *this_,
              this_->pImpl->cells->gone(actor->GetFormId(), SteadyNowMs()));
          } catch (std::exception& e) {
            spdlog::error("[verb:cell-host] {:x}'s departure: a host "
                          "decision threw, the ones after it skipped: {}",
                          actor->GetFormId(), e.what());
          } catch (...) {
            spdlog::error("[verb:cell-host] {:x}'s departure: a host "
                          "decision threw, the ones after it skipped",
                          actor->GetFormId());
          }
          // and the world streamer hands its stream on (ADR-068 rung
          // 4)
          SendStreamWords(
            *this_, this_->pImpl->worldStreamer->gone(actor->GetFormId()));
          this_->pImpl->streamerStaleUsers.erase(userId);
          // and the spell channel's copies of what its scripts created go
          // with it: its game's references fell with its session (ADR-073
          // decision 13, wire-rules created)
          for (const uint32_t copy :
               this_->pImpl->created->created_forget_creator(
                 actor->GetFormId())) {
            this_->DeleteCreatedCopy(copy, "its creator left");
          }
          // and its live props return to their cells' hosts, each with the
          // word, player 0 (A7: the return
          // is a word, never a silent lapse)
          for (const auto& r :
               this_->pImpl->props->props_gone(actor->GetFormId())) {
            const auto told =
              this_->SendPropOwnerWord(r.refr, 0, r.epoch, actor->GetFormId());
            spdlog::info("[verb:prop-physics] prop {:x}: its simulator {:x} "
                         "left; the host's again at epoch {}; the word to {} "
                         "listener(s)",
                         r.refr, actor->GetFormId(), r.epoch, told);
          }
          // and its own body's row, which another
          // player's grip may hold (ADR-063 as amended): ended,
          // so its game's next knock claims it afresh at its return (the
          // row otherwise stayed the gripper's,
          // grabbed, and refused the returning player's own knock E_PROP_HELD)
          if (const uint32_t ownBody = actor->GetFormId();
              this_->PropLiveOwner(*actor) != 0) {
            const uint32_t epoch = this_->pImpl->props->prop_ended(ownBody);
            const auto told =
              this_->SendPropOwnerWord(ownBody, 0, epoch, ownBody);
            spdlog::info("[verb:prop-physics] prop {:x}: its own player left "
                         "while its row was live; ended at epoch {}; the word "
                         "to {} listener(s)",
                         ownBody, epoch, told);
          }
          // and the sightings it held for a grant that never came (finding
          // 66's hold)
          this_->ForgetHeldSightings(actor->GetFormId());
          // and the move orders its copies were given, so the load block of
          // its next login meets the first five again
          this_->ForgetCopyMoveOrders(actor->GetFormId());
          this_->pImpl->lastSquareByPlayer.erase(actor->GetFormId());
          this_->pImpl->fatedSquares.erase(actor->GetFormId());
          // ADR-068 rung 5: its quest words' churn counters go, and
          // its race overlay ends with the connection (a relaunch
          // mid-form logs in as its own race)
          this_->pImpl->questRuns->quest_runs_gone(actor->GetFormId());
          // its held overlay head parts end with the
          // connection; its own game reports them again after its login
          if (this_->EndOwnOverlayParts(actor->GetFormId())) {
            spdlog::info("[verb:appearance] {:x}'s held overlay head parts "
                         "ended at its disconnect, its record's look "
                         "stands",
                         actor->GetFormId());
          }
          const auto overlay =
            this_->pImpl->playerOverlays->player_overlay_gone(
              actor->GetFormId());
          if (overlay.open) {
            spdlog::info("[verb:quest-stage] {:x}'s race overlay {:x} ended "
                         "at its disconnect: {} spell(s), {} shout(s), {} "
                         "item(s) off its figure, its record's race {:x} "
                         "stands",
                         actor->GetFormId(), overlay.race,
                         overlay.spells.size(), overlay.shouts.size(),
                         overlay.items.size(), overlay.base);
          }
        }
        this_->pImpl->staleUsers.erase(userId);
        this_->serverState.Disconnect(userId);
        this_->serverState.disconnectingUserId = Networking::InvalidUserId;
        this_->pImpl->gameClock->forget(userId);
        this_->pImpl->weatherSync->forget(userId);
      });

      this_->serverState.disconnectingUserId = userId;
      for (auto& listener : this_->worldState.listeners)
        listener->OnDisconnect(userId);
      return;
    }
    case Networking::PacketType::Message:
      return this_->HandleMessagePacket(userId, data, length);
    default:
      spdlog::error("PartOne::HandlePacket - unexpected PacketType: {}",
                    static_cast<int>(packetType));
  }
}

PartOneSendTargetWrapper& PartOne::GetSendTarget() const
{
  if (!pImpl->sendTarget) {
    throw std::runtime_error("No send target found");
  }
  return *pImpl->sendTarget;
}

void PartOne::NotifyGamemodeApiStateChanged(
  const GamemodeApi::State& newState) noexcept
{
  UpdateGameModeDataMessage msg;

  msg.eventSources.reserve(newState.createdEventSources.size());
  msg.updateOwnerFunctions.reserve(newState.createdProperties.size());
  msg.updateNeighborFunctions.reserve(newState.createdProperties.size());

  for (auto [eventName, eventSourceInfo] : newState.createdEventSources) {
    msg.eventSources.push_back(
      { eventName, SignJavaScriptSources(eventSourceInfo.functionBody) });
  }

  for (auto [propertyName, propertyInfo] : newState.createdProperties) {
    GamemodeValuePair updateOwnerFunctionsEntry;
    updateOwnerFunctionsEntry.name = propertyName;
    updateOwnerFunctionsEntry.content = SignJavaScriptSources(
      propertyInfo.isVisibleByOwner ? propertyInfo.updateOwner : "");
    msg.updateOwnerFunctions.push_back(updateOwnerFunctionsEntry);

    //  From docs: isVisibleByNeighbors considered to be always false for
    //  properties with `isVisibleByOwner == false`, in that case, actual
    //  flag value is ignored.

    const bool actuallyVisibleByNeighbor =
      propertyInfo.isVisibleByNeighbors && propertyInfo.isVisibleByOwner;

    GamemodeValuePair updateNeighborFunctionsEntry;
    updateNeighborFunctionsEntry.name = propertyName;
    updateNeighborFunctionsEntry.content = SignJavaScriptSources(
      actuallyVisibleByNeighbor ? propertyInfo.updateNeighbor : "");
    msg.updateNeighborFunctions.push_back(updateNeighborFunctionsEntry);
  }

  std::string stream;
  GetMessageSerializerInstance().Serialize(msg, stream);

  if (pImpl->enableGamemodeDataUpdatesBroadcast) {
    spdlog::info("PartOne::NotifyGamemodeApiStateChanged - sending gamemode "
                 "data update to all connected users");
    auto& currentSendTarget = GetSendTarget();
    for (size_t i = 0, n = serverState.maxConnectedId; i <= n; ++i) {
      Networking::UserId userId = static_cast<Networking::UserId>(i);
      if (serverState.IsConnected(userId)) {
        currentSendTarget.Send(
          userId, reinterpret_cast<Networking::PacketData>(stream.data()),
          stream.size(), true);
      }
    }
  } else {
    // Intentionally skipped to avoid client instability. See
    // 'enableGamemodeDataUpdatesBroadcast' in server docs.
    spdlog::info("PartOne::NotifyGamemodeApiStateChanged - skipping gamemode "
                 "data update send, clientside hot-reload is disabled");
  }

  pImpl->gamemodeApiState = newState;
  pImpl->updateGamemodeDataMsg.resize(stream.size());
  std::copy(stream.data(), stream.data() + stream.size(),
            pImpl->updateGamemodeDataMsg.begin());
}

void PartOne::SetPrivateKey(const std::string& keyAlias,
                            const std::string& pkeyPem)
{
  auto pkey = std::make_shared<OpenSSLPrivateKey>(pkeyPem);
  pImpl->sslSigner = std::make_shared<OpenSSLSigner>(pkey);
  pImpl->sslSignerKeyAlias = keyAlias;
}

void PartOne::EnableGamemodeDataUpdatesBroadcast(bool enable)
{
  pImpl->enableGamemodeDataUpdatesBroadcast = enable;
}

std::string PartOne::SignJavaScriptSources(const std::string& src) const
{
  if (src.empty()) {
    return src;
  }

  if (!pImpl->sslSigner) {
    return src + "\n// skymp:sig:n/a";
  }

  std::string signature = pImpl->sslSigner->SignB64(
    reinterpret_cast<const unsigned char*>(src.c_str()), src.length());
  return src +
    fmt::format("\n// skymp:sig:y:CPP{}:{}", pImpl->sslSignerKeyAlias,
                signature);
}

void PartOne::SetPacketHistoryRecording(Networking::UserId userId, bool enable)
{
  if (userId < serverState.userInfo.size() && serverState.userInfo[userId]) {
    if (!serverState.userInfo[userId]->packetHistoryStartTime) {
      serverState.userInfo[userId]->packetHistoryStartTime =
        std::chrono::steady_clock::now();
    }
    serverState.userInfo[userId]->isPacketHistoryRecording = enable;
  } else {
    throw std::runtime_error("Invalid user id " + std::to_string(userId));
  }
}

PacketHistory PartOne::GetPacketHistory(Networking::UserId userId)
{
  if (userId < serverState.userInfo.size() && serverState.userInfo[userId]) {
    return serverState.userInfo[userId]->packetHistory;
  } else {
    throw std::runtime_error("Invalid user id " + std::to_string(userId));
  }
}

void PartOne::ClearPacketHistory(Networking::UserId userId)
{
  if (userId < serverState.userInfo.size() && serverState.userInfo[userId]) {
    serverState.userInfo[userId]->packetHistory = std::move(PacketHistory{});
    serverState.userInfo[userId]->packetHistoryStartTime = std::nullopt;
  } else {
    throw std::runtime_error("Invalid user id " + std::to_string(userId));
  }
}

void PartOne::RequestPacketHistoryPlayback(Networking::UserId userId,
                                           const PacketHistory& history)
{
  if (userId < serverState.userInfo.size() && serverState.userInfo[userId]) {
    serverState.requestedPlaybacks[userId] =
      Playback{ history, std::chrono::steady_clock::now() };
  } else {
    throw std::runtime_error("Invalid user id " + std::to_string(userId));
  }
}

FormCallbacks PartOne::CreateFormCallbacks()
{
  auto st = &serverState;

  FormCallbacks::SubscribeCallback
    subscribe =
      [this](MpObjectReference* emitter, MpObjectReference* listener) {
        return pImpl->onSubscribe(pImpl->sendTarget.get(), emitter, listener);
      },
    unsubscribe = [this](MpObjectReference* emitter,
                         MpObjectReference* listener) {
      return pImpl->onUnsubscribe(pImpl->sendTarget.get(), emitter, listener);
    };

  FormCallbacks::SendToUserFn sendToUser =
    [this, st](MpActor* actor, const IMessageBase& message, bool reliable) {
      std::string stream;
      GetMessageSerializerInstance().Serialize(message, stream);

      auto targetuserId = st->UserByActor(actor);
      if (targetuserId != Networking::InvalidUserId &&
          st->disconnectingUserId != targetuserId) {
        pImpl->sendTarget->Send(
          targetuserId,
          reinterpret_cast<Networking::PacketData>(stream.data()),
          stream.size(), reliable);
      }
    };

  FormCallbacks::SendToUserDeferredFn sendToUserDeferred =
    [this, st](MpActor* actor, const IMessageBase& message, bool reliable,
               int deferredChannelId, bool overwritePreviousChannelMessages) {
      std::string stream;
      GetMessageSerializerInstance().Serialize(message, stream);

      if (deferredChannelId < 0 || deferredChannelId >= 100) {
        return spdlog::error(
          "sendToUserDeferred - invalid deferredChannelId {}",
          deferredChannelId);
      }

      auto targetuserId = st->UserByActor(actor);
      if (targetuserId == Networking::InvalidUserId ||
          st->disconnectingUserId == targetuserId) {
        // It's ok, it happens
        return;
      }

      auto& userInfo = st->userInfo[targetuserId];
      if (!userInfo) {
        return spdlog::error("sendToUserDeferred - null userInfo for user {}",
                             targetuserId);
      }

      DeferredMessage deferredMessage;
      deferredMessage.packetData = {
        reinterpret_cast<const Networking::PacketData>(stream.data()),
        reinterpret_cast<const Networking::PacketData>(stream.data()) +
          stream.size()
      };
      deferredMessage.packetReliable = reliable;
      deferredMessage.actorIdExpected = actor->GetFormId();

      if (userInfo->deferredChannels.size() <= deferredChannelId) {
        userInfo->deferredChannels.resize(deferredChannelId + 1);
      }

      if (overwritePreviousChannelMessages) {
        userInfo->deferredChannels[deferredChannelId] = { deferredMessage };
      } else {
        userInfo->deferredChannels[deferredChannelId].push_back(
          deferredMessage);
      }
    };

  FormCallbacks::GetUserIdFn getUserId =
    [this, st](MpActor* actor) -> Networking::UserId {
    return st->UserByActor(actor);
  };

  return { subscribe, unsubscribe, sendToUser, sendToUserDeferred, getUserId };
}

ActionListener& PartOne::GetActionListener()
{
  InitActionListener();
  return *pImpl->actionListener;
}

const std::vector<std::shared_ptr<PartOne::Listener>>& PartOne::GetListeners()
  const
{
  return worldState.listeners;
}

std::vector<PartOne::Message>& PartOne::Messages()
{
  return pImpl->fakeSendTarget.messages;
}

namespace {
// ADR-068 rungs 3: a reference's records served to one
// listener's game on the ordered channel, at once, behind the reference's
// create word and, for a primitive (a trigger the loader keeps as one, which
// gets no create word), at its new subscription (step 53: the Temple's
// setStage trigger 0x3ac73, disabled
// with refStateSeq 1, reached no late joiner); `when` ends each line.
// - Its recorded destruction (a spent tripwire, an oil lamp's fallen stage)
//   and its recorded ref state (its owner's Enable, Disable or Delete, or the
//   server's own: disabled and deleted with the object's sequence, an
//   actor's too), served, in one word, so the late seat applies the record
//   without replaying the firing; the word goes before ScriptStateApply,
//   whose sequence can be older (the receiver's served word raises nothing).
// - Its scripts' record, with the sequence and the view they were taken at,
//   to a game that does not host its cell (the host's engine runs the
//   scripts; a new host hears the record ahead of its grant instead,
//   ApplyHostDecisions), its sequence seeding the object's first
//   (ScriptCalls::seed, a max). After a restart each record is the saved one
void ServeReferenceRecords(PartOne& partOne,
                           PartOneSendTargetWrapper* sendTarget,
                           Networking::UserId listenerUserId,
                           MpObjectReference& emitter, MpActor& listener,
                           const char* when)
{
  MpActor* emitterAsActor = emitter.AsActor();
  const auto destruction = emitterAsActor
    ? std::optional<MpChangeFormREFR::Destruction>()
    : emitter.GetDestruction();
  const auto refStateSeq = emitter.GetRefStateSeq();
  if (destruction || refStateSeq) {
    DestructionStageMessage served;
    served.refr = emitter.GetFormId();
    if (destruction) {
      served.stage = destruction->stage;
      served.destroyed = destruction->destroyed;
    }
    if (refStateSeq) {
      served.disabled = partOne.DisabledFor(emitter, listener);
      served.deleted = emitter.IsDeleted();
      served.seq = *refStateSeq;
    }
    served.served = true;
    sendTarget->Send(listenerUserId, served, true);
    if (destruction) {
      spdlog::info("[verb:traps] {:x}'s record (stage {}, destroyed {}) "
                   "served to {:x} {}",
                   emitter.GetFormId(), static_cast<int>(destruction->stage),
                   destruction->destroyed, listener.GetFormId(), when);
    }
    if (refStateSeq) {
      spdlog::info("[verb:scripts] ref state {:x} (disabled {}, deleted {}, "
                   "seq {}) served to {:x} {}",
                   emitter.GetFormId(), *served.disabled, emitter.IsDeleted(),
                   *refStateSeq, listener.GetFormId(), when);
    }
  }
  if (!emitterAsActor && emitter.GetScriptState()) {
    const auto cell = partOne.worldState.CellOf(emitter);
    const auto host =
      cell ? partOne.GetCellHost(*cell) : skymp::rules::CellHost{};
    ScriptStateApplyMessage apply;
    if ((!host.hosted || host.player != listener.GetFormId()) &&
        emitter.BuildScriptStateApply(apply)) {
      partOne.GetScriptCalls().seed(apply.formId, apply.seq);
      sendTarget->Send(listenerUserId, apply, true);
      // the graph variables served with it
      spdlog::info("[verb:scripts] script state {:x} served to {:x} {}: {} "
                   "script(s), seq {}, view '{}', {} graph variable(s)",
                   apply.formId, listener.GetFormId(), when,
                   apply.scripts.size(), apply.seq, apply.event.value_or(""),
                   apply.graphVars ? apply.graphVars->size() : 0);
    }
  }
}
}

void PartOne::Init()
{
  pImpl.reset(new Impl);
  pImpl->logger.reset(new spdlog::logger{ "empty logger" });

  worldState.gameTime = [this] { return GetGameTime(); };
  worldState.fightBetween = [this](uint32_t a, uint32_t b) {
    return pImpl->fights->between(a, b);
  };
  // and who simulates an actor where it stands: the host, or its follower
  // in a cell nobody hosts; the word, the routing and the
  // sighting gate read this one
  worldState.simulatorOf = [this](uint32_t actor, uint32_t cell) {
    return pImpl->cells->simulator_of(actor, cell);
  };
  // physics rung 3: and who streams a
  // prop's live row, so a body flown past its owner's grid squares keeps the
  // owner's subscription, and the owner's walk keeps the body's
  worldState.propLiveOwnerOf = [this](uint32_t refr) {
    return pImpl->props->prop_live_owner(refr);
  };
  worldState.propHeldOf = [this](uint32_t refr) {
    return pImpl->props->prop_held(refr);
  };
  // physics rung 5a (ADR-071 decision 5): and a body's row, the prop
  // table's, from its death to its stand-up, so the one owner table names
  // whose samples move a corpse
  worldState.bodyWord = [this](const MpActor& body, WorldState::BodyWord word,
                               uint32_t simulator,
                               uint64_t nowMs) -> uint32_t {
    // physics rung 5: only a body that can be a prop is
    // worded, a dead game-file actor no player plays (ActionListener's
    // PropKindOf Body); a server-made one (a summon, a placed copy) keeps its
    // row unsaid, as before rung 5, since no seat may claim or stream it (T2
    // reads the summon's and the thralls' words as difftest's
    // undeclared divergences)
    const bool prop = body.GetFormId() < 0xff000000 &&
      body.GetUserId() == Networking::InvalidUserId;
    switch (word) {
      case WorldState::BodyWord::Died: {
        // physics rung 5: the death's row is worded as
        // a grant (the simulator by id, or player 0 for nobody), so the seat
        // whose settle window ends on its clock with the row still its own
        // streams a later wake at the epoch the row stands at
        const uint32_t epoch = BodyDied(body, simulator, nowMs);
        if (prop && epoch != 0) {
          SendPropOwnerWord(body.GetFormId(), PropLiveOwner(body), epoch);
        }
        return epoch;
      }
      case WorldState::BodyWord::Rested: {
        // physics rung 5: the rest's return is worded
        // as any prop's (player 0, the host by default), so every seat holds
        // the body's epoch for a later wake or claim; 5a's rest went unsaid,
        // and a host's wake after it named a stale epoch
        const uint32_t epoch = BodyRested(body);
        if (prop && epoch != 0) {
          SendPropOwnerWord(body.GetFormId(), 0, epoch);
        }
        return epoch;
      }
      case WorldState::BodyWord::Ended:
        return BodyEnded(body);
    }
    return 0;
  };
  // the skill table's cost of a level, for a
  // server set of a skill (MpActor::SetActorValueBaseByServer moves the
  // progress entry with the base)
  worldState.skillLevelCost = [this](uint8_t skillAv, uint8_t level) {
    return SkillLevelCost(skillAv, level);
  };
  // and a skill book's level (ReadBookEvent's skill branch): the increment
  // is the server's
  worldState.applySkillBook = [this](MpActor& actor, uint8_t skillAv,
                                     bool sendRecord) {
    return ApplySkillBook(actor, skillAv, sendRecord);
  };
  // and an NPC's door (its simulator's, a hand-off pass through one since
  // ADR-047's note; the arrival): the crossing judged by the move
  // verdict for the game that reported it, before that game's engine walks
  // it. A door walk asks for its simulator; the arrival for a game that does
  // not simulate it, which the judge accepts only while nobody does and the
  // far side is that game's own cell (cells.rs judge)
  worldState.npcDoorVerdict = [this](const MpActor& sender, MpActor& actor,
                                     uint32_t destWorldOrCell,
                                     const NiPoint3& destPos) {
    // a judgment, not a move: nothing recorded until the host's report
    // (a follow removed at the exit
    // door before the host lookup, hence a false "no host")
    const bool passes = WouldMoveActor(sender, actor, destWorldOrCell,
                                       destPos) != MoveVerdict::Refuse;
    if (!passes) {
      // what the judge read: the reporting game, the walker's cell and its
      // simulator there, the far side's cell and its host (0 for none)
      const auto origin = worldState.CellOf(actor);
      const auto dest = worldState.CellOf(destWorldOrCell, destPos);
      spdlog::info(
        "PartOne - npc-handoff: door verdict for {:x} reported by {:x}: from "
        "cell {:x} (its simulator {:x}) to cell {:x} (its host {:x}); "
        "refused",
        actor.GetFormId(), sender.GetFormId(), origin.value_or(0),
        origin ? pImpl->cells->simulator_of(actor.GetFormId(), *origin) : 0u,
        dest.value_or(0), dest ? GetCellHost(*dest).player : 0u);
    }
    return passes;
  };
  // and a player's door: its thralls go through with it
  worldState.commanderDoor =
    [this](MpActor& commander, uint32_t door, uint32_t fromWorldOrCell,
           const NiPoint3& fromPos, uint32_t destWorldOrCell,
           const NiPoint3& destPos, const NiPoint3& destRot) {
      TakeThrallsThroughDoor(commander, door, fromWorldOrCell, fromPos,
                             destWorldOrCell, destPos, destRot);
    };
  // and a container's record as one game is sent it: a hold's
  // belongings chest names that game's own stacks as its own player's
  worldState.containerViewFor = [this](const MpObjectReference& container,
                                       const MpActor& viewer) {
    return BelongingsChestView(container, viewer);
  };
  // ADR-068 rung 4 (amendment B, read 8): the quest aliases' created
  // items a reference holds, put in at its attach, before its create word
  worldState.onAttach = [this](MpObjectReference& refr) {
    AddCreatedItems(refr);
  };
  // ADR-068 rung 4: the object's sequence now, which a game-file world
  // object's Enable or Disable stamps as its recorded ref state
  worldState.objectSeqOf = [this](uint32_t refrId) {
    return GetScriptCalls().seq_of(refrId);
  };
  // ADR-049 decision 2: a fate rolled anew
  // at a respawn goes to every user and the fate pass at a player's square
  // change, ahead of the grid's own loader (decision 3's "ahead of the
  // engine" begins with ahead of ours)
  worldState.onSquareChange = [this](MpActor& actor) {
    if (serverState.UserByActor(&actor) == Networking::InvalidUserId) {
      return;
    }
    SendFates(actor, actor.GetCellOrWorld().ToFormId(worldState.espmFiles),
              actor.GetPos());
  };
  // ADR-068 rung 4: a
  // primitive's new subscription, which sends no create word, serves the
  // reference's records as a create word carries them
  worldState.onPrimitiveSubscribe = [this](MpObjectReference& primitive,
                                           MpActor& listener) {
    const auto userId = serverState.UserByActor(&listener);
    if (userId == Networking::InvalidUserId) {
      return;
    }
    ServeReferenceRecords(*this, pImpl->sendTarget.get(), userId, primitive,
                          listener, "at its subscribe (a primitive)");
  };
  // a
  // game's first sight of a game-file actor nothing rolled yet rolls it, at
  // that game's level, ahead of the create word: the npc-puppet sighting's
  // move of an indoor record into a square the host's pass had fated
  // (Faendal 0x1348c and nine more in one run, served empty, every
  // worn piece of the host's first report refused, E_EQUIP_REFUSED), a
  // script's MoveTo, a lookup's load, a login's grid
  worldState.onActorSubscribe = [this](MpActor& actor, MpActor& listener) {
    if (serverState.UserByActor(&listener) == Networking::InvalidUserId) {
      return;
    }
    // the roll's loader: the game hosting the actor's cell when one does
    // (its engine runs the actor; the sighting's reporter), else the game
    // it is served to, the first with a user in the subscribe loop's order
    MpActor* host = worldState.HostOf(actor);
    MpActor& loader =
      host && serverState.UserByActor(host) != Networking::InvalidUserId
      ? *host
      : listener;
    try {
      EnsureFated(actor, loader);
    } catch (const std::exception& e) {
      // a roll that throws never unwinds the subscribe it runs in (a login's
      // ForceSubscriptionsUpdate, SetUserActor's sends behind it): the actor
      // is served as the roll left it, unrolled, one line per actor
      static std::unordered_set<uint32_t> warned;
      if (warned.insert(actor.GetFormId()).second) {
        spdlog::error("PartOne - npc-fate: {:x}'s roll at its create word "
                      "to {:x} threw, the actor served unrolled: {}",
                      actor.GetFormId(), listener.GetFormId(), e.what());
      }
    }
    // ADR-060's return: a full thrall
    // served to its caster's game after that game reported the thrall's
    // cell loaded (the engine's 5x5 runs ahead of the server's 3x3, so the
    // load met no emitter) is commanded by it again here, ahead of the
    // create word, which then names the caster the simulator; the word
    // reaches the games already listening. Under the same rule as the roll:
    // a throw never unwinds the subscribe. Since ADR-060's amendment of
    // departures, no thrall outlives its caster's session, so the return
    // finds none; it stays until the chaff pass
    if (actor.HasRunningEffects()) {
      try {
        ReturnThralls(listener, { &actor });
      } catch (const std::exception& e) {
        spdlog::error("[verb:npc-fate] {:x}'s return to {:x} at its create "
                      "word threw: {}",
                      actor.GetFormId(), listener.GetFormId(), e.what());
      }
    }
  };
  worldState.onDeathState = [this](MpActor& actor, bool isDead) {
    OnDeathState(actor, isDead);
  };
  worldState.respawnPointOf = [this](MpActor& actor) {
    return JailRespawnPoint(actor);
  };
  worldState.onDying = [this](MpActor& actor) { NoteJailDeath(actor); };
  worldState.onActorFate = [this](MpActor& actor) {
    ActorFateMessage msg;
    msg.fates.push_back(FateOf(worldState, actor));
    for (size_t i = 0, n = serverState.maxConnectedId; i <= n; ++i) {
      const auto userId = static_cast<Networking::UserId>(i);
      if (serverState.ActorByUser(userId)) {
        GetSendTarget().Send(userId, msg, true);
      }
    }
  };
  // ADR-049: a placed leveled item rolled anew (its cell's reset) goes to
  // every user, as an actor's respawned fate does
  worldState.onPlacementFate = [this](MpObjectReference& ref) {
    if (!ref.GetLeveledPick()) {
      return;
    }
    ActorFateMessage msg;
    msg.fates.push_back(PlacementFateOf(ref));
    size_t told = 0;
    for (size_t i = 0, n = serverState.maxConnectedId; i <= n; ++i) {
      const auto userId = static_cast<Networking::UserId>(i);
      if (serverState.ActorByUser(userId)) {
        GetSendTarget().Send(userId, msg, true);
        ++told;
      }
    }
    spdlog::info("PartOne - npc-fate: {:x}'s new roll {:x} sent to {} "
                 "game(s)",
                 ref.GetFormId(), msg.fates.front().baseId, told);
  };
  // ADR-050 decision 3: a server-made NPC's roll at its
  // placement, at the level the rule gives the placer (a player's console
  // or the gamemode's reference), else the first player online, else 1
  worldState.fateRollLevelAt = [this](MpObjectReference& at) -> uint16_t {
    MpActor* loader = at.AsActor();
    if (!loader ||
        serverState.UserByActor(loader) == Networking::InvalidUserId) {
      loader = nullptr;
      for (Networking::UserId userId = 0; userId <= serverState.maxConnectedId;
           ++userId) {
        if (MpActor* actor = serverState.ActorByUser(userId)) {
          loader = actor;
          break;
        }
      }
    }
    if (!loader) {
      return 1;
    }
    const NiPoint3& pos = at.GetPos();
    return FateRollLevel(
      *loader, at.GetCellOrWorld().ToFormId(worldState.espmFiles),
      static_cast<int16_t>(pos.x / 4096), static_cast<int16_t>(pos.y / 4096));
  };
  worldState.cellHostOf = [this](uint32_t cell) {
    const auto host = pImpl->cells->host_of(cell);
    return host.hosted ? host.player : 0u;
  };
  worldState.cellLoadersOf = [this](uint32_t cell) {
    return GetCellLoaders(cell);
  };

  pImpl->onSubscribe = [this](PartOneSendTargetWrapper* sendTarget,
                              MpObjectReference* emitter,
                              MpObjectReference* listener) {
    if (!emitter) {
      throw std::runtime_error("nullptr emitter in onSubscribe");
    }

    MpActor* listenerAsActor = listener->AsActor();
    if (!listenerAsActor) {
      return;
    }

    auto listenerUserId = serverState.UserByActor(listenerAsActor);
    if (listenerUserId == Networking::InvalidUserId) {
      return;
    }

    auto& emitterPos = emitter->GetPos();
    auto& emitterRot = emitter->GetAngle();

    bool isMe = emitter == listener;

    MpActor* emitterAsActor = emitter->AsActor();

    CreateActorMessage message;

    std::string jAnimation;

    if (emitterAsActor) {
      auto appearance = emitterAsActor->GetAppearance();
      message.appearance = appearance
        ? std::optional<Appearance>(*appearance)
        : std::optional<Appearance>(std::nullopt);
      if (pImpl->onActorStreamIn) {
        pImpl->onActorStreamIn(*emitterAsActor, *listener, message);
      }
    }

    if (emitterAsActor) {
      message.equipment = emitterAsActor->GetEquipment();
    }

    if (emitterAsActor) {
      message.animation = emitterAsActor->GetLastAnimEvent();
    }

    // an actor from the game files travels
    // under its own form id (the client binds the engine's own reference
    // and runs it or puppets it by the cell's grant); upstream's
    // id + 0x100000000 made the client place a copy of its base
    message.refrId = emitter->GetFormId();

    if (emitter->GetBaseId() != 0x00000000 &&
        emitter->GetBaseId() != 0x00000007) {
      message.baseId = emitter->GetBaseId();
    }

    if (emitterAsActor && emitterAsActor->IsDead()) {
      message.isDead = true;
    }

    const bool isOwner = emitter == listener;

    auto mode = VisitPropertiesMode::OnlyPublic;
    if (isOwner) {
      mode = VisitPropertiesMode::All;
    }

    emitter->VisitProperties(message, mode);
    // a container's record as this listener's game is sent it
    // (MpObjectReference::InventoryFor): a hold's belongings chest names
    // the listener's own stacks as its own player's
    if (message.props.inventory && worldState.containerViewFor) {
      if (auto view =
            worldState.containerViewFor(*emitter, *listenerAsActor)) {
        message.props.inventory = std::move(*view);
      }
    }

    auto isFilteredOut = [&](const CustomPropsEntry& customPropsEntry) {
      auto it = pImpl->gamemodeApiState.createdProperties.find(
        customPropsEntry.propName);
      if (it != pImpl->gamemodeApiState.createdProperties.end()) {
        if (!it->second.isVisibleByOwner) {
          //  From docs: isVisibleByNeighbors is considered to be always
          //  false for properties with `isVisibleByOwner == false`, in
          //  that case, actual flag value is ignored.
          return true;
        }
        if (!it->second.isVisibleByNeighbors && !isOwner) {
          return true;
        }
      }
      return false;
    };

    message.customPropsJsonDumps.erase(
      std::remove_if(message.customPropsJsonDumps.begin(),
                     message.customPropsJsonDumps.end(), isFilteredOut),
      message.customPropsJsonDumps.end());

    const bool hasUser = emitterAsActor &&
      serverState.UserByActor(emitterAsActor) != Networking::InvalidUserId;

    // ADR-045 point 2, as revised:
    // a player's figure is always hosted by other;
    // every other actor, a server-made copy (a 0xff id) and an actor from
    // the game files under its own id alike, is hosted by other unless
    // this listener hosts its cell. The server's word, explicit either
    // way: the client cannot derive a persistent reference's exterior cell
    // (Papyrus GetParentCell answers the worldspace's persistent cell), so
    // Riverwood's named residents stayed puppets on their host while the
    // grant's cell walk promoted only the cell's own references. The client
    // binds an engine reference
    // to a game-file actor's model, so the flag under the raw id reaches
    // it now.
    const bool fromGameFiles =
      emitterAsActor && emitter->GetFormId() < 0xff000000;
    if (emitterAsActor) {
      message.props.isHostedByOther =
        hasUser || worldState.HostOf(*emitter) != listener;
    }

    uint32_t worldOrCell =
      emitter->GetCellOrWorld().ToFormId(worldState.espmFiles);

    // See 'perf: improve game framerate #1186'
    // Client needs to know if it is DOOR or not; see
    // the test below; and whether an engine reference is an actor (NPC_),
    // which it binds a view to instead of placing a copy
    if (const std::string& baseType = emitter->GetBaseType();
        baseType == "DOOR" || (fromGameFiles && baseType == "NPC_")) {
      message.baseRecordType = baseType;
    }

    // ADR-057: a form the server
    // placed at a caster's accepted cast names the caster and its base's
    // type (MSTT or ACTI; the validator holds the pair), so the caster's own
    // game skips it while its cast runs and every other game places it
    if (const auto placed =
          pImpl->placedCasterByForm.find(emitter->GetFormId());
        placed != pImpl->placedCasterByForm.end()) {
      message.props.placedBy = placed->second;
      message.baseRecordType = emitter->GetBaseType();
    }

    // the summon's bind, its
    // caster alone: the engine reference the caster's own game holds, so
    // its view binds the engine's own summon instead of placing a copy
    // (the client's FormView); every other listener's word carries none
    // and its copy is a puppet
    if (emitterAsActor) {
      const uint32_t ownLocal = pImpl->summons->summon_own_local(
        emitter->GetFormId(), listener->GetFormId());
      if (ownLocal != 0) {
        message.props.ownLocal = ownLocal;
        message.baseRecordType = emitter->GetBaseType();
        // the bind's word says the caster simulates it, whatever grant
        // stands on its cell (the design: isHostedByOther false, so the
        // caster's view is a hosted actor's, its AI on)
        message.props.isHostedByOther = false;
      } else if (const uint32_t summonEffect = pImpl->summons->summon_effect(
                   emitter->GetFormId(), listener->GetFormId(), SteadyNowMs());
                 summonEffect != 0) {
        // every other
        // listener's word, while the summon arrives (wire-rules summons
        // ARRIVAL_WORD_MS), names the summon effect, so that game's copy
        // plays the effect's own hit-effect art where the caster's engine
        // draws its SummonPlacementEffect (the client's FormView)
        message.props.summonEffect = summonEffect;
        message.baseRecordType = emitter->GetBaseType();
      }
    }

    // ADR-068 rung 5: another player's figure wears that
    // player's race overlay, which never touches its change form
    // wire-rules actor_looks: an actor's kept looks ride its
    // create word to every seat but its own player's and its simulator's,
    // so a watcher whose subscription begins after the calls draws them
    if (emitterAsActor && !isMe) {
      if (auto looks = LooksServedTo(*emitterAsActor, *listenerAsActor);
          !looks.empty()) {
        message.props.looks = std::move(looks);
      }
    }

    if (hasUser && !isMe) {
      message.props.overlay = PlayerOverlayOf(emitter->GetFormId());
      // and the head parts its own game draws from its
      // race's overlay list, held in memory; its own game gets the record
      if (message.appearance) {
        message.appearance =
          AppearanceForOthers(*emitterAsActor, *message.appearance);
      }
    }

    message.idx = emitter->GetIdx();
    message.isMe = isMe;
    message.transform.pos = { emitterPos.x, emitterPos.y, emitterPos.z };
    message.transform.rot = { emitterRot.x, emitterRot.y, emitterRot.z };
    message.transform.worldOrCell = worldOrCell;

    // ADR-050 decision 3: a fated NPC's fate goes ahead of each of its create
    // words, a server-made copy's (its engine rolls the server's roll inside
    // its placement) and a game-file actor's alike. The pass fates a square
    // once per game, so an actor rolled at one game's pass and moved into a
    // square another game had fated (a sighting, a MoveTo) reached that
    // game with its create word alone, and its engine kept its own roll. A
    // repeat costs the game nothing: its ActorFateService runs the late
    // path only when the fate's base, worn list or rows changed
    if (emitterAsActor && !emitterAsActor->IsCreatedAsPlayer() &&
        emitterAsActor->GetFateLevel().has_value()) {
      ActorFateMessage fateMessage;
      fateMessage.fates.push_back(FateOf(worldState, *emitterAsActor));
      sendTarget->Send(listenerUserId, fateMessage, true);
    }

    sendTarget->Send(listenerUserId, message, true);

    // ADR-065 system 1: the actor's
    // recorded change form rides behind its create word on the same ordered
    // channel, so the seat applies it before the actor's first frame there
    if (emitterAsActor && !isMe) {
      ChangeFormApplyMessage apply;
      if (emitterAsActor->BuildChangeFormApply(apply)) {
        sendTarget->Send(listenerUserId, apply, true);
      }
    }

    // ADR-058, A5: a listener arriving at
    // a prop that ever had a word hears the current one after the create
    // word (the live owner, or 0 for the host by default), so a seat that
    // missed a return never keeps an older word, and it neither simulates
    // the prop as the host's default nor drops the stream as echoes; a prop
    // with no word yet is the host's on every seat. Physics rung 5: a dead
    // NPC's body is a prop too
    const bool bodyProp = emitterAsActor && !isMe &&
      emitterAsActor->IsDead() && emitter->GetFormId() < 0xff000000 &&
      emitterAsActor->GetUserId() == Networking::InvalidUserId;
    if (!emitterAsActor || bodyProp) {
      if (const uint32_t epoch = PropEpochOf(*emitter); epoch != 0) {
        PropOwnerMessage word;
        word.refr = emitter->GetFormId();
        // the live owner by id, the host's own live row included (its wake
        // word named it so), else 0 for the host by default
        word.player = PropLiveOwner(*emitter);
        word.epoch = epoch;
        sendTarget->Send(listenerUserId, word, true);
      }
    }

    // a game-file reference whose
    // record holds play (PoseRecorded: a seat's streamed move, a script's,
    // one persisted across a restart) has its record answer ride behind its
    // create word and its word, the place every seat already puts its copy
    // at (ADR-071 decision 6); one whose record is still its game file's
    // placement has none, since every engine loads that placement and
    // settles it alike, as an untouched container's
    // create word carries no inventory (VisitProperties). The client puts a
    // game-file prop at its record once a record has reached it, or when its
    // copy rests farther from the file's pose than the load settle's bound
    // (propService.ts's FILE_SETTLE_UNITS), so it no longer drags an
    // untouched item from its engine's rest to the file's pose at every
    // approach. Never to the prop's live owner, whose body runs ahead of its
    // record (the stale sample's rule, OnPropTransform)
    if (!emitterAsActor && emitter->IsEspmForm() &&
        PropLiveOwner(*emitter) != listener->GetFormId() &&
        emitter->PoseRecorded()) {
      SendPropRecord(listenerUserId, *emitter);
    }

    // the reference's records ride behind its create word on the same
    // ordered channel (ServeReferenceRecords: its destruction and ref state,
    // then its scripts' record for a game that does not host its cell)
    ServeReferenceRecords(*this, sendTarget, listenerUserId, *emitter,
                          *listenerAsActor, "after its create word");

    // ADR-068 rung 4 (the standing, W3): an NPC's recorded standing
    // rides behind its create word as the appliers that bring a late
    // engine's copy to the record (the record's against its base's rows),
    // at once and with no sequence: several serve one subject. A
    // relationship toward the listener's own player reaches its game as
    // 0x14 (SpSnippet::Serve's MakeMessage), after a relog
    // too
    if (emitterAsActor && !isMe && !hasUser &&
        emitter->GetFormId() < 0xff000000) {
      size_t appliers = 0;
      for (const auto& applier : emitterAsActor->StandingAppliers()) {
        uint32_t formId = 0;
        if (applier.form.shortFormId != 0 || !applier.form.file.empty()) {
          try {
            formId = applier.form.ToFormId(worldState.espmFiles);
          } catch (const std::exception&) {
            continue;
          }
        }
        std::vector<std::optional<
          std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
          args;
        const bool other =
          std::string(applier.function) == "SetRelationshipRank";
        if (formId != 0) {
          args.push_back(SpSnippetObjectArgument{
            SpSnippet::MakeLongFormId(&worldState, formId),
            other ? std::string("Actor") : std::string("Faction") });
        } else {
          args.push_back(std::nullopt);
        }
        if (applier.rank) {
          args.push_back(static_cast<double>(*applier.rank));
        }
        SpSnippet("Actor", applier.function, args, emitter->GetFormId())
          .Serve(listenerAsActor);
        ++appliers;
      }
      if (appliers > 0) {
        spdlog::info("[verb:scripts] standing of {:x} served to {:x} after "
                     "its create word: {} applier(s)",
                     emitter->GetFormId(), listenerAsActor->GetFormId(),
                     appliers);
      }
      // ADR-062's SetAV row as amended: its recorded AI variables, one
      // SetActorValue each with the variable's own spelling, at once and
      // with no sequence, so a late engine's copy holds what the next game
      // to simulate it reads
      size_t variables = 0;
      for (const auto& variable : emitterAsActor->GetAiVariables()) {
        const std::string name(skymp::rules::ai_variable_name(variable.index));
        if (name.empty()) {
          continue;
        }
        std::vector<std::optional<
          std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
          args;
        args.push_back(name);
        args.push_back(static_cast<double>(variable.value));
        SpSnippet("Actor", "SetActorValue", args, emitter->GetFormId())
          .Serve(listenerAsActor);
        ++variables;
      }
      if (variables > 0) {
        spdlog::info("[verb:scripts] AI variables of {:x} served to {:x} "
                     "after its create word: {} applier(s)",
                     emitter->GetFormId(), listenerAsActor->GetFormId(),
                     variables);
      }
    }

    // ADR-073 decision 6: an actor another game rides, heard by this game
    // for the first time, comes with who rides it
    if (emitterAsActor) {
      const uint32_t rider = pImpl->cells->rider_of(emitter->GetFormId());
      if (rider) {
        if (const auto& riderForm = worldState.LookupFormByIdNoLoad(rider)) {
          if (auto* riderActor = riderForm->AsActor()) {
            sendTarget->Send(listenerUserId,
                             emitter->RiderMessage(riderActor->GetIdx()),
                             true);
          }
        }
      }
    }
    // a player's RaceMenu look comes
    // with its figure, after CreateActor on the same ordered channel; its
    // own client gets it after its login instead (ActionListener)
    if (emitterAsActor && !isMe && hasUser) {
      if (!emitterAsActor->GetRaceMenuPreset().empty()) {
        RaceMenuPresetMessage presetMessage;
        presetMessage.actor = emitterAsActor->GetFormId();
        // without the server's own stash of a race's dropped parts (the
        // stored look's), with the held overlay head parts
        presetMessage.preset = RaceMenuPresetForOthers(*emitterAsActor);
        sendTarget->Send(listenerUserId, presetMessage, true);
      }
      // and its perks and actor values, so the figure holds them (ADR-094)
      emitterAsActor->SendFigureStateTo(*listenerAsActor);
      // and its own globals, for the scripts the listener's game runs for
      // it; with no global listed as the players' own, no player has any
      if (emitterAsActor->IsCreatedAsPlayer() &&
          !PlayerGlobalsWatch().empty()) {
        emitterAsActor->SendFigureGlobalsTo(*listenerAsActor);
      }
    }
  };

  pImpl->onUnsubscribe = [this](PartOneSendTargetWrapper* sendTarget,
                                MpObjectReference* emitter,
                                MpObjectReference* listener) {
    MpActor* listenerAsActor = listener->AsActor();
    if (!listenerAsActor) {
      return;
    }

    auto listenerUserId = serverState.UserByActor(listenerAsActor);
    if (listenerUserId != Networking::InvalidUserId &&
        listenerUserId != serverState.disconnectingUserId) {
      DestroyActorMessage message;
      message.idx = emitter->GetIdx();
      sendTarget->Send(listenerUserId, message, true);
    }
  };
}

void PartOne::AddUser(Networking::UserId userId, UserType type,
                      const std::string& guid)
{
  serverState.Connect(userId, guid);
  for (auto& listener : worldState.listeners)
    listener->OnConnect(userId);

  // Save CPU time by not serializing UpdateGamemodeDataMessage each time
  if (!pImpl->updateGamemodeDataMsg.empty()) {
    GetSendTarget().Send(userId,
                         reinterpret_cast<Networking::PacketData>(
                           pImpl->updateGamemodeDataMsg.data()),
                         pImpl->updateGamemodeDataMsg.size(), true);
  }
}

void PartOne::HandleMessagePacket(Networking::UserId userId,
                                  Networking::PacketData data, size_t length)
{
  if (!serverState.IsConnected(userId)) {
    spdlog::error("PartOne::HandleMessagePacket - received Message packet "
                  "from non-existing user {}, ignoring",
                  userId);
    return;
  }

  if (!pImpl->packetParser) {
    pImpl->packetParser = std::make_shared<PacketParser>();
  }

  InitActionListener();

  auto& userInfo = serverState.userInfo[userId];
  if (userInfo && userInfo->isPacketHistoryRecording) {
    if (!userInfo->packetHistoryStartTime) {
      spdlog::error("Expected packetHistoryStartTime to present, probably "
                    "incorrect code");
    } else {
      size_t offset = userInfo->packetHistory.buffer.size();

      userInfo->packetHistory.buffer.resize(offset + length);
      std::copy(data, data + length,
                userInfo->packetHistory.buffer.data() + offset);

      auto duration =
        std::chrono::steady_clock::now() - *userInfo->packetHistoryStartTime;
      auto milliseconds =
        std::chrono::duration_cast<std::chrono::milliseconds>(duration);
      auto timeMs = milliseconds.count();

      userInfo->packetHistory.packets.push_back(
        { offset, length, static_cast<uint64_t>(timeMs) });
    }
  }

  if (serverState.activePlaybacks.count(userId) > 0) {
    return;
  }

  pImpl->packetParser->TransformPacketIntoAction(userId, data, length,
                                                 *pImpl->actionListener);
}

void PartOne::InitActionListener()
{
  if (!pImpl->actionListener) {
    pImpl->actionListener = std::make_shared<ActionListener>(*this);
  }
}

void PartOne::TickPacketHistoryPlaybacks()
{
  for (auto& [userId, playback] : serverState.requestedPlaybacks) {
    serverState.activePlaybacks[userId] = std::move(playback);
  }
  serverState.requestedPlaybacks.clear();

  for (auto& [userId, playback] : serverState.activePlaybacks) {
    auto& packetHistory = playback.history;

    while (
      !packetHistory.packets.empty() &&
      playback.startTime +
          std::chrono::milliseconds(packetHistory.packets.front().timeMs) <=
        std::chrono::steady_clock::now()) {
      auto& packet = packetHistory.packets.front();

      if (packetHistory.buffer.size() < packet.offset + packet.length) {
        spdlog::error("Packet history buffer is corrupted");
      } else {
        pImpl->packetParser->TransformPacketIntoAction(
          userId, &packetHistory.buffer[packet.offset], packet.length,
          *pImpl->actionListener);
      }
      packetHistory.packets.pop_front();
    }
  }

  // delete playback if packetHistory.packets is empty
  for (auto it = serverState.activePlaybacks.begin();
       it != serverState.activePlaybacks.end();) {
    if (it->second.history.packets.empty()) {
      it = serverState.activePlaybacks.erase(it);
    } else {
      ++it;
    }
  }
}

void PartOne::TickDeferredMessages()
{
  for (size_t i = 0, n = serverState.maxConnectedId; i <= n; ++i) {
    Networking::UserId userId = static_cast<Networking::UserId>(i);
    auto& userInfo = serverState.userInfo[userId];
    if (!userInfo) {
      continue;
    }
    for (auto& channel : userInfo->deferredChannels) {
      for (auto& message : channel) {
        auto actor = serverState.ActorByUser(userId);
        if (!actor) {
          continue;
        }

        if (message.actorIdExpected != actor->GetFormId()) {
          continue;
        }

        pImpl->sendTarget->Send(
          userId,
          reinterpret_cast<Networking::PacketData>(message.packetData.data()),
          message.packetData.size(), message.packetReliable);
      }
      channel.clear();
    }
  }
}

MessageSerializer& PartOne::GetMessageSerializerInstance()
{
  static auto g_serializer =
    MessageSerializerFactory::CreateMessageSerializer();
  return *g_serializer;
}

void PartOne::SetGameTimeSettings(const std::string& timeSettingsJson)
{
  pImpl->gameClock = skymp::rules::new_game_clock(timeSettingsJson);
  pImpl->gameTimeBroadcast = true;
  auto t = GetGameTime();
  spdlog::info("PartOne::SetGameTimeSettings - game time now year {}, month "
               "{}, day {}, hour {:.3f}, days passed {:.3f}, time scale {}",
               t.year, t.month, t.day, t.hour, t.daysPassed, t.timeScale);
}

void PartOne::SetRestSettings(const std::string& restSettingsJson)
{
  pImpl->restSettings = skymp::rules::new_rest_settings(restSettingsJson);
  spdlog::info("PartOne::SetRestSettings - {}", restSettingsJson);
}

const skymp::rules::RestSettings& PartOne::GetRestSettings() const
{
  return *pImpl->restSettings;
}

GameTimeNow PartOne::GetGameTime() const
{
  auto t = pImpl->gameClock->now(UnixNowMs());
  return { t.year, t.month, t.day, t.hour, t.days_passed, t.time_scale };
}

void PartOne::TickGameTime()
{
  if (!pImpl->gameTimeBroadcast) {
    return;
  }
  const auto nowMs = UnixNowMs();
  for (size_t i = 0, n = serverState.maxConnectedId; i <= n; ++i) {
    const auto userId = static_cast<Networking::UserId>(i);
    if (serverState.ActorByUser(userId) &&
        pImpl->gameClock->resync_due(userId, nowMs)) {
      pImpl->sendTarget->Send(userId, ToMessage(pImpl->gameClock->now(nowMs)),
                              true);
    }
  }
}

skymp::rules::Fights& PartOne::GetFights()
{
  return *pImpl->fights;
}

skymp::rules::ScriptCalls& PartOne::GetScriptCalls()
{
  return *pImpl->scriptCalls;
}

skymp::rules::CreatedRefs& PartOne::GetCreatedRefs()
{
  return *pImpl->created;
}

uint32_t PartOne::PlaceCreatedCopy(MpActor& creator, uint32_t baseId,
                                   const std::string& recordType,
                                   const NiPoint3& pos, const NiPoint3& rot,
                                   const FormDesc& cellOrWorld, bool disabled)
{
  FormDesc self;
  FormDesc base;
  try {
    self = FormDesc::FromFormId(creator.GetFormId(), worldState.espmFiles);
    base = FormDesc::FromFormId(baseId, worldState.espmFiles);
  } catch (const std::exception& e) {
    spdlog::warn("[verb:spell-placed] {:x}'s created base {:x}: {}; no copy",
                 creator.GetFormId(), baseId, e.what());
    return 0;
  }
  // PlaceSpellObject's constructor: the id the world hands out, the
  // creator's id in every CreateActor the copy sends (placedCasterByForm),
  // the script placement's self and base on its record (IsCreatedCopy: the
  // self a runtime form), so the load sweep finds it after a restart
  const uint32_t formId = worldState.GenerateFormId();
  worldState.AddForm(std::make_unique<MpObjectReference>(
                       LocationalData{ pos, rot, cellOrWorld },
                       CreateFormCallbacks(), baseId, recordType),
                     formId);
  auto& refr = worldState.GetFormAt<MpObjectReference>(formId);
  refr.SetPlacedByScript(self, base);
  pImpl->placedCasterByForm[formId] = creator.GetFormId();
  if (disabled) {
    // off the grid until the creator's first Enable: no seat draws a copy
    // the creator's engine holds hidden (PlaceAtMe's abInitiallyDisabled)
    refr.SetCreatedRefState(true, std::nullopt);
  } else {
    refr.ForceSubscriptionsUpdate();
  }
  return formId;
}

bool PartOne::DeleteCreatedCopy(uint32_t copy, const char* why)
{
  pImpl->created->created_forget_copy(copy);
  pImpl->placedCasterByForm.erase(copy);
  const auto refr = std::dynamic_pointer_cast<MpObjectReference>(
    worldState.LookupFormByIdNoLoad(copy));
  if (!refr || refr->IsDeleted()) {
    return false;
  }
  // RemoveSpellPlacedSet's destroy path: the record marked deleted, every
  // subscriber's DestroyActor, then the reverse edges
  refr->Delete();
  refr->UnsubscribeFromAll();
  spdlog::info("[verb:spell-placed] created copy {:x} deleted: {}", copy, why);
  return true;
}

bool PartOne::SweepCreatedAtLoad(const MpChangeForm& record)
{
  // a channel copy's script placement names its creator's actor, a runtime
  // form with no plugin; its creator's engine references fell with that
  // session, so no copy survives a restart
  if (!record.placedByScript.has_value() ||
      !record.placedByScript->self.file.empty()) {
    return false;
  }
  uint32_t formId = 0;
  try {
    formId = record.formDesc.ToFormId(worldState.espmFiles);
  } catch (const std::exception&) {
    return false;
  }
  const auto refr = std::dynamic_pointer_cast<MpObjectReference>(
    worldState.LookupFormByIdNoLoad(formId));
  if (!refr || refr->IsDeleted()) {
    return false;
  }
  refr->Delete();
  spdlog::info("[verb:spell-placed] swept created copy {:x} (base {}) at "
               "load: its creator's references fell with its session",
               formId, record.placedByScript->base.ToString());
  return true;
}

uint8_t PartOne::KeepActorLook(uint32_t actor, uint8_t keep,
                               uint32_t relaySelf, uint64_t object0,
                               double number1, uint64_t object2, uint32_t seq)
{
  const skymp::rules::LookCallRow row{ keep,    relaySelf, object0,
                                       number1, object2,   seq };
  return pImpl->scriptCalls->keep_look(actor, row, SteadyNowMs());
}

std::vector<ServedLookProp> PartOne::LooksServedTo(const MpActor& actor,
                                                   const MpActor& listener)
{
  std::vector<ServedLookProp> out;
  if (SimulatorOf(actor) == listener.GetFormId()) {
    return out;
  }
  for (const auto& look :
       pImpl->scriptCalls->looks_served(actor.GetFormId(), SteadyNowMs())) {
    ServedLookProp prop;
    prop.keep = look.keep;
    prop.form = look.form;
    prop.seconds = look.seconds;
    prop.facing =
      look.facing != 0 ? SpSnippet::ClientFormId(look.facing, &listener) : 0;
    prop.seq = look.seq;
    out.push_back(prop);
  }
  return out;
}

size_t PartOne::ForgetActorLooks(uint32_t actor)
{
  return pImpl->scriptCalls->looks_forget(actor);
}

skymp::rules::ScriptStates& PartOne::GetScriptStates()
{
  return *pImpl->scriptStates;
}

skymp::rules::TriggerEntries& PartOne::GetTriggerEntries()
{
  return *pImpl->triggerEntries;
}

void PartOne::TickFightsEverySecond()
{
  const auto now = std::chrono::steady_clock::now();
  if (now - pImpl->lastFightsTick < std::chrono::seconds(1)) {
    return;
  }
  pImpl->lastFightsTick = now;
  TickFights(static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      now.time_since_epoch())
      .count()));
}

namespace {
// `client`'s game ends its figure's combat (ADR-023): Papyrus
// Actor.StopCombatAlarm on the figure stops its combat, its alarm and its
// anger at the player
void StopCombatOnClient(MpActor& client, uint32_t figureId)
{
  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    noArgs;
  SpSnippet("Actor", "StopCombatAlarm", noArgs, figureId)
    .Execute(&client, SpSnippetMode::kNoReturnResult);
}
}

void PartOne::TickFights(uint64_t nowMs)
{
  // a party of a pair, while the server can name it: a user plays it, or a
  // host's game simulates it (a hosted NPC, npc-stream
  // H-53h); a pair that lost either is forgotten, an unhosted cell's NPC
  // with it
  const auto played = [&](MpActor& actor) {
    return serverState.UserByActor(&actor) != Networking::InvalidUserId;
  };
  const auto party = [&](uint32_t formId) -> MpActor* {
    const auto& form = worldState.LookupFormById(formId);
    MpActor* actor = form ? form->AsActor() : nullptr;
    return actor && (played(*actor) || worldState.HostOf(*actor) != nullptr)
      ? actor
      : nullptr;
  };
  const auto actorOf = [&](uint32_t formId) -> MpActor* {
    const auto& form = worldState.LookupFormByIdNoLoad(formId);
    return form ? form->AsActor() : nullptr;
  };
  // ADR-077 decision 5: a stray hit's count is forgotten once its
  // window passes, or once its striker or the struck is on no side (the
  // minion gone, or a party left)
  const auto windowMs =
    static_cast<uint64_t>(FriendHitWindowSeconds() * 1000.f);
  for (auto it = pImpl->friendHits.begin(); it != pImpl->friendHits.end();) {
    MpActor* striker = actorOf(it->first.first);
    MpActor* struck = actorOf(it->first.second);
    const bool stale = it->second.empty() ||
      (nowMs > it->second.back() && nowMs - it->second.back() > windowMs);
    if (stale || !striker || !struck || !SideOf(*striker) ||
        !SideOf(*struck)) {
      it = pImpl->friendHits.erase(it);
    } else {
      ++it;
    }
  }
  const auto playersPair = [&](const skymp::rules::FightPair& pair) {
    MpActor* a = actorOf(pair.a);
    MpActor* b = actorOf(pair.b);
    return a && b && played(*a) && played(*b);
  };
  // whether two parties stand apart: in different cells or worlds, or
  // farther than the engine's "enemies nearby" range where they are
  const auto apartOf = [&](MpActor& x, MpActor& y) {
    bool apart = true;
    if (x.GetCellOrWorld() == y.GetCellOrWorld()) {
      const auto cell = worldState.GetEspm().GetBrowser().LookupById(
        x.GetCellOrWorld().ToFormId(worldState.espmFiles));
      const bool interior =
        cell.rec && cell.rec->GetType() == espm::CELL::kType;
      apart = skymp::rules::hostility_apart((x.GetPos() - y.GetPos()).Length(),
                                            interior);
    }
    return apart;
  };
  const auto keyOf = [](uint32_t x, uint32_t y) {
    return std::make_pair(std::min(x, y), std::max(x, y));
  };
  // ADR-077 decision 4: a fight between two
  // players is a fight between their two sides (SideOf). A member's own pair
  // has an end on each side and is not the two players' own; its key is the
  // two players, lower id first. Any other pair has none
  const auto sidesKey =
    [&](uint32_t x,
        uint32_t y) -> std::optional<std::pair<uint32_t, uint32_t>> {
    MpActor* xActor = actorOf(x);
    MpActor* yActor = actorOf(y);
    MpActor* xSide = xActor ? SideOf(*xActor) : nullptr;
    MpActor* ySide = yActor ? SideOf(*yActor) : nullptr;
    if (!xSide || !ySide || xSide == ySide ||
        (xSide == xActor && ySide == yActor)) {
      return std::nullopt;
    }
    return keyOf(xSide->GetFormId(), ySide->GetFormId());
  };
  // the pairs of two players are measured first, so a member's own pair
  // that ends in the same tick reads its sides' fight as this tick leaves it
  const auto all = pImpl->fights->pairs();
  std::vector<skymp::rules::FightPair> pairs;
  for (const auto& pair : all) {
    if (playersPair(pair)) {
      pairs.push_back(pair);
    }
  }
  for (const auto& pair : all) {
    if (!playersPair(pair)) {
      pairs.push_back(pair);
    }
  }
  // the two sides of the players `a` and `b` stand apart only when the
  // players do and no member's own pair with the other side stands (a
  // minion's with the other player, or a player's with the other's minion;
  // two minions are no pair, hostility.rs counted): a thrall fighting beside
  // the other player keeps the fight on while its commander walks off, and
  // its own pair ends on its own clock (a minute quiet, or its own walk
  // apart)
  const auto memberFightStands = [&](uint32_t a, uint32_t b) {
    const auto key = keyOf(a, b);
    for (const auto& member : pairs) {
      if (GetFights().between(member.a, member.b) &&
          sidesKey(member.a, member.b) == key) {
        return true;
      }
    }
    return false;
  };
  // what the ends of one tick's pair have told each game, so a notice two
  // pairs of one sides' fight share reaches that game once: (the game's
  // player, the figure) of each StopCombatAlarm and (the game's player, the
  // minion) of each Actor.StopCombat
  struct Told
  {
    std::set<std::pair<uint32_t, uint32_t>> alarms;
    std::set<std::pair<uint32_t, uint32_t>> stops;
  };
  // a user's game is told the end; a hosted NPC's host engine ends its own
  // combat when it loses its target. ADR-077 decision 4: while the
  // game's side and the other's still fight, its figure stays in that fight
  // (the both-ways end of a hosted NPC's fight inside it). A
  // player's game keeps its figure of the other fighting while a summon or
  // thrall its engine runs for an NPC still fights that player (the players'
  // end at 07:41:20.936, server.log:5575); a player's own summon or thrall
  // is in its side's fight, which keeps the players' pair
  // (ActionListener::NotifyHostility)
  const auto endOnClient = [&](MpActor& client, MpActor& other, Told& told) {
    if (SidesFight(client, other)) {
      spdlog::info("PartOne::TickFights - hostility: {:x}'s figure of {:x} "
                   "stays in the fight: {:x}'s side and {:x}'s still fight "
                   "(ADR-077 decision 4)",
                   client.GetFormId(), other.GetFormId(), client.GetFormId(),
                   other.GetFormId());
      return;
    }
    if (MinionFights(client.GetFormId(), other.GetFormId())) {
      spdlog::info("PartOne::TickFights - hostility: {:x}'s figure of {:x} "
                   "stays in the fight: a summon or thrall its game runs for "
                   "an NPC still fights it",
                   client.GetFormId(), other.GetFormId());
      return;
    }
    if (told.alarms
          .insert(std::make_pair(client.GetFormId(), other.GetFormId()))
          .second) {
      StopCombatOnClient(client, other.GetFormId());
    }
  };
  // a fight between a player and an NPC another game
  // hosts began both ways in that host's game
  // (ActionListener::NotifyHostility), so it ends there both ways: its
  // figure of the player stands down (StopCombatAlarm, the players' end) and
  // the NPC stops its combat (Actor.StopCombat, the thralls' stand-down)
  const auto hostEnds = [&](MpActor& player, MpActor& npc, Told& told) {
    if (!played(player) || played(npc)) {
      return;
    }
    MpActor* host = worldState.HostOf(npc);
    if (!host || host == &player || !played(*host)) {
      return;
    }
    endOnClient(*host, player, told);
    if (!told.stops.insert(std::make_pair(host->GetFormId(), npc.GetFormId()))
           .second) {
      return;
    }
    const std::vector<std::optional<
      std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
      noArgs;
    SpSnippet("Actor", "StopCombat", noArgs, npc.GetFormId())
      .Execute(host, SpSnippetMode::kNoReturnResult);
    spdlog::info("PartOne::TickFights - hostility: {:x}'s host {:x} is told "
                 "the end of its fight with {:x}",
                 npc.GetFormId(), host->GetFormId(), player.GetFormId());
  };
  // the end of the pair `x` and `y` to every game it reaches
  const auto tellEnd = [&](MpActor& x, MpActor& y, Told& told) {
    if (played(x)) {
      endOnClient(x, y, told);
    }
    if (played(y)) {
      endOnClient(y, x, told);
    }
    hostEnds(x, y, told);
    hostEnds(y, x, told);
  };
  // ADR-077 decision 4: a member's own pair that
  // ends with its sides' fight, or whose end was kept while that fight
  // stood, told now where both its ends remain and its minion lives (a dead
  // actor's fights are over in every engine)
  const auto tellMember = [&](uint32_t x, uint32_t y, Told& told) {
    MpActor* xActor = party(x);
    MpActor* yActor = party(y);
    if (!xActor || !yActor || (!played(*xActor) && xActor->IsDead()) ||
        (!played(*yActor) && yActor->IsDead())) {
      return;
    }
    spdlog::info("PartOne::TickFights - hostility: the fight between {:x} "
                 "and {:x} ends with its sides' fight; its games are told "
                 "(ADR-077 decision 4)",
                 x, y);
    tellEnd(*xActor, *yActor, told);
  };
  // the members' ends kept for the sides' fight of the players in `key`
  const auto takeKept = [&](const std::pair<uint32_t, uint32_t>& key) {
    std::set<std::pair<uint32_t, uint32_t>> members;
    const auto it = pImpl->sidesEnds.find(key);
    if (it != pImpl->sidesEnds.end()) {
      members = std::move(it->second);
      pImpl->sidesEnds.erase(it);
    }
    return members;
  };
  // ADR-077 decision 4: the fight between the
  // sides of the players `a` and `b` is over, so it ends for every member at
  // once. The members' own pairs still standing end with it (as quiet as it
  // is, since every hit between the sides kept its pair; none stands at an
  // apart end, memberFightStands), the ends kept while it stood are told
  // now, and each player's thralls stand down. Each game
  // hears each notice once: a thrall's StopCombat from design A, its
  // commander's StopCombatAlarm on the other player from the players' end
  const auto sidesEnd = [&](MpActor& a, MpActor& b, Told& told) {
    const auto key = keyOf(a.GetFormId(), b.GetFormId());
    auto members = takeKept(key);
    for (const auto& member : pImpl->fights->pairs()) {
      if (sidesKey(member.a, member.b) != key) {
        continue;
      }
      MpActor* x = party(member.a);
      MpActor* y = party(member.b);
      if (x && y &&
          pImpl->fights->check(member.a, member.b, apartOf(*x, *y), nowMs)) {
        members.insert(std::make_pair(member.a, member.b));
      }
    }
    for (uint32_t thrall : StandDownThralls(a, b.GetFormId(), false)) {
      told.stops.insert(std::make_pair(a.GetFormId(), thrall));
    }
    for (uint32_t thrall : StandDownThralls(b, a.GetFormId(), false)) {
      told.stops.insert(std::make_pair(b.GetFormId(), thrall));
    }
    for (const auto& member : members) {
      tellMember(member.first, member.second, told);
    }
  };
  for (const auto& pair : pairs) {
    MpActor* a = party(pair.a);
    MpActor* b = party(pair.b);
    if (!a || !b) {
      // the one left stands down the thralls told to fight the one gone,
      // and a players' pair's member ends kept while it stood are told
      // where both ends of one remain (ADR-077 decision 4)
      Told told;
      if (a && played(*a)) {
        for (uint32_t thrall : StandDownThralls(*a, pair.b, true)) {
          told.stops.insert(std::make_pair(pair.a, thrall));
        }
      }
      if (b && played(*b)) {
        for (uint32_t thrall : StandDownThralls(*b, pair.a, true)) {
          told.stops.insert(std::make_pair(pair.b, thrall));
        }
      }
      for (const auto& member : takeKept(keyOf(pair.a, pair.b))) {
        tellMember(member.first, member.second, told);
      }
      pImpl->fights->forget(a ? pair.b : pair.a);
      continue;
    }
    bool apart = apartOf(*a, *b);
    if (apart && played(*a) && played(*b) &&
        memberFightStands(pair.a, pair.b)) {
      apart = false;
    }
    if (!pImpl->fights->check(pair.a, pair.b, apart, nowMs)) {
      if (played(*a) && played(*b)) {
        KeepThrallsInFight(*a, *b, nowMs);
      }
      continue;
    }
    // ADR-077 decision 4: a member's own pair
    // that ends while its sides' fight stands is no end of its fight (a
    // minion "never stands down while it fights"), so no game hears it now:
    // its end is kept and told at the sides' end (sidesEnd), or when a
    // party of the players' pair is gone
    if (const auto key = sidesKey(pair.a, pair.b);
        key && GetFights().between(key->first, key->second)) {
      pImpl->sidesEnds[*key].insert(std::make_pair(pair.a, pair.b));
      spdlog::info("PartOne::TickFights - hostility: the fight between {:x} "
                   "and {:x} is over ({}) inside the fight between the sides "
                   "of {:x} and {:x}, which stands: no game is told until "
                   "that fight ends (ADR-077 decision 4)",
                   pair.a, pair.b, apart ? "apart" : "a minute quiet",
                   key->first, key->second);
      continue;
    }
    Told told;
    tellEnd(*a, *b, told);
    spdlog::info("PartOne::TickFights - hostility: the fight between {:x} "
                 "and {:x} is over ({}); the players' games are told",
                 pair.a, pair.b, apart ? "apart" : "a minute quiet");
    // and, a players' fight, its sides' (a fight with an NPC leaves the
    // thralls to their engine)
    if (played(*a) && played(*b)) {
      sidesEnd(*a, *b, told);
    }
  }
}

namespace {
// a told thrall whose host's last state names no target is told again at
// most this often: TickFights' own period, a policy of the server's, not an
// engine number
constexpr uint64_t kThrallRejoinMs = 1000;

// `commander`'s living thralls its own game simulates, by the command rows
// (wire-rules cells.rs FollowKind::Commanded), as EndLostNpcThralls reads
// them: its own alone (PartOne::OwnerOf), the thralls on its side (ADR-077
// decision 4). An NPC's raise its game commands for the NPC
// (ClaimReanimated) is on no player's side and fights no
// players' fight
std::vector<MpActor*> CommandedThralls(
  PartOne& partOne, const std::vector<PartOne::CellFollowEntry>& rows,
  uint32_t commander)
{
  std::vector<MpActor*> out;
  for (const auto& row : rows) {
    if (row.player != commander) {
      continue;
    }
    auto& form = partOne.worldState.LookupFormByIdNoLoad(row.actor);
    MpActor* thrall = form ? form->AsActor() : nullptr;
    if (!thrall || thrall->IsDead() ||
        partOne.CommanderOf(*thrall) != commander ||
        partOne.OwnerOf(*thrall) != commander ||
        partOne.SimulatorOf(*thrall) != commander) {
      continue;
    }
    out.push_back(thrall);
  }
  return out;
}

// the players whose fight with `player` stands in the fights table. Under
// ADR-077 decision 4 with three players: design A
// tells a thrall into one of its commander's fights at a time, and stands
// it down from none whose player its engine still fights
std::set<uint32_t> PlayersFighting(PartOne& partOne, uint32_t player)
{
  const auto played = [&](uint32_t formId) {
    auto& form = partOne.worldState.LookupFormByIdNoLoad(formId);
    MpActor* actor = form ? form->AsActor() : nullptr;
    return actor &&
      partOne.serverState.UserByActor(actor) != Networking::InvalidUserId;
  };
  std::set<uint32_t> out;
  for (const auto& pair : partOne.GetFights().pairs()) {
    const uint32_t other = pair.a == player ? pair.b
      : pair.b == player                    ? pair.a
                                            : 0;
    if (other != 0 && played(other)) {
      out.insert(other);
    }
  }
  return out;
}

SpSnippetObjectArgument ActorArgument(uint32_t formId)
{
  SpSnippetObjectArgument arg;
  arg.formId = formId;
  arg.type = "Actor";
  return arg;
}
}

void PartOne::KeepThrallsInFight(MpActor& a, MpActor& b, uint64_t nowMs)
{
  // a player's Reanimate Corpse thrall 29600 joined its commander's
  // Flames on the other player
  // (the fight begun on the server, the thrall's state naming that target)
  // and its engine stood it down
  // about 5 s later (then target 0), while the
  // record kept the players' fight until 00:18:02.480. One owner: the
  // commander's game simulates the thrall, so that game is told, through
  // the fight's own notice, Actor.StartCombat on the thrall aimed at the
  // other player (its server id, which the client maps to its figure,
  // spSnippetService.ts snippetIdToLocalId): once when the fight is seen
  // standing, and again each kThrallRejoinMs while its host's last state
  // (SetHostedState) names no target. A thrall fighting another enemy is
  // left to its engine (R2). Assumed until a trace reads
  // it: a StartCombat on the thrall holds the figure as its target, where
  // the engine's follower dropped one that never fought back
  const auto rows = GetFollows();
  for (const auto& [commander, opponent] :
       { std::pair<MpActor*, MpActor*>{ &a, &b },
         std::pair<MpActor*, MpActor*>{ &b, &a } }) {
    const uint32_t commanderId = commander->GetFormId();
    // ADR-077 decision 4, three players: a
    // thrall is told into one of its commander's fights at a time. One told
    // into another that stands stays there, and that fight's tick keeps it
    // (two told fights overwrote its record each tick, two StartCombat a
    // second with alternating targets)
    const auto fighting = PlayersFighting(*this, commanderId);
    for (MpActor* thrall : CommandedThralls(*this, rows, commanderId)) {
      const uint32_t thrallId = thrall->GetFormId();
      auto it = pImpl->thrallsInFights.find(thrallId);
      const bool ofCommander = it != pImpl->thrallsInFights.end() &&
        it->second.commander == commanderId;
      const bool told =
        ofCommander && it->second.opponent == opponent->GetFormId();
      if (ofCommander && !told && fighting.count(it->second.opponent) != 0) {
        continue;
      }
      const uint32_t target = thrall->GetHostedCombatTarget();
      if (told &&
          (target != 0 || nowMs < it->second.toldMs + kThrallRejoinMs)) {
        continue;
      }
      const std::vector<std::optional<
        std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
        args{ ActorArgument(opponent->GetFormId()) };
      SpSnippet("Actor", "StartCombat", args, thrallId)
        .Execute(commander, SpSnippetMode::kNoReturnResult);
      pImpl->thrallsInFights[thrallId] =
        Impl::ThrallInFight{ commanderId, opponent->GetFormId(), nowMs };
      spdlog::info("PartOne::TickFights - hostility: thrall {:x} of {:x} {} "
                   "its commander's fight with {:x}: Actor.StartCombat to "
                   "its commander's game (design A)",
                   thrallId, commanderId,
                   told ? "rejoins (its host's last state names no target)"
                        : "joins",
                   opponent->GetFormId());
    }
  }
}

bool PartOne::SidesFight(MpActor& x, MpActor& y)
{
  MpActor* xSide = SideOf(x);
  MpActor* ySide = SideOf(y);
  return xSide && ySide && xSide != ySide &&
    GetFights().between(xSide->GetFormId(), ySide->GetFormId());
}

uint32_t PartOne::SharedEnemyOf(MpActor& x, MpActor& y)
{
  MpActor* xSide = SideOf(x);
  MpActor* ySide = SideOf(y);
  if (!xSide || !ySide || xSide == ySide) {
    return 0;
  }
  const auto actorOf = [&](uint32_t formId) -> MpActor* {
    const auto& form = worldState.LookupFormByIdNoLoad(formId);
    return form ? form->AsActor() : nullptr;
  };
  // each side's enemies on neither side, from its members' pairs
  std::set<uint32_t> xEnemies;
  std::set<uint32_t> yEnemies;
  for (const auto& pair : pImpl->fights->pairs()) {
    MpActor* a = actorOf(pair.a);
    MpActor* b = actorOf(pair.b);
    if (!a || !b) {
      continue;
    }
    MpActor* aSide = SideOf(*a);
    MpActor* bSide = SideOf(*b);
    const auto note = [&](MpActor* memberSide, MpActor& enemy,
                          MpActor* enemySide) {
      if (enemySide || enemy.IsDead()) {
        return;
      }
      if (memberSide == xSide) {
        xEnemies.insert(enemy.GetFormId());
      } else if (memberSide == ySide) {
        yEnemies.insert(enemy.GetFormId());
      }
    };
    note(aSide, *b, bSide);
    note(bSide, *a, aSide);
  }
  for (uint32_t enemy : xEnemies) {
    if (yEnemies.count(enemy)) {
      return enemy;
    }
  }
  return 0;
}

namespace {
// ADR-077 decision 5: the engine's friendly-hit settings the masters
// set none of keep the executable's defaults, read from its static Setting
// objects (Ghidra on the SkyrimSE 1.6.1170 program):
// fFriendHitTimer 10.0 (the object at 0x141ffc400) and
// fFriendMinimumLastHitTime 0.5 (0x141ffc418). A read finds neither in
// Skyrim.esm, Dawnguard.esm or Dragonborn.esm; Update.esm is unread. The
// executable's iFriendHitCombatAllowed is 3 (0x141ffc430); the masters' 4
// stands over it, and the 3 only in a world without them
constexpr float kFriendHitTimerS = 10.f;
constexpr float kFriendMinimumLastHitTimeS = 0.5f;
constexpr int kCompiledFriendHitCombatAllowed = 3;
// an allowed count past 999 is no limit to the engine: it clears its count
// and tolerates every hit (assumed from the 1.6.1170 program's 0x1406ba1d0)
constexpr int kFriendHitsUnlimited = 999;
}

float PartOne::FriendHitWindowSeconds()
{
  return kFriendHitTimerS;
}

// The engine's rule (as the code assumes from the 1.6.1170 program's
// 0x1406ba1d0 and its callees 0x14015e760, 0x14017fb60, 0x14017fc40
// and 0x14017fcb0;
// CommonLibSSE-NG include/RE/E/ExtraFriendHits.h:22, the hits'
// AITimeStamps): when the player hits an actor whose fight reaction to it
// is ally or friend (include/RE/F/FightReactions.h:9-10), the hit is
// counted on the struck actor, the count read against iAllyHit* or
// iFriendHit*, the Combat one while the struck actor has a combat
// controller (include/RE/A/Actor.h:669); an allowed count under 1 tolerates
// nothing, and while the count is at most the allowed one, no combat begins
PartOne::FriendHitCount PartOne::CountFriendHit(uint32_t striker,
                                                uint32_t struck,
                                                uint64_t nowMs)
{
  FriendHitCount result;
  result.allowed = HasEspm()
    ? espm::GetData<espm::GMST>(espm::GMST::kIFriendHitCombatAllowed,
                                &worldState)
        .intValue
    : kCompiledFriendHitCombatAllowed;
  if (result.allowed < 1) {
    return result;
  }
  auto& hits = pImpl->friendHits[std::make_pair(striker, struck)];
  if (result.allowed > kFriendHitsUnlimited) {
    hits.clear();
  }
  const auto windowMs = static_cast<uint64_t>(kFriendHitTimerS * 1000.f);
  const auto minimumMs =
    static_cast<uint64_t>(kFriendMinimumLastHitTimeS * 1000.f);
  hits.erase(std::remove_if(hits.begin(), hits.end(),
                            [&](uint64_t at) {
                              return nowMs > at && nowMs - at > windowMs;
                            }),
             hits.end());
  if (hits.empty() ||
      (nowMs >= hits.back() && nowMs - hits.back() >= minimumMs)) {
    hits.push_back(nowMs);
  }
  result.count = static_cast<int>(hits.size());
  result.tolerated = result.count <= result.allowed;
  return result;
}

void PartOne::ForgetFriendHits(uint32_t actor)
{
  for (auto it = pImpl->friendHits.begin(); it != pImpl->friendHits.end();) {
    if (it->first.first == actor || it->first.second == actor) {
      it = pImpl->friendHits.erase(it);
    } else {
      ++it;
    }
  }
}

bool PartOne::MinionFights(uint32_t owner, uint32_t opponent)
{
  for (const auto& pair : pImpl->fights->pairs()) {
    const uint32_t other = pair.a == opponent ? pair.b
      : pair.b == opponent                    ? pair.a
                                              : 0;
    if (other == 0) {
      continue;
    }
    const auto& form = worldState.LookupFormByIdNoLoad(other);
    MpActor* minion = form ? form->AsActor() : nullptr;
    // ADR-077 decision 4: a player's own summon
    // or thrall fights in its side's fight, which ends for every member at
    // once, so its own pair keeps no figure here; an NPC's summon or raise
    // its game runs is on no side, and its own fight with the opponent is
    // its own (its keep unchanged)
    if (minion && !minion->IsDead() && SimulatorOf(*minion) == owner &&
        (minion->IsSummon() || CommanderOf(*minion) == owner) &&
        !SideOf(*minion)) {
      return true;
    }
  }
  return false;
}

std::vector<uint32_t> PartOne::StandDownThralls(MpActor& commander,
                                                uint32_t opponent,
                                                bool toldOnly)
{
  // the fight's end: each thrall of the commander's that was told to fight
  // the other player, or (unless `toldOnly`, the other party gone) whose
  // host's last state names that player, gets Actor.StopCombat on its
  // commander's game, assuming the engine then sheathes and follows (the
  // player's own notice is StopCombatAlarm on its figure,
  // StopCombatOnClient)
  const uint32_t commanderId = commander.GetFormId();
  const auto rows = GetFollows();
  // its commander's other fights that stand (this one ended, or its party
  // is gone): ADR-077 decision 4, three players
  const auto fighting = PlayersFighting(*this, commanderId);
  std::vector<uint32_t> stood;
  for (MpActor* thrall : CommandedThralls(*this, rows, commanderId)) {
    const uint32_t thrallId = thrall->GetFormId();
    auto it = pImpl->thrallsInFights.find(thrallId);
    const bool told = it != pImpl->thrallsInFights.end() &&
      it->second.commander == commanderId && it->second.opponent == opponent;
    const uint32_t target = thrall->GetHostedCombatTarget();
    if (!told && (toldOnly || target != opponent)) {
      continue;
    }
    // ADR-077 decision 4, three players: a thrall whose engine fights
    // another player its commander's fight with stands is in that fight,
    // and that fight's tick keeps it (KeepThrallsInFight)
    if (target != 0 && target != opponent && fighting.count(target) != 0) {
      spdlog::info("PartOne::TickFights - hostility: thrall {:x} of {:x} "
                   "stays in its commander's fight with {:x}, which its "
                   "engine fights, past the end of the fight with {:x} "
                   "(ADR-077 decision 4)",
                   thrallId, commanderId, target, opponent);
      continue;
    }
    // ADR-077 decision 4: its commander's fight
    // is its side's, and every hit between the two sides kept it, its own
    // swings and the opponent's on it included, so a thrall still fighting
    // the opponent kept it on and stands down only here, with the rest of
    // its side; a pair of its own with the opponent is quiet as long, or
    // stood apart, and ends with it (TickFights' sidesEnd). Assumed, though
    // unread: a thrall in a fight its own engine began stands down at the one
    // Actor.StopCombat below; if its engine fights on, its next hit on the
    // other side begins the sides' fight again
    // (ActionListener::NotifyHostility), so the record follows the engine
    // either way. The read that settles it is its host's state stream
    // (SetHostedState, GetHostedCombatTarget) naming no target within a few
    // seconds of the StopCombat
    const std::vector<std::optional<
      std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
      noArgs;
    SpSnippet("Actor", "StopCombat", noArgs, thrallId)
      .Execute(&commander, SpSnippetMode::kNoReturnResult);
    stood.push_back(thrallId);
    spdlog::info("PartOne::TickFights - hostility: thrall {:x} of {:x} "
                 "stands down with its commander's fight with {:x}: "
                 "Actor.StopCombat to its commander's game ("
                 "design A)",
                 thrallId, commanderId, opponent);
  }
  for (auto it = pImpl->thrallsInFights.begin();
       it != pImpl->thrallsInFights.end();) {
    if (it->second.commander == commanderId &&
        it->second.opponent == opponent) {
      it = pImpl->thrallsInFights.erase(it);
    } else {
      ++it;
    }
  }
  return stood;
}

namespace {
// the cells the server's grid gives a player
// at `pos`: the 3x3 of exterior grid cells around it (4096 units a side, the
// squares with no CELL in any file skipped), or its interior alone
// each reached cell with its ring: 0 the player's own square, 1 a
// neighbour (the nearness the cold start ranks by); an
// interior is its own square
std::vector<std::pair<uint32_t, uint8_t>> ReachCells(
  const WorldState& worldState, uint32_t cellOrWorld, const NiPoint3& pos)
{
  std::vector<std::pair<uint32_t, uint8_t>> cells;
  for (int dx = -1; dx <= 1; ++dx) {
    for (int dy = -1; dy <= 1; ++dy) {
      const NiPoint3 at{ pos.x + 4096.f * static_cast<float>(dx),
                         pos.y + 4096.f * static_cast<float>(dy), pos.z };
      if (const auto cell = worldState.CellOf(cellOrWorld, at)) {
        const uint8_t ring =
          static_cast<uint8_t>(std::max(std::abs(dx), std::abs(dy)));
        const auto it =
          std::find_if(cells.begin(), cells.end(),
                       [&](const auto& c) { return c.first == *cell; });
        if (it == cells.end()) {
          cells.emplace_back(*cell, ring);
        } else if (ring < it->second) {
          it->second = ring;
        }
      }
    }
  }
  return cells;
}

// the player actor `formId` while a user plays it
MpActor* PlayerActor(PartOne& partOne, uint32_t formId)
{
  const auto& form = partOne.worldState.LookupFormByIdNoLoad(formId);
  MpActor* actor = form ? form->AsActor() : nullptr;
  return actor &&
      partOne.serverState.UserByActor(actor) != Networking::InvalidUserId
    ? actor
    : nullptr;
}

// the word naming `actor`'s simulator, as the cell table answers it, to every
// game that hears the actor, the record ahead of it to the game the word
// names, the host's or another's, so that game's promote places its copy at
// the record (a host swap's Release runs after the grant has named the new
// host, so its flip names the new host too and carries the keyframe)
void SendSimulatorWord(PartOne& partOne, MpActor& actor)
{
  const uint32_t simulator = partOne.SimulatorOf(actor);
  if (MpActor* sim = PlayerActor(partOne, simulator)) {
    partOne.SendActorKeyframe(actor, *sim);
  }
  actor.UpdateHoster(simulator);
}

// the actors of `cell` that `viewer`'s game sees flip their hosted flag:
// the host's own from now, hosted by other on every other screen (and on
// every screen while `host` is nobody)
void FlipHostedFlags(PartOne& partOne, MpActor& viewer, uint32_t cell,
                     MpActor* host)
{
  for (MpObjectReference* emitter : viewer.GetEmitters()) {
    MpActor* actor = emitter ? emitter->AsActor() : nullptr;
    if (!actor ||
        partOne.serverState.UserByActor(actor) != Networking::InvalidUserId) {
      continue;
    }
    if (partOne.worldState.CellOf(*actor) != cell) {
      continue;
    }
    // the per-actor rows survive a grant or a release they do not concern
    // (ADR-047's follows and margin holds, ADR-052's claims): the word
    // names the simulator the table answers, which is the host for an actor
    // with no row (a grant into the cell ends the follow and margin rows into
    // it and passes over a claim, ADR-073 decision 6, so a claimed
    // actor's word names its holder)
    SendSimulatorWord(partOne, *actor);
  }
}

void ApplyHostDecisions(PartOne& partOne,
                        const rust::Vec<skymp::rules::HostDecision>& decisions)
{
  for (const auto& d : decisions) {
    switch (d.kind) {
      case skymp::rules::HostKind::Grant: {
        spdlog::info("PartOne - cell-host: {:x} hosts cell {:x} at epoch {}",
                     d.player, d.cell, d.epoch);
        partOne.NoteCellHostDecision(PartOne::CellHostNote::Grant, d.cell);
        // no prop row changes at a grant (A7): a resting prop names nobody, so
        // the new host simulates it by
        // default, and a live row stays its owner's until its rest's word
        // ADR-068 rung 3: the grant ends the release read the cell's
        // last release left open; from here the old host's epoch stands
        // behind the cell's (wire-rules script_state)
        partOne.GetScriptStates().granted(d.cell);
        MpActor* host = PlayerActor(partOne, d.player);
        if (!host) {
          break;
        }
        // ADR-068 rung 3 (the script record): the cell's recorded
        // references the new host's game sees (FlipHostedFlags' walk of its
        // emitters; an actor's scripts are its simulator's, a later rung's)
        // go to it right ahead of the grant on the same ordered channel, at
        // once, so its engine applies each record before its gate opens for
        // the cell; each record's sequence seeds the object's first
        // (ScriptCalls::seed, a max), so after a restart the next relay
        // takes a number above the one the record is stamped with
        for (MpObjectReference* emitter : host->GetEmitters()) {
          if (!emitter || emitter->AsActor() || !emitter->GetScriptState() ||
              partOne.worldState.CellOf(*emitter) != d.cell) {
            continue;
          }
          ScriptStateApplyMessage apply;
          if (!emitter->BuildScriptStateApply(apply)) {
            continue;
          }
          partOne.GetScriptCalls().seed(apply.formId, apply.seq);
          partOne.GetSendTarget().Send(partOne.serverState.UserByActor(host),
                                       apply, true);
          // the graph variables served with it
          spdlog::info("[verb:scripts] script state {:x} served to {:x} "
                       "ahead of its grant of cell {:x}: {} script(s), seq "
                       "{}, view '{}', {} graph variable(s)",
                       apply.formId, host->GetFormId(), d.cell,
                       apply.scripts.size(), apply.seq,
                       apply.event.value_or(""),
                       apply.graphVars ? apply.graphVars->size() : 0);
        }
        HostGrantMessage grant;
        grant.cell = d.cell;
        grant.epoch = d.epoch;
        // the hour the cell's last host left it, once: its reset is the new
        // host's engine's to judge
        grant.leftHour = partOne.TakeCellLeftHour(d.cell);
        partOne.GetSendTarget().Send(partOne.serverState.UserByActor(host),
                                     grant, true);
        FlipHostedFlags(partOne, *host, d.cell, host);
        partOne.ReplayHeldSightings(d.cell, *host);
        // the C-entry: the trigger enters held while nobody hosted
        // the cell, judged again now, after the grant's word on the same
        // ordered channel; the host's client plays a relayed entry only once
        // its grant's pass has opened the gate (RelayedActivationService,
        // ScriptStateService.afterHosting)
        partOne.GetActionListener().ReplayHeldTriggerEntries(d.cell);
        break;
      }
      case skymp::rules::HostKind::Release: {
        spdlog::info(
          "PartOne - cell-host: {:x} stops hosting cell {:x} (epoch {})",
          d.player, d.cell, d.epoch);
        partOne.NoteCellHostDecision(PartOne::CellHostNote::Release, d.cell);
        // ADR-068 rung 3: the old host's release read of the cell's
        // references, at the epoch it released, is taken while nobody hosts
        // the cell (wire-rules script_state; the next grant ends it)
        partOne.GetScriptStates().released(d.cell, d.player, d.epoch);
        MpActor* old = PlayerActor(partOne, d.player);
        if (!old) {
          break;
        }
        HostReleaseMessage release;
        release.cell = d.cell;
        release.epoch = d.epoch;
        partOne.GetSendTarget().Send(partOne.serverState.UserByActor(old),
                                     release, true);
        FlipHostedFlags(partOne, *old, d.cell, nullptr);
        break;
      }
      case skymp::rules::HostKind::Unhosted:
        spdlog::info("PartOne - cell-host: cell {:x} is unhosted, frozen at "
                     "its record (epoch {} kept)",
                     d.cell, d.epoch);
        partOne.NoteCellHostDecision(PartOne::CellHostNote::Unhosted, d.cell);
        partOne.NoteCellLeft(d.cell);
        break;
      case skymp::rules::HostKind::ClaimEnded:
      case skymp::rules::HostKind::ClaimGone: {
        // ADR-052, ADR-073 decision 6: a claim's last purpose ended (its
        // lease, its release, its quest's
        // stop, its alias's fill, the actor's death, or its holder's
        // departure, silence or unload), or (ADR-060) a thrall's commander
        // left the server (ClaimGone); the cell's rule names the simulator
        // again and the word follows, so no actor stays a puppet nobody
        // simulates
        auto& form = partOne.worldState.LookupFormByIdNoLoad(d.actor);
        MpActor* actor = form ? form->AsActor() : nullptr;
        uint32_t simulator = actor ? partOne.SimulatorOf(*actor) : 0u;
        const bool gone = d.kind == skymp::rules::HostKind::ClaimGone;
        // a
        // departing commander that hosts the actor's cell is the cell's
        // rule's answer through its grace, and the leaver gets no word (its
        // user is gone from the transport; the keyframe threw). The actor
        // waits for its cell's next host
        const bool leaverSimulates = gone && simulator == d.player;
        if (leaverSimulates) {
          simulator = 0;
        }
        if (!gone) {
          spdlog::info("[verb:npc-talk] the claim on {:x} in cell {:x} ended "
                       "with {}; the cell's rule stands (owner epoch {}): "
                       "{:x} simulates it{}",
                       d.actor, d.cell,
                       std::string(skymp::rules::claim_end_name(d.why)),
                       d.epoch, simulator,
                       simulator == d.player ? ", its holder still" : "");
        } else {
          spdlog::info("[verb:npc-talk] the claim on {:x} in cell {:x} ended "
                       "with its claimant {:x}'s departure; {:x} simulates "
                       "it (ADR-052, ADR-060){}",
                       d.actor, d.cell, d.player, simulator,
                       leaverSimulates ? ", the claimant hosting the cell: "
                                         "the word waits for its next host"
                                       : "");
        }
        // a claim's end where the rule names the holder itself (a host's own
        // lead or talk) sends nothing: the keyframe would set the actor its
        // engine runs back to its record
        if (actor && (gone || simulator != d.player)) {
          if (MpActor* sim = PlayerActor(partOne, simulator)) {
            partOne.SendActorKeyframe(*actor, *sim);
          }
          actor->UpdateHoster(simulator);
        }
        // a mount's row ends here too (the rider's departure, the horse's
        // death): the games that heard who rode it hear that nobody does
        if (actor) {
          partOne.SyncRiderWord(*actor);
        }
        break;
      }
      case skymp::rules::HostKind::ClaimWaited: {
        // ADR-063: a claim that waited for the actor's furniture exit was
        // judged again at the stand or at the bound; a grant moves the
        // simulator as ClaimActor's does, the record ahead of the word
        auto& form = partOne.worldState.LookupFormByIdNoLoad(d.actor);
        MpActor* actor = form ? form->AsActor() : nullptr;
        const auto verdict = static_cast<PartOne::ClaimVerdict>(d.why);
        MpActor* claimant = PlayerActor(partOne, d.player);
        if (verdict == PartOne::ClaimVerdict::Granted && actor && claimant) {
          spdlog::info("[verb:npc-talk] {:x}'s claim on {:x} in cell {:x}, "
                       "waited through its furniture exit, is granted (owner "
                       "epoch {}): it simulates the actor",
                       d.player, d.actor, d.cell, d.epoch);
          partOne.SendActorKeyframe(*actor, *claimant);
          actor->UpdateHoster(d.player);
        } else {
          spdlog::warn("[verb:npc-talk] {:x}'s claim on {:x} in cell {:x}, "
                       "waited through its furniture exit, is judged again: "
                       "verdict {}; {:x} simulates it",
                       d.player, d.actor, d.cell, d.why,
                       actor ? partOne.SimulatorOf(*actor) : 0u);
        }
        break;
      }
      case skymp::rules::HostKind::HoldEnded: {
        // a hold in another host's cell (ADR-047's margin) ended with
        // its holder's unload of the cell or its departure: the cell's rule
        // names its host again and the word follows, as a claim's end has
        // it, so the host's game runs the actor instead of keeping a puppet
        // nobody simulates (which a dialogue's claim on it could never
        // reach: the claim moves no simulator, so no word answers it)
        auto& form = partOne.worldState.LookupFormByIdNoLoad(d.actor);
        MpActor* actor = form ? form->AsActor() : nullptr;
        const uint32_t simulator = actor ? partOne.SimulatorOf(*actor) : 0u;
        spdlog::info("[verb:npc-handoff] the hold on {:x} in cell {:x} "
                     "ended with its holder {:x}'s {}; {:x} simulates it",
                     d.actor, d.cell, d.player,
                     d.why == 1 ? "departure" : "unload", simulator);
        if (actor && simulator != 0 && simulator != d.player) {
          if (MpActor* sim = PlayerActor(partOne, simulator)) {
            partOne.SendActorKeyframe(*actor, *sim);
          }
          actor->UpdateHoster(simulator);
        }
        break;
      }
      case skymp::rules::HostKind::SummonGone: {
        // ADR-060 as amended:
        // a departure dispels what its player summoned: the
        // summon dispels on every game but the leaver's, which is already
        // gone; the dispel deletes the actor, so no word names a simulator
        // for it
        const auto& form = partOne.worldState.LookupFormByIdNoLoad(d.actor);
        MpActor* summon = form ? form->AsActor() : nullptr;
        if (summon) {
          partOne.DispelSummon(*summon, "its caster's departure");
        } else {
          partOne.ForgetSummon(d.actor);
        }
        break;
      }

      case skymp::rules::HostKind::ThrallExpired: {
        // ADR-060 as amended: a
        // thrall's commander left, a full thrall's (Dead Thrall's) as a
        // timed one's, and no engine runs its effect now, so the server's
        // word ends it at once (MpActor::KillThrall: a raise that runs the
        // ash script turns the body to ash on the games still listening,
        // never the leaver's; Dead Thrall's body stays, to be raised again).
        // It comes ahead of the departure's ClaimGone for the same actor, so
        // the cell's simulator is handed a body and never promotes a living
        // copy no effect holds
        auto& form = partOne.worldState.LookupFormByIdNoLoad(d.actor);
        MpActor* actor = form ? form->AsActor() : nullptr;
        if (actor && !actor->IsDead()) {
          spdlog::info("[verb:npc-fate] {:x} dies at its commander {:x}'s "
                       "departure: its thrall's effect is no engine's now, "
                       "so the server's word ends it (ADR-060 as "
                       "amended)",
                       d.actor, d.player);
          actor->KillThrall(d.player);
          // wire-rules actor_looks: the looks its commander's
          // engine drew on it (Undead FX's decay shader at -1 s) end with
          // it; no engine draws them now and no Stop will come, so no later
          // loader's create word serves them on the body (the ash's own
          // shader calls are the server's word, never kept)
          if (const size_t forgotten = partOne.ForgetActorLooks(d.actor)) {
            spdlog::info("[verb:npc-fate] {:x}'s {} kept look(s) forgotten "
                         "at its death: no engine draws them now ("
                         "ADR-060 as amended)",
                         d.actor, forgotten);
          }
        }
        break;
      }
      default:
        break;
    }
  }
}
}

void PartOne::RefreshReach(MpActor& player)
{
  const uint32_t cellOrWorld =
    player.GetCellOrWorld().ToFormId(worldState.espmFiles);
  const NiPoint3& pos = player.GetPos();
  const Impl::Square square{
    cellOrWorld, static_cast<int32_t>(std::floor(pos.x / 4096.f)),
    static_cast<int32_t>(std::floor(pos.y / 4096.f))
  };
  const auto it = pImpl->lastSquareByPlayer.find(player.GetFormId());
  if (it != pImpl->lastSquareByPlayer.end() && it->second == square) {
    return;
  }
  pImpl->lastSquareByPlayer[player.GetFormId()] = square;
  SendFates(player, cellOrWorld, pos);
  const auto reached = ReachCells(worldState, cellOrWorld, pos);
  std::vector<uint32_t> cells;
  std::vector<uint8_t> rings;
  for (const auto& [cell, ring] : reached) {
    cells.push_back(cell);
    rings.push_back(ring);
  }
  // A7: a cell in the player's
  // reach ends its unload state for props there, as a follow vouches by
  // loaded or reach (a load report a seat never sent would otherwise refuse
  // it for good)
  pImpl->props->props_reached(
    player.GetFormId(),
    rust::Slice<const uint32_t>(cells.data(), cells.size()));
  ApplyHostDecisions(*this,
                     pImpl->cells->reach_ranked(
                       player.GetFormId(),
                       rust::Slice<const uint32_t>(cells.data(), cells.size()),
                       rust::Slice<const uint8_t>(rings.data(), rings.size()),
                       SteadyNowMs()));
}

uint16_t PartOne::FateRollLevel(MpActor& loader, uint32_t cellOrWorld,
                                int16_t sx, int16_t sy)
{
  const auto levelOf = [](MpActor& actor) -> std::optional<uint16_t> {
    const auto record = actor.GetActorValueRecord();
    if (!record) {
      return std::nullopt;
    }
    return std::max<uint16_t>(1, record->level);
  };
  const auto& rule = worldState.npcRollLevel;
  if (rule == "fixed") {
    return std::max<uint16_t>(1, worldState.npcRollLevelFixed);
  }
  if (rule == "loader") {
    return levelOf(loader).value_or(1);
  }
  // the party: every player online with a record; near, those within
  // kFateRing squares of the loader's square in its world or cell
  std::vector<uint16_t> near;
  std::vector<uint16_t> online;
  for (Networking::UserId userId = 0; userId <= serverState.maxConnectedId;
       ++userId) {
    MpActor* actor = serverState.ActorByUser(userId);
    if (!actor) {
      continue;
    }
    const auto level = levelOf(*actor);
    if (!level) {
      continue;
    }
    online.push_back(*level);
    if (actor->GetCellOrWorld().ToFormId(worldState.espmFiles) !=
        cellOrWorld) {
      continue;
    }
    const auto ax = static_cast<int16_t>(actor->GetPos().x / 4096);
    const auto ay = static_cast<int16_t>(actor->GetPos().y / 4096);
    if (std::abs(ax - sx) <= kFateRing && std::abs(ay - sy) <= kFateRing) {
      near.push_back(*level);
    }
  }
  const auto& party = near.empty() ? online : near;
  if (party.empty()) {
    return levelOf(loader).value_or(1);
  }
  if (rule == "party-min") {
    return *std::min_element(party.begin(), party.end());
  }
  // party-mean, and any rule word ScampServer did not recognize (it warns)
  uint32_t sum = 0;
  for (const auto level : party) {
    sum += level;
  }
  return std::max<uint16_t>(
    1, static_cast<uint16_t>(sum / static_cast<uint32_t>(party.size())));
}

bool PartOne::EnsureFated(MpActor& actor, MpActor& loader,
                          const MpActor* walker)
{
  // a game-file actor alone, as the walk's: a server-made NPC rolls at its
  // placement (PlaceAtMe)
  if (actor.GetFormId() >= 0xff000000 || !actor.CanRollFate()) {
    return false;
  }
  const NiPoint3& loaderPos = loader.GetPos();
  const uint16_t level = FateRollLevel(
    loader, loader.GetCellOrWorld().ToFormId(worldState.espmFiles),
    static_cast<int16_t>(loaderPos.x / 4096),
    static_cast<int16_t>(loaderPos.y / 4096));
  if (!actor.RollFateIfUnrolled(level)) {
    return false;
  }
  // the actor's square as the pass fates it (the grid's own, truncated
  // toward zero). The games in its 3x3 get their create word now, the fate
  // ahead of it (onSubscribe), and the walker gets it in its batch; every
  // other game whose pass has fated the square, the ring beyond the 3x3,
  // hears it here, as that pass will not come there again
  const uint32_t cellOrWorld =
    actor.GetCellOrWorld().ToFormId(worldState.espmFiles);
  const NiPoint3& pos = actor.GetPos();
  const auto sx = static_cast<int16_t>(pos.x / 4096);
  const auto sy = static_cast<int16_t>(pos.y / 4096);
  const Impl::Square square{ cellOrWorld, sx, sy };
  const auto& inReach =
    worldState.GetGrids()[cellOrWorld].grid->GetNeighboursByPosition(sx, sy);
  ActorFateMessage msg;
  msg.fates.push_back(FateOf(worldState, actor));
  size_t told = 0;
  for (Networking::UserId userId = 0; userId <= serverState.maxConnectedId;
       ++userId) {
    MpActor* player = serverState.ActorByUser(userId);
    if (!player || player == walker || inReach.count(player)) {
      continue;
    }
    const auto fated = pImpl->fatedSquares.find(player->GetFormId());
    if (fated == pImpl->fatedSquares.end() || !fated->second.count(square)) {
      continue;
    }
    GetSendTarget().Send(userId, msg, true);
    ++told;
  }
  spdlog::info("PartOne - npc-fate: {:x} fated at level {} ({:x}'s) at its "
               "first serve; its fate sent to {} game(s) beyond its 3x3 "
               "whose pass fated its square ({}, {}) in {:x}",
               actor.GetFormId(), level, loader.GetFormId(), told, sx, sy,
               cellOrWorld);
  return true;
}

void PartOne::SendFates(MpActor& player, uint32_t cellOrWorld,
                        const NiPoint3& pos)
{
  const auto userId = serverState.UserByActor(&player);
  if (userId == Networking::InvalidUserId || !worldState.HasEspm()) {
    return;
  }
  // the grid's own squares (MpObjectReference's GetGridPos truncates toward
  // zero), so the loaded chunks and the listeners' grid agree
  const auto sx = static_cast<int16_t>(pos.x / 4096);
  const auto sy = static_cast<int16_t>(pos.y / 4096);
  auto& fated = pImpl->fatedSquares[player.GetFormId()];
  std::vector<Impl::Square> fresh;
  for (int16_t dx = -kFateRing; dx <= kFateRing; ++dx) {
    for (int16_t dy = -kFateRing; dy <= kFateRing; ++dy) {
      const Impl::Square square{ cellOrWorld, sx + dx, sy + dy };
      if (fated.insert(square).second) {
        fresh.push_back(square);
      }
    }
  }
  if (fresh.empty()) {
    return;
  }
  // the ring's records loaded now, rolled at the level the setting's rule
  // gives (ADR-049 decision 1 and its setting: the loader's own, the
  // party's mean or low end, or a number)
  const uint16_t level = FateRollLevel(player, cellOrWorld, sx, sy);
  worldState.fateLoaderLevel = level;
  worldState.LoadChunksAround(cellOrWorld, sx, sy, kFateRing);
  worldState.fateLoaderLevel.reset();

  auto& grid = *worldState.GetGrids()[cellOrWorld].grid;
  std::set<uint32_t> seen;
  ActorFateMessage msg;
  size_t sent = 0;
  size_t placed = 0;
  const auto flush = [&] {
    if (!msg.fates.empty()) {
      GetSendTarget().Send(userId, msg, true);
      sent += msg.fates.size();
      msg.fates.clear();
    }
  };
  for (const auto& square : fresh) {
    const int32_t x = std::get<1>(square);
    const int32_t y = std::get<2>(square);
    for (MpObjectReference* ref : grid.GetNeighboursByPosition(
           static_cast<int16_t>(x), static_cast<int16_t>(y))) {
      if (!ref || ref->GetFormId() >= 0xff000000) {
        continue;
      }
      MpActor* actor = ref->AsActor();
      if (actor &&
          serverState.UserByActor(actor) != Networking::InvalidUserId) {
        continue;
      }
      // ADR-049: a placed leveled item the server rolls (XLIB, one item a
      // roll), rolled here at this pass's level when nothing rolled it yet
      if (!actor && !ref->IsRollablePlacement()) {
        continue;
      }
      const NiPoint3& at = ref->GetPos();
      if (static_cast<int16_t>(at.x / 4096) != x ||
          static_cast<int16_t>(at.y / 4096) != y) {
        continue; // a neighbour of the square, listed under its own
      }
      if (!seen.insert(ref->GetFormId()).second) {
        continue;
      }
      if (!actor) {
        ref->RollLeveledPickIfUnrolled(level);
        if (ref->GetLeveledPick()) {
          msg.fates.push_back(PlacementFateOf(*ref));
          ++placed;
          if (msg.fates.size() >= kFatesPerMessage) {
            flush();
          }
        }
        continue;
      }
      // an actor loaded where no game had it in reach (a lookup, another
      // actor's square change), so served to none, rolls here at this pass's
      // level; its fate rides this batch, and EnsureFated tells the other
      // games whose pass has fated the square
      EnsureFated(*actor, player, &player);
      msg.fates.push_back(FateOf(worldState, *actor));
      if (msg.fates.size() >= kFatesPerMessage) {
        flush();
      }
    }
  }
  flush();
  if (sent) {
    spdlog::info("PartOne - npc-fate: {:x} (user {}) sent {} fate(s) for {} "
                 "new square(s) around ({}, {}) in {:x} at level {}, {} of "
                 "them placed leveled items",
                 player.GetFormId(), userId, sent, fresh.size(), sx, sy,
                 cellOrWorld, level, placed);
  }
}

void PartOne::OnCellLoaded(MpActor& player, uint32_t cell, bool loaded)
{
  RefreshReach(player);
  // ADR-065 system 1: the cell's actors
  // with a record are served again at the load, so a seat whose engine
  // attached the cell applies each record before the actor's first frame
  // there (the create word's copy may predate the record, or the engine's
  // 5x5 may run ahead of the server's 3x3); the receiver's hash compare
  // makes a repeat free
  std::vector<MpActor*> inCell;
  if (loaded) {
    size_t served = 0;
    for (MpObjectReference* emitter : player.GetEmitters()) {
      MpActor* actor = emitter ? emitter->AsActor() : nullptr;
      if (!actor || actor == &player ||
          serverState.UserByActor(actor) != Networking::InvalidUserId ||
          worldState.CellOf(*actor) != cell) {
        continue;
      }
      inCell.push_back(actor);
      ChangeFormApplyMessage apply;
      if (actor->BuildChangeFormApply(apply)) {
        player.SendToUser(apply, true);
        ++served;
      }
    }
    if (served > 0) {
      spdlog::info("[verb:change-form] cell {:x} loaded by {:x}: {} record(s) "
                   "served",
                   cell, player.GetFormId(), served);
    }
  }
  if (loaded) {
    // the end of the unload's state below: the player's prop claims and
    // samples in the cell are judged again
    pImpl->props->props_loaded(player.GetFormId(), cell);
  } else {
    // A7: the player's 3D of
    // every prop in the cell went with the cell, so its stream ends with no
    // final sample; its live rows there return to the host by default with
    // the word (player 0), as its departure's would, and until its load
    // report, or the cell's return to its reach, its grants and wakes there
    // are refused (Away): an unloading host still hosts through its grace,
    // and its late wake or claim would otherwise take the prop back
    for (const auto& r :
         pImpl->props->props_unloaded(player.GetFormId(), cell)) {
      const auto told = SendPropOwnerWord(r.refr, 0, r.epoch);
      spdlog::info("[verb:prop-physics] prop {:x}: its simulator {:x} "
                   "unloaded cell {:x}; the host's again at epoch {}; the "
                   "word to {} listener(s)",
                   r.refr, player.GetFormId(), cell, r.epoch, told);
    }
  }
  const auto nowMs = SteadyNowMs();
  ApplyHostDecisions(
    *this,
    loaded ? pImpl->cells->loaded(player.GetFormId(), cell, nowMs)
           : pImpl->cells->unloaded(player.GetFormId(), cell, nowMs));
  // ADR-060's return: a full thrall its
  // record names this player the caster of is commanded by it again once
  // its game has the thrall's cell loaded (the cells table knows the load
  // only from here on); a thrall the grid serves it later is the
  // subscribe's (onActorSubscribe). Since ADR-060's amendment,
  // the caster's departure kills its thralls, so this finds none; it stays
  // until the chaff pass
  if (loaded && !inCell.empty()) {
    ReturnThralls(player, inCell);
  }
}

void PartOne::OnDeathState(MpActor& actor, bool isDead)
{
  // a player serving its term: where it died was noted at its death
  // (NoteJailDeath, through onDying) for its respawn (JailRespawnPoint, read
  // before this call), and a respawn in its jail's cell stands it there as
  // its arrest left it
  if (actor.IsCreatedAsPlayer() && !isDead) {
    bool inJail = false;
    if (const auto noted = pImpl->jailDeaths.find(actor.GetFormId());
        noted != pImpl->jailDeaths.end()) {
      inJail = noted->second;
      pImpl->jailDeaths.erase(noted);
    }
    // any other respawn ends every fight with the player too, as the
    // single game's reload after its player's death does: a guard another
    // game runs would otherwise hold the respawned player as its target
    if (inJail) {
      OnJailRespawn(actor);
    } else {
      StopFightsWith(actor, "its respawn");
    }
  }
  // ADR-073 decision 6: an actor's death ends its claim, whatever it
  // held it for, and (ADR-060) a commanded actor's
  // death ends its commander's claim (the effect's end kills the thrall in
  // the commander's engine, vanilla's ash pile); both death paths reach here
  // (MpActor::SendAndSetDeathState), a player's actor holding none
  if (isDead) {
    const uint32_t commander = CommanderOf(actor);
    if (commander != 0) {
      if (ReleaseAnyClaim(actor) != 0) {
        spdlog::info("[verb:npc-fate] {:x} died under {:x}'s command: the "
                     "claim ends, {:x} simulates it (ADR-060)",
                     actor.GetFormId(), commander, SimulatorOf(actor));
      }
    } else {
      ApplyHostDecisions(*this, pImpl->cells->actor_died(actor.GetFormId()));
    }
  } else if (pImpl->standingUpByHost != actor.GetFormId()) {
    // a respawn the engine did not make starts a new life: its accepted
    // reanimate, spell and caster end
    actor.NoteReanimateAccepted({});
    // and a respawn its simulator's engine did not stand (the fate's sweep,
    // the console's Resurrect, the lab's respawn-ref) ends any claim on it:
    // a command whose engine never stood the body would name its commander
    // on the living actor in any cell, and that commander's cause-0 report
    // would kill it; the commander's own
    // stand-up (ResurrectByHost) keeps it
    if (const uint32_t former = ReleaseAnyClaim(actor); former != 0) {
      spdlog::info("[verb:npc-fate] {:x} stands again by a respawn its "
                   "simulator's engine did not make: {:x}'s claim ends, {:x} "
                   "simulates it (ADR-060)",
                   actor.GetFormId(), former, SimulatorOf(actor));
    }
  }
  // a player's actor alone: an NPC's death is npc-fate's and hosts nothing
  if (serverState.UserByActor(&actor) == Networking::InvalidUserId) {
    return;
  }
  const auto nowMs = SteadyNowMs();
  if (isDead) {
    spdlog::info("PartOne - cell-host: {:x} died: its cells start their "
                 "grace, no candidate until it stands",
                 actor.GetFormId());
    ApplyHostDecisions(*this, pImpl->cells->died(actor.GetFormId(), nowMs));
    SendStreamWords(*this,
                    pImpl->worldStreamer->dead(actor.GetFormId(), true));
  } else {
    spdlog::info("PartOne - cell-host: {:x} stands again: a candidate "
                 "again",
                 actor.GetFormId());
    ApplyHostDecisions(*this,
                       pImpl->cells->respawned(actor.GetFormId(), nowMs));
    SendStreamWords(*this,
                    pImpl->worldStreamer->dead(actor.GetFormId(), false));
  }
}

// degrees to radians for the snippet's rotation arguments (the client's
// moveRefrToPosition takes radians, as remoteServer's teleport converts)
static constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

void PartOne::OnActorSighting(MpActor& reporter, uint32_t refrId,
                              uint32_t worldOrCell, const NiPoint3& pos,
                              const NiPoint3& rot)
{
  // each reason a sighting is dropped, once a minute per actor: the lab
  // reads the server log, and a roster that changes nothing must say why
  static std::unordered_map<uint32_t, uint64_t> lastDropLogMs;
  const auto drop = [&](const char* why) {
    const uint64_t now = SteadyNowMs();
    auto& last = lastDropLogMs[refrId];
    if (last != 0 && now - last < 60'000) {
      return;
    }
    last = now;
    spdlog::info("PartOne - npc-puppet: {:x}'s sighting of {:x} at ({:.0f}, "
                 "{:.0f}, {:.0f}) in {:x} dropped: {}",
                 reporter.GetFormId(), refrId, pos.x, pos.y, pos.z,
                 worldOrCell, why);
  };
  // a sighter's own copy of an actor
  // standing where the record does not (the record in a cell another game
  // hosts, or the copy in another game's cell while the record stands
  // elsewhere) is told to MOVE to the record, cell and position, through the
  // native the client uses for a player's own cross-cell move
  // (TESModPlatform's moveRefrToPosition, the call formView's gate makes when
  // a view exists). An earlier version first met
  // this orphan and sent ObjectReference.Disable; a later case (one game's
  // Embry solid at the inn's porch while the record sat inside under c1, Hod
  // walking into it) showed the Disable never REACHED the copy: its selfId
  // went through MakeLongFormId's actor branch and the client resolves a
  // long id through a view this game no longer had (runMethod threw "Unable
  // to find form with id 0"), so the roster kept sighting the porch copy
  // every 10 s after each hide. A ghost copy is the
  // other shape: the release after a move indoors walking a copy back out.
  // The copy now travels as an ARGUMENT with its raw id and selfId 0 (a
  // static call), which the client maps to itself. A copy moved into an
  // interior this game has not loaded loses its 3D and its collision here and
  // stands at the record when that game walks in. The record's cell-or-world
  // form goes typed as both the Cell and the WorldSpace argument: the
  // client's deserializer casts and yields null for the one that does not
  // fit, so no null travels (a null argument would fault its deserializer).
  // Five orders 1.5 s apart, then one a minute, per sighter and actor
  // (TakeCopyMoveOrder). The move itself is npc-handoff's H5
  // (CONFIRMED at T3 for an engine reference moved into an unloaded interior
  // through this native). The code assumes that a copy with no view and
  // the puppet flag lands the same; and, after the release 4 s later, the
  // copy's own schedule may walk it off the record (Hod's porch record while
  // nobody hosts the street), the minute's cadence then showing as a pop.
  const auto tellToMoveToRecord = [&](MpActor& actor, uint32_t recordCell,
                                      const char* hostedBy) {
    // a body is never moved: a dead record's copy is npc-fate's,
    // killed where it stands when its view arrives
    if (actor.IsDead()) {
      return;
    }
    if (!TakeCopyMoveOrder(reporter.GetFormId(), refrId, SteadyNowMs())) {
      return;
    }
    const uint32_t recordCellOrWorld =
      actor.GetCellOrWorld().ToFormId(worldState.espmFiles);
    const NiPoint3 recordPos = actor.GetPos();
    const NiPoint3 recordRot = actor.GetAngle();
    SpSnippetObjectArgument copy;
    copy.formId = refrId;
    copy.type = "ObjectReference";
    SpSnippetObjectArgument asCell;
    asCell.formId = recordCellOrWorld;
    asCell.type = "Cell";
    SpSnippetObjectArgument asWorld;
    asWorld.formId = recordCellOrWorld;
    asWorld.type = "WorldSpace";
    const std::vector<std::optional<
      std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
      toRecord{ copy,
                asCell,
                asWorld,
                static_cast<double>(recordPos.x),
                static_cast<double>(recordPos.y),
                static_cast<double>(recordPos.z),
                static_cast<double>(recordRot.x * kDegToRad),
                static_cast<double>(recordRot.y * kDegToRad),
                static_cast<double>(recordRot.z * kDegToRad) };
    SpSnippet("TESModPlatform", "moveRefrToPosition", toRecord, 0)
      .Execute(&reporter, SpSnippetMode::kNoReturnResult);
    spdlog::info(
      "PartOne - npc-puppet: {:x}'s own copy of {:x} told to move "
      "to the record at ({:.0f}, {:.0f}, {:.0f}) in {:x} (the "
      "record's cell {:x} is {}; the copy stood at ({:.0f}, {:.0f}, "
      "{:.0f}) in {:x} here)",
      reporter.GetFormId(), refrId, recordPos.x, recordPos.y, recordPos.z,
      recordCellOrWorld, recordCell, hostedBy, pos.x, pos.y, pos.z,
      worldOrCell);
  };
  // a game-file actor alone (the validator's bound too); a player's actor
  // never
  if (refrId >= 0xff000000) {
    return drop("not a game-file id");
  }
  const auto cell = worldState.CellOf(worldOrCell, pos);
  if (!cell) {
    return drop("no cell at that position");
  }
  const auto host = GetCellHost(*cell);
  if (!host.hosted || host.player != reporter.GetFormId()) {
    // another game's cell, or nobody's yet: that host reports it, or the
    // grant comes first and replays what it held
    // a record the server holds already, standing in another cell than the
    // copy; an actor with no record is its host's roster's to create, never
    // a sighter's (the loader's disabled filters yield to the host's engine
    // alone)
    const auto& sightedForm = worldState.LookupFormByIdNoLoad(refrId);
    MpActor* sighted = sightedForm ? sightedForm->AsActor() : nullptr;
    std::optional<uint32_t> recordCell;
    if (sighted &&
        serverState.UserByActor(sighted) == Networking::InvalidUserId) {
      recordCell = worldState.CellOf(*sighted);
    }
    const bool recordElsewhere = recordCell && *recordCell != *cell;
    // never the record's own host: its engine is the truth (branch (a)'s
    // rule and the view's gate's, formView)
    const MpActor* recordHost =
      recordElsewhere ? worldState.HostOf(*sighted) : nullptr;
    if (!host.hosted) {
      // a copy in a cell nobody hosts while another game's engine runs the
      // record in another cell, a worldspace apart or not: that engine owns
      // the actor (ADR-063), so the copy goes to the record, and the sighting
      // is not held, since a later grant of this cell would replay the copy's
      // stale place over the record. A record no engine runs is held for the
      // grant as before, the granted engine placing it (ADR-047)
      if (recordElsewhere && recordHost && recordHost != &reporter) {
        // and this reporter's earlier hold of the copy's place goes with it
        if (auto it = pImpl->heldSightings.find(*cell);
            it != pImpl->heldSightings.end()) {
          auto& held = it->second;
          held.erase(std::remove_if(held.begin(), held.end(),
                                    [&](const Impl::HeldSighting& h) {
                                      return h.reporter ==
                                        reporter.GetFormId() &&
                                        h.refrId == refrId;
                                    }),
                     held.end());
          if (held.empty()) {
            pImpl->heldSightings.erase(it);
          }
        }
        tellToMoveToRecord(*sighted, *recordCell, "another game's");
        return drop("the cell is nobody's yet, and its record stands in a "
                    "cell another game hosts");
      }
      HoldSighting(reporter.GetFormId(), *cell, refrId, worldOrCell, pos, rot);
    } else if (recordElsewhere && recordHost != &reporter) {
      // a copy in another game's cell while the record stands elsewhere: the
      // copy follows the record, never the record the copy
      tellToMoveToRecord(*sighted, *recordCell,
                         recordHost ? "another game's"
                                    : "nobody's, frozen at the record");
    }
    return drop(host.hosted ? "the cell is another game's"
                            : "the cell is nobody's yet");
  }
  // the record, loaded on demand where the game files place it; the host's
  // engine has it attached and enabled, so the loader's disabled filters
  // yield (an initially disabled placement a quest enabled, a child of a
  // marker that is on now)
  const auto& form = worldState.LookupFormById(refrId, nullptr, true);
  MpActor* actor = form ? form->AsActor() : nullptr;
  if (!actor) {
    return drop("no actor record loads for it");
  }
  if (serverState.UserByActor(actor) != Networking::InvalidUserId) {
    return drop("a player's actor");
  }
  const auto standing = worldState.CellOf(*actor);
  if (standing && *standing == *cell) {
    // already where the host's engine has it:
    // the usual case, silent.
    // But a roster names only an actor its game holds no form
    // for, and the grid serves a game the 3x3 squares around its own player
    // alone, the grant's word going to the actors its game already hears
    // (FlipHostedFlags). The host of Bleak Falls Temple 0x371de stood
    // two squares west of 0x380b3 and 0x380b5, so her game held no form for
    // them and kept them AI-off puppets through trigger 0x38098's wake-up,
    // which the guest's step fired; her game took them seconds later, as she
    // walked closer, and 0x380b3 never stood. The actor's own pass subscribes
    // its simulator wherever it stands (ForceSubscriptionsUpdate),
    // so the host's game gets the CreateActor with the word false within a
    // roster, whatever the distance
    if (worldState.HostOf(*actor) == &reporter &&
        actor->GetListeners().count(&reporter) == 0) {
      actor->ForceSubscriptionsUpdate();
      if (actor->GetListeners().count(&reporter) == 0) {
        return drop("its host hears nothing of it and its grid pass "
                    "subscribed nothing");
      }
      // and every game that hears the actor hears the word now: the grant's
      // flip reached only the actors the new host's game heard, so a
      // follower whose follow the grant ended, still within the actor's
      // 3x3, would keep its own "not hosted by other" while the host's
      // engine took the actor up, two engines running it (ADR-063). The
      // host hears its "false" a second time, which changes nothing
      actor->UpdateHoster(reporter.GetFormId());
      spdlog::info("PartOne - npc-puppet: {:x}'s roster names {:x} in its "
                   "cell {:x} at ({:.0f}, {:.0f}, {:.0f}), beyond its grid; "
                   "subscribed to its host",
                   reporter.GetFormId(), refrId, *cell, pos.x, pos.y, pos.z);
    }
    return;
  }
  if (MpActor* other = worldState.HostOf(*actor);
      other && other != &reporter) {
    // hosted by another game where the record stands: its word, not this
    // one's; the records meet at a handoff (npc-handoff); the sighter's copy
    // goes to the record (tellToMoveToRecord above)
    tellToMoveToRecord(*actor, standing.value_or(0), "another game's");
    return drop("its record stands in a cell another game hosts");
  }
  spdlog::info("PartOne - npc-puppet: {:x} sights {:x} at ({:.0f}, {:.0f}, "
               "{:.0f}) in {:x}, cell {:x}; the record stood in {:x}",
               reporter.GetFormId(), refrId, pos.x, pos.y, pos.z, worldOrCell,
               *cell, standing.value_or(0));
  const uint32_t before = SimulatorOf(*actor);
  // the three sets of MpActor::Teleport without its message (the actor has
  // no game of its own): the new grid, then the position subscribes it and
  // CreateActor carries the word to every game in reach
  actor->SetCellOrWorldObsolete(
    FormDesc::FromFormId(worldOrCell, worldState.espmFiles));
  actor->SetPos(pos);
  actor->SetAngle(rot);
  // a game that heard the actor before the move keeps the word its old cell
  // gave it, and no grant's flip may reach the actor again: a held sighting's
  // replay runs right after its grant's flip, which walked past the actor
  // while its record stood in another cell, and a later grant of that cell
  // walks past it standing here. So the move that changes the simulator
  // sends its word itself, as a flip does (ADR-047, ADR-063): otherwise the
  // reporter's game keeps the copy its engine runs as an AI-off puppet
  // settled at the old record's place. A move under the same simulator
  // sends nothing: every game that hears the actor holds its word already
  if (SimulatorOf(*actor) != before) {
    SendSimulatorWord(*this, *actor);
  }
}

bool PartOne::TakeCopyMoveOrder(uint32_t sighter, uint32_t refrId,
                                uint64_t nowMs)
{
  auto& orders =
    pImpl->copyMoveOrders[(static_cast<uint64_t>(sighter) << 32) | refrId];
  const uint64_t spacing =
    orders.count < kCopyMoveBurst ? kCopyMoveReaskMs : kCopyMoveSpacingMs;
  if (orders.count != 0 && nowMs < orders.lastMs + spacing) {
    return false;
  }
  if (orders.count < kCopyMoveBurst) {
    ++orders.count;
  }
  orders.lastMs = nowMs;
  return true;
}

void PartOne::ForgetCopyMoveOrders(uint32_t sighter)
{
  auto& orders = pImpl->copyMoveOrders;
  for (auto it = orders.begin(); it != orders.end();) {
    it = (it->first >> 32) == sighter ? orders.erase(it) : std::next(it);
  }
}

void PartOne::HoldSighting(uint32_t reporter, uint32_t cell, uint32_t refrId,
                           uint32_t worldOrCell, const NiPoint3& pos,
                           const NiPoint3& rot)
{
  const uint64_t now = SteadyNowMs();
  auto& held = pImpl->heldSightings[cell];
  // the reporter's own earlier entry for the reference gives way to this one
  // (another reporter's is its own: a roster landing last must not evict the
  // first's, or the first's grant replays nothing), and the cell's expired
  // entries go with it
  held.erase(std::remove_if(held.begin(), held.end(),
                            [&](const Impl::HeldSighting& h) {
                              return (h.reporter == reporter &&
                                      h.refrId == refrId) ||
                                now - h.heldAtMs > kHeldSightingMs;
                            }),
             held.end());
  if (held.size() >= kHeldSightingsPerCell) {
    return;
  }
  // the total across cells: full, the oldest entry anywhere makes room (the
  // newest sighting is the live one), said once in ten seconds
  if (HeldSightingsCount() >= kHeldSightingsTotal) {
    std::vector<Impl::HeldSighting>* oldestIn = nullptr;
    size_t oldestAt = 0;
    for (auto& entry : pImpl->heldSightings) {
      auto& entries = entry.second;
      for (size_t i = 0; i < entries.size(); ++i) {
        if (!oldestIn ||
            entries[i].heldAtMs < (*oldestIn)[oldestAt].heldAtMs) {
          oldestIn = &entries;
          oldestAt = i;
        }
      }
    }
    if (oldestIn) {
      oldestIn->erase(oldestIn->begin() +
                      static_cast<std::ptrdiff_t>(oldestAt));
    }
    static uint64_t lastFullLogMs = 0;
    if (lastFullLogMs == 0 || now - lastFullLogMs >= 10'000) {
      lastFullLogMs = now;
      spdlog::warn("PartOne - npc-puppet: {} sightings held across cells, "
                   "the cap: the oldest dropped for {:x}'s sighting of {:x} "
                   "in cell {:x}",
                   kHeldSightingsTotal, reporter, refrId, cell);
    }
  }
  held.push_back(
    Impl::HeldSighting{ reporter, refrId, worldOrCell, pos, rot, now });
}

void PartOne::ReplayHeldSightings(uint32_t cell, MpActor& host)
{
  auto it = pImpl->heldSightings.find(cell);
  if (it == pImpl->heldSightings.end()) {
    return;
  }
  const uint64_t now = SteadyNowMs();
  // the host's own entries leave the hold to replay; another reporter's stay
  // for its own grant while they last; the expired go
  std::vector<Impl::HeldSighting> mine;
  std::vector<Impl::HeldSighting> kept;
  for (const auto& h : it->second) {
    if (now - h.heldAtMs > kHeldSightingMs) {
      continue;
    }
    (h.reporter == host.GetFormId() ? mine : kept).push_back(h);
  }
  if (kept.empty()) {
    pImpl->heldSightings.erase(it);
  } else {
    it->second = std::move(kept);
  }
  for (const auto& h : mine) {
    OnActorSighting(host, h.refrId, h.worldOrCell, h.pos, h.rot);
  }
  if (!mine.empty()) {
    spdlog::info("PartOne - npc-puppet: {:x} hosts cell {:x}: {} sighting(s) "
                 "held before the grant replayed",
                 host.GetFormId(), cell, mine.size());
  }
}

void PartOne::SweepHeldSightings(uint64_t nowMs)
{
  for (auto it = pImpl->heldSightings.begin();
       it != pImpl->heldSightings.end();) {
    auto& held = it->second;
    held.erase(std::remove_if(held.begin(), held.end(),
                              [&](const Impl::HeldSighting& h) {
                                return nowMs - h.heldAtMs > kHeldSightingMs;
                              }),
               held.end());
    if (held.empty()) {
      it = pImpl->heldSightings.erase(it);
    } else {
      ++it;
    }
  }
}

void PartOne::ForgetHeldSightings(uint32_t reporter)
{
  size_t forgotten = 0;
  for (auto it = pImpl->heldSightings.begin();
       it != pImpl->heldSightings.end();) {
    auto& held = it->second;
    const size_t before = held.size();
    held.erase(std::remove_if(held.begin(), held.end(),
                              [&](const Impl::HeldSighting& h) {
                                return h.reporter == reporter;
                              }),
               held.end());
    forgotten += before - held.size();
    if (held.empty()) {
      it = pImpl->heldSightings.erase(it);
    } else {
      ++it;
    }
  }
  if (forgotten > 0) {
    spdlog::info("PartOne - npc-puppet: {:x} left: {} held sighting(s) of "
                 "its forgotten",
                 reporter, forgotten);
  }
}

size_t PartOne::HeldSightingsCount(std::optional<uint32_t> cell) const
{
  if (cell) {
    const auto it = pImpl->heldSightings.find(*cell);
    return it == pImpl->heldSightings.end() ? 0 : it->second.size();
  }
  size_t n = 0;
  for (const auto& entry : pImpl->heldSightings) {
    n += entry.second.size();
  }
  return n;
}

void PartOne::TickCellHostsEverySecond()
{
  const auto now = std::chrono::steady_clock::now();
  if (now - pImpl->lastCellsTick < std::chrono::seconds(1)) {
    return;
  }
  pImpl->lastCellsTick = now;
  TickCellHosts(SteadyNowMs());
  EndLostNpcThralls();
  TickDeaths(SteadyNowMs());
  TickBodies(SteadyNowMs());
  SweepHeldSightings(SteadyNowMs());
  // the C-entry: trigger enters held past their window
  GetActionListener().SweepHeldTriggerEntries(SteadyNowMs());
}

void PartOne::TickBodies(uint64_t nowMs)
{
  if (worldState.settlingBodies.empty()) {
    return;
  }
  const std::vector<uint32_t> ids(worldState.settlingBodies.begin(),
                                  worldState.settlingBodies.end());
  for (const auto id : ids) {
    auto& form = worldState.LookupFormByIdNoLoad(id);
    MpActor* actor = form ? form->AsActor() : nullptr;
    if (!actor || !actor->IsBodySettling()) {
      worldState.settlingBodies.erase(id);
      continue;
    }
    actor->SettleBodyIfDue(nowMs);
  }
}

void PartOne::EndLostNpcThralls()
{
  // ADR-063: one engine owns
  // each piece of the world: an NPC's raise names its caster's host the
  // commander (ClaimReanimated), the game whose engine ran the spell, and
  // the command row outlives a grant and an unload (wire-rules cells.rs
  // FollowKind::Commanded). Once another game runs the caster, the record
  // names two owners for one raise (the thrall's commander, the caster's
  // host), and the new host's engine holds no Reanimate effect of the
  // commander's (as the code assumes: a probe ran
  // with this rule, which ended the thrall 8 ms after the grant, before the
  // new host's engine first reported it, so it stays unread), so the
  // thrall dies by the server's word, as at its commander's departure
  // (ThrallExpired): Dead Thrall's body stays, an ash raise turns to ash on
  // every game but the commander's, whose own engine ends the effect
  // (MpActor::KillThrall). The summon's rule is the same, ended by its
  // reporting game (SummonService.releaseLostOwners). A player's own
  // thrall names its caster as its commander and is never this rule's; a
  // caster in a cell nobody hosts keeps its thrall, the cell frozen
  for (const auto& row : GetFollows()) {
    if (row.player == 0 ||
        pImpl->cells->commander_of(row.actor) != row.player) {
      continue;
    }
    auto& form = worldState.LookupFormByIdNoLoad(row.actor);
    MpActor* thrall = form ? form->AsActor() : nullptr;
    if (!thrall || thrall->IsDead()) {
      continue;
    }
    const uint32_t casterId = thrall->ReanimateAcceptedCaster();
    if (casterId == 0 || casterId == row.player) {
      continue;
    }
    auto& casterForm = worldState.LookupFormByIdNoLoad(casterId);
    MpActor* caster = casterForm ? casterForm->AsActor() : nullptr;
    if (!caster ||
        serverState.UserByActor(caster) != Networking::InvalidUserId) {
      continue;
    }
    const MpActor* host = worldState.HostOf(*caster);
    if (!host || host->GetFormId() == row.player) {
      continue;
    }
    spdlog::info("[verb:npc-fate] {:x} dies at its caster {:x}'s host "
                 "change: {:x}'s engine runs the caster now, not its "
                 "commander {:x}'s (ADR-063)",
                 row.actor, casterId, host->GetFormId(), row.player);
    thrall->KillThrall(row.player);
    // the looks its commander's engine drew on it end with it,
    // as at the departure (ThrallExpired)
    if (const size_t forgotten = ForgetActorLooks(row.actor)) {
      spdlog::info("[verb:npc-fate] {:x}'s {} kept look(s) forgotten at its "
                   "death: no engine draws them now",
                   row.actor, forgotten);
    }
  }
}

void PartOne::TickDeaths(uint64_t nowMs)
{
  if (worldState.pendingDeaths.empty()) {
    return;
  }
  const std::vector<uint32_t> ids(worldState.pendingDeaths.begin(),
                                  worldState.pendingDeaths.end());
  for (const auto id : ids) {
    auto& form = worldState.LookupFormByIdNoLoad(id);
    MpActor* actor = form ? form->AsActor() : nullptr;
    if (!actor || actor->IsDead() || !actor->HasPendingDeath()) {
      worldState.pendingDeaths.erase(id);
      continue;
    }
    if (nowMs < actor->PendingDeathSinceMs() + MpActor::kPendingDeathMs) {
      continue;
    }
    MpActor* aggressor = nullptr;
    if (const auto killerId = actor->PendingDeathAggressor()) {
      auto& killerForm = worldState.LookupFormByIdNoLoad(killerId);
      aggressor = killerForm ? killerForm->AsActor() : nullptr;
    }
    spdlog::info("[verb:npc-fate] death by the server's word on {:x}: no "
                 "report from its host within {} ms (aggressor {:x})",
                 id, MpActor::kPendingDeathMs, actor->PendingDeathAggressor());
    actor->Kill(aggressor);
  }
}

void PartOne::SetRoundTripSource(
  std::function<int64_t(Networking::UserId)> source)
{
  pImpl->roundTripSource = std::move(source);
}

int64_t PartOne::RoundTripMs(Networking::UserId userId) const
{
  return pImpl->roundTripSource ? pImpl->roundTripSource(userId) : -1;
}

void PartOne::SetSilenceSource(
  std::function<int64_t(Networking::UserId)> source)
{
  pImpl->silenceSource = std::move(source);
}

void PartOne::TickCellHosts(uint64_t nowMs)
{
  for (size_t i = 0, n = serverState.maxConnectedId; i <= n; ++i) {
    const auto userId = static_cast<Networking::UserId>(i);
    MpActor* actor = serverState.ActorByUser(userId);
    if (!actor) {
      continue;
    }
    RefreshReach(*actor);
    if (pImpl->roundTripSource) {
      const int64_t ms = pImpl->roundTripSource(userId);
      if (ms >= 0) {
        pImpl->cells->rtt(
          actor->GetFormId(),
          static_cast<uint32_t>(std::min<int64_t>(ms, UINT32_MAX)));
      }
    }
    // the quitting host: a connection silent past kStaleHostMs is stale
    // (its cells start their grace now, not at netcode's timeout), one
    // heard again is revived; -1 (unknown, the mock's users) changes
    // nothing
    if (pImpl->silenceSource) {
      const int64_t silenceMs = pImpl->silenceSource(userId);
      const bool wasStale = pImpl->staleUsers.count(userId) > 0;
      // only a host is marked: a silent visitor hosts nothing to pass on,
      // and a game's first loads after a login (3 to 5 s of silence in the
      // lab) come before any grant
      const bool hostsSomething = [&] {
        for (const auto& row : pImpl->cells->hosts()) {
          if (row.hosted && row.player == actor->GetFormId()) {
            return true;
          }
        }
        // ADR-073 decision 6: a seat holding a lead or a scene runs
        // its actor wherever it goes, so its silence is judged too (the
        // table ends those purposes at the grace)
        return pImpl->cells->holds_lead_or_scene(actor->GetFormId());
      }();
      // ADR-068 rung 4: the world streamer reads the same silence for
      // every seat (its own eligibility wants a movement report first, so a
      // login's load block is no election)
      const bool streamerStale = pImpl->streamerStaleUsers.count(userId) > 0;
      if (silenceMs >= kStaleHostMs && !streamerStale) {
        pImpl->streamerStaleUsers.insert(userId);
        SendStreamWords(*this,
                        pImpl->worldStreamer->stale(actor->GetFormId(), true));
      } else if (silenceMs >= 0 && silenceMs < kStaleHostMs && streamerStale) {
        pImpl->streamerStaleUsers.erase(userId);
        SendStreamWords(
          *this, pImpl->worldStreamer->stale(actor->GetFormId(), false));
      }
      if (silenceMs >= kStaleHostMs && !wasStale && hostsSomething) {
        pImpl->staleUsers.insert(userId);
        spdlog::info("PartOne - cell-host: {:x} (user {}) silent {} ms, "
                     "stale: its cells start their grace",
                     actor->GetFormId(), userId, silenceMs);
        ApplyHostDecisions(*this,
                           pImpl->cells->stale(actor->GetFormId(), nowMs));
      } else if (silenceMs >= 0 && silenceMs < kStaleHostMs && wasStale) {
        pImpl->staleUsers.erase(userId);
        spdlog::info("PartOne - cell-host: {:x} (user {}) heard again after "
                     "its silence, revived",
                     actor->GetFormId(), userId);
        ApplyHostDecisions(*this,
                           pImpl->cells->revived(actor->GetFormId(), nowMs));
      }
    }
  }
  ApplyHostDecisions(*this, pImpl->cells->tick(nowMs));

  // the summons' clock, the
  // backstops due dispelled, the fades done deleted
  {
    const auto due = pImpl->summons->summon_tick(nowMs);
    for (const uint32_t id : due.backstops) {
      const auto& form = worldState.LookupFormByIdNoLoad(id);
      MpActor* summon = form ? form->AsActor() : nullptr;
      if (summon) {
        DispelSummon(*summon, "its backstop, its end report never came");
      } else {
        ForgetSummon(id);
      }
    }
    for (const uint32_t id : due.faded) {
      ForgetSummon(id);
      const auto& form = worldState.LookupFormByIdNoLoad(id);
      MpActor* summon = form ? form->AsActor() : nullptr;
      if (summon && !summon->IsDeleted()) {
        summon->Delete();
        spdlog::info("[verb:summon] {:x} deleted, its fade ended "
                     "(ADR-052)",
                     id);
      }
    }
  }
}

skymp::rules::CellHost PartOne::GetCellHost(uint32_t cell) const
{
  return pImpl->cells->host_of(cell);
}

const char* PartOne::GetCellGrantKind(uint32_t cell) const
{
  const auto it = pImpl->cellGrantNotes.find(cell);
  return it == pImpl->cellGrantNotes.end() ? "none" : it->second.kind;
}

void PartOne::NoteCellHostDecision(CellHostNote note, uint32_t cell)
{
  auto& kept = pImpl->cellGrantNotes[cell];
  switch (note) {
    case CellHostNote::Grant:
      kept.kind = kept.held ? "inherited" : "fresh";
      kept.held = true;
      break;
    case CellHostNote::Release:
      // until the cell goes unhosted, the next grant is a hand-off
      kept.held = true;
      break;
    case CellHostNote::Unhosted:
      kept.held = false;
      break;
  }
}

std::vector<uint32_t> PartOne::GetCellLoaders(uint32_t cell) const
{
  std::vector<uint32_t> out;
  for (const uint32_t player : pImpl->cells->loaders_of(cell)) {
    out.push_back(player);
  }
  return out;
}

std::vector<PartOne::CellHostEntry> PartOne::GetCellHosts() const
{
  std::vector<CellHostEntry> out;
  for (const auto& row : pImpl->cells->hosts()) {
    out.push_back({ row.cell, row.hosted, row.player, row.epoch });
  }
  return out;
}

std::vector<PartOne::CellFollowEntry> PartOne::GetFollows() const
{
  std::vector<CellFollowEntry> out;
  for (const auto& row : pImpl->cells->follows()) {
    CellFollowEntry entry;
    entry.actor = row.actor;
    entry.player = row.player;
    entry.cell = row.cell;
    entry.talk = row.talk;
    entry.witness = row.witness;
    entry.leads.assign(row.leads.begin(), row.leads.end());
    entry.scene = row.scene;
    entry.epoch = row.epoch;
    out.push_back(std::move(entry));
  }
  return out;
}

namespace {
// the facts the table judges a move by: the origin and
// destination cells, two exterior squares touching in one worldspace, or a
// door (an interior at either end, any actor's: ADR-047); none when the
// destination is no cell
std::optional<skymp::rules::CellMove> CellMoveFacts(WorldState& worldState,
                                                    const MpActor& sender,
                                                    const MpActor& actor,
                                                    uint32_t destWorldOrCell,
                                                    const NiPoint3& destPos)
{
  const auto origin = worldState.CellOf(actor);
  const auto dest = worldState.CellOf(destWorldOrCell, destPos);
  if (!dest) {
    return std::nullopt;
  }
  // the facts the table judges by: two exterior squares
  // touching in one worldspace, or a door (an interior at either end). The
  // door once asked the actor's persistence (the engine keeps
  // simulating a persistent actor off screen, so its host could vouch for
  // it indoors), and Hilde 0x35534, Riverwood's one resident placed without
  // the flag, was refused at her own door 0x1cbb0 into RiverwoodSvensHouse
  // 0x1cb84 while her host's engine walked her back to it for minutes. Every
  // actor's door counts now: into a cell nobody
  // hosts the record follows the host's report in and the host's engine
  // holds the actor where the door put it, unloaded, its low-process
  // samples the follow's; into another live host's cell the pass
  const uint32_t originWorldOrCell =
    actor.GetCellOrWorld().ToFormId(worldState.espmFiles);
  const bool destInterior = worldState.IsInteriorCell(destWorldOrCell);
  const bool originInterior = worldState.IsInteriorCell(originWorldOrCell);
  bool adjacent = false;
  if (origin && !destInterior && !originInterior &&
      originWorldOrCell == destWorldOrCell) {
    const NiPoint3& from = actor.GetPos();
    const int dx = std::abs(static_cast<int>(std::floor(from.x / 4096.f)) -
                            static_cast<int>(std::floor(destPos.x / 4096.f)));
    const int dy = std::abs(static_cast<int>(std::floor(from.y / 4096.f)) -
                            static_cast<int>(std::floor(destPos.y / 4096.f)));
    adjacent = std::max(dx, dy) <= 1;
  }
  // a load door between two exterior worldspaces (a city's gate, Tamriel to
  // Whiterun) has an exterior at both ends and is no adjacent crossing, so a
  // change of worldspace is a door's crossing as an interior at either end is
  const bool door =
    destInterior || originInterior || originWorldOrCell != destWorldOrCell;
  // the pass margin's fact: how far inside the
  // destination's 4096-unit square the report stands, from its nearest edge;
  // an interior is deep by definition
  uint32_t edgeUnits = std::numeric_limits<uint32_t>::max();
  if (!destInterior) {
    const float fx = destPos.x - std::floor(destPos.x / 4096.f) * 4096.f;
    const float fy = destPos.y - std::floor(destPos.y / 4096.f) * 4096.f;
    const float edge = std::min({ fx, 4096.f - fx, fy, 4096.f - fy, 4096.f });
    edgeUnits = static_cast<uint32_t>(std::max(0.f, std::floor(edge)));
  }
  return skymp::rules::CellMove{ sender.GetFormId(), actor.GetFormId(),
                                 origin.value_or(0), *dest,
                                 adjacent,           door,
                                 edgeUnits };
}
}

PartOne::MoveVerdict PartOne::MayMoveActor(const MpActor& sender,
                                           const MpActor& actor,
                                           uint32_t destWorldOrCell,
                                           const NiPoint3& destPos)
{
  auto move =
    CellMoveFacts(worldState, sender, actor, destWorldOrCell, destPos);
  if (!move) {
    return MoveVerdict::Refuse;
  }
  if (!pImpl->followEnabled) {
    move->adjacent = false;
    move->door = false;
  }
  return static_cast<MoveVerdict>(
    pImpl->cells->may_move(*move, SteadyNowMs()));
}

PartOne::MoveVerdict PartOne::WouldMoveActor(const MpActor& sender,
                                             const MpActor& actor,
                                             uint32_t destWorldOrCell,
                                             const NiPoint3& destPos) const
{
  auto move = CellMoveFacts(const_cast<WorldState&>(worldState), sender, actor,
                            destWorldOrCell, destPos);
  if (!move) {
    return MoveVerdict::Refuse;
  }
  if (!pImpl->followEnabled) {
    move->adjacent = false;
    move->door = false;
  }
  return static_cast<MoveVerdict>(
    pImpl->cells->judge_move(*move, SteadyNowMs()));
}

uint32_t PartOne::SimulatorOf(const MpActor& actor) const
{
  const auto cell = worldState.CellOf(actor);
  return cell ? pImpl->cells->simulator_of(actor.GetFormId(), *cell) : 0u;
}

PartOne::ClaimVerdict PartOne::ClaimActor(MpActor& claimant, MpActor& actor,
                                          const ClaimPurpose& purpose)
{
  const auto cell = worldState.CellOf(actor);
  if (!cell) {
    return ClaimVerdict::Unloaded;
  }
  const uint32_t before = SimulatorOf(actor);
  const auto code = purpose.kind == 3 && purpose.fought
    ? pImpl->cells->claim_fought(actor.GetFormId(), claimant.GetFormId(),
                                 *cell, SteadyNowMs())
    : pImpl->cells->claim_actor(actor.GetFormId(), claimant.GetFormId(), *cell,
                                purpose.kind, purpose.quest, purpose.alias,
                                purpose.scene, SteadyNowMs());
  const auto verdict = static_cast<ClaimVerdict>(code);
  // the record ahead of the word, then the word to every listening game:
  // the claimant simulates it now. Only when the claim moved the simulator
  // (ADR-073 step 5a): a host's own claim, a purpose joining its
  // holder's row and a renewal move none, and a keyframe to the game
  // already running the actor would set it back to its record
  if ((verdict == ClaimVerdict::Granted ||
       verdict == ClaimVerdict::Reclaimed) &&
      SimulatorOf(actor) != before) {
    SendActorKeyframe(actor, claimant);
    actor.UpdateHoster(claimant.GetFormId());
  }
  return verdict;
}

void PartOne::NoteSitState(MpActor& actor, MpActor& reporter, uint8_t sit)
{
  const auto cell = worldState.CellOf(actor);
  if (!cell) {
    return;
  }
  // one line at an exit's start and at its end, the stand the hold waits on
  auto& last = pImpl->sitStates[actor.GetFormId()];
  const bool exit = sit == 4 || sit == 8;
  const bool wasExit = last == 4 || last == 8;
  if (exit != wasExit && SimulatorOf(actor) == reporter.GetFormId()) {
    spdlog::info("[verb:npc-handoff] {:x} {} on its simulator {:x}'s engine "
                 "(sit state {}){}",
                 actor.GetFormId(),
                 exit ? "leaves its furniture" : "stands out of its furniture",
                 reporter.GetFormId(), sit,
                 exit ? ": a claim that would move it waits for the stand "
                        "(ADR-063)"
                      : "");
  }
  last = sit;
  ApplyHostDecisions(*this,
                     pImpl->cells->sit_state(actor.GetFormId(),
                                             reporter.GetFormId(), *cell, sit,
                                             SteadyNowMs()));
}

PartOne::ClaimRelease PartOne::ReleaseClaim(MpActor& claimant, MpActor& actor,
                                            const ClaimPurpose& purpose,
                                            uint8_t why)
{
  const uint32_t before = SimulatorOf(actor);
  const auto released = static_cast<ClaimRelease>(pImpl->cells->release_claim(
    actor.GetFormId(), claimant.GetFormId(), purpose.kind, purpose.quest,
    purpose.scene, why));
  const uint32_t simulator = SimulatorOf(actor);
  // the word only when the release moved the simulator (a host's own claim
  // ends with the host still running the actor)
  if (released == ClaimRelease::Ended && simulator != before) {
    auto& form = worldState.LookupFormByIdNoLoad(simulator);
    if (MpActor* sim = form ? form->AsActor() : nullptr) {
      SendActorKeyframe(actor, *sim);
    }
    actor.UpdateHoster(simulator);
  }
  return released;
}

PartOne::ClaimVerdict PartOne::ClaimMount(MpActor& rider, MpActor& actor)
{
  const auto cell = worldState.CellOf(actor);
  if (!cell) {
    return ClaimVerdict::Unloaded;
  }
  const uint32_t before = SimulatorOf(actor);
  const auto verdict = static_cast<ClaimVerdict>(pImpl->cells->claim_mount(
    actor.GetFormId(), rider.GetFormId(), *cell, SteadyNowMs()));
  if (verdict == ClaimVerdict::Granted) {
    // the record ahead of the word, then the word to every listening game
    // (ClaimActor's order): the rider's game simulates it from now
    if (SimulatorOf(actor) != before) {
      SendActorKeyframe(actor, rider);
      actor.UpdateHoster(rider.GetFormId());
    }
    SyncRiderWord(actor);
  }
  return verdict;
}

PartOne::ClaimRelease PartOne::ReleaseMount(MpActor& rider, MpActor& actor)
{
  const uint32_t before = SimulatorOf(actor);
  const auto released = static_cast<ClaimRelease>(
    pImpl->cells->release_mount(actor.GetFormId(), rider.GetFormId()));
  if (released == ClaimRelease::Ended) {
    const uint32_t simulator = SimulatorOf(actor);
    if (simulator != before) {
      if (const auto& form = worldState.LookupFormByIdNoLoad(simulator)) {
        if (auto* sim = form->AsActor()) {
          SendActorKeyframe(actor, *sim);
        }
      }
      actor.UpdateHoster(simulator);
    }
  }
  if (released != ClaimRelease::NotHeld) {
    SyncRiderWord(actor);
  }
  return released;
}

void PartOne::SyncRiderWord(MpActor& actor)
{
  const uint32_t rider = pImpl->cells->rider_of(actor.GetFormId());
  const auto told = pImpl->riderTold.find(actor.GetFormId());
  if (told != pImpl->riderTold.end() && told->second == rider) {
    return;
  }
  // an actor nobody ever rode has no rider's word to hear: the word is a
  // ride's (its start and its end), so a claim of another purpose that ends
  // on it sends none
  if (rider == 0 && told == pImpl->riderTold.end()) {
    return;
  }
  uint32_t riderIdx = 0;
  if (rider) {
    const auto& form = worldState.LookupFormByIdNoLoad(rider);
    auto* riderActor = form ? form->AsActor() : nullptr;
    if (!riderActor) {
      return;
    }
    riderIdx = riderActor->GetIdx();
  }
  pImpl->riderTold[actor.GetFormId()] = rider;
  actor.TellRider(riderIdx);
}

void PartOne::QuestStopped(uint32_t quest)
{
  ApplyHostDecisions(*this, pImpl->cells->quest_stopped(quest));
}

void PartOne::AliasFilled(uint32_t quest, uint32_t alias, uint32_t refr)
{
  ApplyHostDecisions(*this, pImpl->cells->alias_filled(quest, alias, refr));
}

std::vector<uint32_t> PartOne::ReturnThralls(
  MpActor& player, const std::vector<MpActor*>& actors)
{
  std::vector<skymp::rules::ThrallRecord> records;
  std::unordered_map<uint32_t, MpActor*> byId;
  for (MpActor* actor : actors) {
    if (!actor || actor == &player || !actor->HasRunningEffects() ||
        serverState.UserByActor(actor) != Networking::InvalidUserId) {
      continue;
    }
    const auto reanimate = actor->GetReanimateCaster();
    if (reanimate.caster == 0 || reanimate.caster != player.GetFormId() ||
        !std::isfinite(reanimate.recordSeconds)) {
      continue;
    }
    const auto cell = worldState.CellOf(*actor);
    if (!cell) {
      continue;
    }
    skymp::rules::ThrallRecord record;
    record.actor = actor->GetFormId();
    record.cell = *cell;
    record.caster = reanimate.caster;
    record.record_s =
      static_cast<uint32_t>(std::clamp(reanimate.recordSeconds, 0.f, 4.0e9f));
    record.alive = !actor->IsDead() && !actor->IsRespawning();
    records.push_back(record);
    byId[record.actor] = actor;
  }
  if (records.empty()) {
    return {};
  }
  const auto claimed =
    pImpl->cells->returning(player.GetFormId(),
                            rust::Slice<const skymp::rules::ThrallRecord>(
                              records.data(), records.size()),
                            SteadyNowMs());
  std::vector<uint32_t> returned;
  for (const uint32_t id : claimed) {
    const auto it = byId.find(id);
    if (it == byId.end()) {
      continue;
    }
    MpActor& actor = *it->second;
    const auto cell = worldState.CellOf(actor);
    spdlog::info("[verb:npc-fate] {:x} returns to its caster {:x} in cell "
                 "{:x}: a full thrall its record names (the record's {:.0f} "
                 "s), commanded again (ADR-060)",
                 id, player.GetFormId(), cell.value_or(0u),
                 actor.GetReanimateCaster().recordSeconds);
    // ClaimGone's shape for a living actor: the record is the truth for
    // this one moment, so the new simulator's copy is placed at it first
    // (SendActorKeyframe sends only to a game that sees the actor)
    SendActorKeyframe(actor, player);
    actor.UpdateHoster(player.GetFormId());
    returned.push_back(id);
  }
  return returned;
}

PartOne::ClaimVerdict PartOne::ClaimCommanded(MpActor& commander,
                                              MpActor& actor,
                                              uint32_t recordSeconds)
{
  const auto cell = worldState.CellOf(actor);
  if (!cell) {
    return ClaimVerdict::Unloaded;
  }
  const auto code =
    pImpl->cells->claim_commanded(actor.GetFormId(), commander.GetFormId(),
                                  *cell, recordSeconds, SteadyNowMs());
  const auto verdict = static_cast<ClaimVerdict>(code);
  if (verdict == ClaimVerdict::Granted || verdict == ClaimVerdict::Reclaimed) {
    // the word to every listening game: the commander simulates it now
    actor.UpdateHoster(commander.GetFormId());
    // ADR-077 decision 4: a raised body joins its
    // commander's side at its stand-up (SideOf), and a member's strike
    // counts from then. Its fights before the raise were a dead actor's,
    // over in every engine, so they end here without a notice, with any end
    // of theirs TickFights kept for a sides' fight: the other player's
    // killing blow is never a member's strike that holds the side's fight
    // on past the players' walk apart, nor an end told at that fight's end
    if (actor.IsDead()) {
      const uint32_t id = actor.GetFormId();
      if (pImpl->fights->in_fight(id)) {
        pImpl->fights->forget(id);
        spdlog::info("PartOne - hostility: {:x}'s fights before its raise "
                     "end without a notice, a dead actor's (ADR-077 "
                     "decision 4)",
                     id);
      }
      for (auto& entry : pImpl->sidesEnds) {
        auto& members = entry.second;
        for (auto it = members.begin(); it != members.end();) {
          if (it->first == id || it->second == id) {
            it = members.erase(it);
          } else {
            ++it;
          }
        }
      }
    }
  }
  return verdict;
}

uint32_t PartOne::CommanderOf(const MpActor& actor) const
{
  return pImpl->cells->commander_of(actor.GetFormId());
}

uint32_t PartOne::OwnerOf(const MpActor& minion) const
{
  // a dead summon or thrall is nobody's minion: a late swing or a stream
  // over the body starts no fight with its owner (a summon's entry lasts to
  // its end report or its backstop; a thrall's command ends at its death)
  if (minion.IsDead()) {
    return 0;
  }
  // a summon: the minions table, a player's own summons alone
  const auto summon = pImpl->minionOwners.find(minion.GetFormId());
  if (summon != pImpl->minionOwners.end()) {
    return summon->second;
  }
  // a thrall: its commander, unless its raise was an NPC's
  // (TakeThrallsThroughDoor's test: the accepted caster 0 for a command no
  // hit stamped)
  const uint32_t commander = CommanderOf(minion);
  const uint32_t caster = minion.ReanimateAcceptedCaster();
  if (commander == 0 || (caster != 0 && caster != commander)) {
    return 0;
  }
  return commander;
}

MpActor* PartOne::SideOf(MpActor& actor)
{
  // ADR-077 decision 4: a player is its own side,
  // a summon or thrall its owner's while a user plays that owner; anything
  // else is on no player's side (a minion whose owner left included: its
  // owner's fights left with it, TickFights' forget)
  const auto played = [&](MpActor& a) {
    return serverState.UserByActor(&a) != Networking::InvalidUserId;
  };
  if (played(actor)) {
    return &actor;
  }
  const uint32_t ownerId = OwnerOf(actor);
  if (ownerId == 0) {
    return nullptr;
  }
  const auto& form = worldState.LookupFormByIdNoLoad(ownerId);
  MpActor* owner = form ? form->AsActor() : nullptr;
  return owner && played(*owner) ? owner : nullptr;
}

namespace {
// how far from the door's user a thrall goes through with it: one exterior
// cell's span, assumed for the engine's own (unread)
constexpr float kThrallDoorReach = 4096.f;
}

std::vector<uint32_t> PartOne::TakeThrallsThroughDoor(
  MpActor& commander, uint32_t door, uint32_t fromWorldOrCell,
  const NiPoint3& fromPos, uint32_t destWorldOrCell, const NiPoint3& destPos,
  const NiPoint3& destRot)
{
  std::vector<uint32_t> taken;
  const uint32_t commanderId = commander.GetFormId();
  for (const auto& row : GetFollows()) {
    if (row.player != commanderId ||
        pImpl->cells->commander_of(row.actor) != commanderId) {
      continue;
    }
    const auto& form = worldState.LookupFormById(row.actor);
    MpActor* thrall = form ? form->AsActor() : nullptr;
    if (!thrall || thrall->IsDead() ||
        thrall->GetCellOrWorld().ToFormId(worldState.espmFiles) !=
          fromWorldOrCell ||
        (thrall->GetPos() - fromPos).Length() > kThrallDoorReach) {
      continue;
    }
    // an NPC's thrall stays with its caster, whose host
    // commands it (ClaimReanimated); a door takes the commander's own raise
    // alone (the accepted caster 0 for a command no hit stamped)
    if (const uint32_t caster = thrall->ReanimateAcceptedCaster();
        caster != 0 && caster != commanderId) {
      continue;
    }
    // the row first, the commander its reporter: a claim's report into any
    // cell is taken and the row names the new cell (wire-rules cells.rs
    // judge, may_move)
    if (MayMoveActor(commander, *thrall, destWorldOrCell, destPos) !=
        MoveVerdict::Accept) {
      spdlog::info("[verb:npc-fate] {:x} stays at door {:x}: its commander "
                   "{:x}'s move into {:x} was not taken",
                   row.actor, door, commanderId, destWorldOrCell);
      continue;
    }
    // whether the commander's game held the thrall through its own move
    // (the simulator's keep, both edges, holds a pair within one
    // world or cell at any distance; a door into another parted them)
    const bool heldThrough = thrall->GetListeners().count(&commander) != 0;
    // MpActor::Teleport's three sets without its message (PartOne's
    // sighting move's shape): the new grid, then the position subscribes it
    thrall->SetCellOrWorldObsolete(
      FormDesc::FromFormId(destWorldOrCell, worldState.espmFiles));
    thrall->SetPos(destPos);
    thrall->SetAngle(destRot);
    taken.push_back(row.actor);
    // a door within one world or cell: the commander's game held the
    // thrall throughout, so no create word places it at the landing, and
    // its engine still runs it where it stood (the engine never takes a
    // commanded actor through the player's teleport door). The
    // landing goes to that game as a Teleport for the thrall's idx, the
    // viewer's word of the hand-off (remoteServer's onTeleportMessage,
    // moveRefrToPosition). Assumed until a door within one world is
    // played with a thrall: the commander's engine runs it on from the
    // landing; how many vanilla load doors land in their own world or cell
    // is unread (a records read can count the XTEL doors that do)
    if (heldThrough && thrall->GetListeners().count(&commander) != 0) {
      const auto user = serverState.UserByActor(&commander);
      if (user != Networking::InvalidUserId) {
        TeleportMessage landing;
        landing.idx = thrall->GetIdx();
        landing.pos = { destPos.x, destPos.y, destPos.z };
        landing.rot = { destRot.x, destRot.y, destRot.z };
        landing.worldOrCell = destWorldOrCell;
        GetSendTarget().Send(user, landing, true);
        spdlog::info("[verb:npc-fate] {:x}'s commander {:x} held it through "
                     "door {:x} within {:x}: its game is sent the "
                     "landing",
                     row.actor, commanderId, door, destWorldOrCell);
      }
    }
    spdlog::info("[verb:npc-fate] {:x} goes through door {:x} with its "
                 "commander {:x}: the record to ({:.0f}, {:.0f}, {:.0f}) in "
                 "{:x}, the command with it, cell {:x} (ADR-060)",
                 row.actor, door, commanderId, destPos.x, destPos.y, destPos.z,
                 destWorldOrCell, worldState.CellOf(*thrall).value_or(0u));
  }
  return taken;
}

// the fade's GMST, read from the
// records (Skyrim.esm), never from
// memory: fSummonedCreatureFadeOutSeconds, 1.5 s
constexpr uint32_t kSummonFadeGmst = 0x0010a196;

void PartOne::OnSummonStart(MpActor& caster, const SummonMessage& msg,
                            const MpActor* npc)
{
  // an NPC's summon names the NPC, its host's game the owner
  const std::string who = npc
    ? fmt::format("{:x}'s summon by its host {:x}'s report", npc->GetFormId(),
                  caster.GetFormId())
    : fmt::format("{:x}'s summon", caster.GetFormId());
  const std::string head = fmt::format(
    "{} {:x} (base {:x}, effect {:x}, spell {:x}) at ({:.0f}, {:.0f}, "
    "{:.0f}) in {:x}, {:.1f} s left",
    who, msg.localId, msg.baseId, msg.effectId, msg.spellId, msg.pos[0],
    msg.pos[1], msg.pos[2], msg.worldOrCell, msg.remainingS);
  // the record's consistencies before anything is placed, R2 recorded
  // unvalidated (the wire held the report's shape): the
  // reporter's own player alone (the message names no actor), its engine's
  // id naming no summon the record holds, a base the server could place (an
  // actor record the files hold), and a cell it knows. The base, the effect
  // and the spell are the report's own words, recorded as told; the time
  // left is the backstop timer's alone
  skymp::rules::SummonFacts facts{};
  facts.caster = caster.GetFormId();
  facts.local = msg.localId;
  facts.base = msg.baseId;
  facts.effect = msg.effectId;
  facts.spell = msg.spellId;
  facts.remaining_s = msg.remainingS;
  if (HasEspm()) {
    const auto baseRec = GetEspm().GetBrowser().LookupById(msg.baseId).rec;
    facts.base_is_npc = baseRec && baseRec->GetType() == espm::NPC_::kType;
  }
  facts.in_cell =
    worldState
      .CellOf(msg.worldOrCell, NiPoint3{ msg.pos[0], msg.pos[1], msg.pos[2] })
      .has_value();
  const auto verdict = pImpl->summons->summon_judge(facts);
  if (verdict.code != 0) {
    // the rule's why names the ids; the head is the accepted line's
    return spdlog::warn("[verb:summon] {}: {}; nothing placed",
                        std::string(verdict.name), std::string(verdict.why));
  }
  const auto lookup = GetEspm().GetBrowser().LookupById(msg.baseId);
  auto& refr = PapyrusObjectReference::PlaceAt(
    caster, lookup,
    LocationalData{
      { msg.pos[0], msg.pos[1], msg.pos[2] },
      { msg.rot[0], msg.rot[1], msg.rot[2] },
      FormDesc::FromFormId(msg.worldOrCell, worldState.espmFiles) },
    false);
  // placed un-subscribed (PlaceScriptObject's shape): the word goes out
  // only once the record holds the summon, so the bind rides it (a word
  // of an un-recorded summon carries no ownLocal and the caster never
  // binds; SummonTest :191's red, pipeline 6150)
  auto* summon = refr.AsActor();
  if (!summon) {
    // the judge held the base an NPC_, so PlaceAt made an actor; this
    // stands for the compiler's sake
    refr.Delete();
    return spdlog::warn("[verb:summon] E_SUMMON_BASE: {}: the placed {:x} "
                        "is no actor",
                        head, refr.GetFormId());
  }
  const uint64_t nowMs = SteadyNowMs();
  if (!pImpl->summons->summon_record(facts, summon->GetFormId(), nowMs)) {
    summon->Delete();
    return spdlog::warn("[verb:summon] E_SUMMON_TWICE: {}; folded", head);
  }
  summon->SetSummon();
  // the restart's sweep: a summon never outlives the server that placed
  // it, its creator's engine references falling with its session
  // (SweepCreatedAtLoad reads the placement's self, a runtime form)
  summon->SetPlacedByScript(
    FormDesc::FromFormId(caster.GetFormId(), worldState.espmFiles),
    FormDesc::FromFormId(msg.baseId, worldState.espmFiles));
  pImpl->cells->summon_row(summon->GetFormId(), caster.GetFormId(),
                           worldState.CellOf(*summon).value_or(0), nowMs);
  // ADR-077: a player's own summon is its player's
  // minion; an NPC's is no player's, its host's player only
  // simulating it, so the minions table leaves it out (the live sprint's
  // stopgap, until the owner moves onto the summon row)
  if (!npc) {
    pImpl->minionOwners[summon->GetFormId()] = caster.GetFormId();
  }
  // the word now, with the bind on it (the record held, the row placed)
  summon->ForceSubscriptionsUpdate();
  spdlog::info("[verb:summon] {} stands for {:.1f} s, its owner {:x}'s game "
               "simulating it through the bind",
               head, msg.remainingS, caster.GetFormId());
}

void PartOne::OnSummonEnd(MpActor& caster, const SummonMessage& msg,
                          const MpActor* npc)
{
  const uint32_t ended =
    pImpl->summons->summon_end(caster.GetFormId(), msg.localId);
  if (ended == 0) {
    return spdlog::info("[verb:summon] {:x}'s engine reports its summon "
                        "{:x}{} ended; the record holds none live by that "
                        "id, folded",
                        caster.GetFormId(), msg.localId,
                        npc
                          ? fmt::format(" (of its NPC {:x})", npc->GetFormId())
                          : std::string());
  }
  const auto& form = worldState.LookupFormByIdNoLoad(ended);
  MpActor* summon = form ? form->AsActor() : nullptr;
  if (!summon) {
    ForgetSummon(ended);
    return spdlog::warn("[verb:summon] {:x}'s summon {:x} ended: its actor "
                        "{:x} is gone already",
                        caster.GetFormId(), msg.localId, ended);
  }
  DispelSummon(*summon, "its effect's end, its engine's own word");
}

void PartOne::DispelSummon(MpActor& summon, const char* reason)
{
  const uint32_t id = summon.GetFormId();
  const auto row = pImpl->summons->summon_row(id);
  const uint32_t caster = row.caster;
  const uint64_t nowMs = SteadyNowMs();
  // a dispel ends the minion whatever its fade does: a hit
  // on a fading summon starts no fight with its owner
  pImpl->minionOwners.erase(id);
  // the engine's own fade, the GMST read from the records (never from
  // memory): fSummonedCreatureFadeOutSeconds (Skyrim.esm, read on
  // the server), 1.5 s
  const float fadeS = HasEspm()
    ? espm::GetData<espm::GMST>(kSummonFadeGmst, &worldState).value
    : 1.5f;
  if (!pImpl->summons->summon_dispel(id, nowMs,
                                     static_cast<uint64_t>(fadeS * 1000.f))) {
    return spdlog::info("[verb:summon] {:x} dispels ({}): its dispel runs "
                        "already",
                        id, reason);
  }
  spdlog::info("[verb:summon] {:x} dispels ({}), its fade {:.1f} s "
               "(ADR-052)",
               id, reason, fadeS);
  // Kill reaches every game through the death state (no respawn: the
  // summon's marker holds it); the alpha's fade on every listening game
  // but the caster's, whose engine ran its own end (SendAshCalls' shape)
  if (!summon.IsDead()) {
    summon.Kill(nullptr);
  }
  if (caster != 0 && HasEspm()) {
    using Arg = std::optional<
      std::variant<bool, double, std::string, SpSnippetObjectArgument>>;
    const std::vector<Arg> args{ Arg(0.0), Arg(true) };
    SpSnippet snippet("Actor", "SetAlpha", args, id);
    for (MpActor* listener : summon.GetActorListeners()) {
      if (listener && listener->GetFormId() != caster &&
          listener->GetUserId() != Networking::InvalidUserId) {
        snippet.Serve(listener);
      }
    }
  }
  // the row ends now; the actor and its record go at the fade's end, the
  // summons' clock handing the faded to the delete
  pImpl->cells->summon_row_end(id);
}

void PartOne::ForgetSummon(uint32_t actor)
{
  pImpl->summons->summon_forget(actor);
  pImpl->cells->summon_row_end(actor);
  pImpl->minionOwners.erase(actor);
}

uint32_t PartOne::ReleaseAnyClaim(MpActor& actor)
{
  const uint32_t former = pImpl->cells->release_any_claim(actor.GetFormId());
  if (former != 0) {
    actor.UpdateHoster(SimulatorOf(actor));
  }
  return former;
}

void PartOne::ResurrectByHost(MpActor& actor)
{
  // the mark lives for the call alone: a gamemode listener may block the
  // respawn (GameModeEvent::Fire), and then no death state reads it
  pImpl->standingUpByHost = actor.GetFormId();
  ScopedTask clear([this] { pImpl->standingUpByHost = 0; });
  actor.Respawn(false);
}

void PartOne::SendActorKeyframe(MpActor& actor, MpActor& to)
{
  const auto userId = serverState.UserByActor(&to);
  if (userId == Networking::InvalidUserId) {
    return;
  }
  // only to a game that sees the actor: a Release's flip walks the old
  // host's emitters, and a keyframe for a form the new host lacks is "Form
  // with idx N not found" there
  if (to.GetEmitters().count(&actor) == 0) {
    return;
  }
  UpdateMovementMessage msg;
  msg.idx = actor.GetIdx();
  msg.data.worldOrCell = actor.GetCellOrWorld().ToFormId(worldState.espmFiles);
  const auto& pos = actor.GetPos();
  const auto& rot = actor.GetAngle();
  msg.data.pos = { pos.x, pos.y, pos.z };
  msg.data.rot = { rot.x, rot.y, rot.z };
  msg.data.runMode = "Standing";
  msg.data.isWeapDrawn = actor.IsWeaponDrawn();
  msg.data.isDead = actor.IsDead();
  // the edge validates the keyframe like any movement (wire-validate's
  // bounds), so a record's health is clamped to its range rather than
  // refused silently while the word still goes
  msg.data.healthPercentage =
    std::clamp(actor.GetChangeForm().actorValues.healthPercentage, 0.f, 1.f);
  GetSendTarget().Send(userId, msg, true);
}

PartOne::PropClaimVerdict PartOne::ClaimProp(const MpActor& claimant,
                                             const MpObjectReference& prop,
                                             uint32_t cell, uint8_t touch)
{
  const auto code = pImpl->props->claim_prop(
    prop.GetFormId(), claimant.GetFormId(), cell, touch, SteadyNowMs());
  return static_cast<PropClaimVerdict>(code);
}

PartOne::PropPickupVerdict PartOne::PropPickup(
  const MpActor& picker, const MpObjectReference& prop) const
{
  const auto code =
    pImpl->props->pickup_prop(prop.GetFormId(), picker.GetFormId());
  return static_cast<PropPickupVerdict>(code);
}

PartOne::PropTransformOutcome PartOne::PropTransform(
  const MpActor& sender, const MpObjectReference& prop, uint32_t cell,
  uint32_t recordCell, uint32_t epoch, uint16_t seq, uint32_t tMs, bool asleep,
  bool held, float moved)
{
  uint32_t cellHost = 0;
  if (recordCell != 0) {
    const auto host = pImpl->cells->host_of(recordCell);
    cellHost = host.hosted ? host.player : 0u;
  }
  skymp::rules::PropSampleFacts facts{};
  facts.refr = prop.GetFormId();
  facts.player = sender.GetFormId();
  facts.epoch = epoch;
  facts.seq = seq;
  facts.t_ms = tMs;
  facts.cell = cell;
  facts.cell_host = cellHost;
  facts.asleep = asleep;
  facts.held = held;
  facts.moved = moved;
  facts.now_ms = SteadyNowMs();
  const auto verdict = pImpl->props->prop_transform(facts);
  PropTransformOutcome outcome;
  outcome.verdict = static_cast<PropTransformVerdict>(verdict.code);
  outcome.epoch = verdict.epoch;
  outcome.allowed = verdict.allowed;
  return outcome;
}

uint32_t PartOne::PropLiveOwner(const MpObjectReference& prop) const
{
  return pImpl->props->prop_live_owner(prop.GetFormId());
}

uint32_t PartOne::PropCellHost(const MpObjectReference& prop) const
{
  const auto cell = worldState.CellOf(prop);
  if (!cell) {
    return 0;
  }
  const auto host = pImpl->cells->host_of(*cell);
  return host.hosted ? host.player : 0u;
}

uint32_t PartOne::PropOwnerOf(const MpObjectReference& prop) const
{
  return pImpl->props->prop_owner_of(prop.GetFormId(), PropCellHost(prop));
}

uint32_t PartOne::PropEpochOf(const MpObjectReference& prop) const
{
  return pImpl->props->prop_epoch_of(prop.GetFormId());
}

uint32_t PartOne::BodyDied(const MpActor& body, uint32_t simulator,
                           uint64_t nowMs)
{
  // a simulator no user plays names nobody: a departed host still hosts
  // its cells through its grace (wire-rules cells gone), its actor still in
  // the world, and its departure's props_gone has run, so a row naming it
  // would stand live with no game to stream it and no departure to return
  // it; owner_of answers the cell's host instead
  if (simulator != 0 && !PlayerActor(*this, simulator)) {
    simulator = 0;
  }
  // the row's cell is the death's: the movement path never moves it (rung
  // 5's stream does), so an unload of the cell the body died in returns it
  const auto cell = worldState.CellOf(body);
  return pImpl->props->prop_died(body.GetFormId(), simulator, cell.value_or(0),
                                 nowMs);
}

uint32_t PartOne::BodyRested(const MpActor& body)
{
  return pImpl->props->prop_rested(body.GetFormId());
}

uint32_t PartOne::BodyEnded(const MpActor& body)
{
  return pImpl->props->prop_ended(body.GetFormId());
}

namespace {
// whether an answer to `user` about the prop `refr` is due: at most one a
// second per (user, prop), a refused claim's word and a refused sample's word
// and record alike. Keyed by user and prop; pruned when it grows, so the map
// stays the size of the recent refusals
bool PropAnswerDue(
  std::unordered_map<uint64_t, std::chrono::steady_clock::time_point>&
    answered,
  Networking::UserId user, uint32_t refr)
{
  const auto now = std::chrono::steady_clock::now();
  if (answered.size() > 1024) {
    for (auto it = answered.begin(); it != answered.end();) {
      it = now - it->second > std::chrono::seconds(10) ? answered.erase(it)
                                                       : std::next(it);
    }
  }
  const uint64_t key =
    (static_cast<uint64_t>(user) << 32) | static_cast<uint64_t>(refr);
  auto& at = answered[key];
  if (at != std::chrono::steady_clock::time_point() &&
      now - at < std::chrono::seconds(1)) {
    return false;
  }
  at = now;
  return true;
}

// the current word (the live owner or 0, the epoch) to one user, reliable
void SendCurrentPropWord(PartOne& partOne, Networking::UserId user,
                         const MpObjectReference& prop)
{
  PropOwnerMessage word;
  word.refr = prop.GetFormId();
  word.player = partOne.PropLiveOwner(prop);
  word.epoch = partOne.PropEpochOf(prop);
  partOne.GetSendTarget().Send(user, word, true);
}
}

void PartOne::AnswerPropWord(Networking::UserId user,
                             const MpObjectReference& prop)
{
  if (PropAnswerDue(pImpl->propWordsAnswered, user, prop.GetFormId())) {
    SendCurrentPropWord(*this, user, prop);
  }
}

void PartOne::AnswerPropRecord(Networking::UserId user,
                               const MpObjectReference& prop)
{
  // the word first, then the record, on the one reliable ordered channel: a
  // seat applies the record under the word it heard just before it
  if (PropAnswerDue(pImpl->propWordsAnswered, user, prop.GetFormId())) {
    SendCurrentPropWord(*this, user, prop);
    SendPropRecord(user, prop);
  }
}

void PartOne::SendPropRecord(Networking::UserId user,
                             const MpObjectReference& prop)
{
  PropTransformMessage record;
  record.refr = prop.GetFormId();
  record.epoch = PropEpochOf(prop);
  // the record, not a stream: the mark wire-validate refuses from a client
  record.seq = 0;
  record.tMs = 0;
  const auto& pos = prop.GetPos();
  const auto& rot = prop.GetAngle();
  record.pos = { pos.x, pos.y, pos.z };
  // the contract's bound, each angle within one turn: an angle the record
  // took past one (a script's SetAngle) is the same angle, where the edge's
  // encoder (validate_server) would refuse the answer and count it
  record.rot = { std::fmod(rot.x, 360.f), std::fmod(rot.y, 360.f),
                 std::fmod(rot.z, 360.f) };
  record.asleep = PropLiveOwner(prop) == 0;
  record.held = pImpl->props->prop_held(prop.GetFormId());
  GetSendTarget().Send(user, record, true);
}

size_t PartOne::SendPropOwnerWord(uint32_t refr, uint32_t player,
                                  uint32_t epoch, uint32_t exceptActor)
{
  const auto& form = worldState.LookupFormByIdNoLoad(refr);
  MpObjectReference* prop = form ? form->AsObjectReference() : nullptr;
  if (!prop) {
    return 0;
  }
  PropOwnerMessage word;
  word.refr = refr;
  word.player = player;
  word.epoch = epoch;
  const MpActor* except = nullptr;
  if (exceptActor != 0) {
    const auto& exceptForm = worldState.LookupFormByIdNoLoad(exceptActor);
    except = exceptForm ? exceptForm->AsActor() : nullptr;
  }
  // the prop's owner, the cell's host whose engine simulates the props it
  // hears no other owner for, wherever its player stands, and its other
  // listeners
  size_t told = 0;
  prop->SendToOwnerAndActorListeners(except, true, [&](MpActor& to, bool) {
    const auto userId = to.GetUserId();
    // a game mid-departure hears nothing (physics rung 5: a thrall the
    // departure kills is worded at its death, and its leaving commander is
    // still its listener; the departure's own returns skip it by
    // exceptActor)
    if (userId != serverState.disconnectingUserId) {
      GetSendTarget().Send(userId, word, true);
      ++told;
    }
  });
  return told;
}

void PartOne::SetFollowEnabled(bool enabled)
{
  pImpl->followEnabled = enabled;
  spdlog::info("PartOne - cell-host: the follow is {}",
               enabled ? "on" : "off (cellFollow false)");
}

bool PartOne::SpendMovementBudget(uint32_t actorFormId, float ground)
{
  return pImpl->movementBudgets->spend(actorFormId, ground, SteadyNowMs());
}

void PartOne::PermitJump(uint32_t actorFormId, uint32_t cellId)
{
  pImpl->movementBudgets->permit_jump_interior(actorFormId, cellId,
                                               SteadyNowMs());
}

void PartOne::PermitJump(uint32_t actorFormId, uint32_t worldId, int16_t gridX,
                         int16_t gridY)
{
  pImpl->movementBudgets->permit_jump_exterior(actorFormId, worldId, gridX,
                                               gridY, SteadyNowMs());
}

namespace {
PartOne::JumpCheck ToJumpCheck(skymp::rules::JumpCheck c)
{
  switch (c) {
    case skymp::rules::JumpCheck::Landed:
      return PartOne::JumpCheck::Landed;
    case skymp::rules::JumpCheck::Waiting:
      return PartOne::JumpCheck::Waiting;
    default:
      return PartOne::JumpCheck::NoPermit;
  }
}
}

PartOne::JumpCheck PartOne::CheckJump(uint32_t actorFormId,
                                      uint32_t cellOrWorld, float x, float y)
{
  return ToJumpCheck(pImpl->movementBudgets->check_jump(
    actorFormId, cellOrWorld, x, y, SteadyNowMs()));
}

void PartOne::ExpectArrival(uint32_t actorFormId, uint32_t cellOrWorld,
                            float x, float y)
{
  pImpl->movementBudgets->expect_arrival(actorFormId, cellOrWorld, x, y,
                                         SteadyNowMs());
}

void PartOne::PinArrival(uint32_t actorFormId, uint32_t cellOrWorld,
                         const NiPoint3& at, float radius, uint64_t holdMs)
{
  pImpl->movementBudgets->pin(actorFormId, cellOrWorld, at.x, at.y, radius,
                              SteadyNowMs() + holdMs);
}

bool PartOne::PinnedAway(uint32_t actorFormId, uint32_t cellOrWorld,
                         const NiPoint3& at)
{
  return pImpl->movementBudgets->pinned_away(actorFormId, cellOrWorld, at.x,
                                             at.y, SteadyNowMs());
}

PartOne::JumpCheck PartOne::CheckArrival(uint32_t actorFormId,
                                         uint32_t cellOrWorld, float x,
                                         float y)
{
  return ToJumpCheck(pImpl->movementBudgets->check_arrival(
    actorFormId, cellOrWorld, x, y, SteadyNowMs()));
}

void PartOne::SetCastTeleportSettings(const std::string& castTeleportsJson)
{
  pImpl->castTeleports = skymp::rules::new_cast_teleports(castTeleportsJson);
  spdlog::info("PartOne::SetCastTeleportSettings - {}", castTeleportsJson);
}

void PartOne::SetBondSettings(const std::string& bondsJson)
{
  pImpl->bonds = skymp::rules::new_bonds(bondsJson);
  spdlog::info("PartOne::SetBondSettings - {}", bondsJson);
}

bool PartOne::IsBondSpell(uint32_t spellFormId) const
{
  const auto desc = FormDesc::FromFormId(spellFormId, worldState.espmFiles);
  return pImpl->bonds->bond_duration_ms(desc.shortFormId, desc.file) > 0;
}

void PartOne::RecordBond(uint32_t casterFormId, uint32_t targetFormId,
                         uint32_t spellFormId)
{
  const auto desc = FormDesc::FromFormId(spellFormId, worldState.espmFiles);
  const uint64_t now = SteadyNowMs();
  // a recast replaces the caster's standing bond: what the server imposed
  // for the old one ends first, unless the new bond is with the same target,
  // whose records the new claim refreshes
  const auto old = pImpl->bonds->supersede(casterFormId, now);
  if (old.found && old.target != targetFormId) {
    UnconcealBond(old, "replaced by the caster's new bond");
  }
  const auto bond = pImpl->bonds->record(casterFormId, targetFormId,
                                         desc.shortFormId, desc.file, now);
  spdlog::info("PartOne::RecordBond - {:x} bonds {:x} with spell {:x} ("
               "ADR-029)",
               casterFormId, targetFormId, spellFormId);
  if (bond.found) {
    ConcealBond(bond);
  }
}

namespace {
// how long the swap's places are held
// against the mod's own script move in the caster's game (its poll is 0.2 s;
// assuming the second move comes within this)
constexpr uint64_t kBondPinMs = 1'500;
// with no delay, the proc was cast in
// test 2's game, twice, without error, and test 2 saw both players visible:
// how long after the claim the proc is cast in the other games. The bond
// cast itself is relayed at the claim and runs on each game's next frame,
// and a cast ends an actor's invisibility unless it is the spell's own
// archetype, so a proc that lands first is dispelled at once;
// the mod's own script waits 0.25 s after its OnEffectStart for the same
// reason. Assumed until a watch series shows the figure's
// av:Invisibility holding for the bond
constexpr uint64_t kBondProcCastDelayMs = 500;
}

bool PartOne::BreakBondsOf(uint32_t actorFormId)
{
  const auto broken = pImpl->bonds->break_of(actorFormId, SteadyNowMs());
  if (!broken.found) {
    return false;
  }
  // the acting actor's own concealment went with its act (EndConcealment);
  // the other's, and the target's own game's copy, go here
  UnconcealBond(broken, "an act of either");
  const auto caster = std::dynamic_pointer_cast<MpActor>(
    worldState.LookupFormById(broken.caster));
  const auto target = std::dynamic_pointer_cast<MpActor>(
    worldState.LookupFormById(broken.target));
  if (!caster || !target) {
    spdlog::warn("PartOne::BreakBondsOf - {:x} acts, but its bond's actors "
                 "{:x} and {:x} are not both here; nothing permitted",
                 actorFormId, broken.caster, broken.target);
    return false;
  }
  // the swap is a position change the server owns (R0): it moves both to
  // each other's places itself. The mod's script runs in the caster's game
  // only (ADR-029), so it moves the caster there too (the same spot, which
  // the arrival rule reads as the arrival) and only the FIGURE of the other
  // player, whose own game never moved: a lab run on
  // the old code moved one seat. A report from elsewhere while the teleport
  // is on its way is dropped, not sent back (the arrival rule).
  // The window and slack the bond carries are its record's; the arrival
  // rule's radius and wait bound the landings now.
  LocationalData casterTo;
  casterTo.pos = target->GetPos();
  casterTo.rot = caster->GetAngle();
  casterTo.cellOrWorldDesc = target->GetCellOrWorld();
  LocationalData targetTo;
  targetTo.pos = caster->GetPos();
  targetTo.rot = target->GetAngle();
  targetTo.cellOrWorldDesc = caster->GetCellOrWorld();
  caster->Teleport(casterTo);
  target->Teleport(targetTo);
  // the mod's script in the caster's game moves the caster once more after
  // the swap, to where the target's figure now stands (its own spot), and
  // undid the swap; a report
  // from away from the swap's place within the hold is sent back
  // the pin's radius is half the swap's own distance (clamped in the rule):
  // a swap shorter than the arrival radius slipped through a pin judged by
  // it (the two 150 units apart)
  const float swapDistance = (casterTo.pos - targetTo.pos).Length();
  PinArrival(broken.caster,
             casterTo.cellOrWorldDesc.ToFormId(worldState.espmFiles),
             casterTo.pos, swapDistance / 2.f, kBondPinMs);
  PinArrival(broken.target,
             targetTo.cellOrWorldDesc.ToFormId(worldState.espmFiles),
             targetTo.pos, swapDistance / 2.f, kBondPinMs);
  spdlog::info("PartOne::BreakBondsOf - {:x} acts: its bond with {:x} breaks; "
               "the server swaps their places, {:x} to ({:.0f}, {:.0f}, "
               "{:.0f}) and {:x} to ({:.0f}, {:.0f}, {:.0f}) ("
               "ADR-029)",
               actorFormId,
               actorFormId == broken.caster ? broken.target : broken.caster,
               broken.caster, casterTo.pos.x, casterTo.pos.y, casterTo.pos.z,
               broken.target, targetTo.pos.x, targetTo.pos.y, targetTo.pos.z);
  return true;
}

void PartOne::SetPlayerGlobalsSettings(const std::string& playerGlobalsJson)
{
  pImpl->playerGlobals = skymp::rules::new_player_globals(playerGlobalsJson);
  pImpl->playerGlobalsJson = playerGlobalsJson;
  spdlog::info("PartOne::SetPlayerGlobalsSettings - {}", playerGlobalsJson);
  // ADR-068 rung 5: the player class's globals join the setting's
  ComposePlayerGlobals();
}

namespace {
std::vector<skymp::rules::PlayerGlobalEntry> ToEntries(
  const std::vector<PlayerGlobal>& globals)
{
  std::vector<skymp::rules::PlayerGlobalEntry> entries;
  entries.reserve(globals.size());
  for (const auto& g : globals) {
    entries.push_back(
      { g.global.shortFormId, rust::String(g.global.file), g.value });
  }
  return entries;
}

std::vector<PlayerGlobal> ToGlobals(
  const rust::Vec<skymp::rules::PlayerGlobalEntry>& entries)
{
  std::vector<PlayerGlobal> globals;
  globals.reserve(entries.size());
  for (const auto& e : entries) {
    globals.push_back({ FormDesc(e.short_id, std::string(e.file)), e.value });
  }
  return globals;
}
}

std::vector<uint32_t> PartOne::PlayerGlobalsWatch() const
{
  std::vector<uint32_t> watch;
  for (const auto& e : pImpl->playerGlobals->player_globals_listed()) {
    try {
      watch.push_back(FormDesc(e.short_id, std::string(e.file))
                        .ToFormId(worldState.espmFiles));
    } catch (const std::exception&) {
      // a listed global whose plugin this load order lacks
    }
  }
  return watch;
}

uint8_t PartOne::CheckPlayerGlobals(
  const std::vector<PlayerGlobal>& report) const
{
  const auto entries = ToEntries(report);
  return pImpl->playerGlobals->player_globals_check(
    rust::Slice<const skymp::rules::PlayerGlobalEntry>(entries.data(),
                                                       entries.size()));
}

std::vector<PlayerGlobal> PartOne::PlayerGlobalsAtLogin(
  const std::vector<PlayerGlobal>& record) const
{
  const auto entries = ToEntries(record);
  return ToGlobals(pImpl->playerGlobals->player_globals_at_login(
    rust::Slice<const skymp::rules::PlayerGlobalEntry>(entries.data(),
                                                       entries.size())));
}

std::vector<PlayerGlobal> PartOne::LethalPlayerGlobals(
  const std::vector<PlayerGlobal>& record) const
{
  const auto entries = ToEntries(record);
  return ToGlobals(pImpl->playerGlobals->player_globals_lethal(
    rust::Slice<const skymp::rules::PlayerGlobalEntry>(entries.data(),
                                                       entries.size())));
}

std::vector<PlayerGlobal> PartOne::MergePlayerGlobals(
  const std::vector<PlayerGlobal>& record,
  const std::vector<PlayerGlobal>& report)
{
  const auto recordEntries = ToEntries(record);
  const auto reportEntries = ToEntries(report);
  return ToGlobals(skymp::rules::player_globals_merge(
    rust::Slice<const skymp::rules::PlayerGlobalEntry>(recordEntries.data(),
                                                       recordEntries.size()),
    rust::Slice<const skymp::rules::PlayerGlobalEntry>(reportEntries.data(),
                                                       reportEntries.size())));
}

void PartOne::SetSharedQuestsSettings(const std::string& sharedQuestsJson)
{
  pImpl->sharedQuests = skymp::rules::new_shared_quests(sharedQuestsJson);
  spdlog::info("PartOne::SetSharedQuestsSettings - {}", sharedQuestsJson);
  // ADR-068 rung 5 (read 4): the retired `allowed` is read and ignored,
  // said once here; its quests stay known to the quest scope's measurement
  // line alone
  if (const std::string retired(pImpl->sharedQuests->shared_quests_retired());
      !retired.empty()) {
    spdlog::warn("[verb:quest-stage] {}", retired);
  }
  pImpl->retiredAllowed.clear();
  const auto block = nlohmann::json::parse(sharedQuestsJson, nullptr, false);
  if (block.is_object() && block.contains("allowed") &&
      block["allowed"].is_array()) {
    for (const auto& entry : block["allowed"]) {
      if (entry.is_string()) {
        pImpl->retiredAllowed.push_back(
          FormDesc::FromString(entry.get<std::string>()));
      }
    }
  }
  ComposeQuestScope();
}

namespace {
// ADR-068 rung 5: a FormDesc as the settings spell it,
// "<hex id>:<plugin>" (one to eight hex digits, a plugin named); throws
// naming the setting and the entry (FormDesc::FromString checks nothing)
FormDesc SettingFormDesc(const char* setting, const std::string& text)
{
  const auto colon = text.find(':');
  const std::string id =
    colon == std::string::npos ? std::string() : text.substr(0, colon);
  const bool hex = !id.empty() && id.size() <= 8 &&
    std::all_of(id.begin(), id.end(),
                [](unsigned char c) { return std::isxdigit(c) != 0; });
  if (!hex || colon + 1 >= text.size()) {
    throw std::runtime_error(std::string(setting) + ": \"" + text +
                             "\" is not \"<hex id>:<plugin>\"");
  }
  return FormDesc::FromString(text);
}

// the same form: the id, and the plugin compared without case, as the
// engine compares plugin names (the census spells USSEP in lower case)
bool SameForm(const FormDesc& a, const FormDesc& b)
{
  return a.shortFormId == b.shortFormId && a.file.size() == b.file.size() &&
    std::equal(a.file.begin(), a.file.end(), b.file.begin(),
               [](char x, char y) {
                 return std::tolower(static_cast<unsigned char>(x)) ==
                   std::tolower(static_cast<unsigned char>(y));
               });
}

bool HoldsForm(const std::vector<FormDesc>& list, const FormDesc& form)
{
  return std::any_of(list.begin(), list.end(),
                     [&](const FormDesc& f) { return SameForm(f, form); });
}

// one of the census's per-quest maps ({"<quest>": [values]}) as JSON text,
// each value read by `read`; throws naming the setting and the entry
template <class Value, class Read>
std::vector<std::pair<FormDesc, std::vector<Value>>> PlayerQuestMap(
  const char* setting, const std::string& text, Read read)
{
  const auto j = nlohmann::json::parse(text);
  if (!j.is_object()) {
    throw std::runtime_error(std::string(setting) +
                             ": an object {\"<hex id>:<plugin>\": [...]} "
                             "was expected");
  }
  std::vector<std::pair<FormDesc, std::vector<Value>>> out;
  for (const auto& [key, values] : j.items()) {
    if (!values.is_array()) {
      throw std::runtime_error(std::string(setting) + ": \"" + key +
                               "\" names no list");
    }
    std::vector<Value> parsed;
    for (const auto& value : values) {
      parsed.push_back(read(value));
    }
    out.emplace_back(SettingFormDesc(setting, key), std::move(parsed));
  }
  return out;
}

// the two reserved names of a form's queued OnUpdateGameTime registration
// (skyrim-platform ScriptState.cpp's kGameTimeHours and kGameTimeRepeat,
// read by ReadScriptVariables; wire-rules script_variables' GAME_TIME_HOURS
// and GAME_TIME_REPEAT): the re-issue at a login
constexpr const char* kGameTimeHours = "<OnUpdateGameTime>";
constexpr const char* kGameTimeRepeat = "<OnUpdateGameTime:repeat>";

// the wire's cap on a PlayerGlobals watch (wire-schema cap::PLAYER_GLOBALS)
constexpr size_t kPlayerGlobalsMax = 256;

// ADR-068 rung 5, the alias half: one QUST's facts for its class,
// read once per set of game files (the tests' many PartOnes share them, as
// AliasCreationsOf's index): its aliases as libespm's QUST::GetQuestAliases
// reads them, the forms in the load order (an external fill's alias read
// one hop), and its first attached script, which names the key of its
// game-time registration
struct QuestScopeFacts
{
  FormDesc quest;
  std::vector<skymp::rules::QuestScopeAliasRow> aliases;
  std::string firstScript;
  // each script its VMAD attaches to one of its
  // aliases (libespm ScriptData::aliases), with that alias's id
  std::vector<std::pair<uint32_t, std::string>> aliasScripts;
};

const std::vector<QuestScopeFacts>& QuestScopeFactsOf(WorldState& worldState)
{
  static std::map<const espm::Loader*, std::vector<QuestScopeFacts>> g_facts;
  auto it = g_facts.find(&worldState.GetEspm());
  if (it != g_facts.end()) {
    return it->second;
  }
  // built whole before it is kept, so a read that throws keeps nothing
  std::vector<QuestScopeFacts> facts;
  auto& browser = worldState.GetEspm().GetBrowser();
  auto& cache = worldState.GetEspmCache();
  const auto global = [](const espm::LookupResult& at, uint32_t raw) {
    return raw ? at.ToGlobalId(raw) : 0u;
  };
  for (const auto& lookup : browser.GetDistinctRecordsByType("QUST")) {
    const auto* qust = espm::Convert<espm::QUST>(lookup.rec);
    if (!qust) {
      continue;
    }
    QuestScopeFacts quest;
    try {
      quest.quest = FormDesc::FromFormId(
        lookup.ToGlobalId(lookup.rec->GetId()), worldState.espmFiles);
    } catch (const std::exception&) {
      continue;
    }
    for (const auto& alias : qust->GetQuestAliases(cache)) {
      skymp::rules::QuestScopeAliasRow row{};
      row.location = alias.locationAlias;
      row.id = alias.locationAlias ? alias.locationID : alias.aliasID;
      row.forced = global(lookup, alias.aliasForcedReference);
      row.unique_actor = global(lookup, alias.aliasUniqueActor);
      row.created = global(lookup, alias.aliasCreatedObject);
      row.create_at = alias.createAt;
      row.external = false;
      if (!alias.locationAlias && alias.externalAliasReference) {
        const auto other =
          browser.LookupById(global(lookup, alias.externalAliasReference));
        if (const auto* otherQust = espm::Convert<espm::QUST>(other.rec)) {
          for (const auto& theirs : otherQust->GetQuestAliases(cache)) {
            if (!theirs.locationAlias &&
                theirs.aliasID == alias.externalAlias) {
              row.external = true;
              row.external_forced = global(other, theirs.aliasForcedReference);
              row.external_unique_actor =
                global(other, theirs.aliasUniqueActor);
              break;
            }
          }
        }
      }
      quest.aliases.push_back(row);
    }
    espm::ScriptData scriptData;
    lookup.rec->GetScriptData(&scriptData, cache);
    for (const auto& script : scriptData.scripts) {
      if (script.status != 3 && !script.scriptName.empty()) {
        quest.firstScript = script.scriptName;
        break;
      }
    }
    for (const auto& alias : scriptData.aliases) {
      if (alias.aliasId < 0) {
        continue; // an alias object the section did not name
      }
      for (const auto& script : alias.scripts) {
        if (script.status != 3 && !script.scriptName.empty()) {
          quest.aliasScripts.emplace_back(static_cast<uint32_t>(alias.aliasId),
                                          script.scriptName);
        }
      }
    }
    facts.push_back(std::move(quest));
  }
  return g_facts.emplace(&worldState.GetEspm(), std::move(facts))
    .first->second;
}

std::string LowerScriptClass(std::string name)
{
  std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return name;
}

// every script class a QUST's VMAD
// attaches to an alias, by its name without case: true when every alias it
// rides, over every quest, is the player's (wire-rules
// quest_scope::is_players over that quest's aliases), false when one is not.
// Read once per set of game files over the quest scope's facts
// (QuestScopeFactsOf's shape: built whole before it is kept). A script also
// attached to a placed reference is read by its aliases alone (the QUST VMADs
// are what the index reads)
const std::unordered_map<std::string, bool>& PlayerAliasScriptIndexOf(
  WorldState& worldState)
{
  static std::map<const espm::Loader*, std::unordered_map<std::string, bool>>
    g_index;
  auto it = g_index.find(&worldState.GetEspm());
  if (it != g_index.end()) {
    return it->second;
  }
  std::unordered_map<std::string, bool> index;
  for (const auto& q : QuestScopeFactsOf(worldState)) {
    if (q.aliasScripts.empty()) {
      continue;
    }
    const auto players = skymp::rules::quest_scope_player_aliases(
      rust::Slice<const skymp::rules::QuestScopeAliasRow>(q.aliases.data(),
                                                          q.aliases.size()));
    for (const auto& [aliasId, script] : q.aliasScripts) {
      const bool player =
        std::find(players.begin(), players.end(), aliasId) != players.end();
      auto [at, added] = index.emplace(LowerScriptClass(script), player);
      if (!added) {
        at->second = at->second && player;
      }
    }
  }
  return g_index.emplace(&worldState.GetEspm(), std::move(index))
    .first->second;
}

// ADR-068 rung 5: every QUST's and MGEF's
// script attachments with what their properties name, a QUST's alias
// scripts among them (E_SCRIPTCALL_UNNAMED with "the
// class has 0 attachment(s)"), and the SPELs that carry each MGEF, read once
// per set of game files (QuestScopeFactsOf's shape: built whole before it is
// kept, so a read that throws keeps nothing). A script a record marks
// removed (status 3) and a property so marked are skipped, as the core
// reads a VMAD elsewhere
const std::unordered_map<std::string, std::vector<PartOne::ScriptAttachment>>&
ScriptAttachmentIndexOf(WorldState& worldState)
{
  using Index =
    std::unordered_map<std::string, std::vector<PartOne::ScriptAttachment>>;
  static std::map<const espm::Loader*, Index> g_index;
  auto it = g_index.find(&worldState.GetEspm());
  if (it != g_index.end()) {
    return it->second;
  }
  Index index;
  auto& browser = worldState.GetEspm().GetBrowser();
  auto& cache = worldState.GetEspmCache();
  std::unordered_map<uint32_t, std::vector<uint32_t>> carriers;
  for (const auto& lookup :
       browser.GetDistinctRecordsByType(espm::SPEL::kType)) {
    const auto* spel = espm::Convert<espm::SPEL>(lookup.rec);
    if (!spel) {
      continue;
    }
    const uint32_t spell = lookup.ToGlobalId(lookup.rec->GetId());
    for (const auto& effect : spel->GetData(cache).effects) {
      if (!effect.effectFormId) {
        continue;
      }
      auto& spells = carriers[lookup.ToGlobalId(effect.effectFormId)];
      if (std::find(spells.begin(), spells.end(), spell) == spells.end()) {
        spells.push_back(spell);
      }
    }
  }
  for (const char* type : { espm::QUST::kType, espm::MGEF::kType }) {
    const bool quest = !std::strcmp(type, espm::QUST::kType);
    for (const auto& lookup : browser.GetDistinctRecordsByType(type)) {
      espm::ScriptData scriptData;
      lookup.rec->GetScriptData(&scriptData, cache);
      const uint32_t form = lookup.ToGlobalId(lookup.rec->GetId());
      // a QUST's alias scripts beside its own (libespm's ScriptData::
      // aliases, the VMAD's Alias Scripts Section): each an attachment of
      // the quest, live as the quest is, its properties named as the
      // quest's own scripts' are; PresetsEyes.esp carries its script on its
      // player alias alone, as eight quests of Skyrim.esm,
      // Dawnguard.esm and Dragonborn.esm do
      std::vector<const espm::Script*> scripts;
      for (const auto& script : scriptData.scripts) {
        scripts.push_back(&script);
      }
      for (const auto& alias : scriptData.aliases) {
        for (const auto& script : alias.scripts) {
          scripts.push_back(&script);
        }
      }
      for (const espm::Script* each : scripts) {
        const auto& script = *each;
        if (script.status == 3 || script.scriptName.empty()) {
          continue;
        }
        PartOne::ScriptAttachment attachment;
        attachment.form = form;
        attachment.quest = quest;
        if (!quest) {
          if (const auto c = carriers.find(form); c != carriers.end()) {
            attachment.spells = c->second;
          }
        }
        const auto add = [&](uint32_t named) {
          if (named == 0 ||
              std::any_of(attachment.named.begin(), attachment.named.end(),
                          [&](const auto& n) { return n.form == named; })) {
            return;
          }
          PartOne::ScriptAttachment::Named n;
          n.form = named;
          const auto list = browser.LookupById(named);
          if (const auto* flst = espm::Convert<espm::FLST>(list.rec)) {
            for (uint32_t member : flst->GetData(cache).formIds) {
              n.members.push_back(list.ToGlobalId(member));
            }
          }
          attachment.named.push_back(std::move(n));
        };
        for (const auto& property : script.properties) {
          if (property.status == 3) {
            continue;
          }
          if (property.type == espm::Property::Type::Object &&
              property.value.formId) {
            add(lookup.ToGlobalId(property.value.formId));
          } else if (property.type == espm::Property::Type::ObjectArray) {
            for (const auto& element : property.array) {
              if (element.formId) {
                add(lookup.ToGlobalId(element.formId));
              }
            }
          }
        }
        index[LowerScriptClass(script.scriptName)].push_back(
          std::move(attachment));
      }
    }
  }
  return g_index.emplace(&worldState.GetEspm(), std::move(index))
    .first->second;
}

// ADR-073 step 4's S6: every QUST's, INFO's and SCEN's
// script attachments by class (their VMADs' primary scripts, where the
// Creation Kit attaches a quest's QF_, a topic info's TIF__ and a scene's SF_
// fragment script beside any other: Skyrim.esm's INFO 0x24528 attaches
// TIF__00024528, SCEN 0x383a3 SF_MS13CamillaStage10Scene_000383A3), each with
// its quest: a QUST's own; an INFO's its topic's, the
// DIAL that labels its TOPIC_CHILDREN group (GroupHeader::GetParentDIAL), by
// its QNAM (DA01IntroRumorsTopic 0x24390 names DA01Intro 0x92e25); a SCEN's
// its PNAM (0x383a3 names MS13 0x39645). A quest marker's cause is its
// ScriptCall's `caller` class read by these, never by its name's prefix. A
// script a record marks removed (status 3) is skipped, as the attachments
// skip it; read once per set of game files (ScriptAttachmentIndexOf's
// shape: built whole before it is kept)
const std::unordered_map<std::string, std::vector<PartOne::ScriptCause>>&
ScriptCauseIndexOf(WorldState& worldState)
{
  using Index =
    std::unordered_map<std::string, std::vector<PartOne::ScriptCause>>;
  static std::map<const espm::Loader*, Index> g_index;
  auto it = g_index.find(&worldState.GetEspm());
  if (it != g_index.end()) {
    return it->second;
  }
  Index index;
  auto& browser = worldState.GetEspm().GetBrowser();
  auto& cache = worldState.GetEspmCache();
  const auto add = [&](const espm::LookupResult& lookup, uint8_t kind,
                       uint32_t quest) {
    espm::ScriptData scriptData;
    lookup.rec->GetScriptData(&scriptData, cache);
    const uint32_t form = lookup.ToGlobalId(lookup.rec->GetId());
    for (const auto& script : scriptData.scripts) {
      if (script.status == 3 || script.scriptName.empty()) {
        continue;
      }
      auto& causes = index[LowerScriptClass(script.scriptName)];
      if (std::none_of(causes.begin(), causes.end(),
                       [&](const auto& c) { return c.form == form; })) {
        causes.push_back(PartOne::ScriptCause{ kind, form, quest });
      }
    }
  };
  for (const auto& lookup :
       browser.GetDistinctRecordsByType(espm::QUST::kType)) {
    add(lookup, 1, lookup.ToGlobalId(lookup.rec->GetId()));
  }
  for (const auto& lookup :
       browser.GetDistinctRecordsByType(espm::INFO::kType)) {
    uint32_t quest = 0;
    const auto& groups = browser.GetParentGroupsEnsured(lookup.rec);
    uint32_t dial = 0;
    if (!groups.empty() && groups.back()->GetParentDIAL(dial)) {
      const auto topic = browser.LookupById(lookup.ToGlobalId(dial));
      if (const auto* d = espm::Convert<espm::DIAL>(topic.rec)) {
        const uint32_t named = d->GetData(cache).quest;
        quest = named ? topic.ToGlobalId(named) : 0;
      }
    }
    add(lookup, 2, quest);
  }
  for (const auto& lookup :
       browser.GetDistinctRecordsByType(espm::SCEN::kType)) {
    uint32_t quest = 0;
    if (const auto* scene = espm::Convert<espm::SCEN>(lookup.rec)) {
      const uint32_t named = scene->GetData(cache).quest;
      quest = named ? lookup.ToGlobalId(named) : 0;
    }
    add(lookup, 3, quest);
  }
  return g_index.emplace(&worldState.GetEspm(), std::move(index))
    .first->second;
}

std::vector<skymp::rules::QuestStageEntry> QuestEntries(
  const std::vector<FormDesc>& quests)
{
  std::vector<skymp::rules::QuestStageEntry> entries;
  entries.reserve(quests.size());
  for (const auto& q : quests) {
    entries.push_back({ q.shortFormId, rust::String(q.file), 0 });
  }
  return entries;
}

// ADR-073 decision 14: a Story Manager instance is a quest the Story Manager
// starts on an event, its QUST ENAM (CommonLibSSE-NG
// include/RE/T/TESQuest.h:264, TESQuest::eventID), read in the last file's
// version (GetDistinctRecordsByType); one that file deletes or marks ignored
// is none (RecordFlags kDeleted 1 << 5 and kIgnored 1 << 12). Its cast is
// condition-picked when an alias holds none of the fills that fix it (a
// forced reference ALFR or location ALFL, a unique actor ALUA, the event's
// data ALFE, a reference in another alias's location ALFA, a created object
// ALCO, another quest's alias ALEQ) and is no "fill type none" alias (FNAM
// 0x800): the engine picks such an alias by its conditions, on each game. The
// nodes that name a quest (libespm SMQN.h, its NNAMs: CommonLibSSE-NG
// include/RE/B/BGSStoryManagerQuestNode.h:48), each named "<editor id> <hex
// id>" or "<hex id>", are read for the lines. Built once per set of game
// files (QuestScopeFactsOf's shape: built whole before it is kept)
struct StoryQuest
{
  FormDesc quest;
  std::string event;
  std::vector<std::string> picked;
};

struct StoryNamed
{
  FormDesc quest;
  std::string firstNode;
  size_t nodes = 0;
};

struct StoryIndex
{
  std::vector<StoryQuest> quests;
  std::vector<StoryNamed> named;
  size_t nodes = 0;
};

constexpr uint32_t kStoryNodeSkipped = (1u << 5) | (1u << 12);

// a fill is read by its field's presence: ALFA and ALEA name an alias by its
// id, which may be 0
bool IsAliasFill(const char* type)
{
  static constexpr const char* kFills[] = { "ALFR", "ALFL", "ALUA", "ALFE",
                                            "ALFA", "ALCO", "ALEQ" };
  for (const char* fill : kFills) {
    if (!std::memcmp(type, fill, 4)) {
      return true;
    }
  }
  return false;
}

const StoryIndex& StoryIndexOf(WorldState& worldState)
{
  static std::map<const espm::Loader*, StoryIndex> g_story;
  auto it = g_story.find(&worldState.GetEspm());
  if (it != g_story.end()) {
    return it->second;
  }
  StoryIndex index;
  auto& browser = worldState.GetEspm().GetBrowser();
  auto& cache = worldState.GetEspmCache();
  for (const auto& lookup :
       browser.GetDistinctRecordsByType(espm::QUST::kType)) {
    const auto* quest = espm::Convert<espm::QUST>(lookup.rec);
    if (!quest || (lookup.rec->GetFlags() & kStoryNodeSkipped) != 0) {
      continue;
    }
    // the event, and each alias (ALST or ALLS to ALED) with its name, its
    // flags and whether a fill fixes it
    struct AliasRead
    {
      std::string name;
      uint32_t flags = 0;
      bool fixed = false;
    };
    std::string event;
    std::vector<AliasRead> aliases;
    bool inAlias = false;
    espm::RecordHeaderAccess::IterateFields(
      lookup.rec,
      [&](const char* type, uint32_t size, const char* data) {
        if (!std::memcmp(type, "ENAM", 4) && size >= 4 && event.empty()) {
          event.assign(data, 4);
        } else if (!std::memcmp(type, "ALST", 4) ||
                   !std::memcmp(type, "ALLS", 4)) {
          aliases.emplace_back();
          inAlias = true;
        } else if (!std::memcmp(type, "ALED", 4)) {
          inAlias = false;
        } else if (inAlias && !std::memcmp(type, "ALID", 4)) {
          aliases.back().name.assign(data, strnlen(data, size));
        } else if (inAlias && !std::memcmp(type, "FNAM", 4) && size >= 4) {
          std::memcpy(&aliases.back().flags, data, 4);
        } else if (inAlias && IsAliasFill(type)) {
          aliases.back().fixed = true;
        }
      },
      cache);
    if (event.empty() || event == std::string(4, '\0')) {
      continue;
    }
    StoryQuest entry;
    try {
      entry.quest = FormDesc::FromFormId(
        lookup.ToGlobalId(lookup.rec->GetId()), worldState.espmFiles);
    } catch (const std::exception&) {
      continue;
    }
    entry.event = event;
    for (const auto& alias : aliases) {
      if (!alias.fixed && (alias.flags & espm::QUST::Alias::NoFillType) == 0) {
        entry.picked.push_back(alias.name);
      }
    }
    index.quests.push_back(std::move(entry));
  }
  for (const auto& lookup :
       browser.GetDistinctRecordsByType(espm::SMQN::kType)) {
    const auto* node = espm::Convert<espm::SMQN>(lookup.rec);
    if (!node || (lookup.rec->GetFlags() & kStoryNodeSkipped) != 0) {
      continue;
    }
    ++index.nodes;
    const char* editorId = lookup.rec->GetEditorId(cache);
    const uint32_t nodeId = lookup.ToGlobalId(lookup.rec->GetId());
    const std::string name = editorId && *editorId
      ? fmt::format("{} {:x}", editorId, nodeId)
      : fmt::format("{:x}", nodeId);
    for (const uint32_t raw : node->GetData(cache).quests) {
      if (raw == 0) {
        continue;
      }
      FormDesc quest;
      try {
        quest =
          FormDesc::FromFormId(lookup.ToGlobalId(raw), worldState.espmFiles);
      } catch (const std::exception&) {
        continue;
      }
      const auto at = std::find_if(
        index.named.begin(), index.named.end(),
        [&](const StoryNamed& q) { return SameForm(q.quest, quest); });
      if (at == index.named.end()) {
        index.named.push_back({ quest, name, 1 });
      } else {
        ++at->nodes;
      }
    }
  }
  return g_story.emplace(&worldState.GetEspm(), std::move(index))
    .first->second;
}
}

void PartOne::SetQuestScopeSettings(const std::string& modeJson,
                                    const std::string& playerQuestsJson,
                                    const std::string& playerStartedQuestsJson)
{
  pImpl->questScope = skymp::rules::new_quest_scope(modeJson, playerQuestsJson,
                                                    playerStartedQuestsJson);
  spdlog::info("PartOne::SetQuestScopeSettings - questScope {}, playerQuests "
               "{}, playerStartedQuests {}",
               modeJson, playerQuestsJson, playerStartedQuestsJson);
  ComposeQuestScope();
}

void PartOne::SetScriptVariablesSettings(
  const std::string& conditionVariablesJson)
{
  pImpl->scriptVariables =
    skymp::rules::new_script_variables(conditionVariablesJson);
  spdlog::info("PartOne::SetScriptVariablesSettings - {} key(s)",
               pImpl->scriptVariables->script_variables_watch().size());
  ComposeQuestScope();
}

void PartOne::SetPlayerQuestSettings(const std::string& globalsJson,
                                     const std::string& variablesJson,
                                     const std::string& callersJson)
{
  pImpl->playerQuestGlobals = PlayerQuestMap<FormDesc>(
    "playerQuestGlobals", globalsJson, [](const nlohmann::json& v) {
      if (!v.is_string()) {
        throw std::runtime_error("playerQuestGlobals: " + v.dump() +
                                 " is not \"<hex id>:<plugin>\"");
      }
      return SettingFormDesc("playerQuestGlobals", v.get<std::string>());
    });
  pImpl->playerQuestVariables =
    PlayerQuestMap<std::pair<std::string, std::string>>(
      "playerQuestVariables", variablesJson, [](const nlohmann::json& v) {
        // "<script>::<var>", split at the first "::" (the census's
        // ownVariables and the lab grammar's spelling: the variable of an
        // auto property is "::<name>_var")
        const std::string text = v.is_string() ? v.get<std::string>() : "";
        const auto at = text.find("::");
        if (at == std::string::npos || at == 0 || at + 2 >= text.size()) {
          throw std::runtime_error("playerQuestVariables: " + v.dump() +
                                   " is not \"<script>::<var>\"");
        }
        return std::make_pair(text.substr(0, at), text.substr(at + 2));
      });
  pImpl->playerQuestCallers = PlayerQuestMap<uint16_t>(
    "playerQuestCallers", callersJson, [](const nlohmann::json& v) {
      if (!v.is_number_unsigned() || v.get<uint64_t>() > 0xffff) {
        throw std::runtime_error("playerQuestCallers: " + v.dump() +
                                 " is no stage (0 to 65535)");
      }
      return static_cast<uint16_t>(v.get<uint64_t>());
    });
  spdlog::info("PartOne::SetPlayerQuestSettings - {} quest(s) with globals, "
               "{} with variables, {} calling one",
               pImpl->playerQuestGlobals.size(),
               pImpl->playerQuestVariables.size(),
               pImpl->playerQuestCallers.size());
  ComposeQuestScope();
}

void PartOne::SetQuestStoryInstancesSettings(const std::string& settingJson)
{
  pImpl->questStoryWorld =
    skymp::rules::quest_story_instances_world(settingJson);
  spdlog::info("PartOne::SetQuestStoryInstancesSettings - "
               "questStoryInstances {}",
               settingJson);
  ComposeStoryQuests();
}

void PartOne::SetQuestPlayerAliasCauseSettings(const std::string& settingJson)
{
  pImpl->questPlayerAliasWorld =
    skymp::rules::quest_player_alias_cause_world(settingJson);
  spdlog::info("PartOne::SetQuestPlayerAliasCauseSettings - "
               "questPlayerAliasCause {}",
               settingJson);
}

bool PartOne::QuestPlayerAliasCauseSeat() const
{
  return !pImpl->questPlayerAliasWorld;
}

bool PartOne::ScriptRidesPlayerAliasesOnly(const std::string& script) const
{
  if (!pImpl->playerAliasScripts || script.empty()) {
    return false;
  }
  const auto it = pImpl->playerAliasScripts->find(LowerScriptClass(script));
  return it != pImpl->playerAliasScripts->end() && it->second;
}

void PartOne::ComposeStoryQuests()
{
  if (!HasEspm()) {
    return; // AttachEspm composes once the game files are here
  }
  const auto& index = StoryIndexOf(worldState);
  std::vector<FormDesc> kept;
  for (const auto& q : index.quests) {
    if (!q.picked.empty()) {
      kept.push_back(q.quest);
    }
  }
  const auto entries = QuestEntries(kept);
  pImpl->questRuns->quest_runs_set_story(
    rust::Slice<const skymp::rules::QuestStageEntry>(entries.data(),
                                                     entries.size()),
    pImpl->questStoryWorld);
  spdlog::info("[verb:quest-stage] {} quest(s) the Story Manager starts on an "
               "event (QUST ENAM; {} quest node(s) read): {} with an alias "
               "their conditions pick, {}; {} with every alias fixed, judged "
               "by their cause (questStoryInstances {}, ADR-073 decision 14)",
               index.quests.size(), index.nodes, kept.size(),
               pImpl->questStoryWorld ? "judged by their cause too"
                                      : "each seat's own in runs and stages",
               index.quests.size() - kept.size(),
               pImpl->questStoryWorld ? "world" : "seat");
}

std::string PartOne::StoryNodesOf(const FormDesc& quest)
{
  if (!HasEspm()) {
    return std::string();
  }
  for (const auto& q : StoryIndexOf(worldState).named) {
    if (SameForm(q.quest, quest)) {
      return q.nodes > 1
        ? fmt::format("{} and {} more", q.firstNode, q.nodes - 1)
        : q.firstNode;
    }
  }
  return std::string();
}

std::string PartOne::StoryPickedOf(const FormDesc& quest)
{
  if (!HasEspm()) {
    return std::string();
  }
  for (const auto& q : StoryIndexOf(worldState).quests) {
    if (SameForm(q.quest, quest)) {
      std::string out;
      for (const auto& name : q.picked) {
        out += (out.empty() ? "" : ", ") + name;
      }
      return out;
    }
  }
  return std::string();
}

void PartOne::ComposeQuestScope()
{
  if (!HasEspm()) {
    return; // AttachEspm composes once the game files are here
  }
  const auto& facts = QuestScopeFactsOf(worldState);
  const bool acting = pImpl->questScope->quest_scope_acting();
  std::vector<FormDesc> marked;
  std::vector<const QuestScopeFacts*> markedFacts;
  for (const auto& q : facts) {
    const rust::Slice<const skymp::rules::QuestScopeAliasRow> aliases(
      q.aliases.data(), q.aliases.size());
    if (pImpl->questScope->quest_scope_class(q.quest.shortFormId, q.quest.file,
                                             aliases) == 1) {
      marked.push_back(q.quest);
      markedFacts.push_back(&q);
    }
  }

  // the measurement: the class and
  // its overlap with the denied list and the retired allowed one, either
  // mode, before anything is composed; and the started half:
  // how many it names, and each it names that no QUST of the game files is
  // (a list left logs what falls through, ADR-073)
  size_t denied = 0;
  size_t allowed = 0;
  std::string ids;
  for (const auto& q : marked) {
    if (pImpl->sharedQuests->shared_quests_check(q.shortFormId, q.file) == 2) {
      ++denied;
    }
    if (HoldsForm(pImpl->retiredAllowed, q)) {
      ++allowed;
    }
    ids += (ids.empty() ? "" : ", ") + q.ToString();
  }
  const auto started = pImpl->questScope->quest_scope_started();
  std::string unknown;
  for (const auto& entry : started) {
    const FormDesc quest(entry.short_id, std::string(entry.file));
    const bool known =
      std::any_of(facts.begin(), facts.end(), [&](const QuestScopeFacts& q) {
        return SameForm(q.quest, quest);
      });
    if (!known) {
      unknown += (unknown.empty() ? "" : ", ") + quest.ToString();
    }
  }
  spdlog::info(
    "[verb:quest-stage] quest scope ({}): {} per player: {}; {} "
    "denied, {} allowed; {} named by its start "
    "(playerStartedQuests){}",
    acting ? "derived" : "off", marked.size(), ids, denied, allowed,
    started.size(),
    unknown.empty()
      ? std::string()
      : fmt::format(", {} naming no quest of the game files", unknown));
  pImpl->questScopeMarked = marked;

  // the composition, while the scope acts ("off" leaves the settings as
  // written)
  pImpl->playerClassQuests = acting ? marked : std::vector<FormDesc>();
  const auto entries = QuestEntries(pImpl->playerClassQuests);
  const rust::Slice<const skymp::rules::QuestStageEntry> entrySlice(
    entries.data(), entries.size());
  pImpl->sharedQuests->shared_quests_set_player(entrySlice);

  // the re-issue keys: each composed quest's scalar variables (the census's
  // playerQuestVariables) and its game-time registration's two names, keyed
  // by the quest's first variable's script or, with none listed, its first
  // attached one (the platform reads a registration by the form, whatever
  // the script)
  std::vector<skymp::rules::ScriptVarKeyRow> own;
  if (acting) {
    for (const QuestScopeFacts* q : markedFacts) {
      std::string script;
      for (const auto& [quest, variables] : pImpl->playerQuestVariables) {
        if (!SameForm(quest, q->quest)) {
          continue;
        }
        for (const auto& [scriptName, var] : variables) {
          if (script.empty()) {
            script = scriptName;
          }
          own.push_back({ q->quest.shortFormId, rust::String(q->quest.file),
                          rust::String(scriptName), rust::String(var), true });
        }
      }
      if (script.empty()) {
        script = q->firstScript;
      }
      if (script.empty()) {
        continue; // no script attached: nothing registers for game time
      }
      for (const char* name : { kGameTimeHours, kGameTimeRepeat }) {
        own.push_back({ q->quest.shortFormId, rust::String(q->quest.file),
                        rust::String(script), rust::String(name), true });
      }
    }
  }
  const size_t ownKept = pImpl->scriptVariables->script_variables_set_player(
    entrySlice,
    rust::Slice<const skymp::rules::ScriptVarKeyRow>(own.data(), own.size()));

  // the stages relayed served
  pImpl->servedStages.clear();
  if (acting) {
    for (const auto& [quest, stages] : pImpl->playerQuestCallers) {
      if (HoldsForm(marked, quest)) {
        spdlog::info("[verb:quest-stage] playerQuestCallers names {}, a quest "
                     "the scope marks per player: none of its stages is "
                     "relayed served (ADR-073)",
                     quest.ToString());
        continue;
      }
      for (uint16_t stage : stages) {
        pImpl->servedStages.emplace_back(quest, stage);
      }
    }
  }

  ComposePlayerGlobals();
  if (acting) {
    spdlog::info("[verb:quest-stage] quest scope composed: {} quest(s) per "
                 "player, {} own key(s) of {} named, {} stage(s) relayed "
                 "served",
                 pImpl->playerClassQuests.size(), ownKept, own.size(),
                 pImpl->servedStages.size());
  }
}

void PartOne::ComposePlayerGlobals()
{
  // the player class's globals (playerQuestGlobals) join the setting's, each
  // once, so the player keeps them and WorldGlobal refuses them; nothing
  // joins while the scope does not act
  std::vector<std::string> added;
  if (!pImpl->playerClassQuests.empty() &&
      !pImpl->playerQuestGlobals.empty()) {
    const auto listed =
      nlohmann::json::parse(pImpl->playerGlobalsJson, nullptr, false);
    std::vector<FormDesc> have;
    if (listed.is_array()) {
      for (const auto& e : listed) {
        if (e.is_string()) {
          have.push_back(FormDesc::FromString(e.get<std::string>()));
        } else if (e.is_object() && e.contains("global") &&
                   e["global"].is_string()) {
          have.push_back(FormDesc::FromString(e["global"].get<std::string>()));
        }
      }
    }
    for (const auto& quest : pImpl->playerClassQuests) {
      for (const auto& [owner, globals] : pImpl->playerQuestGlobals) {
        if (!SameForm(owner, quest)) {
          continue;
        }
        for (const auto& global : globals) {
          if (!HoldsForm(have, global) && have.size() < kPlayerGlobalsMax) {
            have.push_back(global);
            added.push_back(global.ToString());
          }
        }
      }
    }
  }
  if (added.empty()) {
    pImpl->playerGlobals =
      skymp::rules::new_player_globals(pImpl->playerGlobalsJson);
    return;
  }
  auto merged =
    nlohmann::json::parse(pImpl->playerGlobalsJson, nullptr, false);
  if (!merged.is_array()) {
    merged = nlohmann::json::array();
  }
  for (const auto& global : added) {
    merged.push_back(global);
  }
  try {
    pImpl->playerGlobals = skymp::rules::new_player_globals(merged.dump());
    spdlog::info("[verb:quest-stage] quest scope: {} global(s) of the player "
                 "class kept per player (playerQuestGlobals)",
                 added.size());
  } catch (const std::exception& e) {
    spdlog::error("[verb:quest-stage] quest scope: the player class's {} "
                  "global(s) refused by playerGlobals ({}); the setting's "
                  "list stands",
                  added.size(), e.what());
    pImpl->playerGlobals =
      skymp::rules::new_player_globals(pImpl->playerGlobalsJson);
  }
}

const std::vector<FormDesc>& PartOne::QuestScopeMarked() const
{
  return pImpl->questScopeMarked;
}

const std::vector<FormDesc>& PartOne::PlayerClassQuests() const
{
  return pImpl->playerClassQuests;
}

bool PartOne::IsServedStage(const FormDesc& quest, uint16_t stage) const
{
  return std::any_of(pImpl->servedStages.begin(), pImpl->servedStages.end(),
                     [&](const auto& served) {
                       return served.second == stage &&
                         SameForm(served.first, quest);
                     });
}

skymp::rules::QuestRuns& PartOne::GetQuestRunRules()
{
  return *pImpl->questRuns;
}

skymp::rules::ScriptVariables& PartOne::GetScriptVariableRules()
{
  return *pImpl->scriptVariables;
}

skymp::rules::PlayerOverlays& PartOne::GetPlayerOverlays()
{
  return *pImpl->playerOverlays;
}

std::pair<std::vector<FormDesc>, std::vector<FormDesc>>
PartOne::QuestRunsAtLogin()
{
  std::vector<skymp::rules::QuestRunRow> record;
  for (const auto& run : GetQuestRuns()) {
    record.push_back({ run.quest.shortFormId, rust::String(run.quest.file),
                       run.running, run.seq });
  }
  // the journal's stages: a quest recorded stopped whose stages the login
  // replays is started ahead of them too
  std::vector<skymp::rules::QuestStageEntry> stages;
  for (const auto& done : GetQuestStages()) {
    stages.push_back(
      { done.quest.shortFormId, rust::String(done.quest.file), done.stage });
  }
  const auto login = pImpl->questRuns->quest_runs_at_login(
    rust::Slice<const skymp::rules::QuestRunRow>(record.data(), record.size()),
    *pImpl->sharedQuests,
    rust::Slice<const skymp::rules::QuestStageEntry>(stages.data(),
                                                     stages.size()));
  std::pair<std::vector<FormDesc>, std::vector<FormDesc>> out;
  for (const auto& e : login.starts) {
    out.first.push_back(FormDesc(e.short_id, std::string(e.file)));
  }
  for (const auto& e : login.stops) {
    out.second.push_back(FormDesc(e.short_id, std::string(e.file)));
  }
  return out;
}

std::optional<RaceOverlay> PartOne::PlayerOverlayOf(uint32_t actorId) const
{
  const auto row = pImpl->playerOverlays->player_overlay(actorId);
  // an overlay over no recorded race (a player with no look) is never sent:
  // the wire's overlay names both races (wire-validate check_race_overlay)
  if (!row.open || row.race == 0 || row.base == 0) {
    return std::nullopt;
  }
  RaceOverlay overlay;
  overlay.open = true;
  overlay.race = row.race;
  overlay.base = row.base;
  overlay.spells.assign(row.spells.begin(), row.spells.end());
  overlay.shouts.assign(row.shouts.begin(), row.shouts.end());
  overlay.items.assign(row.items.begin(), row.items.end());
  return overlay;
}

const std::vector<PartOne::ScriptAttachment>& PartOne::ScriptAttachmentsOf(
  const std::string& scriptClass) const
{
  static const std::vector<ScriptAttachment> kNone;
  if (!pImpl->scriptAttachments) {
    return kNone;
  }
  const auto it =
    pImpl->scriptAttachments->find(LowerScriptClass(scriptClass));
  return it == pImpl->scriptAttachments->end() ? kNone : it->second;
}

bool PartOne::QuestAttachmentLive(uint32_t questId)
{
  if (!HasEspm()) {
    return false;
  }
  FormDesc quest;
  try {
    quest = FormDesc::FromFormId(questId, worldState.espmFiles);
  } catch (const std::exception&) {
    return false;
  }
  if (HoldsForm(pImpl->playerClassQuests, quest)) {
    return true;
  }
  const auto runs = GetQuestRuns();
  if (std::any_of(runs.begin(), runs.end(), [&](const auto& run) {
        return run.running && SameForm(run.quest, quest);
      })) {
    return true;
  }
  const auto stages = GetQuestStages();
  return std::any_of(stages.begin(), stages.end(), [&](const auto& stage) {
    return SameForm(stage.quest, quest);
  });
}

const std::vector<PartOne::ScriptCause>& PartOne::ScriptCausesOf(
  const std::string& scriptClass) const
{
  static const std::vector<ScriptCause> kNone;
  if (!pImpl->scriptCauses) {
    return kNone;
  }
  const auto it = pImpl->scriptCauses->find(LowerScriptClass(scriptClass));
  return it == pImpl->scriptCauses->end() ? kNone : it->second;
}

bool PartOne::QuestCauseLive(uint32_t questId)
{
  if (questId == 0 || !HasEspm()) {
    return false;
  }
  if (QuestAttachmentLive(questId)) {
    return true;
  }
  // a Start Game Enabled quest runs on every seat from the game's start
  // (UESP, "Skyrim Mod:Mod File Format/QUST", DNAM main flags 0x01; libespm
  // QUST::QuestData::StartGameEnabled), live until the journal records its
  // stop: Riverwood's rumor's DA01Intro 0x92e25 holds no stage before its
  // topic info's fragment sets one
  const auto* qust =
    espm::Convert<espm::QUST>(GetEspm().GetBrowser().LookupById(questId).rec);
  if (!qust) {
    return false;
  }
  const auto data = qust->GetData(worldState.GetEspmCache());
  if (!data.questData ||
      !(data.questData->mainFlags & espm::QUST::QuestData::StartGameEnabled)) {
    return false;
  }
  FormDesc quest;
  try {
    quest = FormDesc::FromFormId(questId, worldState.espmFiles);
  } catch (const std::exception&) {
    return false;
  }
  const auto runs = GetQuestRuns();
  return std::none_of(runs.begin(), runs.end(), [&](const auto& run) {
    return !run.running && SameForm(run.quest, quest);
  });
}

const std::vector<uint32_t>& PartOne::LeveledReach(uint32_t list)
{
  static const std::vector<uint32_t> kNone;
  if (!HasEspm() || list == 0) {
    return kNone;
  }
  auto it = pImpl->leveledReach.find(list);
  if (it == pImpl->leveledReach.end()) {
    auto& browser = GetEspm().GetBrowser();
    auto reach = LeveledListUtils::Reach(browser, browser.LookupById(list));
    // sorted, so a landing's check is a binary search (a boss chest's list
    // reaches thousands of bases)
    std::sort(reach.begin(), reach.end());
    it = pImpl->leveledReach.emplace(list, std::move(reach)).first;
  }
  return it->second;
}

bool PartOne::HeadPartFitsRace(uint32_t part, uint32_t race)
{
  if (race == 0) {
    return false;
  }
  // a part that lists no race is no race's
  return HeadPartRaceListHolds(part, race).value_or(false);
}

std::optional<bool> PartOne::HeadPartRaceListHolds(uint32_t part,
                                                   uint32_t race)
{
  if (!HasEspm()) {
    return std::nullopt;
  }
  auto& browser = GetEspm().GetBrowser();
  auto& cache = worldState.GetEspmCache();
  const auto lookup = browser.LookupById(part);
  const auto* hdpt = espm::Convert<espm::HDPT>(lookup.rec);
  if (!hdpt) {
    return std::nullopt;
  }
  const uint32_t validRaces = hdpt->GetData(cache).validRaces;
  if (validRaces == 0) {
    return std::nullopt;
  }
  const auto list = browser.LookupById(lookup.ToGlobalId(validRaces));
  const auto* flst = espm::Convert<espm::FLST>(list.rec);
  if (!flst) {
    return std::nullopt;
  }
  for (uint32_t member : flst->GetData(cache).formIds) {
    if (list.ToGlobalId(member) == race) {
      return true;
    }
  }
  return false;
}

bool PartOne::WearHeadPart(Appearance& look, uint32_t part)
{
  if (!HasEspm()) {
    return false;
  }
  auto& browser = GetEspm().GetBrowser();
  auto& cache = worldState.GetEspmCache();
  const auto typeOf = [&](uint32_t id) -> std::optional<uint32_t> {
    const auto* hdpt = espm::Convert<espm::HDPT>(browser.LookupById(id).rec);
    return hdpt ? std::optional<uint32_t>(hdpt->GetData(cache).type)
                : std::nullopt;
  };
  const auto type = typeOf(part);
  if (!type ||
      std::find(look.headpartIds.begin(), look.headpartIds.end(), part) !=
        look.headpartIds.end()) {
    return false;
  }
  auto& parts = look.headpartIds;
  parts.erase(
    std::remove_if(parts.begin(), parts.end(),
                   [&](uint32_t worn) { return typeOf(worn) == type; }),
    parts.end());
  parts.push_back(part);
  return true;
}

uint32_t PartOne::LookFormIdOf(const std::string& plugin, uint32_t id) const
{
  const auto& files = worldState.espmFiles;
  for (const auto& file : files) {
    if (file.size() == plugin.size() &&
        std::equal(file.begin(), file.end(), plugin.begin(),
                   [](char a, char b) {
                     return std::tolower(static_cast<unsigned char>(a)) ==
                       std::tolower(static_cast<unsigned char>(b));
                   })) {
      return FormDesc(id & 0x00ffffff, file).ToFormId(files);
    }
  }
  return 0;
}

bool PartOne::WearHeadPartInLook(std::string& look, uint32_t part)
{
  if (!HasEspm() || look.empty()) {
    return false;
  }
  auto& browser = GetEspm().GetBrowser();
  auto& cache = worldState.GetEspmCache();
  const auto typeOf = [&](uint32_t id) -> std::optional<uint32_t> {
    const auto* hdpt = espm::Convert<espm::HDPT>(browser.LookupById(id).rec);
    return hdpt ? std::optional<uint32_t>(hdpt->GetData(cache).type)
                : std::nullopt;
  };
  const auto type = typeOf(part);
  if (!type) {
    return false;
  }
  const auto facts = skymp::rules::racemenu_look_facts(rust::Str(look));
  if (!facts.ok) {
    return false;
  }
  // one byte a listed part, in the look's order: of `part`'s type or not
  std::vector<uint8_t> sameType;
  sameType.reserve(facts.parts.size());
  for (const auto& ref : facts.parts) {
    const uint32_t listed = LookFormIdOf(std::string(ref.plugin), ref.id);
    sameType.push_back(listed != 0 && typeOf(listed) == type ? 1 : 0);
  }
  FormDesc desc;
  try {
    desc = FormDesc::FromFormId(part, worldState.espmFiles);
  } catch (const std::exception&) {
    return false; // a part in no loaded plugin
  }
  const auto rewritten = skymp::rules::racemenu_with_head_part(
    rust::Str(look),
    rust::Slice<const uint8_t>(sameType.data(), sameType.size()),
    rust::Str(desc.file), desc.shortFormId, *type);
  if (rewritten.empty()) {
    return false;
  }
  look = std::string(rewritten);
  return true;
}

PartOne::HeadPartRecord PartOne::RecordHeadPart(MpActor& actor, uint32_t part)
{
  HeadPartRecord recorded;
  if (const auto current = actor.GetAppearance()) {
    Appearance look = *current;
    if (WearHeadPart(look, part)) {
      actor.SetAppearance(&look);
      recorded.look = true;
    }
  }
  std::string preset = actor.GetRaceMenuPreset();
  if (WearHeadPartInLook(preset, part) &&
      actor.SetRaceMenuPreset(std::move(preset))) {
    recorded.preset = true;
  }
  return recorded;
}

size_t PartOne::WearOwnPartsInLook(std::string& preset,
                                   const std::vector<uint32_t>& parts)
{
  if (!HasEspm() || preset.empty()) {
    return 0;
  }
  auto& browser = GetEspm().GetBrowser();
  auto& cache = worldState.GetEspmCache();
  // a part's HDPT type (PNAM), WearHeadPart's reading
  const auto typeOf = [&](uint32_t id) -> std::optional<uint32_t> {
    const auto* hdpt = espm::Convert<espm::HDPT>(browser.LookupById(id).rec);
    return hdpt ? std::optional<uint32_t>(hdpt->GetData(cache).type)
                : std::nullopt;
  };
  std::vector<std::optional<uint32_t>> types;
  types.reserve(parts.size());
  for (uint32_t part : parts) {
    types.push_back(typeOf(part));
  }
  // each part of a type the report names once, ChangeHeadPart's rewrite (a
  // look that names it already, or names no part of its type, is left as it
  // is)
  size_t rewritten = 0;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (!types[i] || std::count(types.begin(), types.end(), types[i]) != 1) {
      continue;
    }
    if (WearHeadPartInLook(preset, parts[i])) {
      ++rewritten;
    }
  }
  return rewritten;
}

PartOne::HeadPartRecord PartOne::RecordOwnHeadParts(
  MpActor& actor, const std::vector<uint32_t>& parts)
{
  HeadPartRecord recorded;
  const auto current = actor.GetAppearance();
  if (!HasEspm() || !current || parts.empty()) {
    return recorded;
  }

  // the stored look first (WearOwnPartsInLook)
  std::string preset = actor.GetRaceMenuPreset();
  recorded.rewritten = WearOwnPartsInLook(preset, parts);
  if (recorded.rewritten != 0) {
    recorded.preset = actor.SetRaceMenuPreset(std::move(preset));
    if (!recorded.preset) {
      recorded.rewritten = 0;
    }
  }

  // the look: exactly the reported set, in the engine's order
  std::vector<uint32_t> worn = current->headpartIds;
  std::vector<uint32_t> reported = parts;
  std::sort(worn.begin(), worn.end());
  std::sort(reported.begin(), reported.end());
  if (worn != reported) {
    Appearance look = *current;
    look.headpartIds = parts;
    actor.SetAppearance(&look);
    recorded.look = true;
  }
  return recorded;
}

bool PartOne::HoldOwnOverlayParts(uint32_t actorId,
                                  std::vector<uint32_t> parts)
{
  auto& held = pImpl->ownOverlayParts[actorId];
  std::vector<uint32_t> a = held;
  std::vector<uint32_t> b = parts;
  std::sort(a.begin(), a.end());
  std::sort(b.begin(), b.end());
  if (a == b) {
    // a fold sends nothing, so the order the other games were sent stays
    return false;
  }
  held = std::move(parts);
  return true;
}

bool PartOne::EndOwnOverlayParts(uint32_t actorId)
{
  return pImpl->ownOverlayParts.erase(actorId) != 0;
}

const std::vector<uint32_t>* PartOne::OwnOverlayPartsOf(uint32_t actorId) const
{
  const auto it = pImpl->ownOverlayParts.find(actorId);
  return it == pImpl->ownOverlayParts.end() ? nullptr : &it->second;
}

Appearance PartOne::AppearanceForOthers(const MpActor& actor,
                                        const Appearance& look) const
{
  Appearance out = look;
  if (const auto* held = OwnOverlayPartsOf(actor.GetFormId())) {
    out.headpartIds = *held;
  }
  return out;
}

std::string PartOne::RaceMenuPresetForOthers(const MpActor& actor)
{
  std::string preset = actor.GetRaceMenuPreset();
  if (const auto* held = OwnOverlayPartsOf(actor.GetFormId())) {
    WearOwnPartsInLook(preset, *held);
  }
  return RaceMenuPresetForGames(std::move(preset));
}

PartOne::HeadPartRecord PartOne::RecordRaceLook(MpActor& actor, uint32_t race)
{
  HeadPartRecord recorded;
  if (!HasEspm() || race == 0) {
    return recorded;
  }
  auto& browser = GetEspm().GetBrowser();
  auto& cache = worldState.GetEspmCache();
  // the record's answer that the race may not wear the part; no answer
  // keeps it
  const auto barred = [&](uint32_t part) {
    const auto holds = HeadPartRaceListHolds(part, race);
    return holds.has_value() && !*holds;
  };
  // a part's HDPT type (PNAM), WearHeadPartInLook's reading, and the extra
  // parts it brings (HNAM), the look's derivation's (ADR-026)
  const auto typeOf = [&](uint32_t id) -> std::optional<uint32_t> {
    const auto* hdpt = espm::Convert<espm::HDPT>(browser.LookupById(id).rec);
    return hdpt ? std::optional<uint32_t>(hdpt->GetData(cache).type)
                : std::nullopt;
  };
  const auto extrasOf = [&](uint32_t id) {
    std::vector<uint32_t> extras;
    const auto part = browser.LookupById(id);
    if (const auto* hdpt = espm::Convert<espm::HDPT>(part.rec)) {
      for (uint32_t extra : hdpt->GetData(cache).extraParts) {
        extras.push_back(part.ToGlobalId(extra));
      }
    }
    return extras;
  };
  const auto holds = [](const std::vector<uint32_t>& ids, uint32_t id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
  };
  // a look's entry by its form id here, 0 for a plugin the server does not
  // load; and its type for the rules, u32::MAX for none (racemenu::NO_TYPE)
  const auto idOf = [&](const skymp::rules::LookRef& ref) {
    return LookFormIdOf(std::string(ref.plugin), ref.id);
  };
  const auto typeFor = [&](uint32_t id) {
    const auto type = id != 0 ? typeOf(id) : std::nullopt;
    return type.value_or(std::numeric_limits<uint32_t>::max());
  };

  // the stored look first. Its parts the race may not wear go to its stash
  // (racemenu::without_head_parts); then its stashed parts the race may wear
  // come back (racemenu::with_race_parts), the drop first so a part that
  // goes is stashed before a stashed part of its type could take its place
  std::vector<uint32_t> given;
  std::string preset = actor.GetRaceMenuPreset();
  bool presetChanged = false;
  if (!preset.empty()) {
    const auto facts = skymp::rules::racemenu_look_facts(rust::Str(preset));
    if (!facts.ok) {
      // ADR-073 decision 7: the fall-through says why (the review's rules-10)
      recorded.presetLeft = "no look the rules read, its head parts unread";
    } else {
      // one byte a listed part, in the look's order: kept or not; a part in
      // a plugin the server does not load, or whose records give no race
      // list, gives no answer and stays (counted)
      std::vector<uint8_t> keep;
      keep.reserve(facts.parts.size());
      bool anyBarred = false;
      for (const auto& ref : facts.parts) {
        const uint32_t listed = idOf(ref);
        const std::optional<bool> fits = listed != 0
          ? HeadPartRaceListHolds(listed, race)
          : std::optional<bool>();
        if (!fits) {
          ++recorded.unanswered;
        }
        const bool drop = fits.has_value() && !*fits;
        anyBarred = anyBarred || drop;
        keep.push_back(drop ? 0 : 1);
      }
      const auto rewritten = skymp::rules::racemenu_without_head_parts(
        rust::Str(preset),
        rust::Slice<const uint8_t>(keep.data(), keep.size()));
      if (!rewritten.empty()) {
        preset = std::string(rewritten);
        presetChanged = true;
      } else if (anyBarred) {
        // keep covers the look's entries one for one (look_facts reads
        // every one or none) and drops one, so the bridge's empty answer is
        // its rewrite past the wire's preset cap (serde writes 1e9 back as
        // 1000000000.0)
        recorded.presetLeft = "its rewrite past the wire's preset cap, the "
                              "part(s) the race may not wear kept";
      }
    }
    const auto stash = skymp::rules::racemenu_race_stash(rust::Str(preset));
    const auto now = skymp::rules::racemenu_look_facts(rust::Str(preset));
    if (stash.ok && !stash.parts.empty() && now.ok) {
      // one flag and one type a stashed part (no answer fits, the drop's
      // own reading; a part the server does not load stays stashed), one
      // type a current entry
      std::vector<uint32_t> stashed;
      std::vector<uint8_t> fits;
      std::vector<uint32_t> stashType;
      std::vector<uint32_t> entryType;
      for (const auto& ref : stash.parts) {
        const uint32_t id = idOf(ref);
        stashed.push_back(id);
        fits.push_back(id != 0 && !barred(id) ? 1 : 0);
        stashType.push_back(typeFor(id));
      }
      for (const auto& ref : now.parts) {
        entryType.push_back(typeFor(idOf(ref)));
      }
      const auto rewritten = skymp::rules::racemenu_with_race_parts(
        rust::Str(preset),
        rust::Slice<const uint8_t>(fits.data(), fits.size()),
        rust::Slice<const uint32_t>(stashType.data(), stashType.size()),
        rust::Slice<const uint32_t>(entryType.data(), entryType.size()));
      if (!rewritten.empty()) {
        preset = std::string(rewritten);
        presetChanged = true;
        for (size_t i = 0; i < stashed.size(); ++i) {
          if (fits[i] &&
              stashType[i] != std::numeric_limits<uint32_t>::max()) {
            given.push_back(stashed[i]);
          }
        }
      }
    }
    if (presetChanged && actor.SetRaceMenuPreset(std::string(preset))) {
      recorded.preset = true;
    }
  }

  // then the look: its parts the race may not wear go, and an extra a part
  // that goes brings goes with it unless a part that stays lists it too;
  // each part the stash gave back is worn in its type's place
  // (WearHeadPart), its extras with it
  if (const auto current = actor.GetAppearance()) {
    Appearance look = *current;
    auto& parts = look.headpartIds;
    std::vector<uint32_t> going;
    for (uint32_t id : parts) {
      if (barred(id)) {
        going.push_back(id);
      }
    }
    if (!going.empty()) {
      std::vector<uint32_t> brought;
      for (uint32_t id : going) {
        for (uint32_t extra : extrasOf(id)) {
          brought.push_back(extra);
        }
      }
      std::vector<uint32_t> listed;
      for (uint32_t id : parts) {
        if (!holds(going, id) && !holds(brought, id)) {
          for (uint32_t extra : extrasOf(id)) {
            listed.push_back(extra);
          }
        }
      }
      for (uint32_t extra : brought) {
        if (holds(parts, extra) && !holds(listed, extra) &&
            !holds(going, extra)) {
          going.push_back(extra);
        }
      }
    }
    const size_t before = parts.size();
    parts.erase(std::remove_if(parts.begin(), parts.end(),
                               [&](uint32_t id) { return holds(going, id); }),
                parts.end());
    bool changed = parts.size() != before;
    for (uint32_t id : given) {
      if (WearHeadPart(look, id)) {
        changed = true;
      }
      for (uint32_t extra : extrasOf(id)) {
        if (!holds(parts, extra)) {
          parts.push_back(extra);
          changed = true;
        }
      }
    }
    if (changed) {
      actor.SetAppearance(&look);
      recorded.look = true;
    }
  }
  recorded.given = given.size();
  return recorded;
}

std::string PartOne::RaceMenuPresetForGames(std::string stored)
{
  auto stripped = skymp::rules::racemenu_without_race_stash(rust::Str(stored));
  return stripped.empty() ? stored : std::string(stripped);
}

void PartOne::SetRestrictedRacesSettings(
  const std::string& restrictedRacesJson)
{
  const auto j = nlohmann::json::parse(restrictedRacesJson);
  if (!j.is_object()) {
    throw std::runtime_error("restrictedRaces must be an object: "
                             "{\"<shortid>:<plugin>\": [profile ids]}");
  }
  std::map<FormDesc, std::vector<int32_t>> table;
  for (const auto& [key, profiles] : j.items()) {
    // "<shortid>:<plugin>": one to six hex digits (FormDesc::FromString
    // checks nothing, so "zzz:x.esp" would read as id 0), then the plugin's
    // file name, kept in lower case so two spellings of one plugin are one
    // key (the engine compares names without case)
    const auto colon = key.find(':');
    const std::string idPart =
      colon == std::string::npos ? std::string() : key.substr(0, colon);
    std::string file =
      colon == std::string::npos ? std::string() : key.substr(colon + 1);
    const bool hexId = !idPart.empty() && idPart.size() <= 6 &&
      std::all_of(idPart.begin(), idPart.end(),
                  [](unsigned char c) { return std::isxdigit(c) != 0; });
    if (!hexId || file.empty() || !profiles.is_array()) {
      throw std::runtime_error("restrictedRaces: bad entry \"" + key +
                               "\" (want \"<shortid>:<plugin>\": [profile "
                               "ids], the short id one to six hex digits)");
    }
    const auto shortId =
      static_cast<uint32_t>(std::stoul(idPart, nullptr, 16));
    if (shortId == 0) {
      throw std::runtime_error("restrictedRaces: \"" + key +
                               "\" names no form (short id 0)");
    }
    std::transform(file.begin(), file.end(), file.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    auto& list = table[FormDesc(shortId, file)];
    for (const auto& profile : profiles) {
      if (!profile.is_number_integer()) {
        throw std::runtime_error("restrictedRaces: \"" + key +
                                 "\" lists a profile id that is no integer");
      }
      list.push_back(profile.get<int32_t>());
    }
  }
  worldState.restrictedRaces = std::move(table);
  spdlog::info("PartOne::SetRestrictedRacesSettings - {} race(s): {}",
               worldState.restrictedRaces.size(), restrictedRacesJson);
}

namespace {
std::vector<skymp::rules::QuestStageEntry> ToStageEntries(
  const std::vector<QuestStageDone>& stages)
{
  std::vector<skymp::rules::QuestStageEntry> entries;
  entries.reserve(stages.size());
  for (const auto& s : stages) {
    entries.push_back(
      { s.quest.shortFormId, rust::String(s.quest.file), s.stage });
  }
  return entries;
}

skymp::rules::QuestStageEntry ToStageEntry(const QuestStageDone& done)
{
  return { done.quest.shortFormId, rust::String(done.quest.file), done.stage };
}

std::vector<QuestStageDone> ToStages(
  const rust::Vec<skymp::rules::QuestStageEntry>& entries)
{
  std::vector<QuestStageDone> stages;
  stages.reserve(entries.size());
  for (const auto& e : entries) {
    stages.push_back({ FormDesc(e.short_id, std::string(e.file)), e.stage });
  }
  return stages;
}

// Skyrim.esm (the 1.6.1170 master): STAT 0x3b XMarker,
// the journal's base, a marker with no model in the game, placed in WRLD
// 0x3c Tamriel (FormDesc::Tamriel) at the worldspace's far southwest, a
// cell no seat loads
constexpr uint32_t kWorldJournalBaseId = 0x3b;
constexpr float kWorldJournalX = -200000.f;
constexpr float kWorldJournalY = -200000.f;
}

uint8_t PartOne::SharedQuestsMode() const
{
  return pImpl->sharedQuests->shared_quests_mode();
}

uint8_t PartOne::CheckSharedQuest(const FormDesc& quest) const
{
  return pImpl->sharedQuests->shared_quests_check(quest.shortFormId,
                                                  quest.file);
}

std::vector<FormDesc> PartOne::SharedQuestsListed() const
{
  std::vector<FormDesc> listed;
  for (const auto& e : pImpl->sharedQuests->shared_quests_listed()) {
    listed.push_back(FormDesc(e.short_id, std::string(e.file)));
  }
  return listed;
}

std::vector<QuestStageDone> PartOne::SharedQuestsAtLogin()
{
  const auto entries = ToStageEntries(GetQuestStages());
  return ToStages(pImpl->sharedQuests->shared_quests_at_login(
    rust::Slice<const skymp::rules::QuestStageEntry>(entries.data(),
                                                     entries.size())));
}

bool PartOne::QuestStageDoneAlready(const QuestStageDone& done)
{
  const auto entries = ToStageEntries(GetQuestStages());
  return skymp::rules::quest_stage_done(
    rust::Slice<const skymp::rules::QuestStageEntry>(entries.data(),
                                                     entries.size()),
    ToStageEntry(done));
}

std::vector<QuestStageDone> PartOne::MergeQuestStage(
  const QuestStageDone& done)
{
  const auto entries = ToStageEntries(GetQuestStages());
  return ToStages(skymp::rules::quest_stages_merge(
    rust::Slice<const skymp::rules::QuestStageEntry>(entries.data(),
                                                     entries.size()),
    ToStageEntry(done)));
}

bool PartOne::QuestRecordFull()
{
  const auto entries = ToStageEntries(GetQuestStages());
  return skymp::rules::quest_record_full(
    rust::Slice<const skymp::rules::QuestStageEntry>(entries.data(),
                                                     entries.size()));
}

MpObjectReference& PartOne::WorldJournal()
{
  if (!worldState.LookupFormById(kWorldJournalRefId)) {
    // the constructor WorldState::LoadChangeForm uses to recreate a
    // server-made reference from its record (recType REFR, the base's type),
    // so a restart's form is this one; MpObjectReference::Init looks up no
    // record for an id above 0xff000000, and the base's scripts are read
    // lazily at the first Papyrus event (XMarker has none)
    worldState.AddForm(
      std::make_unique<MpObjectReference>(
        LocationalData{ { kWorldJournalX, kWorldJournalY, 0.f },
                        { 0.f, 0.f, 0.f },
                        FormDesc::Tamriel() },
        CreateFormCallbacks(), kWorldJournalBaseId, "STAT"),
      kWorldJournalRefId);
    spdlog::info("PartOne::WorldJournal - made the world's journal {:x} "
                 "(ADR-056)",
                 kWorldJournalRefId);
  }
  return worldState.GetFormAt<MpObjectReference>(kWorldJournalRefId);
}

std::vector<QuestStageDone> PartOne::GetQuestStages()
{
  return WorldJournal().GetQuestStages();
}

bool PartOne::SetQuestStages(std::vector<QuestStageDone> stages)
{
  return WorldJournal().SetQuestStages(std::move(stages));
}

void PartOne::SetWorldGlobalsEnabled(bool on)
{
  pImpl->worldGlobalsEnabled = on;
  spdlog::info("[verb:world-globals] world globals {}", on ? "on" : "off");
}

bool PartOne::WorldGlobalsEnabled() const
{
  return pImpl->worldGlobalsEnabled;
}

void PartOne::WorldStreamerMoved(MpActor& actor)
{
  // off, nobody is ever eligible, so the seats' later events elect nobody
  if (!pImpl->worldGlobalsEnabled) {
    return;
  }
  SendStreamWords(*this, pImpl->worldStreamer->moved(actor.GetFormId()));
}

uint8_t PartOne::JudgeWorldGlobalReport(uint32_t sender, uint32_t epoch) const
{
  return pImpl->worldStreamer->judge(sender, epoch);
}

std::pair<uint32_t, uint32_t> PartOne::WorldStreamer() const
{
  const auto now = pImpl->worldStreamer->streamer_now();
  return { now.streamer, now.epoch };
}

std::vector<PlayerGlobal> PartOne::GetWorldGlobals()
{
  // a read makes no journal (GetAliasFills says why)
  if (!worldState.LookupFormById(kWorldJournalRefId)) {
    return {};
  }
  return WorldJournal().GetWorldGlobals();
}

bool PartOne::SetWorldGlobals(std::vector<PlayerGlobal> globals)
{
  return WorldJournal().SetWorldGlobals(std::move(globals));
}

std::vector<MpChangeFormREFR::WorldFormWrite> PartOne::GetWorldForms()
{
  // a read makes no journal (GetAliasFills says why)
  if (!worldState.LookupFormById(kWorldJournalRefId)) {
    return {};
  }
  return WorldJournal().GetWorldForms();
}

bool PartOne::SetWorldForms(
  std::vector<MpChangeFormREFR::WorldFormWrite> writes)
{
  // an empty write to a world with no journal makes none
  if (writes.empty() && !worldState.LookupFormById(kWorldJournalRefId)) {
    return false;
  }
  return WorldJournal().SetWorldForms(std::move(writes));
}

std::vector<MpChangeFormREFR::CellLeftHour> PartOne::GetCellLeftHours()
{
  // a read makes no journal (GetAliasFills says why)
  if (!worldState.LookupFormById(kWorldJournalRefId)) {
    return {};
  }
  return WorldJournal().GetCellLeftHours();
}

namespace {
// the most cells an hour is kept for: every cell of the game's worldspaces
// and interiors a server's players have left is far below it, and past it a
// new cell's hour is not kept, said by its name
constexpr size_t kCellLeftHoursMax = 32768;
}

void PartOne::NoteCellLeft(uint32_t cell)
{
  FormDesc desc;
  try {
    desc = FormDesc::FromFormId(cell, worldState.espmFiles);
  } catch (const std::exception&) {
    // a cell of no plugin in the load order: nothing to name it by
    return;
  }
  // the world state's clock, the one every game-time stamp reads
  const float daysPassed =
    worldState.gameTime ? worldState.gameTime().daysPassed : 0.f;
  const uint32_t hour = skymp::rules::calendar_hour(daysPassed);
  auto hours = GetCellLeftHours();
  const auto kept =
    std::find_if(hours.begin(), hours.end(),
                 [&](const auto& entry) { return entry.cell == desc; });
  if (kept != hours.end()) {
    kept->hour = hour;
  } else if (hours.size() >= kCellLeftHoursMax) {
    spdlog::warn("[verb:cell-reset] E_CELLRESET_FULL: {} cells' left hours "
                 "kept, the most; cell {:x}'s is not",
                 hours.size(), cell);
    return;
  } else {
    hours.push_back({ desc, hour });
  }
  WorldJournal().SetCellLeftHours(std::move(hours));
  spdlog::info("[verb:cell-reset] cell {:x} left by its last host at hour "
               "{}: kept for its next host's engine",
               cell, hour);
}

std::optional<uint32_t> PartOne::TakeCellLeftHour(uint32_t cell)
{
  auto hours = GetCellLeftHours();
  if (hours.empty()) {
    return std::nullopt;
  }
  FormDesc desc;
  try {
    desc = FormDesc::FromFormId(cell, worldState.espmFiles);
  } catch (const std::exception&) {
    return std::nullopt;
  }
  const auto kept =
    std::find_if(hours.begin(), hours.end(),
                 [&](const auto& entry) { return entry.cell == desc; });
  if (kept == hours.end()) {
    return std::nullopt;
  }
  const uint32_t hour = kept->hour;
  hours.erase(kept);
  WorldJournal().SetCellLeftHours(std::move(hours));
  spdlog::info("[verb:cell-reset] cell {:x}'s left hour {} goes with its "
               "grant: its reset is its new host's engine's to judge",
               cell, hour);
  return hour;
}

std::vector<MpChangeFormREFR::QuestRun> PartOne::GetQuestRuns()
{
  if (!worldState.LookupFormById(kWorldJournalRefId)) {
    return {};
  }
  return WorldJournal().GetQuestRuns();
}

bool PartOne::SetQuestRuns(std::vector<MpChangeFormREFR::QuestRun> runs)
{
  if (runs.empty() && !worldState.LookupFormById(kWorldJournalRefId)) {
    return false; // nothing to write, and no journal made for it
  }
  return WorldJournal().SetQuestRuns(std::move(runs));
}

std::vector<MpChangeFormREFR::ScriptVariable> PartOne::GetScriptVariables()
{
  if (!worldState.LookupFormById(kWorldJournalRefId)) {
    return {};
  }
  return WorldJournal().GetScriptVariables();
}

bool PartOne::SetScriptVariables(
  std::vector<MpChangeFormREFR::ScriptVariable> variables)
{
  if (variables.empty() && !worldState.LookupFormById(kWorldJournalRefId)) {
    return false; // nothing to write, and no journal made for it
  }
  return WorldJournal().SetScriptVariables(std::move(variables));
}

std::vector<MpChangeFormREFR::AliasFill> PartOne::GetAliasFills()
{
  // a read makes no journal: the login's serve reads the fills on every
  // server, and a journal made there would take the idx of the actor the
  // next login creates (PartOne_MovementTest's idx 1, pipeline 5600); the
  // first write makes it
  if (!worldState.LookupFormById(kWorldJournalRefId)) {
    return {};
  }
  return WorldJournal().GetAliasFills();
}

bool PartOne::SetAliasFills(std::vector<MpChangeFormREFR::AliasFill> fills)
{
  return WorldJournal().SetAliasFills(std::move(fills));
}

std::vector<MapMarker> PartOne::GetWorldMapMarkers()
{
  // a read makes no journal (GetAliasFills says why): every login reads it
  if (!worldState.LookupFormById(kWorldJournalRefId)) {
    return {};
  }
  return WorldJournal().GetMapMarkers();
}

bool PartOne::SetWorldMapMarkers(std::vector<MapMarker> markers)
{
  if (markers.empty() && !worldState.LookupFormById(kWorldJournalRefId)) {
    return false; // nothing to write, and no journal made for it
  }
  return WorldJournal().SetMapMarkers(std::move(markers));
}

bool PartOne::RecordWorldMapMarker(const FormDesc& refr, bool canTravel)
{
  return WorldJournal().RecordMapMarker(refr, canTravel);
}

namespace {
// ADR-068 rung 4 (amendment B, read 8): one created alias's item as
// the game files give it, the forms in the load order; containerKind is the
// rules' (0 unresolved, 1 a forced reference, 2 a unique actor's base)
struct AliasCreation
{
  uint32_t quest = 0;
  uint32_t alias = 0;
  uint32_t base = 0;
  uint32_t target = 0;
  uint8_t containerKind = 0;
  uint32_t container = 0;
  bool startGameEnabled = false;
  std::string why;
};

// every quest's created aliases, read once per set of game files: a scan of
// the QUST records (their aliases, libespm QUST::GetQuestAliases; a quest's
// DNAM read only where an alias creates), the creation and its container
// the rule's (wire-rules alias_fills::creations). The index is the files',
// so the process keeps one per loader, which the tests' many PartOnes share
struct AliasCreationIndex
{
  std::unordered_multimap<uint32_t, AliasCreation> byForcedRef;
  std::unordered_multimap<uint32_t, AliasCreation> byUniqueActor;
  std::unordered_map<uint32_t, std::vector<AliasCreation>> byQuest;
};

const AliasCreationIndex& AliasCreationsOf(WorldState& worldState)
{
  static std::map<const espm::Loader*, std::unique_ptr<AliasCreationIndex>>
    g_indices;
  auto& slot = g_indices[&worldState.GetEspm()];
  if (slot) {
    return *slot;
  }
  slot = std::make_unique<AliasCreationIndex>();
  auto& index = *slot;
  auto& cache = worldState.GetEspmCache();
  size_t resolved = 0;
  size_t unresolved = 0;
  for (const auto& lookup :
       worldState.GetEspm().GetBrowser().GetDistinctRecordsByType("QUST")) {
    const auto* qust = espm::Convert<espm::QUST>(lookup.rec);
    if (!qust) {
      continue;
    }
    std::vector<skymp::rules::QuestAliasRow> rows;
    bool creates = false;
    for (const auto& alias : qust->GetQuestAliases(cache)) {
      if (alias.locationAlias) {
        continue;
      }
      skymp::rules::QuestAliasRow row{};
      row.id = alias.aliasID;
      row.created = alias.aliasCreatedObject
        ? lookup.ToGlobalId(alias.aliasCreatedObject)
        : 0;
      row.create_at = alias.createAt;
      row.forced = alias.aliasForcedReference
        ? lookup.ToGlobalId(alias.aliasForcedReference)
        : 0;
      row.unique_actor =
        alias.aliasUniqueActor ? lookup.ToGlobalId(alias.aliasUniqueActor) : 0;
      creates = creates || row.created != 0;
      rows.push_back(row);
    }
    if (!creates) {
      continue;
    }
    const auto made = skymp::rules::alias_creations(
      rust::Slice<const skymp::rules::QuestAliasRow>(rows.data(),
                                                     rows.size()));
    const uint32_t questId = lookup.ToGlobalId(lookup.rec->GetId());
    const auto data = qust->GetData(cache);
    const bool startGameEnabled = data.questData &&
      (data.questData->mainFlags & espm::QUST::QuestData::StartGameEnabled);
    for (const auto& row : made) {
      AliasCreation creation;
      creation.quest = questId;
      creation.alias = row.alias;
      creation.base = row.base;
      creation.target = row.target;
      creation.containerKind = row.container_kind;
      creation.container = row.container;
      creation.startGameEnabled = startGameEnabled;
      creation.why = std::string(row.why);
      if (creation.containerKind == 1) {
        index.byForcedRef.emplace(creation.container, creation);
        ++resolved;
      } else if (creation.containerKind == 2) {
        index.byUniqueActor.emplace(creation.container, creation);
        ++resolved;
      } else {
        ++unresolved;
      }
      index.byQuest[questId].push_back(std::move(creation));
    }
  }
  spdlog::info("[verb:quest-stage] the quests' created aliases: {} resolved "
               "to a container, {} unresolved (E_ALIASFILL_UNRESOLVED, each "
               "logged once when its quest fills)",
               resolved, unresolved);
  return index;
}

// the journal's marks as the rule reads them: an entry whose created item
// names a quest the running order resolves
std::vector<skymp::rules::AliasMarkRow> CreatedMarks(
  const std::vector<MpChangeFormREFR::AliasFill>& fills,
  const EspmFileList& files)
{
  std::vector<skymp::rules::AliasMarkRow> marks;
  for (const auto& fill : fills) {
    if (!fill.created) {
      continue;
    }
    try {
      marks.push_back({ fill.quest.ToFormId(files), fill.alias, fill.added });
    } catch (const std::exception&) {
      // a plugin the order lacks: its mark names no quest of this world
    }
  }
  return marks;
}
}

namespace {
bool AddCreatedItem(PartOne& partOne, MpObjectReference& container,
                    const AliasCreation& creation)
{
  auto fills = partOne.GetAliasFills();
  const auto marks = CreatedMarks(fills, partOne.worldState.espmFiles);
  if (!skymp::rules::alias_created_due(
        rust::Slice<const skymp::rules::AliasMarkRow>(marks.data(),
                                                      marks.size()),
        creation.quest, creation.alias)) {
    return false;
  }
  const auto& files = partOne.worldState.espmFiles;
  FormDesc quest;
  FormDesc created;
  FormDesc where;
  try {
    quest = FormDesc::FromFormId(creation.quest, files);
    created = FormDesc::FromFormId(creation.base, files);
    where = FormDesc::FromFormId(container.GetFormId(), files);
  } catch (const std::exception& e) {
    spdlog::warn("[verb:quest-stage] alias {:x}/{} creates {:x} in {:x}: {}; "
                 "not added",
                 creation.quest, creation.alias, creation.base,
                 container.GetFormId(), e.what());
    return false;
  }
  container.AddItem(creation.base, 1);
  auto entry = std::find_if(fills.begin(), fills.end(), [&](const auto& fill) {
    return fill.quest == quest && fill.alias == creation.alias;
  });
  if (entry == fills.end()) {
    MpChangeFormREFR::AliasFill mark;
    mark.quest = quest;
    mark.alias = creation.alias;
    fills.push_back(std::move(mark));
    entry = std::prev(fills.end());
  }
  entry->created = created;
  entry->container = where;
  entry->added = true;
  partOne.SetAliasFills(std::move(fills));
  spdlog::info("[verb:quest-stage] alias {:x}/{} creates {:x} in {:x}: "
               "added once",
               creation.quest, creation.alias, creation.base,
               container.GetFormId());
  return true;
}
}

size_t PartOne::AddCreatedItems(MpObjectReference& container)
{
  if (!HasEspm() || container.GetFormId() >= 0xff000000) {
    return 0;
  }
  const auto& index = AliasCreationsOf(worldState);
  std::vector<const AliasCreation*> found;
  const auto collect =
    [&](const std::unordered_multimap<uint32_t, AliasCreation>& map,
        uint32_t key) {
      const auto [begin, end] = map.equal_range(key);
      for (auto it = begin; it != end; ++it) {
        found.push_back(&it->second);
      }
    };
  collect(index.byForcedRef, container.GetFormId());
  if (container.AsActor()) {
    const size_t before = found.size();
    collect(index.byUniqueActor, container.GetBaseId());
    if (found.size() != before) {
      pImpl->uniqueActorRefs[container.GetBaseId()] = container.GetFormId();
    }
  }
  if (found.empty()) {
    return 0;
  }
  // a start-game-enabled quest fills from the game's start; any other once
  // the world records a stage of it (its start, as near as the record knows)
  const auto stages = GetQuestStages();
  size_t added = 0;
  for (const AliasCreation* creation : found) {
    if (!creation->startGameEnabled) {
      const bool started =
        std::any_of(stages.begin(), stages.end(), [&](const auto& stage) {
          try {
            return stage.quest.ToFormId(worldState.espmFiles) ==
              creation->quest;
          } catch (const std::exception&) {
            return false;
          }
        });
      if (!started) {
        continue;
      }
    }
    if (AddCreatedItem(*this, container, *creation)) {
      ++added;
    }
  }
  return added;
}

size_t PartOne::AddCreatedItemsOfQuest(uint32_t questId)
{
  if (!HasEspm()) {
    return 0;
  }
  const auto& index = AliasCreationsOf(worldState);
  const auto it = index.byQuest.find(questId);
  if (it == index.byQuest.end()) {
    return 0;
  }
  size_t added = 0;
  for (const auto& creation : it->second) {
    if (creation.containerKind == 0) {
      if (pImpl->unresolvedCreationsLogged
            .insert({ creation.quest, creation.alias })
            .second) {
        spdlog::info("[verb:quest-stage] E_ALIASFILL_UNRESOLVED: alias "
                     "{:x}/{} creates {:x} in alias {}: {}; the item stays "
                     "each seat's own",
                     creation.quest, creation.alias, creation.base,
                     creation.target, creation.why);
      }
      continue;
    }
    // the container already attached; one attached later takes its item at
    // its own attach (AddCreatedItems), the quest now recorded
    uint32_t containerId = creation.container;
    if (creation.containerKind == 2) {
      const auto ref = pImpl->uniqueActorRefs.find(creation.container);
      if (ref == pImpl->uniqueActorRefs.end()) {
        continue;
      }
      containerId = ref->second;
    }
    const auto& form = worldState.LookupFormByIdNoLoad(containerId);
    MpObjectReference* container = form ? form->AsObjectReference() : nullptr;
    if (container && AddCreatedItem(*this, *container, creation)) {
      ++added;
    }
  }
  return added;
}

namespace {
// the eighteen skills' AVIF records, one per ActorValue 6 to 23 (Skyrim.esm as
// read, AVOneHanded 0x44c through AVEnchanting
// 0x45d, in the engine's order)
constexpr uint32_t kFirstSkillAvif = 0x44c;
constexpr uint8_t kFirstSkillAv = 6;
constexpr uint8_t kSkillCount = 18;
}

void PartOne::LoadSkillTable()
{
  if (!HasEspm()) {
    return;
  }
  int fromFiles = 0;
  for (uint8_t i = 0; i < kSkillCount; ++i) {
    const uint32_t formId = kFirstSkillAvif + i;
    const uint8_t skillAv = static_cast<uint8_t>(kFirstSkillAv + i);
    const auto lookup = GetEspm().GetBrowser().LookupById(formId);
    if (!lookup.rec || lookup.rec->GetType() != "AVIF") {
      spdlog::warn("[verb:leveling] skill {}: no AVIF at {:x}; UESP's "
                   "constants stand",
                   skillAv, formId);
      continue;
    }
    const auto data = espm::GetData<espm::AVIF>(formId, &worldState);
    if (!data.hasSkill) {
      spdlog::warn("[verb:leveling] skill {}: AVIF {:x} ({}) carries no AVSK; "
                   "UESP's constants stand",
                   skillAv, formId, data.editorId);
      continue;
    }
    if (pImpl->leveling->set_skill(
          skillAv, data.skill.useMult, data.skill.useOffset,
          data.skill.improveMult, data.skill.improveOffset)) {
      ++fromFiles;
    }
  }
  spdlog::info("[verb:leveling] skill table: {} of {} skills from the game "
               "files",
               fromFiles, kSkillCount);
}

void PartOne::SetLevelingEnabled(bool on)
{
  pImpl->levelingEnabled = on;
  spdlog::info("[verb:leveling] leveling {}", on ? "on" : "off");
}

void PartOne::SetPropsPersist(bool on)
{
  worldState.propsPersist = on;
  spdlog::info("[verb:prop-physics] dropped items {}",
               on ? "persist as props" : "follow upstream's clutter policies");
}

bool PartOne::PropsPersist() const
{
  return worldState.propsPersist;
}

bool PartOne::LevelingEnabled() const
{
  return pImpl->levelingEnabled;
}

float PartOne::SkillUseXp(uint8_t skillAv, float base) const
{
  return pImpl->leveling->use_xp(skillAv, base);
}

float PartOne::SkillLevelCost(uint8_t skillAv, uint8_t level) const
{
  return pImpl->leveling->level_cost(skillAv, level);
}

namespace {
// the record's standing in the rule's shape: the skills it lists (by their
// ActorValue; one not listed stands at the floor) and the character
std::pair<std::vector<skymp::rules::LevelingSkill>,
          skymp::rules::LevelingCharacter>
LevelingStanding(const ActorValueRecord& record)
{
  std::vector<skymp::rules::LevelingSkill> skills;
  for (const auto& s : record.skills) {
    skymp::rules::LevelingSkill standing{};
    standing.skill_av = static_cast<uint8_t>(s.skill + kFirstSkillAv);
    standing.level = static_cast<uint8_t>(std::clamp(s.level, 0.f, 255.f));
    standing.xp = s.xp;
    skills.push_back(standing);
  }
  skymp::rules::LevelingCharacter character{};
  character.level = record.level;
  character.xp = record.xp;
  return { std::move(skills), character };
}

const char* LevelingRefusal(uint8_t why)
{
  static const char* const kWhy[] = { "accepted", "E_SKILL_NONE",
                                      "E_SKILL_NAN", "E_SKILL_RANGE" };
  return why < 4 ? kWhy[why] : "E_SKILL_UNKNOWN";
}

// when WriteLevelingOutcome sends the record to the player's game
enum class LevelingSend
{
  // a skill use's: when a level moved
  kOnLevel,
  // a skill book's read: always, the seat's own increment replaced by this
  // number
  kAlways,
  // a world skill book's read at its open: never here, the caller sends it
  // at the open's end, after the seat's engine raised the skill itself
  // (S2)
  kCaller
};

// the judged standing into the record: the skill's progress entry (by the
// engine's skill index) and its base (the level the game shows), the
// character; then the record to the actor and the events to the log. The
// record goes to the game as `send` says; the perk state when a level moved
void WriteLevelingOutcome(MpActor& actor, ActorValueRecord& record,
                          uint8_t skillAv,
                          const skymp::rules::LevelingOutcome& outcome,
                          const skymp::rules::LevelingTable& leveling,
                          bool perksEnabled, LevelingSend send)
{
  const uint8_t skillIndex = static_cast<uint8_t>(skillAv - kFirstSkillAv);
  for (const auto& s : outcome.skills) {
    if (s.skill_av != skillAv) {
      continue;
    }
    const float threshold = leveling.level_cost(s.skill_av, s.level);
    auto it = std::find_if(
      record.skills.begin(), record.skills.end(),
      [&](const ActorValueRecord::Skill& r) { return r.skill == skillIndex; });
    if (it == record.skills.end()) {
      record.skills.push_back(ActorValueRecord::Skill{
        skillIndex, static_cast<float>(s.level), s.xp, threshold });
    } else {
      it->level = static_cast<float>(s.level);
      it->xp = s.xp;
      it->threshold = threshold;
    }
    auto base = std::find_if(
      record.bases.begin(), record.bases.end(),
      [&](const std::pair<uint8_t, float>& b) { return b.first == skillAv; });
    if (base == record.bases.end()) {
      record.bases.emplace_back(skillAv, static_cast<float>(s.level));
    } else {
      base->second = static_cast<float>(s.level);
    }
  }
  record.level = outcome.character.level;
  record.xp = outcome.character.xp;
  record.threshold =
    skymp::rules::leveling_character_threshold(outcome.character.level);
  actor.SetActorValueRecord(record);
  for (const auto& e : outcome.events) {
    if (e.kind == 0) {
      spdlog::info("[verb:leveling] {:x} skill {} reaches level {}",
                   actor.GetFormId(), e.skill_av, e.level);
    } else {
      spdlog::info("[verb:leveling] {:x} reaches character level {}",
                   actor.GetFormId(), e.level);
    }
  }
  const bool leveled = !outcome.events.empty();
  if (send == LevelingSend::kAlways ||
      (send == LevelingSend::kOnLevel && leveled)) {
    // the game shows the new level and the bar from the record (R0)
    actor.SendActorValueRecord();
  }
  // a level moves the perk points
  if (perksEnabled && leveled) {
    actor.SendPerkState();
  }
}
}

bool PartOne::ApplySkillUse(MpActor& actor, uint8_t skillAv, float amount)
{
  auto record = actor.GetActorValueRecord();
  if (!record) {
    spdlog::info("[verb:leveling] E_SKILL_NO_RECORD: {:x} uses skill {} "
                 "before its first actor values report; dropped",
                 actor.GetFormId(), skillAv);
    return false;
  }
  const auto [skills, character] = LevelingStanding(*record);
  const rust::Slice<const skymp::rules::LevelingSkill> slice(skills.data(),
                                                             skills.size());
  const auto outcome =
    pImpl->leveling->apply_use(slice, character, skillAv, amount);
  if (!outcome.accepted) {
    spdlog::warn("[verb:leveling] {}: {:x} uses skill {} with {}; dropped",
                 LevelingRefusal(outcome.why), actor.GetFormId(), skillAv,
                 amount);
    return false;
  }
  WriteLevelingOutcome(actor, *record, skillAv, outcome, *pImpl->leveling,
                       pImpl->perksEnabled, LevelingSend::kOnLevel);
  return true;
}

bool PartOne::ApplySkillBook(MpActor& actor, uint8_t skillAv, bool sendRecord)
{
  if (!pImpl->levelingEnabled) {
    spdlog::debug("[verb:leveling] {:x} reads a skill book for skill {} with "
                  "leveling off; dropped",
                  actor.GetFormId(), skillAv);
    return false;
  }
  auto record = actor.GetActorValueRecord();
  if (!record) {
    spdlog::info("[verb:leveling] E_SKILL_NO_RECORD: {:x} reads a skill book "
                 "for skill {} before its first actor values report; dropped",
                 actor.GetFormId(), skillAv);
    return false;
  }
  const auto [skills, character] = LevelingStanding(*record);
  const rust::Slice<const skymp::rules::LevelingSkill> slice(skills.data(),
                                                             skills.size());
  const auto outcome = pImpl->leveling->apply_book(slice, character, skillAv);
  if (!outcome.accepted) {
    spdlog::warn("[verb:leveling] {}: {:x} reads a skill book for skill {}; "
                 "dropped",
                 LevelingRefusal(outcome.why), actor.GetFormId(), skillAv);
    return false;
  }
  if (outcome.events.empty()) {
    spdlog::info("[verb:leveling] {:x} reads a skill book for skill {} at the "
                 "cap: the book is spent, nothing moves",
                 actor.GetFormId(), skillAv);
  }
  WriteLevelingOutcome(
    actor, *record, skillAv, outcome, *pImpl->leveling, pImpl->perksEnabled,
    sendRecord ? LevelingSend::kAlways : LevelingSend::kCaller);
  return true;
}

void PartOne::SetSpellPlacedObjectsSettings(
  const std::string& spellPlacedObjectsJson)
{
  pImpl->placements = skymp::rules::new_placements(spellPlacedObjectsJson);
  spdlog::info("PartOne::SetSpellPlacedObjectsSettings - {}",
               spellPlacedObjectsJson);
}

namespace {
// the reasons as the rule numbers them (wire-rules placements RemovalWhy
// and Refusal)
const char* PlacementRemovalWhy(uint8_t why)
{
  return why == 0 ? "its linger ran out" : "it stood for its maxS";
}

const char* PlacementRefusalWhy(uint8_t why)
{
  switch (why) {
    case 0:
      return "the caster holds its perCaster sets";
    case 1:
      return "the world holds its 64 sets";
    default:
      return "the caster's game reported no base within the window";
  }
}

// the report verdicts as the rule numbers them (wire-rules placements
// ReportRefusal through the bridge's PlacementReportVerdict)
const char* PlacementReportCode(uint8_t why)
{
  switch (why) {
    case 1:
      return "E_PLACED_SET";
    case 2:
      return "E_PLACED_LATE";
    case 3:
      return "E_PLACED_BASE";
    case 4:
      return "E_PLACED_REPEAT";
    case 5:
      return "E_PLACED_NAN";
    case 6:
      return "E_PLACED_RANGE";
    default:
      return "E_PLACED_UNKNOWN";
  }
}
}

uint32_t PartOne::PlaceSpellObject(const skymp::rules::PlacementRow& row)
{
  const auto caster = std::dynamic_pointer_cast<MpObjectReference>(
    worldState.LookupFormByIdNoLoad(row.caster));
  if (!caster) {
    spdlog::warn("[verb:spell-placed] {:x} is gone; set {} places nothing",
                 row.caster, row.set);
    return 0;
  }
  const FormDesc baseDesc(row.short_id, std::string(row.file));
  uint32_t baseId = 0;
  try {
    baseId = baseDesc.ToFormId(worldState.espmFiles);
  } catch (std::exception& e) {
    spdlog::warn("[verb:spell-placed] base {} of set {}: {}; not placed",
                 baseDesc.ToString(), row.set, e.what());
    return 0;
  }
  // the table's word for the base's type, checked against the record when
  // the files are loaded: the validator refuses any other pair on the wire
  const std::string recordType(row.record_type);
  if (HasEspm()) {
    const auto rec = GetEspm().GetBrowser().LookupById(baseId).rec;
    if (!rec || rec->GetType().ToString() != recordType) {
      spdlog::warn("[verb:spell-placed] base {} of set {} is no {}; not "
                   "placed",
                   baseDesc.ToString(), row.set, recordType);
      return 0;
    }
  }
  // the constructor PlaceAtMe's body uses for a script's placement
  // (PapyrusObjectReference.cpp), the id the world hands out, the caster's
  // cell or world; the caster's id goes into every CreateActor the form
  // sends (onSubscribe reads placedCasterByForm), the spell into its record
  // for the sweep at load
  const uint32_t formId = worldState.GenerateFormId();
  worldState.AddForm(std::make_unique<MpObjectReference>(
                       LocationalData{ { row.x, row.y, row.z },
                                       { 0.f, 0.f, row.yaw },
                                       caster->GetCellOrWorld() },
                       CreateFormCallbacks(), baseId, recordType),
                     formId);
  auto& refr = worldState.GetFormAt<MpObjectReference>(formId);
  refr.SetPlacedBySpell(
    FormDesc(row.spell_short_id, std::string(row.spell_file)));
  pImpl->placedCasterByForm[formId] = row.caster;
  refr.ForceSubscriptionsUpdate();
  return formId;
}

void PartOne::RemoveSpellPlacedSet(uint64_t set, const char* why)
{
  const auto it = pImpl->placedSets.find(set);
  if (it == pImpl->placedSets.end()) {
    return;
  }
  size_t deleted = 0;
  for (const uint32_t formId : it->second) {
    pImpl->placedCasterByForm.erase(formId);
    const auto refr = std::dynamic_pointer_cast<MpObjectReference>(
      worldState.LookupFormByIdNoLoad(formId));
    if (refr && !refr->IsDeleted()) {
      // the existing destroy path: the record marked deleted, the form off
      // the grid, every subscriber's DestroyActor (onUnsubscribe); then the
      // reverse edges too, so no actor's listener set keeps naming a fallen
      // form (MpObjectReference.h's pairing; the T0 use-after-free of
      // such a form when it was destroyed later)
      refr->Delete();
      refr->UnsubscribeFromAll();
      ++deleted;
    }
  }
  spdlog::info("[verb:spell-placed] set {} removed: {} of {} forms deleted, "
               "{}",
               set, deleted, it->second.size(), why);
  pImpl->placedSets.erase(it);
}

bool PartOne::OpenScriptSet(MpActor& reporter, uint32_t selfId,
                            uint32_t worldOrCell, const NiPoint3& anchor,
                            uint32_t baseId)
{
  FormDesc baseDesc;
  try {
    baseDesc = FormDesc::FromFormId(baseId, worldState.espmFiles);
  } catch (const std::exception& e) {
    spdlog::info("[verb:spell-placed] E_PLACED_BASE: {:x}'s script placed "
                 "{:x} at {:x}: {}; nothing placed",
                 reporter.GetFormId(), baseId, selfId, e.what());
    return false;
  }
  std::string baseType;
  if (HasEspm()) {
    if (const auto* rec = GetEspm().GetBrowser().LookupById(baseId).rec) {
      baseType = rec->GetType().ToString();
    }
  }
  const auto opened = pImpl->placements->open_script_set(
    reporter.GetFormId(), selfId, anchor.x, anchor.y, anchor.z,
    baseDesc.shortFormId, baseDesc.file, baseType, SteadyNowMs());
  if (opened.refusal != 0) {
    const char* code = opened.refusal == 1 ? "E_PLACED_KIND"
      : opened.refusal == 2                ? "E_PLACED_FULL"
                                           : "E_PLACED_NAN";
    spdlog::info("[verb:spell-placed] {}: {:x}'s script placed {} ({}) at "
                 "{:x}; nothing placed",
                 code, reporter.GetFormId(), baseDesc.ToString(), baseType,
                 selfId);
    return false;
  }
  pImpl->scriptSetWorldOrCell[opened.set] = worldOrCell;
  for (const auto& row : pImpl->placements->take_script_requests()) {
    PlacedRequestMessage ask;
    ask.set = row.set;
    ask.windowMs =
      static_cast<uint32_t>(std::min<uint64_t>(row.window_ms, 10'000));
    const FormDesc base(row.short_id, std::string(row.file));
    try {
      ask.bases.push_back(base.ToFormId(worldState.espmFiles));
    } catch (const std::exception&) {
      continue;
    }
    const auto userId = serverState.UserByActor(&reporter);
    if (userId == Networking::InvalidUserId) {
      continue;
    }
    GetSendTarget().Send(userId, ask, true);
    spdlog::info("[verb:spell-placed] {:x}'s script placed {} ({}) at {:x}: "
                 "set {} requested within {} ms",
                 row.caster, base.ToString(), std::string(row.record_type),
                 row.self_id, row.set, ask.windowMs);
  }
  return true;
}

namespace {
// ADR-068 rung 4 (the script set): the server's copy of a script's
// placement at its reporter's pose, through PlaceAt (an NPC fated before its
// create word), marked with its placer and its record before its first
// subscription so its create word names the reporter
uint32_t PlaceScriptObject(PartOne& partOne,
                           const skymp::rules::ScriptPlacementRow& row,
                           uint32_t worldOrCell,
                           std::unordered_map<uint32_t, uint32_t>& placers)
{
  auto& worldState = partOne.worldState;
  const auto& reporterForm = worldState.LookupFormByIdNoLoad(row.caster);
  MpActor* reporter = reporterForm ? reporterForm->AsActor() : nullptr;
  if (!reporter || !partOne.HasEspm() || worldOrCell == 0) {
    return 0;
  }
  const FormDesc baseDesc(row.short_id, std::string(row.file));
  uint32_t baseId = 0;
  FormDesc where;
  FormDesc self;
  try {
    baseId = baseDesc.ToFormId(worldState.espmFiles);
    where = FormDesc::FromFormId(worldOrCell, worldState.espmFiles);
    self = FormDesc::FromFormId(row.self_id, worldState.espmFiles);
  } catch (const std::exception&) {
    return 0;
  }
  const auto lookup = partOne.GetEspm().GetBrowser().LookupById(baseId);
  if (!lookup.rec) {
    return 0;
  }
  auto& refr = PapyrusObjectReference::PlaceAt(
    *reporter, lookup,
    LocationalData{ { row.x, row.y, row.z }, { 0.f, 0.f, row.yaw }, where },
    false);
  placers[refr.GetFormId()] = row.caster;
  refr.SetPlacedByScript(self, baseDesc);
  refr.ForceSubscriptionsUpdate();
  return refr.GetFormId();
}
}

void PartOne::SendPlacementRequests()
{
  const auto rows = pImpl->placements->take_requests();
  for (size_t i = 0; i < rows.size();) {
    const skymp::rules::PlacementRequestRow& first = rows[i];
    const uint64_t set = first.set;
    PlacedRequestMessage ask;
    ask.set = set;
    ask.windowMs =
      static_cast<uint32_t>(std::min<uint64_t>(first.window_ms, 10'000));
    std::string names;
    for (; i < rows.size() && rows[i].set == set; ++i) {
      const FormDesc baseDesc(rows[i].short_id, std::string(rows[i].file));
      try {
        ask.bases.push_back(baseDesc.ToFormId(worldState.espmFiles));
        names += fmt::format(" {} ({})", baseDesc.ToString(),
                             std::string(rows[i].record_type));
      } catch (std::exception& e) {
        spdlog::warn("[verb:spell-placed] base {} of set {}: {}; not asked",
                     baseDesc.ToString(), set, e.what());
      }
    }
    const auto spell =
      FormDesc(first.spell_short_id, std::string(first.spell_file)).ToString();
    const auto caster = std::dynamic_pointer_cast<MpActor>(
      worldState.LookupFormByIdNoLoad(first.caster));
    const auto userId = caster ? serverState.UserByActor(caster.get())
                               : Networking::InvalidUserId;
    if (ask.bases.empty() || userId == Networking::InvalidUserId) {
      spdlog::warn("[verb:spell-placed] {:x} cast {}: set {} asks nothing "
                   "({} base(s), user {})",
                   first.caster, spell, set, ask.bases.size(),
                   static_cast<int64_t>(userId));
      continue;
    }
    GetSendTarget().Send(userId, ask, true);
    spdlog::info("[verb:spell-placed] {:x} cast {}: set {} requested, {} "
                 "base(s){} within {} ms",
                 first.caster, spell, set, ask.bases.size(), names,
                 ask.windowMs);
  }
}

bool PartOne::ReportPlacedObject(MpActor& caster, uint64_t set,
                                 uint32_t baseId, const NiPoint3& pos,
                                 float yaw)
{
  FormDesc baseDesc;
  try {
    baseDesc = FormDesc::FromFormId(baseId, worldState.espmFiles);
  } catch (std::exception& e) {
    spdlog::warn("[verb:spell-placed] E_PLACED_BASE: {:x} reports set {} "
                 "base {:x}: {}",
                 caster.GetFormId(), set, baseId, e.what());
    return false;
  }
  skymp::rules::PlacementReport report{};
  report.caster = caster.GetFormId();
  report.set = set;
  report.short_id = baseDesc.shortFormId;
  report.file = baseDesc.file;
  report.x = pos.x;
  report.y = pos.y;
  report.z = pos.z;
  report.yaw = yaw;
  const uint64_t nowMs = SteadyNowMs();
  const auto verdict = pImpl->placements->report_placed(report, nowMs);
  if (!verdict.accepted) {
    spdlog::warn("[verb:spell-placed] {}: {:x} reports set {} base {} at "
                 "({:.0f}, {:.0f}, {:.0f}) yaw {:.0f}; {:.0f} on the ground "
                 "and {:.0f} up from the cast",
                 PlacementReportCode(verdict.why), caster.GetFormId(), set,
                 baseDesc.ToString(), pos.x, pos.y, pos.z, yaw,
                 verdict.distance, verdict.dz);
    return false;
  }
  spdlog::info("[verb:spell-placed] {:x} reports set {} base {} at ({:.0f}, "
               "{:.0f}, {:.0f}) yaw {:.0f}: accepted",
               caster.GetFormId(), set, baseDesc.ToString(), pos.x, pos.y,
               pos.z, yaw);
  TickPlacements(nowMs);
  return true;
}

void PartOne::TickPlacements(uint64_t nowMs)
{
  for (const skymp::rules::PlacementRow& row :
       pImpl->placements->due_placements(nowMs)) {
    const uint32_t formId = PlaceSpellObject(row);
    if (formId) {
      pImpl->placedSets[row.set].push_back(formId);
    }
    spdlog::info(
      "[verb:spell-placed] {:x} cast {}: set {} placed {} form(s) {:x} ({}) "
      "at ({:.0f}, {:.0f}, {:.0f}) yaw {:.0f}, as reported",
      row.caster,
      FormDesc(row.spell_short_id, std::string(row.spell_file)).ToString(),
      row.set, formId ? 1 : 0, formId, std::string(row.record_type), row.x,
      row.y, row.z, row.yaw);
  }
  for (const auto& refused : pImpl->placements->take_refusals()) {
    spdlog::info(
      "[verb:spell-placed] {:x} cast {}: nothing placed, {}", refused.caster,
      FormDesc(refused.spell_short_id, std::string(refused.spell_file))
        .ToString(),
      PlacementRefusalWhy(refused.why));
  }
  for (const auto& removal : pImpl->placements->due_removals(nowMs)) {
    RemoveSpellPlacedSet(removal.set, PlacementRemovalWhy(removal.why));
  }
  // ADR-068 rung 4 (the script set): a report placed, or a window
  // closed with none
  for (const auto& row : pImpl->placements->due_script_placements(nowMs)) {
    const auto where = pImpl->scriptSetWorldOrCell.find(row.set);
    const uint32_t worldOrCell =
      where != pImpl->scriptSetWorldOrCell.end() ? where->second : 0;
    pImpl->scriptSetWorldOrCell.erase(row.set);
    const FormDesc base(row.short_id, std::string(row.file));
    if (!row.placed) {
      spdlog::info("[verb:spell-placed] {:x}'s script placed {} at {:x}: "
                   "nothing placed, its game reported no base within the "
                   "window",
                   row.caster, base.ToString(), row.self_id);
      continue;
    }
    const uint32_t formId =
      PlaceScriptObject(*this, row, worldOrCell, pImpl->placedCasterByForm);
    spdlog::info("[verb:spell-placed] {:x}'s script placed {} ({}) at {:x}: "
                 "{:x} at ({:.0f}, {:.0f}, {:.0f}) yaw {:.0f}, as reported",
                 row.caster, base.ToString(), std::string(row.record_type),
                 row.self_id, formId, row.x, row.y, row.z, row.yaw);
  }
}

void PartOne::TickPlacementsOften()
{
  const auto now = std::chrono::steady_clock::now();
  if (now - pImpl->lastPlacementsTick < kPlacementsTick) {
    return;
  }
  pImpl->lastPlacementsTick = now;
  TickPlacements(SteadyNowMs());
}

size_t PartOne::SpellPlacedSets() const
{
  return pImpl->placements->live_sets();
}

bool PartOne::SweepSpellPlacedAtLoad(const MpChangeForm& record)
{
  if (!record.placedBySpell.has_value()) {
    return false;
  }
  uint32_t formId = 0;
  try {
    formId = record.formDesc.ToFormId(worldState.espmFiles);
  } catch (std::exception& e) {
    spdlog::warn("[verb:spell-placed] {} not swept: {}",
                 record.formDesc.ToString(), e.what());
    return false;
  }
  const auto refr = std::dynamic_pointer_cast<MpObjectReference>(
    worldState.LookupFormByIdNoLoad(formId));
  if (!refr || refr->IsDeleted()) {
    return false;
  }
  refr->Delete();
  spdlog::info("[verb:spell-placed] swept {:x} (base {}, spell {}) at load: "
               "no cast survives a restart",
               formId, record.baseDesc.ToString(),
               record.placedBySpell->ToString());
  return true;
}

void PartOne::SetSurvivalFoodSettings(const std::string& survivalFoodJson)
{
  const auto j = nlohmann::json::parse(survivalFoodJson);
  if (!j.is_object()) {
    throw std::runtime_error("survivalFood must be an object");
  }
  // a FormDesc names its plugin, or a load order change would move it
  const auto descOf = [](const nlohmann::json& text) {
    const FormDesc desc = FormDesc::FromString(text.get<std::string>());
    if (desc.file.empty()) {
      throw std::runtime_error(
        fmt::format("survivalFood: {} must name its plugin (<hex>:<plugin>)",
                    text.get<std::string>()));
    }
    return desc;
  };
  std::optional<FormDesc> switchGlobal;
  if (j.contains("switch")) {
    switchGlobal = descOf(j.at("switch"));
  }
  std::vector<SurvivalFoodEffect> effects;
  if (j.contains("effects")) {
    for (const auto& entry : j.at("effects")) {
      SurvivalFoodEffect effect;
      effect.effect = descOf(entry.at("effect"));
      effect.need = descOf(entry.at("need"));
      effect.amount = entry.at("amount").get<float>();
      effect.floor =
        entry.contains("floor") ? entry.at("floor").get<float>() : 0.f;
      if (!std::isfinite(effect.amount) || effect.amount <= 0.f ||
          !std::isfinite(effect.floor)) {
        throw std::runtime_error(
          fmt::format("survivalFood: {} needs a positive finite amount and "
                      "a finite floor",
                      effect.effect.ToString()));
      }
      effects.push_back(std::move(effect));
    }
  }
  pImpl->survivalFoodSwitch = std::move(switchGlobal);
  pImpl->survivalFood = std::move(effects);
  spdlog::info("PartOne::SetSurvivalFoodSettings - {}", survivalFoodJson);
}

std::optional<PartOne::SurvivalFoodEffect> PartOne::SurvivalFoodOf(
  uint32_t effectFormId) const
{
  for (const auto& entry : pImpl->survivalFood) {
    try {
      if (entry.effect.ToFormId(worldState.espmFiles) == effectFormId) {
        return entry;
      }
    } catch (const std::exception&) {
      // a listed effect whose plugin this load order lacks
    }
  }
  return std::nullopt;
}

std::optional<FormDesc> PartOne::SurvivalFoodSwitch() const
{
  return pImpl->survivalFoodSwitch;
}

void PartOne::SetCureSpellsSettings(const std::string& cureSpellsJson)
{
  const auto j = nlohmann::json::parse(cureSpellsJson);
  if (!j.is_array()) {
    throw std::runtime_error(
      "cureSpells: a JSON list of \"<hex id>:<plugin>\" strings was expected");
  }
  std::vector<FormDesc> list;
  for (const auto& e : j) {
    if (!e.is_string()) {
      throw std::runtime_error("cureSpells: " + e.dump() +
                               " is not \"<hex id>:<plugin>\"");
    }
    list.push_back(FormDesc::FromString(e.get<std::string>()));
  }
  pImpl->cureSpells = std::move(list);
  spdlog::info("PartOne::SetCureSpellsSettings - {}", cureSpellsJson);
}

const std::vector<FormDesc>& PartOne::CureSpells() const
{
  return pImpl->cureSpells;
}

void PartOne::SetScriptedEffectSettings(const std::string& scriptedEffectsJson)
{
  pImpl->scriptedEffects =
    skymp::rules::new_scripted_effects(scriptedEffectsJson);
  spdlog::info("PartOne::SetScriptedEffectSettings - {}", scriptedEffectsJson);
}

bool PartOne::IsScriptedKillSpell(uint32_t spellFormId) const
{
  const auto desc = FormDesc::FromFormId(spellFormId, worldState.espmFiles);
  return pImpl->scriptedEffects->is_kill_spell(desc.shortFormId, desc.file);
}

bool PartOne::ClaimScriptedKill(
  MpActor& actor, MpActor& target, uint32_t spellFormId,
  const std::vector<espm::Effects::Effect>& effects)
{
  if (target.GetChangeForm().isDead) {
    spdlog::info("PartOne::ClaimScriptedKill - {:x}'s {:x} on {:x}: the "
                 "target is dead already; nothing",
                 actor.GetFormId(), spellFormId, target.GetFormId());
    return false;
  }
  if (target.IsGodMode()) {
    spdlog::info("PartOne::ClaimScriptedKill - {:x}'s {:x} on {:x}: the "
                 "target is in god mode; nothing",
                 actor.GetFormId(), spellFormId, target.GetFormId());
    return false;
  }
  // the script runs only where its effect applies: an effect of the spell
  // whose conditions hold for the target (ADR-039; Finger of Death's
  // seven, IsEssential among them)
  const bool held = std::any_of(
    effects.begin(), effects.end(), [&](const espm::Effects::Effect& effect) {
      return MpActor::EffectConditionsHold(&worldState, effect, spellFormId,
                                           target, actor);
    });
  if (!held) {
    spdlog::info("PartOne::ClaimScriptedKill - {:x}'s {:x} on {:x}: no "
                 "effect's conditions hold; nothing",
                 actor.GetFormId(), spellFormId, target.GetFormId());
    return false;
  }
  const auto desc = FormDesc::FromFormId(spellFormId, worldState.espmFiles);
  const float percentage =
    pImpl->scriptedEffects->kill_percentage(desc.shortFormId, desc.file);
  const float targetHealth =
    target.GetCurrentActorValue(espm::ActorValue::Health);
  const float casterHealth =
    actor.GetCurrentActorValue(espm::ActorValue::Health);
  const auto blast =
    skymp::rules::finger_of_death(targetHealth, casterHealth, percentage);
  // the caster's share: a player's own game runs the mod's script, which
  // damages the caster itself and reports the fall (the server's 64 and the
  // script's 64 stacked to nothing
  // and the report of 0 killed the caster), so the server takes it from the
  // report as it takes every self-inflicted script damage (ADR-029's
  // default); an actor no game plays (M3's NPC casters) pays here. A god
  // caster pays nothing, as the engine's TGM takes no damage
  const bool casterGameRunsTheScript =
    serverState.UserByActor(&actor) != Networking::InvalidUserId;
  if (blast.caster_damage > 0.f && !actor.IsGodMode() &&
      !casterGameRunsTheScript) {
    actor.DamageActorValue(espm::ActorValue::Health, blast.caster_damage);
  }
  // the target's, by the caster's hand: a Health reaching nothing names
  // its killer (MpActor::SetPercentages), an immortal target keeps its one
  // point (NetSetPercentages)
  if (blast.target_damage > 0.f) {
    const float maximum = std::max(target.GetMaximumValues().health, 1.f);
    ActorValues values = target.GetChangeForm().actorValues;
    values.healthPercentage = blast.kill
      ? 0.f
      : std::max(0.f, values.healthPercentage - blast.target_damage / maximum);
    target.NetSetPercentages(
      values, &actor,
      std::vector<espm::ActorValue>{ espm::ActorValue::Health });
  }
  spdlog::info(
    "PartOne::ClaimScriptedKill - {:x}'s {:x} on {:x}: the "
    "target's {:.1f} Health against the caster's {:.1f} at {:.0f} "
    "percent: the target loses {:.1f}, the caster {:.1f}{}; {}",
    actor.GetFormId(), spellFormId, target.GetFormId(), targetHealth,
    casterHealth, percentage, blast.target_damage, blast.caster_damage,
    casterGameRunsTheScript ? " in its own game, reported" : " here",
    blast.kill ? "the target dies by the caster's hand" : "nobody dies");
  return blast.kill;
}

void PartOne::SetHeadshotSettings(const std::string& headshotJson)
{
  pImpl->headshots = skymp::rules::new_headshots(headshotJson);
  spdlog::info("PartOne::SetHeadshotSettings - {}", headshotJson);
}

bool PartOne::IsHeadshotSpell(uint32_t spellFormId) const
{
  const auto desc = FormDesc::FromFormId(spellFormId, worldState.espmFiles);
  return pImpl->headshots->is_headshot_spell(desc.shortFormId, desc.file);
}

void PartOne::NoteBowHit(uint32_t actorFormId, uint32_t targetFormId)
{
  pImpl->headshots->note_bow_hit(actorFormId, targetFormId, SteadyNowMs());
}

PartOne::HeadshotCheck PartOne::ClaimHeadshot(MpActor& actor, MpActor& target)
{
  skymp::rules::HeadshotFacts facts{};
  // the head and hair slots (ARMO BOD2 bits 0 and 1, biped slots 30 and 31:
  // CommonLibSSE-NG include/RE/B/BGSBipedObjectForm.h:13-14) of every item
  // the target's equipment record wears
  constexpr uint32_t kHeadSlots = 0x3;
  facts.head_bare = true;
  std::string worn;
  for (const auto& entry : target.GetEquipment().inv.entries) {
    if (entry.GetWorn() == Inventory::Worn::None) {
      continue;
    }
    worn += fmt::format(" {:x}", entry.baseId);
    const auto lookup =
      worldState.GetEspm().GetBrowser().LookupById(entry.baseId);
    if (!lookup.rec || lookup.rec->GetType() != espm::ARMO::kType) {
      continue;
    }
    const auto armo = espm::GetData<espm::ARMO>(entry.baseId, &worldState);
    const uint32_t flags = armo.bod2.present ? armo.bod2.bodyPartFlags
      : armo.bodt.present                    ? armo.bodt.bodyPartFlags
                                             : 0;
    worn += fmt::format("/{:x}", flags);
    if (flags & kHeadSlots) {
      facts.head_bare = false;
      break;
    }
  }
  // a player's
  // record carries its race in its appearance, an actor's from the game
  // files never does, and the rule read race 0 for every NPC and refused
  // each headshot on the race (E_HEADSHOT_RACE on 39fe2, a bare-headed
  // bandit). MpActor's own race read falls back through the NPC_ base's
  // template chain (UseTraits); a chain that cannot be evaluated reads 0, as
  // before
  uint32_t raceId = 0;
  try {
    raceId = target.GetRaceId();
  } catch (const std::exception& e) {
    spdlog::warn("ClaimHeadshot - race of {:x} unknown: {}",
                 target.GetFormId(), e.what());
  }
  const auto race = FormDesc::FromFormId(raceId, worldState.espmFiles);
  facts.race_short = race.shortFormId;
  facts.race_file = rust::String(race.file);
  // the shooter's base Archery (actor value 8, CommonLibSSE-NG
  // include/RE/A/ActorValues.h:16) by its record; none recorded reads 0
  facts.archery = 0.f;
  if (const auto record = actor.GetActorValueRecord()) {
    for (const auto& [av, value] : record->bases) {
      if (av == 8) {
        facts.archery = value;
      }
    }
  }
  const auto check = pImpl->headshots->claim(
    actor.GetFormId(), target.GetFormId(), facts, SteadyNowMs());
  spdlog::info("PartOne::ClaimHeadshot - {:x} on {:x}: head bare {} (worn{}), "
               "race {:x}:{}, archery {}",
               actor.GetFormId(), target.GetFormId(), facts.head_bare,
               worn.empty() ? " none" : worn, facts.race_short,
               std::string(facts.race_file), facts.archery);
  switch (check) {
    case skymp::rules::HeadshotCheck::Killed:
      // ADR-050 decision 2: a hosted NPC's headshot is a lethal cause to its
      // host (killMove), the kill deferred to the host's report
      target.KillOrDefer(&actor, true);
      return HeadshotCheck::Killed;
    case skymp::rules::HeadshotCheck::Helmeted:
      return HeadshotCheck::Helmeted;
    case skymp::rules::HeadshotCheck::Race:
      return HeadshotCheck::Race;
    case skymp::rules::HeadshotCheck::Archery:
      return HeadshotCheck::Archery;
    default:
      return HeadshotCheck::NoShot;
  }
}

float PartOne::TeleportReach(uint32_t spellFormId) const
{
  // a spell as the settings name it: its FormDesc (form id within its
  // plugin, and the plugin), so a change of load order keeps it
  const auto desc = FormDesc::FromFormId(spellFormId, worldState.espmFiles);
  return pImpl->castTeleports->teleport_reach(desc.shortFormId, desc.file);
}

uint64_t PartOne::TeleportWaitMs(uint32_t spellFormId) const
{
  const auto desc = FormDesc::FromFormId(spellFormId, worldState.espmFiles);
  return pImpl->castTeleports->teleport_wait_ms(desc.shortFormId, desc.file);
}

bool PartOne::TeleportRelays(uint32_t spellFormId) const
{
  const auto desc = FormDesc::FromFormId(spellFormId, worldState.espmFiles);
  return pImpl->castTeleports->teleport_relays(desc.shortFormId, desc.file);
}

void PartOne::PermitCastJump(uint32_t actorFormId, uint32_t cellOrWorld,
                             const NiPoint3& from, float reach,
                             uint64_t waitMs)
{
  pImpl->movementBudgets->permit_cast_jump(actorFormId, cellOrWorld, from.x,
                                           from.y, from.z, reach, waitMs,
                                           SteadyNowMs());
}

PartOne::JumpCheck PartOne::CheckCastJump(uint32_t actorFormId,
                                          uint32_t cellOrWorld,
                                          const NiPoint3& at)
{
  return ToJumpCheck(pImpl->movementBudgets->check_cast_jump(
    actorFormId, cellOrWorld, at.x, at.y, at.z, SteadyNowMs()));
}

bool PartOne::CastJumpLands(uint32_t actorFormId, uint32_t cellOrWorld,
                            const NiPoint3& at) const
{
  return pImpl->movementBudgets->cast_jump_lands(
    actorFormId, cellOrWorld, at.x, at.y, at.z, SteadyNowMs());
}

namespace {
// A form a teleport's look names, as its entry writes it, to its id in the
// server's load order, light plugins numbered as the engine numbers them
// (FormDesc::ToFormId) and the plugin compared without case, as the spell's
// is (wire-rules teleports); 0 when the look names none, or for a plugin the
// server does not load
uint32_t LookPartFormId(bool named, const skymp::rules::LookRef& ref,
                        const EspmFileList& files)
{
  if (!named) {
    return 0;
  }
  const std::string plugin(ref.plugin);
  for (const auto& file : files) {
    if (!Utils::stricmp(file.c_str(), plugin.c_str())) {
      return FormDesc(ref.id & 0x00ffffff, file).ToFormId(files);
    }
  }
  return 0;
}

// The arguments the look's snippets pass, as Skyrim Platform's dump declares
// the calls (skyrim-platform codegen FunctionsDump.txt: VisualEffect.Play
// (ObjectReference, Float, ObjectReference), VisualEffect.Stop
// (ObjectReference), Sound.Play(ObjectReference),
// ObjectReference.SetPosition (Float, Float, Float), latent); CallNative
// takes every parameter
using SnippetArgs = std::vector<std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>>;

// The caster's figure in a neighbour's game (spSnippetService resolves a
// server id to its figure)
SpSnippetObjectArgument FigureOf(const MpActor& caster)
{
  SpSnippetObjectArgument figure;
  figure.formId = caster.GetFormId();
  figure.type = "ObjectReference";
  return figure;
}

// None for an ObjectReference parameter, the facing object the mod's script
// leaves out: an object argument naming form 0, which the client's
// deserializeArg turns into null (Game.getFormEx(0) finds no form, and
// ObjectReference.from(null) is null). A JSON null would not do:
// deserializeArg reads formId off any argument whose typeof is "object"
SpSnippetObjectArgument NoReference()
{
  SpSnippetObjectArgument none;
  none.formId = 0;
  none.type = "ObjectReference";
  return none;
}
}

uint32_t PartOne::BondProcFormId(const skymp::rules::BondBreak& bond) const
{
  if (!bond.has_proc) {
    return 0;
  }
  try {
    return FormDesc(bond.proc_short_id, std::string(bond.proc_file))
      .ToFormId(worldState.espmFiles);
  } catch (std::exception& e) {
    spdlog::warn("PartOne - the bond's proc {}:{:x} is not in the load order "
                 "({}); the bond stands without its concealment",
                 std::string(bond.proc_file), bond.proc_short_id, e.what());
    return 0;
  }
}

void PartOne::ConcealBond(const skymp::rules::BondBreak& bond)
{
  const uint32_t procId = BondProcFormId(bond);
  if (!procId) {
    return;
  }
  const auto caster =
    std::dynamic_pointer_cast<MpActor>(worldState.LookupFormById(bond.caster));
  const auto target =
    std::dynamic_pointer_cast<MpActor>(worldState.LookupFormById(bond.target));
  if (!caster || !target) {
    return;
  }
  auto effects = MpActor::EffectsOf(&worldState, procId);
  if (effects.empty()) {
    spdlog::warn("PartOne::ConcealBond - proc {:x} carries no effects; the "
                 "bond stands without its concealment",
                 procId);
    return;
  }
  // the record is the bond's, not the proc's own 600 s: it ends by itself
  // with the bond, a restart included (running effects persist)
  const auto seconds = static_cast<uint32_t>(bond.duration_ms / 1000);
  for (auto& effect : effects) {
    effect.duration = seconds;
  }
  for (MpActor* actor : { caster.get(), target.get() }) {
    actor->ApplyEffects(procId, effects, 1.f, bond.caster, false);
  }
  spdlog::info("PartOne::ConcealBond - {:x} and {:x} concealed by {:x} for {} "
               "s; the casts follow in {} ms (ADR-029)",
               bond.caster, bond.target, procId, seconds,
               kBondProcCastDelayMs);
  // the cast itself comes after the relayed bond cast has run in the other
  // games (kBondProcCastDelayMs); a bond that ended meanwhile casts nothing
  const uint64_t epoch = ++pImpl->bondEpochs[bond.caster];
  worldState.SetTimer(std::chrono::milliseconds(kBondProcCastDelayMs))
    .Then([this, bond, procId, epoch](Viet::Void) {
      if (pImpl->bondEpochs[bond.caster] != epoch) {
        return;
      }
      CastBondProc(bond, procId);
    });
}

// ADR-028: the proc
// relayed below as a seat's own self-cast passes both the client's refusal of
// an actor caster's Health, Magicka and Stamina effects (the caster is the
// seat's own player) and the platform's cut of another actor's damage (the
// attacker is the victim itself), so it must never carry a Health, Magicka or
// Stamina damage effect: concealment alone, today
void PartOne::CastBondProc(const skymp::rules::BondBreak& bond,
                           uint32_t procId)
{
  const auto caster =
    std::dynamic_pointer_cast<MpActor>(worldState.LookupFormById(bond.caster));
  const auto target =
    std::dynamic_pointer_cast<MpActor>(worldState.LookupFormById(bond.target));
  if (!caster || !target) {
    return;
  }
  // the proc as a cast relay (SpellCast, the message every resolved cast
  // travels on): each bonded actor casts the proc on itself, through its
  // instant caster (castingSource 3), in every game that sees it, the
  // caster's own included since the mod's script is blocked everywhere
  // (Skyrim Platform's never-admitted list;
  // until then the caster's game ran the script, which cast both
  // procs itself, and the relay skipped it; a later run read
  // the caster's game never invisible once the script was gone). An
  // observer's game casts it on the actor's figure through
  // castSpellImmediate's Self branch, the primitive a test proves
  // nightly; a game whose own player the cast names reads the caster as 0x14
  // (remoteServer.ts, casterIsMe). A Papyrus Spell.Cast snippet completed in
  // the target's game and applied nothing, as the
  // driver's own Spell.Cast never applied
  // anything either; no cast of the proc comes back to the server
  // (Skyrim Platform reports only a cast of an equipped spell), so it is
  // never an act against the bond
  int games = 0;
  for (MpActor* actor : { caster.get(), target.get() }) {
    SpellCastMessage cast;
    cast.data.caster = actor->GetFormId();
    cast.data.target = actor->GetFormId();
    cast.data.spell = procId;
    cast.data.castingSource = 3; // MagicSystem::CastingSource::kInstant
    for (auto* listener : actor->GetActorListeners()) {
      if (serverState.UserByActor(listener) == Networking::InvalidUserId) {
        continue;
      }
      listener->GetActorToSendTo().SendToUser(cast, true);
      ++games;
    }
  }
  spdlog::info("PartOne::CastBondProc - {:x} relayed as {:x}'s and {:x}'s own "
               "instant cast to {} game(s) (ADR-029)",
               procId, bond.caster, bond.target, games);
}

void PartOne::UnconcealBond(const skymp::rules::BondBreak& bond,
                            const char* why)
{
  // a proc cast still on its timer casts nothing after this
  ++pImpl->bondEpochs[bond.caster];
  const uint32_t procId = BondProcFormId(bond);
  if (!procId) {
    return;
  }
  int ended = 0;
  int games = 0;
  for (uint32_t formId : { bond.caster, bond.target }) {
    const auto actor =
      std::dynamic_pointer_cast<MpActor>(worldState.LookupFormById(formId));
    if (!actor) {
      continue;
    }
    // by source, so a player's own Invisibility spell is spared
    ended += actor->EndRunningEffectsOfSource(procId) ? 1 : 0;
    // the target's own copy was the server's cast, so the server dispels it;
    // the caster's is the script's, which dispels its own at the swap or at
    // its end; the figures' copies follow the records (dispelEnded)
    if (formId == bond.target &&
        serverState.UserByActor(actor.get()) != Networking::InvalidUserId) {
      SpSnippetObjectArgument spell;
      spell.formId = procId;
      spell.type = "Spell";
      const SnippetArgs dispel{ spell };
      SpSnippet("Actor", "DispelSpell", dispel, actor->GetFormId())
        .Execute(actor.get(), SpSnippetMode::kNoReturnResult);
      ++games;
    }
  }
  spdlog::info("PartOne::UnconcealBond - {:x} and {:x}'s concealment by {:x} "
               "ends ({}): {} record(s) ended, dispelled in {} game(s)",
               bond.caster, bond.target, procId, why, ended, games);
}

void PartOne::TickBonds(uint64_t nowMs)
{
  for (const auto& lapsed : pImpl->bonds->expired(nowMs)) {
    spdlog::info("PartOne::TickBonds - {:x}'s bond with {:x} ran out ("
                 "ADR-029)",
                 lapsed.caster, lapsed.target);
    UnconcealBond(lapsed, "the bond ran out");
  }
}

void PartOne::TickBondsEverySecond()
{
  const auto now = std::chrono::steady_clock::now();
  if (now - pImpl->lastBondsTick < std::chrono::seconds(1)) {
    return;
  }
  pImpl->lastBondsTick = now;
  TickBonds(SteadyNowMs());
}

std::optional<PartOne::TeleportLook> PartOne::GetTeleportLook(
  uint32_t spellFormId) const
{
  const auto desc = FormDesc::FromFormId(spellFormId, worldState.espmFiles);
  const auto spec =
    pImpl->castTeleports->teleport_look(desc.shortFormId, desc.file);
  if (!spec.has_vanish && !spec.has_appear && !spec.has_sound) {
    return std::nullopt;
  }
  const auto& files = worldState.espmFiles;
  TeleportLook look;
  look.vanish = LookPartFormId(spec.has_vanish, spec.vanish, files);
  look.appear = LookPartFormId(spec.has_appear, spec.appear, files);
  look.appearSeconds = spec.appear_seconds;
  look.sound = LookPartFormId(spec.has_sound, spec.sound, files);
  return look;
}

void PartOne::PlayTeleportVanish(MpActor& caster, uint32_t spellFormId,
                                 uint64_t waitMs)
{
  const auto look = GetTeleportLook(spellFormId);
  if (!look) {
    pImpl->teleportLooks.erase(caster.GetFormId());
    return;
  }
  const uint64_t now = SteadyNowMs();
  const uint64_t untilMs = waitMs > std::numeric_limits<uint64_t>::max() - now
    ? std::numeric_limits<uint64_t>::max()
    : now + waitMs;
  pImpl->teleportLooks[caster.GetFormId()] = { *look, untilMs };
  if (!look->vanish) {
    return;
  }

  const double waitSeconds = static_cast<double>(waitMs) / 1000.0;
  const SnippetArgs play{ FigureOf(caster), waitSeconds, NoReference() };
  int neighbours = 0;
  for (auto* listener : caster.GetActorListeners()) {
    if (listener == &caster ||
        serverState.UserByActor(listener) == Networking::InvalidUserId) {
      continue;
    }
    SpSnippet("VisualEffect", "Play", play, look->vanish)
      .Execute(listener, SpSnippetMode::kNoReturnResult);
    ++neighbours;
  }
  spdlog::info("PartOne::PlayTeleportVanish - {:x}'s teleport look at the "
               "cast: vanish {:x} for {:.1f} s in {} neighbour(s)' games",
               caster.GetFormId(), look->vanish, waitSeconds, neighbours);
}

void PartOne::PlayTeleportLanding(MpActor& caster, const NiPoint3& at)
{
  const auto it = pImpl->teleportLooks.find(caster.GetFormId());
  if (it == pImpl->teleportLooks.end()) {
    return;
  }
  const auto kept = it->second;
  pImpl->teleportLooks.erase(it);
  if (SteadyNowMs() > kept.untilMs) {
    return;
  }
  const auto& look = kept.look;

  const SnippetArgs place{ static_cast<double>(at.x),
                           static_cast<double>(at.y),
                           static_cast<double>(at.z) };
  const SnippetArgs onFigure{ FigureOf(caster) };
  const SnippetArgs appear{ FigureOf(caster),
                            static_cast<double>(look.appearSeconds),
                            NoReference() };
  int neighbours = 0;
  for (auto* listener : caster.GetActorListeners()) {
    if (listener == &caster ||
        serverState.UserByActor(listener) == Networking::InvalidUserId) {
      continue;
    }
    // the pop first: a near teleport's figure would glide there in 0.2 s
    // (skymp5-client sync/movementApply.ts translateTo)
    SpSnippet("ObjectReference", "SetPosition", place, caster.GetFormId())
      .Execute(listener, SpSnippetMode::kNoReturnResult);
    if (look.vanish) {
      SpSnippet("VisualEffect", "Stop", onFigure, look.vanish)
        .Execute(listener, SpSnippetMode::kNoReturnResult);
    }
    if (look.appear) {
      SpSnippet("VisualEffect", "Play", appear, look.appear)
        .Execute(listener, SpSnippetMode::kNoReturnResult);
    }
    if (look.sound) {
      SpSnippet("Sound", "Play", onFigure, look.sound)
        .Execute(listener, SpSnippetMode::kNoReturnResult);
    }
    ++neighbours;
  }
  spdlog::info("PartOne::PlayTeleportLanding - {:x}'s teleport look at the "
               "landing ({:.0f}, {:.0f}, {:.0f}): placed, vanish {:x} "
               "stopped, appear {:x} for {:.2f} s, sound {:x}, in {} "
               "neighbour(s)' games",
               caster.GetFormId(), at.x, at.y, at.z, look.vanish, look.appear,
               look.appearSeconds, look.sound, neighbours);
}

bool PartOne::TeleportLookLands(float step)
{
  return skymp::rules::teleport_look_lands(step);
}

void PartOne::RecordShot(uint32_t actorFormId, uint32_t weapon, float power,
                         const NiPoint3& from)
{
  skymp::rules::ShotFacts shot{};
  shot.weapon = weapon;
  shot.power = power;
  shot.x = from.x;
  shot.y = from.y;
  shot.z = from.z;
  pImpl->rangedShots->record(actorFormId, shot, SteadyNowMs());
}

namespace {
// what the records say of a cast: the
// spell's casting type (SPEL SPIT), whether any of its effects has an area,
// and its reach, the longest range among its effects' projectiles (MGEF DATA
// 0x48, PROJ DATA 0x0C). A spell that launches none (a touch, a self spell)
// reaches kTouchReach units, a chosen bound, unmeasured: in the five masters
// every hostile spell delivered by touch or at a target actor is, by its
// editor id, a creature's attack, a trap's, a perk's, an enchantment's or a
// daedra banishing's, none cast from a player's hand (a records scan), so the
// bound is for mods'
constexpr float kTouchReach = 512.f;
// how long a placed trigger's
// cast (a rune) may claim the hit that trips it, milliseconds. The records
// give no lifetime (PROJ Lifetime is 0 on the runes), so the engine's own
// persistence is unknown; ten minutes bounds a rune a player walks into
// late without keeping casts forever
constexpr uint64_t kHazardWindowMs = 600'000;

// the spells a cast of `spell` can make,
// read from the records, as global ids: a Cloak effect's associated spell
// (MGEF DATA 0x08) and every spell an Object property of a script on one of
// its effects names (VMAD), then the same for those, to kReachDepth; at most
// the bridge's eight. An id inside a record counts against that file's
// masters, so each is mapped through the record that names it
constexpr int kReachDepth = 3;

// a cast's own record, a spell's (SPEL) or a staff's enchantment's (ENCH,
// the cast an equipped staff makes): whether it is one, whether it is cast
// by concentration (SPIT's or ENIT's cast type), and its effects, each by
// its MGEF id inside the record with its area and duration
struct CastRecord
{
  struct Effect
  {
    uint32_t formId = 0;
    uint32_t area = 0;
    uint32_t duration = 0;
  };
  bool found = false;
  bool concentration = false;
  std::vector<Effect> effects;
};

CastRecord CastRecordOf(WorldState& worldState, uint32_t spell)
{
  CastRecord out;
  const auto lookup = worldState.GetEspm().GetBrowser().LookupById(spell);
  if (!lookup.rec) {
    return out;
  }
  if (lookup.rec->GetType() == espm::SPEL::kType) {
    const auto data = espm::GetData<espm::SPEL>(spell, &worldState);
    out.found = true;
    out.concentration = data.spellItem &&
      data.spellItem->castType == espm::SPEL::CastType::Concentration;
    for (const auto& effect : data.effects) {
      out.effects.push_back(
        { effect.effectFormId,
          effect.effectItem ? effect.effectItem->areaOfEffect : 0u,
          effect.effectItem ? effect.effectItem->duration : 0u });
    }
  } else if (lookup.rec->GetType() == espm::ENCH::kType) {
    const auto data = espm::GetData<espm::ENCH>(spell, &worldState);
    out.found = true;
    out.concentration = data.castType == espm::ENCH::kCastConcentration;
    for (const auto& effect : data.effects) {
      out.effects.push_back(
        { effect.effectId, effect.areaOfEffect, effect.duration });
    }
  }
  return out;
}

// the hazards an effect's hits place, as global ids with their lifetime
// (seconds): its impact data set's impacts' hazards (MGEF DATA 0x64, IPDS
// PNAM, IPCT NAM2, HAZD DATA; Flames' fire on the ground, whose
// HazardFireSpell hits whoever stands in it), each id mapped through the
// record that names it
struct PlacedHazard
{
  uint32_t spell = 0;
  float lifetime = 0.f;
};

std::vector<PlacedHazard> HazardsOf(WorldState& worldState, uint32_t mgefId)
{
  std::vector<PlacedHazard> out;
  auto& browser = worldState.GetEspm().GetBrowser();
  const auto mgefLookup = browser.LookupById(mgefId);
  if (!mgefLookup.rec || mgefLookup.rec->GetType() != espm::MGEF::kType) {
    return out;
  }
  const auto mgef = espm::GetData<espm::MGEF>(mgefId, &worldState);
  if (mgef.data.impactDataSet == 0) {
    return out;
  }
  const uint32_t setId = mgefLookup.ToGlobalId(mgef.data.impactDataSet);
  const auto setLookup = browser.LookupById(setId);
  if (!setLookup.rec || setLookup.rec->GetType() != espm::IPDS::kType) {
    return out;
  }
  std::vector<uint32_t> hazards;
  for (const uint32_t impact :
       espm::GetData<espm::IPDS>(setId, &worldState).impacts) {
    const uint32_t impactId = setLookup.ToGlobalId(impact);
    const auto impactLookup = browser.LookupById(impactId);
    if (!impactLookup.rec ||
        impactLookup.rec->GetType() != espm::IPCT::kType) {
      continue;
    }
    const uint32_t hazard =
      espm::GetData<espm::IPCT>(impactId, &worldState).hazard;
    if (hazard == 0) {
      continue;
    }
    const uint32_t hazardId = impactLookup.ToGlobalId(hazard);
    if (std::find(hazards.begin(), hazards.end(), hazardId) != hazards.end()) {
      continue;
    }
    hazards.push_back(hazardId);
    const auto hazardLookup = browser.LookupById(hazardId);
    if (!hazardLookup.rec ||
        hazardLookup.rec->GetType() != espm::HAZD::kType) {
      continue;
    }
    const auto data = espm::GetData<espm::HAZD>(hazardId, &worldState);
    if (data.spell != 0) {
      out.push_back({ hazardLookup.ToGlobalId(data.spell), data.lifetime });
    }
  }
  return out;
}

std::vector<uint32_t> ReachedSpells(WorldState& worldState, uint32_t spell)
{
  std::vector<uint32_t> reached;
  std::vector<uint32_t> frontier{ spell };
  std::vector<uint32_t> seen{ spell };
  auto& browser = worldState.GetEspm().GetBrowser();
  auto& cache = worldState.GetEspmCache();
  constexpr size_t kMaxReached = 8;
  for (int depth = 0; depth < kReachDepth && !frontier.empty(); ++depth) {
    std::vector<uint32_t> next;
    for (const uint32_t from : frontier) {
      const auto spellLookup = browser.LookupById(from);
      const auto record = CastRecordOf(worldState, from);
      if (!record.found) {
        continue;
      }
      for (const auto& effect : record.effects) {
        if (effect.formId == 0) {
          continue;
        }
        const uint32_t mgefId = spellLookup.ToGlobalId(effect.formId);
        const auto mgefLookup = browser.LookupById(mgefId);
        if (!mgefLookup.rec) {
          continue;
        }
        std::vector<uint32_t> named;
        const auto mgef = espm::GetData<espm::MGEF>(mgefId, &worldState);
        if (mgef.data.effectType == espm::MGEF::EffectType::Cloak &&
            mgef.data.associatedItem != 0) {
          named.push_back(mgefLookup.ToGlobalId(mgef.data.associatedItem));
        }
        espm::ScriptData scriptData;
        mgefLookup.rec->GetScriptData(&scriptData, cache);
        for (const auto& script : scriptData.scripts) {
          for (const auto& property : script.properties) {
            if (property.type == espm::Property::Type::Object &&
                property.value.formId != 0) {
              named.push_back(mgefLookup.ToGlobalId(property.value.formId));
            }
          }
        }
        // the spells of the hazards its hits place (HazardsOf)
        for (const auto& hazard : HazardsOf(worldState, mgefId)) {
          named.push_back(hazard.spell);
        }
        for (const uint32_t id : named) {
          if (std::find(seen.begin(), seen.end(), id) != seen.end()) {
            continue;
          }
          seen.push_back(id);
          const auto lookup = browser.LookupById(id);
          if (!lookup.rec || lookup.rec->GetType() != espm::SPEL::kType) {
            continue;
          }
          if (reached.size() >= kMaxReached) {
            return reached;
          }
          reached.push_back(id);
          next.push_back(id);
        }
      }
    }
    frontier = std::move(next);
  }
  return reached;
}

skymp::rules::CastFacts CastFactsFor(WorldState& worldState, uint32_t spell,
                                     uint8_t hand, const NiPoint3& from,
                                     bool dual)
{
  skymp::rules::CastFacts facts{};
  facts.dual = dual;
  facts.spell = spell;
  facts.hand = hand;
  facts.kind = skymp::rules::CastKind::FireAndForget;
  facts.area = false;
  facts.reach = kTouchReach;
  facts.x = from.x;
  facts.y = from.y;
  facts.z = from.z;
  try {
    // a spell's records, or a staff's enchantment's (CastRecordOf)
    const auto data = CastRecordOf(worldState, spell);
    if (!data.found) {
      throw std::runtime_error(
        fmt::format("{:#x} is no spell and no staff's enchantment", spell));
    }
    if (data.concentration) {
      facts.kind = skymp::rules::CastKind::Concentration;
    }
    // an id inside a record counts against that file's masters, so a
    // plugin's own effect and projectile are found through the record that
    // names them (Lost
    // Grimoire's effect 05xxxxxx in its file is 0B in the load order)
    auto& browser = worldState.GetEspm().GetBrowser();
    const auto spellLookup = browser.LookupById(spell);
    float reach = 0.f;
    uint32_t longestS = 0;
    // a spell whose every effect
    // is delivered to its target, by touch or at a target actor (MGEF
    // delivery 1 or 3, libespm MGEF::DATA::delivery), lands where no aim
    // decides; its relay waits for its first hit, which names the target
    bool landsOnTarget = !data.effects.empty();
    // the longest a hazard its hits place lasts (HazardsOf), seconds
    float hazardS = 0.f;
    for (const auto& effect : data.effects) {
      if (effect.area > 0) {
        facts.area = true;
      }
      longestS = std::max(longestS, effect.duration);
      if (effect.formId == 0) {
        continue;
      }
      const uint32_t mgefId = spellLookup.ToGlobalId(effect.formId);
      for (const auto& hazard : HazardsOf(worldState, mgefId)) {
        hazardS = std::max(hazardS, hazard.lifetime);
      }
      const auto mgef = espm::GetData<espm::MGEF>(mgefId, &worldState);
      if (mgef.data.delivery != 1 && mgef.data.delivery != 3) {
        landsOnTarget = false;
      }
      if (mgef.data.projectile == 0) {
        continue;
      }
      const auto proj = espm::GetData<espm::PROJ>(
        browser.LookupById(mgefId).ToGlobalId(mgef.data.projectile),
        &worldState);
      reach = std::max(reach, proj.range);
      // a cone's hits arrive as it reaches each actor, over its flight to
      // its range, so its other targets claim the cast that long after its
      // first (wire-rules casts::CastFacts::cone_ms)
      if (proj.IsCone() && proj.speed > 0.f && proj.range > 0.f) {
        facts.cone_ms =
          std::max(facts.cone_ms,
                   static_cast<uint64_t>(proj.range / proj.speed * 1000.f));
      }
      // a rune's projectile is a
      // placed trigger whose hit comes when an actor walks into it, minutes
      // after the cast (without it, the rune's hits refused as
      // E_SPELL_NO_CAST once the cast reached the server at all), so its
      // cast's claim lasts the hazard window instead of the bolt window
      if (proj.IsPlacedTrigger()) {
        facts.hazard_ms = kHazardWindowMs;
      }
    }
    if (reach > 0.f) {
      facts.reach = reach;
    }
    facts.lands_on_target = landsOnTarget;
    // what the cast's records reach, and
    // for how long their hits may claim it (the wire-rules floor is the
    // bolt window; a concentration cast's open stream extends it)
    facts.linger_ms = static_cast<uint64_t>(longestS) * 1000;
    // a hazard the cast's hits place casts its spell on whoever stands in it
    // for as long as it lasts, and that spell's hits claim this cast
    // (ReachedSpells); a stream's hazards are placed until its end, so they
    // count from the cast's start on the cast's own window too
    if (std::isfinite(hazardS) && hazardS > 0.f) {
      facts.linger_ms =
        std::max(facts.linger_ms, static_cast<uint64_t>(hazardS * 1000.f));
    }
    // and which of them are concentration spells, counted by their time
    // (a cloak's applied spell is one: Skyrim.esm's FlameCloakDmg 0x2B385)
    const auto reached = ReachedSpells(worldState, spell);
    for (size_t i = 0; i < reached.size() && i < facts.reached.size(); ++i) {
      facts.reached[i] = reached[i];
      if (CastRecordOf(worldState, reached[i]).concentration) {
        facts.reached_concentration |= static_cast<uint8_t>(1u << i);
      }
    }
  } catch (std::exception& e) {
    spdlog::warn("CastFactsFor - {:x}: {}; cast as fire-and-forget within {} "
                 "units",
                 spell, e.what(), kTouchReach);
  }
  return facts;
}
}

PartOne::CastStart PartOne::StartCast(uint32_t actorFormId, uint32_t spell,
                                      uint8_t hand, const NiPoint3& from,
                                      bool dual)
{
  const auto facts = CastFactsFor(worldState, spell, hand, from, dual);
  const uint64_t nowMs = SteadyNowMs();
  // the open stream reported again keeps its count and is no new cast: no
  // placement, no relay, no start (wire-rules casts::Casts::continues)
  if (pImpl->spellCasts->continues(actorFormId, facts, nowMs)) {
    return CastStart::Continued;
  }
  // ADR-057: a listed spell's
  // cast waits for its placement from where the caster stands and faces
  // (the recorded angle's Z, the yaw the script read)
  FormDesc spellDesc;
  try {
    spellDesc = FormDesc::FromFormId(spell, worldState.espmFiles);
  } catch (std::exception&) {
    // a spell of no loaded plugin names nothing in the table; the cast
    // itself is judged below as before
  }
  if (pImpl->placements->is_listed(spellDesc.shortFormId, spellDesc.file)) {
    const auto caster = std::dynamic_pointer_cast<MpObjectReference>(
      worldState.LookupFormByIdNoLoad(actorFormId));
    skymp::rules::PlacedCast cast{};
    cast.caster = actorFormId;
    cast.hand = hand;
    cast.x = from.x;
    cast.y = from.y;
    cast.z = from.z;
    cast.yaw = caster ? caster->GetAngle().z : 0.f;
    cast.concentration = facts.kind == skymp::rules::CastKind::Concentration;
    pImpl->placements->cast_started(spellDesc.shortFormId, spellDesc.file,
                                    cast, nowMs);
    SendPlacementRequests();
  }
  return pImpl->spellCasts->start(actorFormId, facts, nowMs)
    ? CastStart::RelayAtFirstHit
    : CastStart::RelayNow;
}

void PartOne::EndCast(uint32_t actorFormId, uint8_t hand)
{
  pImpl->spellCasts->end(actorFormId, hand);
  pImpl->placements->cast_ended(actorFormId, hand, SteadyNowMs());
}

std::optional<uint32_t> PartOne::AbilityReaching(const MpActor& actor,
                                                 uint32_t spell)
{
  if (!HasEspm() || spell == 0) {
    return std::nullopt;
  }
  for (const uint32_t ability : actor.KnownBaseSpells()) {
    try {
      // an actor's record lists its shouts beside its spells (an NPC_'s
      // SPLO names a SHOU, a draugr's Unrelenting Force); a shout is no
      // constant-effect ability, so it is passed over, not read as a SPEL
      const auto rec =
        worldState.GetEspm().GetBrowser().LookupById(ability).rec;
      if (!rec || rec->GetType() != "SPEL") {
        continue;
      }
      const auto data = espm::GetData<espm::SPEL>(ability, &worldState);
      if (!data.spellItem ||
          data.spellItem->castType != espm::SPEL::CastType::ConstantEffect) {
        continue;
      }
      const auto reached = ReachedSpells(worldState, ability);
      if (std::find(reached.begin(), reached.end(), spell) != reached.end()) {
        return ability;
      }
    } catch (std::exception& e) {
      spdlog::warn("PartOne::AbilityReaching - {:x} of {:x}: {}", ability,
                   actor.GetFormId(), e.what());
    }
  }
  return std::nullopt;
}

PartOne::CastClaim PartOne::ClaimCast(uint32_t actorFormId, uint32_t spell,
                                      uint32_t target, const NiPoint3& at)
{
  skymp::rules::CastHit hit{};
  hit.spell = spell;
  hit.target = target;
  hit.x = at.x;
  hit.y = at.y;
  hit.z = at.z;
  const auto claim = pImpl->spellCasts->claim(actorFormId, hit, SteadyNowMs());
  CastClaim res;
  res.scale = claim.scale;
  res.relay = claim.relay;
  res.dual = claim.dual;
  switch (claim.check) {
    case skymp::rules::CastCheck::Claimed:
      res.check = CastCheck::Claimed;
      break;
    case skymp::rules::CastCheck::TooFar:
      res.check = CastCheck::TooFar;
      break;
    case skymp::rules::CastCheck::Throttled:
      res.check = CastCheck::Throttled;
      break;
    default:
      res.check = CastCheck::NoCast;
      break;
  }
  return res;
}

bool PartOne::ClaimedHit(uint32_t actorFormId, uint32_t target)
{
  return pImpl->spellCasts->claimed_on(actorFormId, target, SteadyNowMs());
}

PartOne::CastClaim PartOne::ClaimReached(uint32_t actorFormId, uint32_t spell,
                                         uint32_t target, const NiPoint3& at,
                                         const NiPoint3& casterAt)
{
  skymp::rules::CastHit hit{};
  hit.spell = spell;
  hit.target = target;
  hit.x = at.x;
  hit.y = at.y;
  hit.z = at.z;
  const auto claim = pImpl->spellCasts->claim_reached(
    actorFormId, hit, casterAt.x, casterAt.y, casterAt.z, SteadyNowMs());
  CastClaim res;
  res.scale = claim.scale;
  switch (claim.check) {
    case skymp::rules::CastCheck::Claimed:
      res.check = CastCheck::Claimed;
      break;
    case skymp::rules::CastCheck::TooFar:
      res.check = CastCheck::TooFar;
      break;
    case skymp::rules::CastCheck::Throttled:
      res.check = CastCheck::Throttled;
      break;
    default:
      res.check = CastCheck::NoCast;
      break;
  }
  return res;
}

PartOne::VoiceCheck PartOne::Shout(uint32_t actorFormId,
                                   const VoiceFacts& facts)
{
  skymp::rules::VoiceFacts f{};
  f.shout_equipped = facts.shoutEquipped;
  f.variation = facts.variation;
  f.words_unlocked = facts.wordsUnlocked;
  f.recovery_s = facts.recoverySeconds;
  f.recovery_mult = facts.recoveryMult;
  switch (pImpl->voices->shout(actorFormId, f, SteadyNowMs())) {
    case skymp::rules::VoiceRefusal::Accepted:
      return VoiceCheck::Accepted;
    case skymp::rules::VoiceRefusal::NotAVariation:
      return VoiceCheck::NotAVariation;
    case skymp::rules::VoiceRefusal::WordLocked:
      return VoiceCheck::WordLocked;
    case skymp::rules::VoiceRefusal::Early:
      return VoiceCheck::Early;
    default:
      return VoiceCheck::NoShout;
  }
}

uint64_t PartOne::VoiceRecoveryLeftMs(uint32_t actorFormId) const
{
  return pImpl->voices->recovery_left_ms(actorFormId, SteadyNowMs());
}

PartOne::ShotClaim PartOne::ClaimShot(uint32_t actorFormId, uint32_t weapon,
                                      const NiPoint3& target)
{
  const auto claim = pImpl->rangedShots->claim(
    actorFormId, weapon, target.x, target.y, target.z, SteadyNowMs());
  ShotClaim res;
  res.power = claim.power;
  switch (claim.check) {
    case skymp::rules::ShotCheck::Claimed:
      res.check = ShotCheck::Claimed;
      break;
    case skymp::rules::ShotCheck::TooFar:
      res.check = ShotCheck::TooFar;
      break;
    default:
      res.check = ShotCheck::NoShot;
      break;
  }
  return res;
}

// M4: the server's weather

namespace {
// A weather setting's form reference: a number (a global form id), a hex
// string ("0x81a", the tests' and the lab's shorthand for Skyrim.esm's own
// ids) or a form descriptor ("81a:Skyrim.esm"), which needs the load order
// (0 before the game files are attached; the caller waits for them).
uint32_t WeatherFormRef(const nlohmann::json& value,
                        const EspmFileList& espmFiles, const std::string& what)
{
  if (value.is_number_unsigned()) {
    return value.get<uint32_t>();
  }
  if (value.is_string()) {
    const auto text = value.get<std::string>();
    if (text.find(':') != std::string::npos) {
      return espmFiles.empty()
        ? 0
        : FormDesc::FromString(text).ToFormId(espmFiles);
    }
    try {
      return static_cast<uint32_t>(std::stoul(text, nullptr, 16));
    } catch (const std::exception&) {
    }
  }
  throw std::runtime_error(
    fmt::format("weather: {} must be a form id (a number, \"0x81a\" or "
                "\"81a:Skyrim.esm\"), got {}",
                what, value.dump()));
}

// Whether any pool names a form descriptor, which only the load order
// resolves.
bool WeatherPoolsNeedLoadOrder(const nlohmann::json& pools)
{
  for (const auto& [world, list] : pools.items()) {
    if (world.find(':') != std::string::npos) {
      return true;
    }
    for (const auto& entry : list) {
      const auto& weather = entry.at("weather");
      if (weather.is_string() &&
          weather.get<std::string>().find(':') != std::string::npos) {
        return true;
      }
    }
  }
  return false;
}
}

void PartOne::SetWeatherEnabled(bool on)
{
  pImpl->weatherEnabled = on;
  spdlog::info("[verb:weather] weather sync {}", on ? "on" : "off");
}

bool PartOne::WeatherEnabled() const
{
  return pImpl->weatherEnabled;
}

void PartOne::SetWeatherSettings(const std::string& weatherSettingsJson)
{
  const auto j = nlohmann::json::parse(weatherSettingsJson);
  if (!j.is_object()) {
    throw std::runtime_error(
      "weather: an object with changeGameMinutes, seed and pools");
  }
  for (const auto& [key, value] : j.items()) {
    if (key != "changeGameMinutes" && key != "seed" && key != "pools") {
      throw std::runtime_error("weather: unknown key '" + key + "'");
    }
  }
  uint32_t changeGameMinutes = 120;
  if (j.contains("changeGameMinutes")) {
    const auto& v = j.at("changeGameMinutes");
    if (!v.is_number_unsigned() || v.get<uint64_t>() == 0 ||
        v.get<uint64_t>() > 1440) {
      throw std::runtime_error("weather: changeGameMinutes must be a whole "
                               "number of game minutes, 1 to 1440");
    }
    changeGameMinutes = v.get<uint32_t>();
  }
  uint64_t seed = 0;
  if (j.contains("seed")) {
    const auto& v = j.at("seed");
    if (!v.is_number_unsigned()) {
      throw std::runtime_error("weather: seed must be a whole number");
    }
    seed = v.get<uint64_t>();
  }
  const auto pools = j.value("pools", nlohmann::json::object());
  if (!pools.is_object()) {
    throw std::runtime_error(
      "weather: pools must map a worldspace to its list of {weather, chance}");
  }
  for (const auto& [world, list] : pools.items()) {
    if (!list.is_array() || list.empty()) {
      throw std::runtime_error(fmt::format(
        "weather: pools.{} must be a list of {{weather, chance}}", world));
    }
    for (const auto& entry : list) {
      if (!entry.is_object() || !entry.contains("weather") ||
          !entry.contains("chance") ||
          !entry.at("chance").is_number_unsigned()) {
        throw std::runtime_error(
          fmt::format("weather: pools.{} entries are {{weather, chance}} with "
                      "a whole chance",
                      world));
      }
      for (const auto& [key, value] : entry.items()) {
        if (key != "weather" && key != "chance") {
          throw std::runtime_error(fmt::format(
            "weather: pools.{}: unknown key '{}' in an entry", world, key));
        }
      }
    }
  }
  pImpl->weatherSync = skymp::rules::new_weather_sync(changeGameMinutes, seed);
  pImpl->weatherMinutesPinned = j.contains("changeGameMinutes");
  pImpl->weatherPools = pools;
  pImpl->weatherPoolsApplied = false;
  const bool applied = ApplySettingsWeatherPools();
  spdlog::info("[verb:weather] settings: a slot of {} game minutes, seed {}, "
               "{} pinned pool(s){}",
               changeGameMinutes, seed, pools.size(),
               applied ? "" : " (resolved when the game files attach)");
}

bool PartOne::ApplySettingsWeatherPools()
{
  if (pImpl->weatherPoolsApplied) {
    return true;
  }
  if (WeatherPoolsNeedLoadOrder(pImpl->weatherPools) && !HasEspm()) {
    return false;
  }
  for (const auto& [world, list] : pImpl->weatherPools.items()) {
    const auto worldId = WeatherFormRef(nlohmann::json(world),
                                        worldState.espmFiles, "a pools key");
    std::vector<uint32_t> weathers;
    std::vector<uint32_t> chances;
    for (const auto& entry : list) {
      weathers.push_back(
        WeatherFormRef(entry.at("weather"), worldState.espmFiles,
                       fmt::format("pools.{}'s weather", world)));
      chances.push_back(entry.at("chance").get<uint32_t>());
    }
    const auto n = pImpl->weatherSync->set_pool(
      worldId, rust::Slice<const uint32_t>(weathers.data(), weathers.size()),
      rust::Slice<const uint32_t>(chances.data(), chances.size()), true);
    if (n == 0) {
      throw std::runtime_error(
        fmt::format("weather: pools.{} needs a weather with a chance above 0 "
                    "(and at most 64 weathers)",
                    world));
    }
    spdlog::info("[verb:weather] worldspace {:x}: {} weather(s) pinned by the "
                 "settings",
                 worldId, n);
  }
  pImpl->weatherPoolsApplied = true;
  return true;
}

void PartOne::LoadWeatherPools()
{
  if (!HasEspm()) {
    return;
  }
  size_t regions = 0;
  std::set<uint32_t> worlds;
  for (const auto& lookup :
       GetEspm().GetBrowser().GetDistinctRecordsByType("REGN")) {
    if (!lookup.rec) {
      continue;
    }
    const auto data = espm::GetData<espm::REGN>(
      lookup.ToGlobalId(lookup.rec->GetId()), &worldState);
    if (data.weathers.empty() || data.worldspace == 0) {
      continue;
    }
    const auto world = lookup.ToGlobalId(data.worldspace);
    std::vector<uint32_t> weathers;
    std::vector<uint32_t> chances;
    for (const auto& entry : data.weathers) {
      weathers.push_back(lookup.ToGlobalId(entry.weather));
      chances.push_back(entry.chance);
    }
    if (pImpl->weatherSync->set_pool(
          world, rust::Slice<const uint32_t>(weathers.data(), weathers.size()),
          rust::Slice<const uint32_t>(chances.data(), chances.size()),
          false) > 0) {
      ++regions;
      worlds.insert(world);
    }
  }
  spdlog::info(
    "[verb:weather] pools from the game files: {} weather "
    "region(s) over {} worldspace(s); Tamriel's holds {} weather(s)",
    regions, worlds.size(), pImpl->weatherSync->pool_len(0x3c));
  // each worldspace's slot is its climate's weather time (wire-rules weather
  // climate_slot_minutes, from the climate's TNAM volatility), unless the
  // settings name changeGameMinutes, which then holds every worldspace. A
  // worldspace whose PNAM takes its parent's climate (UseClimateData) uses
  // its parent's CNAM
  size_t climates = 0;
  if (!pImpl->weatherMinutesPinned) {
    auto& browser = GetEspm().GetBrowser();
    auto& cache = worldState.GetEspmCache();
    const auto climateOf = [&](const espm::LookupResult& lookup) -> uint32_t {
      const auto* wrld = espm::Convert<espm::WRLD>(lookup.rec);
      if (!wrld) {
        return 0;
      }
      const auto data = wrld->GetData(cache);
      constexpr uint16_t kUseClimateData = 0x20;
      if ((static_cast<uint16_t>(data.useFlags) & kUseClimateData) &&
          data.parentWorldspaceId) {
        const auto parent =
          browser.LookupById(lookup.ToGlobalId(data.parentWorldspaceId));
        const auto* parentWrld = espm::Convert<espm::WRLD>(parent.rec);
        const auto parentData =
          parentWrld ? parentWrld->GetData(cache) : espm::WRLD::Data{};
        return parentData.climateId ? parent.ToGlobalId(parentData.climateId)
                                    : 0;
      }
      return data.climateId ? lookup.ToGlobalId(data.climateId) : 0;
    };
    for (const auto& lookup : browser.GetDistinctRecordsByType("WRLD")) {
      if (!lookup.rec) {
        continue;
      }
      const uint32_t climate = climateOf(lookup);
      const auto* clmt = climate
        ? espm::Convert<espm::CLMT>(browser.LookupById(climate).rec)
        : nullptr;
      if (!clmt) {
        continue;
      }
      const auto data = clmt->GetData(cache);
      if (!data.hasTiming) {
        continue;
      }
      pImpl->weatherSync->set_climate_slot(
        lookup.ToGlobalId(lookup.rec->GetId()), data.volatility);
      ++climates;
    }
  }
  spdlog::info("[verb:weather] slots from the game files' climates: {} "
               "worldspace(s); Tamriel's {} game minutes{}",
               climates, pImpl->weatherSync->slot_minutes(0x3c),
               pImpl->weatherMinutesPinned
                 ? " (the settings' changeGameMinutes holds every worldspace)"
                 : "");
  if (!ApplySettingsWeatherPools()) {
    spdlog::warn("[verb:weather] the settings' pools did not resolve against "
                 "the load order");
  }
}

void PartOne::SendWeatherWord(Networking::UserId userId)
{
  if (!pImpl->weatherEnabled) {
    return;
  }
  auto actor = serverState.ActorByUser(userId);
  if (!actor) {
    return;
  }
  const uint32_t place =
    actor->GetCellOrWorld().ToFormId(worldState.espmFiles);
  if (place == 0) {
    return;
  }
  bool isWorld = false;
  if (HasEspm()) {
    const auto lookup = GetEspm().GetBrowser().LookupById(place);
    isWorld = lookup.rec && lookup.rec->GetType() == "WRLD";
  } else {
    isWorld = pImpl->weatherSync->pool_len(place) > 0;
  }
  const double gameMinutes =
    static_cast<double>(GetGameTime().daysPassed) * 1440.0;
  const auto word =
    pImpl->weatherSync->due(userId, place, isWorld, gameMinutes);
  if (!word.some) {
    return;
  }
  SetWeatherMessage message;
  message.place = word.place;
  message.weather = word.weather;
  message.transition = word.transition;
  pImpl->sendTarget->Send(userId, message, true);
  spdlog::info("[verb:weather] user {} hears {:x} for {:x} slot {} ({})",
               userId, word.weather, word.place, word.slot,
               word.weather == 0 ? "release"
                                 : (word.transition ? "transition" : "cut"));
}

void PartOne::TickWeather()
{
  if (!pImpl->weatherEnabled) {
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  if (now - pImpl->lastWeatherTick < std::chrono::milliseconds(500)) {
    return;
  }
  pImpl->lastWeatherTick = now;
  for (size_t i = 0, n = serverState.maxConnectedId; i <= n; ++i) {
    SendWeatherWord(static_cast<Networking::UserId>(i));
  }
}

// M5: perks as transactions

void PartOne::SetPerksEnabled(bool on)
{
  pImpl->perksEnabled = on;
  worldState.perksEnabled = on;
  spdlog::info("[verb:perks] perks {}", on ? "on" : "off");
}

bool PartOne::PerksEnabled() const
{
  return pImpl->perksEnabled;
}

namespace {
// every word of power a SHOU's variations name (its SNAM,
// libespm SHOU::GetData), with that shout, both as global ids, read once per
// set of game files (ScriptAttachmentIndexOf's shape: built whole before it
// is kept). Each shout's winning record is read (GetDistinctRecordsByType
// walks the load order from its last file), and one the last file deletes
// or marks ignored names nothing (TESShout's RecordFlags kDeleted 1 << 5 and
// kIgnored 1 << 12, CommonLibSSE-NG include/RE/T/TESShout.h:28, :30, the
// same two bits StoryIndexOf skips, so kStoryNodeSkipped's value).
// A word kept names exactly one shout. A word two or more shouts name keeps
// none, logged once with every shout that names it: no record field tells
// the player's shout from a creature's. Read from the game files'
// copies with a walk over SHOU (Skyrim.esm,
// Dawnguard.esm, Dragonborn.esm; Update.esm and HearthFires.esm not there):
// MarkedforDeathShout 0x7097c and Dawnguard's six
// DLC1DragonDrainVitalityShout02 to 07 all name the words 0x60297, 0x60298
// and 0x60299 (MarkedforDeathShout and DLC1DragonDrainVitalityShout06 each
// hold FULL, MDOB, DESC and three SNAM, nothing more); the words of 0x13e07,
// 0x3f9ea and 0x32920 (shouts a world's records hold) are each named by
// one shout only
const std::unordered_map<uint32_t, uint32_t>& ShoutOfWordIndexOf(
  WorldState& worldState)
{
  static std::map<const espm::Loader*, std::unordered_map<uint32_t, uint32_t>>
    g_index;
  auto it = g_index.find(&worldState.GetEspm());
  if (it != g_index.end()) {
    return it->second;
  }
  // every distinct shout that names each word, in id order
  std::map<uint32_t, std::set<uint32_t>> named;
  auto& cache = worldState.GetEspmCache();
  for (const auto& lookup :
       worldState.GetEspm().GetBrowser().GetDistinctRecordsByType(
         espm::SHOU::kType)) {
    const auto* shou = espm::Convert<espm::SHOU>(lookup.rec);
    if (!shou || (lookup.rec->GetFlags() & kStoryNodeSkipped) != 0) {
      continue;
    }
    const uint32_t shout = lookup.ToGlobalId(lookup.rec->GetId());
    const auto data = shou->GetData(cache);
    for (uint32_t i = 0; i < data.count; ++i) {
      if (data.variations[i].word != 0) {
        named[lookup.ToGlobalId(data.variations[i].word)].insert(shout);
      }
    }
  }
  std::unordered_map<uint32_t, uint32_t> index;
  size_t ambiguous = 0;
  for (const auto& [word, shouts] : named) {
    if (shouts.size() == 1) {
      index.emplace(word, *shouts.begin());
      continue;
    }
    ++ambiguous;
    std::string names;
    for (const uint32_t shout : shouts) {
      names += fmt::format("{}{:x}", names.empty() ? "" : ", ", shout);
    }
    spdlog::info("[verb:word-wall] word {:x} is named by {} shouts ({}): no "
                 "shout recorded for it",
                 word, shouts.size(), names);
  }
  spdlog::info("[verb:word-wall] {} word(s) of power indexed to their shouts, "
               "{} named by more than one shout and left "
               "out",
               index.size(), ambiguous);
  return g_index.emplace(&worldState.GetEspm(), std::move(index))
    .first->second;
}
}

bool PartOne::DisabledFor(const MpObjectReference& ref, const MpActor& player)
{
  if (ref.IsDeleted() || ref.AsActor()) {
    return ref.IsDisabled();
  }
  const auto& record = ref.GetScriptState();
  return OneTime::DisabledFor(record ? record->oneTime : std::nullopt,
                              ref.IsDisabled(), player.GetFormId());
}

std::optional<uint32_t> PartOne::ShoutOfWord(uint32_t word)
{
  if (!worldState.HasEspm()) {
    return std::nullopt;
  }
  const auto& index = ShoutOfWordIndexOf(worldState);
  const auto it = index.find(word);
  if (it == index.end()) {
    return std::nullopt;
  }
  return it->second;
}

std::optional<uint32_t> PartOne::RecordShoutOfWord(MpActor& actor,
                                                   uint32_t word)
{
  const auto shout = ShoutOfWord(word);
  if (!shout ||
      !actor.RecordShoutEntry(
        MpActor::ShoutEntry::Shout,
        FormDesc::FromFormId(*shout, worldState.espmFiles))) {
    return std::nullopt;
  }
  return shout;
}

// A known divergence: the pass cannot tell a
// shout the record never held from one the player's own Papyrus RemoveShout
// took off it (ActionListener.cpp's RecordPlayerOwn, the RemoveShout row's
// ForgetShoutEntry, ADR-068 rung 5), which leaves the shout's words
// known; such a shout comes back at every login, where the engine's save
// keeps it removed. Telling them apart needs a mark on the change form (a
// schema change), not made here
size_t PartOne::RecordShoutsOfKnownWords(MpActor& actor)
{
  size_t recorded = 0;
  const ShoutRecord record = actor.GetShoutRecord();
  for (const auto& known : record.wordsKnown) {
    uint32_t word = 0;
    try {
      word = known.ToFormId(worldState.espmFiles);
    } catch (const std::exception&) {
      // a word of a plugin this load order lacks: no shout here names it
      continue;
    }
    if (const auto shout = RecordShoutOfWord(actor, word)) {
      ++recorded;
      spdlog::info("[verb:word-wall] {:x} knows word {:x} without its shout "
                   "{:x}: the shout recorded at the login and sent with the "
                   "record",
                   actor.GetFormId(), word, *shout);
    }
  }
  return recorded;
}

namespace {
// the values a perk's conditions read: the record's bases first (the
// server's own writes land there, SetActorValueBaseByServer, and the
// leveling path mirrors a skill's level into them), then a skill's level for
// a skill the bases do not name (the record's Skill.skill is PlayerSkills'
// index, 0 for One-handed: ActorValue 6 to 23)
void RecordConditionValues(const ActorValueRecord& record,
                           std::vector<uint8_t>& avs,
                           std::vector<float>& values)
{
  for (const auto& [av, base] : record.bases) {
    avs.push_back(av);
    values.push_back(base);
  }
  for (const auto& skill : record.skills) {
    const auto av = static_cast<uint8_t>(skill.skill + 6);
    if (std::find(avs.begin(), avs.end(), av) == avs.end()) {
      avs.push_back(av);
      values.push_back(skill.level);
    }
  }
}
}

void PartOne::LoadPerkTable()
{
  if (!HasEspm()) {
    return;
  }
  // HasPerk's parameter is a perk's form id (CommonLibSSE-NG TESCondition.h
  // FUNCTION_DATA::FunctionID::kHasPerk 448), the file's own: made global
  // through the record's lookup, as the perk's own id is
  constexpr uint16_t kHasPerk = 448;
  // HasKeyword's parameter is a keyword's form id (TESCondition.h
  // FunctION_DATA::FunctionID::kHasKeyword 560), made global the same way
  constexpr uint16_t kHasKeyword = 560;
  size_t playable = 0;
  size_t conditions = 0;
  size_t effects = 0;
  for (const auto& lookup :
       GetEspm().GetBrowser().GetDistinctRecordsByType("PERK")) {
    if (!lookup.rec) {
      continue;
    }
    const auto perkId = lookup.ToGlobalId(lookup.rec->GetId());
    const auto data = espm::GetData<espm::PERK>(perkId, &worldState);
    pImpl->perkTable->add_perk(perkId, data.isPlayable, data.isHidden);
    if (data.isPlayable && !data.isHidden) {
      ++playable;
    }
    for (const auto& ctda : data.conditions) {
      uint32_t param1 = ctda.GetDefaultData().firstParameter;
      if (ctda.functionIndex == kHasPerk) {
        param1 = lookup.ToGlobalId(param1);
      }
      if (pImpl->perkTable->add_condition(
            perkId, ctda.functionIndex, ctda.operatorFlag,
            ctda.comparisonValue, param1,
            static_cast<uint32_t>(ctda.runOnType))) {
        ++conditions;
      }
    }
    // the perk's effects (the second half): each
    // entry point section with a one-float value, its conditions by tab
    for (const auto& entry : data.entries) {
      if (entry.type != 2 || entry.dataType != 1) {
        continue;
      }
      const int32_t effect =
        pImpl->perkTable->add_effect(perkId, entry.entryPoint, entry.function,
                                     entry.value, entry.rank, entry.priority);
      if (effect < 0) {
        continue;
      }
      ++effects;
      for (const auto& [tab, ctda] : entry.conditions) {
        uint32_t param1 = ctda.GetDefaultData().firstParameter;
        if (ctda.functionIndex == kHasPerk ||
            ctda.functionIndex == kHasKeyword) {
          param1 = lookup.ToGlobalId(param1);
        }
        pImpl->perkTable->add_effect_condition(
          perkId, effect, tab, ctda.functionIndex, ctda.operatorFlag,
          ctda.comparisonValue, param1, static_cast<uint32_t>(ctda.runOnType));
      }
    }
  }
  spdlog::info("[verb:perks] perk table: {} perk(s) from the game files, {} "
               "playable, {} condition(s), {} effect(s) ({} an entry point "
               "judges, {} left out: another function or a third tab)",
               pImpl->perkTable->perk_count(), playable, conditions, effects,
               pImpl->perkTable->judged_effects(),
               pImpl->perkTable->unjudged_effects());
}

bool PartOne::PickPerk(MpActor& actor, uint32_t perk)
{
  auto record = actor.GetActorValueRecord();
  if (!record) {
    spdlog::info("[verb:perks] E_PERK_NO_RECORD: {:x} picks {:x} before its "
                 "actor values are recorded; refused, its state resent",
                 actor.GetFormId(), perk);
    actor.SendPerkState(); // an empty set and no point: the game's pick undone
    return false;
  }
  std::vector<uint8_t> avs;
  std::vector<float> values;
  RecordConditionValues(*record, avs, values);
  const auto verdict = pImpl->perkTable->pick(
    record->level,
    rust::Slice<const uint32_t>(record->perks.data(), record->perks.size()),
    record->perkPicks, rust::Slice<const uint8_t>(avs.data(), avs.size()),
    rust::Slice<const float>(values.data(), values.size()), perk);
  if (!verdict.accepted) {
    spdlog::info(
      "[verb:perks] {}: {:x} picks {:x} at level {} with {} perk(s) and {} "
      "pick(s) spent (detail {:x}); refused, its state resent",
      std::string(verdict.code), actor.GetFormId(), perk, record->level,
      record->perks.size(), record->perkPicks, verdict.detail);
    actor.SendPerkState();
    return false;
  }
  actor.AddPerkByServer(perk, true); // the pick spends a point
  spdlog::info("[verb:perks] {:x} takes perk {:x} at level {}: {} perk(s) "
               "held, {} point(s) left",
               actor.GetFormId(), perk, record->level,
               record->perks.size() + 1, actor.PerkPoints());
  actor.SendPerkState();
  return true;
}

// Every value below is read from the records: the faction's crime data and
// its jail marker's teleport (Skyrim.esm: CrimeFactionFalkreath 0x28170's
// JAIL 0x3ef17, a REFR whose XTEL lands by door 0x3ef07 in the barracks jail;
// Whiterun 0x267ea's 0x267e5, the Rift 0x2816b's 0x3ef58 the same shape)
std::optional<PartOne::JailOfFaction> PartOne::JailOf(uint32_t faction)
{
  if (!HasEspm()) {
    return std::nullopt;
  }
  auto& browser = GetEspm().GetBrowser();
  auto& cache = worldState.GetEspmCache();
  const auto factionLookup = browser.LookupById(faction);
  const auto* fact = espm::Convert<espm::FACT>(factionLookup.rec);
  if (!fact) {
    return std::nullopt;
  }
  const auto data = fact->GetData(cache);
  if (data.prisonMarker == 0) {
    return std::nullopt;
  }
  JailOfFaction jail;
  jail.marker = factionLookup.ToGlobalId(data.prisonMarker);
  jail.evidenceChest =
    data.evidenceChest ? factionLookup.ToGlobalId(data.evidenceChest) : 0;
  jail.belongingsChest = data.playerBelongingsChest
    ? factionLookup.ToGlobalId(data.playerBelongingsChest)
    : 0;

  const auto markerLookup = browser.LookupById(jail.marker);
  const auto* marker = espm::Convert<espm::REFR>(markerLookup.rec);
  if (!marker) {
    return std::nullopt;
  }
  const auto markerData = marker->GetData(cache);
  if (!markerData.loc || !markerData.teleport ||
      markerData.teleport->destinationDoor == 0) {
    return std::nullopt;
  }
  jail.markerWorldOrCell =
    LocationalDataUtils::GetWorldOrCell(browser, markerLookup);
  jail.markerPos = LocationalDataUtils::GetPos(markerData.loc);
  jail.markerRot = LocationalDataUtils::GetRot(markerData.loc);

  // the landing: the teleport's point beside its destination door, in that
  // door's cell (MpObjectReference::TeleportDestination's reading)
  const auto doorLookup = browser.LookupById(
    markerLookup.ToGlobalId(markerData.teleport->destinationDoor));
  if (!espm::Convert<espm::REFR>(doorLookup.rec)) {
    return std::nullopt;
  }
  jail.landingWorldOrCell =
    LocationalDataUtils::GetWorldOrCell(browser, doorLookup);
  const auto landingRec = browser.LookupById(jail.landingWorldOrCell).rec;
  jail.landingInterior =
    landingRec && landingRec->GetType() == espm::CELL::kType;
  static const auto kPi = std::acos(-1.f);
  const auto& teleport = *markerData.teleport;
  jail.landingPos = { teleport.pos[0], teleport.pos[1], teleport.pos[2] };
  jail.landingRot = { teleport.rotRadians[0] / kPi * 180.f,
                      teleport.rotRadians[1] / kPi * 180.f,
                      teleport.rotRadians[2] / kPi * 180.f };

  // the release's spot: the engine's release (40661, called by
  // ServePrisonTime 40657 and by PayFine 40659's queued goToJail) reads the
  // marker's door (Whiterun's WhiterunPrisonMarker 0x267e4, in the jail) and
  // that door's own XTEL, which lands outside beside the marker (0x267e5:
  // (27064.6, 599.0, -1753.4) in WhiterunWorld, 166 units above the marker's
  // own spot), in the cell or world of the door that XTEL names; its move
  // (40744) raises the point 10 units and clamps it to the land outdoors.
  // The server sends the XTEL point itself, as the engine's release fills
  // it, and the player's own move raises it; the marker's spot when the door
  // teleports nowhere
  jail.releaseWorldOrCell = jail.markerWorldOrCell;
  jail.releasePos = jail.markerPos;
  jail.releaseRot = jail.markerRot;
  const auto* door = espm::Convert<espm::REFR>(doorLookup.rec);
  const auto doorData = door->GetData(cache);
  if (doorData.teleport && doorData.teleport->destinationDoor != 0) {
    const auto outLookup = browser.LookupById(
      doorLookup.ToGlobalId(doorData.teleport->destinationDoor));
    if (espm::Convert<espm::REFR>(outLookup.rec)) {
      const auto& out = *doorData.teleport;
      jail.releaseWorldOrCell =
        LocationalDataUtils::GetWorldOrCell(browser, outLookup);
      jail.releasePos = { out.pos[0], out.pos[1], out.pos[2] };
      jail.releaseRot = { out.rotRadians[0] / kPi * 180.f,
                          out.rotRadians[1] / kPi * 180.f,
                          out.rotRadians[2] / kPi * 180.f };
    }
  }

  // the jail outfit's items as the record lists them (BeggarOutfit 0x28b60:
  // ClothesBeggarRobes 0x13105 and ClothesBeggarBoots 0x13106)
  if (data.jailOutfit != 0) {
    const auto outfitLookup =
      browser.LookupById(factionLookup.ToGlobalId(data.jailOutfit));
    if (const auto* otft = espm::Convert<espm::OTFT>(outfitLookup.rec)) {
      const auto items = otft->GetData(cache);
      for (uint32_t i = 0; i < items.count; ++i) {
        jail.outfit.push_back(outfitLookup.ToGlobalId(items.formIds[i]));
      }
    }
  }
  return jail;
}

namespace {
// whether `actor` stands inside its jail's landing interior cell, by the
// cell its record holds it in
bool InJailCell(MpActor& actor, const PartOne::JailOfFaction& jail,
                const EspmFileList& files)
{
  try {
    return jail.landingInterior &&
      actor.GetCellOrWorld().ToFormId(files) == jail.landingWorldOrCell;
  } catch (const std::exception&) {
    return false;
  }
}
}

void PartOne::NoteJailDeath(MpActor& actor)
{
  if (!actor.IsCreatedAsPlayer()) {
    return;
  }
  const auto record = actor.GetCrimeRecord();
  const auto jail = record.jail
    ? JailOf(record.jail->faction.ToFormId(worldState.espmFiles))
    : std::nullopt;
  if (!jail) {
    pImpl->jailDeaths.erase(actor.GetFormId());
    return;
  }
  pImpl->jailDeaths[actor.GetFormId()] =
    InJailCell(actor, *jail, worldState.espmFiles);
}

std::optional<LocationalData> PartOne::JailRespawnPoint(MpActor& actor)
{
  if (!actor.IsCreatedAsPlayer()) {
    return std::nullopt;
  }
  const auto record = actor.GetCrimeRecord();
  if (!record.jail) {
    return std::nullopt;
  }
  const auto& files = worldState.espmFiles;
  const auto faction = record.jail->faction.ToFormId(files);
  const auto jail = JailOf(faction);
  if (!jail) {
    return std::nullopt;
  }
  // the cell at the death, as noted then; the record's cell for a death this
  // process did not see
  const auto noted = pImpl->jailDeaths.find(actor.GetFormId());
  const bool inJail = noted != pImpl->jailDeaths.end()
    ? noted->second
    : InJailCell(actor, *jail, files);
  if (!inJail) {
    spdlog::info("[verb:jail] {:x} stands again serving its term by {:x}, "
                 "killed outside its jail's cell {:x}: where any player "
                 "respawns, the term kept",
                 actor.GetFormId(), faction, jail->landingWorldOrCell);
    return std::nullopt;
  }
  spdlog::info("[verb:jail] {:x} stands again serving its term by {:x}, "
               "killed in its jail's cell: at its jail's landing in {:x}, "
               "the term kept",
               actor.GetFormId(), faction, jail->landingWorldOrCell);
  return LocationalData{ jail->landingPos, jail->landingRot,
                         FormDesc::FromFormId(jail->landingWorldOrCell,
                                              files) };
}

void PartOne::OnJailRespawn(MpActor& prisoner)
{
  const auto record = prisoner.GetCrimeRecord();
  const auto jail = record.jail
    ? JailOf(record.jail->faction.ToFormId(worldState.espmFiles))
    : std::nullopt;
  if (!jail) {
    return;
  }
  StopFightsWith(prisoner, "its respawn in its jail's cell");
  // the escaping mark its engine set at the cell door (SetEscaping(1, 0),
  // 40660) cleared as the engine's own StopCombatAndAlarmOnActor (41340)
  // clears it, SetEscaping(0, 0): a prisoner standing again in its cell is
  // serving its term
  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    noArgs;
  SpSnippet("TESModPlatform", "ClearPlayerEscaping", noArgs, 0)
    .Serve(&prisoner);
  UndoPlayerRelationsSinceArrest(prisoner);
  if (jail->landingInterior) {
    ResetJailDoors(jail->landingWorldOrCell, "its prisoner's respawn there");
  }
}

void PartOne::StopFightsWith(MpActor& prisoner, const char* why)
{
  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    noArgs;
  SpSnippet stop("Actor", "StopCombatAlarm", noArgs, prisoner.GetFormId());
  size_t told = 0;
  for (size_t i = 0, n = serverState.maxConnectedId; i <= n; ++i) {
    if (MpActor* player =
          serverState.ActorByUser(static_cast<Networking::UserId>(i))) {
      stop.Serve(player);
      ++told;
    }
  }
  spdlog::info("[verb:jail] {:x}, {}: {} game(s) told Actor.StopCombatAlarm "
               "on it, as the engine's arrest runs it on the prisoner's own "
               "(41340)",
               prisoner.GetFormId(), why, told);
}

std::vector<uint32_t> PartOne::JailDoorsOf(uint32_t cell)
{
  if (!HasEspm() || cell == 0) {
    return {};
  }
  if (const auto it = pImpl->jailDoors.find(cell);
      it != pImpl->jailDoors.end()) {
    return it->second;
  }
  auto& doors = pImpl->jailDoors[cell];
  auto& browser = GetEspm().GetBrowser();
  auto& cache = worldState.GetEspmCache();
  // an interior cell's references are indexed by the 4096-unit square of
  // their position (espm Browser's cellOrWorldChildren); a jail's lie within
  // a few squares of its origin
  constexpr int16_t kReach = 8;
  std::set<uint32_t> seen;
  for (size_t i = 0; i < worldState.espmFiles.size(); ++i) {
    const auto* combMapping = browser.GetCombMapping(i);
    const auto* rawMapping = browser.GetRawMapping(i);
    if (!combMapping || !rawMapping) {
      continue;
    }
    const uint32_t mappedCell = espm::utils::GetMappedId(cell, *rawMapping);
    for (int16_t x = -kReach; x <= kReach; ++x) {
      for (int16_t y = -kReach; y <= kReach; ++y) {
        const auto records = browser.GetRecordsAtPos(mappedCell, x, y);
        if (i >= records.size() || !records[i]) {
          continue;
        }
        for (const auto* rec : *records[i]) {
          const auto* refr = espm::Convert<espm::REFR>(rec);
          if (!refr) {
            continue;
          }
          const uint32_t id =
            espm::utils::GetMappedId(rec->GetId(), *combMapping);
          if (!seen.insert(id).second) {
            continue;
          }
          const auto lookup = browser.LookupById(id);
          const auto* winning = espm::Convert<espm::REFR>(lookup.rec);
          if (!winning) {
            continue;
          }
          const auto data = winning->GetData(cache);
          const auto* base =
            browser.LookupById(lookup.ToGlobalId(data.baseId)).rec;
          if (!base || !(base->GetType() == "DOOR") || data.teleport) {
            continue;
          }
          doors.push_back(id);
        }
      }
    }
  }
  std::sort(doors.begin(), doors.end());
  spdlog::info("[verb:jail] the jail cell {:x}'s {} door(s) that lead "
               "nowhere, read from the files: {}",
               cell, doors.size(),
               fmt::format("{:x}", fmt::join(doors, ", ")));
  return doors;
}

size_t PartOne::ResetJailDoors(uint32_t cell, const char* why)
{
  size_t changed = 0;
  std::vector<std::string> done;
  for (const uint32_t id : JailDoorsOf(cell)) {
    const auto& form = worldState.LookupFormById(id);
    MpObjectReference* door = form ? form->AsObjectReference() : nullptr;
    if (!door) {
      continue;
    }
    const bool open = door->IsOpen();
    const bool recorded = door->LockRecorded();
    // the door's animation graph as an owner's record last gave it: a
    // grant serves it to the cell's next host ahead of the cell, whose
    // engine restores it, so an open door's graph swings the shut door open
    // again there; the game files hold none
    auto script = door->GetScriptState();
    const bool graph = script && script->graph.has_value();
    if (!open && !recorded && !graph) {
      continue;
    }
    if (open) {
      door->SetOpen(false);
    }
    if (recorded) {
      door->ReturnLockToFiles();
    }
    if (graph) {
      script->graph.reset();
      door->SetScriptState(std::move(script));
    }
    ++changed;
    done.push_back(fmt::format("{:x}{}{}{}", id, open ? " shut" : "",
                               recorded ? " relocked" : "",
                               graph ? " its graph dropped" : ""));
  }
  spdlog::info("[verb:jail] the jail cell {:x}'s doors at {}: {} returned to "
               "the game files' ({})",
               cell, why, changed, fmt::join(done, ", "));
  return changed;
}

void PartOne::ServePlayerRelations(MpActor& player)
{
  size_t served = 0;
  for (const auto& relation : player.GetPlayerRelations()) {
    const auto write = WorldFormIds(worldState, relation.write);
    const auto [cls, fn] = WorldFormNative(relation.write.call);
    if (!write || !cls) {
      continue;
    }
    SpSnippet(cls, fn, WorldFormArgs(*write), write->form).Serve(&player);
    ++served;
  }
  if (served > 0) {
    spdlog::info("[verb:scripts] {:x}'s {} own relation(s) to the players' "
                 "faction served to its own game",
                 player.GetFormId(), served);
  }
}

void PartOne::UndoPlayerRelationsSinceArrest(MpActor& player)
{
  const auto record = player.GetCrimeRecord();
  if (!record.jail) {
    return;
  }
  const double arrestedAt = record.jail->releaseAt - record.jail->days;
  const auto relations = player.GetPlayerRelations();
  std::vector<skymp::rules::PlayerRelationEntry> kept;
  for (const auto& relation : relations) {
    kept.push_back({ WorldFormIds(worldState, relation.write)
                       .value_or(skymp::rules::WorldFormWrite{}),
                     relation.day });
  }
  const auto undo = skymp::rules::player_relation_undo(
    rust::Slice<const skymp::rules::PlayerRelationEntry>(kept.data(),
                                                         kept.size()),
    arrestedAt);
  if (undo.drops.empty()) {
    return;
  }
  const std::set<uint32_t> drops(undo.drops.begin(), undo.drops.end());
  std::vector<MpChangeFormREFR::PlayerRelation> next;
  for (size_t i = 0; i < relations.size(); ++i) {
    if (drops.count(static_cast<uint32_t>(i)) == 0) {
      next.push_back(relations[i]);
    }
  }
  player.SetPlayerRelations(std::move(next));
  for (const auto& run : undo.runs) {
    const auto [cls, fn] = WorldFormNative(run.call);
    if (cls) {
      SpSnippet(cls, fn, WorldFormArgs(run), run.form).Serve(&player);
    }
  }
  // a pair no write from before the arrest is about: the game files'
  // relation, each way (FACT XNAM; none reads as neutral, 0)
  for (const auto& pair : undo.files) {
    for (const auto& [self, other] : { std::pair{ pair.form, pair.other },
                                       std::pair{ pair.other, pair.form } }) {
      skymp::rules::WorldFormWrite reaction{};
      reaction.form = self;
      reaction.call = 3;
      reaction.other = other;
      reaction.value = FilesReaction(self, other);
      SpSnippet("Faction", "SetReaction", WorldFormArgs(reaction), self)
        .Serve(&player);
    }
  }
  spdlog::info("[verb:scripts] {:x}'s {} own relation write(s) since its "
               "arrest at day {:.3f} undone on its own game: {} write(s) "
               "from before it run again, {} pair(s) given the game files' "
               "relation",
               player.GetFormId(), drops.size(), arrestedAt, undo.runs.size(),
               undo.files.size());
}

int32_t PartOne::FilesReaction(uint32_t faction, uint32_t other)
{
  if (!HasEspm()) {
    return 0;
  }
  const auto lookup = GetEspm().GetBrowser().LookupById(faction);
  const auto* fact = espm::Convert<espm::FACT>(lookup.rec);
  if (!fact) {
    return 0;
  }
  for (const auto& relation :
       fact->GetData(worldState.GetEspmCache()).interfactionRelations) {
    if (lookup.ToGlobalId(relation.factionFormId) == other) {
      return static_cast<int32_t>(relation.combat);
    }
  }
  return 0;
}

PartOne::ArrestCheck PartOne::OnArrest(
  MpActor& prisoner, uint32_t faction, uint32_t days,
  const std::vector<std::pair<uint32_t, int32_t>>& outfit)
{
  const auto jail = JailOf(faction);
  if (!jail) {
    spdlog::warn("[verb:jail] E_ARREST_NO_JAIL: {:x} reported an arrest by "
                 "{:x}, which names no jail marker that teleports; refused",
                 prisoner.GetFormId(), faction);
    return ArrestCheck::NoJail;
  }
  if (days == 0 || days > kMaxJailDays) {
    spdlog::warn("[verb:jail] E_ARREST_SENTENCE: {:x} reported an arrest by "
                 "{:x} for {} days, outside 1 to {}; refused",
                 prisoner.GetFormId(), faction, days, kMaxJailDays);
    return ArrestCheck::BadSentence;
  }
  const auto& files = worldState.espmFiles;
  const auto record = prisoner.GetCrimeRecord();
  if (record.jail && record.jail->faction.ToFormId(files) == faction) {
    spdlog::info("[verb:jail] {:x} reported an arrest by {:x} while its term "
                 "there runs; the term kept",
                 prisoner.GetFormId(), faction);
    return ArrestCheck::AlreadyJailed;
  }
  if (record.jail) {
    // the engine holds one prison faction, the later arrest's (GoToPrison,
    // fn 40655): the earlier hold's term ends, its belongings left in that
    // hold's chest
    spdlog::info("[verb:jail] {:x} reported an arrest by {:x} while its term "
                 "by {} runs; the earlier term ends, its belongings left in "
                 "its hold's chest",
                 prisoner.GetFormId(), faction,
                 record.jail->faction.ToString());
  }

  const float now =
    worldState.gameTime ? worldState.gameTime().daysPassed : 0.f;
  JailTerm term;
  term.faction = FormDesc::FromFormId(faction, files);
  term.days = days;
  term.releaseAt = static_cast<double>(now) + days;
  prisoner.SetJailTerm(term);

  // the engine's move into the jail is the prisoner's own game's, recorded
  // as any move its game makes, so no jump is permitted here
  MpActor::ArrestWindow window;
  window.evidenceChest = jail->evidenceChest;
  window.belongingsChest = jail->belongingsChest;
  window.outfit = jail->outfit;
  window.jailCell = jail->landingInterior ? jail->landingWorldOrCell : 0;
  window.until = std::chrono::steady_clock::now() + kArrestWindow;
  prisoner.OpenArrestWindow(std::move(window));

  spdlog::info("[verb:jail] {:x} arrested by {:x} for {} days: released at "
               "day {:.3f} of the shared clock (now {:.3f}); its game's move "
               "to {:x}, its strip into {:x} or {:x} taken for {} s",
               prisoner.GetFormId(), faction, days, term.releaseAt, now,
               jail->landingWorldOrCell, jail->evidenceChest,
               jail->belongingsChest, kArrestWindow.count());
  AddArrestOutfit(prisoner, faction, jail->outfit, outfit,
                  jail->belongingsChest != 0);
  TellJailTerm(prisoner);
  // the engine's arrest stops every fight with the prisoner on its own game
  // (41340); every other game is told the same
  StopFightsWith(prisoner, "its arrest");
  // the cell's forced reset the arrest marks (40656) runs on the prisoner's
  // game; its doors go back for every game, whichever game hosts the cell
  if (jail->landingInterior) {
    ResetJailDoors(jail->landingWorldOrCell, "an arrest into it");
  }
  return ArrestCheck::Recorded;
}

namespace {
// how many of a base one dressing in a faction's jail outfit gives
// (InitOutfitItems over the JOUT, 16155): one of an item the JOUT names, at
// most one roll's worth of what a leveled list it names rolls, 0 for a base
// no part of it
uint32_t JailOutfitGives(const espm::CombineBrowser& browser,
                         const std::vector<uint32_t>& jout, uint32_t item)
{
  uint32_t most = 0;
  for (uint32_t form : jout) {
    if (form == item) {
      most = std::max<uint32_t>(most, 1);
      continue;
    }
    const auto lookup = browser.LookupById(form);
    most = std::max(most, LeveledListUtils::MostOf(browser, lookup, item));
  }
  return most;
}

// the Lockpick, Skyrim.esm MISC 0xa: the arrest's strip (40746) adds one to
// the prisoner after its move into the faction's belongings chest, through
// the engine's inventory add (16053), which raises no container event
constexpr uint32_t kStripLockpick = 0xa;

// how many of a base the strip itself gives the prisoner after its move into
// the belongings chest (40746): one lockpick, none of any other base
uint32_t StripGives(uint32_t item)
{
  return item == kStripLockpick ? 1 : 0;
}
}

void PartOne::AddArrestOutfit(
  MpActor& prisoner, uint32_t faction, const std::vector<uint32_t>& jout,
  const std::vector<std::pair<uint32_t, int32_t>>& outfit, bool strips)
{
  // the jail outfit the prisoner's engine put on it (InitOutfitItems over
  // the faction's JOUT, 16155): one of each item the JOUT names, or of what a
  // leveled list it names rolled, at most one roll's worth of that base; and,
  // for a faction whose strip moves into a belongings chest, the strip's own
  // add (StripGives), counted by the report as a gain when the prisoner
  // carried none of that base
  const auto& browser = GetEspm().GetBrowser();
  for (const auto& [item, count] : outfit) {
    const uint32_t dressed = JailOutfitGives(browser, jout, item);
    const uint32_t given = strips ? StripGives(item) : 0;
    const uint32_t most = dressed + given;
    if (count <= 0 || most == 0 || static_cast<uint32_t>(count) > most) {
      spdlog::warn("[verb:jail] E_ARREST_OUTFIT: {:x}'s arrest by {:x} "
                   "reports {} of {:x} as its arrest's gain, which the "
                   "faction's JOUT and its strip give {} of; not added",
                   prisoner.GetFormId(), faction, count, item, most);
      continue;
    }
    prisoner.AddItem(item, static_cast<uint32_t>(count));
    if (dressed == 0) {
      spdlog::info("[verb:jail] {:x} keeps {} of {:x}, which its arrest's "
                   "strip gave it after its move into the belongings chest; "
                   "added to the record",
                   prisoner.GetFormId(), count, item);
      continue;
    }
    spdlog::info("[verb:jail] {:x} wears {} of {:x}, its arrest's jail "
                 "outfit, which its engine made; added to the record",
                 prisoner.GetFormId(), count, item);
  }
}

namespace {
// the count of a stack equal to the entry in every extra but the count
// (Inventory::Entry::EqualExceptCount, the record's own matching rule)
uint32_t CountExact(const Inventory& inventory, const Inventory::Entry& entry)
{
  uint32_t n = 0;
  for (const auto& e : inventory.entries) {
    if (e.EqualExceptCount(entry)) {
      n += e.count;
    }
  }
  return n;
}
}

namespace {
// the record's own stacks a strip's or a confiscation's put of the entry
// takes, worn or not (the engine unequips as it strips; the report carries
// no worn flag): the stacks equal to it first, then, for an entry with an
// owner, the same stacks with none (the stolen mark the record never heard:
// Inventory::RecordedCopyOf), taken as far as the put goes; none when the
// record cannot cover it (conservation, R0)
std::optional<std::vector<Inventory::Entry>> StrippedStacks(
  const Inventory& inventory, const Inventory::Entry& entry)
{
  std::vector<Inventory::Entry> removals;
  uint32_t remaining = entry.count;
  const auto takeMatching = [&](const Inventory::Entry& wanted) {
    for (const auto& stack : inventory.entries) {
      Inventory::Entry probe = wanted;
      probe.SetWorn(stack.GetWorn());
      if (remaining == 0 || !probe.EqualExceptCount(stack)) {
        continue;
      }
      Inventory::Entry take = stack;
      take.count = std::min(stack.count, remaining);
      remaining -= take.count;
      removals.push_back(take);
    }
  };
  takeMatching(entry);
  if (remaining > 0 && entry.ownerId) {
    Inventory::Entry unowned = entry;
    unowned.ownerId.reset();
    takeMatching(unowned);
  }
  if (remaining > 0) {
    return std::nullopt;
  }
  return removals;
}
}

uint32_t PartOne::CrimeFactionOfEvidenceChest(uint32_t container)
{
  if (!HasEspm()) {
    return 0;
  }
  if (!pImpl->evidenceChests) {
    auto& chests = pImpl->evidenceChests.emplace();
    auto& browser = GetEspm().GetBrowser();
    auto& cache = worldState.GetEspmCache();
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
        const auto data = fact->GetData(cache);
        if (data.evidenceChest == 0) {
          continue;
        }
        chests[espm::utils::GetMappedId(data.evidenceChest, *mapping)] =
          espm::utils::GetMappedId(rec->GetId(), *mapping);
      }
    }
    spdlog::info("[verb:jail] {} crime faction evidence chest(s) read from "
                 "the load order's FACT records",
                 chests.size());
  }
  const auto it = pImpl->evidenceChests->find(container);
  return it == pImpl->evidenceChests->end() ? 0 : it->second;
}

uint32_t PartOne::CrimeFactionOfBelongingsChest(uint32_t container)
{
  if (!HasEspm()) {
    return 0;
  }
  if (!pImpl->belongingsChests) {
    auto& chests = pImpl->belongingsChests.emplace();
    auto& browser = GetEspm().GetBrowser();
    auto& cache = worldState.GetEspmCache();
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
        const auto data = fact->GetData(cache);
        if (data.playerBelongingsChest == 0) {
          continue;
        }
        chests[espm::utils::GetMappedId(data.playerBelongingsChest,
                                        *mapping)] =
          espm::utils::GetMappedId(rec->GetId(), *mapping);
      }
    }
    spdlog::info("[verb:jail] {} crime faction belongings chest(s) read from "
                 "the load order's FACT records",
                 chests.size());
  }
  const auto it = pImpl->belongingsChests->find(container);
  return it == pImpl->belongingsChests->end() ? 0 : it->second;
}

std::optional<Inventory> PartOne::BelongingsChestView(
  const MpObjectReference& container, const MpActor& viewer)
{
  const uint32_t hold = CrimeFactionOfBelongingsChest(container.GetFormId());
  if (hold == 0) {
    return std::nullopt;
  }
  // the viewer's own stacks in this chest, by every hold whose chest it is
  // (OnJailChestTake's match)
  std::vector<Inventory::Entry> own;
  for (const auto& held : viewer.GetCrimeRecord().belongings) {
    const auto jail = JailOf(held.faction.ToFormId(worldState.espmFiles));
    if (jail && jail->belongingsChest == container.GetFormId()) {
      own.insert(own.end(), held.entries.entries.begin(),
                 held.entries.entries.end());
    }
  }
  // each recorded row's part that is the viewer's own named by the player's
  // base, as far as its own count goes; every other part with no owner named
  // by the hold's crime faction, the chest's to steal (a stack with no owner
  // reads as free to the engine's steal test); a row with a stolen mark
  // stays as recorded
  Inventory view;
  std::vector<Inventory::Entry> named;
  for (Inventory::Entry row : container.GetInventory().entries) {
    for (auto& mine : own) {
      if (row.count == 0) {
        break;
      }
      if (row.ownerId || mine.count == 0 || !mine.EqualExceptCount(row)) {
        continue;
      }
      Inventory::Entry ownRow = row;
      ownRow.count = std::min(row.count, mine.count);
      ownRow.ownerId = Inventory::ExtraData::kOwnPlayer;
      row.count -= ownRow.count;
      mine.count -= ownRow.count;
      named.push_back(ownRow);
    }
    if (row.count > 0) {
      if (!row.ownerId) {
        row.ownerId = hold;
      }
      view.entries.push_back(row);
    }
  }
  view.AddItems(named);
  return view;
}

bool PartOne::OnConfiscation(MpActor& player, MpObjectReference& chest,
                             const Inventory::Entry& entry)
{
  if (!entry.ownerId || entry.count == 0) {
    return false;
  }
  const auto removals = StrippedStacks(player.GetInventory(), entry);
  if (!removals) {
    spdlog::warn("[verb:jail] E_CONFISCATION_NOT_HELD: {:x}'s game puts {} "
                 "of {:x} (owner {:x}) into the evidence chest {:x}, more "
                 "than its record holds; not moved",
                 player.GetFormId(), entry.count, entry.baseId, *entry.ownerId,
                 chest.GetFormId());
    return false;
  }
  Inventory::Entry laid = entry;
  laid.SetWorn(Inventory::Worn::None);
  player.RemoveItems(*removals);
  chest.AddItems({ laid });
  spdlog::info("[verb:jail] {:x}'s game confiscates {} of {:x} (owner {:x}) "
               "into the evidence chest {:x} of {:x}",
               player.GetFormId(), entry.count, entry.baseId, *entry.ownerId,
               chest.GetFormId(),
               CrimeFactionOfEvidenceChest(chest.GetFormId()));
  return true;
}

bool PartOne::OnArrestStripPut(MpActor& prisoner, MpObjectReference& chest,
                               const Inventory::Entry& entry)
{
  const auto* window = prisoner.GetArrestWindow();
  if (!window || window->belongingsChest == 0 || entry.count == 0 ||
      !prisoner.GetCrimeRecord().jail) {
    return false;
  }
  // the chest is the one the engine moved the stack to (its walk, 16120,
  // took each owned stack into the stolen goods chest, its move, 16121, the
  // rest into the belongings chest), as the stack's own container event named
  // it; conservation (R0): only what the record holds moves; a put it cannot
  // cover is said and not sent back to the prisoner's game, whose engine
  // made its strip already
  const auto removals = StrippedStacks(prisoner.GetInventory(), entry);
  if (!removals) {
    spdlog::warn("[verb:jail] E_ARREST_STRIP_NOT_HELD: {:x}'s strip puts {} "
                 "of {:x} into {:x}, more than its record holds; not moved",
                 prisoner.GetFormId(), entry.count, entry.baseId,
                 chest.GetFormId());
    return false;
  }
  Inventory::Entry laid = entry;
  laid.SetWorn(Inventory::Worn::None);
  const uint32_t belongingsChest = window->belongingsChest;
  const std::vector<uint32_t> jout = window->outfit;
  prisoner.RemoveItems(*removals);
  chest.AddItems({ laid });
  // The engine dresses the prisoner in the faction's jail outfit after its
  // strip (InitOutfitItems over the JOUT, 16155), and the strip itself adds
  // its own after its move into the belongings chest (StripGives, 40746). A
  // strip that took a stack of such a base (a piece an earlier term put on,
  // the lockpicks the prisoner carried) leaves the record short of what the
  // engine added back, which the game's own arrest report cannot count: its
  // gains net the strip's loss and the add of one base to a loss. The record
  // keeps what one dressing and the strip give of that base
  const uint32_t dressed = jout.empty() || !HasEspm()
    ? 0
    : JailOutfitGives(GetEspm().GetBrowser(), jout, entry.baseId);
  const uint32_t gives = dressed + StripGives(entry.baseId);
  const uint32_t held = prisoner.GetInventory().GetItemCount(entry.baseId);
  if (gives > held) {
    prisoner.AddItem(entry.baseId, gives - held);
    if (dressed > 0) {
      spdlog::info("[verb:jail] {:x} wears {} of {:x} again, its arrest's "
                   "jail outfit, which its engine put back after its strip "
                   "took an earlier piece; added to the record",
                   prisoner.GetFormId(), gives - held, entry.baseId);
    } else {
      spdlog::info("[verb:jail] {:x} keeps {} of {:x}, which its arrest's "
                   "strip gave it after it moved the ones it carried; added "
                   "to the record",
                   prisoner.GetFormId(), gives - held, entry.baseId);
    }
  }
  if (chest.GetFormId() != belongingsChest) {
    spdlog::info("[verb:jail] {:x}'s strip: {} of {:x}{} into the stolen "
                 "goods chest {:x}",
                 prisoner.GetFormId(), entry.count, entry.baseId,
                 entry.ownerId ? fmt::format(" (owner {:x})", *entry.ownerId)
                               : std::string(),
                 chest.GetFormId());
    return true;
  }
  prisoner.AddJailBelonging(laid);
  spdlog::info("[verb:jail] {:x}'s strip: {} of {:x}{} into its belongings "
               "{:x}",
               prisoner.GetFormId(), entry.count, entry.baseId,
               entry.ownerId ? fmt::format(" (owner {:x})", *entry.ownerId)
                             : std::string(),
               chest.GetFormId());
  return true;
}

bool PartOne::OnCrimeGold(MpActor& player, uint32_t faction, uint32_t violent,
                          uint32_t nonViolent,
                          std::optional<uint32_t> paidGold)
{
  if (!HasEspm() ||
      !espm::Convert<espm::FACT>(
        GetEspm().GetBrowser().LookupById(faction).rec)) {
    spdlog::warn("[verb:jail] E_CRIME_GOLD_FACTION: {:x} reported crime gold "
                 "for {:x}, which is no faction; refused",
                 player.GetFormId(), faction);
    return false;
  }
  const auto factionDesc = FormDesc::FromFormId(faction, worldState.espmFiles);
  // The engine's fine (PayFine) removes the player's gold with no
  // destination container, so nothing else tells the record. The payment is
  // judged against the bounty recorded before this report sets the new one:
  // a fine pays the whole bounty and a bribe part of it, so the gold is at
  // most the bounty and at most what the record holds. An accepted payment
  // leaves the record and is never handed back; a refused one changes
  // nothing but the bounty
  if (paidGold) {
    // Skyrim.esm's MISC Gold001
    constexpr uint32_t kGold001 = 0x0000000f;
    const auto record = player.GetCrimeRecord();
    const CrimeGold* held = record.Find(factionDesc);
    const uint64_t bounty =
      held ? static_cast<uint64_t>(held->violent) + held->nonViolent : 0;
    const uint32_t goldHeld = player.GetInventory().GetItemCount(kGold001);
    if (*paidGold > bounty || *paidGold > goldHeld) {
      spdlog::warn("[verb:jail] E_FINE_GOLD: {:x} reports {} gold paid to "
                   "{:x}, whose recorded bounty is {} and record holds {} "
                   "gold; refused",
                   player.GetFormId(), *paidGold, faction, bounty, goldHeld);
    } else {
      player.RemoveItem(kGold001, *paidGold, nullptr);
      spdlog::info("[verb:jail] {:x} pays {} gold to {:x} (its bounty there "
                   "{}): the gold leaves the record",
                   player.GetFormId(), *paidGold, faction, bounty);
    }
  }
  const bool changed = player.SetCrimeGold(factionDesc, violent, nonViolent);
  if (changed) {
    spdlog::info("[verb:jail] {:x}'s bounty in {:x}: {} violent, {} "
                 "non-violent",
                 player.GetFormId(), faction, violent, nonViolent);
  }
  return changed;
}

namespace {
void TellCrimeGold(MpActor& player, uint32_t faction, uint32_t violent,
                   uint32_t nonViolent)
{
  using Arg = std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>;
  const std::vector<Arg> nonViolentArgs{ static_cast<double>(nonViolent) };
  const std::vector<Arg> violentArgs{ static_cast<double>(violent) };
  SpSnippet("Faction", "SetCrimeGold", nonViolentArgs, faction)
    .Execute(&player, SpSnippetMode::kNoReturnResult);
  SpSnippet("Faction", "SetCrimeGoldViolent", violentArgs, faction)
    .Execute(&player, SpSnippetMode::kNoReturnResult);
}
}

bool PartOne::OnJailEscape(MpActor& prisoner, uint32_t faction)
{
  const auto record = prisoner.GetCrimeRecord();
  const auto& files = worldState.espmFiles;
  if (!record.jail || record.jail->faction.ToFormId(files) != faction) {
    spdlog::warn("[verb:jail] E_ESCAPE_NO_TERM: {:x}'s game reports an escape "
                 "from {:x}, where its record holds no term{}; nothing ended",
                 prisoner.GetFormId(), faction,
                 record.jail ? fmt::format(" (its term is {}'s)",
                                           record.jail->faction.ToString())
                             : std::string());
    return false;
  }
  const auto jail = JailOf(faction);
  const float now =
    worldState.gameTime ? worldState.gameTime().daysPassed : 0.f;
  prisoner.SetJailTerm(std::nullopt);
  pImpl->jailServedTold.erase(prisoner.GetFormId());
  spdlog::info(
    "[verb:jail] {:x} escaped {:x}'s jail by its own game's "
    "escape at day {:.3f} (its end was {:.3f}): the term ended, its "
    "belongings left in {:x}",
    prisoner.GetFormId(), faction, now, record.jail->releaseAt,
    jail ? jail->belongingsChest : 0);
  return true;
}

const std::vector<uint32_t>& PartOne::CrimeFactions()
{
  static const std::vector<uint32_t> kNone;
  if (!HasEspm()) {
    return kNone;
  }
  if (!pImpl->crimeFactions) {
    auto& factions = pImpl->crimeFactions.emplace();
    auto& browser = GetEspm().GetBrowser();
    auto& cache = worldState.GetEspmCache();
    constexpr auto kTrackCrime =
      static_cast<uint32_t>(espm::FACT::Flags::TrackCrime);
    // each faction as its winning record has it (a later file's override
    // may set the flag or clear it)
    for (const auto& lookup : browser.GetDistinctRecordsByType("FACT")) {
      const auto* fact = espm::Convert<espm::FACT>(lookup.rec);
      if (fact &&
          (static_cast<uint32_t>(fact->GetData(cache).flags) & kTrackCrime)) {
        factions.push_back(lookup.ToGlobalId(lookup.rec->GetId()));
      }
    }
    spdlog::info("[verb:jail] {} crime faction(s) read from the load order's "
                 "FACT records (their Track Crime flag)",
                 factions.size());
  }
  return *pImpl->crimeFactions;
}

PartOne::CrimeCleared PartOne::ClearCrime(MpActor& player)
{
  CrimeCleared cleared;
  const auto record = player.GetCrimeRecord();
  const auto& files = worldState.espmFiles;

  // each faction told its zero bounty once, both kinds (TellCrimeGold): the
  // record's holds first, each cleared on the record after its tell, then
  // every crime faction, a bounty on the record or none, since the game can
  // hold one the record does not
  std::vector<uint32_t> told;
  std::unordered_set<uint32_t> seen;
  const auto tell = [&](uint32_t faction) {
    if (faction != 0 && seen.insert(faction).second) {
      TellCrimeGold(player, faction, 0, 0);
      told.push_back(faction);
    }
  };
  for (const auto& gold : record.crimeGold) {
    tell(gold.faction.ToFormId(files));
    player.SetCrimeGold(gold.faction, 0, 0);
    ++cleared.bounties;
  }
  for (uint32_t faction : CrimeFactions()) {
    tell(faction);
  }
  // and no faction told holds the player as its enemy
  using Arg = std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>;
  const std::vector<Arg> notEnemy{ false };
  for (uint32_t faction : told) {
    SpSnippet("Faction", "SetPlayerEnemy", notEnemy, faction)
      .Execute(&player, SpSnippetMode::kNoReturnResult);
  }
  cleared.factionsTold = told.size();

  // the term ends on the record as an escape ends it (OnJailEscape), its
  // belongings left in the hold's chest, and the game is told it cleared,
  // where its engine's own clear runs; told with no term too, since the
  // game can hold a prisoner's state the record does not
  if (record.jail) {
    cleared.term = record.jail->faction.ToFormId(files);
    player.SetJailTerm(std::nullopt);
  }
  pImpl->jailServedTold.erase(player.GetFormId());
  JailTermMessage word;
  word.faction = cleared.term.value_or(0);
  word.cleared = true;
  player.SendToUser(word, true);

  spdlog::info("[verb:jail] {:x}'s crime state cleared: {} recorded "
               "bounty(ies) cleared, {} faction(s) told a zero bounty and no "
               "enemy, {}; its game told its term cleared",
               player.GetFormId(), cleared.bounties, cleared.factionsTold,
               cleared.term ? fmt::format("the term by {:x} ended, its "
                                          "belongings left in its hold's "
                                          "chest",
                                          *cleared.term)
                            : std::string("no term stood"));
  return cleared;
}

bool PartOne::TellJailTerm(MpActor& prisoner)
{
  const auto record = prisoner.GetCrimeRecord();
  if (!record.jail) {
    return false;
  }
  const float now =
    worldState.gameTime ? worldState.gameTime().daysPassed : 0.f;
  JailTermMessage word;
  word.faction = record.jail->faction.ToFormId(worldState.espmFiles);
  word.releaseAt = static_cast<float>(record.jail->releaseAt);
  word.served = static_cast<double>(now) >= record.jail->releaseAt;
  prisoner.SendToUser(word, true);
  if (word.served) {
    pImpl->jailServedTold.insert(prisoner.GetFormId());
  }
  spdlog::info("[verb:jail] {:x} told its term by {:x}: ends at day {:.3f} "
               "of the shared clock (now {:.3f}){}",
               prisoner.GetFormId(), word.faction, record.jail->releaseAt, now,
               word.served ? ", served: its game releases it" : "");
  return true;
}

void PartOne::TellJailTermAtLogin(MpActor& prisoner)
{
  pImpl->jailServedTold.erase(prisoner.GetFormId());
  if (!ReleaseIfServed(prisoner)) {
    TellJailTerm(prisoner);
  }
}

void PartOne::OnJailChestTake(MpActor& taker,
                              const MpObjectReference& container,
                              const Inventory::Entry& taken)
{
  const uint32_t faction =
    CrimeFactionOfBelongingsChest(container.GetFormId());
  if (faction == 0 || taken.count == 0) {
    return;
  }
  // the engine's take from the chest marks the taken stack with the chest's
  // owner (16059, kSteal), the hold's crime faction (what 267e8 m:c1c1cc5f);
  // the strip put the stack unmarked, so the mark is no part of whose it was
  Inventory::Entry stack = taken;
  if (stack.ownerId == faction) {
    stack.ownerId.reset();
  }
  // the hold whose chest this is that the player owns stacks in, a term
  // standing or not (an escape ends the term, not the ownership)
  const auto heldHere = [&](const MpActor& actor) -> std::optional<FormDesc> {
    for (const auto& held : actor.GetCrimeRecord().belongings) {
      const auto jail = JailOf(held.faction.ToFormId(worldState.espmFiles));
      if (jail && jail->belongingsChest == container.GetFormId() &&
          !held.entries.IsEmpty()) {
        return held.faction;
      }
    }
    return std::nullopt;
  };
  // the taker's own first, then the stacks of every other player whose
  // belongings this chest keeps, the serving prisoners' earliest term first
  // and then the others': a take by a player whose stack it was not makes
  // the stack the taker's, and its owner's release gives back only what is
  // still its own
  uint32_t left = taken.count;
  const auto takeOff = [&](MpActor& owner, const FormDesc& hold) {
    Inventory::Entry part = stack;
    part.count = left;
    const uint32_t off = owner.TakeJailBelonging(hold, part);
    left -= off;
    return off;
  };
  if (const auto hold = heldHere(taker)) {
    const uint32_t off = takeOff(taker, *hold);
    spdlog::info("[verb:jail] {:x} takes {} of {:x} back from its belongings "
                 "chest {:x}: {} off its own belongings",
                 taker.GetFormId(), taken.count, taken.baseId,
                 container.GetFormId(), off);
    // its own back is its own again: the part off its own belongings
    // lands with no mark, whatever mark its engine's take reported (the
    // chest's owner's, 16059 with kSteal), so no guard's walk (16120)
    // takes it for stolen; its game's apply lays the record's unmarked
    // stack once the take's hold lapses (the client's keepOwners)
    if (off > 0 && taken.ownerId) {
      Inventory::Entry marked = taken;
      marked.count = off;
      Inventory::Entry plain = stack;
      plain.ownerId.reset();
      plain.count = off;
      try {
        taker.RemoveItems({ marked });
        taker.AddItems({ plain });
        spdlog::info("[verb:jail] {:x}'s own {} of {:x} from {:x} recorded "
                     "with no mark (its take reported owner {:x})",
                     taker.GetFormId(), off, taken.baseId,
                     container.GetFormId(), *taken.ownerId);
      } catch (std::exception& e) {
        spdlog::warn("[verb:jail] {:x}'s own {} of {:x} from {:x} keeps its "
                     "take's mark ({})",
                     taker.GetFormId(), off, taken.baseId,
                     container.GetFormId(), e.what());
      }
    }
  }
  if (left == 0) {
    return;
  }
  std::vector<std::pair<MpActor*, FormDesc>> holders;
  for (uint32_t id : worldState.LoadedFormIds(0xff)) {
    auto& form = worldState.LookupFormById(id);
    MpActor* actor = form ? form->AsActor() : nullptr;
    if (!actor || actor == &taker) {
      continue;
    }
    if (const auto hold = heldHere(*actor)) {
      holders.emplace_back(actor, *hold);
    }
  }
  const auto termStart = [](const MpActor& actor) {
    const auto& term = actor.GetCrimeRecord().jail;
    return term ? term->releaseAt - term->days
                : std::numeric_limits<double>::infinity();
  };
  std::stable_sort(holders.begin(), holders.end(),
                   [&](const auto& a, const auto& b) {
                     return termStart(*a.first) < termStart(*b.first);
                   });
  for (auto& [holder, hold] : holders) {
    if (left == 0) {
      break;
    }
    const uint32_t off = takeOff(*holder, hold);
    if (off > 0) {
      spdlog::info("[verb:jail] {:x} takes {} of {:x} from {:x}'s belongings "
                   "in {:x}: the taker's now, off its prisoner's belongings",
                   taker.GetFormId(), off, taken.baseId, holder->GetFormId(),
                   container.GetFormId());
    }
  }
}

size_t PartOne::GiveBackBelongings(MpActor& prisoner, const JailTerm& term,
                                   const std::optional<JailOfFaction>& jail)
{
  // the prisoner's own belongings in the hold's chest, each the exact stack
  // a strip put (its extras included), whichever term's strip put it (an
  // escape ends a term, not the ownership), from the chest's record as far
  // as it still holds it (another's take leaves less; another prisoner's
  // things of the same base and extras are indistinguishable from its own,
  // the chest being one); what the chest no longer holds is the prisoner's
  // no more
  size_t returned = 0;
  if (!jail || jail->belongingsChest == 0) {
    return returned;
  }
  auto& form = worldState.LookupFormById(jail->belongingsChest);
  MpObjectReference* chest = form ? form->AsObjectReference() : nullptr;
  if (!chest) {
    return returned;
  }
  const auto record = prisoner.GetCrimeRecord();
  const Inventory* held = record.BelongingsIn(term.faction);
  if (!held) {
    return returned;
  }
  const std::vector<Inventory::Entry> entries = held->entries;
  prisoner.DropJailBelongings(term.faction);
  for (const auto& entry : entries) {
    const uint32_t count =
      std::min(CountExact(chest->GetInventory(), entry), entry.count);
    if (count == 0) {
      continue;
    }
    Inventory::Entry back = entry;
    back.count = count;
    try {
      chest->RemoveItems({ back }, &prisoner);
      returned += count;
    } catch (std::exception& e) {
      spdlog::warn("[verb:jail] {:x}'s release: {} of {:x} not given "
                   "back ({})",
                   prisoner.GetFormId(), count, entry.baseId, e.what());
    }
  }
  return returned;
}

size_t PartOne::ApplyJailSkillPenalty(MpActor& prisoner,
                                      const FormDesc& faction)
{
  const auto crime = prisoner.GetCrimeRecord();
  const CrimeGold* held = crime.Find(faction);
  const uint64_t bounty =
    held ? static_cast<uint64_t>(held->violent) + held->nonViolent : 0;
  if (!pImpl->levelingEnabled || bounty == 0) {
    return 0;
  }
  auto record = prisoner.GetActorValueRecord();
  if (!record) {
    spdlog::info("[verb:jail] {:x}'s served term by {} costs no skill "
                 "progress: no actor values record yet",
                 prisoner.GetFormId(), faction.ToString());
    return 0;
  }
  const auto [skills, character] = LevelingStanding(*record);
  const rust::Slice<const skymp::rules::LevelingSkill> slice(skills.data(),
                                                             skills.size());
  const auto outcome = pImpl->leveling->apply_jail_penalty(
    slice, character,
    static_cast<uint32_t>(std::min<uint64_t>(bounty, UINT32_MAX)));
  std::string zeroed;
  size_t zeroedCount = 0;
  for (const auto& s : outcome.skills) {
    const uint8_t index = static_cast<uint8_t>(s.skill_av - kFirstSkillAv);
    auto it = std::find_if(
      record->skills.begin(), record->skills.end(),
      [&](const ActorValueRecord::Skill& r) { return r.skill == index; });
    if (it != record->skills.end() && it->xp > 0.f && s.xp == 0.f) {
      zeroed += fmt::format("{}{} ({:.1f})", zeroed.empty() ? "" : ", ",
                            s.skill_av, it->xp);
      ++zeroedCount;
      it->xp = 0.f;
    }
  }
  // the bounty the serve's passes spent is the hold's no more, as the
  // engine's release clears it after its serve (40661): a later served tell
  // (a login before the release) finds none and costs nothing
  prisoner.SetCrimeGold(faction, 0, 0);
  if (zeroedCount > 0) {
    prisoner.SetActorValueRecord(*record);
    prisoner.SendActorValueRecord();
  }
  spdlog::info("[verb:jail] {:x}'s served term by {}: the bounty of {} costs "
               "the skill progress of {} skill(s){}{} (fn 41568's rule, "
               "fCrimeGoldSkillPenaltyMult), no level dropping; the hold's "
               "bounty cleared on the record",
               prisoner.GetFormId(), faction.ToString(), bounty, zeroedCount,
               zeroed.empty() ? "" : ": ", zeroed);
  return zeroedCount;
}

bool PartOne::EscapeIfOut(MpActor& prisoner)
{
  const auto record = prisoner.GetCrimeRecord();
  const uint32_t id = prisoner.GetFormId();
  if (!record.jail) {
    pImpl->jailSeen.erase(id);
    return false;
  }
  const auto& files = worldState.espmFiles;
  const uint32_t faction = record.jail->faction.ToFormId(files);
  const auto jail = JailOf(faction);
  if (!jail || !jail->landingInterior) {
    return false;
  }
  const uint32_t here = prisoner.GetCellOrWorld().ToFormId(files);
  if (here == jail->landingWorldOrCell) {
    pImpl->jailSeen.insert(id);
    return false;
  }
  const float now =
    worldState.gameTime ? worldState.gameTime().daysPassed : 0.f;
  if (!pImpl->jailSeen.count(id) || prisoner.IsDead() ||
      static_cast<double>(now) >= record.jail->releaseAt) {
    return false;
  }
  pImpl->jailSeen.erase(id);
  prisoner.SetJailTerm(std::nullopt);
  pImpl->jailServedTold.erase(id);
  JailTermMessage word;
  word.faction = faction;
  word.cleared = true;
  prisoner.SendToUser(word, true);
  spdlog::info(
    "[verb:jail] {:x} left its jail's cell {:x} for {:x} at day "
    "{:.3f}, its term by {:x} ending at {:.3f}: an escape; the term "
    "ended, its belongings left in {:x}, its game told its term "
    "cleared",
    id, jail->landingWorldOrCell, here, now, faction, record.jail->releaseAt,
    jail->belongingsChest);
  return true;
}

bool PartOne::ReleaseIfServed(MpActor& prisoner)
{
  const auto record = prisoner.GetCrimeRecord();
  if (!record.jail) {
    return false;
  }
  const float now =
    worldState.gameTime ? worldState.gameTime().daysPassed : 0.f;
  if (static_cast<double>(now) < record.jail->releaseAt) {
    return false;
  }
  const auto& files = worldState.espmFiles;
  const JailTerm term = *record.jail;
  const uint32_t faction = term.faction.ToFormId(files);
  const auto jail = JailOf(faction);
  const uint32_t here = prisoner.GetCellOrWorld().ToFormId(files);

  // still in the jail's cell: the release is the prisoner's own game's (the
  // engine's, out to the far side of the jail's door), started by telling
  // it the term is served, once; the server moves nothing, so no placement
  // of its own races the game's
  if (jail && here == jail->landingWorldOrCell) {
    if (pImpl->jailServedTold.count(prisoner.GetFormId())) {
      return false;
    }
    ApplyJailSkillPenalty(prisoner, term.faction);
    return TellJailTerm(prisoner);
  }

  // out of the cell after the end, its own game's release made: the term
  // ends on the record, its own belongings back from the chest, the hold's
  // bounty cleared (its engine's release cleared its own), the prisoner
  // where its game put it
  prisoner.SetJailTerm(std::nullopt);
  pImpl->jailServedTold.erase(prisoner.GetFormId());
  const size_t returned = GiveBackBelongings(prisoner, term, jail);
  prisoner.SetCrimeGold(term.faction, 0, 0);
  spdlog::info("[verb:jail] {:x} released by {:x} at day {:.3f} (its "
               "sentence of {} days ended at {:.3f}), its own game's move "
               "out to {:x} at ({:.0f}, {:.0f}, {:.0f}): {} of its item(s) "
               "given back, the hold's bounty cleared",
               prisoner.GetFormId(), faction, now, term.days, term.releaseAt,
               here, prisoner.GetPos().x, prisoner.GetPos().y,
               prisoner.GetPos().z, returned);
  return true;
}

size_t PartOne::TellCrimeRecord(MpActor& player)
{
  const auto record = player.GetCrimeRecord();
  const float now =
    worldState.gameTime ? worldState.gameTime().daysPassed : 0.f;
  // a served term's hold is cleared by the prisoner's own game's release
  // (the engine's fine path), and a bounty told after that release would
  // put it back: the term is told at once and the bounties a tick later, so
  // a game whose spawn had settled could release between them. The served
  // hold's bounty is never told; the record keeps it until the release ends
  // the term (ReleaseIfServed)
  const bool served =
    record.jail && static_cast<double>(now) >= record.jail->releaseAt;
  size_t told = 0;
  for (const auto& gold : record.crimeGold) {
    const uint32_t faction = gold.faction.ToFormId(worldState.espmFiles);
    if (served && gold.faction == record.jail->faction) {
      spdlog::info("[verb:jail] {:x}'s bounty in {:x} not told at its "
                   "login: its term there is served, and its own game's "
                   "release clears it",
                   player.GetFormId(), faction);
      continue;
    }
    TellCrimeGold(player, faction, gold.violent, gold.nonViolent);
    ++told;
  }
  return told;
}

void PartOne::TickJailsEverySecond()
{
  const auto now = std::chrono::steady_clock::now();
  if (now - pImpl->lastJailsTick < std::chrono::seconds(1)) {
    return;
  }
  pImpl->lastJailsTick = now;
  for (size_t i = 0, n = serverState.maxConnectedId; i <= n; ++i) {
    const auto user = static_cast<Networking::UserId>(i);
    if (!serverState.IsConnected(user)) {
      continue;
    }
    MpActor* actor = serverState.ActorByUser(user);
    // a player still loading is told its term at its first movement
    // instead (ActionListener::OnUpdateMovement's login pass), never before
    // its game is in the world
    if (!actor || actor->IsMapMarkersPending() ||
        !actor->GetCrimeRecord().jail) {
      continue;
    }
    try {
      if (!EscapeIfOut(*actor)) {
        ReleaseIfServed(*actor);
      }
    } catch (std::exception& e) {
      // a faction or a chest the load order no longer holds (FormDesc's
      // ToFormId throws): said, and the world's own tick goes on
      spdlog::error("[verb:jail] {:x}'s term not checked: {}",
                    actor->GetFormId(), e.what());
    }
  }
}
