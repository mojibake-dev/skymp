#pragma once
#include "AnimationSystem.h"
#include "FormDesc.h"
#include "GamemodeApi.h"
#include "HitData.h"
#include "MpActor.h"
#include "MpChangeForms.h"
#include "NiPoint3.h"
#include "PartOneListener.h"
#include "RaceOverlay.h"
#include "ServedLookProp.h"
#include "ServerState.h"
#include "SpellCastData.h"
#include "WorldState.h"
#include "libespm/Loader.h"
#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <save_storages/ISaveStorage.h>
#include <set>
#include <simdjson.h>
#include <spdlog/logger.h>
#include <unordered_map>

namespace skymp::rules {
struct RestSettings;    // wire-bridge's (ADR-020), opaque here
struct Fights;          // wire-bridge's (ADR-023), opaque here
struct BondBreak;       // wire-bridge's (wire-rules bonds), opaque here
struct CellHost;        // wire-bridge's (ADR-035), opaque here
struct HostDecision;    // wire-bridge's (ADR-035), opaque here
struct PlacementRow;    // wire-bridge's (wire-rules placements), opaque
                        // here
struct ScriptCalls;     // wire-bridge's (ADR-068), opaque here
struct ScriptStates;    // wire-bridge's (ADR-068 rung 3), opaque here
struct TriggerEntries;  // wire-bridge's (ADR-068 triggers), opaque here
struct QuestRuns;       // wire-bridge's (ADR-068 rung 5), opaque here
struct ScriptVariables; // wire-bridge's (ADR-068 rung 5), opaque here
struct PlayerOverlays;  // wire-bridge's (ADR-068 rung 5), opaque here
struct CreatedRefs;     // wire-bridge's (ADR-073), opaque here
                        // here
}

using ProfileId = int32_t;
class ActionListener;
class MessageSerializer;

class PartOneSendTargetWrapper : public Networking::ISendTarget
{
public:
  explicit PartOneSendTargetWrapper(
    Networking::ISendTarget& underlyingSendTarget_);

  void Send(Networking::UserId targetUserId, Networking::PacketData data,
            size_t length, bool reliable) override;

  void Send(Networking::UserId targetUserId, const IMessageBase& message,
            bool reliable);

private:
  Networking::ISendTarget& underlyingSendTarget;
};

class PartOne
{
public:
  struct Message
  {
    nlohmann::json j;
    std::shared_ptr<IMessageBase> message;
    Networking::UserId userId = Networking::InvalidUserId;
    bool reliable = false;
  };

  using Listener = PartOneListener;

  PartOne(Networking::ISendTarget* sendTarget = nullptr);
  PartOne(std::shared_ptr<Listener> listener,
          Networking::ISendTarget* sendTarget = nullptr);
  ~PartOne();

  void SetSendTarget(Networking::ISendTarget* sendTarget);
  void AddListener(std::shared_ptr<Listener> listener);
  bool IsConnected(Networking::UserId userId) const;
  void Tick();
  FormCallbacks CreateFormCallbacks();
  ActionListener& GetActionListener();
  const std::vector<std::shared_ptr<Listener>>& GetListeners() const;
  std::vector<Message>& Messages();

  // API
  uint32_t CreateActor(uint32_t formId, const NiPoint3& pos, float angleZ,
                       uint32_t cellOrWorld, ProfileId profileId = -1);
  void SetUserActor(Networking::UserId userId, uint32_t actorFormId);
  uint32_t GetUserActor(Networking::UserId userId);
  std::string GetUserGuid(Networking::UserId userId);
  Networking::UserId GetUserByActor(uint32_t formId);
  void DestroyActor(uint32_t actorFormId);
  void SetRaceMenuOpen(uint32_t formId, bool open);
  void SendCustomPacket(Networking::UserId userId,
                        const std::string& jContent);
  std::string GetActorName(uint32_t actorFormId);
  NiPoint3 GetActorPos(uint32_t actorFormId);
  uint32_t GetActorCellOrWorld(uint32_t actorFormId);
  const std::set<uint32_t>& GetActorsByProfileId(ProfileId profileId);
  void SetEnabled(uint32_t actorFormId, bool enabled);

  using OnActorStreamIn = std::function<void(const MpActor& emitter,
                                             const MpObjectReference& listener,
                                             CreateActorMessage& message)>;
  void SetOnActorStreamIn(OnActorStreamIn callback);

  void AttachEspm(espm::Loader* espm);
  // the records flushed at a stop (the Node
  // entry's SIGTERM and SIGINT handlers call it before the exit); true when
  // the save storage drained within the budget
  bool FlushSaves(std::chrono::milliseconds budget);
  void AttachSaveStorage(
    std::shared_ptr<
      Viet::ISaveStorage<MpChangeForm, FormDesc, std::vector<FormDesc>>>
      saveStorage);
  espm::Loader& GetEspm() const;
  bool HasEspm() const;
  void AttachLogger(std::shared_ptr<spdlog::logger> logger);
  spdlog::logger& GetLogger();

  static void HandlePacket(void* partOneInstance, Networking::UserId userId,
                           Networking::PacketType packetType,
                           Networking::PacketData data, size_t length);

  WorldState worldState;
  ServerState serverState;
  AnimationSystem animationSystem;

  PartOneSendTargetWrapper& GetSendTarget() const;

  // Charge a player's actor a move of `ground` units over the ground; true
  // when its budget covers it
  bool SpendMovementBudget(uint32_t actorFormId, float ground);

  // COC: let a player's actor make one
  // jump into a cell the server named, within a minute: an interior cell,
  // or an exterior one by its worldspace and grid square
  void PermitJump(uint32_t actorFormId, uint32_t cellId);
  void PermitJump(uint32_t actorFormId, uint32_t worldId, int16_t gridX,
                  int16_t gridY);

  // What a move the bounds refuse (another cell, or a jump) means for the
  // actor's permitted jump; the rule is Rust's (wire-rules movement)
  enum class JumpCheck
  {
    NoPermit, // none: judged as any other move
    Landed,   // the jump: it passes, once
    Waiting   // one waits and this is not it: dropped, no snap back
  };
  JumpCheck CheckJump(uint32_t actorFormId, uint32_t cellOrWorld, float x,
                      float y);

  // arrivals: the server moved a player's
  // actor itself (MpActor::Teleport), to (x, y) in cellOrWorld; until its game
  // reports from there, or ten seconds pass, its reports from elsewhere were
  // sent before the move. CheckArrival judges any report against that.
  void ExpectArrival(uint32_t actorFormId, uint32_t cellOrWorld, float x,
                     float y);
  // hold an actor where the server put it for
  // holdMs; a report from elsewhere meanwhile is sent back (the mod's own
  // swap script moving the caster a second time)
  void PinArrival(uint32_t actorFormId, uint32_t cellOrWorld,
                  const NiPoint3& at, float radius, uint64_t holdMs);
  bool PinnedAway(uint32_t actorFormId, uint32_t cellOrWorld,
                  const NiPoint3& at);
  JumpCheck CheckArrival(uint32_t actorFormId, uint32_t cellOrWorld, float x,
                         float y);

  // the spells server-settings.json's
  // `castTeleports` names as teleports (a JSON list, "[]" for none; a bad
  // entry stops the server here, named), each spell's reach (negative for a
  // spell the server names no teleport; 0 for a return to where it was
  // cast), its wait (ms, 0 when unnamed) and
  // whether its cast is relayed, and the one jump a player's actor may make
  // after casting one: to within `reach` of `from`, where it stood, in
  // cellOrWorld, for `waitMs`; CheckCastJump judges a move the bounds refuse
  // against it (Landed or NoPermit; the rule is Rust's)
  void SetCastTeleportSettings(const std::string& castTeleportsJson);

  // the globals server-settings.json's
  // `playerGlobals` names (a JSON list of FormDescs, "[]" for none; a bad
  // entry stops the server here, named), kept per player. Watch: their form
  // ids in this load order (one whose plugin is not loaded left out).
  // CheckPlayerGlobals: 0 taken, else the rule's refusal (wire-rules
  // player_globals). AtLogin: the record's values still listed. Merge: the
  // latest value wins.
  void SetPlayerGlobalsSettings(const std::string& playerGlobalsJson);
  std::vector<uint32_t> PlayerGlobalsWatch() const;
  uint8_t CheckPlayerGlobals(const std::vector<PlayerGlobal>& report) const;
  std::vector<PlayerGlobal> PlayerGlobalsAtLogin(
    const std::vector<PlayerGlobal>& record) const;
  // the recorded globals at
  // or past their settings' killAt, the server's word that the player dies
  std::vector<PlayerGlobal> LethalPlayerGlobals(
    const std::vector<PlayerGlobal>& record) const;
  static std::vector<PlayerGlobal> MergePlayerGlobals(
    const std::vector<PlayerGlobal>& record,
    const std::vector<PlayerGlobal>& report);

  // ADR-056: the quests whose
  // stages are the world's, server-settings.json's `sharedQuests`: a JSON
  // list of FormDescs ("[]" for none) is mode list, the object {"mode":
  // "all", "denied": [FormDescs], "allowed": [FormDescs]} mode all; a bad
  // entry or shape stops the server here, named (ADR-068 rung 5, read
  // 4: `allowed` is a retired key, read, said once and ignored).
  // SharedQuestsMode: 0 list, 1 all, as the wire carries it.
  // CheckSharedQuest: 0 the world's, else the rule's refusal (wire-rules
  // quest_stages: 1 unlisted in mode list, 2 denied in mode all, 3 a
  // player-class quest while the quest scope acts). Listed: what the login
  // names as FormDescs, settings order (the list in mode list less the
  // player class; in mode all the denied quests, then the player class).
  // AtLogin: the world's recorded stages of quests still the
  // world's, ascending per quest. DoneAlready: the world's record holds the
  // stage. Merge: the record with the stage added once, ascending within
  // its quest (unchanged when the record is full). RecordFull: the record
  // is at the rule's cap (wire-rules quest_stages QUEST_RECORD_CAP, 4096
  // pairs), so a new stage is refused (E_QUEST_FULL).
  void SetSharedQuestsSettings(const std::string& sharedQuestsJson);
  uint8_t SharedQuestsMode() const;
  uint8_t CheckSharedQuest(const FormDesc& quest) const;
  std::vector<FormDesc> SharedQuestsListed() const;
  std::vector<QuestStageDone> SharedQuestsAtLogin();
  bool QuestStageDoneAlready(const QuestStageDone& done);
  std::vector<QuestStageDone> MergeQuestStage(const QuestStageDone& done);

  // the permit, M5: the races the
  // race menu offers only to listed profiles, from server-settings.json's
  // `restrictedRaces` ({"<shortid>:<plugin>": [profile ids]}). The table is
  // the world's (WorldState::restrictedRaces), resolved against the load
  // order when a race is judged or a player's own CreateActor is written,
  // since the settings are read before the game files load
  void SetRestrictedRacesSettings(const std::string& restrictedRacesJson);
  bool QuestRecordFull();
  // The world's journal: a server-made reference at kWorldJournalRefId (far
  // above WorldState::GenerateFormId's walk up from 0xff000000) whose change
  // form carries the world's quest stages, so the record saves and loads
  // with the world's other server-made references: WorldState::
  // LoadChangeForm recreates any reference above 0xff000000 from its
  // record's baseDesc and applies the record whole. Made at the first call.
  // GetQuestStages: the world's stages, empty when none. SetQuestStages:
  // false when unchanged.
  static constexpr uint32_t kWorldJournalRefId = 0xffffff00u;
  MpObjectReference& WorldJournal();
  std::vector<QuestStageDone> GetQuestStages();
  bool SetQuestStages(std::vector<QuestStageDone> stages);

  // ADR-068 rung 4 (amendment B, read 8; the rung's read of
  // the state rows, section 1(c), the created half): an alias
  // that creates its reference in another alias's inventory (QUST ALCO, ALCA
  // "in") puts one item in that container when its quest fills, which no
  // seat reports, so the server adds it, R0 from the game files: the
  // container resolved by the target alias's forced reference (ALFR) or
  // unique actor (ALUA), each item added once (the journal's aliasFills
  // marks), so a take, a second load or a restart never adds it again
  // (MS13's GoldenClaw 0x39647 and ArvelsJournal 0x39654 in Arvel 0x39655).
  // AddCreatedItems: a game-file reference just attached (WorldState's
  // onAttach), for a start-game-enabled quest's creation, or one whose quest
  // has a recorded stage. AddCreatedItemsOfQuest: a quest's first recorded
  // stage, for its creations' containers already attached. Each returns the
  // items added.
  size_t AddCreatedItems(MpObjectReference& container);
  size_t AddCreatedItemsOfQuest(uint32_t questId);
  std::vector<MpChangeFormREFR::AliasFill> GetAliasFills();
  bool SetAliasFills(std::vector<MpChangeFormREFR::AliasFill> fills);

  // ADR-068 rung 4 (WorldGlobal 80; amendment B): the world's globals
  // the world streamer's game reports, on the journal; the streamer elected
  // from what ADR-066 decision 6 has built (wire-rules world_streamer: past
  // a player's first movement report, not stale, not dead, the lowest id at
  // each election) and told by its stream word (WorldGlobal with `stream`
  // true; false to the seat whose stream ends), every send at once.
  // WorldStreamerMoved: a player's movement report (its first makes it
  // eligible). JudgeWorldGlobalReport: the streamer's epoch first, 0
  // Current, 1 StaleEpoch, 2 FutureEpoch, 3 NotOwner. WorldStreamer: the
  // streamer now and the epoch.
  // The switch is server-settings.json's `worldGlobals` (false, the
  // default: nobody is elected, no stream word goes out and no record is
  // served, the games' globals stay each seat's own as before).
  void SetWorldGlobalsEnabled(bool on);
  bool WorldGlobalsEnabled() const;
  void WorldStreamerMoved(MpActor& actor);
  uint8_t JudgeWorldGlobalReport(uint32_t sender, uint32_t epoch) const;
  std::pair<uint32_t, uint32_t> WorldStreamer() const;
  std::vector<PlayerGlobal> GetWorldGlobals();
  bool SetWorldGlobals(std::vector<PlayerGlobal> globals);

  // A script's writes to forms nobody owns (a faction's relation to
  // another faction, an actor base's essential flag; wire-rules
  // world_forms), the ones that still stand in their order, on the world's
  // journal: kept across a restart and served to every login. A read makes
  // no journal; a write returns false when nothing changed.
  std::vector<MpChangeFormREFR::WorldFormWrite> GetWorldForms();
  bool SetWorldForms(std::vector<MpChangeFormREFR::WorldFormWrite> writes);

  // A cell's reset is its host's engine's (ADR-063): the server only
  // remembers the Calendar hour at which each cell's last host left it, on
  // the world's journal, and the first grant after it carries the hour once
  // (HostGrant's leftHour); the new host's game hands it to its engine as
  // the cell's detach time and the engine's own reset pass decides. A read
  // makes no journal. NoteCellLeft stamps the clock's hour for a cell that
  // went unhosted; TakeCellLeftHour answers the kept hour for a grant and
  // forgets it, none for a cell with no hour kept.
  std::vector<MpChangeFormREFR::CellLeftHour> GetCellLeftHours();
  void NoteCellLeft(uint32_t cell);
  std::optional<uint32_t> TakeCellLeftHour(uint32_t cell);

  // ADR-073 step 4's S6: a world quest's map markers, the ones its
  // scripts revealed (ObjectReference.AddToMap's record), on the journal
  // beside its stages, so every player is shown them at its login beside its
  // own and a restart keeps them; a read makes no journal (GetAliasFills says
  // why), the first write does. Recording one again keeps the wider travel
  // flag and returns whether anything changed; setting the list, false when
  // unchanged. A stopgap until step 1's quest record holds the quest's own
  // markers
  std::vector<MapMarker> GetWorldMapMarkers();
  bool SetWorldMapMarkers(std::vector<MapMarker> markers);
  bool RecordWorldMapMarker(const FormDesc& refr, bool canTravel);

  // ADR-068 rung 5: the world's quest runs (QuestStage 57's words)
  // and the
  // world's condition-read script variables (ScriptVariables 81's world
  // keys), on the journal beside its stages; a read makes no journal
  // (GetAliasFills says why), the first write does
  std::vector<MpChangeFormREFR::QuestRun> GetQuestRuns();
  bool SetQuestRuns(std::vector<MpChangeFormREFR::QuestRun> runs);
  std::vector<MpChangeFormREFR::ScriptVariable> GetScriptVariables();
  bool SetScriptVariables(
    std::vector<MpChangeFormREFR::ScriptVariable> variables);

  // ADR-068 rung 5 (the derivation whole): the quest scope, from
  // server-settings.json's `questScope` ("off", the default, measures;
  // "derived" acts), `playerQuests` (the census's list half) and
  // `playerStartedQuests` (its started half, a quest named
  // there is the player's whatever its aliases), each as its
  // value's JSON text; `conditionVariables`, the condition-read keys; and the
  // census's per-quest companions as JSON maps keyed by the
  // quest's "<hex id>:<plugin>": `playerQuestGlobals` (to the GLOBs its
  // scripts write, composed into the player globals, so WorldGlobal refuses
  // them), `playerQuestVariables` (to its scripts' scalar variables as
  // "<script>::<var>", their own keys) and `playerQuestCallers` (keyed by
  // a world quest instead: to its stages whose fragment calls a player-class
  // quest's script, relayed served). A bad
  // value stops the server here, named. With the game files every QUST is
  // classed (wire-rules quest_scope over its aliases) and the measurement
  // logged; while the scope acts the class is composed into the shared
  // quests, the player globals and the script variables (each with the two
  // names of the quest's game-time registration). Every setter recomposes,
  // as AttachEspm does.
  void SetQuestScopeSettings(const std::string& modeJson,
                             const std::string& playerQuestsJson,
                             const std::string& playerStartedQuestsJson);
  void SetScriptVariablesSettings(const std::string& conditionVariablesJson);
  void SetPlayerQuestSettings(const std::string& globalsJson,
                              const std::string& variablesJson,
                              const std::string& callersJson);
  // ADR-068 rung 5: server-settings.json's `questStoryInstances`, its value's
  // JSON text
  // ("seat", the default, or "world"); a bad value stops the server here,
  // named. With the game files every quest the Story Manager starts on an
  // event (its QUST ENAM) with an alias its conditions pick goes to
  // wire-rules quest_runs, whose judge keeps such a quest's runs and stages
  // per seat under "seat" (its Code::Instance, a plain line in OnQuestStage)
  // and whose login serves none of its runs; an instance whose aliases are
  // all fixed is judged by its cause. One line counts the quests read
  void SetQuestStoryInstancesSettings(const std::string& settingJson);
  // server-settings.json's
  // `questPlayerAliasCause`, its value's JSON
  // text ("seat", the default, or "world"); a bad value
  // stops the server here, named. Under "seat" a report whose world cause a
  // player alias's event roots (the root's function one of wire-rules
  // quest_runs' PLAYER_ALIAS_EVENTS, its script one the index below marks)
  // is judged with the seat's own cause (OnQuestStage)
  void SetQuestPlayerAliasCauseSettings(const std::string& settingJson);
  bool QuestPlayerAliasCauseSeat() const;
  // whether the script class `script` (compared without case) rides
  // at least one QUST alias of the game files and every alias it rides, over
  // every quest, is the player's (wire-rules quest_scope::is_players over the
  // quest's aliases); false without the game files. Indexed at AttachEspm
  bool ScriptRidesPlayerAliasesOnly(const std::string& script) const;
  // the Story Manager quest nodes naming the quest, "<editor id> <hex id>"
  // (the first, and how many more), empty for none or without the game
  // files: the nodes the line keeping such a quest's run to its seat names
  std::string StoryNodesOf(const FormDesc& quest);
  // the aliases of a Story Manager instance's cast its conditions pick, by
  // name, ", " between them: empty for an instance whose aliases are all
  // fixed, a quest the Story Manager starts on no event, or without the game
  // files (ADR-073 decision 14: a picked alias keeps the instance's runs and
  // stages to each seat)
  std::string StoryPickedOf(const FormDesc& quest);
  // the quests the class marks the player's, measured in either mode; and
  // the ones composed in (empty while the scope does not act)
  const std::vector<FormDesc>& QuestScopeMarked() const;
  const std::vector<FormDesc>& PlayerClassQuests() const;
  // a stage of a world quest whose fragment calls a player-class
  // quest's script is relayed served (applied as a load), so only its
  // acting seat runs it; false while the scope does not act
  bool IsServedStage(const FormDesc& quest, uint16_t stage) const;
  // the rules' state (wire-rules quest_runs' churn counter and held quests,
  // script_variables' keys, player_own's overlays), for the handlers
  skymp::rules::QuestRuns& GetQuestRunRules();
  skymp::rules::ScriptVariables& GetScriptVariableRules();
  skymp::rules::PlayerOverlays& GetPlayerOverlays();
  // the quests a login starts ahead of the stages and stops behind them, in
  // the run record's order, each still the world's and not held; a quest
  // recorded stopped whose stages the login replays is among the starts too
  // (its served start names its start-up stages)
  std::pair<std::vector<FormDesc>, std::vector<FormDesc>> QuestRunsAtLogin();
  // the race overlay `actorId` wears beyond its record, as its
  // figure's CreateActor and UpdateAppearance carry it; none while it wears
  // its record
  std::optional<RaceOverlay> PlayerOverlayOf(uint32_t actorId) const;

  // ADR-068 rung 5 (the R1 bound of a player's own rows, wire-rules
  // player_own): one QUST or MGEF of the game
  // files that attaches a script class (its VMAD, libespm's
  // RecordHeader::GetScriptData, the winning record of each form; a QUST's
  // alias scripts too, each the quest's attachment), with what
  // its properties name: an Object property's form, each element of an
  // ObjectArray one's, and a FormList's entries in order beside it
  // (FLST::GetData); and for an MGEF the SPELs whose effects carry it
  // (SPEL::GetData). Indexed once per set of game files at AttachEspm, by
  // the class's name without case
  struct ScriptAttachment
  {
    struct Named
    {
      uint32_t form = 0;
      std::vector<uint32_t> members;
    };
    uint32_t form = 0;            // the QUST's or MGEF's id in the load order
    bool quest = false;           // a QUST's attachment, else an MGEF's
    std::vector<uint32_t> spells; // an MGEF's: the SPELs carrying it
    std::vector<Named> named;     // each form once, in the VMAD's order
  };
  // the attachments of `scriptClass`, none for a class no QUST or MGEF
  // attaches or without the game files
  const std::vector<ScriptAttachment>& ScriptAttachmentsOf(
    const std::string& scriptClass) const;
  // ADR-073 step 4's S6: a script call's cause, by the
  // game files' attachment of its calling script's class (wire-rules
  // natives::Cause): one QUST, INFO or SCEN of the game files whose VMAD
  // attaches the class (libespm's RecordHeader::GetScriptData, the winning
  // record of each form), with its quest: a QUST's own, an INFO's its
  // topic's (the DIAL of its TOPIC_CHILDREN group, QNAM), a SCEN's its PNAM.
  // Indexed once per set of game files at AttachEspm, by the class's name
  // without case; none for a class no such record attaches or without the
  // game files. The class is never read by its name's prefix (QF, TIF, SF)
  struct ScriptCause
  {
    uint8_t kind = 0;   // natives::Cause: 1 a quest, 2 a topic info, 3 a scene
    uint32_t form = 0;  // the QUST's, INFO's or SCEN's id in the load order
    uint32_t quest = 0; // its quest's id in the load order, 0 for none
  };
  const std::vector<ScriptCause>& ScriptCausesOf(
    const std::string& scriptClass) const;
  // whether a cause's quest is live as the server holds it: an attachment
  // the R1 bound counts (QuestAttachmentLive: a player-class quest, or one
  // the journal records running or staged), or a Start Game Enabled quest of
  // the game files (its DNAM main flags) the journal records no stop of
  bool QuestCauseLive(uint32_t questId);
  // whether a QUST attachment counts for the bound: the quest scope classes
  // the quest a player's (PlayerClassQuests, while the scope acts) or the
  // world's journal records it running (questRuns) or staged (questStages)
  bool QuestAttachmentLive(uint32_t questId);
  // ChangeHeadPart, the seventh own row: whether `race` may
  // wear head part `part`, its HDPT's valid-race FormList (RNAM, libespm
  // HDPT::Data::validRaces) holding the race; and the look wearing `part` in
  // place of every part of the same HDPT type (PNAM: eyes replace eyes),
  // false when it wears it already or `part` is no HDPT
  bool HeadPartFitsRace(uint32_t part, uint32_t race);
  bool WearHeadPart(Appearance& look, uint32_t part);
  // the record's answer behind both readings of a head part's races: whether
  // `part`'s HDPT valid-race FormList (RNAM) holds `race`; none when the
  // record gives no answer (no HDPT, no RNAM, an RNAM that is no FormList).
  // HeadPartFitsRace takes none as no (a part that lists no race is
  // no race's); the look's derivation (ADR-026) and RecordRaceLook take it
  // as yes
  std::optional<bool> HeadPartRaceListHolds(uint32_t part, uint32_t race);
  // the bases the leveled
  // list `list` can roll (LeveledListUtils::Reach over the game files: its
  // entries, nested lists followed), read once per list and kept until the
  // next AttachEspm, sorted ascending; empty for a form that is no leveled
  // list or without the game files. A landing of a seat's reported roll must
  // be one of them
  const std::vector<uint32_t>& LeveledReach(uint32_t list);
  // a RaceMenu look's "<plugin>|<id>" as a form id in the server's load
  // order, light plugins numbered as the engine numbers them; 0 for a plugin
  // the server does not load
  uint32_t LookFormIdOf(const std::string& plugin, uint32_t id) const;
  // ADR-026 (one authority over a face): the stored RaceMenu look
  // `look` naming `part` in place of its head part of the same HDPT type
  // (wire-rules racemenu::with_head_part, each listed part's type read from
  // its record), false when it names `part` already, names no part of that
  // type, is no look, or `part` is no HDPT
  bool WearHeadPartInLook(std::string& look, uint32_t part);
  // each of `parts` whose HDPT type `parts` names once worn
  // in `preset` in place of its entry of that type (WearHeadPartInLook); a
  // type named twice (two Misc parts) is no slot to rewrite by. How many
  // entries it rewrote
  size_t WearOwnPartsInLook(std::string& preset,
                            const std::vector<uint32_t>& parts);
  // a recorded ChangeHeadPart: `actor`'s look
  // wears `part`
  // (WearHeadPart) and its stored RaceMenu look follows (WearHeadPartInLook),
  // since that look's load on a figure, or on the player after a login,
  // replaces the base's head parts by type and would put the old part back;
  // what each record took. The words to
  // the other games are the caller's
  struct HeadPartRecord
  {
    bool look = false;
    bool preset = false;
    // RecordRaceLook's: the stashed head
    // parts the new race may wear, given back to both records
    size_t given = 0;
    // RecordRaceLook's (ADR-073 decision 7, the review's rules-10): the
    // stored look's head parts kept because the records give no answer (no
    // HDPT, no RNAM FormList, a plugin the server does not load), and why
    // its drop left the stored look as it was, nullptr when it did not
    size_t unanswered = 0;
    const char* presetLeft = nullptr;
    // RecordOwnHeadParts's: the reported parts the stored
    // look now names in place of its entry of their HDPT type
    size_t rewritten = 0;
  };
  HeadPartRecord RecordHeadPart(MpActor& actor, uint32_t part);
  // (lab notes
  // stage53-reads.md, train53-greens): a player's own game's report of the
  // head parts it draws on its own player (OwnHeadParts 82, R2), judged by
  // the caller (wire-rules player_own::own_head_parts: its race the recorded
  // one, every part an HDPT that race may wear). `actor`'s
  // look wears exactly `parts`, in the engine's order, when it does not wear
  // that set already; and the stored RaceMenu look names each reported part
  // whose HDPT type the report names once in place of its entry of that type
  // (WearHeadPartInLook, a recorded ChangeHeadPart's write), since that
  // look's load on a figure, and on the player after a login, replaces the
  // base's parts by type and would put the old part back. A type the report
  // names
  // more than once (two Misc parts, a mouth and a hairline) is no slot to
  // rewrite by, so the stored look's entries of it stay; a stored look entry
  // of a type the report lacks stays too. What each record took; the words
  // to the other games are the caller's
  HeadPartRecord RecordOwnHeadParts(MpActor& actor,
                                    const std::vector<uint32_t>& parts);
  // HoldOwnOverlayParts: the head
  // parts a player's own game draws from its race's overlay list (an
  // OwnHeadParts report with `overlay` set, judged as RecordOwnHeadParts's
  // caller judges it) are held here, in memory, and never reach the change
  // form. A login applies the change form's look to the
  // player's own base, so an overlay written there became the base's own
  // parts after a relog, and the cure's race (no head part list flag) then
  // drew the vampire eyes from the base list on every screen. The held parts
  // end at the player's next recorded SetRace, at a report from its base
  // list, and at its disconnect; its own game reports them again after its
  // login (OwnLookService's login window). Whether `parts` differ from the
  // ones held
  bool HoldOwnOverlayParts(uint32_t actorId, std::vector<uint32_t> parts);
  // the held parts gone (the three ends above): whether any were held
  bool EndOwnOverlayParts(uint32_t actorId);
  // the held parts, nullptr for none
  const std::vector<uint32_t>* OwnOverlayPartsOf(uint32_t actorId) const;
  // the look and the stored RaceMenu look as every other game is sent them:
  // the record's, with the held overlay parts in place of the look's head
  // parts and, in the stored look, each in place of its entry of its HDPT
  // type as RecordOwnHeadParts writes it (a type named twice stays); the
  // record's as it is while none are held. The player's own game is always
  // sent the record. The preset is without the server's stash
  // (RaceMenuPresetForGames)
  Appearance AppearanceForOthers(const MpActor& actor,
                                 const Appearance& look) const;
  std::string RaceMenuPresetForOthers(const MpActor& actor);
  // a recorded SetRace's look for its new
  // race, `actor`'s appearance
  // already wearing `race`. Every head part whose race list
  // (HeadPartRaceListHolds) answers that `race` may not wear it leaves the
  // look and the stored RaceMenu look (wire-rules
  // racemenu::without_head_parts), since that look's load on a figure puts
  // its parts back by type over the new race's base; a part
  // the record gives no answer for stays, and an extra part a dropped part
  // brings (HDPT HNAM) goes with it from the look unless a part that stays
  // lists it too. What goes is kept in the stored look's stash (wire-rules
  // racemenu::RACE_STASH, the server's own record), and the stash's parts
  // `race` may wear come back to both records, each in place of its HDPT
  // type's part, with its extras on the look (racemenu::with_race_parts; the
  // stash, without which VampireCure's SetRace back to the base
  // race got nothing back). What each record took; the words to the other
  // games are the caller's. Which parts the engine puts in the dropped
  // parts' place: the code assumes the race's defaults
  HeadPartRecord RecordRaceLook(MpActor& actor, uint32_t race);
  // the stored RaceMenu look as a game is sent it: without the stash
  // (racemenu::without_race_stash), which is the server's alone
  static std::string RaceMenuPresetForGames(std::string stored);

  // ADR-057: the objects the
  // server places at an accepted cast of a listed spell,
  // server-settings.json's `spellPlacedObjects` (a JSON list, "[]" for
  // none; a bad entry stops the server here, named). The rule is Rust's
  // (wire-rules placements): a listed spell's accepted
  // cast asks the caster's game where its engine stands the entry's bases
  // (PlacedRequest, the caster alone, SendPlacementRequests); each
  // PlacedReport the rule accepts (ReportPlacedObject: the set this
  // caster's and open, the base asked for once, the pose 150 to 260 units
  // from where the caster stood) stands as a server-made reference (MSTT or
  // ACTI) at the reported pose, every subscriber's CreateActor naming the
  // caster (placedBy) and the base's type; the set falls lingerS after the
  // stream's end or the caster's leaving, or at maxS; no report within the
  // window places nothing. TickPlacements runs that clock (Tick calls it
  // every kPlacementsTick). SweepSpellPlacedAtLoad deletes a loaded record's
  // form when the record carries placedBySpell (no cast survives a restart),
  // true when it did. SpellPlacedSets: the sets standing.
  void SetSpellPlacedObjectsSettings(
    const std::string& spellPlacedObjectsJson);
  // M5: skills rise by use and the character
  // levels by skill gains, computed here from the game's formulas (wire-rules
  // leveling) with the eighteen skills' constants read from the game files'
  // AVIF records at AttachEspm (LoadSkillTable). ApplySkillUse takes one
  // reported use (R1: the engine's base amount, bounded by the rule) into the
  // player's actor value record and sends the record to its game when a
  // level moves. The switch is server-settings.json's `leveling` (false:
  // reports are dropped, the client's own advance stays off as before).
  void SetLevelingEnabled(bool on);
  bool LevelingEnabled() const;
  // ADR-058: whether dropped items persist
  // as props (the loader keeps 0xff items, the drop deletes nothing); the
  // server setting propsPersist, true by default
  void SetPropsPersist(bool on);
  bool PropsPersist() const;
  float SkillUseXp(uint8_t skillAv, float base) const;
  float SkillLevelCost(uint8_t skillAv, uint8_t level) const;

  // M4: one weather per worldspace, picked
  // here on the game clock from the worldspace's pool (the game files'
  // weather regions, read at AttachEspm, or server-settings.json's
  // `weather.pools`) and told to each player in it: at login, when it
  // enters a place, and at each change (SetWeather). An interior hears a
  // release. The switch is `weatherSync` (false: nothing is sent, every
  // game's own sky stands). SetWeatherSettings takes the `weather` block
  // as JSON text ("{}" for every default) and throws naming a bad key.
  void SetWeatherEnabled(bool on);
  bool WeatherEnabled() const;
  void SetWeatherSettings(const std::string& weatherSettingsJson);

  // M5: a player's perk pick judged by the perk
  // record's own conditions and the points left (wire-rules perks, the table
  // read from every PERK of the load order at AttachEspm), written to the
  // record and answered with PerkState; a refused pick is undone by that
  // answer. The switch is server-settings.json's `perks` (false: picks are
  // dropped and no state is sent, the game's perks stay local as before).
  void SetPerksEnabled(bool on);
  bool PerksEnabled() const;

  // a reference's disabled flag as `player`'s game is to hold it (ADR-097
  // decision 2): an object whose own on and off a marked visit changed is
  // disabled as its record holds it for a player in its one-time record's
  // doneFor and as the visit's pre-image held it for any other player, since
  // a disabled trigger raises no entry and each player's walk-up must reach
  // it (ScriptOneTime.h); every other reference, the record's
  bool DisabledFor(const MpObjectReference& ref, const MpActor& player);
  // the shout a word of power belongs to, the SHOU whose
  // variations (its SNAM, the three words) name the word, from an index over
  // the load order's SHOU records built at the first ask; none for a word no
  // shout names or two or more shouts name (the index logs those once)
  std::optional<uint32_t> ShoutOfWord(uint32_t word);
  // the word's shout into the actor's shout record when
  // the record lacks it; the shout when it was recorded now, none when the
  // record held it already or no shout names the word
  std::optional<uint32_t> RecordShoutOfWord(MpActor& actor, uint32_t word);
  // the shout of every word the actor's record knows
  // whose shout the record lacks, recorded (a record a word wall wrote
  // before the wall recorded the shout heals at the next login), one log
  // line per shout; how many it recorded
  size_t RecordShoutsOfKnownWords(MpActor& actor);

  // A hold's jail, read from its crime faction's own record (FACT's JAIL,
  // STOL, PLCN and JOUT) and from its jail marker's door teleport. It is
  // data: every hold's faction names its own, one landing a hold, so two
  // prisoners of a hold share its cell, and no list of holds or cells is
  // kept here. None for a form that is no crime faction with a jail marker
  // that teleports
  struct JailOfFaction
  {
    uint32_t marker = 0;            // the jail marker, outside the jail
    uint32_t markerWorldOrCell = 0; // where the marker stands
    NiPoint3 markerPos, markerRot;
    uint32_t landingWorldOrCell = 0; // where its teleport lands: the
    bool landingInterior = false;    // jail's cell
    NiPoint3 landingPos, landingRot;
    // the release's spot: the far side of the jail's door, the landing of
    // that door's own teleport (the engine's release, 40661, reads the
    // marker's door's XTEL, not the marker), the point itself, which the
    // player's own move (40744) raises; the marker's own spot when the door
    // has none
    uint32_t releaseWorldOrCell = 0;
    NiPoint3 releasePos, releaseRot;
    uint32_t evidenceChest = 0;   // stolen goods
    uint32_t belongingsChest = 0; // the prisoner's belongings
    std::vector<uint32_t> outfit; // the jail outfit's items
  };
  std::optional<JailOfFaction> JailOf(uint32_t faction);
  // Where a player who dies serving its term stands again: its jail's
  // landing, where the arrest's own move put it, the term kept (its own
  // game still holds the sentence), when it died inside its jail's landing
  // interior cell (the cell its record stood in at the death, noted then:
  // NoteJailDeath); none for a free actor, a prisoner killed anywhere else
  // (it respawns where any player does) or a jail the records name no
  // landing for
  std::optional<LocationalData> JailRespawnPoint(MpActor& actor);
  // At a player's death: whether it died inside its standing term's jail's
  // landing interior cell, kept for its respawn (JailRespawnPoint)
  void NoteJailDeath(MpActor& actor);
  // A prisoner killed in its jail's cell stands again there as its arrest
  // left it: every game stops its fight with it (StopFightsWith), the
  // escaping mark its engine set at the cell door cleared on its game
  // (TESModPlatform.ClearPlayerEscaping), its own relation writes since
  // its arrest are undone on its game (UndoPlayerRelationsSinceArrest) and
  // the cell's doors are shut and locked as the game files have them
  // (ResetJailDoors)
  void OnJailRespawn(MpActor& prisoner);
  // Every connected game told the engine's Actor.StopCombatAlarm on
  // `prisoner` (its own game on its own player), as the engine's arrest
  // (GoToPrison 40655, the jail move 40438) calls
  // StopCombatAndAlarmOnActor (41340) on the prisoner's game alone: a
  // combat group another game runs (the Chill's atronach on its cell's
  // host) holds the prisoner's figure as its target until told
  void StopFightsWith(MpActor& prisoner, const char* why);
  // Every DOOR the game files place in the interior cell `cell` that leads
  // nowhere (no XTEL) shut, its lock returned to the game files' (locked,
  // level, key; dropped where the files hold none), recorded and sent to
  // every game that holds it, whichever game hosts the cell: the server's
  // own run of the forced reset the engine's arrest marks (40656) for the
  // doors, made world-wide. How many it changed
  size_t ResetJailDoors(uint32_t cell, const char* why);
  // The doors ResetJailDoors returns in `cell`, read once from the files
  std::vector<uint32_t> JailDoorsOf(uint32_t cell);
  // A faction's relation to the players' faction is each player's own
  // (wire-rules player_relations): `player`'s kept writes served to its own
  // game in their order (its login)
  void ServePlayerRelations(MpActor& player);
  // The writes `player` made after its standing term's arrest dropped from
  // its record and undone on its own game: the pair's writes from before
  // the arrest run again, or the game files' relation of a pair with none
  void UndoPlayerRelationsSinceArrest(MpActor& player);
  // `faction`'s combat reaction to `other` as the game files have it (FACT
  // XNAM: 0 neutral, 1 enemy, 2 ally, 3 friend), 0 where they name none
  int32_t FilesReaction(uint32_t faction, uint32_t other);

  // The arrested player's own game's report: the faction that jailed it, the
  // sentence its engine set and the jail outfit its engine put on it (since
  // SCHEMA_VERSION 86). Recorded as the player's jail term, its end on the
  // shared clock, and the arrest's window opened, in which its game's strip
  // is taken (OnArrestStripPut; its move into the jail is recorded as any own
  // move). The outfit is added to the prisoner, one of each item, where the
  // faction's JOUT names it directly (InitOutfitItems adds one of each,
  // 16155) or through a leveled list it names, at most what one roll of that
  // list gives (LeveledListUtils::Reach, MostOf); any other item is refused
  // by name (E_ARREST_OUTFIT). A report while a term runs adds nothing. The
  // sentence is the game's (bounty over iCrimeDaysInPrisonMod, capped at
  // iCrimeMaxNumberofDaysinJail); the record bounds it to the cap, the exe's
  // 7, so a load order whose plugin raises that setting needs the bound raised
  // with it. A term running for the same faction is the same arrest again (a
  // guard's arrest inside the jail, a relaunched game's re-arrest) and stays
  // as it is; another faction's arrest replaces it, as the engine's own prison
  // faction is the later arrest's (GoToPrison, fn 40655)
  enum class ArrestCheck
  {
    Recorded,
    NoJail,       // the faction names no jail that teleports
    BadSentence,  // 0 days, or past the cap
    AlreadyJailed // a term runs for this faction; the report is the engine's
                  // again
  };
  static constexpr uint32_t kMaxJailDays = 7;
  static constexpr std::chrono::seconds kArrestWindow{ 60 };
  ArrestCheck OnArrest(
    MpActor& prisoner, uint32_t faction, uint32_t days,
    const std::vector<std::pair<uint32_t, int32_t>>& outfit = {});
  // The arrest's gains added to the prisoner, each item as OnArrest says: its
  // jail outfit, and the strip's own add when `strips` (the faction names a
  // belongings chest)
  void AddArrestOutfit(MpActor& prisoner, uint32_t faction,
                       const std::vector<uint32_t>& jout,
                       const std::vector<std::pair<uint32_t, int32_t>>& outfit,
                       bool strips);

  // One hold's bounty as the player's own game holds it (R0 record; its
  // engine's crime reports are its own): recorded when the faction is a
  // crime faction; whether it changed the record. paidGold is the gold the
  // player's engine paid as it set this bounty, its fine: R1, taken off the
  // record when it is at most the bounty recorded before this report and the
  // gold the record holds, else refused (E_FINE_GOLD)
  bool OnCrimeGold(MpActor& player, uint32_t faction, uint32_t violent,
                   uint32_t nonViolent,
                   std::optional<uint32_t> paidGold = std::nullopt);

  // The release of a prisoner whose sentence's end the shared clock passed.
  // The release is the prisoner's own game's (the engine's move out to the
  // far side of the jail's door): while the prisoner is in the jail's cell
  // its game is told the term is served, once since its login; once its own
  // game has moved it out, the term ends on the record, its own belongings
  // back from the faction's chest (GiveBackBelongings) and the hold's bounty
  // cleared, the prisoner where its game put it. Whether it told or released.
  // The check runs every second for the players in the world and at a login
  bool ReleaseIfServed(MpActor& prisoner);
  // A prisoner whose own game moved it out of its jail's landing interior
  // cell before its term's end, seen in that cell since its arrest, has
  // escaped (the cell change is the escape, whatever moved it: a console's
  // jump, a walk the doors never saw): the term ends on the record, its
  // belongings left in the hold's chest, and its game is told its term
  // cleared, where its engine's own clear (Game.ClearPrison) drops the
  // sentence it would refuse every yield under. A served term's move out
  // is its release (ReleaseIfServed), a dead prisoner its respawn's.
  // Whether it escaped. Run every second ahead of the release
  bool EscapeIfOut(MpActor& prisoner);
  // The jail serve's skill penalty, on the server's skill record at the
  // served term's end (fn 41568's rule, wire-rules leveling
  // apply_jail_penalty): the hold's bounty on the record times
  // fCrimeGoldSkillPenaltyMult passes, each zeroing the least progress above 0
  // toward a next level; no level drops and the game shows no notice. The
  // record goes to the prisoner's game, and the hold's bounty is cleared on
  // the record in the same step, so it runs once a term. Nothing with leveling
  // off, no bounty or no actor values record; an escaped term never reaches
  // it. How many skills lost their progress
  size_t ApplyJailSkillPenalty(MpActor& prisoner, const FormDesc& faction);
  // The prisoner's jail term as the record holds it, told to its own game
  // (JailTerm): the faction, its end on the shared clock and whether the
  // clock has passed it; whether it had a term to tell
  bool TellJailTerm(MpActor& prisoner);
  // A login's first movement: a served term released on the record when the
  // prisoner's game already has it out of the cell, told served otherwise,
  // and a running term told as it stands
  void TellJailTermAtLogin(MpActor& prisoner);
  // The prisoner's own belongings back from the faction's prisoner-
  // belongings chest: the rows its strips put there, this term's or an
  // earlier one's an escape ended (CrimeRecord::belongings), never the
  // chest's whole contents, which hold every prisoner of the hold's; how
  // many items came back
  size_t GiveBackBelongings(MpActor& prisoner, const JailTerm& term,
                            const std::optional<JailOfFaction>& jail);
  // A take that moved from a container: when the container is a crime
  // faction's prisoner-belongings chest, what was taken comes off the
  // taker's own belongings first (MpActor::TakeJailBelonging), then off the
  // other players' whose belongings the chest keeps, a term standing or not,
  // the serving prisoners' earliest term first: a take by a player whose
  // stack it was not makes the stack the taker's. The engine's stolen mark
  // of the take (16059, the chest's faction) is no part of the match; the
  // part off the taker's own lands in its inventory with no mark, and a
  // part off another's keeps the mark its engine gave it (the theft)
  void OnJailChestTake(MpActor& taker, const MpObjectReference& container,
                       const Inventory::Entry& taken);
  // The escape the prisoner's own game ran (PlayerCharacter::SetEscaping
  // with its escaped argument, fn 40660, at a jail's load door, fn 17922;
  // JailEscape): the term the record holds for that faction ends, its
  // belongings left in the faction's chest and its bounty as its game reports
  // it (the escape's included). A report naming another faction, or with no
  // term, is refused (E_ESCAPE_NO_TERM). Being out of the cell is no escape:
  // only the engine's own call is. Whether it ended a term
  bool OnJailEscape(MpActor& prisoner, uint32_t faction);
  // What ClearCrime put back to clean
  struct CrimeCleared
  {
    // the holds whose bounty the record held
    size_t bounties = 0;
    // the factions the player's game was told a zero bounty and no enemy:
    // the record's holds and every crime faction of the load order
    size_t factionsTold = 0;
    // the faction of the term that stood, none when none did
    std::optional<uint32_t> term;
  };
  // A player's crime state put back to clean on the record and on its own
  // game, which can hold a bounty, an enemy mark or a prisoner's state the
  // record no longer does (the console's `mp clearcrime`): each hold the
  // record holds a bounty in is told its zero (Faction.SetCrimeGold and
  // SetCrimeGoldViolent) and cleared on the record; every crime faction of
  // the load order (CrimeFactions) is told a zero bounty too, and every
  // faction told is told Faction.SetPlayerEnemy(false); the term ends on the
  // record as an escape ends it, its belongings left in the hold's chest; and
  // the game is told the term is cleared (JailTerm's `cleared`), where its
  // engine's own clear of the prison state runs
  CrimeCleared ClearCrime(MpActor& player);
  // Every crime faction of the load order: the FACT records whose flags
  // track crime (libespm FACT.h's TrackCrime, TESFaction.h:28's
  // kTrackCrime), each as the winning record has it, read once; none
  // without the game's files
  const std::vector<uint32_t>& CrimeFactions();
  // The arrest's strip as the prisoner's game reports it during the window,
  // each of its engine's moves as its own container event named it: a put
  // into either of the faction's chests moves that exact stack from the
  // record into that chest (conservation: only what the record holds), the
  // engine's walk (16120) having chosen the chest; a put into the
  // prisoner-belongings chest is the term's belongings too, given back at
  // the release, and one into the stolen goods chest stays there. A put is
  // never refused back into its game (no refusal's resync)
  bool OnArrestStripPut(MpActor& prisoner, MpObjectReference& chest,
                        const Inventory::Entry& entry);
  // The crime faction whose evidence chest (FACT's STOL) this container is,
  // read from the load order's FACT records; 0 for any other container
  uint32_t CrimeFactionOfEvidenceChest(uint32_t container);
  // The crime faction whose prisoner-belongings chest (FACT's PLCN) this
  // container is; 0 for any other container
  uint32_t CrimeFactionOfBelongingsChest(uint32_t container);
  // A hold's prisoner-belongings chest as `viewer`'s game is sent it
  // (WorldState::containerViewFor): the viewer's own stacks in it, those its
  // crime record keeps for the hold whose chest this is (each as far as the
  // chest still holds it), named by the player's base
  // (Inventory::ExtraData::kOwnPlayer), which that game's engine reads as
  // its own player's, so it shows them free to take; every other stack with
  // no owner named by the hold's crime faction, which the engine reads as
  // another's, to steal (a stack with no owner reads as free); a stack with
  // a stolen mark as recorded. None for any other container. The record
  // never holds either name (every game would read the player's as its own)
  std::optional<Inventory> BelongingsChestView(
    const MpObjectReference& container, const MpActor& viewer);
  // The engine's confiscation (its walk 16120, at a fine paid with
  // removeStolen as at an arrest's strip): every stack its game marks with
  // an owner moves into the faction's evidence chest, from wherever the
  // player stands. A put of an owned stack into an evidence chest moves the
  // record's own stack there (marked or not, Inventory::RecordedCopyOf),
  // with the owner the player's game reported, no reach asked;
  // conservation stays (only what the record holds moves), and a put it
  // cannot cover is said and not sent back into the game, whose engine
  // moved it already. Whether it moved
  bool OnConfiscation(MpActor& player, MpObjectReference& chest,
                      const Inventory::Entry& entry);
  // The player's bounty per hold, told to its game as the console's
  // Faction.SetCrimeGold and SetCrimeGoldViolent tell it (a login's), but a
  // served term's hold, whose bounty its own game's release clears; how many
  // holds were told
  size_t TellCrimeRecord(MpActor& player);
  bool PickPerk(MpActor& actor, uint32_t perk);
  bool ApplySkillUse(MpActor& actor, uint8_t skillAv, float amount);
  // a skill book's read: one level for the skill
  // (R0: the rule's apply_book), the record sent whatever moved so the
  // seat's own increment is replaced by this number; once per book per
  // character is the caller's (ReadBookEvent and the record's readBooks).
  // `sendRecord` false leaves the record's send to the caller (a world
  // book's read at its open: books.md, S2). False with leveling off or
  // before the first actor values report
  bool ApplySkillBook(MpActor& actor, uint8_t skillAv, bool sendRecord = true);
  void TickPlacements(uint64_t nowMs);
  bool ReportPlacedObject(MpActor& caster, uint64_t set, uint32_t baseId,
                          const NiPoint3& pos, float yaw);
  bool SweepSpellPlacedAtLoad(const MpChangeForm& record);
  size_t SpellPlacedSets() const;
  // ADR-068 rung 4 (the script set, W3; wire-rules placements): a
  // script's PlaceAtMe or PlaceActorAtMe on `selfId`, which stands at
  // `anchor` in `worldOrCell`, of `baseId`, its owner `reporter`: a set
  // opened for the one base (a placeable kind, else E_PLACED_KIND) and the
  // PlacedRequest sent to the reporter at once; its report (OnPlacedReport,
  // judged through the set) places the server's copy at the reported pose,
  // naming the reporter (placedBy) and recording placedByScript. False when
  // the set was refused.
  bool OpenScriptSet(MpActor& reporter, uint32_t selfId, uint32_t worldOrCell,
                     const NiPoint3& anchor, uint32_t baseId);
  // the needs: server-settings.json's
  // `survivalFood`, as data: the effects a food record carries whose
  // Creation script would lower a need in the eater's game
  // (Survival_HungerRestoreEffectScript.OnEffectStart calls
  // Hunger.DecreaseHungerBuffered(AmountToRestore.GetValue()), and
  // Survival_NeedBase.DecrementNeed clamps the result to a floor), each
  // with the need's global, the amount and the floor, plus the switch the
  // mode runs by (a JSON object, "{}" for none; a bad entry stops the
  // server here, named). SurvivalFoodOf: the entry for an effect's form id
  // in this load order, none for an effect the table does not name.
  struct SurvivalFoodEffect
  {
    FormDesc effect;
    FormDesc need;
    float amount = 0.f;
    float floor = 0.f;
  };
  void SetSurvivalFoodSettings(const std::string& survivalFoodJson);
  std::optional<SurvivalFoodEffect> SurvivalFoodOf(
    uint32_t effectFormId) const;
  std::optional<FormDesc> SurvivalFoodSwitch() const;

  // the spells the server
  // cures on every player until their verb is built, server-settings.json's
  // `cureSpells` (a JSON list of "<hex id>:<plugin>" strings, "[]" for none;
  // a bad entry stops the server here, named): Sanguinare Vampiris 0xb8780
  // first, which a seat's engine applies on a vampire's hit and whose script
  // turns the player three game days later client-side with no server
  // record (ADR-055 decision 8's note). CureSpells: the
  // list as FormDescs, settings order; ActionListener::SendCures sends the
  // engine's own RemoveSpell for each at a login and every minute after.
  void SetCureSpellsSettings(const std::string& cureSpellsJson);
  const std::vector<FormDesc>& CureSpells() const;

  float TeleportReach(uint32_t spellFormId) const;

  // server-settings.json's `bonds` (a JSON
  // list, "[]" for none; a bad entry stops the server here, named): the
  // spells whose claimed hit bonds caster and target for the spell's
  // duration. The first act that ends either's concealment breaks the bond
  // and permits each one jump to where the other stands (the cast-jump
  // permit, for the entry's window and slack); the rule is Rust's
  // (wire-rules bonds)
  void SetBondSettings(const std::string& bondsJson);
  bool IsBondSpell(uint32_t spellFormId) const;
  // the bond's concealment is the server's too. The entry's `proc`
  // (the Self spell the mod's script casts on both in the caster's game
  // alone, archetype Invisibility) is recorded on both for the bond's time
  // at the claim and cast, by SpSnippet, in every game but the caster's own:
  // the target's own player in its game, the figures elsewhere (R0; no
  // client reports the script's cast, Skyrim Platform drops a Papyrus cast
  // of an unequipped spell, and the relayed fire-and-forget cast applies
  // nothing to the target's player). The break, a recast at another target
  // and the bond running out end the records and dispel the target's copy
  void RecordBond(uint32_t casterFormId, uint32_t targetFormId,
                  uint32_t spellFormId);
  // true when the actor was in a standing bond: it ended, both are swapped
  // and held, and the concealment the server imposed ends
  bool BreakBondsOf(uint32_t actorFormId);
  // Ends the bonds that ran out by `nowMs` (the bonds rule's clock,
  // SteadyNowMs): their concealments end as at a break, without the swap
  void TickBonds(uint64_t nowMs);

  // server-settings.json's `headshot` block
  // (the spells whose hit reports a headshot, the victim races the mod's
  // rule names, the shooter's base Archery floor; "{}" for none; a bad
  // block refuses to start)
  void SetHeadshotSettings(const std::string& headshotJson);
  bool IsHeadshotSpell(uint32_t spellFormId) const;
  // a bow hit by the actor on the target the server claimed (OnHit): a
  // headshot may follow it within the rule's window, once
  void NoteBowHit(uint32_t actorFormId, uint32_t targetFormId);
  enum class HeadshotCheck
  {
    Killed,   // everything holds: the target died
    NoShot,   // no claimed bow hit on the target within the window
    Helmeted, // the target wears something in the head or hair slot
    Race,     // the target's race is not one the rule names
    Archery   // the shooter's base Archery is under the floor
  };
  // a headshot the actor's game reports on the target: the facts from the
  // records (the target's worn head slots by ARMO BOD2, its race, the
  // actor's base Archery) against the rule (wire-rules headshots); Killed
  // kills the target
  HeadshotCheck ClaimHeadshot(MpActor& actor, MpActor& target);
  // server-settings.json's
  // `scriptedEffects` list (the spells whose script's work the server does
  // itself from the claimed hit; "[]" for none; a bad list refuses to
  // start)
  void SetScriptedEffectSettings(const std::string& scriptedEffectsJson);
  bool IsScriptedKillSpell(uint32_t spellFormId) const;
  // the claimed hit of a scripted kill by the actor on the target: once an
  // effect of the spell holds its conditions for the target (ADR-039), the
  // script's arithmetic over the two actors' current Health (wire-rules
  // scripted_effects), the target's loss by the actor's hand; whether the
  // target died
  bool ClaimScriptedKill(MpActor& actor, MpActor& target, uint32_t spellFormId,
                         const std::vector<espm::Effects::Effect>& effects);
  uint64_t TeleportWaitMs(uint32_t spellFormId) const;
  bool TeleportRelays(uint32_t spellFormId) const;
  void PermitCastJump(uint32_t actorFormId, uint32_t cellOrWorld,
                      const NiPoint3& from, float reach, uint64_t waitMs);
  JumpCheck CheckCastJump(uint32_t actorFormId, uint32_t cellOrWorld,
                          const NiPoint3& at);
  // Whether a move the bounds took, to `at` in cellOrWorld, lands within
  // the cast jump that waits for the actor; the jump stands. The other games
  // place the figure there (the teleport
  // snap, the swap's landings within the budget)
  bool CastJumpLands(uint32_t actorFormId, uint32_t cellOrWorld,
                     const NiPoint3& at) const;

  // the look on other screens: what a
  // teleport's castTeleports entry names for the other players' games to
  // play on its caster's figure, as load-order form ids (0 for a part it
  // names none of, or one in a plugin the server does not load); none for a
  // spell the server names no teleport, or whose entry names no look
  struct TeleportLook
  {
    uint32_t vanish = 0;       // VisualEffect: from the cast to the landing
    uint32_t appear = 0;       // VisualEffect: at the landing
    float appearSeconds = 0.f; // how long the appear plays
    uint32_t sound = 0;        // Sound: at the landing
  };
  std::optional<TeleportLook> GetTeleportLook(uint32_t spellFormId) const;
  // The caster's teleport cast, its jump permitted for `waitMs`: every other
  // player's game that sees the caster plays the look's vanish on its figure
  // for that wait (so a fizzled teleport's ends by itself), and the look is
  // kept for the landing as long; a later teleport cast replaces it, one
  // without a look drops it
  void PlayTeleportVanish(MpActor& caster, uint32_t spellFormId,
                          uint64_t waitMs);
  // The caster landed at `at`: those games place the figure there at once
  // (no glide), stop the vanish, play the appear and the sound. Once per
  // kept look; nothing when none is kept or its wait ran out
  void PlayTeleportLanding(MpActor& caster, const NiPoint3& at);
  // Whether a move of `step` units over the ground that the movement bounds
  // took is a teleport's landing for its look: a landing within the ground
  // budget's burst never reaches the cast jump's permit (wire-rules
  // teleports::look_lands)
  static bool TeleportLookLands(float step);

  // a player loosed an arrow from `weapon` at
  // draw `power`, standing at `from`; a later hit with that weapon claims
  // it, once, if its arrow can have reached the target since (wire-rules
  // ranged), and counts at the shot's power
  void RecordShot(uint32_t actorFormId, uint32_t weapon, float power,
                  const NiPoint3& from);
  enum class ShotCheck
  {
    Claimed, // a recorded shot covers the hit, and is used up
    NoShot,  // no unused shot of that weapon in the window
    TooFar   // shots wait, but none can have reached the target yet
  };
  struct ShotClaim
  {
    ShotCheck check = ShotCheck::NoShot;
    float power = 0.f; // the claimed shot's draw power, 0 to 1
  };
  ShotClaim ClaimShot(uint32_t actorFormId, uint32_t weapon,
                      const NiPoint3& target);

  // an actor began casting `spell` from
  // `hand` (0 left, 1 right, 2 voice, 3 instant), standing at `from`: a
  // fire-and-forget cast waits for its hit, a concentration one opens in
  // that hand (wire-rules casts); its kind, area and reach come from the
  // records
  // `dual`: the caster's game reported a dual cast (EffectWasDualCast 724).
  // How the report was taken: its relay goes now, or waits for its first
  // hit (every effect delivered to its target; wire-rules
  // casts::CastFacts::lands_on_target), or it is the concentration stream
  // already open in that hand reported again (wire-rules
  // casts::Casts::continues), which keeps its count
  // and relays and starts nothing
  enum class CastStart
  {
    RelayNow,
    RelayAtFirstHit,
    Continued
  };
  CastStart StartCast(uint32_t actorFormId, uint32_t spell, uint8_t hand,
                      const NiPoint3& from, bool dual = false);
  // the stream in `hand` ended
  void EndCast(uint32_t actorFormId, uint8_t hand);
  enum class CastCheck
  {
    Claimed,  // a recorded cast covers the hit
    NoCast,   // no cast of that spell covers it
    TooFar,   // casts wait, but the target is beyond their reach
    Throttled // a reached spell's hit on a target it claimed within the tick
  };
  struct CastClaim
  {
    CastCheck check = CastCheck::NoCast;
    float scale = 0.f;  // the factor on the spell's magnitude
    bool relay = false; // the first hit of a cast whose relay waited for it
    bool dual = false;  // the claimed cast was dual cast (EffectWasDualCast)
  };
  // a spell hit by the actor on `target` standing at `at`
  CastClaim ClaimCast(uint32_t actorFormId, uint32_t spell, uint32_t target,
                      const NiPoint3& at);
  // whether one of the actor's casts, still within its window, claimed a
  // hit on `target` (wire-rules casts::Casts::claimed_on)
  bool ClaimedHit(uint32_t actorFormId, uint32_t target);
  // a hit by a spell none of the actor's
  // casts is of, claimed against a recorded cast whose records reach it
  // (a cloak's spell, a spell its effects' scripts name), judged from where
  // the caster stands now (`casterAt`)
  CastClaim ClaimReached(uint32_t actorFormId, uint32_t spell, uint32_t target,
                         const NiPoint3& at, const NiPoint3& casterAt);
  // a creature's cloak (a flame atronach's):
  // the ability among the actor's record's spells (MpActor::KnownBaseSpells;
  // a constant effect the engine runs from the actor's birth and never
  // casts) whose records reach `spell` (a Cloak effect's associated spell,
  // ReachedSpells), or nothing. Its standing cast is what a hosted
  // creature's cloak hit claims (ActionListener::OnHit)
  std::optional<uint32_t> AbilityReaching(const MpActor& actor,
                                          uint32_t spell);

  // what the server knows of a shout a player's
  // game reported, and its verdict (wire-rules shouts); an accepted shout
  // starts its recovery on the server's clock, which a reconnect does not
  // end
  struct VoiceFacts
  {
    bool shoutEquipped = false; // the voice slot holds a shout it recorded
    uint8_t variation = 0;      // the spell's place among the variations
    uint8_t wordsUnlocked = 0;  // bit i: the record unlocked word i
    float recoverySeconds = 0.f;
    float recoveryMult = 1.f;
  };
  enum class VoiceCheck
  {
    Accepted,
    NoShout,       // the voice slot holds no shout the record has
    NotAVariation, // the spell is none of the shout's
    WordLocked,    // a word up to the variation is not unlocked
    Early // it stands, the server's count of the last recovery still running
          // (the voice is its player's game's)
  };
  VoiceCheck Shout(uint32_t actorFormId, const VoiceFacts& facts);
  // how long the actor's voice recovery runs, ms (0 when none)
  uint64_t VoiceRecoveryLeftMs(uint32_t actorFormId) const;

  // The server's game clock (ADR-021) from
  // server-settings.json's `time` block as JSON text ("{}" for every
  // default); throws naming the bad key. From then on each player hears the
  // clock at login, ahead of their own CreateActor, and every 60 s after;
  // ScampServer always calls it, as it switches on gamemode data broadcasts.
  void SetGameTimeSettings(const std::string& timeSettingsJson);
  GameTimeNow GetGameTime() const;

  // TES3MP's rest switches from
  // server-settings.json's `rest` block as JSON text ("{}" for both on);
  // throws naming the bad key. The rest rule asks them for every rest.
  void SetRestSettings(const std::string& restSettingsJson);
  const skymp::rules::RestSettings& GetRestSettings() const;

  // The fights going on (ADR-023; the
  // rule and its state are Rust's, ADR-020): between two players, or since
  // hosted NPCs became parties, a player and a hosted NPC.
  // A counted hit begins or keeps one, and a hit between two players' sides
  // their pair too (ADR-077 decision 4); TickFights ends those that
  // went a minute without a hit or whose parties walked apart (two players'
  // sides once no member of either has a pair with the other side
  // standing), and tells the players' games.
  skymp::rules::Fights& GetFights();
  void TickFights(uint64_t nowMs);
  // a thrall fights
  // the other player for as long as its commander's fight with that player
  // stands on the record, then stands down with it. Its commander's game
  // simulates it (ClaimCommanded), so TickFights tells that game, through
  // the fight's own notices (Actor.StartCombat, Actor.StopCombat):
  // KeepThrallsInFight on each tick of a players' fight that stands,
  // StandDownThralls at its end (`toldOnly` when the other party is gone:
  // only the thralls it told; the thralls it sent Actor.StopCombat). Since
  // ADR-077 decision 4 the commander's fight is
  // its side's: every hit between the two sides keeps the players' pair
  // (ActionListener::NotifyHostility), so a thrall still fighting the other
  // side keeps the fight on, and stands down only at its end, with every
  // other member of its side. With three players a thrall is told into one
  // of its commander's fights at a time, and stands down from none whose
  // player its engine still fights while that fight stands
  void KeepThrallsInFight(MpActor& a, MpActor& b, uint64_t nowMs);
  std::vector<uint32_t> StandDownThralls(MpActor& commander, uint32_t opponent,
                                         bool toldOnly);
  // ADR-077 decision 4: whether `x`'s side and
  // `y`'s (SideOf) are two players whose fight stands in the fights table.
  // While it does, the end of one pair of theirs (a minion's own with the
  // other side) is no end of their fight: TickFights keeps that end and
  // tells it to every game it reaches, once, when their fight ends
  bool SidesFight(MpActor& x, MpActor& y);
  // ADR-077 decision 5: the living actor on neither
  // side that a member of `x`'s side (SideOf) and a member of `y`'s each
  // have a fight pair with, read from the fights table as TickFights reads
  // it; 0 when the two sides fight no enemy in common. While one stands, a
  // minion's stray hit on the other side is the engine's friendly fire
  // (ActionListener's HitAcrossSides, CountFriendHit)
  uint32_t SharedEnemyOf(MpActor& x, MpActor& y);
  // ADR-077 decision 5: `striker`'s hit on `struck` at `nowMs`,
  // counted as the engine counts the player's hits on a friend in combat
  // (the struck actor's ExtraFriendHits): the hits more than
  // fFriendHitTimer old drop, this one counts unless the last one counted
  // came within fFriendMinimumLastHitTime, and the hit is tolerated while
  // the count is at most iFriendHitCombatAllowed (the masters' 4). No
  // party system names an ally yet, so the ally count
  // (iAllyHitCombatAllowed) waits for one. The
  // engine's count, window and spacing are a Ghidra read of FUN_1406ba1d0 and
  // its callees (1.6.1170). By choice, a minion's count borrows the rule
  // for the PLAYER's hits on a friend; the engine's own rule for an NPC in
  // its victim's combat group appears to count nothing (no assault at all,
  // FUN_140803df0 unread)
  struct FriendHitCount
  {
    bool tolerated = false;
    int count = 0;
    int allowed = 0;
  };
  FriendHitCount CountFriendHit(uint32_t striker, uint32_t struck,
                                uint64_t nowMs);
  // the friendly-fire window in seconds (fFriendHitTimer), for the log
  static float FriendHitWindowSeconds();
  // ADR-077 decision 5: `actor`'s counted hits, as striker or struck,
  // are forgotten (TickFights forgets those whose window passed or whose
  // striker or struck is on no side any more: the minion gone, or a party
  // left)
  void ForgetFriendHits(uint32_t actor);
  // whether a summon or thrall `owner`'s game simulates
  // (IsSummon, or commanded by `owner`) that is on no player's side (an
  // NPC's summon or raise, SideOf) has a fight pair of its own with
  // `opponent`; while one does, the end of `owner`'s other fights with
  // `opponent` leaves `owner`'s figure of it fighting, so the minion keeps
  // its target in that game. A minion on a player's side fights its side's
  // fight (SidesFight), which ends for every member at once (ADR-077
  // decision 4)
  bool MinionFights(uint32_t owner, uint32_t opponent);

  // ADR-068 (the one seam): every reporter's script-call budget and
  // every subject's sequence (the rule and its state are Rust's, wire-rules
  // natives); ActionListener::OnScriptCall asks it for each reported call
  skymp::rules::ScriptCalls& GetScriptCalls();
  // ADR-073 decision 13, the spell channel (wire-rules created):
  // the references a seat's script created, by their creator's local id,
  // and the server's copy of each (ActionListener::OnScriptCall's created
  // branch). PlaceCreatedCopy places a copy of `baseId` (a `recordType` the
  // rule copies) for `creator` at `pos` and `rot` in `cellOrWorld`, named to
  // every other seat as the creator's placement (placedBy); one placed
  // `disabled` stays off the grid until the creator's first Enable; 0 when
  // none was placed. DeleteCreatedCopy deletes a copy and unbinds it (a
  // Delete, its creator's departure); SweepCreatedAtLoad deletes a loaded
  // channel copy (no creator's references survive a restart).
  skymp::rules::CreatedRefs& GetCreatedRefs();
  uint32_t PlaceCreatedCopy(MpActor& creator, uint32_t baseId,
                            const std::string& recordType, const NiPoint3& pos,
                            const NiPoint3& rot, const FormDesc& cellOrWorld,
                            bool disabled);
  bool DeleteCreatedCopy(uint32_t copy, const char* why);
  bool SweepCreatedAtLoad(const MpChangeForm& record);
  // wire-rules actor_looks, through the bridge's keep_look: an
  // accepted look call on `actor`, its row's keep code `keep`, the relay's
  // self, its arguments in the row's own order (an object's server id or 0,
  // a number or NaN) and its sequence, kept on the core's monotonic clock.
  // What it did: 1 kept, 2 kept in place of the one before, 3 cleared, 4
  // nothing to clear, 5 a Play of no seconds, 0 a code that names no look
  uint8_t KeepActorLook(uint32_t actor, uint8_t keep, uint32_t relaySelf,
                        uint64_t object0, double number1, uint64_t object2,
                        uint32_t seq);
  // the looks `actor` keeps now, for its create word to `listener`: none to
  // the seat that simulates it (SimulatorOf), whose own engine draws them; a
  // facing object as the listener's engine numbers it (SpSnippet::
  // ClientFormId)
  std::vector<ServedLookProp> LooksServedTo(const MpActor& actor,
                                            const MpActor& listener);
  // wire-rules actor_looks, through the bridge's looks_forget:
  // every look `actor` keeps goes, its death at its commander's departure
  // (ADR-060 as amended) leaving no engine to draw them and no
  // Stop to come, so no later create word serves them. How many it kept
  size_t ForgetActorLooks(uint32_t actor);

  // ADR-068 rung 3 (the script record): the release each cell last saw
  // until its next grant (wire-rules script_state; ApplyHostDecisions notes
  // the release and the grant); ActionListener::OnScriptState asks it for
  // each reported record
  skymp::rules::ScriptStates& GetScriptStates();

  // ADR-068's trigger entry channel: each presser's accepted
  // enters it has not left, by trigger (wire-rules trigger_entry::Entries;
  // the disconnect forgets a player's); ActionListener::OnTriggerEntry asks
  // it for each reported entry, so a leave pairs with its enter
  skymp::rules::TriggerEntries& GetTriggerEntries();

  // ADR-035: the cell host table (wire-rules
  // cells, through the bridge). The facts: a game's CellLoaded report
  // (OnCellLoaded), the server's grid for the player (RefreshReach: its 3x3
  // of exterior cells, or its interior, recomputed when its grid square
  // moves, before a report is judged and every second), the clock
  // (TickCellHosts: a grace that ran out passes its cell on) and a departure
  // (the disconnect). The decisions go to the games as HostGrant and
  // HostRelease, and the actors of the cell flip their hosted flag.
  void OnCellLoaded(MpActor& player, uint32_t cell, bool loaded);
  // a dead player
  // hosts nothing; its cells start their grace at the death and it is a
  // candidate again when it stands
  void OnDeathState(MpActor& actor, bool isDead);
  void RefreshReach(MpActor& player);
  void TickCellHosts(uint64_t nowMs);
  // ADR-050 decision 2: a hosted NPC whose
  // server number reached zero dies by the server's word when its host
  // reported nothing within MpActor::kPendingDeathMs
  void TickDeaths(uint64_t nowMs);
  // "The body's rest", ADR-067: a corpse
  // whose settle window passed with no two agreeing samples from its owner
  // is at rest where the record has it (MpActor::SettleBodyIfDue); its row
  // stays as it stood (physics rung 5a: no clock returns a row)
  void TickBodies(uint64_t nowMs);
  // ADR-063: an NPC's thrall is
  // its caster's host's (ClaimReanimated names the host its commander); one
  // whose caster another game now runs (its cell passed, or it crossed into
  // another host's cell) dies by the server's word, as at its commander's
  // departure (MpActor::KillThrall). A caster in a cell nobody hosts keeps
  // its thrall. Every second, beside TickCellHosts
  void EndLostNpcThralls();
  // ADR-052: a player's claim on an NPC for a
  // dialogue, the per-actor row beside the cell's host; the word follows.
  // ADR-073 decision 6 (step 5a): the row holds its actor for a talk,
  // a quest's leads or a scene, outlives a grant into its cell and ends with
  // its last purpose (wire-rules cells::Purpose); the verdicts in the
  // bridge's code order
  enum class ClaimVerdict
  {
    Granted,
    Held,
    Unloaded,
    Reclaimed,
    // a lead from a player that does not simulate the actor
    NotSimulator,
    // a lead past the row's MAX_LEADS quests
    Full,
    // a purpose code the rules do not know
    NoPurpose,
    // the actor is leaving its furniture on its simulator's engine
    // (ADR-063): the claim waits for the stand, judged again then
    // (HostKind::ClaimWaited)
    Waiting
  };
  // what a claim or a release is for: `kind` 0 a talk, 1 the lead of `quest`
  // through its alias `alias` (the server's read), 2 the scene `scene` of
  // `quest`, 3 a crime's witness; a release reads the lead's quest or the
  // scene alone. `fought`: a crime's witness whose last recorded combat
  // target (its simulator's state report, R2) is the claimant's player, the
  // fight's target owning the fight (ADR-063), so another player's row
  // holding it for a crime's witness alone gives way
  struct ClaimPurpose
  {
    uint8_t kind = 0;
    uint32_t quest = 0;
    uint32_t alias = 0;
    uint32_t scene = 0;
    bool fought = false;
  };
  ClaimVerdict ClaimActor(MpActor& claimant, MpActor& actor,
                          const ClaimPurpose& purpose);
  // what a release did, in the bridge's code order: nothing held for that
  // purpose, the purpose ended with the claim standing for its others, or
  // the claim ended (the cell's rule names the simulator again). `why` is a
  // lead's release's (the holder's own report, R2): 0 a
  // release, 1 its game left the quest's own packages, 2 its game unloaded
  // the actor; on any other purpose, or past 2, nothing is held
  enum class ClaimRelease
  {
    NotHeld,
    Kept,
    Ended
  };
  // ADR-063: `reporter`'s engine reports `actor`'s sit state `sit`
  // (SIT_SLEEP_STATE, R2): from its simulator, a furniture exit (4 or 8)
  // holds a claim that would move it until the stand or
  // wire-rules cells::EXIT_HOLD_MS, and the stand judges a waiting claim
  void NoteSitState(MpActor& actor, MpActor& reporter, uint8_t sit);
  ClaimRelease ReleaseClaim(MpActor& claimant, MpActor& actor,
                            const ClaimPurpose& purpose, uint8_t why = 0);
  // ADR-073 decision 6: `rider`'s game mounted `actor`: it simulates the
  // actor for the ride, wherever the ride goes, and every game that hears
  // the actor is told who rides it (the word on the actor, `riddenBy`).
  // `rider` dismounted: the row ends, the cell's rule names the simulator
  // again and the same games hear that nobody rides it. A row that ends
  // another way (the rider's departure, the actor's death) is told by
  // SyncRiderWord.
  ClaimVerdict ClaimMount(MpActor& rider, MpActor& actor);
  ClaimRelease ReleaseMount(MpActor& rider, MpActor& actor);
  // The word on `actor` as the owner table stands: who rides it, or nobody,
  // to every game that hears it, once per change.
  void SyncRiderWord(MpActor& actor);
  // ADR-073 decision 6: the world's record took `quest`'s stop, so its
  // leads and the claims of its scenes end; `quest`'s alias `alias` now names
  // `refr` (0 a clear), so a lead that read it on another actor ends. The
  // words of the ends go out here (a claim's ClaimEnded)
  void QuestStopped(uint32_t quest);
  void AliasFilled(uint32_t quest, uint32_t alias, uint32_t refr);
  // ADR-060: a commanded NPC is simulated by
  // its commander's game until that engine ends the effect, the thrall's
  // death on the engine's own timer, with no lease. `commander` is the seat
  // whose engine ran the spell (the caster
  // when a user plays it, else the caster's host). The word is UpdateHoster
  // to every listening game,
  // with no SendActorKeyframe ahead of it: the grant runs on a dead record
  // (the reanimate's hit), which a promote never places (a body is never
  // moved; the client's dead hold), so the keyframe would place
  // nothing
  // `recordSeconds` is the record's duration of the spell's Reanimate
  // effect, named in the claim's log line alone: never a lease, and since
  // ADR-060's amendment no side of the departure either, every
  // thrall dying by the server's word at its commander's departure
  // (wire-rules cells.rs gone, MpActor::KillThrall). A grant on a dead body
  // ends its fights without a notice (ADR-077 decision 4: a raised
  // body's side counts its strikes from the raise, and a dead actor's
  // fights are over in every engine)
  ClaimVerdict ClaimCommanded(MpActor& commander, MpActor& actor,
                              uint32_t recordSeconds);
  // ADR-060's return: of `actors`, every one whose record's
  // Reanimate state names `player` its caster, alive, a full thrall's, in a
  // cell `player`'s game has loaded and under no live command, is commanded
  // by `player` again (wire-rules cells.rs returning, the record the dormant
  // row), whoever hosts its cell; each claim's word follows, a keyframe to
  // the caster's game when it sees the thrall already and UpdateHoster to
  // every listening game. The actors claimed. Since ADR-060's amendment of
  // its departure clause, the caster's departure
  // and a restart kill every thrall, so
  // no living thrall waits for its caster and this claims none; it stays
  // until the chaff pass, and nothing depends on it
  std::vector<uint32_t> ReturnThralls(MpActor& player,
                                      const std::vector<MpActor*>& actors);
  // the player commanding `actor` (ADR-060), 0 when none: whose report of
  // the thrall's death is its effect's end
  uint32_t CommanderOf(const MpActor& actor) const;
  // ADR-077: a player, their summons and their thralls
  // are one side: the player who owns `minion`, 0 when no player does or
  // the minion is dead. A minion is a player's summon (the minions table,
  // written at OnSummonStart for a player's own report alone and gone at
  // its dispel) or a player's thrall (CommanderOf, unless its raise's stamp
  // names another caster: an NPC's raise, its host's command). An NPC's
  // summon or thrall is no player's: the summon row and
  // HostOf name its host's player, who simulates it and owns nothing of it.
  // The one question every rule asks of a summon or thrall's owner
  // (NotifyHostility first). The minions table is the live sprint's
  // stopgap: a later change reads a summon's owner from its row in the
  // summon rule (wire-rules summons.rs) and deletes the table
  uint32_t OwnerOf(const MpActor& minion) const;
  // ADR-077 decision 4: the player on whose side
  // `actor` fights: itself when a user plays it, its owner (OwnerOf) when a
  // user plays that owner, nullptr otherwise (an NPC, an NPC's summon or
  // raise, a dead minion, a minion whose owner left). The one mapping from
  // an actor to a side: NotifyHostility's hit between two sides and
  // TickFights' ends of a sides' fight ask it
  MpActor* SideOf(MpActor& actor);
  // ADR-060: a
  // player's load door is the server's teleport (MpObjectReference's
  // ProcessActivateNormal), so the engine's door transit, which keeps a
  // commanded actor with the player in single player, never runs, and the
  // player's game drops the thrall it left outside ("demote 13491: the
  // engine had it at ... in 3c", c1 04:05:18.267). Every actor `commander`
  // commands (CommanderOf), alive and standing in `fromWorldOrCell` within
  // kThrallDoorReach of `fromPos`, goes through `door` with it: the
  // command's row to the destination (MayMoveActor with the commander as
  // the reporter, which a claim takes into any cell, ADR-052, so its
  // simulator stays the commander there), then the record to the landing
  // by MpActor::Teleport's three sets without its message (the actor has no
  // game of its own: its old grid's games are told the move and dropped,
  // and the landing's subscribe carries it to the commander's game, whose
  // command upkeep asks the engine's command again). Which actors the
  // engine keeps with the player through a door, and from how far, is
  // not read from the engine; one exterior cell's span stands for it. The
  // actors taken
  std::vector<uint32_t> TakeThrallsThroughDoor(
    MpActor& commander, uint32_t door, uint32_t fromWorldOrCell,
    const NiPoint3& fromPos, uint32_t destWorldOrCell, const NiPoint3& destPos,
    const NiPoint3& destRot);
  // any claim on `actor` ends (its death, or a respawn its simulator's
  // engine did not stand): the claimant it had, 0 for none; the cell's rule
  // names the simulator again and the word follows, with no keyframe
  // ADR-052 decision 3 as amended
  // (ADR-063: the caster's row owns its summon): `caster`'s game
  // reports the summon its engine placed (its local id, base, effect, spell,
  // place and the time left). Judged by wire-rules summons (each refusal an
  // E_SUMMON_*); accepted, the server places its own actor of the base at
  // the place, records the caster's Summon row, and the create word carries
  // props.ownLocal to the caster alone (its game simulates the engine's own
  // summon through the bind) and a puppet to every other game.
  // `caster` is the reporting game's player, the summon's
  // owner, and `npc` the NPC that cast it when its host reports an NPC's
  // summon (null for the player's own): the row, the bind and the end stay
  // the reporting game's, and the NPC names the summon in the log
  void OnSummonStart(MpActor& caster, const struct SummonMessage& msg,
                     const MpActor* npc = nullptr);
  // the caster's report of its summon's end (its timer, or the engine's
  // Finish after its death): the summon dispels on every game but the
  // caster's, which saw its engine's own end; `npc` as OnSummonStart's
  void OnSummonEnd(MpActor& caster, const struct SummonMessage& msg,
                   const MpActor* npc = nullptr);
  // the summon's dispel, all four ends' one shape (the end report, the
  // backstop, the caster's departure, the restart's sweep): Kill if alive
  // (its death reaches every game), Actor.SetAlpha(0.0, true) to every
  // listening game but the caster's, then the delete after the fade's GMST
  // seconds, which sends DestroyActor; the row and the record go with it
  void DispelSummon(MpActor& summon, const char* reason);
  // the summon `actor` is gone another way (its actor already deleted, a
  // bad record): its table row and its cells row go, nothing else
  void ForgetSummon(uint32_t actor);
  uint32_t ReleaseAnyClaim(MpActor& actor);
  // ADR-060: `actor` stands again by its
  // simulator's engine (ActionListener::OnHostedActorState's resurrection
  // branch, a reanimation's own get-up): the death cleared without a
  // teleport, any claim on it kept. Every other respawn (the fate's sweep,
  // the console's Resurrect, the lab's respawn-ref) ends any claim on the
  // actor in OnDeathState, so a command its engine never stood names no
  // commander on the living actor
  void ResurrectByHost(MpActor& actor);
  // the actor's record (its
  // transform and flags, as a movement message) to the game about to
  // simulate it, reliable and ahead of the hoster word on the same channel,
  // so its promote places the copy at the record and its first report comes
  // from there (the pass sends the passing report itself; a grant, a claim,
  // a release and a lease end send this). Nothing is sent to a game with no
  // user.
  void SendActorKeyframe(MpActor& actor, MpActor& to);
  // ADR-058, A1 to A7 of ADR-071 decision
  // 2: one simulating seat per physics prop, the cell's host by default,
  // the toucher while it moves, a grabber while its engine holds it, the
  // host by name from its own wake of a resting prop until its rest; every
  // change a word, no clock lapsing a row; the owner table's "prop" rows
  // (wire-rules props). The handlers gather the facts (the reference, its
  // cell, the claimant) and ask here; the words go out through
  // SendPropOwnerWord and AnswerPropWord.
  enum class PropClaimVerdict
  {
    Granted,
    Held,
    Same,
    // another seat streams the prop awake and the touch is no grab (A3: a
    // non-owner's contact never takes a moving prop; a trap body's second
    // firing among them, the first firing wins)
    Moving,
    // the claimant's game reported the prop's cell unloaded and not loaded
    // since, nor had it back in its reach: a late claim, refused until then
    // (the unload is a state, not a moment)
    Away,
    // the holder's word that its trigger emptied (touch 5): the host's again
    // at the epoch PropEpochOf reads, the word to every listener
    Released
  };
  // A world body (since physics rung 4,
  // by any touch, ActionListener's PropKindOf) is claimed here like any prop
  PropClaimVerdict ClaimProp(const MpActor& claimant,
                             const MpObjectReference& prop, uint32_t cell,
                             uint8_t touch);
  // A pickup is a take (ADR-071 decision 2's table): `picker`'s activation
  // of the item `prop`, which gives the item and deletes a server-made
  // reference for every seat, judged by the claim's rows for a touch that is
  // no grab; it changes no row (wire-rules props' pickup)
  enum class PropPickupVerdict
  {
    Taken,
    // another player holds the prop grabbed
    Held
  };
  PropPickupVerdict PropPickup(const MpActor& picker,
                               const MpObjectReference& prop) const;
  enum class PropTransformVerdict
  {
    Accepted,
    NotOwner,
    // no cell at the sample's point: refused whoever sends it (ADR-071
    // decision 6's conservation)
    Outside,
    TooFast,
    // taken, and the owner's rest returned the prop to the cell's host at a
    // new epoch: the word with player 0 goes out (A4)
    Returned,
    // an asleep sample past the step budget, clamped and taken (ADR-071
    // decision 6, physics rung 2, in rung 1's RestRefused's place): the
    // record moves the outcome's `allowed` units toward the sample and the
    // prop is the host's again at the outcome's epoch, the word with player 0
    Clamped,
    // woken: the host's own awake sample of a prop that was not its live
    // row (a resting prop its engine moved); the row is the host's at a new
    // epoch and the word names the host BY ID, so a host change leaves the
    // old host streaming until its rest (A7)
    Woken,
    // a wake by a sender whose game reported the sample's cell unloaded and
    // not loaded or reached since: an unloading host in its grace waking the
    // prop it just left; refused (a live owner's own stream passes)
    Away,
    // a resting prop in a cell nobody hosts: it freezes at the record
    Frozen,
    // the sample names an epoch below the prop's (a sample of an earlier
    // tenure) or above it (a word the server never said): dropped whoever
    // sent it (ADR-066 decision 4: by the epoch first)
    Stale,
    Future,
    // the owner's sample at the prop's epoch whose sequence is not newer than
    // its last accepted one there (a repeat, or an unreliable sample
    // overtaken in flight): dropped, no fault
    Late
  };
  // The rule's answer to a sample: the verdict, the prop's owner epoch after
  // it (the word's at a return, a clamp or a wake) and a clamp's distance.
  struct PropTransformOutcome
  {
    PropTransformVerdict verdict = PropTransformVerdict::Accepted;
    uint32_t epoch = 0;
    float allowed = 0.f;
  };
  // `sender`'s sample of `prop` landing in `cell` (0 for none), judged by
  // the host of `recordCell` (the cell the record stands in, read from the
  // host table), under the word's `epoch`, numbered `seq`, read at `tMs` on
  // the owner's clock, the body asleep or not and held or not, `moved` units
  // from the record (the rule's step budget)
  PropTransformOutcome PropTransform(const MpActor& sender,
                                     const MpObjectReference& prop,
                                     uint32_t cell, uint32_t recordCell,
                                     uint32_t epoch, uint16_t seq,
                                     uint32_t tMs, bool asleep, bool held,
                                     float moved);
  // The prop's live row's owner (awake or held), else 0: who the word a
  // listener arriving at the prop gets names (onSubscribe), the host's own
  // live row by its id like any other's.
  uint32_t PropLiveOwner(const MpObjectReference& prop) const;
  // The host of the cell `prop`'s record stands in, else 0: the owner
  // table's default owner, worded as player 0.
  uint32_t PropCellHost(const MpObjectReference& prop) const;
  // Who simulates `prop` where its record stands: the toucher while awake or
  // held, else its cell's host, else 0.
  uint32_t PropOwnerOf(const MpObjectReference& prop) const;
  // The prop's owner epoch, up at every word (a grant, a return, the host's
  // wake, a departure, an unload) and at a body's death, rest and end (with
  // no word in 5a); 0 before any.
  uint32_t PropEpochOf(const MpObjectReference& prop) const;
  // "The body's rest", physics rung 5a, ADR-071 decision 5: a dead actor's row
  // is owned by the death's
  // simulator: a body is a row of the prop table from its death to its
  // stand-up, so PropOwnerOf names whose samples move the corpse
  // (OnUpdateMovement's body branch) and a departure or an unload returns
  // the row with its word as any prop's. The death (MpActor's settle, R0,
  // the server's own fact, no claim): the row `simulator`'s (the engine that
  // simulated the actor then, 0 for none) in the cell the body died in, awake
  // at a new epoch, or nobody's (its cell's host by default) for 0, for a
  // simulator no user plays (a departed host in its grace) or for one whose
  // game has that cell unloaded. No word goes out from here: since physics
  // rung 5 the bodyWord hook (Init) words the death and the rest to every
  // listener, so each seat holds the body's epoch. Returns the epoch.
  uint32_t BodyDied(const MpActor& body, uint32_t simulator, uint64_t nowMs);
  // The dwell's rest (MpActor::NoteBodySample, never the settle window's
  // end): a live row the host's again, asleep, at a new epoch, returned (the
  // bodyWord hook words it); 0 when no live row stood.
  uint32_t BodyRested(const MpActor& body);
  // The body stood again (Respawn's ClearBodyRest): its row gone and the
  // epoch up, returned (epochs outlive rows); 0 when no row stood.
  uint32_t BodyEnded(const MpActor& body);
  // The word PropOwner {refr, player, epoch} to every listener of the prop
  // with a user but `exceptActor` (0 for none), reliable; player 0 names the
  // cell's host by default (A4). Returns how many were told.
  size_t SendPropOwnerWord(uint32_t refr, uint32_t player, uint32_t epoch,
                           uint32_t exceptActor = 0);
  // The current word (the live owner or 0, the epoch) to one user, at most
  // once per prop per second: the answer to a refused claim, so a seat whose
  // word diverged hears who owns the prop (A5).
  void AnswerPropWord(Networking::UserId user, const MpObjectReference& prop);
  // The current word and then the record (SendPropRecord) to one user, on
  // the one reliable ordered channel, under AnswerPropWord's limit of one a
  // second per prop: the answer to a refused sample (ADR-071 decision 6:
  // every refusal answered with the record), so the sender's word and copy
  // heal to the prop's owner and the record.
  void AnswerPropRecord(Networking::UserId user,
                        const MpObjectReference& prop);
  // The record as a sample, reliable, to one user: PropTransform at seq 0
  // (the mark no client may send), tMs 0, no velocity and no bones, at the
  // record's position and angle under the prop's epoch, asleep while no live
  // row moves the prop, held as the row's grab. A clamp's sender gets it
  // unlimited, as the clamp's outcome; AnswerPropRecord sends it limited.
  // It also rides behind a game-file prop's create
  // word, unlimited, once the record holds play (MpObjectReference::
  // PoseRecorded; onSubscribe in Init), to every new listener but the prop's
  // live owner; a game-file prop still at its REFR's placement gets none, and
  // the client leaves its engine's settle of that placement where it rests
  // (within propService.ts's FILE_SETTLE_UNITS).
  void SendPropRecord(Networking::UserId user, const MpObjectReference& prop);
  // ActorSightings, TES3MP's actor list: a
  // host's engine has a game-file actor the server holds no record of, or
  // holds elsewhere (a resident placed in its house, walked outside by its
  // schedule). If `reporter` hosts the cell of the sighted position and no
  // other game hosts the actor where the record stands, the record is
  // loaded on demand and placed there; its CreateActor and word follow.
  void OnActorSighting(MpActor& reporter, uint32_t refrId,
                       uint32_t worldOrCell, const NiPoint3& pos,
                       const NiPoint3& rot);
  // "attempted to
  // kill a bandit outside bleakfalls. all damage was ignored": the host's
  // roster naming the bandit reached the server in the grant's own
  // millisecond (20:00:51.189Z) and was dropped as nobody's; the next came
  // ten seconds later, after the player had died. A sighting dropped for a
  // missing host is held per cell, one entry per (reporter, reference), for
  // kHeldSightingMs; the grant replays the new host's own entries here
  // (ApplyHostDecisions calls it after the flags flip) and keeps another
  // reporter's for that reporter's own grant while they last. A sighting of
  // another game's cell is never held. The hold is bounded three ways (the
  // train's review, it grew with no total, no sweep and no
  // clear at a disconnect): per cell (kHeldSightingsPerCell), in total
  // (kHeldSightingsTotal; full, the oldest entry anywhere makes room, said
  // once in ten seconds) and in time (SweepHeldSightings, from the
  // once-a-second tick, drops the expired); a reporter's disconnect forgets
  // its entries (ForgetHeldSightings).
  void ReplayHeldSightings(uint32_t cell, MpActor& host);
  void SweepHeldSightings(uint64_t nowMs);
  void ForgetHeldSightings(uint32_t reporter);
  // every held entry, or `cell`'s alone (the tests' and the lab's reading)
  size_t HeldSightingsCount(std::optional<uint32_t> cell = std::nullopt) const;
  static constexpr uint64_t kHeldSightingMs = 30'000;
  static constexpr size_t kHeldSightingsPerCell = 64;
  static constexpr size_t kHeldSightingsTotal = 1024;
  // The move order OnActorSighting gives a sighter's own copy of an actor
  // (TESModPlatform.moveRefrToPosition to the record), counted per sighter
  // and actor: kCopyMoveBurst orders kCopyMoveReaskMs apart, then one in
  // kCopyMoveSpacingMs. The native does nothing while a login's load blocks
  // it (PapyrusTESModPlatform.cpp's moveRefrBlocked), so an order lost there
  // goes again at the copy's next sighting, the view's gate sighting it again
  // on that cadence; a copy that never takes it is not ordered at every
  // roster. True when an order may go at `nowMs`, which then counts it. A
  // sighter's leave forgets its own (ForgetCopyMoveOrders), so its next
  // login's load block meets the first five again.
  bool TakeCopyMoveOrder(uint32_t sighter, uint32_t refrId, uint64_t nowMs);
  void ForgetCopyMoveOrders(uint32_t sighter);
  static constexpr uint32_t kCopyMoveBurst = 5;
  static constexpr uint64_t kCopyMoveReaskMs = 1'500;
  static constexpr uint64_t kCopyMoveSpacingMs = 60'000;
  // Where the players' round trips come from (IServer::GetRttMs, -1 while
  // unknown), read every tick for the table's ranking; none installed, no
  // round trip is known and the earliest loaded takes a cell.
  void SetRoundTripSource(std::function<int64_t(Networking::UserId)> source);
  // the user's smoothed round trip in milliseconds through that source, -1
  // while unknown or with none installed (ADR-096's rewind)
  int64_t RoundTripMs(Networking::UserId userId) const;
  // Where each connection's silence comes from (IServer::GetSilenceMs, the
  // milliseconds since its last message, -1 while unknown), read every
  // tick: a user silent for kStaleHostMs is stale (its hosted cells start
  // their grace, it is no candidate, its loaded set kept), and heard again
  // it is revived (a candidate again; a grace of its own still running is
  // disarmed). A quitting host: a game killed, crashed or
  // quit sends netcode no disconnect and held its village for the
  // transport's timeout plus the grace, about 24 s. None installed, only
  // the disconnect ends a host's tenure.
  void SetSilenceSource(std::function<int64_t(Networking::UserId)> source);
  // the silence that makes a host stale: four seconds is thirty missed
  // reports at the client's 130 ms cadence (a game's first loads after a login
  // were silent 3.1 to 4.8 s,
  // before it hosted anything, so only a host is marked; no mid-session
  // loading screen was silent that long; the kill passed its cell 8.7 and
  // 9.4 s after the last report against 24 s before). The silence is the
  // smaller of netcode's time since any packet and the time since a message.
  static constexpr int64_t kStaleHostMs = 4'000;
  // Who hosts `cell` (hosted false while nobody; the epoch kept).
  skymp::rules::CellHost GetCellHost(uint32_t cell) const;
  // ADR-095 decisions 1 and 4: the grant epoch at which a reference's
  // record was last reset by its cell's reset (0 for never), the
  // once-per-grant bound of wire-rules reset's `judge`. In memory alone: a
  // restart's next grant resets it again, as the engine's next reset would
  uint32_t GetResetEpoch(uint32_t refrId) const
  {
    const auto it = resetEpochs.find(refrId);
    return it == resetEpochs.end() ? 0 : it->second;
  }
  void SetResetEpoch(uint32_t refrId, uint32_t epoch)
  {
    resetEpochs[refrId] = epoch;
  }
  // `mp host`: how `cell`'s current
  // grant came, by the rule the lab reads the cell-host lines with
  // (a cell's last grant): "fresh" when it came with
  // nobody hosting (the first since the server started, or after the cell
  // went unhosted), "inherited" when another host's stop came before it
  // (that seat loaded the cell as a guest first), "none" before any grant.
  // ApplyHostDecisions notes each grant, stop and unhosting of a cell here.
  enum class CellHostNote
  {
    Grant,
    Release,
    Unhosted
  };
  const char* GetCellGrantKind(uint32_t cell) const;
  void NoteCellHostDecision(CellHostNote note, uint32_t cell);
  // Every player actor whose game reports `cell` loaded (its CellLoaded
  // reports, OnCellLoaded), lowest id first: the games that show what
  // stands in it, the listeners of a script call's subject the server holds
  // no reference for (ADR-068, ActionListener::OnScriptCall)
  std::vector<uint32_t> GetCellLoaders(uint32_t cell) const;
  // ADR-049 decision 3: the fates of the
  // game-file actors in the grid squares around `player`'s own, kFateRing
  // out (the engine attaches a 5x5 of cells; the grid's squares truncate
  // toward zero, so three squares cover it on the negative side too), sent
  // once per square per player as ActorFate ahead of the engine's own roll;
  // the chunks are loaded first with the player's level as the roll's.
  // Runs at every square change (RefreshReach).
  void SendFates(MpActor& player, uint32_t cellOrWorld, const NiPoint3& pos);
  static constexpr int16_t kFateRing = 3;
  // ADR-049 decision 1: the
  // level the fate pass rolls `loader`'s fresh squares at, by the server
  // setting npcRollLevel (WorldState): "loader", the loader's own level (the
  // engine's input, option A); "party-mean" (the default), the mean, rounded
  // down, of the levels of the players within kFateRing squares of the
  // loader's square in the same world or cell, the loader among them, or of
  // every player online when no near player has a record; "party-min", the
  // lowest of the same; "fixed", npcRollLevelFixed for everyone (a designed
  // difficulty). Clamped at 1. The encounter zone's clamp is ADR-049's owed
  // read.
  uint16_t FateRollLevel(MpActor& loader, uint32_t cellOrWorld, int16_t sx,
                         int16_t sy);
  // the
  // roll belongs to the actor, not to the grid square. A game-file actor
  // with no roll yet (MpActor::CanRollFate) rolls at `loader`'s level
  // (FateRollLevel at the loader's square, the pass's own) where its record
  // first reaches a game: the pass's walk (SendFates, `walker` the game its
  // batch carries the fate to) and its create word (WorldState::
  // onActorSubscribe, ahead of the word). The fate rides ahead of each of
  // the actor's create words (onSubscribe), so this sends it to the games
  // whose pass has fated the actor's square and that get no create word now
  // (the ring beyond its 3x3), as that pass will not come there again; the
  // rest hear it at their own pass. A game can hear one roll again (a create
  // word, then its pass), which it takes for free while the fate is the
  // same. True when the actor rolled here
  bool EnsureFated(MpActor& actor, MpActor& loader,
                   const MpActor* walker = nullptr);
  // Every cell the table knows, by cell id, for the lab's reading
  // (mp.get(0, "cellHosts")).
  struct CellHostEntry
  {
    uint32_t cell = 0;
    bool hosted = false;
    uint32_t player = 0;
    uint32_t epoch = 0;
  };
  std::vector<CellHostEntry> GetCellHosts() const;
  // Every follow (ADR-047): an actor a
  // host simulates in a cell nobody hosts, for the lab's reading; a margin
  // hold; or a claim with its purposes (ADR-052, ADR-073 decision 6)
  struct CellFollowEntry
  {
    uint32_t actor = 0;
    uint32_t player = 0;
    uint32_t cell = 0;
    // a claim's: it holds a talk, a crime's witness, the quests whose leads
    // it holds, its scene (0 for none) and its owner epoch at the grant
    // (ADR-066 decision 1)
    bool talk = false;
    bool witness = false;
    std::vector<uint32_t> leads;
    uint32_t scene = 0;
    uint32_t epoch = 0;
  };
  std::vector<CellFollowEntry> GetFollows() const;
  // The cell-change rule (ADR-047):
  // `sender`'s report moves `actor` (an actor no user plays) to `destPos`
  // in `destWorldOrCell` from the cell its record holds. Inside the cell
  // the sender simulates (as its host, or as the actor's follower), or
  // into a cell it hosts: Accept. Into a cell nobody hosts that the sender
  // vouches for (an adjacent exterior square its game has loaded, or a door:
  // an interior at either end, any actor's): Follow, recorded in
  // the table; the sender simulates the actor there until the cell is
  // granted, it unloads the cell or leaves. Pass (ADR-047 decision 4
  // (d)): the simulator's adjacent crossing into another live host's cell,
  // the record moving there and the simulation passing to that host at
  // once, the word flipped both ways (OnUpdateMovement). Anything else:
  // Refuse.
  enum class MoveVerdict : uint8_t
  {
    Refuse = 0,
    Accept = 1,
    Follow = 2,
    Pass = 3
  };
  MoveVerdict MayMoveActor(const MpActor& sender, const MpActor& actor,
                           uint32_t destWorldOrCell, const NiPoint3& destPos);
  // The same verdict without recording anything (no follow written or
  // ended): the door's pre-check, before the host's engine is asked to walk
  // the actor through; the follow is recorded by the host's report.
  MoveVerdict WouldMoveActor(const MpActor& sender, const MpActor& actor,
                             uint32_t destWorldOrCell,
                             const NiPoint3& destPos) const;
  // Who simulates `actor` where its record stands: the cell's host, else
  // its follower, else 0.
  uint32_t SimulatorOf(const MpActor& actor) const;
  // The follow switched off (server setting cellFollow false): a move into
  // an unhosted cell is refused, as it was before the follow.
  void SetFollowEnabled(bool enabled);

  void NotifyGamemodeApiStateChanged(
    const GamemodeApi::State& newState) noexcept;

  void SetPrivateKey(const std::string& keyId, const std::string& pkeyPem);

  void EnableGamemodeDataUpdatesBroadcast(bool enable);

  void SetPacketHistoryRecording(Networking::UserId userId, bool value);
  PacketHistory GetPacketHistory(Networking::UserId userId);
  void ClearPacketHistory(Networking::UserId userId);
  void RequestPacketHistoryPlayback(Networking::UserId userId,
                                    const PacketHistory& history);

  static MessageSerializer& GetMessageSerializerInstance();

private:
  std::unordered_map<uint32_t, uint32_t> resetEpochs;

  // the hold behind OnActorSighting: `reporter`'s sighting of `refrId` in
  // `cell`, which has no host yet (ReplayHeldSightings above)
  void HoldSighting(uint32_t reporter, uint32_t cell, uint32_t refrId,
                    uint32_t worldOrCell, const NiPoint3& pos,
                    const NiPoint3& rot);
  void Init();

  enum class UserType
  {
    User,
    Bot
  };

  void AddUser(Networking::UserId userId, UserType userType,
               const std::string& guid);

  void HandleMessagePacket(Networking::UserId userId,
                           Networking::PacketData data, size_t length);

  void InitActionListener();

  void TickPacketHistoryPlaybacks();
  void TickGameTime();
  void TickFightsEverySecond();
  void TickCellHostsEverySecond();
  // the release of every served sentence of a player in the world, once a
  // second
  void TickJailsEverySecond();
  void TickBondsEverySecond();
  // the placements' clock from
  // Tick; one object placed (0 when it could not be), a set's forms deleted
  void TickPlacementsOften();
  uint32_t PlaceSpellObject(const skymp::rules::PlacementRow& row);
  void RemoveSpellPlacedSet(uint64_t set, const char* why);
  // shape A: the requests the rule queued at an accepted cast, one message
  // a set, to the caster alone
  void SendPlacementRequests();
  // the skills' AVSK rows from the game files
  // (AVOneHanded 0x44c to AVEnchanting 0x45d, one per ActorValue 6 to 23)
  void LoadSkillTable();
  void LoadWeatherPools();
  bool ApplySettingsWeatherPools();
  void LoadPerkTable();
  // ADR-068 rung 5: the quest scope's class over the game files, its
  // measurement line, and while it acts its composition into the shared
  // quests, the player globals and the script variables; the player globals
  // alone (the setting's, with the class's while it acts)
  void ComposeQuestScope();
  // the Story Manager's quests and the setting into quest_runs
  void ComposeStoryQuests();
  void ComposePlayerGlobals();
  void TickWeather();
  void SendWeatherWord(Networking::UserId userId);
  // the proc's records on both
  // and its cast in every game but the caster's; the reverse, with the
  // reason for the log
  void ConcealBond(const skymp::rules::BondBreak& bond);
  void UnconcealBond(const skymp::rules::BondBreak& bond, const char* why);
  // the proc's casts in every game but the caster's, sent by ConcealBond's
  // timer once the relayed bond cast has run there
  void CastBondProc(const skymp::rules::BondBreak& bond, uint32_t procId);
  // the proc's form id in this load order, 0 for none (or not loaded)
  uint32_t BondProcFormId(const skymp::rules::BondBreak& bond) const;
  void TickDeferredMessages();

  std::string SignJavaScriptSources(const std::string& src) const;

  struct Impl;
  std::shared_ptr<Impl> pImpl;
};
