#include "ScriptNatives.h"
#include "ActRoute.h"
#include "ActingScope.h"
#include "CallNativeApi.h"
#include "CensusSubjects.h"
#include "EventsApi.h"
#include "FigureCombat.h"
#include "FileUtils.h"
#include "FridaHookHandler.h"
#include "FridaHooks.h"
#include "Hooks.h"
#include "Hosted.h"
#include "JsUtils.h"
#include "MpClientPluginApi.h"
#include "OwnRow.h"
#include "OwnedObject.h"
#include "PlaceRoute.h"
#include "PlatformCall.h"
#include "PlayerContext.h"
#include "Puppets.h"
#include "PushRoute.h"
#include "QuestCause.h"
#include "ResetPass.h"
#include "ScopeArm.h"
#include "ScriptState.h"
#include "Settings.h"
#include "SkyrimPlatform.h"
#include "TrapFamily.h"
#include "game/Offsets.h"
#include "skymp_wire.h"
#include <RE/A/Actor.h>
#include <RE/B/BGSListForm.h>
#include <RE/C/CodeTasklet.h>
#include <RE/E/ExtraTeleport.h>
#include <RE/F/FormTypes.h>
#include <RE/I/IFunction.h>
#include <RE/I/IObjectHandlePolicy.h>
#include <RE/I/IStackCallbackFunctor.h>
#include <RE/N/NativeFunctionBase.h>
#include <RE/O/Object.h>
#include <RE/O/ObjectTypeInfo.h>
#include <RE/P/PackUnpack.h>
#include <RE/S/ScriptEventSourceHolder.h>
#include <RE/S/Stack.h>
#include <RE/S/StackFrame.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESObjectCELL.h>
#include <RE/T/TESObjectLIGH.h>
#include <RE/T/TESObjectREFR.h>
#include <RE/T/TESQuest.h>
#include <RE/T/TESResetEvent.h>
#include <RE/T/TypeInfo.h>
#include <RE/V/Variable.h>
#include <RE/V/VirtualMachine.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fmt/format.h>
#include <intrin.h>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// the platform's current direct-call stack (main.cpp's OnUpdate): a native
// entered on it is the platform's own call, not a script frame's
extern CallNativeApi::NativeCallRequirements g_nativeCallRequirements;

namespace {
// the dispatch hook's raises for the platform's latent calls, logged for
// the first three and every 1000th
std::atomic<uint64_t> g_callRaises{ 0 };
// the census's window: the counts below flush to JS as one scriptCensus
// event every kFlushMs from the update's Tick, so a quiet seat emits its
// last window too
constexpr uint64_t kFlushMs = 30'000;
std::atomic<uint64_t> g_lastFlushMs{ 0 };
// the selves an everyone row (a quest's or a global's call; an alias row's
// is batched since rung 4) names in one window: at most kSelvesPerRow
// distinct ids per row
// ("Quest.Start on 30002859"), the rest under "on others", so a census line
// per self never grows past the window's bound (unbounded selves were
// unbounded lines). 32, not 8: a rare row names every
// self (SetCurrentStageID ran 11
// times on 10 selves in the guest's load window, two of them under "on
// others", so a claim reading "on 10d3bb" could not rule the stage in or
// out); a probe that leans on a row's self lines also claims that row's "on
// others" line absent, so the bound biting reads as a red, never as a pass
constexpr size_t kSelvesPerRow = 32;

uint64_t NowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

/**
 * ADR-068 (rung 2, the one seam): the table the dispatch hook reads
 * and its judgment of one call
 */

// a row's kind and subject, wire-rules natives_table.rs's columns as
// skymp_wire.h codes them. Create (ADR-073
// decision 6, step 4's S4): a creation, a reference placed or a scene
// started, judged as a state row until decision 13's placement; only the
// scene starts are tabled so (their hook), and the seam judges them by it
enum class NativeKind : std::uint8_t
{
  Action,
  State,
  Everyone,
  Local,
  Create
};

// Arg0Method (ADR-068's trigger look): a method
// row whose subject is its first argument and whose call's self is the
// frame's own, Sound.Play's shape (the subject the source reference, the self
// the Sound)
enum class NativeSubject : std::uint8_t
{
  Self,
  Arg0,
  None,
  Arg0Method
};

// skymp_wire.h's codes are these enums' values (wire-client-ffi
// native_rows.rs), so a row's code is its enum's value
static_assert(
  static_cast<int>(NativeKind::Action) == SKYMP_NATIVE_KIND_ACTION &&
  static_cast<int>(NativeKind::State) == SKYMP_NATIVE_KIND_STATE &&
  static_cast<int>(NativeKind::Everyone) == SKYMP_NATIVE_KIND_EVERYONE &&
  static_cast<int>(NativeKind::Local) == SKYMP_NATIVE_KIND_LOCAL &&
  static_cast<int>(NativeKind::Create) == SKYMP_NATIVE_KIND_CREATE);
static_assert(
  static_cast<int>(NativeSubject::Self) == SKYMP_NATIVE_SUBJECT_SELF &&
  static_cast<int>(NativeSubject::Arg0) == SKYMP_NATIVE_SUBJECT_ARG0 &&
  static_cast<int>(NativeSubject::None) == SKYMP_NATIVE_SUBJECT_NONE &&
  static_cast<int>(NativeSubject::Arg0Method) ==
    SKYMP_NATIVE_SUBJECT_ARG0_METHOD);

struct NativeRow
{
  const char* cls = "";
  const char* fn = "";
  NativeKind kind = NativeKind::Local;
  NativeSubject subject = NativeSubject::None;
  // the receiver's native for an action row ("same", "twin:<Class.Name>",
  // "none"): the server's table relays by it; said in the install line
  const char* relay = "none";
  // the row as MpClientPlugin hands it, its other columns (owner, audience,
  // keep and its record kind, look, parameters, hook), which ReadRow reads
  // in place of the seam's name lists (ADR-073 step 4's S4)
  SkympNativeRow columns{};
};

// the table (ADR-068 decision 3): wire-rules natives_table.rs as
// natives-gen writes it from FunctionsDump.txt and its overlay (ADR-073 step
// 4), read once by LoadRows at kDataLoaded through
// MpClientPlugin's SkympNativeRows (skymp_wire.h, the route taken for
// the R0 kinds, checked by just wire-header-check), so the platform keeps no
// copy of its own; the header's SKYMP_NATIVE_ROWS sizes every per-row slot
// at build time. Written before the dispatch hook attaches and never after,
// as g_rows is; a row not loaded names "" and is never bound
constexpr std::size_t kRowCount = SKYMP_NATIVE_ROWS;
std::array<NativeRow, kRowCount> g_natives{};

// the state rows whose owned call crosses in the batch, as kind "state",
// with its arguments, its caller and the caller's self (QueueFromFrame),
// read from each row's columns since ADR-073 step 4's S4 (ReadRow:
// a record keep but a placement's, the evidence keep, or the death-report
// hook), where a list named them before:
// rung 2's two, whose kill the client's death report reads there (cause 3,
// skymp5-client's DeathReportService), the flip's never-dropped kill rows;
// ProcessTrapHit, a trap's hit on an actor this seat simulates (its self the
// hit actor, ADR-068's trap rule), which the client reports as that actor's
// death evidence (the blades'
// kill of draugr 800a6 came after their trigger's notes lapsed and was
// refused); and since rung 4 (the state rows, ADR-068 amendment B) the record
// rows, an
// owner's change to a reference's engine state, which skymp5-client sends
// as ScriptCall 75 for the server's record channel: RefState's five (a
// reference enabled, disabled or deleted, the state DestructionStage 78
// serves) and the standing's six (an NPC's faction ranks, crime faction and
// relationship ranks; AddToFaction is Papyrus over SetFactionRank, no
// native of its own), each named as FunctionsDump.txt has it. A RefState
// row's owner is OwnedForRecord's, and the lever's `recorded` skips its
// latent body on a seat that does not own it; a standing row's owner is
// OwnedHere's and no lever skips its body. The
// player's own hits and standing cross too and the client drops them: a
// handful an encounter, and the batch crosses once a frame whatever it holds.
// Every other state row is counted and, since rung 3, touched (QueueTouch).
// Since rung 5 (ADR-068 rung 5's full build, "yes
// full transformation") the
// transformation's seven, a per-player quest's change to its own player:
// Actor.SetRace, AddSpell, RemoveSpell, AddShout, RemoveShout and EquipItem
// (FunctionsDump.txt: `SetRace(Race akRace)`, `Bool AddSpell(SPELL akSpell,
// Bool abVerbose)`, `Bool RemoveSpell(SPELL akSpell)`, `Bool AddShout(Shout
// akShout)`, `Bool RemoveShout(Shout akShout)`, `EquipItem(Form akItem, Bool
// abPreventRemoval, Bool abSilent)`), and
// Actor.ChangeHeadPart, SKSE's (FunctionsDump.txt: `ChangeHeadPart(HeadPart
// hPart)`, its callback outside the game's module, so InstallHooks binds it
// from the VM's other bindings), none latent, batched with their typed
// arguments on the seat's own player alone (OwnedHere's 0x14), so the
// server records them beside RefState and the standing (R1: the form
// argument must be one the calling script's attachment names); on any
// other actor this seat owns each is a plain state row, counted and touched,
// and a non-owned one is judged by the lever as every state row is
// (a figure's copy of a twin's race is the server's appearance word's).
// Since rung 5 the
// player's inventory too: ObjectReference.AddItem and RemoveItem
// (FunctionsDump.txt: `AddItem(Form akItemToAdd, Int aiCount, Bool
// abSilent)` and `RemoveItem(Form akItemToRemove, Int aiCount, Bool
// abSilent, ObjectReference akOtherContainer)`, both latent), batched with
// their typed arguments on the seat's own player alone, which the server
// records as reported (R2, no bound): a quest's reward, which the client's
// inventory apply undid while nothing told the server of it. An owned call on
// any other reference stays the counted
// and touched state row it was, and a non-owned one keeps the latent rule
// under every lever (SkipsBody): only the player's own is recorded, so
// nothing else carries a skipped body's item. Inside another player's acting
// scope the self is that player's figure by now (step (0) of OnCall), never
// 0x14, so the fragment's grant crosses once, from the acting seat.
// Since ADR-073 step 4's S6 one
// everyone row's record too, its record kind 5: ObjectReference.AddToMap
// (FunctionsDump.txt: `AddToMap(Bool abAllowFastTravel)`, not latent), a
// quest script's reveal of a map marker, batched on every seat that runs it
// (OnCall's everyone branch, as an alias row is) with its self the marker,
// its argument and its caller, and run here as before; the server judges its
// cause and its marker and records it for every player the quest is shown
// to. Record kind 7 is the other everyone record: a script's write to a form
// nobody owns (Faction.SetAlly, SetEnemy and SetReaction,
// ActorBase.SetEssential), batched the same way from the game whose script
// made it, its self the faction or the base, and run here as before; the
// server keeps it as the world's and every other game applies it. Record
// kind 8 is an owner's write to its reference's destruction (SetDestroyed,
// ClearDestruction): a state row batched from the game that owns the
// reference, as a ref state row is, and run here as before
enum class RecordRow : std::uint8_t
{
  None,
  RefState,
  Standing,
  PlayerOwn,
  Marker,
  AiVariables,
  WorldForm,
  Destruction,
  Reset
};

// ADR-068 (traps follow the interaction;
// TrapFamily.h): the three state rows whose call on a trap family reference
// crosses in the batch as kind "state" (the slice's interface of
// the traps), each by its row's hook since ADR-073 step 4's S4: SetDestroyed
// (trap-destroyed), a single-use result skymp5-client reports as
// DestructionStage (point 3), and SetMotionType and ApplyHavokImpulse
// (trap-motion, trap-impulse), the firing that sets a trap body moving,
// which the client's prop stream claims (point 4). On a body another seat
// streams (TrapFamily::Followed) the two motion rows run with a neutral
// argument instead and are not queued
enum class TrapRow : std::uint8_t
{
  None,
  Destroyed,
  Motion,
  Impulse
};

// ADR-068 amendment B (rung 4, AliasFill's reference half):
// the everyone rows whose call crosses in the batch on every seat, as
// kind "everyone" (OnAliasCall), by the row's alias-fill hook since ADR-073
// step 4's S4: ReferenceAlias.ForceRefTo (its argument the reference) and
// Clear, which skymp5-client reports as AliasFill 79. An alias has no owner
// (every seat's quests run), so every seat runs the call and reports
// it, and the server keeps the latest fill per quest and alias; the call's
// self is the alias's quest and its alias the alias's id (AliasIdOfHandle).
//
// ADR-068 (the trigger's own calls from its firing seat): the look-only
// rows, an action row whose look column
// is Only (RowInfo::lookOnly, read from the columns since S4), which cross
// only as a trap family trigger's look (OnFamilyCall) and are counted
// " (local)" and never queued anywhere else, so a hosted world script's sound
// or noise stays local as today. Sound.Play (FunctionsDump.txt: `Int
// Play(ObjectReference akSource)`, not latent; NativeSubject::Arg0Method, its
// subject the source, its call's self the Sound), and
// ObjectReference.CreateDetectionEvent (`CreateDetectionEvent(Actor akOwner,
// Int aiSoundLevel)`, not latent; its subject and self the reference it is
// called on, the trigger: SoundTrap's [active] onBeginState calls it on self
// with lastTriggerRef as akOwner, op 23 of USSEP's copy),
// carried so a guest's bone alarm still wakes the NPCs its cell's host
// simulates. Every other look row is a row of its own kind: the action rows,
// and the trap rows' SetMotionType and ApplyHavokImpulse.
//
// The Undead FX build (ADR-060's amendment),
// by the rows' columns since the merge
// with ADR-073 step 4 (RowInfo::actorLook): an actor's look rows, the action
// rows a script makes on an actor, which its simulator's engine plays and
// every other seat plays as the call (ADR-068 decision 1's ACTION, "a
// shader"; decision 6, an actor's scripts are its simulator's): an action
// row an effect form's look keeps on its actor (keep Look: EffectShader.Play
// and Stop, VisualEffect.Play and Stop, Actor.SetEyeTexture), or
// an action row of the Actor class (SetAlpha, SetCriticalStage,
// AttachAshPile, vanilla ReanimateAshPile's TurnToAsh). On a game-file actor
// this seat simulates, each crosses in the batch as kind "action", its self
// the effect form for an Arg0Method row (QueueLook), and the server relays it
// to the actor's listeners. On a world object, on this seat's own player or
// on an actor at or above 0xff000000 (a figure, what a seat places) it is
// counted " (local)" and runs here alone, as before the rows
//
// ADR-068 rung 5 (the acting scope, ActingScope.h):
// by the rows' hooks since S4, the local
// row whose result a scoped stack reads as the acting player's figure
// (acting-return, Game.GetPlayer, the Local branch's swapReturn), and the
// three everyone rows whose call inside a scoped stack carries the scope to
// the stage or the word it sets (quest-stage, quest-start, quest-stop:
// PropagateScope); and the
// everyone row a scoped stack never runs on a player's own global
// (player-global, GlobalVariable.SetValue; ActingScope::PlayerGlobals)
enum class QuestRow : std::uint8_t
{
  None,
  Stage,
  Start,
  Stop
};

// Scene starts, with ADR-073 step 5a's scene claim (ADR-073 decision 6,
// a scene is owned by the seat that started it, which claims its
// actors until it ends; the stage's cause seat owns a scene a
// fragment starts; the ritual scene 5dba7, started and stopped on
// the guest that applied the relayed stage 185): the
// two natives that start a scene (FunctionsDump.txt: Scene's `ForceStart()`
// and `Start()`, not latent, no return), the scene-start hook's rows since
// ADR-073 step 4's S4, judged by the hook alone. OnCall's step (0) skips a
// call inside an acting scope rooted at a relay (ActingScope::RootKind::
// kRelayed: a stage, a start or a stop another seat set, applied here, and
// everything chained inside it), this seat not the stage's cause seat,
// counted and said; the cause seat runs the fragment natively, starts the
// scene there and claims its actors (the client's SceneClaimService), so the
// scene plays there whoever hosts the cell, while that claim takes: a claim
// refused (E_CLAIM_HELD, E_CLAIM_UNLOADED) or never sent leaves the cause
// seat's copy to the puppet rule's stop and its end fragment's stage held,
// and no seat plays the scene. Every
// other call runs and is told to the client as this seat's own start
// (sceneStart, NoteSceneStart): one outside a scope, or under a trigger
// entry's root (kTrigger), whose stages this seat's engine set for the
// presser (defaultStartSceneTrigScript; MS13's 38386 stage 10), so this seat
// is their cause seat. A stopgap under ADR-073 decision 5 (c): decision 11's
// forward of a non-owner's call to the scene's owner replaces it.
// The starts told to the client so far (NoteSceneStart's lines)
std::atomic<uint64_t> g_sceneStartsTold{ 0 };

// the effect rule (ADR-068 decision 6), by the
// rows' hooks since ADR-073 step 4's S4: the row whose call
// inside this seat's own player's effect may place a local helper
// (effect-helper, PlaceAtMe; FunctionsDump.txt: `ObjectReference
// PlaceAtMe(Form akFormToPlace, Int aiCount, Bool abForcePersist, Bool
// abInitiallyDisabled)`, not latent), and the row whose call on a helper
// lets it go (helper-delete, Delete). And the leveled landing (the leveled
// gap): the row whose call of a leveled list on the
// seat's own player is parked until its AddItemFunctor lands the roll
// (leveled-landing, AddItem; FunctionsDump.txt: `AddItem(Form akItemToAdd,
// Int aiCount, Bool abSilent)`, latent)

// at most 11 arguments (CommonLibSSE-NG src/RE/N/NativeFunctionBase.cpp:15,
// "native supports max 11")
constexpr std::uint32_t kMaxArgs = 11;

// what InstallHooks reads once from a row's bound IFunction, written before
// the dispatch hook attaches and never after, so the hook reads it with no
// lock
struct RowInfo
{
  const RE::BSScript::IFunction* fn = nullptr;
  // IFunction::GetParamCount and each parameter's declared type
  // (IFunction::GetParam; CommonLibSSE-NG include/RE/I/IFunction.h:51-52)
  std::uint32_t params = 0;
  std::array<RE::BSScript::TypeInfo, kMaxArgs> types{};
  // NativeFunctionBase::GetIsLatent (include/RE/N/NativeFunctionBase.h:58)
  bool latent = false;
  // no array parameter and at most kMaxArgs of them: the wire's SnippetArg
  // carries a bool, a number, a string or an object, never an array
  bool relayable = false;
  // every field below is read from the row's columns (ReadRow, ADR-073 step
  // 4's S4): a batched state row (the batch's rows, above)
  bool batchedState = false;
  // the row's record kind by its keep (rung 4), None for every other row: a
  // RefState row's owner is OwnedForRecord's, and the lever's `recorded`
  // skips its latent body on a non-owner; a standing row's owner is
  // OwnedHere's and its body is never skipped
  RecordRow record = RecordRow::None;
  // the alias-fill hook (rung 4): batched on every seat (OnAliasCall)
  bool alias = false;
  // the row's trap hook, None for every other row
  TrapRow trap = TrapRow::None;
  // a look row (its look column Also or Only: an action row,
  // SetMotionType, ApplyHavokImpulse, a look-only row), and a look-only row
  bool look = false;
  bool lookOnly = false;
  // a render on its game's own player's screen alone (its look column the
  // place: a rumble, an image space, a fade, a message, the player's
  // controls and camera), which a scene's own fragment's call crosses with
  // its place to the games that have it loaded
  bool placeLook = false;
  // the Undead FX build: an actor's look row (its columns, ReadRow)
  bool actorLook = false;
  // the acting-look hook (Actor.HasLOS): a look another player's own game
  // answers
  bool actingLook = false;
  // rung 5: the acting-return hook (Game.GetPlayer), and the row's quest
  // hook, None for every other row
  bool getPlayer = false;
  QuestRow quest = QuestRow::None;
  // the acting-activation hook (ObjectReference.Activate): the scope carried
  // to the activated reference (CarryScope)
  bool actingActivation = false;
  // the acting-listen hook (Form.RegisterForAnimationEvent and its
  // unregistration): a registration on the acting player's figure, sent for
  // that player's own game to make too (OnActingListen)
  bool actingListen = false;
  // the figure-combat hook (Actor.IsInCombat): another player's figure
  // answered from this game's combat groups (OnFigureCombat)
  bool figureCombat = false;
  // the acting-global hook: GlobalVariable.GetValue, answered with the acting
  // player's value of a player's own global (OnActingGlobal)
  bool globalGet = false;
  // the acting-inventory hook
  // (ObjectReference.GetItemCount)
  bool itemCount = false;
  // the player-global hook (GlobalVariable.SetValue)
  bool globalSet = false;
  // the push-figure hook (PushActorAway), the one hook on
  // a staged row (OnStaged)
  bool pushFigure = false;
  // the effect rule: the effect-helper hook (PlaceAtMe) and the
  // helper-delete hook (Delete)
  bool placeAtMe = false;
  bool deletes = false;
  // the leveled-landing hook (AddItem)
  bool addItem = false;
  // the scene-start hook (Scene.Start, ForceStart),
  // judged by its hook alone
  bool sceneStart = false;
  // the row's event is kept as its object's last animation (its keep, Last):
  // such a row's owned latent call answered at once is a play this game's
  // graph is owed (OweTurn)
  bool keepsLast = false;
  // ADR-073 step 4's S5: a staged row (every derived row of the
  // generated table), counted by what it would do and run as before
  // (OnStaged), never judged by the seam's other steps
  bool staged = false;
  // the declared return's kind (TypeInfo::GetUnmangledRawType)
  RE::BSScript::TypeInfo::RawType result =
    RE::BSScript::TypeInfo::RawType::kNone;
};

std::array<RowInfo, kRowCount> g_rows{};
// a row's bound IFunction, the `this` of its every dispatch, to its index:
// written by InstallHooks before the dispatch hook attaches and never after
std::unordered_map<const RE::BSScript::IFunction*, std::size_t> g_rowOf;

// the census's kinds, a fixed index per row (no lock, no
// string and no allocation on the path; the names are built at the flush,
// the flip's): " (platform)" the platform's own call (a direct call under
// PlatformCall::Scope or on the platform's borrowed stack, or a latent one
// whose Stack's callback is a live VmCallback); " (not hosted)" a self this
// seat does not own; " (local)" a row that never crosses (Game.GetPlayer,
// an animation row on an actor, an actor's look row on anything but a
// game-file actor, the Undead FX build's); " (unrelayable)" an owned action
// row with an array parameter; " (unresolved)" a subject that names no
// reference, or an alias row's self that names no alias of a quest (rung 4);
// " (frame mismatch)" a dispatch whose top frame is not the native's own, or
// whose arguments' page cannot be found, or a followed body's
// motion call whose frame does not hold the row's declared shape; " (skipped)"
// a non-owned state row whose body the lever skipped (scriptNonOwnerSkip
// nonLatent, or recorded since rung 4: a latent record row's too); " (trap)"
// a trap family reference's call, every seat's own (ADR-068's trap rule: a
// state row run here, an action row run under the script action's mark,
// neither queued); " (followed)" a script's SetMotionType or
// ApplyHavokImpulse on a trap body another seat streams, run neutralized; "
// (look)" a trap family trigger's own call on itself in
// its firing window, queued as kind "look" and run here; " (acting)"
// a call the acting scope changed (rung 5, ActingScope.h: a self or an
// argument naming the player's own actor swapped for the acting player's
// figure, beside the call's own kind; a call whose self names the player
// skipped, the figure absent here, alone; Game.GetPlayer's result swapped in
// place of its " (local)", or a player's own global's SetValue skipped in
// place of its self's count); " (effect)" a PlaceAtMe on a self this
// seat does not own, run inside this seat's own player's effect, its result
// this seat's local helper (the effect rule's creation case), or an
// actor's look
// row on an actor this seat does not simulate, run inside an effect this
// seat's own player cast and queued as this seat's (the Undead FX build); "
// (helper)" a call on such a helper, run here and crossing nowhere
// (the helper case); " (effect ended)" an actor's look row on a dead
// game-file
// actor this seat does not simulate, run on a stack whose root is an
// ActiveMagicEffect script whose effect has ended (its handle the VM's
// EmptyHandle, RootEffectEnded) and queued as this seat's for the server to
// judge (the ash fix, the ash read's recommendation B); no suffix, an owned
// self's state row, run here and counted,
// and since rung 3 touched (QueueTouch: the script record's trigger).
// An everyone row's calls are counted by self instead (g_rowSelves, the
// flip's "Class.Name on <id>"), except an alias row's, batched on every seat
// since rung 4, and a quest marker's (AddToMap, since ADR-073 step 4's S6);
// a batched call is the batch's, never counted
// A native's first " (not hosted)" call on each self is also named in a
// line with its calling script (LogNotHosted, once for the process)
enum CountKind : std::size_t
{
  kCountOwned,
  kCountPlatform,
  kCountNotHosted,
  kCountLocal,
  kCountUnrelayable,
  kCountUnresolved,
  kCountFrameMismatch,
  kCountSkipped,
  kCountTrap,
  kCountFollowed,
  kCountLook,
  kCountActing,
  kCountEffect,
  kCountHelper,
  kCountEffectEnded,
  kCountCreated,
  kCountForwarded,
  kCountKinds
};

constexpr const char* kCountSuffix[kCountKinds] = { "",
                                                    " (platform)",
                                                    " (not hosted)",
                                                    " (local)",
                                                    " (unrelayable)",
                                                    " (unresolved)",
                                                    " (frame mismatch)",
                                                    " (skipped)",
                                                    " (trap)",
                                                    " (followed)",
                                                    " (look)",
                                                    " (acting)",
                                                    " (effect)",
                                                    " (helper)",
                                                    " (effect ended)",
                                                    " (created)",
                                                    " (forwarded)" };

std::array<std::array<std::atomic<std::uint32_t>, kCountKinds>, kRowCount>
  g_counts{};

// rung 5: the acting scope's swaps in the frames of natives no live row
// judges (a PlayerRef property is a 0x14 self on any native; since
// ADR-073 step 4's S5 a staged row's and a binding's no row
// claims), raised at the flush as one row, "no live row (acting)"
std::atomic<std::uint32_t> g_actingUntabled{ 0 };

// ADR-073 step 4's S5 (decision 7's merge rule; H2, one census row per
// kind and never one per row): a staged row's call counted by what its row
// would do once its batch unstages (S8), by its stack's root kind, the
// guest measurement ADR-063 decision 3's amendment asked for: would-forward
// (a state call on a subject this seat does not own, from a world cause:
// decision 11's forward), would-relay (an action on a world object it owns),
// would-filter (a state call on a subject it does not own, from a seat-own
// root such as a lifecycle handler: the amendment's filter), would-skip (a
// call its row's scoped column runs on the acting player's seat alone,
// inside another player's acting scope: the spec's New 1, the rule's
// statics on no object and the overlay's stopgaps on member natives alike),
// would-run (the owner's own, nobody's, or no world cause). Each kind's
// first call is named once in the log
enum StagedVerdict : std::size_t
{
  kWouldForward,
  kWouldRelay,
  kWouldFilter,
  kWouldSkip,
  kWouldRun,
  kStagedVerdicts
};

constexpr const char* kStagedVerdictName[kStagedVerdicts] = {
  "would-forward", "would-relay", "would-filter", "would-skip", "would-run"
};

// the root kind: the acting scope's root (a relay applied here, a relayed
// trigger entry), else the root frame's class by QuestCause::Classify (a
// quest stage's fragment, a world root, a direct timer, a seat-own root),
// else none; "outside a scope" for an everyone row's or a static's call on
// no object outside one, counted by its scope alone, its root frame never
// read (OnStaged)
enum StagedRoot : std::size_t
{
  kRootRelayed,
  kRootTrigger,
  kRootStage,
  kRootWorld,
  kRootTimer,
  kRootSeat,
  kRootOutside,
  kRootNone,
  kStagedRoots
};

constexpr const char* kStagedRootName[kStagedRoots] = {
  "relayed", "trigger", "stage fragment",  "world",
  "timer",   "seat",    "outside a scope", "no root"
};

// the staged calls counted before a verdict: a Local row's (a read, the VM's
// own, the screen: R3, never sent), the platform's own, a frame not the
// native's own, a subject that names no reference; and the one staged hook's
// skip, a push onto another player's figure (OnStaged);
// and an act on another player (ActRoute.h), forwarded to that player's own
// game or skipped as that game's own already
enum StagedPlain : std::size_t
{
  kStagedLocal,
  kStagedPlatform,
  kStagedFrame,
  kStagedUnresolved,
  kStagedFigurePush,
  kStagedActingLook,
  kStagedFigureCombat,
  kStagedActingGlobal,
  kStagedActForwarded,
  kStagedActSkipped,
  kStagedPlace,
  kStagedPlains
};

constexpr const char* kStagedPlainName[kStagedPlains] = {
  "staged local (R3, never sent)",
  "staged (platform)",
  "staged (frame mismatch)",
  "staged (unresolved)",
  "staged skipped (a push its pusher's own game throws)",
  "staged answered (a look its player's own game answers)",
  "staged answered (a figure's combat this game's groups hold)",
  "staged answered (a global its acting player's figure carries)",
  "staged forwarded (an act its acting player's own game runs)",
  "staged skipped (an act its acting player's own game made)",
  "staged crossed (a scene's render every game in its place runs)"
};

}

// another player's figure on this seat, a dynamic form
// id on base 0x7, the Player NPC record every player's actor is made from
// (the server's MpActor::IsCreatedAsPlayer; the client's RaceMenuService
// reads its figures "on base 7"). Not a dynamic
// base: the engine swaps a leveled pick's clone in as an actor's base
// (FateHooks.cpp, FateApi.cpp), so a server-made copy of a leveled NPC has
// one. Declared limit:
// a figure the client builds on an appearance-based base (formView.ts
// getAppearanceBasedBase, a model naming no base) is missed, and its push
// runs here as before. Two reads of the reference, no lock and no form table
bool IsPlayerFigure(const RE::TESObjectREFR& ref)
{
  if (ref.formID < 0xFF000000 ||
      ref.GetFormType() != RE::FormType::ActorCharacter) {
    return false;
  }
  const RE::TESBoundObject* base = ref.GetBaseObject();
  return base && base->formID == 0x7;
}

namespace {

std::array<std::array<std::atomic<std::uint32_t>, kStagedRoots>,
           kStagedVerdicts>
  g_staged{};
std::array<std::array<std::atomic<bool>, kStagedRoots>, kStagedVerdicts>
  g_stagedSaid{};
std::array<std::atomic<std::uint32_t>, kStagedPlains> g_stagedPlain{};
std::array<std::atomic<bool>, kStagedPlains> g_stagedPlainSaid{};

// the census slot (ADR-073 step 4's G2, decision 7): a binding no row
// claims, by where InstallHooks found it (the game's module, another
// module's, or none: bound after the install), named at its kind's first
// call and counted. g_unclaimed is written by InstallHooks before the
// dispatch hook attaches and never after, as g_rowOf is
enum NoRowKind : std::uint8_t
{
  kNoRowGame,
  kNoRowOther,
  kNoRowLate,
  kNoRowKinds
};

constexpr const char* kNoRowName[kNoRowKinds] = {
  "no row (the game's module)", "no row (another module)",
  "no row (bound after the install)"
};

std::unordered_map<const RE::BSScript::IFunction*, std::uint8_t> g_unclaimed;
// IDRC's "SKSE is not loaded" box: a native bound
// outside the game's module answers its first kAnswersSaid calls in a line of
// their own, the answer and its caller, so what another module's native
// (SKSE's, a plugin's) returned to a script is read, not guessed. One counter
// per binding, made at the install and only read by its key after it
std::unordered_map<const RE::BSScript::IFunction*, std::atomic<std::uint8_t>>
  g_answersSaid;
constexpr std::uint8_t kAnswersSaid = 3;
std::array<std::atomic<std::uint32_t>, kNoRowKinds> g_noRow{};
std::array<std::atomic<bool>, kNoRowKinds> g_noRowSaid{};

// true the first time `said` is raised, once per process
bool FirstTime(std::atomic<bool>& said)
{
  return !said.load(std::memory_order_relaxed) &&
    !said.exchange(true, std::memory_order_relaxed);
}
// the scene starts skipped inside a relayed scope (the
// cause seat starts the scene and claims its actors, ADR-073 step 5a),
// raised at the flush as their own row, so the acting row counts swaps alone
std::atomic<std::uint32_t> g_sceneSkipped{ 0 };

// an everyone row's selves in one window, the flip's bound (kSelvesPerRow)
// on fixed slots: a slot's key is kSlotUsed | the self's form id, 0 while
// free; a self past the bound is counted under "on others"
constexpr std::uint64_t kSlotUsed = std::uint64_t{ 1 } << 32;

struct SelfSlots
{
  std::array<std::atomic<std::uint64_t>, kSelvesPerRow> keys{};
  std::array<std::atomic<std::uint32_t>, kSelvesPerRow> counts{};
  std::atomic<std::uint32_t> others{ 0 };
};

std::array<SelfSlots, kRowCount> g_rowSelves{};

// plain-form handles whose low 32 bits disagreed with the form the VM's
// policy resolved (the handle encoding below failing)
std::atomic<std::uint32_t> g_handleMisses{ 0 };

void Count(std::size_t row, CountKind kind)
{
  g_counts[row][kind].fetch_add(1, std::memory_order_relaxed);
}

void CountSelf(std::size_t row, std::uint32_t selfId)
{
  auto& slots = g_rowSelves[row];
  const std::uint64_t key = kSlotUsed | selfId;
  for (std::size_t i = 0; i < kSelvesPerRow; ++i) {
    std::uint64_t seen = slots.keys[i].load(std::memory_order_relaxed);
    if (seen == 0 &&
        slots.keys[i].compare_exchange_strong(seen, key,
                                              std::memory_order_relaxed)) {
      // claimed for this self (a failed claim reads back who took it)
      seen = key;
    }
    if (seen == key) {
      slots.counts[i].fetch_add(1, std::memory_order_relaxed);
      return;
    }
  }
  slots.others.fetch_add(1, std::memory_order_relaxed);
}

// the encoding of a VM handle (the engine's 53508, 53512,
// 53522, 53523): bits 48 to 63 a kind, 32 to 47 a middle word, 0 to 31 a
// form id; kind 0 with mid 0xFFFF a plain form, kind 0 with a smaller mid an
// alias whose low 32 bits are its quest's form id
constexpr bool IsPlainFormHandle(RE::VMHandle handle)
{
  return (handle >> 48) == 0 && ((handle >> 32) & 0xFFFF) == 0xFFFF;
}

constexpr std::uint32_t FormIdOfHandle(RE::VMHandle handle)
{
  return static_cast<std::uint32_t>(handle & 0xFFFFFFFF);
}

// an alias's id within its quest, by the encoding above: the middle word of
// a kind-0 handle that is no plain form's (BGSBaseAlias::aliasID,
// CommonLibSSE-NG include/RE/B/BGSBaseAlias.h:77, its quest's form id in the
// low 32 bits; adr065 Q1: 53508 builds such a handle for VM types 139 to
// 141, BGSBaseAlias.h:15, and 53512 resolves it through the quest's alias by
// id). None for any other handle
constexpr std::optional<std::uint16_t> AliasIdOfHandle(RE::VMHandle handle)
{
  if ((handle >> 48) != 0 || IsPlainFormHandle(handle)) {
    return std::nullopt;
  }
  return static_cast<std::uint16_t>((handle >> 32) & 0xFFFF);
}

// the script object a Variable holds (null for None or a non-object): the
// value read in place (the fork's port patch 02 makes Variable's members
// public), no reference taken, since the frame's Variable keeps the object
// alive for the call (the VM's own smart pointer
// holds the frame)
const RE::BSScript::Object* ObjectOf(const RE::BSScript::Variable& v)
{
  if (!v.IsObject()) {
    return nullptr;
  }
  return v.value.obj.get();
}

// the reference a script object stands for, through the VM's own handle
// policy as OnSendEventEnter resolves an event's self (FridaHooks.cpp: the
// actor, then the reference; CommonLibSSE-NG include/RE/I/
// IObjectHandlePolicy.h:34), the handle from the engine's own accessor
// (Object::GetHandle, Address Library 104247); a plain form's handle is held
// against the encoding above and the form table (TESForm::LookupByID), a
// disagreement counted and its first three logged, unless `crossCheck` is
// off: OnStaged's read on a Papyrus thread for a row that had no read of
// the form table before it was staged, as TESForm::LookupByID at the pin
// copies the form map's lock instead of taking it (CommonLibSSE-NG
// include/RE/T/TESForm.h:209-218).
// Null for no object, no policy, or a handle that names no reference (an
// alias's, an effect's)
RE::TESObjectREFR* RefOfObject(RE::BSScript::IObjectHandlePolicy* policy,
                               const RE::BSScript::Object* object,
                               bool crossCheck = true)
{
  if (!policy || !object) {
    return nullptr;
  }
  const RE::VMHandle handle = object->GetHandle();
  RE::TESForm* form =
    policy->GetObjectForHandle(RE::FormType::ActorCharacter, handle);
  if (!form) {
    form = policy->GetObjectForHandle(RE::FormType::Reference, handle);
  }
  if (!form) {
    return nullptr;
  }
  if (crossCheck && IsPlainFormHandle(handle) &&
      (FormIdOfHandle(handle) != form->formID ||
       RE::TESForm::LookupByID(form->formID) != form)) {
    const auto n = g_handleMisses.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= 3) {
      logger::warn("[verb:scripts] handle {:x}: the VM's policy resolved "
                   "form {:x}, the handle's low 32 bits read {:x} (the "
                   "assumed encoding)",
                   handle, form->formID, FormIdOfHandle(handle));
    }
  }
  return form->AsReference();
}

// an everyone row's self for the census: the low 32 bits of its handle (a
// quest's or a global's form id, an alias's quest's: kind 0 in either case,
// the encoding above), kept when the form table knows the id, else 0
std::uint32_t EveryoneSelfId(const RE::BSScript::Variable& self)
{
  const RE::BSScript::Object* object = ObjectOf(self);
  if (!object) {
    return 0;
  }
  const RE::VMHandle handle = object->GetHandle();
  const std::uint32_t id = FormIdOfHandle(handle);
  if ((handle >> 48) != 0 || id == 0 || !RE::TESForm::LookupByID(id)) {
    return 0;
  }
  return id;
}

// ADR-068 decision 6's owner of a reference's scripts, judged on this seat:
// the player's own actor (0x14) is this seat's; a live actor is its
// simulator's (hosted here and no puppet, Hosted.h and Puppets.h; a figure,
// 0xff000000 and up, is never in the hosted set); a world object is its
// cell host's (Frida::IsCellHosted, the set SetCellHosted keeps). Every row
// on a subject names its owner Asked (ADR-073 step 4's S4), and this
// is the seat's runtime answer until step 5's owner_of. Content-specific
// code (ADR-073 decision 5): the player's id 0x14 and the parent cell stand
// for an owner here, a stopgap (its option (c)), replaced by step 5's
// owner_of mirrored from the server's owner table (decision 6); deletes when
// ActorOwner and OwnerAck land (ADR-066 decisions 2 and 5)
bool OwnedHere(const RE::TESObjectREFR* ref, bool isActor)
{
  const std::uint32_t id = ref->formID;
  if (id == 0x14) {
    return true;
  }
  if (isActor) {
    return Hosted::SimulatedHere(id);
  }
  const RE::TESObjectCELL* cell = ref->GetParentCell();
  return cell && Frida::IsCellHosted(cell->formID);
}

// rung 4's owner of a record row's subject (the rows
// table's "Subject's owner"): OwnedHere's, except a game-file actor the
// server has given this seat no word on (neither hosted here nor a puppet,
// Hosted.h and Puppets.h), which is judged as a world object is, by its
// cell's host: an actor the server never loaded has no simulator (the
// ambush draugr 0x380ba, which trigger 0x4e421 enables), and its cell's host
// enables
// it. An actor at or above 0xff000000 never is (the players'
// figures and what they place begin there, the gate's line in OnCall): its
// owner is the server's word alone. Content-specific code (ADR-073
// decision 5): the id range and the parent cell stand for an owner here, a
// stopgap (its option (c)) with OwnedHere's replacing rule and deleting
// condition (step 5's owner_of)
bool OwnedForRecord(const RE::TESObjectREFR* ref, bool isActor)
{
  const std::uint32_t id = ref->formID;
  if (!isActor || id == 0x14 || id >= 0xff000000 || Hosted::Is(id) ||
      Puppets::Is(id)) {
    return OwnedHere(ref, isActor);
  }
  const RE::TESObjectCELL* cell = ref->GetParentCell();
  return cell && Frida::IsCellHosted(cell->formID);
}

// ADR-063: a reference in the cell an arrest jails this game's player in is
// that player's engine's to reset while the cell's reset runs before any
// grant of it: GoToPrison (40655) marks the jail's cell for a forced reset,
// which the queued move (40656) runs at once when the cell is loaded here.
// The jail's cell is the one its faction's jail marker's teleport lands in
// (TESFaction.h FACTION_CRIME_DATA::factionJailMarker, ExtraTeleport.h's
// linked door); the server takes the report from the prisoner alone, inside
// its arrest's window
bool InPrisonersJail(const RE::TESObjectREFR* ref)
{
  auto* player = RE::PlayerCharacter::GetSingleton();
  RE::TESFaction* faction =
    player ? player->GetPlayerRuntimeData().currentPrisonFaction : nullptr;
  RE::TESObjectREFR* marker =
    faction ? faction->crimeData.factionJailMarker : nullptr;
  auto* teleport =
    marker ? marker->extraList.GetByType<RE::ExtraTeleport>() : nullptr;
  if (!teleport || !teleport->teleportData) {
    return false;
  }
  const auto door = teleport->teleportData->linkedDoor.get();
  const RE::TESObjectCELL* jail = door ? door->GetParentCell() : nullptr;
  return jail && ref->GetParentCell() == jail;
}

// one argument in the batch, the shared shape's Arg: a boolean, a number, a
// string, { formId } or null (unread)
struct CallArg
{
  enum class Kind : std::uint8_t
  {
    Null,
    Bool,
    Number,
    String,
    Form
  };
  Kind kind = Kind::Null;
  bool b = false;
  double number = 0;
  std::string str;
  std::uint32_t formId = 0;
};

// one argument decoded by the Variable's own type, the way
// MarshallAndDispatch unpacks it (Variable::Unpack, NativeFunction.h:42):
// a bool, an int and a float as themselves, a string copied, an object as
// its plain form's id (None as formId 0, and a None in an object parameter
// too); anything else (an array, an object that is no plain form) is null
CallArg ReadArg(const RE::BSScript::Variable& v,
                const RE::BSScript::TypeInfo& declared)
{
  CallArg arg;
  if (v.IsBool()) {
    arg.kind = CallArg::Kind::Bool;
    arg.b = v.GetBool();
  } else if (v.IsInt()) {
    arg.kind = CallArg::Kind::Number;
    arg.number = static_cast<double>(v.GetSInt());
  } else if (v.IsFloat()) {
    arg.kind = CallArg::Kind::Number;
    arg.number = static_cast<double>(v.GetFloat());
  } else if (v.IsString()) {
    arg.kind = CallArg::Kind::String;
    const std::string_view text = v.GetString();
    arg.str.assign(text.data(), text.size());
  } else if (v.IsObject() || (v.IsNoneObject() && declared.IsObject())) {
    const RE::BSScript::Object* object = ObjectOf(v);
    if (!object) {
      arg.kind = CallArg::Kind::Form;
    } else {
      const RE::VMHandle handle = object->GetHandle();
      const std::uint32_t id = FormIdOfHandle(handle);
      if (IsPlainFormHandle(handle) && id != 0 &&
          RE::TESForm::LookupByID(id)) {
        arg.kind = CallArg::Kind::Form;
        arg.formId = id;
      }
    }
  }
  return arg;
}

// ReadArg's null
// object argument, an object whose handle names no plain form the form
// table knows (the client's "None"), its raw handle logged once per site
// (the calling script and its handler, the native, the argument's index),
// every later read at the site counted and said at the census's flush with
// the last handle. The code assumes a property's handle that failed to load
// at the save's restore reads 0x0000FFFF00000000, the empty handle LoadHandle
// (Address Library 53523) writes on failure (its
// decompile). Taken only
// on a null read, under one mutex; at most kMaxSites sites, the rest counted
// as one
namespace NullArgs {
constexpr std::size_t kMaxSites = 64;

struct Site
{
  std::uint32_t later = 0;
  RE::VMHandle last = 0;
};

struct
{
  std::map<std::string, Site> sites;
  std::uint32_t others = 0;
  std::mutex m;
} g_table;

void Note(std::size_t row, std::uint32_t index, const std::string& caller,
          const std::string& handler, RE::VMHandle handle)
{
  std::string site =
    fmt::format("{}.{} argument {} from {}.{}", g_natives[row].cls,
                g_natives[row].fn, index, caller, handler);
  {
    std::lock_guard<std::mutex> lock(g_table.m);
    const auto it = g_table.sites.find(site);
    if (it != g_table.sites.end()) {
      ++it->second.later;
      it->second.last = handle;
      return;
    }
    if (g_table.sites.size() >= kMaxSites) {
      ++g_table.others;
      return;
    }
    g_table.sites.emplace(site, Site{});
  }
  logger::info("[verb:scripts] {}: a null object argument, its handle {:x} "
               "naming no plain form the form table knows (R-V2; later ones "
               "at this site counted)",
               site, handle);
}

// the window's counts, one line per site that read another null, and one
// for the sites past the bound
void Flush()
{
  std::vector<std::pair<std::string, Site>> moved;
  std::uint32_t others = 0;
  {
    std::lock_guard<std::mutex> lock(g_table.m);
    for (auto& [site, entry] : g_table.sites) {
      if (entry.later != 0) {
        moved.emplace_back(site, entry);
        entry.later = 0;
      }
    }
    others = std::exchange(g_table.others, 0);
  }
  for (const auto& [site, entry] : moved) {
    logger::info("[verb:scripts] {}: {} more null object argument(s) in {} "
                 "s, the last handle {:x} (R-V2)",
                 site, entry.later, kFlushMs / 1000, entry.last);
  }
  if (others != 0) {
    logger::info("[verb:scripts] {} null object argument(s) in {} s at sites "
                 "past the first {} (R-V2)",
                 others, kFlushMs / 1000, kMaxSites);
  }
}
}

// the calling script and its handler: the frame below the native's own
// frame, its owningObjectType's name
// (ObjectTypeInfo::GetName) and its owningFunction's (IFunction::GetName);
// both empty when the native's frame is its stack's first (a stack the VM
// or the platform started on the native itself)
void NameCaller(const RE::BSScript::StackFrame* below, std::string& caller,
                std::string& handler)
{
  if (!below) {
    return;
  }
  if (const RE::BSScript::ObjectTypeInfo* type =
        below->owningObjectType.get()) {
    caller = type->GetName();
  }
  if (const RE::BSScript::IFunction* function = below->owningFunction.get()) {
    handler = function->GetName().c_str();
  }
}

// rung 3 (ADR-068, the script record): the calling
// script's reference, the frame below the native's own, its self
// (CommonLibSSE-NG include/RE/S/StackFrame.h:27) through RefOfObject; null
// for no such frame, a global function's frame, or a script that stands for
// no reference (a quest's, an alias's, an effect's). Every batched call
// carries its form id as callerSelf, 0 for none. The code assumes
// previousFrame's self is the calling script's object (a touch on the
// portcullis's Activate names the lever)
const RE::TESObjectREFR* CallerRefOf(const RE::BSScript::StackFrame* below)
{
  if (!below) {
    return nullptr;
  }
  auto* vm = VM::GetSingleton();
  return RefOfObject(vm ? vm->GetObjectHandlePolicy() : nullptr,
                     ObjectOf(below->self));
}

// one base a leveled roll put in the seat's own player, and
// how many (the wire's ItemDelta, positive here; wire-schema ScriptCall's
// `landed`)
struct Landing
{
  std::uint32_t formId = 0;
  std::int32_t count = 0;
};

// one captured call of an owned self, the shared shape's Call; since rung 3
// also the calling script's self and the touch mark, since rung 4 an alias
// row's alias
struct QueuedCall
{
  std::size_t row = 0;
  std::uint32_t self = 0;
  std::uint32_t argCount = 0;
  std::array<CallArg, kMaxArgs> args{};
  std::string caller;
  std::string handler;
  // the calling script's self (CallerRefOf), 0 for none
  std::uint32_t callerSelf = 0;
  bool latent = false;
  std::uint32_t stackId = 0;
  // rung 3's touch: an owned state row's call, no arguments (QueueTouch),
  // raised as kind "touch"
  bool touch = false;
  // rung 4's alias row (OnAliasCall): the alias's id within the quest that
  // `self` names, raised as `alias`; none on every other call
  std::optional<std::uint16_t> alias;
  // the trigger's look (OnFamilyCall), raised as kind "look"
  bool look = false;
  // a parked leveled AddItem's roll as its AddItemFunctor
  // landed it, each base once (empty when the roll landed nothing), raised
  // as `landed`; none on every other call
  std::optional<std::vector<Landing>> landed;
  // ADR-073 decision 13, the spell channel: a creation or a call
  // on a reference this seat's script created (OnCreatedCall), raised as
  // kind "created"; a creation's result by its local id, raised as
  // `placed`; which arguments name a created reference, bit i for argument
  // i, raised as `localArgs`
  bool created = false;
  std::optional<std::uint32_t> placed;
  std::uint16_t localArgs = 0;
  // a state row's call this seat skipped on a subject another seat owns,
  // from a stack only this seat runs (ForwardsFrom), raised as kind
  // "forward" for the server to send to that owner
  bool forward = false;
  // a read only another player's own game can make (OnActingLook), raised as
  // kind "question" for the server to ask that game
  bool question = false;
  // a scene's own fragment's call of a row that renders on this seat's
  // player's screen alone (OnPlace, ADR-063), run here and raised as kind
  // "place" with its cause, for the client to send with its place
  bool place = false;
  // the player who acted, by its server id (the acting scope's), raised as
  // `acting`; 0 for none (this seat's own player)
  std::uint32_t acting = 0;
  // what started the call (CauseOf), raised as `cause`: its kind (1 a quest
  // stage, 2 a conversation line, 3 a scene, 4 a package, 5 a perk's or an
  // interaction's event, 6 another player's relayed entry or press), the
  // form at its root and the kind's number
  struct Cause
  {
    std::uint8_t kind = 0;
    std::uint32_t form = 0;
    std::uint32_t n = 0;
  };
  std::optional<Cause> cause;
  // an owned latent action answered at once (OwnedObject::AnswersAtOnce: its
  // reference's 3D not loaded here, or another player's press started it),
  // its play shown on this seat's graph by ObjectAnimationService, raised as
  // `answered`
  bool answered = false;
};

// this frame's batch: appended on the dispatching thread for a batched row
// alone (an owned self's action row, or Kill), so the lock is taken rarely
// and never for an untabled call; the flag is up while a flush is
// scheduled
std::mutex g_batchMutex;
std::vector<QueuedCall> g_batch;
std::atomic<bool> g_batchScheduled{ false };
// rung 3's touches already in this frame's batch, by self and the caller's
// self (QueueTouch's key), under g_batchMutex and cleared with the batch at
// the flush
std::unordered_set<std::uint64_t> g_touched;
// rung 3's switch on the touch (setScriptRecordTouches, PuppetApi.cpp;
// a kill switch), on by default so a client that
// never sets it keeps the batch it has; read first in QueueTouch
std::atomic<bool> g_touchesEnabled{ true };
// the look's switch (setTriggerLook, PuppetApi.cpp; ScriptNatives.h),
// off by
// default
std::atomic<bool> g_triggerLook{ false };

const char* KindName(NativeKind kind)
{
  switch (kind) {
    case NativeKind::Action:
      return "action";
    case NativeKind::State:
      return "state";
    case NativeKind::Everyone:
      return "everyone";
    case NativeKind::Create:
      return "create";
    case NativeKind::Local:
      break;
  }
  return "local";
}

Napi::Value ArgToJs(Napi::Env env, const CallArg& arg)
{
  switch (arg.kind) {
    case CallArg::Kind::Bool:
      return Napi::Boolean::New(env, arg.b);
    case CallArg::Kind::Number:
      return Napi::Number::New(env, arg.number);
    case CallArg::Kind::String:
      return Napi::String::New(env, arg.str);
    case CallArg::Kind::Form: {
      auto form = Napi::Object::New(env);
      AddObjProperty(&form, "formId", arg.formId);
      return form;
    }
    case CallArg::Kind::Null:
      break;
  }
  return env.Null();
}

// one Call of the shared shape (the rung 2 spec, the platform's JS
// event): { cls, fn, kind, self, args, caller, handler, callerSelf, latent,
// stackId, alias? }, cls and fn the table's spelling; kind "touch" for rung
// 3's touch (an owned state row's call, its args empty), "look" for the
// look (a trap family trigger's own call on itself from its firing seat);
// alias on rung 4's alias rows alone (ForceRefTo, Clear), absent from every
// other call; landed, [{ formId, count }], on a parked
// leveled AddItem on the seat's own player alone, absent from every other
// call
Napi::Object CallToJs(Napi::Env env, const QueuedCall& call)
{
  const NativeRow& native = g_natives[call.row];
  auto obj = Napi::Object::New(env);
  AddObjProperty(&obj, "cls", native.cls);
  AddObjProperty(&obj, "fn", native.fn);
  AddObjProperty(&obj, "kind",
                 call.touch        ? "touch"
                   : call.look     ? "look"
                   : call.created  ? "created"
                   : call.question ? "question"
                   : call.forward  ? "forward"
                   : call.place    ? "place"
                                   : KindName(native.kind));
  AddObjProperty(&obj, "self", call.self);
  auto args = Napi::Array::New(env, call.argCount);
  for (uint32_t i = 0; i < call.argCount; ++i) {
    args.Set(i, ArgToJs(env, call.args[i]));
  }
  obj.Set("args", args);
  AddObjProperty(&obj, "caller", call.caller);
  AddObjProperty(&obj, "handler", call.handler);
  AddObjProperty(&obj, "callerSelf", call.callerSelf);
  AddObjProperty(&obj, "latent", call.latent);
  AddObjProperty(&obj, "stackId", call.stackId);
  if (call.alias) {
    AddObjProperty(&obj, "alias", *call.alias);
  }
  if (call.placed) {
    AddObjProperty(&obj, "placed", *call.placed);
  }
  if (call.localArgs != 0) {
    AddObjProperty(&obj, "localArgs", static_cast<int>(call.localArgs));
  }
  if (call.acting != 0) {
    AddObjProperty(&obj, "acting", call.acting);
  }
  if (call.answered) {
    AddObjProperty(&obj, "answered", true);
  }
  if (call.cause) {
    auto cause = Napi::Object::New(env);
    AddObjProperty(&cause, "kind", static_cast<int>(call.cause->kind));
    AddObjProperty(&cause, "form", call.cause->form);
    AddObjProperty(&cause, "n", call.cause->n);
    obj.Set("cause", cause);
  }
  if (call.landed) {
    auto landed = Napi::Array::New(env, call.landed->size());
    for (uint32_t i = 0; i < static_cast<uint32_t>(call.landed->size()); ++i) {
      auto landing = Napi::Object::New(env);
      AddObjProperty(&landing, "formId", (*call.landed)[i].formId);
      AddObjProperty(&landing, "count",
                     static_cast<int>((*call.landed)[i].count));
      landed.Set(i, landing);
    }
    obj.Set("landed", landed);
  }
  return obj;
}

// the batch's crossing, on the JS thread from the tick task
// QueueCall scheduled: every call queued since the last flush as one event,
// scriptCalls { calls: Call[] }
void FlushBatch(Napi::Env env)
{
  std::vector<QueuedCall> calls;
  {
    std::lock_guard<std::mutex> lock(g_batchMutex);
    calls.swap(g_batch);
    g_touched.clear();
    // lowered under the lock: a call queued after the swap finds the flag
    // down and schedules the next flush, one queued before rides this one
    g_batchScheduled.store(false);
  }
  if (calls.empty()) {
    return;
  }
  auto array = Napi::Array::New(env, calls.size());
  for (uint32_t i = 0; i < static_cast<uint32_t>(calls.size()); ++i) {
    array.Set(i, CallToJs(env, calls[i]));
  }
  auto event = Napi::Object::New(env);
  event.Set("calls", array);
  EventsApi::SendEvent("scriptCalls", { event });
}

void QueueCall(QueuedCall&& call)
{
  {
    std::lock_guard<std::mutex> lock(g_batchMutex);
    g_batch.push_back(std::move(call));
  }
  // one crossing a frame: the first call after a flush schedules the next
  // on SkyrimPlatform's tick (its tasks run once a frame on the JS
  // thread), the rest of the frame's calls ride it
  if (!g_batchScheduled.exchange(true)) {
    SkyrimPlatform::GetSingleton()->AddTickTask(
      [](Napi::Env env) { FlushBatch(env); });
  }
}

// StackFrame::GetPageForFrame's answer for a frame in no page of its stack
// (CommonLibSSE-NG src/RE/S/Stack.cpp:16-26)
constexpr std::uint32_t kNoPage = static_cast<std::uint32_t>(-1);

// the table's map and RowInfo complete (InstallHooks): the platform's
// direct-call count reads them from the worker, which no hook orders
std::atomic<bool> g_tableReady{ false };

// the non-owner skip lever (rung 2's; rung 4's
// recorded), read once at kDataLoaded before the replacement is installed
// and never written after. None (the default): every body runs, as the
// attach's did. NonLatent: a non-owned state row whose native is not latent
// skips its body. Recorded (rung 4): NonLatent's, and a
// non-owned record row's latent body too (Enable, Disable and Delete by
// FunctionsDump.txt, read from the bound rows' own latency), so a guest's
// lifecycle Disable leaves its copy to the served word (SetEmptyResult's
// assumption). Every other latent row always runs (what a
// skipped latent must return is unread)
enum class NonOwnerSkip
{
  None,
  NonLatent,
  Recorded
};
NonOwnerSkip g_nonOwnerSkip = NonOwnerSkip::None;

const char* LeverName(NonOwnerSkip skip)
{
  switch (skip) {
    case NonOwnerSkip::NonLatent:
      return "nonLatent";
    case NonOwnerSkip::Recorded:
      return "recorded";
    case NonOwnerSkip::None:
      break;
  }
  return "none";
}

// the lever's judgment of a non-owned state row: true when its body is
// skipped. A standing row's body is never skipped: a guest's dialogue or
// stage fragment on
// an NPC another seat simulates runs on the guest alone (the relayed stage's
// fragment is suppressed on the owner), so the guest's own copy is the only
// one, and the owner's record overwrites it where one exists. A latent
// player's own row (AddItem and RemoveItem) is recorded on the
// seat's own player alone, so recorded keeps the latent rule for it: no
// record carries a container's or an NPC's item, or a figure's (the seven
// non-latent own rows are skipped as before)
bool SkipsBody(const RowInfo& info)
{
  if (info.record == RecordRow::Standing) {
    return false;
  }
  switch (g_nonOwnerSkip) {
    case NonOwnerSkip::NonLatent:
      return !info.latent;
    case NonOwnerSkip::Recorded:
      return !info.latent ||
        (info.record != RecordRow::None &&
         info.record != RecordRow::PlayerOwn);
    case NonOwnerSkip::None:
      break;
  }
  return false;
}

// the lever's skipped selves, the first kSkipLinesPerRow distinct ones per
// row in each census window logged, on fixed
// slots as CountSelf keeps them: a slot's key is kSlotUsed | the self's form
// id, 0 while free, every slot freed at the census's flush
constexpr std::size_t kSkipLinesPerRow = 3;
using LineSlots = CensusSubjects::Slots<kSkipLinesPerRow>;
std::array<LineSlots, kRowCount> g_skipLines{};
// the effect rule's lines, its creation case's placement and its helper
// case's call on a helper, on the same slots and bound
std::array<LineSlots, kRowCount> g_effectLines{};
std::array<LineSlots, kRowCount> g_helperLines{};
// the spell channel's first calls a window logs, by row and self
std::array<LineSlots, kRowCount> g_createdLines{};
// the place channel's first scenes a window logs, by row and scene
// (OnPlace)
std::array<LineSlots, kRowCount> g_placeLines{};
// the skipped scene starts' lines, by the scene's form
// id, on the same slots and bound
LineSlots g_sceneLines{};
// the ash fix's line (ADR-073 decision 7: logged once per list and
// kind at info, naming one subject, then counted in the census's flush): a
// row's first call counted " (effect ended)" logged once for the process,
// every later one counted alone; never freed at the flush
std::array<std::atomic<bool>, kRowCount> g_effectEndedSaid{};
// the census's named not-hosted subjects (ADR-063: a non-owner renders and
// never simulates, so each is a call the owner's game should have made): a
// call counted " (not hosted)" names its native, its self and its calling
// script in a line the first time that native meets that self, once for the
// process, keyed by row and self (CensusSubjects::RowSelfKey) on one table
// never freed at the flush; past its slots a line says so once, and later
// subjects are counted alone
constexpr std::size_t kNotHostedNames = 256;
CensusSubjects::Slots<kNotHostedNames> g_notHostedNames{};
std::atomic<bool> g_notHostedFullSaid{ false };

// true when the self takes a free slot of its row's window, its line due;
// false for a self already logged this window or past the bound
bool SelfLineDue(LineSlots& slots, std::uint32_t selfId)
{
  return CensusSubjects::ClaimKey(slots, kSlotUsed | selfId) ==
    CensusSubjects::Claim::kFirst;
}

// a call counted " (not hosted)": its line the first time its native meets
// its self, the calling script the frame below the native's own
void LogNotHosted(std::size_t row, std::uint32_t selfId,
                  const RE::BSScript::StackFrame* below)
{
  switch (CensusSubjects::ClaimKey(g_notHostedNames,
                                   CensusSubjects::RowSelfKey(row, selfId))) {
    case CensusSubjects::Claim::kFirst: {
      std::string script;
      std::string handler;
      NameCaller(below, script, handler);
      logger::info("{}",
                   CensusSubjects::NotHostedLine(g_natives[row].cls,
                                                 g_natives[row].fn, selfId,
                                                 script, handler));
      return;
    }
    case CensusSubjects::Claim::kFull:
      if (FirstTime(g_notHostedFullSaid)) {
        logger::info("[verb:scripts] the census named {} not-hosted "
                     "subjects; later ones are counted alone",
                     kNotHostedNames);
      }
      return;
    case CensusSubjects::Claim::kSeen:
      return;
  }
}

// every slot freed at the census's flush
void FreeLineSlots(LineSlots& slots)
{
  for (auto& slot : slots) {
    slot.store(0, std::memory_order_relaxed);
  }
}

void LogSkipped(std::size_t row, std::uint32_t selfId)
{
  if (SelfLineDue(g_skipLines[row], selfId)) {
    logger::info("[verb:scripts] {}.{} on {:x}: skipped, not hosted here "
                 "({})",
                 g_natives[row].cls, g_natives[row].fn, selfId,
                 LeverName(g_nonOwnerSkip));
  }
}

// a skipped call queued for its subject's owner, its first selves logged as
// the skip's are (the same window's slots)
void LogForwarded(std::size_t row, std::uint32_t selfId)
{
  if (SelfLineDue(g_skipLines[row], selfId)) {
    logger::info("[verb:scripts] {}.{} on {:x}: skipped, not hosted here "
                 "({}), and forwarded to its owner",
                 g_natives[row].cls, g_natives[row].fn, selfId,
                 LeverName(g_nonOwnerSkip));
  }
}

// the effect rule (ADR-068 decision 6, "the
// player's own (0x14, the player's effects, the player-alias quests) are the
// player's seat's", one owner for consequences, cosmetic or
// mechanism copies anywhere): the references a PlaceAtMe placed inside this
// seat's own player's effect, each this seat's local helper. A helper is R3
// (client-local, declared here): any tabled row on it runs here, counted
// " (helper)", and crosses nowhere, and every seat that runs the effect
// makes its own. A helper is only an activator, a static or a light (the
// census's helper kinds that simulate nothing: ACTI 10, STAT 7, LIGH 2 of
// the 19 helper spells; FURN and CONT out with every actor, item,
// explosion and hazard).
// ActingScope.h's idiom: one mutex, the size in an atomic for the read with
// no lock; game-free (the caller reads a reference's base), so a later
// harness takes it whole. A helper holds while its reference's base is the
// base recorded for it, so a recycled dynamic id never inherits it, and is
// let go at a Delete row's call on it, kHelperMs after its placement, past
// kMaxHelpers (the oldest first) and at a game load (ClearAtLoad)
constexpr std::uint64_t kHelperMs = 600'000;
constexpr std::size_t kMaxHelpers = 256;

namespace Helpers {
struct Entry
{
  std::uint32_t base = 0;
  std::uint64_t createdMs = 0;
};

struct
{
  std::unordered_map<std::uint32_t, Entry> entries;
  std::mutex m;
  std::atomic<std::size_t> size{ 0 };
} g_table;

bool Any()
{
  return g_table.size.load(std::memory_order_relaxed) != 0;
}

void Add(std::uint32_t id, std::uint32_t base, std::uint64_t now)
{
  std::lock_guard<std::mutex> lock(g_table.m);
  if (g_table.entries.count(id) == 0 &&
      g_table.entries.size() >= kMaxHelpers) {
    auto oldest = g_table.entries.begin();
    for (auto it = g_table.entries.begin(); it != g_table.entries.end();
         ++it) {
      if (it->second.createdMs < oldest->second.createdMs) {
        oldest = it;
      }
    }
    g_table.entries.erase(oldest);
  }
  g_table.entries[id] = Entry{ base, now };
  g_table.size.store(g_table.entries.size());
}

bool Is(std::uint32_t id, std::uint32_t base, std::uint64_t now)
{
  if (!Any()) {
    return false;
  }
  std::lock_guard<std::mutex> lock(g_table.m);
  const auto it = g_table.entries.find(id);
  return it != g_table.entries.end() && it->second.base == base &&
    now < it->second.createdMs + kHelperMs;
}

void Drop(std::uint32_t id)
{
  std::lock_guard<std::mutex> lock(g_table.m);
  g_table.entries.erase(id);
  g_table.size.store(g_table.entries.size());
}

void Sweep(std::uint64_t now)
{
  if (!Any()) {
    return;
  }
  std::lock_guard<std::mutex> lock(g_table.m);
  for (auto it = g_table.entries.begin(); it != g_table.entries.end();) {
    if (now >= it->second.createdMs + kHelperMs) {
      it = g_table.entries.erase(it);
    } else {
      ++it;
    }
  }
  g_table.size.store(g_table.entries.size());
}

void Clear()
{
  std::lock_guard<std::mutex> lock(g_table.m);
  g_table.entries.clear();
  g_table.size.store(0);
}
}

// ADR-073 decision 13, the spell channel (wire-rules created):
// the references this seat's scripts created through a creation the channel
// reported (OnCreatedCall, NoteCreated), by their local id, until a Delete or
// a game load. One atomic load while the table is empty; at most
// kMaxCreated, the oldest let go past it (the server holds a creator to 32)
namespace Created {
constexpr std::size_t kMaxCreated = 256;

struct
{
  std::unordered_map<std::uint32_t, std::uint64_t> entries;
  std::mutex m;
  std::atomic<std::size_t> size{ 0 };
} g_table;

bool Any()
{
  return g_table.size.load(std::memory_order_relaxed) != 0;
}

void Add(std::uint32_t id, std::uint64_t now)
{
  std::lock_guard<std::mutex> lock(g_table.m);
  if (g_table.entries.count(id) == 0 &&
      g_table.entries.size() >= kMaxCreated) {
    auto oldest = g_table.entries.begin();
    for (auto it = g_table.entries.begin(); it != g_table.entries.end();
         ++it) {
      if (it->second < oldest->second) {
        oldest = it;
      }
    }
    g_table.entries.erase(oldest);
  }
  g_table.entries[id] = now;
  g_table.size.store(g_table.entries.size());
}

bool Is(std::uint32_t id)
{
  if (!Any() || id < 0xff000000) {
    return false;
  }
  std::lock_guard<std::mutex> lock(g_table.m);
  return g_table.entries.count(id) != 0;
}

void Drop(std::uint32_t id)
{
  std::lock_guard<std::mutex> lock(g_table.m);
  g_table.entries.erase(id);
  g_table.size.store(g_table.entries.size());
}

void Clear()
{
  std::lock_guard<std::mutex> lock(g_table.m);
  g_table.entries.clear();
  g_table.size.store(0);
}
}

// the spell channel's switch (scriptCreatedChannel, ClientSetting's;
// a kill switch), read with the effect rule's; on
// unless false
bool g_createdChannel = true;

// the effect rule's switch (scriptEffectHelpers, ClientSetting's;
// a kill switch), read once at kDataLoaded before
// the replacement is installed and never written after; on unless false
bool g_effectHelpers = true;

// the effect rule's helper test: a reference the table holds as a helper
// of its present
// base; one atomic load while the table is empty
bool IsHelper(const RE::TESObjectREFR& ref)
{
  if (!Helpers::Any()) {
    return false;
  }
  const RE::TESBoundObject* base = ref.GetBaseObject();
  return base && Helpers::Is(ref.formID, base->formID, NowMs());
}

// what the dispatch hook raises for one call's extent (PlatformCall.h's
// bracket)
struct Marks
{
  // the platform's depth: a latent call the platform dispatched (VmCall::Run;
  // the dispatched Stack's callback is a live VmCallback)
  bool platform = false;
  // the script action's: an owned action row's call
  bool action = false;
  // the body skipped (the lever), and the declared return's kind for the
  // result left in its place
  bool skip = false;
  // a skipped Bool row answered true instead of the empty result (an owned
  // latent action on a reference whose 3D this seat has not loaded)
  bool resultTrue = false;
  RE::BSScript::TypeInfo::RawType result =
    RE::BSScript::TypeInfo::RawType::kNone;
  // the acting scope's figure for the conditions the native's body
  // evaluates (PlayerContext.h's t_scopeFigure, set for the original's
  // call), null outside a scope that swaps
  RE::Actor* conditionFigure = nullptr;
  // rung 5's acting scope (ActingScope.h): Game.GetPlayer's result written
  // over with the scope's figure once the original answers kCompleted
  // (SwapReturn), the scope beside it, and, when its line is due, the
  // calling script's names read before the original
  bool swapReturn = false;
  // an item count on the acting player's
  // figure answered from the scope's record once the original answers
  // kCompleted (SwapCount), the counted item's form beside it
  bool swapCount = false;
  std::uint32_t countItem = 0;
  // the acting look (OnActingLook): Actor.HasLOS on the acting player's
  // figure, its body skipped and its result the look that player's own game
  // answered (ActingScope::Looks); or Actor.IsInCombat on another player's
  // figure, its result this game's combat groups' (OnFigureCombat)
  bool swapLook = false;
  bool lookAnswer = false;
  // GlobalVariable.GetValue of a player's own global inside another
  // player's acting scope, its body skipped and its result that player's
  // value (OnActingGlobal)
  bool swapFloat = false;
  float floatAnswer = 0.f;
  ActingScope::Scope scope{};
  bool line = false;
  std::string caller;
  std::string handler;
  // the effect rule: a PlaceAtMe whose result is this seat's local helper,
  // recorded once the original answers kCompleted (NoteHelper)
  bool placeHelper = false;
  // the spell channel: a creation's call, queued with its result once the
  // original answers kCompleted (NoteCreated)
  std::optional<QueuedCall> createdCall;
  // a leveled AddItem parked by its stack id, let go when
  // the original answers anything but kInProgress (no functor queued)
  bool parked = false;
  // the native's answer logged once the original returns
  // (LogAnswer), its caller read before it
  bool answerLine = false;
  std::string answerCaller;
  std::string answerHandler;
};

// one call built from its frame (the shared shape's Call): its self (an
// alias row's quest, beside the alias's id), its arguments read through the
// engine's accessor with the frame's page (found here when the subject's
// read did not need it) and its caller; nothing, counted " (frame
// mismatch)", when the arguments' page cannot be found
std::optional<QueuedCall> CallFromFrame(
  std::size_t row, const RowInfo& info, const RE::BSScript::Stack* stack,
  const RE::BSScript::StackFrame* top, std::uint32_t page, std::uint32_t self,
  std::optional<std::uint16_t> alias = std::nullopt, bool look = false)
{
  QueuedCall call;
  call.row = row;
  call.self = self;
  call.alias = alias;
  call.look = look;
  call.latent = info.latent;
  call.stackId = stack->stackID;
  call.argCount = info.params;
  // the caller named first, so R-V2's line names the site of a null object
  // argument (NullArgs)
  NameCaller(top->previousFrame, call.caller, call.handler);
  if (info.params > 0) {
    if (page == kNoPage) {
      page = top->GetPageForFrame();
    }
    if (page == kNoPage) {
      Count(row, kCountFrameMismatch);
      return std::nullopt;
    }
    for (std::uint32_t i = 0; i < info.params; ++i) {
      const RE::BSScript::Variable& v = top->GetStackFrameVariable(i, page);
      call.args[i] = ReadArg(v, info.types[i]);
      const RE::BSScript::Object* object = ObjectOf(v);
      if (object && call.args[i].kind == CallArg::Kind::Null) {
        NullArgs::Note(row, i, call.caller, call.handler, object->GetHandle());
      }
    }
  }
  const RE::TESObjectREFR* callerRef = CallerRefOf(top->previousFrame);
  call.callerSelf = callerRef ? callerRef->formID : 0;
  return call;
}

// one call queued from its frame into this frame's batch (CallFromFrame's);
// false when it cannot be built
bool QueueFromFrame(std::size_t row, const RowInfo& info,
                    const RE::BSScript::Stack* stack,
                    const RE::BSScript::StackFrame* top, std::uint32_t page,
                    std::uint32_t self,
                    std::optional<std::uint16_t> alias = std::nullopt,
                    bool look = false)
{
  std::optional<QueuedCall> call =
    CallFromFrame(row, info, stack, top, page, self, alias, look);
  if (!call) {
    return false;
  }
  QueueCall(std::move(*call));
  return true;
}

// the leveled landing (park,
// note, close). A script's AddItem of a leveled list on the
// seat's own player (OnCall's step (e)) is parked here by its stack id
// instead of queued: the native answers kInProgress with no container event,
// and 3.0 to 3.4 ms later SkyrimScript::AddItemFunctor's operator() runs on a
// worker thread with the call's stack id (DelayFunctor.h:43, stackID, equal
// to the call's Stack::stackID six of six) and lands the roll inside it as
// container events. The functor's
// window
// (ScriptNatives::FunctorWindow, Hooks.cpp's thunk) notes each add into the
// call's self onto the parked call (NoteContainerChange), and its close
// queues the call into the ordinary batch with what landed: each base once,
// its count summed (saturating at the engine's int32), at most kMaxLanded
// (the wire's cap::SCRIPT_CALL_LANDED); a base past it, or one the wire
// cannot carry (at or above 0xff000000), is counted and never sent. A stack
// waits on its latent call, so one stack id names one parked call. The
// table: its own mutex, its size in an atomic for the lock-free empty test,
// at most kMaxParked (the oldest let go with a line), each let go with a
// line kParkMs after its park when no functor ran (a killed stack, a load
// mid-wait), swept from Tick and cleared at a load (ClearAtLoad). The park
// mutex is released before QueueCall takes the batch mutex, no engine
// function is called under either, and the batch's flush is scheduled
// through AddTickTask, whose queue takes its own lock
// (viet/include/TaskQueue.h:18-22), so the functor's worker thread may queue.
// The code assumes a list that rolls several entries (LVLF use all, or each
// item in count) lands every one inside the functor, and that
// the functor runs within kParkMs of its call while
// a menu is open (60 s, not the trace's milliseconds, so a VM held back by a
// menu does not expire a real reward; UNMEASURED)
constexpr std::uint64_t kParkMs = 60'000;
constexpr std::size_t kMaxParked = 64;
constexpr std::size_t kMaxLanded = 255;

struct Parked
{
  QueuedCall call;
  std::vector<Landing> landed;
  // bases past kMaxLanded, or at or above 0xff000000: noted, never sent
  std::uint32_t overflow = 0;
  std::uint64_t parkedMs = 0;
};

struct
{
  std::unordered_map<RE::VMStackID, Parked> calls;
  std::mutex m;
  std::atomic<std::size_t> size{ 0 };
} g_park;

// the window open on this thread: the stack of the AddItemFunctor whose
// operator() runs here, 0 outside one (ScriptNatives::FunctorWindow)
thread_local RE::VMStackID t_functorStack = 0;

// the switch (scriptLeveledLandings, ClientSetting's;
// a kill switch), read once at kDataLoaded before
// the replacement is installed and never written after; on unless false.
// Off, nothing is parked: a leveled AddItem on the seat's own player crosses
// at its call as before and the server refuses it E_SCRIPTCALL_LEVELED (the
// lab's A/B), the functor's window opening and noting nothing
bool g_leveledLandings = true;

// the slot's read-back, once (ReadSlotOnce)
std::atomic<bool> g_slotRead{ false };

// the drop and expiry lines, one a minute, each with the count since the last
constexpr std::uint64_t kDropLineMs = 60'000;
std::atomic<std::uint64_t> g_dropLineMs{ 0 };
std::atomic<std::uint32_t> g_dropsSince{ 0 };
// the close lines: the first kCloseLines, then every hundredth
constexpr std::uint64_t kCloseLines = 64;
std::atomic<std::uint64_t> g_closes{ 0 };

// a parked call as its lines name it: "<Class>.<Name> <list> on <self> (from
// <caller>.<handler>), stack <id>"
std::string ParkedName(const QueuedCall& call)
{
  const std::uint32_t list =
    call.argCount > 0 && call.args[0].kind == CallArg::Kind::Form
    ? call.args[0].formId
    : 0;
  return fmt::format("{}.{} {:x} on {:x} (from {}.{}), stack {}",
                     g_natives[call.row].cls, g_natives[call.row].fn, list,
                     call.self, call.caller, call.handler, call.stackId);
}

// a parked call let go with nothing reported, the line one a minute with the
// count of such calls since the last line
void DropLine(const QueuedCall& call, const char* why)
{
  g_dropsSince.fetch_add(1, std::memory_order_relaxed);
  const std::uint64_t now = NowMs();
  std::uint64_t last = g_dropLineMs.load(std::memory_order_relaxed);
  if (last != 0 && now - last < kDropLineMs) {
    return;
  }
  if (!g_dropLineMs.compare_exchange_strong(last, now)) {
    return;
  }
  logger::info("[verb:scripts] own {}: {}, nothing reported ({} such since "
               "the last line)",
               ParkedName(call), why, g_dropsSince.exchange(0));
}

// the slot check (no plugin is taken to rewrite slot 01 after the thunk's
// write; SKSE took slot 1
// of the cast handlers over the fork's own write, Hooks.cpp's note on
// InstallCastAnswerSink): the slot read back once, at the first park, and a
// warn line when it no longer holds the thunk, so a later write is never
// silent; each parked call then expires with its line, and the server
// refuses a leveled call that carries no landing as before
void ReadSlotOnce()
{
  bool expected = false;
  if (!g_slotRead.compare_exchange_strong(expected, true)) {
    return;
  }
  if (!Hooks::AddItemFunctorSlotHolds()) {
    logger::warn("[verb:scripts] AddItemFunctor's operator() slot 01 no "
                 "longer holds the platform's thunk (likely a later write): a "
                 "parked leveled AddItem expires unreported");
  }
}

// a leveled AddItem parked by its stack id; a call already parked on the
// stack, or the oldest past kMaxParked, let go with its line
void Park(RE::VMStackID stackId, QueuedCall&& call)
{
  ReadSlotOnce();
  std::optional<QueuedCall> displaced;
  const char* why = "";
  {
    std::lock_guard<std::mutex> lock(g_park.m);
    auto it = g_park.calls.find(stackId);
    if (it != g_park.calls.end()) {
      displaced = std::move(it->second.call);
      why = "a later call on its stack parked over it";
      g_park.calls.erase(it);
    } else if (g_park.calls.size() >= kMaxParked) {
      auto oldest = g_park.calls.begin();
      for (auto jt = g_park.calls.begin(); jt != g_park.calls.end(); ++jt) {
        if (jt->second.parkedMs < oldest->second.parkedMs) {
          oldest = jt;
        }
      }
      displaced = std::move(oldest->second.call);
      why = "the park full, the oldest let go";
      g_park.calls.erase(oldest);
    }
    Parked& parked = g_park.calls[stackId];
    parked.call = std::move(call);
    parked.parkedMs = NowMs();
    g_park.size.store(g_park.calls.size());
  }
  if (displaced) {
    DropLine(*displaced, why);
  }
}

// the parked call of a stack taken out; nothing for a stack with none, one
// atomic load while the park is empty
std::optional<Parked> TakeParked(RE::VMStackID stackId)
{
  if (g_park.size.load(std::memory_order_relaxed) == 0) {
    return std::nullopt;
  }
  std::lock_guard<std::mutex> lock(g_park.m);
  const auto it = g_park.calls.find(stackId);
  if (it == g_park.calls.end()) {
    return std::nullopt;
  }
  std::optional<Parked> parked = std::move(it->second);
  g_park.calls.erase(it);
  g_park.size.store(g_park.calls.size());
  return parked;
}

// a window's close (ScriptNatives::FunctorWindow): its stack's parked call
// queued with its landing, the lock released first
void CloseParked(RE::VMStackID stackId)
{
  std::optional<Parked> parked = TakeParked(stackId);
  if (!parked) {
    return;
  }
  const std::uint64_t n = g_closes.fetch_add(1) + 1;
  if (n <= kCloseLines || n % 100 == 0) {
    const std::string overflow = parked->overflow == 0
      ? std::string()
      : fmt::format(" ({} more not sent: past the wire's {} or no "
                    "load-order form)",
                    parked->overflow, kMaxLanded);
    if (parked->landed.empty()) {
      logger::info("[verb:scripts] own {}: its roll landed nothing in its "
                   "AddItemFunctor, reported with an empty landing{}",
                   ParkedName(parked->call), overflow);
    } else {
      std::string bases;
      for (const Landing& landing : parked->landed) {
        bases += fmt::format("{}{:x} x{}", bases.empty() ? "" : ", ",
                             landing.formId, landing.count);
      }
      logger::info("[verb:scripts] own {}: its roll landed {} base(s) in its "
                   "AddItemFunctor ({}), reported with the call{}",
                   ParkedName(parked->call), parked->landed.size(), bases,
                   overflow);
    }
  }
  parked->call.landed = std::move(parked->landed);
  QueueCall(std::move(parked->call));
}

// a parked call let go with its line (OnCall's native answered without
// queueing its functor)
void DropParked(RE::VMStackID stackId, const char* why)
{
  std::optional<Parked> parked = TakeParked(stackId);
  if (parked) {
    DropLine(parked->call, why);
  }
}

// the parked calls past kParkMs let go with their lines, once a frame from
// Tick; one atomic load while the park is empty
void SweepParked(std::uint64_t now)
{
  if (g_park.size.load(std::memory_order_relaxed) == 0) {
    return;
  }
  std::vector<QueuedCall> expired;
  {
    std::lock_guard<std::mutex> lock(g_park.m);
    for (auto it = g_park.calls.begin(); it != g_park.calls.end();) {
      if (now >= it->second.parkedMs + kParkMs) {
        expired.push_back(std::move(it->second.call));
        it = g_park.calls.erase(it);
      } else {
        ++it;
      }
    }
    g_park.size.store(g_park.calls.size());
  }
  for (const QueuedCall& call : expired) {
    DropLine(call, "no AddItemFunctor ran within 60 s");
  }
}

void ClearParked()
{
  std::lock_guard<std::mutex> lock(g_park.m);
  g_park.calls.clear();
  g_park.size.store(0);
}

// The turns this game's graph is owed on a world object it owns: one for
// each latent action answered at once (OwnedObject::AnswersAtOnce) on a row
// whose event the object keeps, which the client plays on this game's graph
// later, in the script's order, through a PlayAnimationAndWait of its own
// (skymp5-client's ObjectAnimationService); one fewer when a call of that
// native the platform made on the object ends true
// (ScriptNatives::NotePlatformLatentEnd), and as many fewer as
// OwnedObject::OwedAfter says when the client settles turns with no play
// (ScriptNatives::SettleOwedTurns). While any is owed the object's
// graph stands behind its script, and OnCall answers the object's next
// latent action at once too. An object's turns go with this game's hosting
// of its cell (ScriptNatives::ForgetOwedTurns) and at a game load
// (ClearOwed). Locked: OnCall runs on the VM's threads, a latent call's end
// on the thread that returns its result; one atomic load while none is owed
constexpr std::size_t kMaxOwed = 64;

struct OwedTurns
{
  std::uint32_t turns = 0;
  // the row answered last, and the object's cell when its first was owed
  std::size_t row = 0;
  std::uint32_t cell = 0;
};

struct
{
  std::unordered_map<std::uint32_t, OwedTurns> objects;
  std::mutex m;
  std::atomic<std::size_t> size{ 0 };
} g_owed;

// the turns owed on an object, 0 for none
std::uint32_t OwedTurnsOn(std::uint32_t object)
{
  if (g_owed.size.load(std::memory_order_relaxed) == 0) {
    return 0;
  }
  std::lock_guard<std::mutex> lock(g_owed.m);
  const auto it = g_owed.objects.find(object);
  return it == g_owed.objects.end() ? 0 : it->second.turns;
}

// one more turn owed on an object, by the row answered and the object's
// cell; the turns owed after it, 0 when kMaxOwed objects are owed turns
// already (the turn is not counted)
std::uint32_t OweTurn(std::uint32_t object, std::size_t row,
                      std::uint32_t cell)
{
  std::lock_guard<std::mutex> lock(g_owed.m);
  auto it = g_owed.objects.find(object);
  if (it == g_owed.objects.end()) {
    if (g_owed.objects.size() >= kMaxOwed) {
      return 0;
    }
    it = g_owed.objects.emplace(object, OwedTurns{}).first;
    it->second.cell = cell;
    g_owed.size.store(g_owed.objects.size());
  }
  it->second.row = row;
  return ++it->second.turns;
}

void ClearOwed()
{
  std::lock_guard<std::mutex> lock(g_owed.m);
  g_owed.objects.clear();
  g_owed.size.store(0);
}

// a window's note (ScriptNatives::NoteContainerChange) onto its stack's
// parked call: a new item (no old container) in the call's self, a base and
// a positive count, folded by base
void NoteLanding(RE::VMStackID stackId, std::uint32_t oldContainer,
                 std::uint32_t newContainer, std::uint32_t base,
                 std::int32_t count)
{
  if (oldContainer != 0 || base == 0 || count <= 0 ||
      g_park.size.load(std::memory_order_relaxed) == 0) {
    return;
  }
  std::lock_guard<std::mutex> lock(g_park.m);
  const auto it = g_park.calls.find(stackId);
  if (it == g_park.calls.end() || newContainer != it->second.call.self) {
    return;
  }
  Parked& parked = it->second;
  if (base >= 0xff000000) {
    ++parked.overflow;
    return;
  }
  for (Landing& landing : parked.landed) {
    if (landing.formId == base) {
      landing.count = static_cast<std::int32_t>(
        std::min<std::int64_t>(std::int64_t{ landing.count } + count,
                               std::numeric_limits<std::int32_t>::max()));
      return;
    }
  }
  if (parked.landed.size() >= kMaxLanded) {
    ++parked.overflow;
    return;
  }
  parked.landed.push_back(Landing{ base, count });
}

// rung 3's touch (ADR-068, the script record; OnCall's (e)): an owned
// state row's call queued as kind "touch", no arguments, with its caller and
// the caller's self as every batched call carries them, so skymp5-client's
// ScriptStateService takes the self and the caller's self as due for
// SerializeScriptState. Filtered here, cheapest first: nothing at
// all while the switch is off (setScriptRecordTouches), then dropped when
// neither is a world object a record can carry (the self an actor or at or
// above 0xff000000; the caller's self no reference, an actor, or at or
// above it: SerializeScriptState refuses those) and when this frame's batch
// already holds the pair, so a script's loop of state calls crosses once a
// frame; the caller's names are read last, for a touch that is queued
void QueueTouch(std::size_t row, const RowInfo& info,
                const RE::BSScript::Stack* stack,
                const RE::BSScript::StackFrame* top,
                const RE::TESObjectREFR* ref, bool isActor)
{
  if (!g_touchesEnabled.load(std::memory_order_relaxed)) {
    return;
  }
  const RE::TESObjectREFR* callerRef = CallerRefOf(top->previousFrame);
  const std::uint32_t callerSelf = callerRef ? callerRef->formID : 0;
  const bool selfCarries = !isActor && ref->formID < 0xff000000;
  const bool callerCarries = callerRef &&
    callerRef->GetFormType() != RE::FormType::ActorCharacter &&
    callerSelf < 0xff000000;
  if (!selfCarries && !callerCarries) {
    return;
  }
  const std::uint64_t key =
    (static_cast<std::uint64_t>(ref->formID) << 32) | callerSelf;
  {
    std::lock_guard<std::mutex> lock(g_batchMutex);
    if (!g_touched.insert(key).second) {
      return;
    }
  }
  QueuedCall call;
  call.row = row;
  call.self = ref->formID;
  call.callerSelf = callerSelf;
  call.latent = info.latent;
  call.stackId = stack->stackID;
  call.touch = true;
  NameCaller(top->previousFrame, call.caller, call.handler);
  QueueCall(std::move(call));
}

// a followed body's motion call neutralized in the native's own frame, before
// the original marshals it (MarshallAndDispatch unpacks every argument from
// the frame at the call, CommonLibSSE-NG include/RE/N/NativeFunction.h:91-92):
// SetMotionType's motion type (its first parameter, an Int, FunctionsDump.txt)
// becomes 4, Keyframed (TESObjectREFR::MotionType::kKeyframed,
// include/RE/T/TESObjectREFR.h:126-135), and ApplyHavokImpulse's magnitude
// (its fourth, a Float) becomes 0, so the body runs and ends the script's
// latent wait as the engine ends it, while the body stays where the prop
// stream holds it. Run, not skipped: both rows are latent, and what a skipped
// latent must leave is unread, a skipped one perhaps never resuming
// its script. The code assumes the value written here is the one the body
// reads, and the engine's Keyframed and a zero impulse leave a followed body
// still under the stream (the seven rocks agree within
// 32 units on both seats and the server after 6 s). False, nothing written,
// when the frame does not hold the row's declared shape; `what` names the
// write for the log
bool Neutralize(const RowInfo& info, const RE::BSScript::StackFrame* top,
                std::uint32_t page, std::string& what)
{
  const bool motion = info.trap == TrapRow::Motion;
  const std::uint32_t index = motion ? 0 : 3;
  if (info.params != (motion ? 2u : 4u) ||
      !(motion ? info.types[index].IsInt() : info.types[index].IsFloat())) {
    return false;
  }
  if (page == kNoPage) {
    page = top->GetPageForFrame();
  }
  if (page == kNoPage) {
    return false;
  }
  RE::BSScript::Variable& arg = top->GetStackFrameVariable(index, page);
  if (motion && arg.IsInt()) {
    what = fmt::format("motion type 4 (Keyframed) for the script's {}",
                       arg.GetSInt());
    arg.SetSInt(
      static_cast<std::int32_t>(RE::TESObjectREFR::MotionType::kKeyframed));
    return true;
  }
  if (!motion && arg.IsFloat()) {
    what = fmt::format("magnitude 0 for the script's {}", arg.GetFloat());
    arg.SetFloat(0.f);
    return true;
  }
  return false;
}

// a trap family reference's call (ADR-068's trap rule), every seat's own:
// every seat fires its own copy, so the call runs here and is counted
// " (trap)". An action row runs under the script action's mark for its
// extent, so the engine-level animation hooks leave it too, and is never
// queued (every seat plays it from its own firing: no ScriptCall, no mirror,
// no lastAnimation). A state row is the copy's own state, except the three
// trap hooks' rows, which cross in the batch as kind "state"; a followed
// body's two motion rows run neutralized instead, counted " (followed)".
//
// First, the trigger's look (ADR-068):
// under the presser rule a family trigger fires on its presser's owner
// alone, and that
// seat owns the trigger's own calls on itself during the firing (a Tripwire's
// SetMotionType on its rope, a plate's 'Down' and 'Up', its sound, a bone
// alarm's impulse and its noise), which cross from it and play on every
// other seat. With the switch on (setTriggerLook, the presser rule on too),
// a look row's call is a look when the subject's firing window is open
// (TrapFamily::Firing, noted by the presser rule's owned branch) and the
// calling script's self (CallerRefOf, the frame below the native's) is the
// subject, so a linked trap's own calls and another reference's never are:
// it is queued as kind "look" (its self the subject's form id, or the
// frame's own for an Arg0Method row, Sound.Play's Sound), counted " (look)",
// and still runs here as the script wrote it: an animation row under the
// script action's mark, a motion row unneutralized (a trigger is never
// Followed). A look that cannot be queued (an array parameter, a self that
// names no form, a frame mismatch: each counted) still runs here. A
// look-only row outside a look is counted " (local)" and never queued
Marks OnFamilyCall(std::size_t row, const RowInfo& info,
                   const RE::BSScript::Stack* stack,
                   const RE::BSScript::StackFrame* top, std::uint32_t page,
                   std::uint32_t self)
{
  Marks marks;
  const NativeRow& native = g_natives[row];
  if (info.look && g_triggerLook.load(std::memory_order_relaxed) &&
      Frida::TriggerPresserRuleOn() &&
      TrapFamily::Firing::Open(self, NowMs())) {
    const RE::TESObjectREFR* callerRef = CallerRefOf(top->previousFrame);
    if (callerRef && callerRef->formID == self) {
      // the Sound's own form id for Sound.Play (EveryoneSelfId's read: a
      // form's id from its kind-0 handle, kept when the form table knows it)
      const std::uint32_t callSelf =
        native.subject == NativeSubject::Arg0Method ? EveryoneSelfId(top->self)
                                                    : self;
      marks.action = native.kind == NativeKind::Action && !info.lookOnly;
      if (!info.relayable) {
        Count(row, kCountUnrelayable);
        return marks;
      }
      if (callSelf == 0) {
        Count(row, kCountUnresolved);
        return marks;
      }
      if (!QueueFromFrame(row, info, stack, top, page, callSelf, std::nullopt,
                          true)) {
        return marks;
      }
      Count(row, kCountLook);
      static std::atomic<uint64_t> s_looks{ 0 };
      const auto n = ++s_looks;
      if (n <= 3 || n % 100 == 0) {
        logger::info("[verb:traps] {}.{} on {:x}: its firing seat's look, "
                     "queued ({} so far)",
                     native.cls, native.fn, self, n);
      }
      return marks;
    }
  }
  if (info.lookOnly) {
    Count(row, kCountLocal);
    return marks;
  }
  if (native.kind == NativeKind::Action) {
    marks.action = true;
    Count(row, kCountTrap);
    return marks;
  }
  if (info.trap == TrapRow::None) {
    Count(row, kCountTrap);
    return marks;
  }
  if (info.trap != TrapRow::Destroyed && TrapFamily::Followed::Is(self)) {
    std::string what;
    if (!Neutralize(info, top, page, what)) {
      Count(row, kCountFrameMismatch);
      return marks;
    }
    Count(row, kCountFollowed);
    static std::atomic<uint64_t> s_neutralized{ 0 };
    const auto n = ++s_neutralized;
    if (n <= 3 || n % 100 == 0) {
      logger::info("[verb:traps] {}.{} on {:x}, a trap body another seat "
                   "streams: run with {}, counted (followed) ({} so far)",
                   native.cls, native.fn, self, what, n);
    }
    return marks;
  }
  if (!info.relayable) {
    Count(row, kCountUnrelayable);
    return marks;
  }
  QueueFromFrame(row, info, stack, top, page, self);
  return marks;
}

// rung 4's AliasFill, the reference half (ADR-068 amendment B; the
// plan's 1(a)): an alias row's call (the alias-fill hook) queued on every
// seat, its self the alias's quest (the handle's low 32 bits, EveryoneSelfId's
// id) and beside it the alias's id (AliasIdOfHandle), its arguments, caller
// and caller's self as every batched call carries them; never counted (a
// batched call is the batch's). Filtered here as the engine's own
// GetObjectForHandle filters an alias's handle (adr065 Q1: 53512 refuses a
// form that is no Quest, FormTypes.h:217): a self whose handle is no
// alias's, or whose low 32 bits name no quest the form table knows, is
// counted " (unresolved)", its first three logged, and never crosses (the
// alias encoding failing reads there)
void OnAliasCall(std::size_t row, const RowInfo& info,
                 const RE::BSScript::Stack* stack,
                 const RE::BSScript::StackFrame* top)
{
  const RE::BSScript::Object* object = ObjectOf(top->self);
  const RE::VMHandle handle = object ? object->GetHandle() : 0;
  const std::optional<std::uint16_t> alias = AliasIdOfHandle(handle);
  const std::uint32_t quest = FormIdOfHandle(handle);
  const RE::TESForm* form =
    alias && quest != 0 ? RE::TESForm::LookupByID(quest) : nullptr;
  if (!form || form->GetFormType() != RE::FormType::Quest) {
    Count(row, kCountUnresolved);
    static std::atomic<uint64_t> s_unresolved{ 0 };
    if (++s_unresolved <= 3) {
      logger::warn("[verb:scripts] {}.{}'s self, handle {:x}, names no "
                   "alias of a quest the form table knows (its encoding: "
                   "kind 0, a middle word below 0xFFFF, the quest in the low "
                   "32 bits); counted (unresolved), not batched",
                   g_natives[row].cls, g_natives[row].fn, handle);
    }
    return;
  }
  if (!info.relayable) {
    Count(row, kCountUnrelayable);
    return;
  }
  QueueFromFrame(row, info, stack, top, kNoPage, quest, alias);
}

// ADR-068 rung 5: the acting scope
// (ActingScope.h). A stage, a start or a stop another player's seat set, or
// a trigger entry another player's figure made, runs its scripts here for
// that player: on a stack scoped to the acting player, step (0) of OnCall
// below makes the player's own actor (0x14) in the native's frame that
// player's figure, Game.GetPlayer answers the figure (the return swap), and
// a stage, a start or a stop the stack sets carries the scope on (the
// propagation). A scoped call is then judged as any call on the figure: an
// animation row on it local, a state row on it not hosted (a figure is never
// in the hosted set), so a relayed fragment's player-targeted effects land
// on the figure, cosmetic, or on None when it is absent here, never on this
// seat's own player; the acting player's own seat runs that fragment
// natively, and its own channels carry the effects
// A state or an action row the scoped column puts on the acting player is
// the exception: called on the figure it never runs here, and OnAct forwards
// it to the acting player's own game or skips it (ActRoute.h)

// the player's own actor in a value: a script object whose handle is the
// plain form 0x14's (the handle encoding above)
bool IsPlayersOwn(const RE::BSScript::Variable& v)
{
  const RE::BSScript::Object* object = ObjectOf(v);
  if (!object) {
    return false;
  }
  const RE::VMHandle handle = object->GetHandle();
  return IsPlainFormHandle(handle) && FormIdOfHandle(handle) == 0x14;
}

// the acting player's figure as this seat holds it, null when it is absent
// here (its local id 0, or an id the form table names no actor for)
RE::Actor* FigureOf(const ActingScope::Player& player)
{
  return player.figure != 0 ? RE::TESForm::LookupByID<RE::Actor>(player.figure)
                            : nullptr;
}

// the figure packed over a value: CommonLibSSE-NG's PackHandle
// (src/RE/P/PackUnpack.cpp:48-80) with ActorCharacter's VM type, the figure's
// bound Actor object found, or created and bound, through the handle policy,
// as a native's own object result is packed; None for a null figure
// (PackHandle's SetNone, first). The code assumes a 0x14 self or argument
// rewritten so dispatches on the figure (the census's
// " (acting)" row, and no "Cannot call ... on a None object" for a figure
// that is present)
void PackFigure(RE::BSScript::Variable& v, RE::Actor* figure)
{
  RE::BSScript::PackHandle(&v, figure,
                           static_cast<RE::VMTypeID>(RE::Actor::FORMTYPE));
}

// the join's key: the stack's root frame, its first, read down
// previousFrame (CommonLibSSE-NG include/RE/S/StackFrame.h:22) at most
// Stack::frames times (Stack.h:74; cut at kMaxRootFrames), and its self's
// form id by the handle's low 32 bits (FormIdOfHandle): a quest's fragment
// and its alias scripts carry the quest's id there (the code assumes a
// relayed stage's fragment stack roots at the QF script's Fragment_N with
// the quest's object as self; the alias half is AliasIdOfHandle's
// encoding), a trigger's script the trigger's; 0 for a root with no object,
// or one whose handle is of a kind other than 0 (an inventory item's or an
// active effect's, per ScriptState.cpp), which no arm's subject names. An
// alias's stack joins first by the reference that fills the alias
// (JoinSubjectsOf, below)
constexpr std::uint32_t kMaxRootFrames = 1024;

// the walk, one for both the join's key and the quest cause's root
// (MarkQuestCause):
// the stack's first frame, null for a stack with none
const RE::BSScript::StackFrame* RootFrameOf(const RE::BSScript::Stack* stack)
{
  const RE::BSScript::StackFrame* frame = stack->top;
  const std::uint32_t frames = std::min(stack->frames, kMaxRootFrames);
  for (std::uint32_t i = 1; frame && frame->previousFrame && i < frames; ++i) {
    frame = frame->previousFrame;
  }
  return frame;
}

// a frame's self's form id by its handle's low 32 bits, 0 as above
std::uint32_t SubjectOfFrame(const RE::BSScript::StackFrame* frame)
{
  const RE::BSScript::Object* object = frame ? ObjectOf(frame->self) : nullptr;
  if (!object) {
    return 0;
  }
  const RE::VMHandle handle = object->GetHandle();
  return (handle >> 48) == 0 ? FormIdOfHandle(handle) : 0;
}

// the reference that fills a quest's alias by the alias's id (BGSBaseAlias::
// aliasID, BGSBaseAlias.h:77; the quest's aliases under its aliasAccessLock,
// TESQuest.h:259 and :262; BGSRefAlias::GetReference, BGSRefAlias.h:149),
// 0 for an empty alias, a quest the form table does not know or an alias that
// is no reference alias
std::uint32_t FilledRefOf(std::uint32_t questId, std::uint16_t aliasId)
{
  auto* quest = RE::TESForm::LookupByID<RE::TESQuest>(questId);
  if (!quest) {
    return 0;
  }
  const RE::BGSRefAlias* refAlias = nullptr;
  {
    RE::BSReadLockGuard guard{ quest->aliasAccessLock };
    for (const auto* alias : quest->aliases) {
      if (alias && alias->aliasID == aliasId &&
          alias->GetVMTypeID() == RE::BGSRefAlias::VMTYPEID) {
        refAlias = static_cast<const RE::BGSRefAlias*>(alias);
        break;
      }
    }
  }
  const RE::TESObjectREFR* ref = refAlias ? refAlias->GetReference() : nullptr;
  return ref ? ref->formID : 0;
}

// the subjects a stack joins an acting scope's arm by
// (ScopeArm::JoinSubjects): a quest alias's stack by the reference that
// fills the alias, then by its quest; any other by its root's own form
ScopeArm::Subjects JoinSubjectsOf(const RE::BSScript::Stack* stack)
{
  const RE::BSScript::StackFrame* root = RootFrameOf(stack);
  const RE::BSScript::Object* object = root ? ObjectOf(root->self) : nullptr;
  if (!object) {
    return {};
  }
  const RE::VMHandle handle = object->GetHandle();
  const std::optional<std::uint16_t> alias = AliasIdOfHandle(handle);
  const std::uint32_t form = (handle >> 48) == 0 ? FormIdOfHandle(handle) : 0;
  return ScopeArm::JoinSubjects(alias.has_value(),
                                alias ? FilledRefOf(form, *alias) : 0, form);
}

// the form a quest stage's cause names as its root's self
// (ScopeArm::CauseSelf): for a stack rooted at a quest alias, the reference
// that fills the alias (FilledRefOf), where the event that ran its script was
// sent, unless the alias is empty or the player fills it; else the root's
// own form (`subject`, SubjectOfFrame's: an alias's quest, a fragment's
// quest, scene, package or info, a reference's own)
std::uint32_t CauseSelfOf(const RE::BSScript::StackFrame* root,
                          std::uint32_t subject)
{
  const RE::BSScript::Object* object = root ? ObjectOf(root->self) : nullptr;
  const std::optional<std::uint16_t> alias =
    object ? AliasIdOfHandle(object->GetHandle()) : std::nullopt;
  return ScopeArm::CauseSelf(alias.has_value(),
                             alias ? FilledRefOf(subject, *alias) : 0, subject,
                             0x14);
}

// a scope as the lines name it: its acting player's, or a relay's that names
// none (setRelayedScope's, ActingScope::Swaps false), never "acting player
// 0"
std::string ScopeText(const ActingScope::Scope& scope)
{
  return ActingScope::Swaps(scope)
    ? fmt::format("acting player {:x}'s scope", scope.player.serverId)
    : std::string("a relay's scope with no acting player");
}

// step (0)'s scope: the stack's own once it joined one (kept for its life,
// ActingScope::kJoinedMs), else, inside an armed window, the arm's for the
// stack's root subject, joined at this call. Asked for every native the game
// calls, not only tabled ones (a PlayerRef property is a 0x14 self on any
// native), one relaxed load while no scope exists.
// The platform's own call is never scoped: step (b)'s direct test
// first, its live test before a join (a latent call the platform dispatched
// roots at the very quest the client applies); the frame must be the
// native's own, step (c)'s test, before its frame is read
std::optional<ActingScope::Scope> ScopeOfStack(
  const RE::BSScript::Stack* stack);

std::optional<ActingScope::Scope> ScopeOfCall(
  const RE::BSScript::IFunction* fn, const RE::BSScript::Stack* stack)
{
  if (!ActingScope::Any() || !stack) {
    return std::nullopt;
  }
  const RE::BSScript::StackFrame* top = stack->top;
  if (!top || top->owningFunction.get() != fn) {
    return std::nullopt;
  }
  return ScopeOfStack(stack);
}

// a stack's scope, the one ScopeOfCall reads for a native's own frame and
// the object compare reads for an instruction's: the stack's own once it
// joined one, else, inside an armed window, the arm's for its root subject,
// joined here. A stack whose first instruction compares its activator with
// a property holding the player has made no native call yet, so the
// compare joins it as a native's call would
std::optional<ActingScope::Scope> ScopeOfStack(
  const RE::BSScript::Stack* stack)
{
  if (!ActingScope::Any() || !stack) {
    return std::nullopt;
  }
  if (PlatformCall::Active() ||
      (g_nativeCallRequirements.stackId != 0 &&
       stack->stackID == g_nativeCallRequirements.stackId)) {
    return std::nullopt;
  }
  if (auto scope = ActingScope::Of(stack->stackID)) {
    return scope;
  }
  if (!ActingScope::Armed() ||
      PlatformCall::IsLiveCallback(stack->callback.get())) {
    return std::nullopt;
  }
  const ScopeArm::Subjects subjects = JoinSubjectsOf(stack);
  std::uint32_t root = subjects.first;
  auto joined = ActingScope::Join(stack->stackID, root);
  if (!joined) {
    root = subjects.second;
    joined = ActingScope::Join(stack->stackID, root);
  }
  if (!joined) {
    return std::nullopt;
  }
  if (joined->capped) {
    // a stack its arm's cap left out (a trigger entry's
    // cap too): the first three per
    // scope, then every hundredth overall
    if (ActingScope::LineDue(joined->scope.seq, ActingScope::Line::kRefuse)) {
      logger::info("[verb:quests] stack {} rooted at {:x} left out of {}: "
                   "its arm joined its {} stack(s)",
                   stack->stackID, root, ScopeText(joined->scope),
                   joined->joins);
    }
    return std::nullopt;
  }
  if (ActingScope::LineDue(joined->scope.seq, ActingScope::Line::kJoin)) {
    logger::info("[verb:quests] stack {} rooted at {:x} joined {} ({} "
                 "stack(s) joined by its arm)",
                 stack->stackID, root, ScopeText(joined->scope),
                 joined->joins);
  }
  return joined->scope;
}

// step (0)'s swaps, in the native's own frame, from which its body reads
// its self and its arguments (MarshallAndDispatch, CommonLibSSE-NG
// include/RE/N/NativeFunction.h:81-92): its self (StackFrame.h:27) and each
// argument, read through the engine's own accessor (Stack::
// GetStackFrameVariable, Address Library 104484) with the frame's page, that
// names the player's own actor is rewritten to the acting player's figure;
// with the figure absent here an argument becomes None (the code assumes
// the native's body takes a None argument as a script's None), and a self
// naming the player leaves the frame alone and asks for the call to be
// skipped (`skip`): a None self written
// here would reach the engine's own Call after the VM's None check ran, and
// what Call does with it is unread, so OnCall takes the lever's skip path
// instead (SetEmptyResult, the native's declared return's empty result,
// kCompleted; a latent native's skip rests on SetEmptyResult's assumption,
// as the lever's does).
// With `ownSubject`, a shared step's fragment (ActsForOther false), the
// player the call acts on, its self or a static's argument, stays this
// game's own player: only a method on another object (an NPC's target, an
// alias's fill) has its arguments naming the player swapped, a world write
// that names the player who acted.
// The count of values rewritten or skipped, its first lines per scope logged
std::uint32_t SwapPlayer(const RE::BSScript::IFunction* fn,
                         RE::BSScript::Stack* stack,
                         const ActingScope::Scope& scope, bool ownSubject,
                         bool& skip)
{
  RE::BSScript::StackFrame* top = stack->top;
  RE::Actor* figure = nullptr;
  bool looked = false;
  const auto figureOnce = [&]() {
    if (!looked) {
      looked = true;
      figure = FigureOf(scope.player);
    }
    return figure;
  };
  std::uint32_t swapped = 0;
  if (ownSubject && (IsPlayersOwn(top->self) || !ObjectOf(top->self))) {
    return 0;
  }
  if (IsPlayersOwn(top->self)) {
    if (!figureOnce()) {
      skip = true;
      if (ActingScope::LineDue(scope.seq, ActingScope::Line::kSwap)) {
        logger::info("[verb:quests] {}.{}: its self names the player, acting "
                     "player {:x}'s figure {:x} (absent here, skipped), "
                     "stack {}",
                     fn->GetObjectTypeName().c_str(), fn->GetName().c_str(),
                     scope.player.serverId, scope.player.figure,
                     stack->stackID);
      }
      return 1;
    }
    PackFigure(top->self, figure);
    ++swapped;
  }
  const std::uint32_t params = std::min(fn->GetParamCount(), kMaxArgs);
  const std::uint32_t page = params > 0 ? top->GetPageForFrame() : kNoPage;
  for (std::uint32_t i = 0; page != kNoPage && i < params; ++i) {
    RE::BSScript::Variable& arg = top->GetStackFrameVariable(i, page);
    if (IsPlayersOwn(arg)) {
      PackFigure(arg, figureOnce());
      ++swapped;
    }
  }
  if (swapped != 0 &&
      ActingScope::LineDue(scope.seq, ActingScope::Line::kSwap)) {
    logger::info("[verb:quests] {}.{}: {} value(s) naming the player swapped "
                 "for acting player {:x}'s figure {:x}{}, stack {}",
                 fn->GetObjectTypeName().c_str(), fn->GetName().c_str(),
                 swapped, scope.player.serverId, scope.player.figure,
                 figure ? "" : " (absent here, None)", stack->stackID);
  }
  return swapped;
}

// a skipped scene start's line, the first per scene in each census
// window (g_sceneLines;
// the scene by its self's handle, EveryoneSelfId's read, 0 when it names no
// form): which start, the calling script, the scope's player, and why it is
// skipped
void LogRelayedSceneStart(const RE::BSScript::IFunction* fn,
                          const RE::BSScript::Stack* stack,
                          const ActingScope::Scope& scope)
{
  const RE::BSScript::StackFrame* top = stack->top;
  const std::uint32_t scene = EveryoneSelfId(top->self);
  if (!SelfLineDue(g_sceneLines, scene)) {
    return;
  }
  std::string caller;
  std::string handler;
  NameCaller(top->previousFrame, caller, handler);
  logger::info("[verb:quests] {}.{} on {:x} from {}.{}: skipped inside {}, "
               "rooted at a relay, stack {}; the stage's cause seat starts "
               "the scene and claims its actors (ADR-073 step 5a)",
               fn->GetObjectTypeName().c_str(), fn->GetName().c_str(), scene,
               caller, handler, ScopeText(scope), stack->stackID);
}

// a request's stage or word as the lines name it
std::string StageText(std::int32_t stage)
{
  if (stage == ActingScope::kStart) {
    return "start";
  }
  if (stage == ActingScope::kStop) {
    return "stop";
  }
  return fmt::format("stage {}", stage);
}

// the scope's propagation: a Quest row called inside a scoped stack (a relayed
// fragment's chained SetStage, its Start or its Stop) requests the scope for
// the stage or the word it sets (chained), so the quest stage sink scopes
// that stage's fragment too and this seat's report of the stage names the
// scope's player (getActingPlayer, the C2S QuestStage's `acting`); a start
// or a stop arms the quest's scope at once, as setActingPlayer arms a
// relayed word. SetCurrentStageID's stage is its first argument, read
// through 104484 as the swaps read theirs; one outside the engine's u16
// requests nothing
void PropagateScope(std::size_t row, const RowInfo& info,
                    const RE::BSScript::Stack* stack,
                    const RE::BSScript::StackFrame* top, std::uint32_t quest,
                    const ActingScope::Scope& scope)
{
  if (quest == 0) {
    return;
  }
  std::int32_t stage = 0;
  switch (info.quest) {
    case QuestRow::Stage: {
      const std::uint32_t page =
        info.params > 0 ? top->GetPageForFrame() : kNoPage;
      if (page == kNoPage) {
        return;
      }
      const RE::BSScript::Variable& arg = top->GetStackFrameVariable(0, page);
      if (!arg.IsInt() || arg.GetSInt() < 0 || arg.GetSInt() > 0xFFFF) {
        return;
      }
      stage = arg.GetSInt();
      break;
    }
    case QuestRow::Start:
      stage = ActingScope::kStart;
      break;
    case QuestRow::Stop:
      stage = ActingScope::kStop;
      break;
    case QuestRow::None:
      return;
  }
  // the parent scope's root inherited unchanged (a trigger's
  // chained stage stays its host's to start scenes in)
  ActingScope::Request(quest, stage, scope.player, ActingScope::kChainedMs,
                       ActingScope::Origin::kChained, scope.root);
  if (stage < 0) {
    ActingScope::Arm(quest, scope.player, ActingScope::kArmMs, scope.root);
  }
  if (ActingScope::LineDue(scope.seq, ActingScope::Line::kChain)) {
    logger::info("[verb:quests] {}.{} on {:x} ({}) inside {}, stack {}: the "
                 "scope requested for it (chained)",
                 g_natives[row].cls, g_natives[row].fn, quest,
                 StageText(stage), ScopeText(scope), stack->stackID);
  }
}

// whether an ObjectReference.Activate's frame makes `figure` use the call's
// subject: its first argument, the activator, is that figure, and its
// second, abDefaultProcessingOnly, is true (the engine's own use with no
// script event). A frame in no page, or arguments of another kind, is no
// such call
bool UsesAsFigure(const RowInfo& info, const RE::BSScript::StackFrame* top,
                  RE::BSScript::IObjectHandlePolicy* policy,
                  std::uint32_t figure)
{
  const std::uint32_t page =
    info.params > 1 ? top->GetPageForFrame() : kNoPage;
  if (page == kNoPage) {
    return false;
  }
  const RE::BSScript::Variable& only = top->GetStackFrameVariable(1, page);
  if (!only.IsBool() || !only.GetBool()) {
    return false;
  }
  const RE::TESObjectREFR* activator =
    RefOfObject(policy, ObjectOf(top->GetStackFrameVariable(0, page)), false);
  return activator && activator->formID == figure;
}

// the scope's carry onto an activation (ScopeArm::Carries): an
// ObjectReference.Activate a scoped stack calls on a reference this game
// owns arms that reference for the scope's player, its joins capped at the
// reference's own attached scripts, as a relayed press arms its target
// (ScriptState.cpp, ArmActivationImpl), so the OnActivate the call raises,
// rooted at the activated reference, reads the scope's player as the calling
// script did. The scope's root is inherited unchanged. abDefaultProcessingOnly
// is the call's second argument, read as PropagateScope reads a stage; a
// frame in no page carries nothing
void CarryScope(std::size_t row, const RowInfo& info,
                const RE::BSScript::Stack* stack,
                const RE::BSScript::StackFrame* top, RE::TESObjectREFR* ref,
                bool actor, const ActingScope::Scope& scope)
{
  const std::uint32_t page =
    info.params > 1 ? top->GetPageForFrame() : kNoPage;
  if (page == kNoPage) {
    return;
  }
  const RE::BSScript::Variable& only = top->GetStackFrameVariable(1, page);
  if (!only.IsBool()) {
    return;
  }
  const std::uint32_t scripts = actor ? 0 : ScriptState::ScriptsOn(ref);
  if (!ScopeArm::Carries(only.GetBool(), actor, scripts)) {
    return;
  }
  ActingScope::Arm(ref->formID, scope.player, ActingScope::kArmMs, scope.root,
                   ScriptState::ArmCapOn(ref));
  if (ActingScope::LineDue(scope.seq, ActingScope::Line::kChain)) {
    logger::info("[verb:quests] {}.{} on {:x} inside {}, stack {}: the scope "
                 "armed over its {} script(s) (carried)",
                 g_natives[row].cls, g_natives[row].fn, ref->formID,
                 ScopeText(scope), stack->stackID, scripts);
  }
}

// QuestCause.h: a Fragment_ root's self by its form type, the
// fragment script's attachment: a quest's own fragment, a topic info's, a
// scene's, a package's, a perk's (CommonLibSSE-NG include/RE/F/FormTypes.h:
// 216, 217, 219, 232 and 262); none for any other form or none
QuestCause::Self SelfKindOf(std::uint32_t subject)
{
  const RE::TESForm* form =
    subject != 0 ? RE::TESForm::LookupByID(subject) : nullptr;
  if (!form) {
    return QuestCause::Self::kNone;
  }
  switch (form->GetFormType()) {
    case RE::FormType::Quest:
      return QuestCause::Self::kQuest;
    case RE::FormType::Info:
      return QuestCause::Self::kInfo;
    case RE::FormType::Scene:
      return QuestCause::Self::kScene;
    case RE::FormType::Package:
      return QuestCause::Self::kPackage;
    case RE::FormType::Perk:
      return QuestCause::Self::kPerk;
    default:
      return QuestCause::Self::kNone;
  }
}

// QuestCause.h, the run-cause read's rule: a Quest row's call (the
// table's SetCurrentStageID, Start and Stop, the quest hooks) marked with its
// verdict for the pair it sets. The verdict is the stack's own once it joined
// a fragment's, else its root frame's class, read in one walk (RootFrameOf;
// the frame's script and function as NameCaller reads a caller's, its self's
// form type): a world root, a timer, the seat's own, or a quest's own
// fragment, which joins the quest's arm (the verdict of whoever set its
// stage, armed by FridaHooks.cpp's quest stage sink), so a seat-own chain
// stays the seat's and a world one the world's. A start or a stop is marked
// with the run word's verdict (a direct timer's the seat's own); a stage
// with the verdict it carries to its fragment (a timer's stage is the
// world's progress), and the quest's start beside it with the run word's
// verdict while the quest is not running (TESQuest::IsEnabled,
// CommonLibSSE-NG src/RE/T/TESQuest.cpp:42-45), since SetStage starts a
// stopped quest and that start is a word the calling stack made (a timer's
// the seat's own). A Start on a running
// quest and a Stop on a stopped one change nothing and raise no event, so
// they mark nothing: an untaken mark would lend its cause to the quest's
// next engine start or stop and the stages riding it (the review's note 4).
// Both tests are QuestCause::WordMade's, the one rule the console's typed
// commands share (PuppetApi.cpp markQuestCause); a quest
// the form table holds no TESQuest for marks its word as before.
// SetCurrentStageID's stage is its first argument, read as PropagateScope
// reads it; one outside the engine's u16 marks nothing. Never the platform's
// own call: OnCall's step (b) returns before
void MarkQuestCause(std::size_t row, const RowInfo& info,
                    const RE::BSScript::Stack* stack,
                    const RE::BSScript::StackFrame* top, std::uint32_t quest)
{
  if (quest == 0) {
    return;
  }
  std::int32_t stage = 0;
  switch (info.quest) {
    case QuestRow::Stage: {
      const std::uint32_t page =
        info.params > 0 ? top->GetPageForFrame() : kNoPage;
      if (page == kNoPage) {
        return;
      }
      const RE::BSScript::Variable& arg = top->GetStackFrameVariable(0, page);
      if (!arg.IsInt() || arg.GetSInt() < 0 || arg.GetSInt() > 0xFFFF) {
        return;
      }
      stage = arg.GetSInt();
      break;
    }
    case QuestRow::Start:
      stage = QuestCause::kStart;
      break;
    case QuestRow::Stop:
      stage = QuestCause::kStop;
      break;
    case QuestRow::None:
      return;
  }
  const auto* questForm = RE::TESForm::LookupByID<RE::TESQuest>(quest);
  const bool running = questForm && questForm->IsEnabled();
  const bool startsEnabled = questForm && questForm->StartsEnabled();
  if (questForm && !QuestCause::WordMade(stage, running, startsEnabled)) {
    return;
  }
  bool runWorld = false;
  bool carriedWorld = false;
  bool carried = false;
  std::string root;
  std::uint32_t rootSelf = 0;
  if (const auto joined = QuestCause::Of(stack->stackID)) {
    runWorld = carriedWorld = joined->world;
    carried = true;
    root = joined->root;
    rootSelf = joined->rootSelf;
  } else {
    const RE::BSScript::StackFrame* frame = RootFrameOf(stack);
    std::string script;
    std::string function;
    NameCaller(frame, script, function);
    if (!script.empty() || !function.empty()) {
      root = script + "." + function;
    }
    const std::uint32_t subject = SubjectOfFrame(frame);
    rootSelf = CauseSelfOf(frame, subject);
    switch (QuestCause::Classify(script, function, SelfKindOf(subject))) {
      case QuestCause::Root::kWorld:
        runWorld = carriedWorld = true;
        break;
      case QuestCause::Root::kTimer:
        carriedWorld = true;
        break;
      case QuestCause::Root::kStageFragment: {
        const auto joinedNow = QuestCause::Join(stack->stackID, subject, root);
        runWorld = carriedWorld = joinedNow && joinedNow->world;
        carried = joinedNow.has_value();
        break;
      }
      case QuestCause::Root::kSeat:
      case QuestCause::Root::kUnknown:
        break;
    }
  }
  const bool world = stage < 0 ? runWorld : carriedWorld;
  QuestCause::Mark(quest, stage, { world, root, rootSelf });
  if (info.quest == QuestRow::Stage && questForm &&
      QuestCause::WordMade(QuestCause::kStart, running, startsEnabled)) {
    QuestCause::Mark(quest, QuestCause::kStart, { runWorld, root, rootSelf });
  }
  QuestCause::Count(world, carried);
  logger::trace("[verb:quest-stage] {}.{} on {:x} ({}): cause {} (root {}, "
                "self {:x}), stack {}",
                g_natives[row].cls, g_natives[row].fn, quest, StageText(stage),
                world ? "world" : "seat", root.empty() ? "none" : root,
                rootSelf, stack->stackID);
}

// the effect rule: a helper's base kind, an activator, a static or
// a light (CommonLibSSE-NG include/RE/F/FormTypes.h:164, :174 and :171), as
// the lines name it; null for every other form type
const char* HelperKindOf(RE::FormType type)
{
  switch (type) {
    case RE::FormType::Activator:
      return "ACTI";
    case RE::FormType::Static:
      return "STAT";
    case RE::FormType::Light:
      return "LIGH";
    default:
      return nullptr;
  }
}

// a row's first argument's form (PlaceAtMe's akFormToPlace, AddItem's
// akItemToAdd), read through the engine's accessor with the frame's page
// (found here when the subject's read did not need it, and kept in `page`
// for the caller's next read), the handle a plain form's (the encoding
// above); null for a None, an argument that is no plain form, or
// a frame whose page cannot be found
const RE::TESForm* Arg0Form(const RowInfo& info,
                            const RE::BSScript::StackFrame* top,
                            std::uint32_t& page)
{
  if (info.params == 0) {
    return nullptr;
  }
  if (page == kNoPage) {
    page = top->GetPageForFrame();
  }
  if (page == kNoPage) {
    return nullptr;
  }
  const RE::BSScript::Object* object =
    ObjectOf(top->GetStackFrameVariable(0, page));
  if (!object) {
    return nullptr;
  }
  const RE::VMHandle handle = object->GetHandle();
  const std::uint32_t id = FormIdOfHandle(handle);
  return IsPlainFormHandle(handle) && id != 0 ? RE::TESForm::LookupByID(id)
                                              : nullptr;
}

// a PlaceAtMe's placed base (Arg0Form's) when it is a helper's kind; nothing
// for a None, a form of any other kind, or a frame whose page cannot be found
struct HelperBase
{
  std::uint32_t id = 0;
  const char* kind = nullptr;
};

std::optional<HelperBase> HelperBaseOfArg0(const RowInfo& info,
                                           const RE::BSScript::StackFrame* top,
                                           std::uint32_t page)
{
  const RE::TESForm* form = Arg0Form(info, top, page);
  const char* kind = form ? HelperKindOf(form->GetFormType()) : nullptr;
  if (!kind) {
    return std::nullopt;
  }
  return HelperBase{ form->formID, kind };
}

// the effect rule's creation test (inside the player's
// effect), cheapest first: the placed base a helper's kind, then the stack's
// root frame's self an active effect this seat runs for its own player, its
// caster or its target (Frida::PlayersEffect, the Papyrus gate's own test,
// FridaHooks.cpp OnSendEventEnter; RootFrameOf's walk). Asked only for a
// PlaceAtMe the owner test refused. The code assumes an effect
// event's stack roots at the ActiveMagicEffect script's handler with the
// effect's object as self, whose handle HandleIsType(142) answers true
struct EffectPlacement
{
  HelperBase base;
  Frida::PlayersEffectRole role = Frida::PlayersEffectRole::kNone;
  const RE::BSScript::StackFrame* root = nullptr;
};

// the effect rule's one test, the helper's and the look's: the stack's root
// frame (RootFrameOf, left in `root`) and its self's role as an active
// effect this seat runs for its own player (Frida::PlayersEffect), kNone for
// a root that is no such effect's
Frida::PlayersEffectRole RootEffectRole(
  const RE::BSScript::Stack* stack, RE::BSScript::IObjectHandlePolicy* policy,
  const RE::BSScript::StackFrame*& root)
{
  root = RootFrameOf(stack);
  const RE::BSScript::Object* object = root ? ObjectOf(root->self) : nullptr;
  if (!object || !policy) {
    return Frida::PlayersEffectRole::kNone;
  }
  return Frida::PlayersEffect(policy, object->GetHandle());
}

// the ash fix (recommendation B): true when RootEffectRole's `root` has as its
// self an
// ActiveMagicEffect script whose effect has ended: the object's handle
// (Object::GetHandle, Address Library 104247 at CommonLibSSE-NG
// src/RE/O/Object.cpp:20, declared at include/RE/O/Object.h:19) equal to the
// VM's own policy's EmptyHandle (include/RE/I/IObjectHandlePolicy.h:22, the
// policy OnCall reads from the VM), and its class chain naming
// ActiveMagicEffect (Object::GetTypeInfo, Object.h:21; ObjectTypeInfo::GetName
// and GetParent, include/RE/O/ObjectTypeInfo.h:126-128, a BSFixedString's
// c_str never null, include/RE/B/BSFixedString.h:116-123; AdmittedByChain's
// walk in FridaHooks.cpp, 16 classes at most, compared without case).
// The code assumes the engine ends an
// effect on its own clock (its duration, a dispel, its conditions failing),
// and SkyrimVM's TESActiveEffectApplyRemoveEvent sink then queues
// OnEffectFinish and has the VM's HandleCObjectDeletion set the handle of each
// script object bound to the effect that something still holds to EmptyHandle,
// so a stack in Utility.Wait (TurnToAsh's) runs on after its effect with its
// object and variables intact and an empty handle, which
// Frida::PlayersEffect's HandleIsType(142) answers false
bool RootEffectEnded(const RE::BSScript::StackFrame* root,
                     RE::BSScript::IObjectHandlePolicy* policy)
{
  const RE::BSScript::Object* object = root ? ObjectOf(root->self) : nullptr;
  if (!object || !policy || object->GetHandle() != policy->EmptyHandle()) {
    return false;
  }
  const RE::BSScript::ObjectTypeInfo* type = object->GetTypeInfo();
  for (int depth = 0; type && depth < 16; ++depth, type = type->GetParent()) {
    if (_stricmp(type->GetName(), "ActiveMagicEffect") == 0) {
      return true;
    }
  }
  return false;
}

std::optional<EffectPlacement> EffectPlacementOf(
  const RowInfo& info, const RE::BSScript::Stack* stack,
  const RE::BSScript::StackFrame* top, std::uint32_t page,
  RE::BSScript::IObjectHandlePolicy* policy)
{
  const std::optional<HelperBase> base = HelperBaseOfArg0(info, top, page);
  if (!base || !policy) {
    return std::nullopt;
  }
  const RE::BSScript::StackFrame* root = nullptr;
  const Frida::PlayersEffectRole role = RootEffectRole(stack, policy, root);
  if (role == Frida::PlayersEffectRole::kNone) {
    return std::nullopt;
  }
  return EffectPlacement{ *base, role, root };
}

// a Scene.Start or ForceStart, told to the client on the next tick as
// sceneStart: the scene's form id by its self's handle (a plain form's, the
// encoding above), whether it was forced, and an acting player (a server id,
// 0 for none). With 0 the start is this seat's own, and the client's
// SceneClaimService marks the scene so and claims its actors; with
// another player's id it would be a relayed fragment's, the stage's cause
// seat's, which the client notes as that seat's. OnCall tells every
// start that runs here as this seat's own and never tells one it skips
// (a relayed root's), so on this tree the client's other branch is not
// reached from here. Asked only for those two natives. The code assumes
// a quest fragment's Scene.Start reaches this dispatch with the native's
// own frame on top (step (c)'s test) and the scene as its self; the first
// three told and every hundredth are logged, so one lab run reads it
void NoteSceneStart(const RE::BSScript::IFunction* fn,
                    const RE::BSScript::Stack* stack,
                    std::uint32_t actingPlayer)
{
  const RE::BSScript::StackFrame* top = stack ? stack->top : nullptr;
  if (!top || top->owningFunction.get() != fn) {
    return;
  }
  const RE::BSScript::Object* object = ObjectOf(top->self);
  if (!object) {
    return;
  }
  const RE::VMHandle handle = object->GetHandle();
  if (!IsPlainFormHandle(handle)) {
    return;
  }
  const std::uint32_t sceneId = FormIdOfHandle(handle);
  const bool forced = _stricmp(fn->GetName().c_str(), "ForceStart") == 0;
  const auto n = g_sceneStartsTold.fetch_add(1, std::memory_order_relaxed) + 1;
  if (n <= 3 || n % 100 == 0) {
    if (actingPlayer == 0) {
      logger::info("[verb:npc-talk] Scene.{} on {:x}, stack {}: this seat's "
                   "own start, told as sceneStart ({} so far)",
                   forced ? "ForceStart" : "Start", sceneId, stack->stackID,
                   n);
    } else {
      logger::info("[verb:npc-talk] Scene.{} on {:x}, stack {}: inside "
                   "acting player {:x}'s scope, that seat's start, told as "
                   "sceneStart ({} so far)",
                   forced ? "ForceStart" : "Start", sceneId, stack->stackID,
                   actingPlayer, n);
    }
  }
  SkyrimPlatform::GetSingleton()->AddTickTask(
    [sceneId, forced, actingPlayer](Napi::Env env) {
      auto obj = Napi::Object::New(env);
      AddObjProperty(&obj, "sceneId", sceneId);
      AddObjProperty(&obj, "forced", forced);
      AddObjProperty(&obj, "acting", actingPlayer);
      EventsApi::SendEvent("sceneStart", { obj });
    });
}

// the Undead FX build: an actor's look row's call queued as kind "action"
// (OnCall's owned branch and the effect rule's), its self the subject, or
// for an Arg0Method row the method's own, the effect form (EveryoneSelfId's
// read, as a firing's look takes Sound.Play's Sound in OnFamilyCall), which
// the server relays it on and the receiver runs it on; false, counted, when
// the row cannot cross (an array parameter) or that self names no form, and
// when the frame's arguments cannot be read (CallFromFrame's count)
bool QueueLook(std::size_t row, const RowInfo& info,
               const RE::BSScript::Stack* stack,
               const RE::BSScript::StackFrame* top, std::uint32_t page,
               std::uint32_t subject)
{
  if (!info.relayable) {
    Count(row, kCountUnrelayable);
    return false;
  }
  const std::uint32_t self =
    g_natives[row].subject == NativeSubject::Arg0Method
    ? EveryoneSelfId(top->self)
    : subject;
  if (self == 0) {
    Count(row, kCountUnresolved);
    return false;
  }
  return QueueFromFrame(row, info, stack, top, page, self);
}

// ADR-073 step 4's S5: a staged call counted before its verdict, its
// kind's first named once
void CountStagedPlain(std::size_t row, StagedPlain kind)
{
  g_stagedPlain[kind].fetch_add(1, std::memory_order_relaxed);
  if (FirstTime(g_stagedPlainSaid[kind])) {
    logger::info("[verb:scripts] staged {}.{}: the first call counted as "
                 "'{}', the kind counted from here (ADR-073 step 4's S5)",
                 g_natives[row].cls, g_natives[row].fn,
                 kStagedPlainName[kind]);
  }
}

// a staged call's verdict counted by its root kind, the pair's first call
// named once with its subject and its caller (read only then)
void CountStaged(std::size_t row, StagedVerdict verdict, StagedRoot root,
                 std::uint32_t subject, const RE::BSScript::StackFrame* top)
{
  g_staged[verdict][root].fetch_add(1, std::memory_order_relaxed);
  if (!FirstTime(g_stagedSaid[verdict][root])) {
    return;
  }
  std::string caller;
  std::string handler;
  NameCaller(top ? top->previousFrame : nullptr, caller, handler);
  logger::info("[verb:scripts] staged {}.{} on {:x} from {}.{}: {} ({}), "
               "the first of its kind, counted from here as 'staged {} ({})' "
               "and run as before (ADR-073 step 4's S5)",
               g_natives[row].cls, g_natives[row].fn, subject, caller, handler,
               kStagedVerdictName[verdict], kStagedRootName[root],
               kStagedVerdictName[verdict], kStagedRootName[root]);
}

// a staged call's root kind by its acting scope alone: a relay's, a trigger
// entry's, or outside a scope, the root frame never read
StagedRoot ScopeRootOf(const std::optional<ActingScope::Scope>& scope)
{
  if (!scope) {
    return kRootOutside;
  }
  return scope->root == ActingScope::RootKind::kRelayed ? kRootRelayed
                                                        : kRootTrigger;
}

// the self kind (SelfKindOf's) of a frame's self, read through the VM's
// own handle policy (IObjectHandlePolicy::GetObjectForHandle with each form
// type in turn, CommonLibSSE-NG include/RE/I/IObjectHandlePolicy.h:34, as
// RefOfObject resolves a reference), never the form table: OnStaged's read
// on a Papyrus thread (TESForm::LookupByID copies the form map's lock
// instead of taking it at the pin, include/RE/T/TESForm.h:209-218; ADR-073
// step 4). The code assumes the engine's policy reads
// its handle under the VM's own guard (unread in Ghidra; the VM resolves
// every script's self through it on these threads)
QuestCause::Self SelfKindOfObject(RE::BSScript::IObjectHandlePolicy* policy,
                                  const RE::BSScript::Object* object)
{
  if (!policy || !object) {
    return QuestCause::Self::kNone;
  }
  const RE::VMHandle handle = object->GetHandle();
  constexpr std::pair<RE::FormType, QuestCause::Self> kKinds[] = {
    { RE::FormType::Quest, QuestCause::Self::kQuest },
    { RE::FormType::Info, QuestCause::Self::kInfo },
    { RE::FormType::Scene, QuestCause::Self::kScene },
    { RE::FormType::Package, QuestCause::Self::kPackage },
    { RE::FormType::Perk, QuestCause::Self::kPerk },
  };
  for (const auto& [type, self] : kKinds) {
    if (policy->GetObjectForHandle(type, handle)) {
      return self;
    }
  }
  return QuestCause::Self::kNone;
}

// whether a skipped call's stack can be one only this seat runs, so its
// state call on another seat's subject goes to that owner instead of
// nowhere: a relay applied here for another player (the acting scope),
// another player's relayed trigger entry, a world root (a dialogue, scene,
// package or perk fragment, an interaction's event; QuestCause::Classify)
// and a quest stage's fragment. Each names its cause (CauseOf), and the
// server delivers a cause's call once: never when the stage reached the
// owner too, whose own run makes the call. A seat-own root (a lifecycle or
// cell-load handler on this seat's copy) stays skipped
constexpr bool ForwardsFrom(StagedRoot root)
{
  return root == kRootRelayed || root == kRootTrigger || root == kRootWorld ||
    root == kRootStage;
}

// a staged call's root kind: the acting scope's root first (ScopeRootOf),
// else the root frame's class (QuestCause::Classify, MarkQuestCause's one
// rule, over the frame's script and function names, read without a copy,
// and its self's form type through the handle policy, SelfKindOfObject)
StagedRoot StagedRootOf(const RE::BSScript::Stack* stack,
                        const std::optional<ActingScope::Scope>& scope,
                        RE::BSScript::IObjectHandlePolicy* policy)
{
  if (scope) {
    return ScopeRootOf(scope);
  }
  const RE::BSScript::StackFrame* root = RootFrameOf(stack);
  if (!root) {
    return kRootNone;
  }
  const RE::BSScript::ObjectTypeInfo* type = root->owningObjectType.get();
  const RE::BSScript::IFunction* function = root->owningFunction.get();
  const char* script = type ? type->GetName() : nullptr;
  const char* name = function ? function->GetName().c_str() : nullptr;
  switch (
    QuestCause::Classify(script ? script : "", name ? name : "",
                         SelfKindOfObject(policy, ObjectOf(root->self)))) {
    case QuestCause::Root::kWorld:
      return kRootWorld;
    case QuestCause::Root::kTimer:
      return kRootTimer;
    case QuestCause::Root::kSeat:
      return kRootSeat;
    case QuestCause::Root::kStageFragment:
      return kRootStage;
    case QuestCause::Root::kUnknown:
      break;
  }
  return kRootNone;
}

// whether a stack's root frame is a quest stage's fragment
// (QuestCause::Classify's kStageFragment, ActRoute.h's stageFragment), read
// as StagedRootOf reads a root frame: its script's and function's names
// without a copy and its self's form type through the handle policy
// (SelfKindOfObject), never the form table. Inside a press's acting scope
// it is a stage the press set, its fragment's stack joined to the scope
// (the quest stage sink's chained arm, FridaHooks.cpp)
bool RootIsStageFragment(const RE::BSScript::Stack* stack)
{
  const RE::BSScript::StackFrame* root = stack ? RootFrameOf(stack) : nullptr;
  if (!root) {
    return false;
  }
  const RE::BSScript::ObjectTypeInfo* type = root->owningObjectType.get();
  const RE::BSScript::IFunction* function = root->owningFunction.get();
  const char* script = type ? type->GetName() : nullptr;
  const char* name = function ? function->GetName().c_str() : nullptr;
  auto* vm = VM::GetSingleton();
  return QuestCause::Classify(
           script ? script : "", name ? name : "",
           SelfKindOfObject(vm ? vm->GetObjectHandlePolicy() : nullptr,
                            ObjectOf(root->self))) ==
    QuestCause::Root::kStageFragment;
}

// whether a call this game runs in `scope` acts for its acting player
// (ActRoute::ActsForOther): another player's scope, but for a quest stage's
// fragment a press or an entry set, a shared step whose acts on the player
// are this game's own player's. The root frame is read only inside another
// player's press
bool ActsForOther(const ActingScope::Scope& scope,
                  const RE::BSScript::Stack* stack)
{
  const bool other = ActingScope::Swaps(scope);
  const bool press = scope.root == ActingScope::RootKind::kTrigger;
  return ActRoute::ActsForOther(other, press,
                                other && press && RootIsStageFragment(stack));
}

// what started a forwarded call, by its stack's root frame: a quest stage's
// fragment (kind 1, its quest and the fragment's number, one per stage), a
// world root by its self's kind (2 a topic info's fragment, 3 a scene's, 4 a
// package's, 5 a perk's fragment or an interaction's event), else inside an
// acting scope another player's relayed entry or press (6, the root's self
// and the scope's arm). None when the root names no load-order form. Read
// through the handle policy and the frame's names alone, as StagedRootOf
std::optional<QueuedCall::Cause> CauseOf(
  const RE::BSScript::Stack* stack,
  const std::optional<ActingScope::Scope>& scope,
  RE::BSScript::IObjectHandlePolicy* policy)
{
  const RE::BSScript::StackFrame* root = stack ? RootFrameOf(stack) : nullptr;
  if (!root) {
    return std::nullopt;
  }
  const std::uint32_t form = SubjectOfFrame(root);
  if (form == 0 || form >= 0xff000000) {
    return std::nullopt;
  }
  const RE::BSScript::ObjectTypeInfo* type = root->owningObjectType.get();
  const RE::BSScript::IFunction* function = root->owningFunction.get();
  const std::string_view script = type ? type->GetName() : "";
  const std::string_view name =
    function ? std::string_view(function->GetName().c_str()) : "";
  const QuestCause::Self self = SelfKindOfObject(policy, ObjectOf(root->self));
  QueuedCall::Cause cause;
  cause.form = form;
  switch (QuestCause::Classify(script, name, self)) {
    case QuestCause::Root::kStageFragment: {
      cause.kind = 1;
      constexpr std::string_view kFragment = "Fragment_";
      if (name.size() > kFragment.size()) {
        std::uint32_t n = 0;
        for (const char c : name.substr(kFragment.size())) {
          if (c < '0' || c > '9') {
            break;
          }
          n = n * 10 + static_cast<std::uint32_t>(c - '0');
        }
        cause.n = n;
      }
      return cause;
    }
    case QuestCause::Root::kWorld:
      cause.kind = self == QuestCause::Self::kInfo ? 2
        : self == QuestCause::Self::kScene         ? 3
        : self == QuestCause::Self::kPackage       ? 4
                                                   : 5;
      return cause;
    default:
      break;
  }
  if (scope) {
    cause.kind = 6;
    cause.n = static_cast<std::uint32_t>(scope->seq);
    return cause;
  }
  return std::nullopt;
}

Marks OnCreatedCall(std::size_t row, const RowInfo& info,
                    const RE::BSScript::Stack* stack,
                    const RE::BSScript::StackFrame* top, std::uint32_t page,
                    const RE::TESObjectREFR& subject, Marks marks);

// ADR-073 step 4's S5: a staged row's call (every derived row of the
// generated table, its batch unstaged at S8), counted once by what its row
// would do and run as before it had a row: it never touches the Local
// branch's swap, the everyone rows' hooks, OnFamilyCall's look queue, the
// helper rule, the owner branch, QueueTouch or QueueFromFrame, and raises no
// mark (the body runs with the platform's level as it stands). Cheapest
// first: a Local row is counted before anything else (but a row whose look
// column is the place, whose call a scene's own fragment makes crosses with
// its place after the frame's check: OnPlace), the
// platform's latent calls of one among them (a read is a read whoever makes
// it); then the platform's own, then the frame, then the verdict by
// the row's kind, its subject's owner (OwnedHere, read only) and the stack's
// root kind. It never reads the form table (TESForm::LookupByID, which at
// the pin copies the form map's lock instead of taking it: ADR-073
// step 4), but for a call on a reference this seat's script
// created, handed to the spell channel and read there as a live row's
// call is: an everyone row and a static on no object are
// counted by their scope alone (ScopeRootOf), and an owned subject's
// reference and its root frame's self are read through the VM's handle
// policy (RefOfObject without its cross-check, SelfKindOfObject)
// the acting look: Actor.HasLOS whose self is the acting player's figure
// inside that player's scope (a word wall's look test the host runs for a
// guest who entered its trigger). The engine's test refuses a subject that
// is not its own player when the target is no actor, so the look is the
// player's own game's: the body is skipped and the call answers that game's
// last look at the target (ActingScope::Looks), false while none stands, and
// when the pair is due an ask the call is queued as a question (kind
// "question", self 0x14, the target, acting the player) for the server to
// ask that game. True when the call is answered so; false leaves it
// to the staged count as before (a self that is no figure, a frame not the
// native's own, a target that names no load-order reference)
bool OnActingLook(std::size_t row, const RowInfo& info,
                  const RE::BSScript::IFunction* fn,
                  const RE::BSScript::Stack* stack,
                  const ActingScope::Scope& scope, Marks& marks)
{
  if (!stack || scope.player.figure == 0 || scope.player.serverId == 0 ||
      info.params == 0) {
    return false;
  }
  const RE::BSScript::StackFrame* top = stack->top;
  if (!top || top->owningFunction.get() != fn) {
    return false;
  }
  const RE::BSScript::Object* self = ObjectOf(top->self);
  const RE::VMHandle handle = self ? self->GetHandle() : 0;
  if (!self || !IsPlainFormHandle(handle) ||
      FormIdOfHandle(handle) != scope.player.figure) {
    return false;
  }
  const std::uint32_t page = top->GetPageForFrame();
  if (page == kNoPage) {
    return false;
  }
  auto* vm = VM::GetSingleton();
  auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
  const RE::TESObjectREFR* target =
    RefOfObject(policy, ObjectOf(top->GetStackFrameVariable(0, page)), false);
  if (!target || target->formID == 0 || target->formID >= 0xff000000) {
    return false;
  }
  bool ask = false;
  const std::uint32_t player = scope.player.serverId;
  const std::uint32_t looked = target->formID;
  marks.skip = true;
  marks.result = info.result;
  marks.swapLook = true;
  marks.lookAnswer = ActingScope::Looks::Answer(player, looked, ask);
  CountStagedPlain(row, kStagedActingLook);
  if (ask) {
    logger::info("[verb:look] Actor.HasLOS on acting player {:x}'s figure "
                 "{:x} at {:x}: answered {} from its own game's look, which "
                 "is asked of it again",
                 player, scope.player.figure, looked,
                 marks.lookAnswer ? "yes" : "no");
    QueuedCall call;
    call.row = row;
    call.self = 0x14;
    call.argCount = 1;
    call.args[0].kind = CallArg::Kind::Form;
    call.args[0].formId = looked;
    call.latent = info.latent;
    call.stackId = stack->stackID;
    call.question = true;
    call.acting = player;
    NameCaller(top->previousFrame, call.caller, call.handler);
    QueueCall(std::move(call));
  }
  return true;
}

// whether `id` is a faction the player's base lists (TESActorBaseData's
// factions, CommonLibSSE-NG include/RE/T/TESActorBaseData.h:130): every
// player is in it, so on any game its member among the players is that
// game's own player
bool IsPlayersFaction(std::uint32_t id)
{
  auto* player = RE::PlayerCharacter::GetSingleton();
  const RE::TESNPC* base = player ? player->GetActorBase() : nullptr;
  if (!base || id == 0) {
    return false;
  }
  for (const auto& rank : base->factions) {
    if (rank.faction && rank.faction->formID == id) {
      return true;
    }
  }
  return false;
}

// an act on the acting player (ActRoute.h), never run here: the body is
// skipped, the declared return's empty result left in its place (a latent
// one completes at once). From a press or an entry this game runs for its
// presser (kForward) the call is forwarded with its acting player and cause,
// its self `self`, for the server to run on that player's own game
// (wire-rules natives' Audience::Acting); from a relayed stage or word
// (kSkip) it is that game's own already and goes nowhere, as does a call
// whose frame cannot be read. Counted on its row's census, a staged row's or
// a live one's, and a forward says a line for its row's first subjects
Marks OnAct(std::size_t row, const RowInfo& info,
            const RE::BSScript::Stack* stack,
            const RE::BSScript::StackFrame* top,
            const std::optional<ActingScope::Scope>& scope,
            ActRoute::Route route, std::uint32_t self, std::uint32_t subject,
            Marks marks)
{
  const NativeRow& native = g_natives[row];
  marks.skip = true;
  marks.result = info.result;
  const auto countSkipped = [&] {
    if (info.staged) {
      CountStagedPlain(row, kStagedActSkipped);
    } else {
      Count(row, kCountSkipped);
    }
  };
  if (route != ActRoute::Route::kForward) {
    countSkipped();
    return marks;
  }
  std::optional<QueuedCall> call =
    CallFromFrame(row, info, stack, top, kNoPage, self);
  if (!call) {
    countSkipped();
    return marks;
  }
  auto* vm = VM::GetSingleton();
  call->forward = true;
  call->cause =
    CauseOf(stack, scope, vm ? vm->GetObjectHandlePolicy() : nullptr);
  call->acting = scope->player.serverId;
  QueueCall(std::move(*call));
  if (info.staged) {
    CountStagedPlain(row, kStagedActForwarded);
  } else {
    Count(row, kCountForwarded);
  }
  if (SelfLineDue(g_skipLines[row], subject)) {
    logger::info("[verb:scripts] {}.{} on {:x}: an act on acting player "
                 "{:x}, skipped here and forwarded to that player's own "
                 "game",
                 native.cls, native.fn, subject, scope->player.serverId);
  }
  return marks;
}

// This game's combat groups as a figure's question reads them: each group's
// member count and whether it holds the figure as a target
// (CombatManager::combatGroups and ::lock, CommonLibSSE-NG
// include/RE/C/CombatManager.h:33-34; CombatGroup::targets, ::members and
// ::lock, include/RE/C/CombatGroup.h:75-76 and :108; CombatTarget's
// targetHandle, CombatGroup.h:26). The manager is read under its read lock
// and each group under its own, the order the engine's own count takes
// them in. The array holds size() groups among its used slots, an emptied
// slot null, so the walk ends at the last group and reads no slot past it
std::vector<FigureCombat::Group> CombatGroupsFor(RE::Actor& figure)
{
  std::vector<FigureCombat::Group> out;
  RE::CombatManager* manager = RE::CombatManager::GetSingleton();
  if (!manager) {
    return out;
  }
  const std::uint32_t handle = figure.GetHandle().native_handle();
  RE::BSReadLockGuard all{ manager->lock };
  const auto& groups = manager->combatGroups;
  std::uint32_t seen = 0;
  for (auto it = groups.begin(); it != groups.end() && seen < groups.size();
       ++it) {
    RE::CombatGroup* group = *it;
    if (!group) {
      continue;
    }
    ++seen;
    RE::BSReadLockGuard one{ group->lock };
    FigureCombat::Group read;
    read.members = group->members.size();
    for (const RE::CombatTarget& target : group->targets) {
      if (target.targetHandle.native_handle() == handle) {
        read.targetsFigure = true;
        break;
      }
    }
    out.push_back(read);
  }
  return out;
}

// The figure-combat hook: Actor.IsInCombat whose self is another player's
// figure. The engine's own test reads the actor's combat controller
// (Actor::IsInCombat, include/RE/A/Actor.h:425), which a figure never has.
// When FigureCombat::Answers says so the body is skipped and the call
// answered by the engine's rule for a player, asked of the figure here:
// FigureCombat::Holding over this game's combat groups. A frame that is
// not the native's own and any other self run the engine's own test
bool OnFigureCombat(std::size_t row, const RowInfo& info,
                    const RE::BSScript::IFunction* fn,
                    const RE::BSScript::Stack* stack, Marks& marks)
{
  if (!stack) {
    return false;
  }
  const RE::BSScript::StackFrame* top = stack->top;
  if (!top || top->owningFunction.get() != fn) {
    return false;
  }
  auto* vm = VM::GetSingleton();
  auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
  RE::TESObjectREFR* self = RefOfObject(policy, ObjectOf(top->self), false);
  RE::Actor* figure = self ? self->As<RE::Actor>() : nullptr;
  if (!figure || !FigureCombat::Answers(IsPlayerFigure(*figure))) {
    return false;
  }
  const std::uint32_t holding =
    FigureCombat::Holding(CombatGroupsFor(*figure));
  marks.skip = true;
  marks.result = info.result;
  marks.swapLook = true;
  marks.lookAnswer = holding > 0;
  CountStagedPlain(row, kStagedFigureCombat);
  if (SelfLineDue(g_skipLines[row], figure->formID)) {
    logger::info("[verb:scripts] Actor.IsInCombat on another player's "
                 "figure {:x}: answered {} ({} of this game's combat "
                 "group(s) with members hold it as a target)",
                 figure->formID, holding > 0 ? "yes" : "no", holding);
  }
  return true;
}

// The acting-global hook: a script's read of a global (ActRoute.h,
// ReadsActingPlayers). Inside another player's acting scope a read of a
// player's own global (setPlayerGlobals' set) is answered with that player's
// value, held for its figure here (ActingScope::FigureGlobals,
// setFigureGlobals): the body is skipped and the call returns the value. A
// read outside such a scope, of any other global, by a frame that is not the
// native's own, or for a figure whose values have not reached this game yet
// runs here as written and answers this game's own
bool OnActingGlobal(std::size_t row, const RowInfo& info,
                    const RE::BSScript::IFunction* fn,
                    const RE::BSScript::Stack* stack,
                    const ActingScope::Scope& scope, Marks& marks)
{
  if (!stack) {
    return false;
  }
  const RE::BSScript::StackFrame* top = stack->top;
  if (!top || top->owningFunction.get() != fn) {
    return false;
  }
  const std::uint32_t global = EveryoneSelfId(top->self);
  if (!ActRoute::ReadsActingPlayers(
        ActsForOther(scope, stack),
        global != 0 && ActingScope::PlayerGlobals::Is(global))) {
    return false;
  }
  const auto value =
    ActingScope::FigureGlobals::Get(scope.player.figure, global);
  if (!value) {
    if (SelfLineDue(g_skipLines[row], global)) {
      logger::info("[verb:player-globals] GlobalVariable.GetValue on {:x}, "
                   "a player's own global, inside acting player {:x}'s "
                   "scope: its figure {:x} holds no value of it here yet, "
                   "read as this game's own",
                   global, scope.player.serverId, scope.player.figure);
    }
    return false;
  }
  marks.skip = true;
  marks.result = info.result;
  marks.swapFloat = true;
  marks.floatAnswer = *value;
  CountStagedPlain(row, kStagedActingGlobal);
  if (SelfLineDue(g_skipLines[row], global)) {
    logger::info("[verb:player-globals] GlobalVariable.GetValue on {:x}, a "
                 "player's own global, inside acting player {:x}'s scope: "
                 "answered {} from its figure {:x}",
                 global, scope.player.serverId, *value, scope.player.figure);
  }
  return true;
}

// The acting-listen hook: a registration for an animation event (or its
// unregistration) whose sender, the call's first argument, is the acting
// player's figure, made by a script this game runs for that player. The
// call runs here as written, on the figure's graph. The event itself is
// raised by the player's own game's graph, so the call is queued as a
// forward too when ActRoute::ForwardsListen says so, with its acting player
// and cause and the registering reference as its self, for the server to
// have that game make it on its own player. A frame that is not the
// native's own, a sender that is not the figure and a registering form that
// is no game-file reference forward nothing
void OnActingListen(std::size_t row, const RowInfo& info,
                    const RE::BSScript::IFunction* fn,
                    const RE::BSScript::Stack* stack,
                    const std::optional<ActingScope::Scope>& scope)
{
  if (!stack || !scope || scope->player.figure == 0 ||
      !ActRoute::ForwardsListen(ActingScope::Swaps(*scope),
                                scope->root ==
                                  ActingScope::RootKind::kTrigger)) {
    return;
  }
  const RE::BSScript::StackFrame* top = stack->top;
  if (!top || top->owningFunction.get() != fn) {
    return;
  }
  const std::uint32_t page =
    info.params > 0 ? top->GetPageForFrame() : kNoPage;
  if (page == kNoPage) {
    return;
  }
  auto* vm = VM::GetSingleton();
  auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
  const RE::TESObjectREFR* sender =
    RefOfObject(policy, ObjectOf(top->GetStackFrameVariable(0, page)), false);
  if (!sender || sender->formID != scope->player.figure) {
    return;
  }
  const RE::TESObjectREFR* self =
    RefOfObject(policy, ObjectOf(top->self), false);
  if (!self || self->formID == 0 || self->formID >= 0xff000000) {
    return;
  }
  std::optional<QueuedCall> call =
    CallFromFrame(row, info, stack, top, page, self->formID);
  if (!call) {
    return;
  }
  call->forward = true;
  call->cause = CauseOf(stack, scope, policy);
  call->acting = scope->player.serverId;
  QueueCall(std::move(*call));
  CountStagedPlain(row, kStagedActForwarded);
  if (SelfLineDue(g_skipLines[row], self->formID)) {
    logger::info("[verb:scripts] {}.{} on {:x}: a registration on acting "
                 "player {:x}'s figure, made here and forwarded for that "
                 "player's own game to make on its own player",
                 g_natives[row].cls, g_natives[row].fn, self->formID,
                 scope->player.serverId);
  }
}

// ADR-063 (PlaceRoute.h): a scene runs on this game alone (a relayed stage's
// Scene.Start is skipped on every other game), so its own fragment's call of
// a row that renders on this game's player's screen (its look column the
// place) runs here and is queued as kind "place" with its cause, the scene,
// for the client to send with its place, the cell this game's player stands
// in, and the server to serve to every other game with that cell loaded,
// each running it on its own player. Its self names the player (0x14) for a
// static and the form for a method on one (an image space modifier, a
// message), read with no lookup (SubjectOfFrame); the cause is read through
// the handle policy (CauseOf), never the form table, and the arguments as
// an act's are (CallFromFrame). False, the call left to its staged count,
// for any other cause, inside a relayed scope, for an array parameter, or
// when the frame's arguments cannot be read
bool OnPlace(std::size_t row, const RowInfo& info,
             const RE::BSScript::Stack* stack,
             const RE::BSScript::StackFrame* top,
             const std::optional<ActingScope::Scope>& scope)
{
  if (!info.relayable) {
    return false;
  }
  auto* vm = VM::GetSingleton();
  const std::optional<QueuedCall::Cause> cause =
    CauseOf(stack, scope, vm ? vm->GetObjectHandlePolicy() : nullptr);
  const bool relayed = scope && scope->root == ActingScope::RootKind::kRelayed;
  if (!cause || !PlaceRoute::Crosses(info.placeLook, cause->kind, relayed)) {
    return false;
  }
  const NativeRow& native = g_natives[row];
  std::optional<QueuedCall> call =
    CallFromFrame(row, info, stack, top, kNoPage,
                  ActRoute::SelfOf(native.subject == NativeSubject::None,
                                   SubjectOfFrame(top), 0));
  if (!call) {
    return false;
  }
  call->place = true;
  call->cause = cause;
  QueueCall(std::move(*call));
  CountStagedPlain(row, kStagedPlace);
  if (SelfLineDue(g_placeLines[row], cause->form)) {
    logger::info("[verb:scripts] {}.{} from scene {:x}: run here and crossed "
                 "with its place, for every other game there to run on its "
                 "own player",
                 native.cls, native.fn, cause->form);
  }
  return true;
}

Marks OnStaged(std::size_t row, const RowInfo& info,
               const RE::BSScript::IFunction* fn,
               const RE::BSScript::Stack* stack,
               const std::optional<ActingScope::Scope>& scope, Marks marks)
{
  const NativeRow& native = g_natives[row];
  // the spec's New 1 by the row's scoped column, natives-gen's rule with the
  // overlay's stopgaps over it, never a copy of the rule here (ADR-073
  // step 4): inside another player's acting scope a call
  // so scoped would run on the acting player's seat alone, whatever its kind
  // (Faction.SetCrimeGold an everyone row, Actor.SetPlayerResistingArrest a
  // state row, ImageSpaceModifier.Apply a local one); where it goes from
  // here is ActRoute.h's rule
  ActRoute::Facts actFacts;
  actFacts.actingSeatAlone =
    native.columns.scoped == SKYMP_NATIVE_SCOPED_ACTING_SEAT_ALONE;
  actFacts.otherPlayerActs = scope && ActingScope::Swaps(*scope);
  actFacts.pressRoot = scope && scope->root == ActingScope::RootKind::kTrigger;
  actFacts.stageFragment = actFacts.otherPlayerActs && actFacts.pressRoot &&
    RootIsStageFragment(stack);
  const ActRoute::Route actRoute = ActRoute::Of(actFacts);
  const bool actingSeatAlone = actRoute != ActRoute::Route::kRun;
  if (info.actingLook && scope && ActingScope::Swaps(*scope) &&
      OnActingLook(row, info, fn, stack, *scope, marks)) {
    return marks;
  }
  if (info.actingListen) {
    OnActingListen(row, info, fn, stack, scope);
  }
  if (info.figureCombat && OnFigureCombat(row, info, fn, stack, marks)) {
    return marks;
  }
  if (info.globalGet && scope &&
      OnActingGlobal(row, info, fn, stack, *scope, marks)) {
    return marks;
  }
  // a Local row is counted and run here, but for one whose look column is
  // the place, which a scene's own fragment's call crosses (OnPlace, below)
  if (native.kind == NativeKind::Local && !actingSeatAlone &&
      !info.placeLook) {
    CountStagedPlain(row, kStagedLocal);
    return marks;
  }
  if (!stack) {
    CountStagedPlain(row, kStagedUnresolved);
    return marks;
  }
  const bool direct = PlatformCall::Active() ||
    (g_nativeCallRequirements.stackId != 0 &&
     stack->stackID == g_nativeCallRequirements.stackId);
  if (direct || PlatformCall::IsLiveCallback(stack->callback.get())) {
    CountStagedPlain(row, kStagedPlatform);
    return marks;
  }
  const RE::BSScript::StackFrame* top = stack->top;
  if (!top || top->owningFunction.get() != fn) {
    CountStagedPlain(row, kStagedFrame);
    return marks;
  }
  // ADR-063: a scene's own fragment's render on this game's player's screen
  // runs here and crosses with its place (OnPlace); any other call of such a
  // row runs as before, a Local row's counted here. A game that received the
  // crossing runs it as the platform's own call, counted above, so it never
  // crosses again
  if (info.placeLook && !actingSeatAlone) {
    if (OnPlace(row, info, stack, top, scope)) {
      return marks;
    }
    if (native.kind == NativeKind::Local) {
      CountStagedPlain(row, kStagedLocal);
      return marks;
    }
  }
  // The push-figure hook: where VoicePushEffectScript's
  // Caster.PushActorAway(Target, PushForce) and any other script's push runs
  // (PushRoute.h). A body a player pushes is its pusher's for the throw, as it
  // is its gripper's for a grip, a player's and an NPC's alike: the pusher's
  // own game throws its copy, its impulse claims the body for the flight
  // (PropService), and every other game follows that stream until the body's
  // rest hands it back. So a push by this game's own player runs here, a push
  // by another player's figure is skipped (on the pushed player's own game,
  // on the NPC's host, on a bystander's), an NPC's push onto another player's
  // figure is skipped, an NPC's push onto a puppet is skipped and reported
  // (below), and the rest run as before. A skipped push
  // returns the body's empty result, counted. The target and the pusher read
  // through the VM's handle policy with no form table (RefOfObject's
  // crossCheck off). The platform's own pushActorAway (CallNative.cpp,
  // Offsets::PushActorAway) never reaches this seam, so a watcher's knock in
  // place stands
  if (info.pushFigure && info.params > 0) {
    const std::uint32_t argPage = top->GetPageForFrame();
    if (argPage != kNoPage) {
      auto* vm = VM::GetSingleton();
      auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
      const RE::TESObjectREFR* target = RefOfObject(
        policy, ObjectOf(top->GetStackFrameVariable(0, argPage)), false);
      const RE::TESObjectREFR* pusher =
        RefOfObject(policy, ObjectOf(top->self), false);
      PushRoute::Facts facts;
      facts.pusherIsOwnPlayer = pusher && pusher->formID == 0x14;
      facts.pusherIsPlayerFigure = pusher && IsPlayerFigure(*pusher);
      facts.targetIsOwnPlayer = target && target->formID == 0x14;
      facts.targetIsPlayerFigure = target && IsPlayerFigure(*target);
      facts.targetIsPuppet = target && Puppets::Is(target->formID);
      const PushRoute::Route route = PushRoute::Of(facts);
      if (target && route == PushRoute::Route::kSkip) {
        marks.skip = true;
        marks.result = info.result;
        CountStagedPlain(row, kStagedFigurePush);
        logger::info("[verb:push] PushActorAway onto {:x} by {:x}, skipped on "
                     "this seat: the pusher's own game throws it, and this "
                     "copy follows its stream",
                     target->formID, pusher ? pusher->formID : 0);
        return marks;
      }
      if (target && route == PushRoute::Route::kRun &&
          (facts.targetIsPlayerFigure || facts.targetIsPuppet)) {
        logger::info("[verb:push] PushActorAway onto {:x}, {}, runs on this "
                     "seat: its throw is this seat's, the body claimed by its "
                     "impulse",
                     target->formID,
                     facts.targetIsPlayerFigure
                       ? "another player's figure"
                       : "an actor another seat simulates");
      }
      // an NPC's push onto an actor another seat simulates (a puppet here,
      // Puppets.h) is skipped here as a figure's is, and reported: the script
      // keeps running on this seat, the throw goes to the actor's own
      // simulator (the client's PushActor, the server's OnPushActor), and
      // this copy follows its stream. The pusher is the frame's self
      // (SubjectOfFrame, no lookup), the force its second argument as the VM
      // holds it (CommonLibSSE-NG V/Variable.h:53-65). Without the platform's
      // tick the report is lost and nothing throws: a lost line, never a
      // double throw
      if (target && route == PushRoute::Route::kSkipAndReport) {
        float force = 0.f;
        const auto& forceVar = top->GetStackFrameVariable(1, argPage);
        if (forceVar.IsFloat()) {
          force = forceVar.GetFloat();
        } else if (forceVar.IsInt()) {
          force = static_cast<float>(forceVar.GetSInt());
        }
        const std::uint32_t caster = SubjectOfFrame(top);
        const std::uint32_t pushed = target->formID;
        marks.skip = true;
        marks.result = info.result;
        CountStagedPlain(row, kStagedFigurePush);
        logger::info("[verb:push] PushActorAway onto {:x} (force {}) by {:x}, "
                     "an actor another seat simulates (a puppet here), "
                     "skipped on this seat and reported: its host throws "
                     "it",
                     pushed, force, caster);
        if (auto* platform = SkyrimPlatform::GetSingleton()) {
          platform->AddTickTask([caster, pushed, force](Napi::Env env) {
            auto obj = Napi::Object::New(env);
            AddObjProperty(&obj, "caster", caster);
            AddObjProperty(&obj, "target", pushed);
            AddObjProperty(&obj, "force", force);
            EventsApi::SendEvent("pushReported", { obj });
          });
        }
        return marks;
      }
    }
  }
  // an act on the player (ActRoute.h): the acting player's seat alone (New
  // 1), so never run here. The body is skipped, the declared return's empty
  // result left in its place (a latent one completes at once, as a
  // skipped latent does), its self named by its handle's low 32 bits
  // (SubjectOfFrame, no lookup). From a press or an entry this seat runs for
  // its presser it is forwarded with its acting player and cause, for the
  // server to run on that player's own game (wire-rules natives'
  // Audience::Acting); from a relayed stage or word it is that game's own
  // already and goes nowhere
  if (actingSeatAlone) {
    const std::uint32_t frameSelf = SubjectOfFrame(top);
    return OnAct(row, info, stack, top, scope, actRoute,
                 ActRoute::SelfOf(native.subject == NativeSubject::None,
                                  frameSelf, scope->player.figure),
                 frameSelf, marks);
  }
  // nobody's: every seat runs it, its self named as above
  if (native.kind == NativeKind::Everyone) {
    CountStaged(row, kWouldRun, ScopeRootOf(scope), SubjectOfFrame(top), top);
    return marks;
  }
  // a static on no object the scoped column runs as the scope has it (a
  // latent one, one with a result, the decided weather cells): the seat's
  // own game, run here
  if (native.subject == NativeSubject::None) {
    CountStaged(row, kWouldRun, ScopeRootOf(scope), 0, top);
    return marks;
  }
  // the subject, read as OnCall's reads it: the frame's self, or the first
  // argument through the engine's accessor with the frame's page
  const RE::BSScript::Variable* subject = nullptr;
  std::uint32_t page = kNoPage;
  if (native.subject == NativeSubject::Self) {
    subject = &top->self;
  } else if (info.params > 0) {
    page = top->GetPageForFrame();
    if (page == kNoPage) {
      CountStagedPlain(row, kStagedFrame);
      return marks;
    }
    subject = &top->GetStackFrameVariable(0, page);
  }
  auto* vm = VM::GetSingleton();
  RE::BSScript::IObjectHandlePolicy* policy =
    vm ? vm->GetObjectHandlePolicy() : nullptr;
  const RE::TESObjectREFR* ref =
    subject ? RefOfObject(policy, ObjectOf(*subject), false) : nullptr;
  if (!ref) {
    CountStagedPlain(row, kStagedUnresolved);
    return marks;
  }
  // a row the scoped column puts on the acting player, called on that
  // player's figure (ActRoute.h): an act on the acting player, its self the
  // player, whose own game alone runs it
  actFacts.onActingPlayer =
    native.columns.scoped == SKYMP_NATIVE_SCOPED_ON_ACTING_PLAYER && scope &&
    scope->player.figure != 0 && ref->formID == scope->player.figure;
  if (const ActRoute::Route onPlayer = ActRoute::Of(actFacts);
      onPlayer != ActRoute::Route::kRun) {
    return OnAct(row, info, stack, top, scope, onPlayer, 0x14, ref->formID,
                 marks);
  }
  const bool isActor = ref->GetFormType() == RE::FormType::ActorCharacter;
  // ADR-073 decision 13: a
  // staged state or action row on a reference this seat's script created is
  // the spell channel's, as a live row is (OnCall's check before its owner
  // rules), reported as its creator's and run here. Raise Wall's SetAngle and
  // TranslateTo, the rise itself (TranslateToRef is Papyrus over
  // TranslateTo), are staged rows, and until this they were counted here and
  // never sent: the server relayed the wall's MoveTo, Enable, Play, Disable
  // and Delete, and the watcher's wall never rose from where MoveTo left it,
  // 288 units down. A staged creation (DropObject) stays counted: the
  // channel's creation is PlaceAtMe's alone. Its self is read as above,
  // through the handle policy; only such a call's arguments are then read as
  // a live row's are (CallFromFrame: ReadArg checks an object argument's form
  // in the form table), a cost no other staged call pays
  if (g_createdChannel && !isActor && ref->formID >= 0xff000000 &&
      (native.kind == NativeKind::State ||
       native.kind == NativeKind::Action) &&
      Created::Is(ref->formID)) {
    return OnCreatedCall(row, info, stack, top, page, *ref, marks);
  }
  const bool owned = OwnedHere(ref, isActor);
  const StagedRoot root = StagedRootOf(stack, scope, policy);
  StagedVerdict verdict = kWouldRun;
  if (native.kind == NativeKind::Action) {
    // an action on an actor is the streams'; on a world object this
    // seat owns it would cross as the action rows do
    verdict = owned && !isActor ? kWouldRelay : kWouldRun;
  } else if (!owned) {
    switch (root) {
      case kRootSeat:
        verdict = kWouldFilter;
        break;
      case kRootRelayed:
      case kRootTrigger:
      case kRootStage:
      case kRootWorld:
        verdict = kWouldForward;
        break;
      default:
        break;
    }
  }
  CountStaged(row, verdict, root, ref->formID, top);
  return marks;
}

// the census slot (G2): an untabled native's binding counted by where it was
// bound, its kind's first named once
void CountUnclaimed(const RE::BSScript::IFunction* fn)
{
  const auto it = g_unclaimed.find(fn);
  const std::uint8_t kind = it != g_unclaimed.end() ? it->second : kNoRowLate;
  g_noRow[kind].fetch_add(1, std::memory_order_relaxed);
  if (FirstTime(g_noRowSaid[kind])) {
    logger::info("[verb:scripts] {}.{}: the first call of a binding no table "
                 "row claims, counted from here as '{}' (ADR-073 decision 7)",
                 fn->GetObjectTypeName().c_str(), fn->GetName().c_str(),
                 kNoRowName[kind]);
  }
}

// the seam's judgment of one dispatch, its tests in order (the cheapest
// test first). The body runs unless the lever skips it (marks.skip)
// ADR-073 decision 13, the spell channel's first slice (wire-rules
// created, Raise Wall): a PlaceAtMe on this seat's own player
// inside an effect this seat runs for its own player (a spell's script), or
// any tabled call on a reference such a creation returned (Created), is
// this seat's script's own: it runs here, and is batched as kind "created"
// with its self and its arguments by this seat's own ids, the created ones
// marked (localArgs), which the server maps to its copies and relays as the
// same natives to every other seat. A creation waits for its result
// (marks.createdCall, NoteCreated); a Delete lets its reference go. Counted
// " (created)", the first selves a window logged. A call on such a
// reference runs under the script action's mark for its extent, as a
// helper's does, so the engine-level hooks leave it
std::uint16_t LocalArgsOf(const QueuedCall& call)
{
  std::uint16_t marks = 0;
  for (std::uint32_t i = 0; i < call.argCount && i < 16; ++i) {
    const CallArg& arg = call.args[i];
    if (arg.kind == CallArg::Kind::Form && Created::Is(arg.formId)) {
      marks = static_cast<std::uint16_t>(marks | (1u << i));
    }
  }
  return marks;
}

Marks OnCreatedCall(std::size_t row, const RowInfo& info,
                    const RE::BSScript::Stack* stack,
                    const RE::BSScript::StackFrame* top, std::uint32_t page,
                    const RE::TESObjectREFR& subject, Marks marks)
{
  const NativeRow& native = g_natives[row];
  // a method's self, or the shader of an Arg0Method row whose subject is
  // its first argument (EffectShader.Play's akObject)
  const std::uint32_t self = native.subject == NativeSubject::Arg0Method
    ? EveryoneSelfId(top->self)
    : subject.formID;
  std::optional<QueuedCall> call =
    CallFromFrame(row, info, stack, top, page, self);
  if (!call) {
    return marks;
  }
  call->created = true;
  call->localArgs = LocalArgsOf(*call);
  Count(row, kCountCreated);
  if (SelfLineDue(g_createdLines[row], subject.formID)) {
    logger::info("[verb:scripts] {}.{} on {:x}: {} this seat's script "
                 "created, run here and reported as its creator's "
                 "(ADR-073 decision 13)",
                 native.cls, native.fn, subject.formID,
                 info.placeAtMe && subject.formID == 0x14
                   ? "a placement whose result"
                   : "a reference");
  }
  if (info.placeAtMe) {
    marks.createdCall = std::move(*call);
    return marks;
  }
  QueueCall(std::move(*call));
  if (info.deletes) {
    Created::Drop(subject.formID);
  }
  marks.action = native.kind == NativeKind::Action;
  return marks;
}

// a creation's result, the reference the original placed, read from the
// stack's returnValue once it answered kCompleted (Stack.h:79; NoteHelper's
// read): kept as this seat's created reference and the creation queued with
// it as `placed`. A None result, an actor (PlaceActorAtMe is no row of this
// slice) or an id below 0xff000000 queues nothing: the engine placed nothing
// the channel carries
void NoteCreated(const RE::BSScript::Stack& stack, QueuedCall&& call)
{
  auto* vm = VM::GetSingleton();
  const RE::TESObjectREFR* ref = RefOfObject(
    vm ? vm->GetObjectHandlePolicy() : nullptr, ObjectOf(stack.returnValue));
  if (!ref || ref->formID < 0xff000000 ||
      ref->GetFormType() == RE::FormType::ActorCharacter) {
    return;
  }
  Created::Add(ref->formID, NowMs());
  call.placed = ref->formID;
  QueueCall(std::move(call));
}

Marks OnCall(const RE::BSScript::IFunction* fn, RE::BSScript::Stack* stack)
{
  Marks marks;
  // (0) rung 5's acting scope (ScopeOfCall, SwapPlayer): on a stack scoped
  // to another player's request, every self or object argument naming the
  // player's own actor is the acting player's figure from here on, before
  // any judgment below reads the frame
  const std::optional<ActingScope::Scope> scope = ScopeOfCall(fn, stack);
  bool absentSelf = false;
  // (a relayed scope with no acting player, setRelayedScope's, swaps
  // nothing: ActingScope::Swaps; a shared step's fragment, which acts on
  // this game's own player, swaps only another object's argument:
  // ActsForOther)
  const bool otherScope = scope && ActingScope::Swaps(*scope);
  const bool forOther = otherScope && ActsForOther(*scope, stack);
  const std::uint32_t swapped =
    otherScope ? SwapPlayer(fn, stack, *scope, !forOther, absentSelf) : 0;
  // a condition the native's body evaluates on the player is about the
  // acting player too (the conditions hook, PlayerContext.h)
  if (forOther) {
    marks.conditionFigure = FigureOf(scope->player);
  }
  // a self naming the player with the figure absent here: the frame left
  // alone, the body skipped, the native's declared return's empty result
  // left in its place (the lever's path, SetEmptyResult; FIX FIRST 2)
  if (absentSelf) {
    marks.skip = true;
    marks.result = fn->GetReturnType().GetUnmangledRawType();
  }
  // (a) the table's row of this native: one hash lookup, the only cost of
  // every untabled native in the game beside step (0)'s one relaxed load
  // outside a scope
  const auto it = g_rowOf.find(fn);
  // with step 5a's scene claim (ADR-073 decision 6): a Scene.Start or
  // ForceStart (the scene-start hook's rows) is the
  // stage's cause seat's, and a scene's run and its fragments are the seat's
  // that started it (ADR-073 decision 9). Inside an acting scope rooted at a
  // relay (kRelayed: a stage or a word another seat set, applied here by
  // setActingPlayer or setRelayedScope, or a stage chained inside one) this
  // seat is not the cause seat, whoever the scope's player is: the call is
  // skipped as a call on an absent figure is (the frame left alone, the
  // native's declared return's empty result, None), counted on its own
  // census row, said (LogRelayedSceneStart) and never told, since it never
  // starts here. Any other call runs and is told as this seat's own start
  // (NoteSceneStart, acting none), so SceneClaimService claims the scene's
  // actors here: one outside a scope, or under a trigger entry's root
  // (kTrigger), whose stages this seat's engine set for the presser (MS13's
  // 38386 stage 10). A scene start's row is judged by its hook alone, so it
  // goes no further. The code assumes a relayed fragment's Scene.Start runs
  // on the stack its first native joined (Fragment_7's Game.GetPlayer, before
  // the start), so the guest logs the skip for scene 5dba7 and no
  // PuppetService stop of it
  const bool sceneStart = it != g_rowOf.end() && g_rows[it->second].sceneStart;
  if (!marks.skip && sceneStart) {
    if (scope && scope->root == ActingScope::RootKind::kRelayed) {
      marks.skip = true;
      marks.result = fn->GetReturnType().GetUnmangledRawType();
      g_sceneSkipped.fetch_add(1, std::memory_order_relaxed);
      LogRelayedSceneStart(fn, stack, *scope);
      return marks;
    }
    NoteSceneStart(fn, stack, 0);
  }
  // not a tabled native, or a scene start outside a relayed scope: nothing
  // more, as before the scene starts had rows
  if (it == g_rowOf.end() || sceneStart) {
    if (swapped != 0) {
      g_actingUntabled.fetch_add(1, std::memory_order_relaxed);
    }
    if (!sceneStart) {
      CountUnclaimed(fn);
      const auto said = g_answersSaid.find(fn);
      if (said != g_answersSaid.end() &&
          said->second.load(std::memory_order_relaxed) < kAnswersSaid &&
          said->second.fetch_add(1, std::memory_order_relaxed) <
            kAnswersSaid) {
        marks.answerLine = true;
        if (stack && stack->top) {
          NameCaller(stack->top->previousFrame, marks.answerCaller,
                     marks.answerHandler);
        }
      }
    }
    return marks;
  }
  const std::size_t row = it->second;
  const NativeRow& native = g_natives[row];
  const RowInfo& info = g_rows[row];
  // a self that named the player with the figure absent here (step (0)
  // left the frame alone, its self still the player): an act on the acting
  // player is that player's own game's whether or not this game holds a
  // figure, so ActRoute's rule judges it ahead of the absent self's skip
  if (absentSelf && stack && stack->top &&
      stack->top->owningFunction.get() == fn) {
    ActRoute::Facts absent;
    absent.actingSeatAlone =
      native.columns.scoped == SKYMP_NATIVE_SCOPED_ACTING_SEAT_ALONE;
    absent.onActingPlayer =
      native.columns.scoped == SKYMP_NATIVE_SCOPED_ON_ACTING_PLAYER &&
      native.subject == NativeSubject::Self;
    absent.otherPlayerActs = true;
    absent.pressRoot = scope->root == ActingScope::RootKind::kTrigger;
    absent.stageFragment = absent.pressRoot && RootIsStageFragment(stack);
    if (const ActRoute::Route route = ActRoute::Of(absent);
        route != ActRoute::Route::kRun) {
      return OnAct(row, info, stack, stack->top, scope, route, 0x14, 0x14,
                   marks);
    }
  }
  // ADR-073 step 4's S5: a staged row is counted and runs as it did
  // untabled (a self naming the player with the figure absent here skipped
  // as before, step (0)'s)
  if (info.staged) {
    if (swapped != 0) {
      g_actingUntabled.fetch_add(1, std::memory_order_relaxed);
    }
    if (!marks.skip) {
      return OnStaged(row, info, fn, stack, scope, marks);
    }
    return marks;
  }
  if (swapped != 0) {
    Count(row, kCountActing);
  }
  if (marks.skip) {
    return marks;
  }
  if (!stack) {
    Count(row, kCountUnresolved);
    return marks;
  }
  // (b) the platform's own: a direct call (callNative's worker inside
  // OnUpdate, a non-latent SpSnippet: PlatformCall::Scope, or any call on
  // the platform's borrowed stack, main.cpp's OnUpdate) or a latent one (the
  // Stack's callback is the VmCallback the platform handed the dispatch: the
  // flip's marking, raised for the extent as before): the
  // client applying the server's word is no script's consequence
  const bool direct = PlatformCall::Active() ||
    (g_nativeCallRequirements.stackId != 0 &&
     stack->stackID == g_nativeCallRequirements.stackId);
  const bool live =
    !direct && PlatformCall::IsLiveCallback(stack->callback.get());
  if (direct || live) {
    marks.platform = live;
    if (live) {
      const auto n = ++g_callRaises;
      if (n <= 3 || n % 1000 == 0) {
        logger::info("[verb:scripts] native {}.{} dispatched by the "
                     "platform on stack {} (latent call {}): marked on the "
                     "VM's thread for its extent",
                     native.cls, native.fn, stack->stackID, n);
      }
    }
    // a call under the direct path's Scope is counted where the platform
    // makes it (ScriptNatives::CountPlatformCall: nested in the OnUpdate
    // native's own Call, it never reaches the replacement), every other one
    // of the platform's here
    if (!PlatformCall::Active()) {
      Count(row, kCountPlatform);
    }
    return marks;
  }
  // (c) the frame: at the dispatch the top frame is the native's own (the
  // platform's direct path
  // builds exactly that frame before its own Call, CallNative.cpp, and
  // MarshallAndDispatch unpacks the self and the arguments from it,
  // NativeFunction.h:81-92), so a frame another function owns is counted,
  // never read
  const RE::BSScript::StackFrame* top = stack->top;
  if (!top || top->owningFunction.get() != fn) {
    Count(row, kCountFrameMismatch);
    return marks;
  }
  // a local row never crosses (Game.GetPlayer), except that inside an acting
  // scope (rung 5) GetPlayer answers the acting player's figure: its result
  // is written over once the original returns (marks.swapReturn,
  // SwapReturn), counted " (acting)"
  if (native.kind == NativeKind::Local) {
    // "go with b for 117": inside another
    // player's acting scope an item count on that player's figure is that
    // player's, whose inventory has one owner (ADR-063) and whose figure
    // here carries none; the record the relayed press carried in
    // (ActingScope::Player::items, RelayedActivation's presserInventory)
    // answers it once the original returns (SwapCount), counted
    // " (acting)". Any other self, or a scope that carried no record, runs
    // as before
    if (forOther && info.itemCount && scope->player.items &&
        scope->player.figure != 0 && info.params > 0) {
      const RE::BSScript::Object* self = ObjectOf(top->self);
      const RE::VMHandle handle = self ? self->GetHandle() : 0;
      if (self && IsPlainFormHandle(handle) &&
          FormIdOfHandle(handle) == scope->player.figure) {
        const std::uint32_t page = top->GetPageForFrame();
        if (page == kNoPage) {
          Count(row, kCountFrameMismatch);
          return marks;
        }
        const CallArg item =
          ReadArg(top->GetStackFrameVariable(0, page), info.types[0]);
        marks.swapCount = true;
        marks.countItem = item.kind == CallArg::Kind::Form ? item.formId : 0;
        marks.scope = *scope;
        marks.line =
          ActingScope::LineDue(scope->seq, ActingScope::Line::kReturn);
        if (marks.line) {
          NameCaller(top->previousFrame, marks.caller, marks.handler);
        }
        Count(row, kCountActing);
        return marks;
      }
    }
    if (forOther && info.getPlayer) {
      marks.swapReturn = true;
      marks.scope = *scope;
      marks.line =
        ActingScope::LineDue(scope->seq, ActingScope::Line::kReturn);
      if (marks.line) {
        NameCaller(top->previousFrame, marks.caller, marks.handler);
      }
      Count(row, kCountActing);
      return marks;
    }
    Count(row, kCountLocal);
    return marks;
  }
  // an everyone row has no owner: every seat runs it, its self
  // counted; an alias row's call is batched instead (rung 4, OnAliasCall).
  // Inside an acting scope a Quest row carries the scope on to the stage or
  // the word it sets (rung 5, PropagateScope)
  if (native.kind == NativeKind::Everyone) {
    if (info.alias) {
      OnAliasCall(row, info, stack, top);
      return marks;
    }
    const std::uint32_t selfId = EveryoneSelfId(top->self);
    // ADR-073 step 4's S6: a quest's map marker row is batched on
    // every seat that runs it, its self the marker (a reference's plain
    // handle, EveryoneSelfId's id), and run here as before; a self that
    // names no form is counted " (unresolved)" and never crosses. A write
    // to a form nobody owns is batched the same way, its self the faction
    // or the actor base
    if (info.record == RecordRow::Marker ||
        info.record == RecordRow::WorldForm) {
      if (selfId == 0) {
        Count(row, kCountUnresolved);
        return marks;
      }
      if (!info.relayable) {
        Count(row, kCountUnrelayable);
        return marks;
      }
      // a faction's relation naming a faction the player's base lists,
      // inside another player's acting scope: the acting player's own
      // relation (ActRoute.h), never written here, where that faction is this
      // game's own player. From a press or an entry this game runs for that
      // player it is forwarded for that player's own game to make; from a
      // stage or a word that game set, it made the write itself. Outside a
      // scope the write is this game's own player's, run here and batched as
      // before
      if (info.record == RecordRow::WorldForm && scope &&
          ActingScope::Swaps(*scope) &&
          native.cls == std::string_view("Faction") && info.params > 0) {
        const std::uint32_t argPage = top->GetPageForFrame();
        const CallArg other = argPage == kNoPage
          ? CallArg{}
          : ReadArg(top->GetStackFrameVariable(0, argPage), info.types[0]);
        ActRoute::Facts relation;
        relation.playerRelation = IsPlayersFaction(selfId) ||
          (other.kind == CallArg::Kind::Form &&
           IsPlayersFaction(other.formId));
        relation.otherPlayerActs = true;
        relation.pressRoot = scope->root == ActingScope::RootKind::kTrigger;
        relation.stageFragment =
          relation.pressRoot && RootIsStageFragment(stack);
        if (const ActRoute::Route route = ActRoute::Of(relation);
            route != ActRoute::Route::kRun) {
          if (ActingScope::LineDue(scope->seq, ActingScope::Line::kSkip)) {
            logger::info("[verb:scripts] {}.{} on {:x}, a relation to a "
                         "players' faction, skipped inside acting player "
                         "{:x}'s scope{}, stack {}",
                         native.cls, native.fn, selfId, scope->player.serverId,
                         route == ActRoute::Route::kForward
                           ? " and forwarded to that player's own game"
                           : "",
                         stack->stackID);
          }
          return OnAct(row, info, stack, top, scope, route, selfId, selfId,
                       marks);
        }
      }
      QueueFromFrame(row, info, stack, top, kNoPage, selfId);
      return marks;
    }
    if (scope && info.quest != QuestRow::None) {
      PropagateScope(row, info, stack, top, selfId, *scope);
    }
    // every Quest row's call marked with its cause for the pair it
    // sets (MarkQuestCause), inside an acting scope or not
    if (info.quest != QuestRow::None) {
      MarkQuestCause(row, info, stack, top, selfId);
    }
    // inside another player's acting scope
    // a player's own global (setPlayerGlobals) is never written here: the
    // body is skipped, the row's empty result returned (SetValue's None).
    // Where the write goes is the act's route (ActRoute.h): from a press or
    // an entry this game runs for that player, whose own game never ran the
    // script, it is forwarded for that game to make with the value this
    // script computed; from a stage or a word that game set, that game ran
    // the call itself and its PlayerGlobals report carries the value
    if (scope && ActingScope::Swaps(*scope) && info.globalSet &&
        ActingScope::PlayerGlobals::Is(selfId)) {
      ActRoute::Facts ownGlobal;
      ownGlobal.ownGlobal = true;
      ownGlobal.otherPlayerActs = true;
      ownGlobal.pressRoot = scope->root == ActingScope::RootKind::kTrigger;
      ownGlobal.stageFragment =
        ownGlobal.pressRoot && RootIsStageFragment(stack);
      const ActRoute::Route route = ActRoute::Of(ownGlobal);
      if (ActingScope::LineDue(scope->seq, ActingScope::Line::kSkip)) {
        logger::info("[verb:quests] GlobalVariable.SetValue on {:x}, a "
                     "player's own global, skipped inside acting player "
                     "{:x}'s scope{}, stack {}",
                     selfId, scope->player.serverId,
                     route == ActRoute::Route::kForward
                       ? " and forwarded to that player's own game"
                       : "",
                     stack->stackID);
      }
      return OnAct(row, info, stack, top, scope, route, selfId, selfId, marks);
    }
    CountSelf(row, selfId);
    return marks;
  }
  // the subject: the frame's self for a method row, the first argument for
  // a static row (Debug.SendAnimationEvent's reference). The arguments are
  // read through the engine's own accessor, Stack::GetStackFrameVariable
  // (Address Library 104484, CommonLibSSE-NG src/RE/S/Stack.cpp:28-33) with
  // the frame's page as the hint, as MarshallAndDispatch reads them
  // (NativeFunction.h:91-92), never by pointer arithmetic over the frame (a
  // stack is pages, Stack.h:54-62)
  std::uint32_t page = kNoPage;
  const RE::BSScript::Variable* subject = nullptr;
  if (native.subject == NativeSubject::Self) {
    subject = &top->self;
  } else if ((native.subject == NativeSubject::Arg0 ||
              native.subject == NativeSubject::Arg0Method) &&
             info.params > 0) {
    page = top->GetPageForFrame();
    if (page == kNoPage) {
      Count(row, kCountFrameMismatch);
      return marks;
    }
    subject = &top->GetStackFrameVariable(0, page);
  }
  auto* vm = VM::GetSingleton();
  auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
  // a static native on no object kept as the player's own record
  // (Game.TeachWord, the word a wall's script teaches) on the seat's own
  // act: no subject to read, the seat's own player its self (OwnRow.h)
  const OwnRow::Path ownPath = OwnRow::PathOf(
    native.subject == NativeSubject::None, info.record == RecordRow::PlayerOwn,
    forOther, scope && scope->root == ActingScope::RootKind::kTrigger);
  if (ownPath == OwnRow::Path::kOwnPlayer) {
    std::optional<QueuedCall> call =
      CallFromFrame(row, info, stack, top, page, OwnRow::kPlayer);
    if (call) {
      Count(row, kCountOwned);
      QueueCall(std::move(*call));
    }
    return marks;
  }
  // the same call inside another player's acting scope: an act on that
  // player, never run here (OwnRow.h), its self the player
  if (ownPath == OwnRow::Path::kForward || ownPath == OwnRow::Path::kSkip) {
    const std::uint32_t frameSelf = SubjectOfFrame(top);
    return OnAct(row, info, stack, top, scope,
                 ownPath == OwnRow::Path::kForward ? ActRoute::Route::kForward
                                                   : ActRoute::Route::kSkip,
                 ActRoute::SelfOf(true, frameSelf, scope->player.figure),
                 frameSelf, marks);
  }
  RE::TESObjectREFR* ref =
    subject ? RefOfObject(policy, ObjectOf(*subject)) : nullptr;
  if (!ref) {
    Count(row, kCountUnresolved);
    return marks;
  }
  // a row the scoped column puts on the acting player, called on that
  // player's figure (ActRoute.h; ADR-063: a player's own game owns that
  // player): an act on the acting player, its self the player, never run on
  // the figure, before any owner's rule reads the figure as a reference no
  // game hosts
  if (native.columns.scoped == SKYMP_NATIVE_SCOPED_ON_ACTING_PLAYER && scope &&
      scope->player.figure != 0 && ref->formID == scope->player.figure) {
    ActRoute::Facts onPlayer;
    onPlayer.onActingPlayer = true;
    onPlayer.otherPlayerActs = ActingScope::Swaps(*scope);
    onPlayer.pressRoot = scope->root == ActingScope::RootKind::kTrigger;
    onPlayer.stageFragment = onPlayer.otherPlayerActs && onPlayer.pressRoot &&
      RootIsStageFragment(stack);
    if (const ActRoute::Route route = ActRoute::Of(onPlayer);
        route != ActRoute::Route::kRun) {
      return OnAct(row, info, stack, top, scope, route, 0x14, ref->formID,
                   marks);
    }
  }
  // the acting player's own use of a reference (ActRoute.h's
  // usesAsActingPlayer): ObjectReference.Activate with default processing
  // only whose activator is the scope's figure. The engine's use of the
  // subject by that player's body is that player's own game's (ADR-063), so
  // the route is an act's, the call's self the subject it names
  if (info.actingActivation && scope && scope->player.figure != 0 &&
      UsesAsFigure(info, top, policy, scope->player.figure)) {
    ActRoute::Facts use;
    use.usesAsActingPlayer = true;
    use.otherPlayerActs = ActingScope::Swaps(*scope);
    use.pressRoot = scope->root == ActingScope::RootKind::kTrigger;
    use.stageFragment =
      use.otherPlayerActs && use.pressRoot && RootIsStageFragment(stack);
    if (const ActRoute::Route route = ActRoute::Of(use);
        route != ActRoute::Route::kRun) {
      return OnAct(row, info, stack, top, scope, route, ref->formID,
                   ref->formID, marks);
    }
  }
  const bool isActor = ref->GetFormType() == RE::FormType::ActorCharacter;
  // ADR-073 decision 13, the spell channel (OnCreatedCall): a call on
  // a reference this seat's script created, or a spell's PlaceAtMe on this
  // seat's own player, before every other rule (an Arg0Method look row's
  // subject among them, EffectShader.Play on the wall)
  if (g_createdChannel) {
    const bool onCreated =
      !isActor && ref->formID >= 0xff000000 && Created::Is(ref->formID);
    bool spellPlacement = false;
    if (!onCreated && info.placeAtMe && ref->formID == 0x14) {
      const RE::BSScript::StackFrame* root = nullptr;
      spellPlacement =
        RootEffectRole(stack, policy, root) != Frida::PlayersEffectRole::kNone;
    }
    if (onCreated || spellPlacement) {
      return OnCreatedCall(row, info, stack, top, page, *ref, marks);
    }
  }
  // an animation row on an actor is the stream's (6.7: the boundary emits
  // nothing for actor animation rows; the table's Debug.SendAnimationEvent
  // on an actor is local): every rung 2 action row is an animation row. An
  // actor's look row (RowInfo::actorLook, the Undead FX build) is none: it
  // goes on to the owner below on a game-file actor other than this seat's own
  // player, the one subject its channel names, and stays here, counted
  // local, on anything else
  if (native.kind == NativeKind::Action && isActor && !info.actorLook) {
    Count(row, kCountLocal);
    return marks;
  }
  if (info.actorLook &&
      (!isActor || ref->formID == 0x14 || ref->formID >= 0xff000000)) {
    Count(row, kCountLocal);
    return marks;
  }
  // the trap family, before the owner (ADR-068; TrapFamily.h):
  // a world object whose every attached script is in the family, by the
  // gate's own test on the gate's own world objects (no actor, a parent
  // cell, an id below 0xff000000, where the players' figures and what they
  // place begin; FridaHooks.cpp OnSendEventEnter), is every seat's own,
  // whoever hosts its cell (OnFamilyCall). An actor never is:
  // ProcessTrapHit's self is the hit actor, judged by (d) below, so the hit
  // counts on that actor's own seat alone and a non-owner's copy is counted,
  // or skipped by the lever. Content-specific code (ADR-073 decision
  // 5): the id range and the parent cell stand for an owner here, a stopgap
  // (its option (c)), replaced by step 5's owner_of (decision 6, a toucher's
  // row for a moving trap body); deletes with OwnedHere's lines
  if (!isActor && ref->formID < 0xff000000 && ref->GetParentCell()) {
    const RE::BSScript::Object* object = ObjectOf(*subject);
    if (object && TrapFamily::IsFamily(ref, object->GetHandle())) {
      return OnFamilyCall(row, info, stack, top, page, ref->formID);
    }
  }
  // the look-only rows (a sound, a noise): a trap family trigger's
  // crosses as its look (OnFamilyCall); one on a world object this seat owns,
  // made by that object's own script (the calling script's self, CallerRefOf),
  // crosses as a look too (OwnedObject::OwnLookCrosses): queued as kind
  // "look", its self the Sound's own form id for an Arg0Method row, counted
  // " (look)", and still run here, so the games that render the object hear
  // it as they see its animations. Anything else is counted local and never
  // queued
  if (info.lookOnly) {
    if (!isActor && g_triggerLook.load(std::memory_order_relaxed)) {
      const RE::TESObjectREFR* callerRef = CallerRefOf(top->previousFrame);
      const bool callerIsSubject =
        callerRef && callerRef->formID == ref->formID;
      if (callerIsSubject &&
          OwnedObject::OwnLookCrosses(OwnedHere(ref, isActor),
                                      callerIsSubject)) {
        const std::uint32_t callSelf =
          native.subject == NativeSubject::Arg0Method
          ? EveryoneSelfId(top->self)
          : ref->formID;
        if (info.relayable && callSelf != 0 &&
            QueueFromFrame(row, info, stack, top, page, callSelf, std::nullopt,
                           true)) {
          Count(row, kCountLook);
          if (SelfLineDue(g_skipLines[row], ref->formID)) {
            logger::info("[verb:scripts] {}.{} on {:x}: its own script's "
                         "look on a world object this seat owns, queued for "
                         "the games that render it",
                         native.cls, native.fn, ref->formID);
          }
          return marks;
        }
      }
    }
    Count(row, kCountLocal);
    return marks;
  }
  // the effect rule's helper case (a helper is its
  // creator's): a non-actor at or above 0xff000000 that this seat's own
  // player's effect placed (Helpers, above) is this seat's local helper, so
  // any tabled row on it runs here, counted " (helper)", and crosses
  // nowhere: never batched, never touched, never relayed. An action row on
  // one runs under the script action's mark for its extent, as a trap family
  // reference's does (OnFamilyCall), so the engine-level animation hooks
  // leave it too and nothing reports it. A PlaceAtMe on a helper of a
  // helper's base makes another helper (WB_CrackleNew_Script's TheShooter,
  // placed at TheBox); a Delete on one lets it go. Asked only for a
  // non-actor at or above 0xff000000 (where the players' figures and what
  // they place begin), one atomic load while the table is empty.
  // Content-specific code (ADR-073 decision 5): the id range stands for
  // the creator here, a stopgap (its option (c)), replaced by step 5's
  // owner_of answering a created reference's creator;
  // deletes with OwnedHere's lines
  if (!isActor && ref->formID >= 0xff000000 && IsHelper(*ref)) {
    Count(row, kCountHelper);
    if (SelfLineDue(g_helperLines[row], ref->formID)) {
      logger::info("[verb:scripts] {}.{} on {:x}: a helper this seat's own "
                   "player's effect placed, run here and kept local (R3)",
                   native.cls, native.fn, ref->formID);
    }
    if (info.deletes) {
      Helpers::Drop(ref->formID);
    } else if (info.placeAtMe && HelperBaseOfArg0(info, top, page)) {
      marks.placeHelper = true;
    }
    marks.action = native.kind == NativeKind::Action;
    return marks;
  }
  // (d) the owner, a record row's by OwnedForRecord (rung 4). Not owned:
  // counted, and the body runs (an action row's jump, the pillar's
  // StartState0N from a guest's OnCellLoad, is wanted everywhere), unless
  // the lever skips a state row's body (a guest's lifecycle
  // handler performs the host's PlaceAtMe or Lock on its own copy, skipped
  // by nonLatent; its RemoveItem and MoveTo are latent, FunctionsDump.txt,
  // and run; its Disable, a latent record row, is skipped
  // by recorded), the first skipped selves logged (LogSkipped)
  // a standing row's owner is the plain test, its NPC's simulator (an NPC
  // nobody simulates is nobody's to report, and
  // the cell host's report of one would be refused)
  const bool owned = info.record == RecordRow::RefState
    ? OwnedForRecord(ref, isActor)
    : OwnedHere(ref, isActor);
  if (!owned) {
    // the effect rule's creation case (inside the player's effect:
    // WB_CrackleNew_Script's OnEffectStart places TheBox at its target, a
    // figure, which no seat hosts, so the lever skipped it and RemoteCast had
    // no source): a PlaceAtMe of a helper's base on a stack whose root is an
    // active effect this seat runs for its own player, its caster or its
    // target, runs its body whatever its subject's owner, and the reference
    // it returns is this seat's local helper (marks.placeHelper, NoteHelper),
    // counted " (effect)". Nothing crosses (R3): a helper is never batched,
    // and the consequence that matters, the proc's hit, has its own channel
    // (the caster's OnHit, second-hand's claim). Everything else on another
    // owner's object keeps the judgment below: a PlaceAtMe of an NPC, an
    // item, a container, furniture, a door, an explosion or a hazard, and
    // every other row
    if (info.placeAtMe && g_effectHelpers) {
      if (const auto placed =
            EffectPlacementOf(info, stack, top, page, policy)) {
        marks.placeHelper = true;
        Count(row, kCountEffect);
        if (SelfLineDue(g_effectLines[row], ref->formID)) {
          std::string script;
          std::string function;
          NameCaller(placed->root, script, function);
          logger::info(
            "[verb:scripts] {}.{} on {:x}: run inside this seat's own "
            "player's effect ({}.{}, the player its {}), its helper {:x} "
            "({}) kept local here (ADR-068 decision 6, R3)",
            native.cls, native.fn, ref->formID, script, function,
            placed->role == Frida::PlayersEffectRole::kCaster ? "caster"
                                                              : "target",
            placed->base.id, placed->base.kind);
        }
        return marks;
      }
    }
    // the Undead FX build ("a call made inside an active effect
    // whose caster is the seat's own player counts as that seat's"): an
    // actor's look row on a stack whose root is an active effect this seat
    // runs with its own player the caster (RootEffectRole, the gate's own
    // test) is this seat's whoever simulates the actor now, so the look a
    // player's spell makes on its target crosses from the caster's seat.
    // Queued as an owned look is (QueueLook), under the script action's mark,
    // and counted " (effect)", the first selves a window logged. An effect on
    // this seat's own player (kTarget) keeps the owner's judgment.
    // The ash fix (recommendation B): that live test cannot carry vanilla
    // ReanimateAshPile's TurnToAsh, the script it was built for, on any build.
    // The engine ends the script's effect on its own clock, at or before the
    // thrall's death, and empties the script's handle (RootEffectEnded;
    // as the code assumes): TurnToAsh's rows after its Waits
    // (AttachAshPile, then the
    // shader's Stop, SetAlpha and SetCriticalStage) were counted " (not
    // hosted)", by the read Frida::PlayersEffect's
    // HandleIsType false on that empty handle (its exit 2, likewise
    // assumed). So the look also crosses from an effect's script after its
    // effect ended: an actor's look row on a dead game-file actor
    // (TESObjectREFR::IsDead, CommonLibSSE-NG
    // include/RE/T/TESObjectREFR.h:353, mirroring the server's facts.dead;
    // the read assumed safe on the dispatch thread) on a stack
    // whose root is such a script is queued the same way, under the same mark,
    // and counted " (effect ended)", each row's first logged once (ADR-073
    // decision 7). It asks no live effect, so it holds whichever of the
    // effect's ends came first. IsDead's read, decompiler output:
    // Character's vtable (VTABLE_Character, include/RE/Offsets_VTABLE.h:2215,
    // AE 207886, `just addr` 0x18a5558) holds at slot 0x99, Actor's override
    // (include/RE/A/Actor.h:345), 0x140674ed0 on
    // 1.6.1170, one 32-bit read at +0xC8, ActorState's actorState1 (ActorState
    // at 0xC0 on AE, Actor.h:128; actorState1 at +0x08,
    // include/RE/A/ActorState.h:203), the life state its bits 21 to 24
    // (ActorState.h:114): true with a_notEssential for kDying, kDead and
    // kRecycle, false for kReanimate (ActorState.h:7-18), with no call and no
    // lock. So a raised thrall still standing never passes; whether a row run
    // at OnDying already finds kDying is unread. The client proposes and the
    // server judges on its own facts alone: wire-rules natives'
    // actor_look_owner takes the actor's simulator, or the caster of the
    // reanimate it accepted on a dead thrall for ASH_WINDOW_MS after the death
    // it recorded, and refuses any other seat's report (E_SCRIPTCALL_OWNER),
    // that refusal the read. The PlaceAtMe helper rule (EffectPlacementOf)
    // keeps the live test
    if (info.actorLook && g_effectHelpers) {
      const RE::BSScript::StackFrame* root = nullptr;
      if (RootEffectRole(stack, policy, root) ==
          Frida::PlayersEffectRole::kCaster) {
        if (!QueueLook(row, info, stack, top, page, ref->formID)) {
          return marks;
        }
        marks.action = true;
        Count(row, kCountEffect);
        if (SelfLineDue(g_effectLines[row], ref->formID)) {
          std::string script;
          std::string function;
          NameCaller(root, script, function);
          logger::info("[verb:scripts] {}.{} on {:x}: run inside this seat's "
                       "own player's effect ({}.{}, the player its caster) on "
                       "an actor this seat does not simulate, queued as this "
                       "seat's look (ADR-068 decision 6)",
                       native.cls, native.fn, ref->formID, script, function);
        }
        return marks;
      }
      if (RootEffectEnded(root, policy) && ref->IsDead()) {
        if (!QueueLook(row, info, stack, top, page, ref->formID)) {
          return marks;
        }
        marks.action = true;
        Count(row, kCountEffectEnded);
        if (!g_effectEndedSaid[row].exchange(true,
                                             std::memory_order_relaxed)) {
          std::string script;
          std::string function;
          NameCaller(root, script, function);
          logger::info(
            "[verb:scripts] {}.{} on {:x}: an actor's look row run by an "
            "ended effect's script ({}.{}, its handle the VM's empty one) on "
            "a dead actor this seat does not simulate, queued as this seat's "
            "look for the server to judge; this row's later ones counted "
            "\" (effect ended)\" alone (ADR-073 decision 7)",
            native.cls, native.fn, ref->formID, script, function);
        }
        return marks;
      }
    }
    if (native.kind == NativeKind::State && SkipsBody(info)) {
      marks.skip = true;
      marks.result = info.result;
      // forward, never drop: a stack only this seat runs made it, so it is
      // queued for the subject's owner to run (a latent row is never
      // forwarded: the owner's game would wait in it; this seat's own player
      // and its created references are its own, never forwarded)
      if (!info.latent && ref->formID != 0x14 && ref->formID < 0xff000000 &&
          ForwardsFrom(StagedRootOf(stack, scope, policy))) {
        if (auto call =
              CallFromFrame(row, info, stack, top, page, ref->formID)) {
          call->forward = true;
          call->cause = CauseOf(stack, scope, policy);
          if (scope && ActingScope::Swaps(*scope)) {
            call->acting = scope->player.serverId;
          }
          QueueCall(std::move(*call));
          Count(row, kCountForwarded);
          LogForwarded(row, ref->formID);
          return marks;
        }
      }
      Count(row, kCountSkipped);
      LogSkipped(row, ref->formID);
      return marks;
    }
    Count(row, kCountNotHosted);
    LogNotHosted(row, ref->formID, top->previousFrame);
    return marks;
  }
  // (e) owned. A state row is the record's (ADR-065: the change form carries
  // it), counted; a batched one (Kill and KillSilent, ProcessTrapHit, and
  // since rung 4 the record rows) crosses in the batch with its arguments
  // instead, a player's own row (rung 5's transformation and
  // inventory) on the seat's own player alone.
  // Since rung 3 (ADR-068, the script record) every other
  // state row's call also crosses as a touch (QueueTouch): the owner's mark
  // that the self's or the calling script's state may have changed
  if (scope && info.actingActivation) {
    CarryScope(row, info, stack, top, ref, isActor, *scope);
  }
  const bool batched = info.batchedState &&
    (info.record != RecordRow::PlayerOwn || ref->formID == 0x14);
  if (native.kind == NativeKind::State && !batched) {
    Count(row, kCountOwned);
    QueueTouch(row, info, stack, top, ref, isActor);
    return marks;
  }
  // an owned action row's extent is the script action's once its call
  // is queued below: a path that drops the call (unrelayable, a frame
  // mismatch) leaves the mark down, so the engine-level hooks still report the
  // animation and nothing goes silent. An
  // actor's look row, the actor simulated here, is queued with its effect
  // form for an Arg0Method row's self (QueueLook)
  if (info.actorLook) {
    marks.action = QueueLook(row, info, stack, top, page, ref->formID);
    return marks;
  }
  if (!info.relayable) {
    Count(row, kCountUnrelayable);
    return marks;
  }
  // the leveled landing: an AddItem of a leveled list
  // (CommonLibSSE-NG include/RE/F/FormTypes.h:193, LVLI) on the seat's own
  // player is parked by its stack id until its AddItemFunctor lands the roll
  // (the park table, above), the switch on; the batch carries it at the
  // functor's close with `landed`, what the engine's roll put in the player
  if (info.addItem && ref->formID == 0x14 && g_leveledLandings) {
    const RE::TESForm* list = Arg0Form(info, top, page);
    if (list && list->GetFormType() == RE::FormType::LeveledItem) {
      std::optional<QueuedCall> call =
        CallFromFrame(row, info, stack, top, page, ref->formID);
      if (!call) {
        return marks;
      }
      Park(stack->stackID, std::move(*call));
      marks.parked = true;
      return marks;
    }
  }
  std::optional<QueuedCall> call =
    CallFromFrame(row, info, stack, top, page, ref->formID);
  if (!call) {
    return marks;
  }
  // an owned latent action row on a world object this seat's engine would
  // not end soon (OwnedObject::AnswersAtOnce): its 3D not loaded here
  // (TESObjectREFR::Is3DLoaded, CommonLibSSE-NG
  // include/RE/T/TESObjectREFR.h:435), or another player's press or entry
  // started the script, whose game renders the object while this seat's
  // engine advances the graph only once its own player comes near. Waiting
  // would hold the script past every later press. The call is answered at
  // once (true for a Bool, as a played animation answers; kCompleted, a
  // skipped latent's), its twin goes to the games that render the reference,
  // and it is marked `answered`, so this seat plays it on its own graph
  // (ObjectAnimationService), after the plays answered before it. Until
  // those have played, the graph stands behind the script, so a call this
  // seat's own player started is answered at once too (g_owed's count)
  const bool otherPlayersPress = scope && ActingScope::Swaps(*scope) &&
    scope->root == ActingScope::RootKind::kTrigger;
  const bool loaded3D = ref->Is3DLoaded();
  const std::uint32_t owedTurns = isActor ? 0 : OwedTurnsOn(ref->formID);
  const bool answered = OwnedObject::AnswersAtOnce(
    info.latent && native.kind == NativeKind::Action, isActor, loaded3D,
    otherPlayersPress, owedTurns);
  call->answered = answered;
  QueueCall(std::move(*call));
  marks.action = native.kind == NativeKind::Action;
  if (answered) {
    marks.skip = true;
    marks.result = info.result;
    marks.resultTrue = true;
    marks.action = false;
    // a row whose event the object keeps is the play the client makes on
    // this seat's graph: one more turn owed
    const RE::TESObjectCELL* cell = ref->GetParentCell();
    const std::uint32_t owedNow =
      info.keepsLast ? OweTurn(ref->formID, row, cell ? cell->formID : 0) : 0;
    const char* why = "on a reference whose 3D this seat has not loaded";
    if (otherPlayersPress) {
      why = "another player's press started (this seat's graph advances "
            "only near its own player)";
    } else if (loaded3D) {
      why = "this seat's own player started while its graph is owed turns "
            "answered before it";
    }
    logger::info("[verb:scripts] {}.{} on {:x}: an owned latent action {}, "
                 "answered at once; its twin relayed to the games that "
                 "render it, shown on this seat's graph ({} turn(s) owed to "
                 "it now)",
                 native.cls, native.fn, ref->formID, why, owedNow);
  }
  return marks;
}

// a row's IFunction read once at kDataLoaded: its parameters' count and
// declared types, its latency, its return's kind
void ReadRow(std::size_t row, const RE::BSScript::IFunction* function)
{
  RowInfo& info = g_rows[row];
  info.fn = function;
  info.params = function->GetParamCount();
  bool arrays = false;
  for (std::uint32_t i = 0; i < info.params && i < kMaxArgs; ++i) {
    RE::BSFixedString unusedName;
    RE::BSScript::TypeInfo type;
    function->GetParam(i, unusedName, type);
    info.types[i] = type;
    arrays = arrays || type.IsArray() || type.IsNoneArray();
  }
  info.relayable = info.params <= kMaxArgs && !arrays;
  // a game native is a NativeFunctionBase (the fork reads the same flag at
  // +0x42 by hand, GetNativeFunctionAddr.cpp:18; here through the header's
  // accessor)
  info.latent = function->GetIsNative() &&
    static_cast<const RE::BSScript::NF_util::NativeFunctionBase*>(function)
      ->GetIsLatent();
  info.result = function->GetReturnType().GetUnmangledRawType();
  // every judgment below is read from the row's columns (ADR-073 step
  // 4's S4: the generated table's keep, look and hook, where the seam's name
  // lists stood), so a row is never judged by a spelling
  const SkympNativeRow& columns = g_natives[row].columns;
  // the record kind by the row's keep (rung 4): a placement's is none, its
  // row never batched. Content-specific code (ADR-073 decision 5): W3's
  // placement wait, a stopgap (its option (c)), replaced by decision 13's
  // channel (a script's placement through one typed channel, its creator's);
  // deletes when that channel lands
  if (columns.keep == SKYMP_NATIVE_KEEP_RECORD) {
    switch (columns.record) {
      case 1:
        info.record = RecordRow::RefState;
        break;
      case 2:
        info.record = RecordRow::Standing;
        break;
      case 4:
        info.record = RecordRow::PlayerOwn;
        break;
      case 5:
        info.record = RecordRow::Marker;
        break;
      // ADR-062's SetAV row as amended: an NPC's AI variables, batched from
      // its simulator as the standing's are
      case 6:
        info.record = RecordRow::AiVariables;
        break;
      // a script's write to a form nobody owns, batched from every seat
      // that runs it as the quest marker's is
      case 7:
        info.record = RecordRow::WorldForm;
        break;
      // an owner's write to its reference's destruction, batched from the
      // game that owns the reference
      case 8:
        info.record = RecordRow::Destruction;
        break;
      // an owner's reset of its reference (ADR-095 decisions 1 and 4),
      // batched from the game that owns the reference: a script's Reset, or
      // the reset pass's (ResetPassSink)
      case 9:
        info.record = RecordRow::Reset;
        break;
      default:
        break;
    }
  }
  // the batch's state rows: a record row but a placement, the evidence row
  // (ProcessTrapHit), and the death report's (Kill, KillSilent)
  info.batchedState = info.record != RecordRow::None ||
    columns.keep == SKYMP_NATIVE_KEEP_EVIDENCE ||
    columns.hook == SKYMP_NATIVE_HOOK_DEATH_REPORT;
  switch (columns.hook) {
    case SKYMP_NATIVE_HOOK_TRAP_DESTROYED:
      info.trap = TrapRow::Destroyed;
      break;
    case SKYMP_NATIVE_HOOK_TRAP_MOTION:
      info.trap = TrapRow::Motion;
      break;
    case SKYMP_NATIVE_HOOK_TRAP_IMPULSE:
      info.trap = TrapRow::Impulse;
      break;
    case SKYMP_NATIVE_HOOK_QUEST_STAGE:
      info.quest = QuestRow::Stage;
      break;
    case SKYMP_NATIVE_HOOK_QUEST_START:
      info.quest = QuestRow::Start;
      break;
    case SKYMP_NATIVE_HOOK_QUEST_STOP:
      info.quest = QuestRow::Stop;
      break;
    default:
      break;
  }
  info.alias = columns.hook == SKYMP_NATIVE_HOOK_ALIAS_FILL;
  info.getPlayer = columns.hook == SKYMP_NATIVE_HOOK_ACTING_RETURN;
  info.itemCount = columns.hook == SKYMP_NATIVE_HOOK_ACTING_INVENTORY;
  info.globalSet = columns.hook == SKYMP_NATIVE_HOOK_PLAYER_GLOBAL;
  info.pushFigure = columns.hook == SKYMP_NATIVE_HOOK_PUSH_FIGURE;
  info.actingLook = columns.hook == SKYMP_NATIVE_HOOK_ACTING_LOOK;
  info.actingActivation = columns.hook == SKYMP_NATIVE_HOOK_ACTING_ACTIVATION;
  info.actingListen = columns.hook == SKYMP_NATIVE_HOOK_ACTING_LISTEN;
  info.figureCombat = columns.hook == SKYMP_NATIVE_HOOK_FIGURE_COMBAT;
  info.globalGet = columns.hook == SKYMP_NATIVE_HOOK_ACTING_GLOBAL;
  info.placeAtMe = columns.hook == SKYMP_NATIVE_HOOK_EFFECT_HELPER;
  info.deletes = columns.hook == SKYMP_NATIVE_HOOK_HELPER_DELETE;
  info.addItem = columns.hook == SKYMP_NATIVE_HOOK_LEVELED_LANDING;
  info.sceneStart = columns.hook == SKYMP_NATIVE_HOOK_SCENE_START;
  info.keepsLast = columns.keep == SKYMP_NATIVE_KEEP_LAST;
  // the look rows: every row whose look
  // column is Also or Only (the action rows, the two trap motion rows and
  // the look-only rows), a look-only row an action row whose look is Only
  // (Sound.Play, CreateDetectionEvent); a row whose look is the place is
  // never a firing's look
  info.look = columns.look == SKYMP_NATIVE_LOOK_ALSO ||
    columns.look == SKYMP_NATIVE_LOOK_ONLY;
  info.lookOnly = columns.look == SKYMP_NATIVE_LOOK_ONLY &&
    columns.kind == SKYMP_NATIVE_KIND_ACTION;
  // a render on its game's own player's screen alone (its look column the
  // place), which a scene's own fragment's call crosses with its place
  info.placeLook = columns.look == SKYMP_NATIVE_LOOK_PLACE;
  // ADR-073 step 4's S5: a derived row, counted and run as before (OnStaged)
  info.staged = columns.staged != 0;
  // the Undead FX build: an actor's look row, an action row an effect form's
  // look keeps on its actor (keep Look) or an Actor-class action
  // row; its look column is Never, so it is never a trigger's own call
  info.actorLook = columns.kind == SKYMP_NATIVE_KIND_ACTION &&
    (columns.keep == SKYMP_NATIVE_KEEP_LOOK ||
     _stricmp(g_natives[row].cls, "Actor") == 0);
}

// the table's rows from MpClientPlugin's SkympNativeRows (ADR-073 step
// 4), read once at kDataLoaded before any row binds: all or none,
// so a plugin that is missing, has no such export, holds another count than
// this build's skymp_wire.h or a kind, subject, keep, record, look, hook or
// scoped code this build has no value for leaves every row unloaded, said
// once, and no row is bound
bool LoadRows()
{
  std::size_t count = 0;
  std::string error;
  const SkympNativeRow* rows = MpClientPluginApi::NativeRows(&count, error);
  if (!rows) {
    logger::error("[verb:scripts] no table: MpClientPlugin's SkympNativeRows "
                  "gave no rows ({}); no table row is bound",
                  error.empty() ? std::string("E_NATIVE_ROWS in its log")
                                : error);
    return false;
  }
  if (count != kRowCount) {
    logger::error("[verb:scripts] no table: MpClientPlugin's table holds {} "
                  "rows and this build's skymp_wire.h {}; no table row is "
                  "bound",
                  count, kRowCount);
    return false;
  }
  for (std::size_t row = 0; row < kRowCount; ++row) {
    const SkympNativeRow& wire = rows[row];
    // every code ReadRow switches on is held to this build's range, so a
    // plugin from another sha never falls into a silent default there
    // (ADR-073 decision 7). The `record` field
    // carries a code for two keeps: a record row's RecordKind (1 to 6, the
    // AI variables' 6 the highest) and an actor's look row's LookKeep (1 to 5,
    // skymp_wire.h's SKYMP_NATIVE_KEEP_LOOK), both held to the record kinds'
    // highest code. Before that branch the bound
    // stopped at KEEP_VARIABLE, so the merge that added the look rows
    // made every seat refuse the whole table and bind no row
    // (every run from
    // that merge on)
    const bool coded = wire.keep == SKYMP_NATIVE_KEEP_RECORD ||
      wire.keep == SKYMP_NATIVE_KEEP_LOOK;
    if (!wire.cls || !wire.func || !wire.relay ||
        wire.kind > SKYMP_NATIVE_KIND_CREATE ||
        wire.subject > SKYMP_NATIVE_SUBJECT_ARG0_METHOD ||
        wire.keep > SKYMP_NATIVE_KEEP_LOOK ||
        (coded ? wire.record < 1 || wire.record > 9 : wire.record != 0) ||
        wire.look > SKYMP_NATIVE_LOOK_PLACE ||
        wire.hook > SKYMP_NATIVE_HOOK_LAST ||
        wire.scoped > SKYMP_NATIVE_SCOPED_ON_ACTING_PLAYER) {
      logger::error("[verb:scripts] no table: MpClientPlugin's row {} holds "
                    "a name, a kind, a subject, a keep, a record, a look, a "
                    "hook or a scoped code this build does not read; no table "
                    "row is bound",
                    row);
      return false;
    }
  }
  for (std::size_t row = 0; row < kRowCount; ++row) {
    const SkympNativeRow& wire = rows[row];
    g_natives[row] = NativeRow{ wire.cls,
                                wire.func,
                                static_cast<NativeKind>(wire.kind),
                                static_cast<NativeSubject>(wire.subject),
                                wire.relay,
                                wire };
  }
  return true;
}

// how InstallHooks names a row's crossing beside its latency
const char* CrossingNote(const RowInfo& info)
{
  if (info.lookOnly) {
    return ", look only (a family trigger's own call from its firing "
           "seat)";
  }
  if (info.actorLook) {
    return ", an actor's look (batched from its simulator, the Undead FX "
           "build)";
  }
  if (info.alias) {
    return ", batched on every seat (an alias fill)";
  }
  if (info.sceneStart) {
    return ", a scene start (V-scene: counted inside a scope rooted at a "
           "relay, run until step 5a's scene claim)";
  }
  switch (info.record) {
    case RecordRow::RefState:
      return ", batched (a ref state record row)";
    case RecordRow::Standing:
      return ", batched (a standing record row)";
    case RecordRow::PlayerOwn:
      return ", batched on the seat's own player alone (a player's own row)";
    case RecordRow::Marker:
      return ", batched on every seat (a quest's map marker record)";
    case RecordRow::AiVariables:
      return ", batched (an NPC's AI variables record row)";
    case RecordRow::WorldForm:
      return ", batched on every seat (a write to a form nobody owns)";
    case RecordRow::Destruction:
      return ", batched (an owner's destruction write row)";
    case RecordRow::Reset:
      return ", batched (an owner's reset of its reference)";
    case RecordRow::None:
      break;
  }
  return info.batchedState ? ", batched" : "";
}

// a binding's or a row's name as InstallHooks keys it: class and name,
// lower-cased (Papyrus compares them without case; the dump spells
// Game.GetPlayer "getplayer")
std::string LowerName(std::string_view cls, std::string_view fn)
{
  std::string key;
  key.reserve(cls.size() + fn.size() + 1);
  for (const char c : cls) {
    key.push_back(
      static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }
  key.push_back('.');
  for (const char c : fn) {
    key.push_back(
      static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }
  return key;
}

// a row's declared parameter type (skymp_wire.h's SKYMP_NATIVE_PARAM_*,
// FunctionsDump.txt's) against the binding's own (IFunction::GetParam's
// TypeInfo, its unmangled raw type: CommonLibSSE-NG include/RE/T/
// TypeInfo.h:12-27, src/RE/T/TypeInfo.cpp:91-99). An object's class is not
// held (the dump names it, the binding's type pointer is the class's), and
// an object or an object array the VM types as none passes (taken to be a
// class the VM has not loaded)
bool ParamMatches(std::uint8_t code, const RE::BSScript::TypeInfo& type)
{
  using RawType = RE::BSScript::TypeInfo::RawType;
  const RawType raw = type.GetUnmangledRawType();
  switch (code) {
    case SKYMP_NATIVE_PARAM_BOOL:
      return raw == RawType::kBool;
    case SKYMP_NATIVE_PARAM_INT:
      return raw == RawType::kInt;
    case SKYMP_NATIVE_PARAM_FLOAT:
      return raw == RawType::kFloat;
    case SKYMP_NATIVE_PARAM_STRING:
      return raw == RawType::kString;
    case SKYMP_NATIVE_PARAM_OBJECT:
      return raw == RawType::kObject || raw == RawType::kNone;
    case SKYMP_NATIVE_PARAM_BOOL_ARRAY:
      return raw == RawType::kBoolArray;
    case SKYMP_NATIVE_PARAM_INT_ARRAY:
      return raw == RawType::kIntArray;
    case SKYMP_NATIVE_PARAM_FLOAT_ARRAY:
      return raw == RawType::kFloatArray;
    case SKYMP_NATIVE_PARAM_STRING_ARRAY:
      return raw == RawType::kStringArray;
    case SKYMP_NATIVE_PARAM_OBJECT_ARRAY:
      return raw == RawType::kObjectArray || raw == RawType::kNoneArray;
    default:
      return false;
  }
}

// the install check (ADR-073 step 4's S5): a bound row's latency and
// its parameters' count and types as the table declares them
// (FunctionsDump.txt's, the row's columns) against the VM's own binding as
// ReadRow read it (NativeFunctionBase::GetIsLatent, IFunction::GetParamCount
// and GetParam): what differs first, "latency" or "parameters", or null.
// It assumes the dump's types and latency are 1.6.1170's
const char* InstallMismatch(const SkympNativeRow& columns, const RowInfo& info)
{
  if ((columns.latent != 0) != info.latent) {
    return "latency";
  }
  if (columns.param_count != info.params) {
    return "parameters";
  }
  for (std::uint32_t i = 0;
       i < info.params && i < kMaxArgs && i < SKYMP_NATIVE_MAX_PARAMS; ++i) {
    if (!ParamMatches(columns.params[i], info.types[i])) {
      return "parameters";
    }
  }
  return nullptr;
}

// the install check's counts, for its one line
struct InstallCounts
{
  std::size_t live = 0;
  std::size_t staged = 0;
  std::size_t stagedUnbound = 0;
  std::size_t stagedOther = 0;
  std::size_t stagedShared = 0;
  std::size_t latency = 0;
  std::size_t parameters = 0;
  std::size_t unclaimedGame = 0;
  std::size_t unclaimedOther = 0;
  std::string first;
};

// one key of skymp5-client-settings.txt, found in the platform's plugin
// folders (SkyrimPlatform.ini's PluginFolders, Settings::GetPluginFolders:
// the folders SkyrimPlatform.cpp loads every "-settings.txt" from, a later
// folder's file winning as it does there) and read with the same reader
// (Viet::ReadFileIntoString), so the lab sets each key as it sets cellHost
// and npcPuppet (relaunch {files: [{json:
// Data/Platform/Plugins/skymp5-client-settings.txt, key, value}]}): the
// winning file's value, and nothing when that file lacks the key, is no JSON
// object or cannot be read, or no file exists. One reader for the seam's
// switches: scriptNonOwnerSkip,
// scriptEffectHelpers and scriptLeveledLandings, and the Papyrus event
// gate's scriptEveryoneEvents (ADR-073 decision 9)
struct ClientSettingRead
{
  std::optional<nlohmann::json> value;
  // the winning file, empty when none exists
  std::string path;
};

ClientSettingRead ClientSetting(const char* key)
{
  ClientSettingRead read;
  try {
    const std::string name(key);
    const auto folders = Settings::GetPlatformSettings()->GetPluginFolders();
    for (const auto& folder : *folders) {
      const auto path = folder / "skymp5-client-settings.txt";
      if (!std::filesystem::exists(path)) {
        continue;
      }
      read.value.reset();
      read.path = path.string();
      const auto settings =
        nlohmann::json::parse(Viet::ReadFileIntoString(path), nullptr, false);
      if (!settings.is_object()) {
        logger::warn("[verb:scripts] {} is no JSON object; {} read as unset",
                     read.path, name);
        continue;
      }
      const auto it = settings.find(name);
      if (it != settings.end()) {
        read.value = *it;
      }
    }
  } catch (const std::exception& e) {
    logger::warn("[verb:scripts] {} unread ({}); read as unset", key,
                 e.what());
    return ClientSettingRead{};
  }
  return read;
}

// a switch on unless the winning file sets it false, the client's own
// settings' rule (`settings[key] !== false`)
bool ClientSwitchOn(const char* key)
{
  const ClientSettingRead read = ClientSetting(key);
  return !(read.value && read.value->is_boolean() && !read.value->get<bool>());
}

// a switch off unless the winning file sets it true, the client's own
// settings' rule for an off default (`settings[key] === true`): the
// everyone pass's (scriptEveryoneEvents, ADR-073 decision 9)
bool ClientSwitchOnIfTrue(const char* key)
{
  const ClientSettingRead read = ClientSetting(key);
  return read.value && read.value->is_boolean() && read.value->get<bool>();
}

// the lever's value: "scriptNonOwnerSkip" (ClientSetting's; relaunch {files:
// [{json: Data/Platform/Plugins/skymp5-client-settings.txt, key:
// scriptNonOwnerSkip, value: nonLatent}]}). "nonLatent" skips a non-latent
// body, "recorded" a latent record row's too (rung 4); "none", an absent key
// or file, an unreadable file or any other value leaves the skip off
NonOwnerSkip ReadNonOwnerSkip()
{
  const ClientSettingRead read = ClientSetting("scriptNonOwnerSkip");
  if (!read.value) {
    return NonOwnerSkip::None;
  }
  const std::string value =
    read.value->is_string() ? read.value->get<std::string>() : "";
  if (value == "nonLatent") {
    return NonOwnerSkip::NonLatent;
  }
  if (value == "recorded") {
    return NonOwnerSkip::Recorded;
  }
  if (value != "none") {
    logger::warn("[verb:scripts] scriptNonOwnerSkip in {} is not none, "
                 "nonLatent or recorded; read as none",
                 read.path);
  }
  return NonOwnerSkip::None;
}

// the census, every kFlushMs from the update's Tick: each row's counts read
// and zeroed, named the flip's way ("Class.Name (platform)", "Class.Name
// (not hosted)", the bare "Class.Name" for an owned self's state row,
// "Class.Name on <hex id>" and "Class.Name on others" for an everyone row's
// selves) and raised as one event, scriptCensus { rows: [{ row, count }] };
// the names are built here, never on a call's path. A call racing the flush
// is counted in this window or the next (a self slot's count can pass to
// the slot's next self at the window's edge: the census's precision)
void FlushCensus(uint64_t now)
{
  const uint64_t last = g_lastFlushMs.load();
  if (last == 0) {
    g_lastFlushMs.store(now);
    return;
  }
  if (now - last < kFlushMs) {
    return;
  }
  g_lastFlushMs.store(now);
  // the window's Quest row calls by the cause marked for them
  // (MarkQuestCause), one line when any was
  const auto causes = QuestCause::TakeCounts();
  if (causes.world + causes.seat != 0) {
    logger::info("[verb:quest-stage] {} quest call(s) in {} s marked by "
                 "cause: {} world, {} the seat's own ({} by a fragment's "
                 "carried verdict)",
                 causes.world + causes.seat, kFlushMs / 1000, causes.world,
                 causes.seat, causes.carried);
  }
  // the gate's pass census, its window's counts by kind: the platform pass
  // and ADR-073 decision 9's everyone pass (nothing while
  // its switch is off)
  Frida::FlushGatePasses(kFlushMs);
  std::vector<std::pair<std::string, uint32_t>> rows;
  uint64_t total = 0;
  for (size_t row = 0; row < kRowCount; ++row) {
    // a staged row is never counted on its own row (OnStaged's summary,
    // H2), but for its calls on a reference this seat's script created, the
    // spell channel's (OnStaged's hand-off), counted " (created)" as a
    // live row's are, the next window logging its first selves again
    if (g_rows[row].staged) {
      const uint32_t created = g_counts[row][kCountCreated].exchange(0);
      if (created != 0) {
        rows.emplace_back(std::string(g_natives[row].cls) + "." +
                            g_natives[row].fn + kCountSuffix[kCountCreated],
                          created);
        total += created;
      }
      FreeLineSlots(g_createdLines[row]);
      FreeLineSlots(g_placeLines[row]);
      continue;
    }
    const std::string name =
      std::string(g_natives[row].cls) + "." + g_natives[row].fn;
    for (size_t kind = 0; kind < kCountKinds; ++kind) {
      const uint32_t n = g_counts[row][kind].exchange(0);
      if (n != 0) {
        rows.emplace_back(name + kCountSuffix[kind], n);
        total += n;
      }
    }
    // one row per self, a self two slots claimed at a window's edge
    // included
    std::map<uint32_t, uint32_t> selves;
    auto& slots = g_rowSelves[row];
    for (size_t i = 0; i < kSelvesPerRow; ++i) {
      const uint64_t key = slots.keys[i].exchange(0);
      const uint32_t n = slots.counts[i].exchange(0);
      if (key != 0 && n != 0) {
        selves[static_cast<uint32_t>(key)] += n;
      }
    }
    for (const auto& [selfId, n] : selves) {
      rows.emplace_back(fmt::format("{} on {:x}", name, selfId), n);
      total += n;
    }
    const uint32_t others = slots.others.exchange(0);
    if (others != 0) {
      rows.emplace_back(name + " on others", others);
      total += others;
    }
    // the next window logs its own first skipped selves (LogSkipped), and
    // the effect rule's first placements and helper calls
    FreeLineSlots(g_skipLines[row]);
    FreeLineSlots(g_effectLines[row]);
    FreeLineSlots(g_helperLines[row]);
    FreeLineSlots(g_createdLines[row]);
    FreeLineSlots(g_placeLines[row]);
  }
  // the skipped scene starts, logged again in the next window
  FreeLineSlots(g_sceneLines);
  // rung 5: the acting scope's swaps on natives no live row judges, one row
  const uint32_t untabled = g_actingUntabled.exchange(0);
  if (untabled != 0) {
    rows.emplace_back("no live row (acting)", untabled);
    total += untabled;
  }
  // ADR-073 step 4's S5: the staged calls, one row per kind (H2), and the
  // census slot's, one row per kind of binding no row claims
  for (size_t verdict = 0; verdict < kStagedVerdicts; ++verdict) {
    for (size_t root = 0; root < kStagedRoots; ++root) {
      if (const uint32_t n = g_staged[verdict][root].exchange(0)) {
        rows.emplace_back(fmt::format("staged {} ({})",
                                      kStagedVerdictName[verdict],
                                      kStagedRootName[root]),
                          n);
        total += n;
      }
    }
  }
  for (size_t kind = 0; kind < kStagedPlains; ++kind) {
    if (const uint32_t n = g_stagedPlain[kind].exchange(0)) {
      rows.emplace_back(kStagedPlainName[kind], n);
      total += n;
    }
  }
  for (size_t kind = 0; kind < kNoRowKinds; ++kind) {
    if (const uint32_t n = g_noRow[kind].exchange(0)) {
      rows.emplace_back(kNoRowName[kind], n);
      total += n;
    }
  }
  // the skipped scene starts (the cause seat starts each)
  if (const uint32_t scenes = g_sceneSkipped.exchange(0)) {
    rows.emplace_back("scene start skipped (relayed scope, V-scene)", scenes);
    total += scenes;
  }
  const uint32_t misses = g_handleMisses.exchange(0);
  if (misses != 0) {
    logger::warn("[verb:scripts] {} plain-form handle(s) in {} s disagreed "
                 "with the VM's policy (the assumed encoding)",
                 misses, kFlushMs / 1000);
  }
  // R-V2: the window's later null object arguments, by site
  NullArgs::Flush();
  if (rows.empty()) {
    return;
  }
  logger::info("[verb:scripts] {} tallied native call(s) in {} s over {} "
               "row(s) flushed to the census",
               total, kFlushMs / 1000, rows.size());
  SkyrimPlatform::GetSingleton()->AddTickTask(
    [rows = std::move(rows)](Napi::Env env) {
      auto array = Napi::Array::New(env, rows.size());
      for (uint32_t i = 0; i < static_cast<uint32_t>(rows.size()); ++i) {
        auto entry = Napi::Object::New(env);
        AddObjProperty(&entry, "row", rows[i].first);
        AddObjProperty(&entry, "count", rows[i].second);
        array.Set(i, entry);
      }
      auto event = Napi::Object::New(env);
      event.Set("rows", array);
      EventsApi::SendEvent("scriptCensus", { event });
    });
}

// ADR-068 decision 2 (the one seam): the VM's one native
// dispatch, BSScript::NF_util::NativeFunctionBase::Call (CommonLibSSE-NG
// include/RE/N/NativeFunctionBase.h:47, slot 0x0F; Address Library 104651,
// game/Offsets.h NativeFunctionCall, `just addr` 0x143dc00), where every
// tabled native's call is judged from its typed frame (OnCall above). A
// latent call the platform dispatches (VmCall::Run) runs its body later on a
// Papyrus thread under a new stack id, inside this Call with the dispatched
// Stack as the argument, and that Stack's callback is the VmCallback the
// platform handed the dispatch; when it is a live one
// (PlatformCall::IsLiveCallback) the call is the platform's and the
// platform's depth is raised here for its extent, as Scope raises it on the
// direct path. The cost on every native call in the game: Gum's
// replacement thunk, the bracket's level (PlatformCall.h) and one hash
// lookup of `this` against the table; a call outside it does nothing more.
// This replaced the flip's 24 entry hooks and their register conventions
// (each row's layout assumed, the float arguments unreadable), and the
// attach of rung 2's first commits, which could not skip a body.
// The code assumes a native queued as a FunctionMessage (one not callable
// from tasklets, run by VirtualMachine::Update) still enters through this
// slot, so the seam sees it; the guest's GlobalVariable.SetValue census row
// against the script that sets the global settles it.
// It assumes the dispatched stack's callback is the functor VmCall::Run
// passed, unwrapped (the VM keeps the smart pointer it was given), that the
// native's body runs within Call's extent on the same thread (statically
// yes: Call marshals the frame and calls MarshallAndDispatch,
// NativeFunction.h:81), and that Stack's stackID at +0x80 and callback at
// +0x90 (Stack.h:80 and :83) hold on 1.6.1170 (the header's static layout,
// unmeasured). The trace that settles them: Frida on 104651 (this, the
// Stack's +0x80 and +0x90, the thread) and DispatchMethodCall2 on a guest
// applying a relayed stage, expecting Dispatch(F) then Call(S, S.callback
// == F, S.id == N) on a Papyrus thread, the census's "(platform)" row for
// the stage's native.
using NativeCallFn = RE::BSScript::IFunction::CallResult (*)(
  RE::BSScript::NF_util::NativeFunctionBase* self,
  const RE::BSTSmartPointer<RE::BSScript::Stack>& stack,
  RE::BSScript::ErrorLogger* logger,
  RE::BSScript::Internal::VirtualMachine* vm, bool arg4);
NativeCallFn g_nativeCallOriginal = nullptr;

// the result a skipped body leaves: the VM takes a native's result from the
// Stack's returnValue once Call answers kCompleted (Stack.h:79; the
// platform's own direct path reads it there after its Call, CallNative.cpp,
// on the OnUpdate native's own frame, which Call therefore neither pops nor
// replaces), and the result is the declared type's empty value, what a body
// that does nothing writes: None for a void or an object return
// (MarshallAndDispatch's SetNone, NativeFunction.h:96-99; PackHandle's null,
// PackUnpack.cpp:48-55), false, 0, 0.0 and "" for the literals. A latent
// record row skipped under recorded (rung 4) leaves the same and answers
// kCompleted where its body would leave the stack waiting on a latent
// result (IFunction::CallResult's kCompleted 0 against kInProgress 2,
// CommonLibSSE-NG include/RE/I/IFunction.h:36-38; a latent native's own
// answer is a LatentStatus, kFailed or kStarted, NativeLatentFunction.h:
// 59-62): the code assumes the VM resumes the stack as after a non-latent
// call and no stack waits on a result that never comes (c2's
// script_state(id).quiescent true within 1 s of its skipped line for
// that id; if it fails, nonLatent stays the lab's lever)
void SetEmptyResult(RE::BSScript::Variable& result,
                    RE::BSScript::TypeInfo::RawType type)
{
  using RawType = RE::BSScript::TypeInfo::RawType;
  switch (type) {
    case RawType::kBool:
      result.SetBool(false);
      return;
    case RawType::kInt:
      result.SetSInt(0);
      return;
    case RawType::kFloat:
      result.SetFloat(0.f);
      return;
    case RawType::kString:
      result.SetString("");
      return;
    default:
      result.SetNone();
      return;
  }
}

// rung 5's return swap (NativeCallReplacement): Game.GetPlayer's result on a
// scoped stack written over with the acting player's figure, or None when
// it is absent here, once the original answered kCompleted; the VM takes a
// native's result from the stack's returnValue (Stack.h:79), the contract
// SetEmptyResult above relies on). The line,
// the first three per scope and every hundredth, names the calling script
// and its handler as OnCall read them
void SwapReturn(RE::BSScript::Stack& stack, const Marks& marks)
{
  PackFigure(stack.returnValue, FigureOf(marks.scope.player));
  if (!marks.line) {
    return;
  }
  if (stack.returnValue.IsObject()) {
    logger::info("[verb:quests] acting player {:x} returned yes: "
                 "Game.GetPlayer in {}.{}, stack {}",
                 marks.scope.player.serverId, marks.caller, marks.handler,
                 stack.stackID);
  } else {
    logger::info("[verb:quests] acting player {:x} returned no (absent "
                 "here, None): Game.GetPlayer in {}.{}, stack {}",
                 marks.scope.player.serverId, marks.caller, marks.handler,
                 stack.stackID);
  }
}

// the count swap (NativeCallReplacement, SwapReturn's contract
// above): ObjectReference.GetItemCount's result on the acting player's figure
// written over with the scope's record's count once the original answered
// kCompleted. An item's count is its base id's in the record; a FormList's
// is the sum over its forms (Papyrus GetItemCount's own rule for a list;
// CommonLibSSE-NG include/RE/B/BGSListForm.h: forms and, by id,
// scriptAddedTempForms), each form counted once; a None item counts 0. The
// line names the count and the calling script and handler as OnCall read
// them (the code assumes the VM takes a native's Int from returnValue, as
// SwapReturn assumes for GetPlayer's object)
void SwapCount(RE::BSScript::Stack& stack, const Marks& marks)
{
  const auto& items = *marks.scope.player.items;
  const auto countOf = [&items](std::uint32_t id) -> std::uint64_t {
    const auto it = items.find(id);
    return it != items.end() ? it->second : 0;
  };
  std::uint64_t count = 0;
  if (marks.countItem != 0) {
    const auto* list =
      RE::TESForm::LookupByID<RE::BGSListForm>(marks.countItem);
    if (!list) {
      count = countOf(marks.countItem);
    } else {
      std::unordered_set<std::uint32_t> seen;
      for (const RE::TESForm* form : list->forms) {
        if (form && seen.insert(form->formID).second) {
          count += countOf(form->formID);
        }
      }
      if (list->scriptAddedTempForms) {
        for (const RE::FormID id : *list->scriptAddedTempForms) {
          if (seen.insert(id).second) {
            count += countOf(id);
          }
        }
      }
    }
  }
  const auto answer = static_cast<std::int32_t>(
    std::min<std::uint64_t>(count, static_cast<std::uint64_t>(INT32_MAX)));
  stack.returnValue.SetSInt(answer);
  if (!marks.line) {
    return;
  }
  logger::info("[verb:quests] acting player {:x}'s record answered "
               "ObjectReference.GetItemCount({:x}) = {} on its figure {:x}: "
               "in {}.{}, stack {}",
               marks.scope.player.serverId, marks.countItem, answer,
               marks.scope.player.figure, marks.caller, marks.handler,
               stack.stackID);
}

// the effect rule: a placeHelper call's result, the reference the original
// placed, read from the stack's returnValue once it answered kCompleted
// (Stack.h:79, SwapReturn's contract above) through the VM's
// handle policy (RefOfObject), and recorded as this seat's local helper with
// its base. A None result (the engine placed nothing), an actor, or an id
// below 0xff000000 records nothing; of a PlaceAtMe with aiCount above 1 the
// result, the last reference placed, alone
void NoteHelper(const RE::BSScript::Stack& stack)
{
  auto* vm = VM::GetSingleton();
  const RE::TESObjectREFR* ref = RefOfObject(
    vm ? vm->GetObjectHandlePolicy() : nullptr, ObjectOf(stack.returnValue));
  if (!ref || ref->formID < 0xff000000 ||
      ref->GetFormType() == RE::FormType::ActorCharacter) {
    return;
  }
  const RE::TESBoundObject* base = ref->GetBaseObject();
  if (!base) {
    return;
  }
  Helpers::Add(ref->formID, base->formID, NowMs());
}

// The replacement (the QuestStageSink 53987 shape, through
// HookHandler::Replace): what the attach did at the call's entry, then the
// body through Gum's trampoline in every case the judgment says run, the
// level (and its marks) held for the call's extent. What each path returns:
// the original's own CallResult whenever the body runs (Game.GetPlayer's
// result in returnValue written over inside an acting scope, rung 5's
// SwapReturn); kCompleted, with the row's empty result in returnValue, when
// the lever skips it (a latent record row's too under recorded). A
// call of
// this function nested in a replaced call's original on one thread never
// reaches here: Gum runs it straight to the original (frida-gum
// 16.0.19's gum/guminterceptor.c:1503-1513: the top
// invocation entry is this function's, its calling_replacement set at
// :1606 for the replacement's whole extent), so the
// platform's direct calls, made inside the OnUpdate native's own Call, are
// counted where they are made (CountPlatformCall) and run untouched, as the
// platform's own would anyway; a script's call is never so nested
// (the code assumes a native's body runs no other native through the VM's
// dispatch on its own thread; a Frida trace on 104651 would show a nested
// Call on a Papyrus thread if one does). The calling convention is the
// member function's (Windows x64: this in RCX, the stack's smart pointer by
// reference in RDX, the logger in R8, the VM in R9, the bool on the stack),
// as the DamageActor note assumes, read by the first stage's census (the
// table's rows judged, the game's natives running)
// a value as a script reads it, for the answer's line
std::string AnswerText(const RE::BSScript::Variable& v)
{
  if (v.IsBool()) {
    return v.GetBool() ? "true" : "false";
  }
  if (v.IsInt()) {
    return std::to_string(v.GetSInt());
  }
  if (v.IsFloat()) {
    return fmt::format("{}", v.GetFloat());
  }
  if (v.IsString()) {
    return fmt::format("\"{}\"", v.GetString());
  }
  if (v.IsNoneObject() || v.IsNoneArray()) {
    return "None";
  }
  if (v.IsObject()) {
    return "an object";
  }
  return "no value";
}

void LogAnswer(const RE::BSScript::IFunction* fn,
               const RE::BSScript::Stack& stack,
               RE::BSScript::IFunction::CallResult result, const Marks& marks)
{
  logger::info("[verb:scripts] {}.{} answered {} to {}{}{} ({}; a binding "
               "outside the game's module, its first {} calls said)",
               fn->GetObjectTypeName().c_str(), fn->GetName().c_str(),
               AnswerText(stack.returnValue),
               marks.answerCaller.empty() ? "an unnamed caller"
                                          : marks.answerCaller,
               marks.answerHandler.empty() ? "" : ".", marks.answerHandler,
               result == RE::BSScript::IFunction::CallResult::kCompleted
                 ? "completed"
                 : "not completed",
               kAnswersSaid);
}

RE::BSScript::IFunction::CallResult NativeCallReplacement(
  RE::BSScript::NF_util::NativeFunctionBase* self,
  const RE::BSTSmartPointer<RE::BSScript::Stack>& stack,
  RE::BSScript::ErrorLogger* logger,
  RE::BSScript::Internal::VirtualMachine* vm, bool arg4)
{
  // the entry stack pointer (the slot of this call's return address, the
  // rsp the attach read from Gum's context), the stranded-level guard's key
  // (PlatformCall.h); the stranded levels go first, so the platform's depth
  // OnCall reads is live
  const auto sp = reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress());
  PlatformCall::PopStrandedCalls(sp);
  const Marks marks = OnCall(self, stack.get());
  if (marks.skip) {
    // the body never runs: the call completes with the row's empty result,
    // or an acting look's answer
    SetEmptyResult(stack->returnValue, marks.result);
    if (marks.swapLook) {
      stack->returnValue.SetBool(marks.lookAnswer);
    }
    if (marks.swapFloat) {
      stack->returnValue.SetFloat(marks.floatAnswer);
    }
    if (marks.resultTrue &&
        marks.result == RE::BSScript::TypeInfo::RawType::kBool) {
      stack->returnValue.SetBool(true);
    }
    return RE::BSScript::IFunction::CallResult::kCompleted;
  }
  // the level is left when the call returns or a C++ exception unwinds
  // through this frame; an unwind that skips it (SEH, longjmp) is the
  // stranded-level guard's
  const PlatformCall::CallLevel level(marks.platform, marks.action, sp);
  const PlayerContext::ScopedFigure figure(
    reinterpret_cast<std::uintptr_t>(marks.conditionFigure));
  const RE::BSScript::IFunction::CallResult result =
    g_nativeCallOriginal(self, stack, logger, vm, arg4);
  // rung 5's return swap: GetPlayer's own result is in returnValue by now
  if (marks.swapReturn &&
      result == RE::BSScript::IFunction::CallResult::kCompleted && stack) {
    SwapReturn(*stack.get(), marks);
  }
  // the count swap: GetItemCount's own answer is in returnValue by now
  if (marks.swapCount &&
      result == RE::BSScript::IFunction::CallResult::kCompleted && stack) {
    SwapCount(*stack.get(), marks);
  }
  // the effect rule: a helper's PlaceAtMe placed its reference by now
  if (marks.placeHelper &&
      result == RE::BSScript::IFunction::CallResult::kCompleted && stack) {
    NoteHelper(*stack.get());
  }
  // the spell channel: a creation placed its reference by now
  if (marks.createdCall &&
      result == RE::BSScript::IFunction::CallResult::kCompleted && stack) {
    NoteCreated(*stack.get(), QueuedCall(*marks.createdCall));
  }
  // another module's native's answer, its first calls
  if (marks.answerLine && stack) {
    LogAnswer(self, *stack.get(), result, marks);
  }
  // the leveled landing: a parked call whose native answered anything but
  // kInProgress (IFunction::CallResult, CommonLibSSE-NG
  // include/RE/I/IFunction.h:34-41: kCompleted 0, kInProgress 2) queued no
  // AddItemFunctor, so it is let go with its line
  if (marks.parked &&
      result != RE::BSScript::IFunction::CallResult::kInProgress && stack) {
    DropParked(stack->stackID, "the native completed with no functor");
  }
  return result;
}

// The acting scope's object compare. A script's property that holds the
// player (a trigger's triggerActor, a PlayerRef) is read inline by the
// interpreter and compared through the VM's comparator
// (Offsets::Hooks::ObjectCompare) with no native call between, so the
// seam's swap of the player for the acting player's figure never reaches
// `akActionRef == triggerActor`: the figure is another object and the
// compare is unequal. Inside a stack joined to a scope that swaps, the
// player's object and that scope's figure compare equal: the original
// answers first, and only its unequal answer on that one pair, both plain
// form handles, becomes equal. The ordering compares never reach here with
// objects, and an array's Find inside the scope finds the figure where the
// player is asked for, as the swap reads it elsewhere.
using ObjectCompareFn = std::int32_t (*)(
  RE::BSScript::Internal::CodeTasklet* tasklet,
  const RE::BSScript::Variable* lhs, const RE::BSScript::Variable* rhs);
ObjectCompareFn g_objectCompareOriginal = nullptr;
std::atomic<std::uint64_t> g_actingCompares{ 0 };

constexpr std::uint32_t kPlayerFormId = 0x14;

std::int32_t ActingObjectCompare(RE::BSScript::Internal::CodeTasklet* tasklet,
                                 const RE::BSScript::Variable* lhs,
                                 const RE::BSScript::Variable* rhs)
{
  const std::int32_t result = g_objectCompareOriginal(tasklet, lhs, rhs);
  if (result == 0 || !ActingScope::Any() || !tasklet || !lhs || !rhs) {
    return result;
  }
  const RE::BSScript::Object* left = ObjectOf(*lhs);
  const RE::BSScript::Object* right = ObjectOf(*rhs);
  if (!left || !right) {
    return result;
  }
  const RE::VMHandle leftHandle = left->GetHandle();
  const RE::VMHandle rightHandle = right->GetHandle();
  if (!IsPlainFormHandle(leftHandle) || !IsPlainFormHandle(rightHandle)) {
    return result;
  }
  const std::uint32_t leftId = FormIdOfHandle(leftHandle);
  const std::uint32_t rightId = FormIdOfHandle(rightHandle);
  if (leftId != kPlayerFormId && rightId != kPlayerFormId) {
    return result;
  }
  const std::uint32_t other = leftId == kPlayerFormId ? rightId : leftId;
  if (other == 0 || other == kPlayerFormId) {
    return result;
  }
  const RE::BSScript::Stack* stack = tasklet->stack;
  const auto scope = ScopeOfStack(stack);
  if (!scope || !ActingScope::Swaps(*scope) || scope->player.figure != other) {
    return result;
  }
  const std::uint64_t n =
    g_actingCompares.fetch_add(1, std::memory_order_relaxed) + 1;
  if (n <= 3 || n % 100 == 0) {
    logger::info("[verb:quests] acting player {:x}: the player and its "
                 "figure {:x} compared equal in stack {} ({} so far)",
                 scope->player.serverId, other, stack->stackID, n);
  }
  return 0;
}
}

void ScriptNatives::Tick()
{
  const uint64_t now = NowMs();
  FlushCensus(now);
  // rung 5: the acting scope's expired entries dropped once a frame, and
  // the quest cause's marks, arms and joined stacks
  ActingScope::Sweep();
  QuestCause::Sweep();
  // the effect rule's helpers past their life; the leveled landing's parked
  // calls no functor closed in time
  Helpers::Sweep(now);
  SweepParked(now);
}

void ScriptNatives::ClearAtLoad()
{
  // the effect rule: a helper's id names the old world's reference; the
  // leveled landing: a parked call's stack id the old world's stack
  Helpers::Clear();
  ClearParked();
  // the spell channel: a created reference's id names the old world's
  Created::Clear();
  // the turns owed to this game's graphs name the old world's objects
  ClearOwed();
}

void ScriptNatives::NotePlatformLatentEnd(const char* cls, const char* fn,
                                          std::uint32_t self, bool ended)
{
  if (!ended || self == 0 ||
      g_owed.size.load(std::memory_order_relaxed) == 0) {
    return;
  }
  std::uint32_t left = 0;
  {
    std::lock_guard<std::mutex> lock(g_owed.m);
    const auto it = g_owed.objects.find(self);
    if (it == g_owed.objects.end()) {
      return;
    }
    // the native answered at once on the object, by its row's own names
    const NativeRow& native = g_natives[it->second.row];
    if (_stricmp(native.cls, cls) != 0 || _stricmp(native.fn, fn) != 0) {
      return;
    }
    left = --it->second.turns;
    if (left == 0) {
      g_owed.objects.erase(it);
      g_owed.size.store(g_owed.objects.size());
    }
  }
  logger::info("[verb:scripts] {}.{} on {:x}: a turn owed to this seat's "
               "graph played to its end, {} more owed",
               cls, fn, self, left);
}

std::uint32_t ScriptNatives::SettleOwedTurns(std::uint32_t object,
                                             std::uint32_t turns)
{
  if (object == 0 || g_owed.size.load(std::memory_order_relaxed) == 0) {
    return 0;
  }
  std::uint32_t before = 0;
  std::uint32_t left = 0;
  {
    std::lock_guard<std::mutex> lock(g_owed.m);
    const auto it = g_owed.objects.find(object);
    if (it == g_owed.objects.end()) {
      return 0;
    }
    before = it->second.turns;
    left = OwnedObject::OwedAfter(before, turns);
    it->second.turns = left;
    if (left == 0) {
      g_owed.objects.erase(it);
      g_owed.size.store(g_owed.objects.size());
    }
  }
  logger::info("[verb:scripts] {:x}: {} of the {} turn(s) owed to this "
               "seat's graph settled with no play, {} more owed",
               object, before - left, before, left);
  return left;
}

void ScriptNatives::ForgetOwedTurns(std::uint32_t cell)
{
  if (g_owed.size.load(std::memory_order_relaxed) == 0) {
    return;
  }
  std::size_t gone = 0;
  {
    std::lock_guard<std::mutex> lock(g_owed.m);
    for (auto it = g_owed.objects.begin(); it != g_owed.objects.end();) {
      if (it->second.cell == cell) {
        it = g_owed.objects.erase(it);
        ++gone;
      } else {
        ++it;
      }
    }
    g_owed.size.store(g_owed.objects.size());
  }
  if (gone > 0) {
    logger::info("[verb:scripts] the turns owed to this seat's graph on {} "
                 "object(s) of cell {:x} dropped: the cell is released",
                 gone, cell);
  }
}

ScriptNatives::FunctorWindow::FunctorWindow(std::uint32_t stackId)
  : stackId_(stackId)
  , saved_(t_functorStack)
{
  t_functorStack = stackId;
}

ScriptNatives::FunctorWindow::~FunctorWindow()
{
  // the close inside the functor's own extent, on its own thread; nothing
  // leaves a destructor that runs inside the engine's call
  try {
    if (stackId_ != 0) {
      CloseParked(stackId_);
    }
  } catch (...) {
  }
  t_functorStack = saved_;
}

void ScriptNatives::NoteContainerChange(std::uint32_t oldContainer,
                                        std::uint32_t newContainer,
                                        std::uint32_t base, std::int32_t count)
{
  const RE::VMStackID stackId = t_functorStack;
  if (stackId == 0) {
    return;
  }
  // inside the engine's event dispatch: nothing leaves it
  try {
    NoteLanding(stackId, oldContainer, newContainer, base, count);
  } catch (...) {
  }
}

void ScriptNatives::FlushAheadOnUpdate()
{
  {
    std::lock_guard<std::mutex> lock(g_batchMutex);
    if (g_batch.empty()) {
      return;
    }
  }
  // the batch's flush on the update's queue, ahead of the task the caller
  // adds next; the tick's flush already scheduled finds the batch empty (or
  // carries a call queued after this one) and FlushBatch lowers the flag, so
  // the next call schedules its own as before
  SkyrimPlatform::GetSingleton()->AddUpdateTask(
    [](Napi::Env env) { FlushBatch(env); });
}

bool ScriptNatives::InScriptAction()
{
  return PlatformCall::InAction();
}

void ScriptNatives::SetTouchesEnabled(bool enabled)
{
  g_touchesEnabled.store(enabled, std::memory_order_relaxed);
}

bool ScriptNatives::TouchesEnabled()
{
  return g_touchesEnabled.load(std::memory_order_relaxed);
}

void ScriptNatives::SetTriggerLook(bool on)
{
  g_triggerLook.store(on, std::memory_order_relaxed);
}

bool ScriptNatives::TriggerLook()
{
  return g_triggerLook.load(std::memory_order_relaxed);
}

void ScriptNatives::CountPlatformCall(const RE::BSScript::IFunction* fn)
{
  if (!g_tableReady.load(std::memory_order_acquire)) {
    return;
  }
  const auto it = g_rowOf.find(fn);
  if (it == g_rowOf.end()) {
    return;
  }
  // a staged row's platform call is its summary's (ADR-073 step 4's S5, H2)
  if (g_rows[it->second].staged) {
    CountStagedPlain(it->second, kStagedPlatform);
    return;
  }
  Count(it->second, kCountPlatform);
}

void ScriptNatives::InstallHooks()
{
  // the VM's bindings as Hooks.cpp recorded them (class, name, IFunction*,
  // module base, the callback's offset, the long-signature mark); a row
  // binds the game's own module's native (SKSE's natives are not scripts'
  // consequences here), except a row the game's module binds nothing of its
  // name for, which binds the VM's latest other binding of it: rung 5's
  // Actor.ChangeHeadPart, SKSE's, the one table row the game
  // does not hold. The code assumes SKSE's native reaches this seam's hook,
  // its IFunction::Call running the game's NativeFunctionBase::Call body
  // (104651) as CommonLib's own does (src/RE/N/NativeFunctionBase.cpp:
  // 106-112), its frame read as a game native's and its latency at
  // NativeFunctionBase's _isLatent (include/RE/N/NativeFunctionBase.h:69);
  // the census's Actor.ChangeHeadPart row counting a call reads it, and the
  // latest binding being the one the VM dispatches is part of it
  const auto gameBase = REL::Module::get().base();
  const auto bound = Hooks::GetBoundNatives();
  // the table (LoadRows): each row's IFunction, the `this` of its
  // every dispatch, found by class and name without case (Papyrus's rule;
  // the platform's dump spells Game.GetPlayer "getplayer") and read once,
  // all of it before the dispatch is replaced below
  const bool tabled = LoadRows();
  // the bindings by class and name without case, read once (ADR-073 step
  // 4's S5: a table of every native, so no row walks the bindings): each
  // name's first binding in the game's module, and its latest outside it
  struct Binding
  {
    const RE::BSScript::IFunction* game = nullptr;
    const RE::BSScript::IFunction* other = nullptr;
    std::uintptr_t otherBase = 0;
  };
  std::unordered_map<std::string, Binding> byName;
  byName.reserve(bound.size());
  for (const auto& [cls, name, func, moduleBase, offset, longSig] : bound) {
    Binding& binding = byName[LowerName(cls, name)];
    if (moduleBase == gameBase) {
      if (!binding.game) {
        binding.game = func;
      }
    } else {
      binding.other = func;
      binding.otherBase = moduleBase;
    }
  }
  // the live rows the bound line counts against: the table's rows not
  // staged, none when LoadRows
  // refused the table
  size_t liveRows = 0;
  for (size_t row = 0; tabled && row < kRowCount; ++row) {
    liveRows += g_natives[row].columns.staged == 0 ? 1 : 0;
  }
  // the install check's counts (ADR-073 step 4's S5): a staged row is never
  // a line of its own (H2), only counted here
  InstallCounts counts;
  for (size_t row = 0; tabled && row < kRowCount; ++row) {
    const NativeRow& native = g_natives[row];
    const bool staged = native.columns.staged != 0;
    const auto found = byName.find(LowerName(native.cls, native.fn));
    const RE::BSScript::IFunction* function =
      found != byName.end() ? found->second.game : nullptr;
    const bool fromOther =
      !function && found != byName.end() && found->second.other;
    if (fromOther) {
      function = found->second.other;
      if (staged) {
        ++counts.stagedOther;
      } else {
        logger::info("[verb:scripts] table row {}.{}: no binding in the "
                     "game's module; bound from its binding outside it "
                     "(allocation base {:x}), the VM's latest of its name "
                     "(assumed)",
                     native.cls, native.fn, found->second.otherBase);
      }
    }
    if (!function) {
      if (staged) {
        ++counts.stagedUnbound;
      } else {
        logger::warn("[verb:scripts] table row {}.{} is not among the VM's "
                     "bindings; never judged",
                     native.cls, native.fn);
      }
      continue;
    }
    if (!g_rowOf.emplace(function, row).second) {
      if (staged) {
        ++counts.stagedShared;
      } else {
        logger::warn("[verb:scripts] table row {}.{} binds a function "
                     "another row holds; the first row judges it",
                     native.cls, native.fn);
      }
      continue;
    }
    ReadRow(row, function);
    const RowInfo& info = g_rows[row];
    if (const char* mismatch = InstallMismatch(native.columns, info)) {
      ++(std::string_view(mismatch) == "latency" ? counts.latency
                                                 : counts.parameters);
      if (counts.first.empty()) {
        counts.first =
          fmt::format("{}.{}'s {}", native.cls, native.fn, mismatch);
      }
      if (!staged) {
        logger::warn("[verb:scripts] table row {}.{}: the VM's binding "
                     "differs in its {} (FunctionsDump.txt against the "
                     "IFunction; the binding's own shape judges the seat)",
                     native.cls, native.fn, mismatch);
      }
    }
    if (staged) {
      ++counts.staged;
      continue;
    }
    ++counts.live;
    logger::info("[verb:scripts] table row {}.{}: {} parameter(s), {}{}{}, "
                 "relay {}",
                 native.cls, native.fn, info.params,
                 info.latent ? "latent" : "not latent",
                 info.relayable ? "" : ", unrelayable (an array parameter)",
                 CrossingNote(info), native.relay);
    // the skip and step 5a's sceneStart, by the scene-start hook's rows
    if (info.sceneStart) {
      logger::info("[verb:quests] {}.{} bound: inside a scope rooted at a "
                   "relay its call is skipped, the stage's cause seat "
                   "starting the scene (ADR-073); any other call runs "
                   "and raises sceneStart as this seat's own start (step "
                   "5a)",
                   native.cls, native.fn);
    }
  }
  // the live rows bound of the live rows the table holds (a staged row is
  // the install check's count, never this line's: one staged native the VM
  // lacks leaves it whole)
  logger::info("[verb:scripts] {} of {} table rows bound (wire-rules "
               "natives_table.rs through skymp_wire.h; "
               "the live rows, the {} staged ones in the install check)",
               counts.live, liveRows, tabled ? kRowCount - liveRows : 0);
  // the census slot (G2): every binding no row claims, by where it was bound
  for (const auto& [cls, name, func, moduleBase, offset, longSig] : bound) {
    if (!func || g_rowOf.count(func) != 0) {
      continue;
    }
    const std::uint8_t kind =
      moduleBase == gameBase ? kNoRowGame : kNoRowOther;
    if (g_unclaimed.emplace(func, kind).second) {
      ++(kind == kNoRowGame ? counts.unclaimedGame : counts.unclaimedOther);
    }
    if (kind == kNoRowOther) {
      g_answersSaid.try_emplace(func);
    }
  }
  // the install check's one line (ADR-073 step 4's S5)
  logger::info(
    "[verb:scripts] install check: {} live and {} staged row(s) bound ({} "
    "staged row(s) unbound, {} bound outside the game's module, {} sharing "
    "another row's function); {} latency and {} parameter mismatch(es) "
    "against the VM's bindings{}; {} binding(s) in the game's module and {} "
    "outside it no row claims, each kind named at its first call and "
    "counted (ADR-073 step 4's S5)",
    counts.live, counts.staged, counts.stagedUnbound, counts.stagedOther,
    counts.stagedShared, counts.latency, counts.parameters,
    counts.first.empty() ? std::string()
                         : fmt::format(" (the first {})", counts.first),
    counts.unclaimedGame, counts.unclaimedOther);
  // ADR-068: the trap family the gate and this seam read, named
  // once per process beside the table it extends (TrapFamily.h)
  TrapFamily::LogReady();
  // the lever, read before the replacement can ask it; under recorded the
  // line names the latent record rows it skips, by the bound rows' latency
  g_nonOwnerSkip = ReadNonOwnerSkip();
  std::string skipping = "every body runs";
  if (g_nonOwnerSkip == NonOwnerSkip::NonLatent) {
    skipping = "a non-owned state row's non-latent body is skipped, its "
               "row's empty result returned";
  } else if (g_nonOwnerSkip == NonOwnerSkip::Recorded) {
    std::string latentRecords;
    for (size_t row = 0; row < kRowCount; ++row) {
      if (g_rows[row].fn && g_rows[row].latent &&
          g_rows[row].record != RecordRow::None) {
        latentRecords +=
          fmt::format("{}{}.{}", latentRecords.empty() ? "" : ", ",
                      g_natives[row].cls, g_natives[row].fn);
      }
    }
    skipping = fmt::format(
      "a non-owned state row's non-latent body is skipped, and a non-owned "
      "record row's latent one ({}), each answered completed with its row's "
      "empty result",
      latentRecords.empty() ? std::string("none bound") : latentRecords);
  }
  logger::info("[verb:scripts] scriptNonOwnerSkip {}: {}",
               LeverName(g_nonOwnerSkip), skipping);
  // the effect rule's switch, read beside the lever; since
  // the Undead FX build it carries an actor's look inside an effect this
  // seat's own player cast as well
  g_createdChannel = ClientSwitchOn("scriptCreatedChannel");
  logger::info("[verb:scripts] scriptCreatedChannel {}: {}",
               g_createdChannel ? "on" : "off",
               g_createdChannel
                 ? "a spell's PlaceAtMe on this seat's own player and every "
                   "call on what it placed are reported as the creator's "
                   "(ADR-073 decision 13)"
                 : "a spell's placement stays on this seat, as before");
  g_effectHelpers = ClientSwitchOn("scriptEffectHelpers");
  if (g_effectHelpers) {
    logger::info("[verb:scripts] scriptEffectHelpers on: a PlaceAtMe of an "
                 "activator, a static or a light inside this seat's own "
                 "player's effect runs whatever its subject's owner, and what "
                 "it places is this seat's local helper; an actor's look "
                 "inside an effect this seat's player cast is this seat's");
  } else {
    logger::info("[verb:scripts] scriptEffectHelpers off: a PlaceAtMe or an "
                 "actor's look inside this seat's own player's effect is "
                 "judged by its subject's owner, as every call is");
  }
  // the Undead FX build: the Papyrus event gate's owner rule (FridaHooks.cpp
  // OnSendEventEnter), its switch read here
  // with the seam's by the one reader, before the game's scripts run
  const bool ownerEvents = ClientSwitchOn("scriptOwnerEvents");
  Frida::SetScriptOwnerEvents(ownerEvents);
  if (ownerEvents) {
    logger::info("[verb:papyrus-events] scriptOwnerEvents on: an event to a "
                 "quest's reference alias passes on the seat that owns its "
                 "reference (an item's OnContainerChanged, the new "
                 "container's owner), one to an effect on an actor that is "
                 "not the player on the seat that simulates it, each "
                 "tallied as \"owner rule tally\"");
  } else {
    logger::info("[verb:papyrus-events] scriptOwnerEvents off: the owner "
                 "rule asks nothing, and an alias's or an actor's effect's "
                 "events keep the block's rules");
  }
  // the leveled landing's switch, read beside the lever,
  // and the AddItemFunctor hook Hooks::Install wrote at the plugin's load,
  // named in one line: the vtable CommonLibSSE-NG's
  // include/RE/Offsets_VTABLE.h:4616 names (AE id 218372, `just addr
  // 218372` on 1.6.1170), its slot 01 (include/RE/D/DelayFunctor.h:35), and
  // what the slot held before the write (Hooks::AddItemFunctorSlotWas)
  g_leveledLandings = ClientSwitchOn("scriptLeveledLandings");
  if (g_leveledLandings) {
    const auto [slotBase, slotOffset] = Hooks::AddItemFunctorSlotWas();
    std::string held = "nothing: not hooked";
    if (slotBase == gameBase) {
      held = fmt::format("the game's module +{:x}", slotOffset);
    } else if (slotBase != 0 || slotOffset != 0) {
      held = fmt::format("allocation base {:x} +{:x}", slotBase, slotOffset);
    }
    logger::info("[verb:scripts] AddItemFunctor's operator() hooked "
                 "(CommonLibSSE-NG VTABLE_SkyrimScript____AddItemFunctor slot "
                 "01, AE id 218372; the slot held {}): a leveled AddItem on "
                 "the seat's own player is reported with its roll",
                 held);
  } else {
    logger::info("[verb:scripts] scriptLeveledLandings off: a leveled AddItem "
                 "on the seat's own player crosses without its roll");
  }
  // ADR-073 decision 9 (step 1's first commit): the Papyrus
  // event gate's everyone pass (FridaHooks.cpp OnSendEventEnter), its switch
  // read here with the seam's by the one reader, off unless true, before the
  // game's scripts run; named in one line either way
  const bool everyoneEvents = ClientSwitchOnIfTrue("scriptEveryoneEvents");
  Frida::SetScriptEveryoneEvents(everyoneEvents);
  logger::info(
    "[verb:papyrus-events] scriptEveryoneEvents {}: {}",
    everyoneEvents ? "on" : "off",
    everyoneEvents
      ? "an event to a quest's or an alias's scripts passes on every seat "
        "whose engine raises it, counted as everyone (ADR-073 decision 9)"
      : "a quest's and an alias's events keep the gate's rules as before");
  g_tableReady.store(true, std::memory_order_release);
  // the dispatch replaced, once the table's map and the lever are complete,
  // so it never reads either being written
  const auto callAddress = Offsets::Hooks::NativeFunctionCall.address();
  if (Frida::HookHandler::GetSingleton()->Replace(
        callAddress, reinterpret_cast<void*>(&NativeCallReplacement),
        reinterpret_cast<void**>(&g_nativeCallOriginal))) {
    logger::info("[verb:scripts] native dispatch replaced: "
                 "NativeFunctionBase::Call at +{:x} (Address Library 104651), "
                 "{} table row(s) judged from the frame and {} staged row(s) "
                 "counted, the platform's latent calls marked on the VM's "
                 "thread",
                 callAddress - gameBase, counts.live, counts.staged);
  } else {
    logger::error("[verb:scripts] NativeFunctionBase::Call at +{:x}: Gum "
                  "refused the replacement; no table row is judged and "
                  "every body runs",
                  callAddress - gameBase);
  }
  // the acting scope's object compare, AE only as its id
  if (REL::Module::IsAE()) {
    const auto compareAddress = Offsets::Hooks::ObjectCompare.address();
    if (Frida::HookHandler::GetSingleton()->Replace(
          compareAddress, reinterpret_cast<void*>(&ActingObjectCompare),
          reinterpret_cast<void**>(&g_objectCompareOriginal))) {
      logger::info("[verb:quests] the VM's object compare replaced at +{:x} "
                   "(Address Library 105220): inside an acting scope's "
                   "stack the player and the scope's figure compare equal",
                   compareAddress - gameBase);
    } else {
      logger::error("[verb:quests] the VM's object compare at +{:x}: Gum "
                    "refused the replacement; a property holding the player "
                    "still compares unequal to an acting player's figure",
                    compareAddress - gameBase);
    }
  }
}

namespace {
// the Reset row's index (ObjectReference.Reset, a live record row keeping
// an owner's reset of its reference), kRowCount when the table binds none
std::size_t g_resetRow = kRowCount;

// the engine's reset event, sent by the reset pass's visitor (19286) for
// each reference it reset (19365, through ScriptEventSourceHolder's reset
// source, ScriptEventSourceHolder.h:98): a reference this game owns for the
// record, of a kind whose reset a server record follows (ResetPass.h), is
// queued as its owner's ObjectReference.Reset in this frame's batch, its
// caller the reset pass, so the server returns its record to the reset
// (ADR-095 decisions 1 and 4). The platform's own "reset" event
// (EventHandler.cpp) stays off: its sink answers kStop, which would end the
// event for every sink after it, the VM's OnReset among them. Filtered here,
// so nothing crosses for the pass's other references
// the trees and flora a pass reset with their 3D standing, whose harvested
// look is put back on the main thread once the pass is done
// (ResetPass::ReappliesLook): one task for each batch, each reference taken
// again by its handle, so one unloaded since is passed over
std::mutex g_lookMutex;
std::vector<RE::ObjectRefHandle> g_lookPending;

using HarvestLookFn = void (*)(RE::TESObjectREFR*, RE::NiAVObject*);

void QueueLookReapply(RE::TESObjectREFR* a_ref)
{
  auto* tasks = SKSE::GetTaskInterface();
  if (!tasks) {
    return;
  }
  bool first = false;
  {
    std::lock_guard<std::mutex> lock(g_lookMutex);
    first = g_lookPending.empty();
    g_lookPending.push_back(a_ref->GetHandle());
  }
  if (!first) {
    return;
  }
  tasks->AddTask([]() {
    std::vector<RE::ObjectRefHandle> batch;
    {
      std::lock_guard<std::mutex> lock(g_lookMutex);
      batch.swap(g_lookPending);
    }
    REL::Relocation<HarvestLookFn> harvestLook{
      Offsets::CellReset::HarvestLook
    };
    std::size_t put = 0;
    for (const auto& handle : batch) {
      const auto ref = handle.get();
      auto* root = ref ? ref->Get3D() : nullptr;
      if (!root) {
        continue;
      }
      harvestLook(ref.get(), root);
      ++put;
    }
    logger::info("[verb:cell-reset] harvested look put back on {} of {} "
                 "reset tree(s) and flora with 3D",
                 put, batch.size());
  });
}

class ResetPassSink final : public RE::BSTEventSink<RE::TESResetEvent>
{
public:
  static ResetPassSink* GetSingleton()
  {
    static ResetPassSink sink;
    return &sink;
  }

  RE::BSEventNotifyControl ProcessEvent(
    const RE::TESResetEvent* a_event,
    RE::BSTEventSource<RE::TESResetEvent>*) override
  {
    RE::TESObjectREFR* ref = a_event ? a_event->object.get() : nullptr;
    const RE::TESBoundObject* base = ref ? ref->GetBaseObject() : nullptr;
    // a game-file reference alone: a created one (0xff000000 and up) is a
    // mirror of a server copy, whose record is the server's own
    if (!base || ref->formID >= 0xff000000) {
      return RE::BSEventNotifyControl::kContinue;
    }
    const auto baseFormType = static_cast<std::uint8_t>(base->GetFormType());
    if (ResetPass::ReappliesLook(baseFormType, ref->Get3D() != nullptr)) {
      QueueLookReapply(ref);
    }
    if (g_resetRow >= kRowCount) {
      return RE::BSEventNotifyControl::kContinue;
    }
    ResetPass::Reached reached;
    reached.baseFormType = baseFormType;
    reached.actor = ref->GetFormType() == RE::FormType::ActorCharacter;
    if (const auto* light = base->As<RE::TESObjectLIGH>()) {
      reached.carriedLight = light->CanBeCarried();
    }
    reached.ownedForRecord =
      OwnedForRecord(ref, reached.actor) || InPrisonersJail(ref);
    // the attached scripts counted only for a reference the kinds leave out
    // (the VM's lock is taken once per such reference)
    if (reached.ownedForRecord && !reached.actor &&
        !ResetPass::RecordedKind(reached.baseFormType, reached.carriedLight)) {
      reached.scripted = ScriptState::ScriptsOn(ref) != 0;
    }
    if (!ResetPass::Queues(reached)) {
      return RE::BSEventNotifyControl::kContinue;
    }
    const RowInfo& info = g_rows[g_resetRow];
    QueuedCall call;
    call.row = g_resetRow;
    call.self = ref->formID;
    call.latent = info.latent;
    // its one parameter, the target to move to, unread (Null)
    call.argCount = info.params;
    call.caller = "ResetPass";
    call.handler = "Reset";
    QueueCall(std::move(call));
    return RE::BSEventNotifyControl::kContinue;
  }
};
}

void ScriptNatives::InstallResetPassSink()
{
  for (std::size_t row = 0; row < kRowCount; ++row) {
    if (g_rows[row].fn && g_rows[row].record == RecordRow::Reset &&
        !std::strcmp(g_natives[row].cls, "ObjectReference") &&
        !std::strcmp(g_natives[row].fn, "Reset")) {
      g_resetRow = row;
    }
  }
  auto* holder = RE::ScriptEventSourceHolder::GetSingleton();
  if (!holder || g_resetRow >= kRowCount) {
    logger::error("[verb:cell-reset] no reset pass sink: {}",
                  holder
                    ? "the table binds no Reset row keeping a reference's "
                      "reset"
                    : "no script event source holder");
    return;
  }
  holder->AddEventSink<RE::TESResetEvent>(ResetPassSink::GetSingleton());
  logger::info("[verb:cell-reset] reset pass sink installed: a reset "
               "reference this game owns, of a kind a record follows, is "
               "queued as its owner's Reset");
}
