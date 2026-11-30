#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace RE {
class TESObjectREFR;
}

// ADR-065, system 1: the save is the state, the first trigger the corpse,
// ADR-067: the engine's own change form of a
// loaded actor, produced on demand on the owner and applied on a watcher
// through the engine's own LoadGame and finish pass. The two natives below
// carry out the recipe, the id census, the REMAP step and the apply in
// CommonLibSSE-NG types. Every
// Address Library id is game/Offsets.h's ChangeForm block or CommonLibSSE-NG's
// own header; nothing here is from memory, and every
// engine body named in a comment is unconfirmed until a lab
// run says otherwise.
namespace ChangeForm {

// True on the thread that is completing a laid body's death from the
// server's record (the apply's Actor::KillImmediate calls, before and after
// the lay): every event that completion raises is no world event (its
// OnDeath, the relays to the actor's aliases and effects, the events its side
// effects raise), so the Papyrus gate (FridaHooks.cpp OnSendEventEnter)
// blanks every event while it holds. The actor died once, on the seat that
// simulated it, and its scripts ran there; since ADR-062's flip a simulated
// actor's events pass the gate, so without this the owner's own reconnect
// apply would run its corpse's death scripts a second time. Narrower than
// PlatformCall::Active() on purpose:
// a death the platform applies from the server's word on a live actor is
// the world's first, and its scripts must run.
bool CompletingRecordDeath();

// Completes the death of a copy the server's word killed, on the main thread
// (ADR-050 decision 2): the engine completes a dying actor's death inside its
// AI update (fDyingTimer), which a puppet with its AI off never enters, so a
// killed copy stays kDying; this is the engine's own completion
// (Actor::KillImmediate, include/RE/A/Actor.h:610) under the same no-world-
// event scope as the apply's, the actor having died once on the seat that
// simulated it. 0: no such actor; 1: not dying (alive yet, the kill still
// queued); 2: completed; 3: dead already
int CompleteDying(std::uint32_t formId);

// The two seat-side hooks of this slice, installed once from
// Frida::InstallHooks (AE only, 1.6.1170's ids): the id census, a Gum
// replacement of BGSNumericIDIndex::SetNumericID (35928) that records every
// 3-byte id the recipe writes while a serialize runs on this thread and is
// inert otherwise (filtered in native); and the address proof line,
// one `[verb:change-form] address` row per id with its RVA and first bytes
// against the unpacked image's (the T1 of this slice: the fork has no
// host-less harness, so the ready log is the proof the relocations resolve).
void InstallHooks();

// SerializeChangeForm(refr): the on-demand recipe on the reference's form
// (an ACHR in this slice), on the calling thread: a scratch BGSSaveFormBuffer
// (36035, the header 36037 from the entry's flags, the live form type and
// 35740's version), CheckSaveGame (slot 0x0D), the initial data (35715),
// SaveGame (slot 0x0E), the pack (36081); the record's bytes copied out, the
// record freed with the engine's allocator and the buffer destroyed (36044).
// The census hook runs for the recipe's duration and gives the remap rows: one
// {offset, formId, index} per type-0 id in the body, offset the
// RECORD offset of the three bytes (the buffer position at the write plus
// the record header's width), formId the sender's full form id.
// Returns a JSON object as a string:
//   { formId, formType (u8, the live form's type byte), recordType (u8, the
//     record's save-type index, 1 for ACHR), sizeCode, flags (u32, the
//     header flags CheckSaveGame kept: what the apply writes), entryFlags,
//     dropped, version (u8), kind (the initial data's), bodyHex (the whole
//     record's bytes), bytes, fnv1a (u32 over those bytes), plainBytes,
//     plainFnv1a, deflated (false: a deflated record is refused), remap:
//     [{offset, formId, index}], remapTruncated, census: {rows, type0,
//     type1, type2, type3, nulls, headerKind, dropped}, entryUntouched,
//     thread, mainThread, onMainThread, ms }
// or "" (JS null) when a premise refused, the reason in skyrim-platform.log
// as `[verb:change-form] SerializeChangeForm refused`, or when the body
// threw (logged as `SerializeChangeForm ... threw`; a throw never leaves the
// native: past TESModPlatform::Add it would freeze the seat).
std::string Serialize(RE::TESObjectREFR* refr);

// ApplyChangeForm(refr, bodyHex, flags, version, remapRows): a served record
// applied to this seat's LOADED copy: the record parsed and checked against
// the header and the engine's version, the REMAP check (each row's three
// bytes decode to kind 0 with the row's index, the form found here by
// TESForm::LookupByID with the row's type), the REMAP encode through the
// engine's own 35928 on a scratch and the bytes patched, the heap copy
// through the engine's allocator (68115), the record written into the form's
// changes-map entry (35509), the apply (35568: the decode, the initial data,
// LoadGame, the pending array), the finish pass (35567: InitLoadGame, the
// flush of the queued Havok block to the standing 3D or its park for a
// leveled actor's rebuilt one, FinishLoadGame). The pose comes through the
// engine's own path (C4), nothing extra: no PARK, no suppress bit.
// remapRows is "offset:formId:index[:formType],..." (the Frida script's
// REMAP param; callNative takes no array). flags and version are the
// sender's `flags` and `version` as the serialize returned them (flags as a
// u32 reinterpreted as a Papyrus Int: `flags | 0` in JS).
// Since the first thread premise failed (three
// deadlocks on the OnUpdate thread) the engine steps run as an SKSE UI task,
// drained in Main::Update on the game's main thread (AddTask's queue drains
// on a job thread's stage in play): this call checks the
// arguments, queues the task and
// returns at once { applied false, queued true, formId, thread }, or
// { applied false, queued false, reason "at queue: ..." } when it could not
// queue (no reference, no task interface, an apply in flight for the form); a
// stale unread answer for the form is discarded by the new queue, logged. The
// task's answer is read once by ApplyResult below:
//   { applied (bool), reason (string, "" when applied), fnvPatched (u32 over
//     the bytes 35509 handed the engine, 0 when refused), and the
//     diagnostics: formId, applyReturn, remapRows, rows: [{offset, formId,
//     fromIndex, toIndex}], havok: {present, count, blockStart, blockLen},
//     entryAfterApply, pendingAfterApply, pendingAfterFinish, rootBefore,
//     rootAfterApply, rootAfterFinish, lifeStateBefore, lifeStateAfter,
//     thread, mainThread, onMainThread, ms }.
// A throw inside the body answers { applied false, reason "exception: ..." }.
std::string Apply(RE::TESObjectREFR* refr, std::string_view bodyHex,
                  std::uint32_t flags, std::uint32_t version,
                  std::string_view remapRows);

// ApplyChangeFormResult(refr): the queued apply's answer for the reference's
// form, the JSON object Apply's comment names (with thread, mainThread and
// onMainThread read inside the task), removed as it is read; "" while the
// task has not run or nothing was queued. The log pairs each answer with
// "[verb:change-form] ApplyChangeForm <id> answered on the main thread"
// (or "another thread": the probe's claim).
std::string ApplyResult(RE::TESObjectREFR* refr);

// HoldForApply(formId, what, owed): true while an apply of formId is queued
// or running (Apply's queue to the task's answer), and then the apply holds
// `owed`, a fate pass on its dead copy (WeaponAnimGuard::Check's kHeld): the
// lay is the copy's dress (ADR-065, the save is the state), so the pass does
// not run beside it. After a lay the held passes are dropped, the client's
// reconcile after the lay (changeFormService.ts onApplyResult, rerollActor)
// being the fate's one pass on the laid body; after a refusal they run on
// the main thread right after the answer, so a refused record never costs
// the copy its reconcile. Each outcome is logged with the form's id. False
// when no apply of formId is in flight, `owed` dropped unrun.
bool HoldForApply(std::uint32_t formId, const char* what,
                  std::function<void()> owed);
}
