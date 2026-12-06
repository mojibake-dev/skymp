#pragma once

#include <RE/B/BSCoreTypes.h>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace RE {
class TESObjectREFR;
}

// ADR-068 rung 3 (the script record) and its
// amendment A:
// a world object's Papyrus script state read on its owner,
// written over a new owner's or a late joiner's copy, and the engine's
// lifecycle events raised to it again once written. Three TESModPlatform
// natives (PapyrusTESModPlatform.cpp; declared in TESModPlatform.psc and the
// committed .pex), a fourth over the third's mechanism for a relayed trigger
// entry (SendTriggerEvent, ADR-068), and two sets the Papyrus event
// gate reads (FridaHooks.cpp OnSendEventEnter): the references whose served
// record waits for its apply (setScriptRecordPending, PuppetApi.cpp) and the
// lifecycle events the engine served per handle since the last load. The
// engine facts are ADR-065's Papyrus state read, Q1 to Q4
// (the VM's per-object layout, FindBoundObject, the engine's own save and
// load, the event gate) and one traced fact (
// an object's variables are positional,
// parent-first, their count its type chain's total); every engine claim
// CommonLibSSE-NG does not state is an assumption ScriptState.cpp lists.
// Each native runs inside
// TESModPlatform.Add's Call on the OnUpdate thread (callNative's direct path,
// SkyrimPlatform.cpp RunInIOContext), and no C++ exception leaves one: past
// Add, a throw would freeze the seat (ChangeForm.cpp's note on the public
// natives).
namespace ScriptState {

// SerializeScriptState(refr): the reference's attached scripts as the record
// carries them, read under the VM's attachedScriptsLock, then its
// runningStacksLock (VirtualMachine.h:219, :210), the engine's own SaveGame
// order. A JSON object as a string:
//   { formId, quiescent: true, fnv1a (u32: FNV-1a 32 over the dump of
//     `scripts` with every `names` removed), seatLocal (the object values
//     written as None for having no portable handle), scripts: [{ type,
//     state, flags (Object::Save's byte: 0x01 constructed, 0x02 valid, 0x04
//     a lock holder, 0x08 initialized, 0x10 the lock pointer's flag bit),
//     names (the variables' names, for the lab), vars: [{ k (the value's
//     folded type: 0 None, 1 object, 2 string, 3 int, 4 float, 5 bool, 10 to
//     15 an array), then i, f, b or s for 2 to 5, o for an object ({ kind,
//     mid, form, type }; absent for a typed None), elem (an object array's
//     element class) and a (the elements, each { k, i|f|b|s|o }; absent for
//     a None array) }] }] },
// or, when a stack is on the object or it is locked or not initialized,
//   { formId, quiescent: false, busy: "stack 4711 state 3 in
//     defaultPuzzlePillarScript.RotatePillarToState" },
// or "" (JS null) when refused, the reason logged as `[verb:scripts]
// SerializeScriptState refused <id>: <reason>`: no reference, an actor, a
// runtime reference (0xff000000 and up), a trap family reference, no
// attached script, a class chain not linked, a non-finite float, a string
// past 1024 bytes or not UTF-8, a name past 128, an array past 128 elements,
// more than 16 scripts or 512 variables, an answer over 160 KiB.
std::string Serialize(RE::TESObjectREFR* refr);

// ApplyScriptState(refr, scriptsJson): a served record's scripts written over
// this seat's copies under the same two locks, held across the checks and
// every write. scriptsJson is the record's scripts as a JSON array, [{ type,
// state, vars }] in Serialize's shapes (names and flags ignored); an object
// carrying a `scripts` array is read the same way. Each script is matched to
// the attached object of exactly its type (the engine loader's exact match),
// its variable count checked against the chain's total, each
// value's kind against the declared type, its state against the chain's
// states, all before any of its writes; a script failing a check is refused
// whole and the others still apply. The answer, a JSON object as a string:
//   { formId, applied (true: the record's scripts were written under the
//     locks, any one its own checks refused named in scripts), retry (with
//     applied false: true for a moment's refusal, a stack on an object, a
//     lock held, an object not initialized, no script bound yet; false for
//     a record that cannot apply here), reason, scripts: [{ type, applied,
//     reason, vars }], resolved (object values found or kept), none (object
//     values written as None: the record's own, unresolved ones), unresolved,
//     seatLocal (handles of kind 1 or 2 written as None),
//     stacksOnObject (stacks on the objects walked after the writes, still
//     under the locks: 0 expected), holdUs (the locks' hold), blanked (the
//     names the gate blanked for the reference since its pending mark was
//     set), fnvAfter (Serialize's fnv1a of this seat's scripts after the
//     writes, the new owner's baseline) }; a refusal carries formId,
//     applied false, retry, reason and blanked.
// An applied record lifts the reference's pending mark and takes its
// blanked names with it; a refusal keeps both (skymp5-client retries, and
// its give-up lifts the mark).
std::string Apply(RE::TESObjectREFR* refr, std::string_view scriptsJson);

// SendScriptEvent(refr, name, unseenOnly): a lifecycle event (OnCellAttach,
// OnLoad or OnCellLoad, the three the seen set knows, each with no
// argument) sent to the reference's scripts and relayed to its aliases, as
// the engine's own sinks raise it (adr065 Q4: SendEvent, then
// SkyrimVM::RelayEvent, with a ZeroFunctionArguments), under the platform's
// mark; with unseenOnly, not when the engine served that event to the handle
// since the last load. A JSON object as a string: { formId, event, sent,
// scripts (the attached scripts it was sent to), seen (true when unseenOnly
// skipped it), reason }.
std::string Send(RE::TESObjectREFR* refr, std::string_view name,
                 bool unseenOnly);

// SendTriggerEvent(trigger, name, actionRef): ADR-068
// (trigger relay): a guest's
// entry into a world trigger, relayed to the cell's host, played there.
// OnTriggerEnter or OnTriggerLeave (without case) sent to the trigger's
// scripts and relayed to its aliases with actionRef as the event's one
// argument, akActionRef: Send's mechanism with CommonLibSSE-NG's
// one-object FunctionArguments in place of the ZeroFunctionArguments, under
// the platform's mark (the gate's platform pass takes it on this thread,
// before the gate's presser rule reads any argument). A JSON object as a
// string: { formId, event, sent, scripts (the attached scripts it was sent
// to), reason }; refused for a name that is no trigger event, a None
// actionRef, an actor trigger and a reference with no attached script. Since
// rung 5, when the client's entry request (setActingPlayer with stage -3)
// names this presser as the acting player's figure, the trigger's acting scope
// (ActingScope.h) is armed before the send, so the handler reads
// Game.GetPlayer() as the figure; no other presser arms it.
std::string SendTrigger(RE::TESObjectREFR* refr, std::string_view name,
                        RE::TESObjectREFR* actionRef);

// ArmActivation(refr, actionRef) (a Sanctum
// door): a guest's
// press of a scripted reference, relayed to the cell's host, runs there for
// the guest. When the client's activation request (setActingPlayer with stage
// -4) names this presser as the acting player's figure, the reference's acting
// scope (ActingScope.h) is armed for its own attached scripts, so the
// OnActivate the client's activate call raises next reads Game.GetPlayer() as
// the figure; no other presser arms it, and the activate stays the client's.
// A JSON object as a string: { formId, armed, scripts, items (the count of
// the record's items the request carried), reason }; refused
// for a None reference or actionRef, an actor and a reference with no
// attached script
std::string ArmActivation(RE::TESObjectREFR* refr,
                          RE::TESObjectREFR* actionRef);

// the scripts attached to a reference, counted under the VM's
// attachedScriptsLock as ArmActivation counts them; 0 for none, a None
// reference or no VM. Its own alone: an arm's cap is ArmCapOn's
std::uint32_t ScriptsOn(RE::TESObjectREFR* refr);

// how many stacks an acting scope's arm on the reference admits: its own
// attached scripts and those of the quest aliases it fills
// (ScopeArm::JoinCap), 0 when it has no attached script of its own
std::uint32_t ArmCapOn(RE::TESObjectREFR* refr);

// SendObjectEvent(refr, event, actionRef, source, projectile, count, flags):
// the one script channel's events. An act another seat made on a reference
// this seat owns, sent to the reference's scripts alone and relayed to its
// aliases, never the engine's default processing, with actionRef as the
// actor the event names: 1 OnActivate(akActionRef); 2 OnHit(akAggressor,
// akSource, akProjectile, abPowerAttack, abSneakAttack, abBashAttack,
// abHitBlocked) by flags 1, 2, 4 and 8; 3 OnItemAdded(akBaseItem,
// aiItemCount, None, akSourceContainer); 4 OnItemRemoved(akBaseItem,
// aiItemCount, None, akDestContainer); 5 OnMagicEffectApply(akCaster,
// akEffect). The client's activation request (setActingPlayer with stage
// -4) naming this actionRef as the acting player's figure arms the
// reference's acting scope first, as ArmActivation does. A JSON object as a
// string: { formId, event, sent, scripts, armed, reason }; refused for a
// None reference or actionRef, an actor, an unknown event, an item event
// with no item or a count below 1, an effect's apply with no effect, and a
// reference with no attached script
std::string SendObjectEvent(RE::TESObjectREFR* refr, std::int32_t event,
                            RE::TESObjectREFR* actionRef, RE::TESForm* source,
                            RE::TESForm* projectile, std::int32_t count,
                            std::int32_t flags);

// SendHeardAnimation(refr, source, name): the channel's sixth event,
// OnAnimationEvent(akSource, asEventName), sent as SendObjectEvent sends the
// others: an animation event another player's own game heard from its
// player's graph, which this game's script on `refr` registered for on that
// player's figure, `source`. The same answer, refusals and acting scope; an
// empty name is refused
std::string SendHeardAnimation(RE::TESObjectREFR* refr,
                               RE::TESObjectREFR* source,
                               std::string_view name);

// ADR-068 rung 5 (every seat reports a listed condition-read variable it
// changes; a marked quest's scalar variables kept per player as
// ScriptVariables 81's own entries): script variables read and written by
// name, under attachedScriptsLock (VirtualMachine.h:219).
// ReadScriptVariables(keysJson): keysJson a JSON array of keys (an object
// carrying a `keys` array read the same way), at most 256, each { form (a
// QUST's or a reference's id, below 0xff000000), script (a class among the
// form's attached scripts' chains: the object of exactly that class, else
// one extending it), var (the variable as compiled: an auto property's
// "::Name_var", a plain variable's name), own? }, names without case. The
// answer, a JSON array in the keys' order: { form, script, var, k, i|f|b }
// for a value read (k 3 int, 4 float, 5 bool, the wire's kinds; the
// variable's declared kind and its value's), { form, script, var, reason }
// for a refused key, each with the key's own echoed; "[]" for a call that
// is no such array, the reason logged. The var names "<OnUpdateGameTime>"
// and "<OnUpdateGameTime:repeat>" read the form's queued OnUpdateGameTime
// registration (ReadGameTimeRegistration) as k 4: the game hours until it
// fires, and a repeat's interval (0 for a single update).
std::string ReadVariables(std::string_view keysJson);

// WriteScriptVariables(entriesJson): entriesJson a JSON array of entries
// (an object carrying an `entries` array read the same way), at most 256,
// each a key with k (3, 4 or 5) and exactly its payload (i, f or b, as the
// script record's values), written through Variable's setters (Variable.h:
// 71-79) into the variable found as ReadScriptVariables finds it, refused
// for a kind other than the variable's declared one and for the two
// registration names (registered again through Form.RegisterForUpdateGameTime
// or RegisterForSingleUpdateGameTime). The answer, a JSON array in the
// entries' order: { form, script, var, written, reason? }; "[]" for a call
// that is no such array, the reason logged.
std::string WriteVariables(std::string_view entriesJson);

// ADR-068 rung 5 (a vampire's script state kept per player, its
// game-time
// registration re-issued at login): the OnUpdateGameTime registration the VM
// queued for a VM handle (a script's Form.RegisterForUpdateGameTime or
// RegisterForSingleUpdateGameTime on a quest or a reference), read so a
// relaunched seat can register it again. Read on the calling thread under
// SkyrimVM's own locks, no VM call
struct GameTimeRegistration
{
  // RegisterForUpdateGameTime's (true) or the single update's
  bool repeat = false;
  // the game hours until it fires, and a repeat's interval (0 for a single)
  float hoursLeft = 0.f;
  float intervalHours = 0.f;
  // the fields as read (UpdateDataEvent's updateTime and timeToSendEvent,
  // SkyrimVM's currentVMDaysPassed), for the lab's line
  std::uint32_t updateTime = 0;
  std::uint32_t timeToSendEvent = 0;
  std::uint32_t daysPassed = 0;
};
// false, with the reason, when none is queued for the handle, or on a
// runtime whose SkyrimVM layout past `impl` CommonLib's header does not give
// (1.7.x, the fork's overlay patch 07); the soonest one when several are
bool ReadGameTimeRegistration(RE::VMHandle handle, GameTimeRegistration& out,
                              std::string& why);

// the references whose served script record waits for its apply, by form id
// (setScriptRecordPending: skymp5-client's ScriptStateService raises it for
// a record that carries its view and lowers it when it gives the record up,
// through releaseScriptRecordPending, which hands back the names blanked; an
// applied record lowers it too). Hosted.h's idiom: mutex-guarded,
// the size kept for a read with no lock. The gate blanks OnLoad and
// OnCellLoad to a pending reference and keeps the names it blanked for the
// apply's answer
namespace Pending {
bool Is(std::uint32_t formId);
// a raise keeps the names a pending mark already holds; a fresh mark starts
// with none; a lowering drops the mark and its names (Release hands them
// back)
void Set(std::uint32_t formId, bool pending);
// releaseScriptRecordPending's table operation: the mark lowered and the
// names the gate blanked while it was up answered as a JSON array of
// strings, "[]" when none or when no mark was up; no game or VM call
std::string Release(std::uint32_t formId);
std::size_t Count();
// any reference in the set, one atomic read: the gate asks it first
bool Any();
// OnLoad or OnCellLoad, without case: the two names the gate blanks
bool IsBlankedName(const char* eventName);
// the gate blanked `eventName` to the pending reference
void NoteBlanked(std::uint32_t formId, const char* eventName);
}

// the lifecycle events the engine served per VM handle (OnCellAttach, OnLoad,
// OnCellLoad): noted by the gate when it passes one (and by Send), the
// handle's entry dropped at its OnCellDetach, the whole set cleared at
// TESLoadGameEvent (PapyrusTESModPlatform.cpp's load sink)
namespace Seen {
// the gate's observation of one event: served, a lifecycle event is noted;
// OnCellDetach drops the handle's entry whether served or not
void OnEvent(RE::VMHandle handle, const char* eventName, bool served);
bool Has(RE::VMHandle handle, std::string_view eventName);
void Clear();
}
}
