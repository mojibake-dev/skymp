#pragma once

#include <RE/B/BSCoreTypes.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

// ADR-068 rung 5 (every seat's VM applies
// every stage; the live relay runs the fragment, a replay skips it)
// defines the acting scope. A
// stage, a start or a stop the server relays from another player's seat runs
// its fragment here for that player, the acting player: the seam
// (ScriptNatives.cpp OnCall, step (0)) reads the scope of the stack a native
// runs on, swaps the player's own actor (0x14) for the acting player's
// figure in the native's frame and Game.GetPlayer's result for it, and
// carries the scope to a stage, a start or a stop the stack sets (the
// propagation). Hosted.h's idiom: mutex-guarded, written with no game call,
// gated by one atomic Any() the seam reads before anything else. Three
// tables:
// - requests, (subject, stage or word) to the acting player: written by
//   setActingPlayer (PuppetApi.cpp) before the client applies a relay, and
//   by the seam's propagation (chained); taken by the quest stage sink
//   (FridaHooks.cpp) at the pair's event and by SendTriggerEvent
//   (ScriptState.cpp) for a relayed entry; read by getActingPlayer until it
//   expires, so the seat's report of a stage set inside a scope names the
//   scope's player (the C2S QuestStage's `acting`)
// - arms, a subject (a quest, a trigger) to its scope for kArmMs: a stack
//   whose root frame's self is the subject joins the scope at its first
//   native call inside the window (the seam's Join)
// - joined stacks, a stack id to its scope, kept while the stack runs: until
//   kJoinedMs after its last read of it (ScopeArm.h)
// Cleared at a game load (PapyrusTESModPlatform.cpp's load sink): a stack id
// names nothing in the new world. Beside them, rung 5's two per-player sets:
// the globals each player keeps, whose SetValue a
// scoped stack never runs here (PlayerGlobals below), and the quests
// each player keeps, whose own scripts' events the Papyrus event gate passes
// on every seat for its own player (PlayerQuests below).
namespace ActingScope {

// a request's stage beside a quest stage's 0 to 65535 (setActingPlayer's
// stage argument): a quest's start, its stop, and a relayed trigger entry
// (its subject the trigger, taken by SendTriggerEvent's arm)
constexpr int32_t kStart = -1;
constexpr int32_t kStop = -2;
constexpr int32_t kEntry = -3;
// a relayed activation, a guest's press of a scripted reference in
// a cell this seat hosts (its subject the pressed reference), taken by
// TESModPlatform.ArmActivation's arm before the client's own activate call,
// so the reference's OnActivate reads Game.GetPlayer() as the presser's
// figure (ScriptState.cpp ArmActivationImpl)
constexpr int32_t kActivation = -4;
// a relayed spoken line, a reference's line another game's engine voiced
// (ADR-063): its subject the line's topic info, armed at once by
// setRelayedScope with no acting player (root kRelayed), so the info's
// fragments, which this game's engine runs at the line's begin and end when
// it says the line on its own copy of the reference, are rooted at the relay
constexpr int32_t kSpoken = -5;

// ARM_MS, UNMEASURED (the code assumes a stage's arm joins its fragment's
// stack alone, one join per item, a word's every stack in the window;
// the refused joins, Line::kRefuse, would show it)
constexpr uint64_t kArmMs = 2000;
// JOINED_MS: a joined stack keeps its scope this long after its last read
// of it (ScopeArm::LapsesAt)
constexpr uint64_t kJoinedMs = 120000;
// a chained request's life (the seam's propagation): the client's suppress
// safety's 10 s, so a stage the VM queues on an unstarted quest still finds
// it, and the seat's report of the stage still reads it
constexpr uint64_t kChainedMs = 10000;
// setActingPlayer's ttl, at most
constexpr uint64_t kMaxRequestMs = 60000;
// the bounds, each table's oldest entry dropped past them
constexpr size_t kMaxRequests = 256;
constexpr size_t kMaxArms = 64;
constexpr size_t kMaxJoined = 256;

// the acting player: the figure this seat holds for it (its local form id,
// 0 when it is absent here: Game.GetPlayer then answers None in
// the scope) and its actor id as the server names it
struct Player
{
  uint32_t figure = 0;
  uint32_t serverId = 0;
  // the acting player's inventory as
  // the server records it, an item's base id to its count, carried in by a
  // relayed press's request (setActingPlayer's items, stage kActivation;
  // RelayedActivation's presserInventory), which the seam answers an item
  // count on the figure from (ScriptNatives.cpp, the acting-inventory hook).
  // Null when the request carried none: the count then runs on the figure as
  // before. Shared, so a scope copied into its joined stacks copies no map
  std::shared_ptr<const std::unordered_map<uint32_t, uint32_t>> items;
};

// a scope's root, what opened the chain it belongs to: kRelayed, a stage or
// a start or stop word another seat set, which this seat applies from the
// relay (setActingPlayer's request, taken by the quest stage sink, and its
// word's arm; setRelayedScope's, the same for a relay whose acting player is
// this seat's own or unnamed), so this seat is not the stage's cause seat;
// kTrigger, a relayed trigger entry this seat runs for the presser
// (SendTriggerEvent's arm), whose stages this seat's own engine sets, so
// this seat is their cause seat. A chained request or arm (the seam's
// propagation inside a scoped stack) inherits its parent scope's root
// unchanged. A scene start under kRelayed alone is skipped
// (ADR-073, with step 5a's scene claim:
// the cause seat starts the scene and claims its actors), and
// a start under kTrigger is this seat's own (step 5a's sceneStart, acting
// none): a trigger's host starts the trigger's scenes
// (defaultStartSceneTrigScript) and its stages' fragments' scenes (MS13's
// 38386 stage 10, Lucan and Camilla the host's). A default Scope's kTrigger
// skips nothing
enum class RootKind : uint8_t
{
  kRelayed,
  kTrigger
};

// a scope: its player, the arm that opened it (a sequence number, the
// lines' key: "the first three per scope") and its chain's root
struct Scope
{
  Player player;
  uint64_t seq = 0;
  RootKind root = RootKind::kTrigger;
};

// whether the scope names an acting player to swap in (setActingPlayer's,
// whose serverId is never 0): the seam's swaps of the player's own actor,
// Game.GetPlayer's return and the player globals' skip read it. False for
// setRelayedScope's scope, a relay this seat applies whose acting player is
// its own or unnamed: rooted kRelayed, nothing swapped
inline bool Swaps(const Scope& scope)
{
  return scope.player.serverId != 0;
}

// where a request came from: setActingPlayer's relay, or the seam's
// propagation inside a scoped stack (the sink's line says which)
enum class Origin : uint8_t
{
  kRelayed,
  kChained
};

struct Taken
{
  Player player;
  Origin origin = Origin::kRelayed;
  RootKind root = RootKind::kTrigger;
};

struct Joined
{
  Scope scope;
  // the stacks this arm joined so far
  uint32_t joins = 0;
  // the arm had joined its cap: the stack is left out of the scope
  bool capped = false;
};

// the steady clock in milliseconds (ScriptNatives.cpp's)
uint64_t NowMs();

// a request for the pair, replacing an older one, for ttlMs; root is the
// scope's root the sink's arm gives it when it is taken
void Request(uint32_t subject, int32_t stage, Player player, uint64_t ttlMs,
             Origin origin, RootKind root);
// the pair's request taken at its event: once (a taken request arms nothing
// again), nothing for none, a taken or an expired one
std::optional<Taken> Take(uint32_t subject, int32_t stage);
// getActingPlayer's read: the pair's request's server id until it expires,
// taken or not; 0 for none
uint32_t ServerIdOf(uint32_t subject, int32_t stage);
// any request, one atomic read: the sink asks it before it takes the lock
bool Requested();

// the subject armed for its player for ttlMs, replacing an older arm of the
// subject; the new scope answered for the caller's line. root is the
// scope's root (RootKind), carried by every stack the arm joins. maxJoins
// caps the stacks the arm joins (0 for no cap): a relayed trigger
// entry's arm joins at most the trigger's own attached scripts' handlers
// and a taken stage request's arm its
// fragment's own stack, one a passing item; stage, a stage's
// arm's, lets Widen find it
Scope Arm(uint32_t subject, Player player, uint64_t ttlMs, RootKind root,
          uint32_t maxJoins = 0, std::optional<int32_t> stage = std::nullopt);
// ends the subject's live arm at an event sent to the subject for `presser`
// when ScopeArm::EndsAt says the arm does not outlive that event: the stacks
// the event starts then join nothing. True when an arm ended
bool EndArm(uint32_t subject, uint32_t presser);
// a later item's event of the stage that opened the subject's live capped
// arm: the arm joins one stack more; false for none
bool Widen(uint32_t subject, int32_t stage);
// any arm, one atomic read
bool Armed();

// an arm or a joined stack, one relaxed load: OnCall's step (0) reads it for
// every native the game calls, and nothing more while it is false
bool Any();
// a joined stack's scope, nothing for a stack never joined or expired
std::optional<Scope> Of(RE::VMStackID stackId);
// the stack joined to the scope armed for its root frame's subject, nothing
// when no live arm names the subject, or a capped Joined (the stack left
// out, nothing stored) when the arm has joined its cap
std::optional<Joined> Join(RE::VMStackID stackId, uint32_t rootSubject);

// the lines a scope makes, each kind throttled on its own, so a scope's
// joins and swaps never spend the first lines of its Game.GetPlayer returns
enum class Line : uint8_t
{
  kJoin,
  kSwap,
  kReturn,
  kChain,
  kSkip,
  kRefuse
};
// a scope's line of that kind is due: its first three and every hundredth of
// the kind overall (the map of counts cleared past 1024 keys)
bool LineDue(uint64_t seq, Line line);

// the expired entries dropped, from the platform's per-frame tick
// (ScriptNatives::Tick); two atomic reads when every table is empty
void Sweep();
// every table emptied (a game load)
void Clear();

struct Counts
{
  size_t requests = 0;
  size_t arms = 0;
  size_t joined = 0;
};
// the tables' sizes, for the setter's line
Counts Count();

// Per-player globals (world
// scripts call into the per-player quests' scripts, VC01's and C03Rampage's
// VampireCure among them): the globals each player keeps (PlayerGlobals
// 45's watch list, with the marked quests' globals composed into it:
// PlayerIsVampire, VampireFeedReady), replaced whole by setPlayerGlobals
// (PuppetApi.cpp). Inside another player's acting scope the seam skips a
// GlobalVariable.SetValue on one (ScriptNatives.cpp), so a relayed fragment
// that reaches a per-player script never writes this seat's own player's
// global. Mutex-guarded, the size kept for a read with no lock; empty by
// default
namespace PlayerGlobals {
void Set(const std::vector<uint32_t>& globalFormIds);
bool Is(uint32_t globalFormId);
size_t Count();
}

// Another player's own globals, by its figure here: the values the server
// sends to every game that sees the figure (PlayerGlobals' `actor`), which
// skymp5-client completes (for each global the players keep, the player's
// recorded value, else this game's own value before its own player's were
// set) and hands over whole per figure by setFigureGlobals (PuppetApi.cpp).
// Inside that player's acting scope the seam answers a
// GlobalVariable.GetValue of a player's own global from here
// (ScriptNatives.cpp, OnStaged; ActRoute::ReadsActingPlayers). A figure with
// no table, or a global its table lacks, answers nothing, and the read runs
// here as written. Mutex-guarded; the figures held are bounded, and the
// table starts over past the bound
namespace FigureGlobals {
void Set(uint32_t figureFormId,
         const std::vector<std::pair<uint32_t, float>>& values);
std::optional<float> Get(uint32_t figureFormId, uint32_t globalFormId);
size_t Count();
}

// ADR-068 rung 5's full build: the per-player quests, the
// server's derived playerQuests (PlayerVampireQuest, PlayerWerewolfQuest and
// the census's others), replaced whole by setPlayerQuests (PuppetApi.cpp).
// The rule is ownership: each seat runs its own player's per-player quests,
// so the Papyrus event gate (FridaHooks.cpp OnSendEventEnter) passes an
// event to such a quest's own scripts, or to its aliases' scripts, whatever
// their class (PlayerVampireQuestScript's OnUpdateGameTime,
// PlayerWerewolfChangeScript's timers), where the class-chain test would
// blank it; the server never relays such a quest's stages (E_QUEST_PLAYER),
// so no seat runs another player's copy. Mutex-guarded, the size kept for a
// read with no lock; empty by default
namespace PlayerQuests {
void Set(const std::vector<uint32_t>& questFormIds);
bool Is(uint32_t questFormId);
// any quest in the set, one atomic read: the gate asks it first
bool Any();
size_t Count();
}

// A player's own game's looks: whether that player sees a target, by its
// own engine's test, as its game answered a look this seat asked of it
// (setPlayerLook, the server's PlayerLook), keyed by the player's server id
// and the target. The seam answers Actor.HasLOS on that player's figure
// inside its acting scope from here (the engine's test refuses a subject
// that is not its own player when the target is no actor). Mutex-guarded,
// written with no game call, cleared at a game load
namespace Looks {
// the wire's LOOK_WATCH_MS: the player's game watches a pair this long after
// each ask, so its last answer stands while an ask of the pair is that recent
constexpr uint64_t kWatchMs = 10000;
// a pair is asked again this often while a script keeps asking it, inside
// the watch
constexpr uint64_t kAskMs = 5000;
// the bound, the pair asked longest ago dropped past it
constexpr size_t kMaxLooks = 256;
void Set(uint32_t player, uint32_t target, bool los);
// the answer for the pair: its last stored look while an ask stands (one
// within kWatchMs), else false; `ask` true when the pair is due an ask (none
// within kAskMs), which this call records as made
bool Answer(uint32_t player, uint32_t target, bool& ask);
size_t Count();
}
}
