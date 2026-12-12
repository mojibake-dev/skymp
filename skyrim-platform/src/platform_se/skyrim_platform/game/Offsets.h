#pragma once

/**
 * Idea is to keep offsets in one place so it would be easier to control these
 * in case of changes etc.
 */
namespace Offsets {

const uintptr_t BaseAddress = Offsets::BaseAddress;

namespace Hooks {
inline REL::Relocation<std::uintptr_t> VPrint{
  RELOCATION_ID(50180, 51110), REL::VariantOffset(0x163, 0x300, 0x163)
};
inline REL::Relocation<std::uintptr_t> FrameUpdate{
  RELOCATION_ID(35565, 36564), REL::VariantOffset(0x53, 0x6e, 0x68)
};
// the quitting host, ADR-047: the
// call WinMain (36544) makes to the engine's shutdown routine (36551) at
// WinMain+0x1ae, the first instruction after Main::quitGame (Main.h:77) is
// seen true. AE only: 1.6.1170's ids (0x63e970, 0x641c60),
// the call site; the SE id
// and offset are unread, and the hook installs on AE runtimes only.
inline REL::Relocation<std::uintptr_t> QuitShutdownCall{ REL::ID(36544),
                                                         0x1ae };
// CalculateDetection (Address Library 37774, 0x690870 on 1.6.1170) and the
// Actor::GetHostileToActor (37537, 0x679f10; CommonLibSSE-NG
// include/RE/Offsets.h:13's AE id) its noise gate calls; the hearing hooks'
// sites in it are FigureNoise.h's, a static read.
// AE only: the SE ids are unread, and the hooks install on AE
// runtimes only.
inline REL::Relocation<std::uintptr_t> CalculateDetection{ REL::ID(37774) };
// the stamp of an actor's once-a-day package run (Address Library 37712,
// 0x68d340 on 1.6.1170, by `just addr`): (the reference in rcx, the package
// in rdx, the day in r8b), passed on to the run-once list's add (11641), then
// the reference's AddChange with kGameOnlyExtra (TESObjectREFR.h:160), read
// from Ghidra's listing. AE only: the SE id is unread.
inline REL::Relocation<std::uintptr_t> RunOnceStamp{ REL::ID(37712) };
// a crime's alarm and the reactions it hands out (by `just addr`, 1.6.1170):
// Actor::StealAlarm (37422, 0x66f320; CommonLibSSE-NG
// include/RE/A/Actor.h:625: the thief in rcx), the steal warning's start
// (37556, 0x67dcc0: the owner in rcx), the crime reaction (37554, 0x67d0b0:
// the actor in rcx, the crime or none in rdx, the criminal as the fifth
// argument) and the crime handed to a witness's process (39557, 0x6ee750: the
// AIProcess in rcx, the crime in rdx), read from Ghidra's decompiles. AE only:
// the SE ids are unread.
inline REL::Relocation<std::uintptr_t> StealAlarm{ REL::ID(37422) };
inline REL::Relocation<std::uintptr_t> StealWarning{ REL::ID(37556) };
inline REL::Relocation<std::uintptr_t> CrimeReaction{ REL::ID(37554) };
inline REL::Relocation<std::uintptr_t> ReactToCrime{ REL::ID(39557) };
// an owner's taking of the trespass package
// (Character::InitiateTresPassPackage, 40257, 0x727440: CommonLibSSE-NG
// include/RE/C/Character.h:47, the owner in rcx, the TrespassPackage in rdx,
// its answer a bool). AE only: the SE id is unread.
inline REL::Relocation<std::uintptr_t> TrespassPackage{ REL::ID(40257) };
// a package's target resolved to a reference handle for the actor running
// the package (Address Library 29846, 0x49e500 on 1.6.1170, by `just addr`):
// the PackageTarget in rcx (CommonLibSSE-NG include/RE/T/TESPackage.h:158,
// targType at +0), the handle's u32 written through rdx, and in r8 a block
// whose +0 is the actor running the package and whose +8 is the package's
// quest (none for a package with no quest), as its calls on 1.6.1170 pass
// them. AE only: the SE id is unread.
inline REL::Relocation<std::uintptr_t> PackageTargetResolve{ REL::ID(29846) };
// the lockpicking menu's caught roll (51981, 0x939a60: one call to
// RequestHighestDetectionLevelAgainstActor, 41408, rolling only above 0), the
// per-actor detection state that 41408's walk reads (37758, 0x68f7d0: the
// detector, the target, the level 3, the walk's fourth argument; its answer a
// DetectionState, CommonLibSSE-NG include/RE/D/DetectionState.h) and the
// handle 41408 compares with the barter's target for a commanded actor (37658,
// 0x689600: the actor, an out slot), read from Ghidra's decompiles of 41408
// and 51981. AE only: the SE ids are unread.
inline REL::Relocation<std::uintptr_t> CaughtRoll{ REL::ID(51981) };
inline REL::ID DetectionStateOf(37758);
inline REL::ID CommandedHandle(37658);
// the barter's merchant inventory (13770, 0x1bcd40 on 1.6.1170, by `just
// addr`): called beside BarterMenu's own functions as a barter opens, it
// copies the merchant's inventory into the menu's offer and, when the
// merchant's vendor faction names a merchant container, runs the faction's
// restock (24495, which stamps the faction's lastDayReset, CommonLibSSE-NG
// include/RE/T/TESFaction.h:101) and adds the container's inventory, read
// from Ghidra's decompiles. AE only: the SE id is unread.
inline REL::Relocation<std::uintptr_t> BarterFill{ REL::ID(13770) };
// Actor::EndInterruptPackage (CommonLibSSE-NG src/RE/A/Actor.cpp:242-247,
// RELOCATION_ID(36475, 37474)): the actor, skipDialogue
inline REL::Relocation<std::uintptr_t> EndInterruptPackage{ REL::ID(37474) };
// the sit and sleep state's setter (Address Library 39912, 0x711b60 on
// 1.6.1170, by `just addr`): the process in rcx, the actor in rdx, the state,
// a pointer to the furniture's handle and the furniture marker (0xffffffff
// for none), as its callers pass them, read from Ghidra's decompiles; it
// stores the handle as the process's occupied furniture
// (MiddleHighProcessData +0x208) and the marker (+0x2E8) only when the
// handle is not null, and changes the state only when it differs. AE only:
// the SE id is unread
inline REL::Relocation<std::uintptr_t> SitSleepStateSet{ REL::ID(39912) };
// a guard's arrest-on-sight test of a target (Address Library 39748,
// 0x70aad0 on 1.6.1170, by `just addr`): (the guard in rcx, the target in
// rdx), a byte out, 1 for yes; it answers no for any target but the
// PlayerCharacter singleton, read from Ghidra's decompile. AE only: the SE id
// is unread.
inline REL::Relocation<std::uintptr_t> ArrestOnSight{ REL::ID(39748) };
inline REL::Relocation<std::uintptr_t> GetHostileToActor{ REL::ID(37537) };
// the detection queue's processor (Address Library 42742, 0x7b0710 on
// 1.6.1170, by `just addr`), which runs CalculateDetection for each queued
// pair within reach of the player; the reach hook's window in it is
// DetectionReach.h's, read from Ghidra's listing. AE only: the SE id is
// unread, and the hook installs on AE runtimes only.
inline REL::Relocation<std::uintptr_t> DetectionQueueProcess{ REL::ID(42742) };
// the cell reset pass (Address Library 19084, 0x2be050 on 1.6.1170, by
// `just addr`) and its visitor of one reference (19286, 0x2cc7f0), which the
// pass calls once; the reset visit hook's window in the pass is
// ResetVisit.h's, read from 1.6.1170's listing. AE only: the SE ids are
// unread, and the hook installs on AE runtimes only.
inline REL::Relocation<std::uintptr_t> CellResetPass{ REL::ID(19084) };
inline REL::Relocation<std::uintptr_t> CellResetVisitor{ REL::ID(19286) };
// TESConditionItem::IsTrue (CommonLibSSE-NG src/RE/T/TESCondition.cpp:49):
// the conditions hook's function (PlayerContext.h)
inline REL::Relocation<std::uintptr_t> ConditionItemIsTrue{ RELOCATION_ID(
  29090, 29924) };
inline REL::Relocation<std::uintptr_t> SendEvent{ RELOCATION_ID(98077,
                                                                104800) };
// ADR-062 decision 2 (the latent path):
// BSScript::NF_util::NativeFunctionBase::Call, the one
// dispatch every Papyrus native runs through (CommonLibSSE-NG
// include/RE/N/NativeFunctionBase.h:47, IFunction's slot 0x0F; the id is
// include/RE/Offsets.h:130, Offset::BSScript::NF_util::NativeFunctionBase::
// Call), `CallResult (NativeFunctionBase* this, const BSTSmartPointer<Stack>&
// stack, ErrorLogger*, Internal::VirtualMachine*, bool)`; 1.6.1170's
// address 0x143dc00 by `just addr 104651`. Both runtimes' ids
// are CommonLib's, as SendEvent's.
inline REL::Relocation<std::uintptr_t> NativeFunctionCall{ RELOCATION_ID(
  97923, 104651) };
// the VM's comparator of two values, `int32 (CodeTasklet*, const Variable*
// lhs, const Variable* rhs)`: 0 for equal objects (the same Object, or two
// with one handle), -1 for unequal ones; its callers are the interpreter's
// kCMP_EQ to kCMP_GTE handlers (105196 to 105200; the four ordering ones
// refuse objects before it) and the array finds (105211), and it recurses
// for arrays with the same tasklet. Address Library 105220 on 1.6.1170
// (0x1469f00). Not in
// CommonLibSSE-NG, the SE id unread: AE only
inline REL::Relocation<std::uintptr_t> ObjectCompare{ REL::ID(105220) };
inline REL::Relocation<std::uintptr_t> DrawSheatheWeaponPC{ RELOCATION_ID(
  40232, 41235) };
inline REL::Relocation<std::uintptr_t> DrawSheatheWeaponActor{ RELOCATION_ID(
  36289, 37279) };
inline REL::Relocation<std::uintptr_t> SendAnimation{ RELOCATION_ID(37020,
                                                                    38048) };
// ADR-059 decision 3: the engine's other
// animation family for a world object, a NiControllerManager sequence
// (a puzzle pillar's Trigger01, a door's Open), played through
// TESObjectREFR::PlayAnimation_Impl(manager, toSeq, fromSeq, bool); the ids
// are CommonLibSSE-NG's (include/RE/Offsets.h:546, Offset::TESObjectREFR::
// PlayAnimation), 1.6.1170's address 0x1d50a0 by `just addr 14297`
inline REL::Relocation<std::uintptr_t> PlayAnimation{ RELOCATION_ID(14189,
                                                                    14297) };
// the engine's action entry,
// ActorMediator::PerformAction, (ActorMediator*, TESActionData*) -> bool. AE
// only: 1.6.1170's id, the function SourceActionMap::DoAction
// (34202) reaches through TESActionData::Process (41557), read from
// 1.6.1170; the SE id is unread, and the hook installs on AE runtimes only
// (ADR-025's 1.6.1170).
inline REL::Relocation<std::uintptr_t> PerformAction{ REL::ID(38949) };
// the engine's damage writer for an
// actor, (Actor* this, float damage in XMM1, Actor* attacker, bool killMove)
// -> bool (this->IsDead), reached by every damage path (DamageActor, Address
// Library 37335 on 1.6.1170, the
// write inside it before the HandleHealthDamage vfunc). Not in
// CommonLibSSE-NG, the
// SE id unread: AE only, as PerformAction.
inline REL::Relocation<std::uintptr_t> DamageActor{ REL::ID(37335) };
// ADR-093: Actor ProcessHitVictim (Address Library
// 38586, 0x6b7bc0 on 1.6.1170, by `just addr`), whose call of DamageActor
// carries a weapon hit's HitData.totalDamage; the hit number hook's sites in
// it are HitNumber.h's, read from Ghidra's listing. AE only, as DamageActor.
inline REL::Relocation<std::uintptr_t> ProcessHitVictim{ REL::ID(38586) };
// an actor's get-up from a knock, (Actor*,
// bool playAction) -> void, called by the knock step (39896) from knock state
// 1 or 3; it applies the fall damage (37336), probes the ground, fires
// ActionGetUp when playAction and sets knock state 5. Address Library 40150
// on 1.6.1170 (0x723110, a static read). Not in CommonLibSSE-NG, the SE id
// unread: AE only, as DamageActor
inline REL::Relocation<std::uintptr_t> ActorGetUp{ REL::ID(40150) };
// the player's UseSkill, PlayerCharacter's
// vtable slot 0xF7 (CommonLibSSE-NG include/RE/A/Actor.h:445; the same
// address CommonLibSSE-NG's src/RE/P/PlayerCharacter.cpp:238-243 names
// AddSkillExperience, RELOCATION_ID(39413, 40488)): (PlayerCharacter* this,
// ActorValue skill, float points in XMM2, TESForm* source) -> void, called
// once per landed hit with the weapon's base damage as the points, the
// skill's use mult applied inside (the
// lab's `just addr 40488` reads 0x736e20 on 1.6.1170). AE only, as
// DamageActor.
inline REL::Relocation<std::uintptr_t> UseSkill{ REL::ID(40488) };
// the voice slice: DialogueItem::SendTopicInfoEvent, (DialogueItem* item,
// uint32_t type: 0 the BEGIN, 1 the END, bool force), the one sender of the
// TESTopicInfoEvent that runs an info's script fragments (through 25616 to
// SkyrimVM's sink 53997); a puppet's say on a watcher seat reaches it from
// 39643 inside our sayTopicInfo and from UpdateSoundCallBack inside our
// voice pair, so the watcher's game ran the barter fragment too. Address
// Library 35225 on 1.6.1170 (RVA 0x5ddbf0; a static read,
// not yet traced).
// Not in CommonLibSSE-NG, the SE id unread: AE only, as DamageActor.
inline REL::Relocation<std::uintptr_t> SendTopicInfoEvent{ REL::ID(35225) };
// A relayed stage's fragment (ADR-056's known limit: a stage
// the server relays ran its Papyrus fragment on the applying seat too, so a
// reward came twice): the VM's quest stage sink, SkyrimVM::ProcessEvent(const
// TESQuestStageEvent*, BSTEventSource<TESQuestStageEvent>*) ->
// BSEventNotifyControl, the one dispatcher of a stage's fragment.
// CommonLibSSE-NG declares the sink sub-object at SkyrimVM+0xF0
// (SkyrimVM.h:116; its vtable is VTABLE_SkyrimVM's entry 30,
// Offsets_VTABLE.h:4307, AE 217115), the virtual (BSTEvent.h:146), the event
// (TESQuestStageEvent.h:5-14) and the source (ScriptEventSourceHolder.h:95),
// and no body or id for the function. Address Library 1.6.1170 53987,
// offset 0x9c6b70 (a static read, open
// until the trace). The SE
// id unread: AE only, as DamageActor.
inline REL::Relocation<std::uintptr_t> QuestStageSink{ REL::ID(53987) };
// Projectile::Launch, (ProjectileHandle*, LaunchData&) -> ProjectileHandle*:
// the engine's one launch of every projectile, an arrow's or a spell's
// (CommonLibSSE-NG src/RE/P/Projectile.cpp:255-258, RELOCATION_ID(42928,
// 44108); include/RE/P/Projectile.h:78-107 the LaunchData). AE id; the
// arrow's path identical on both screens.
inline REL::Relocation<std::uintptr_t> ProjectileLaunch{ REL::ID(44108) };
// the rune's glyph on the observer: the
// engine's decal placement, called by the magic caster's target-location
// launch (34452) right after Projectile::Launch for a grenade projectile
// with the pick's position and normal and the surface's material id; its
// callers are 34452 and the impact-effects pass 44213 (a static
// read, checked on the caster). AE only (1.6.1170)
inline REL::Relocation<std::uintptr_t> RuneDecal{ REL::ID(44186) };
// A missile's velocity set on its first update, Projectile vfunc called as
// (Projectile*): the angles here are its final ones, the player's arrow's
// after the engine's auto-aim rewrote them (41248), which Launch's entry does
// not yet carry. Not in CommonLibSSE-NG; a static read
// (1.6.1170: InitVelocity, AE id 44184, RVA 0x7e99a0 by
// the Address Library).
inline REL::Relocation<std::uintptr_t> ProjectileInitVelocity{ REL::ID(
  44184) };
// The place of a target-location effect that is not Aimed: (MagicCaster*,
// const NiPoint3* point, TESObjectCELL*, MagicItem*, Effect* largestArea,
// BSScrapArray<NiPointer<TESObjectREFR>>* targets) -> void, FindTargets
// 34410's one call after the pick and the snap; it creates the effect's
// explosion at the point, owned by the caster's actor, and applies no spell
// number itself (a static read of the signature). AE
// id only: CommonLibSSE-NG binds SE 34413 to DialogueItem::Ctor.
inline REL::Relocation<std::uintptr_t> PlaceAreaEffect{ REL::ID(34413) };
inline REL::Relocation<std::uintptr_t> QueueNinodeUpdate{ RELOCATION_ID(
  39181, 40255) };
// the two detours of the puppet shape and
// the engine's own job and push they reuse. AE only, 1.6.1170's ids from
// the Address Library, a static read (the prototypes checked,
// the names assumed):
// 41370 the "Actor animation" stage's queueing (ProcessLists*, JobList*),
// 41453 the per-actor animation job (a 32-bit ActorHandle), 69349 the job
// list's push (jobs, fn, arg, an unused fourth), 37356 the per-frame
// movement step (Actor*, float delta).
inline REL::Relocation<std::uintptr_t> QueueActorAnimation{ REL::ID(41370) };
inline REL::Relocation<std::uintptr_t> ActorAnimationJob{ REL::ID(41453) };
inline REL::ID JobListPush(69349);
inline REL::Relocation<std::uintptr_t> ActorMovementStep{ REL::ID(37356) };
// ADR-046 decision 1, ADR-049: the two
// detours of the roll pushed to both (FateHooks.cpp). AE only, 1.6.1170's
// ids from the Address Library: 14752
// the
// per-reference roll wrapper (TESLeveledList*, TESObjectREFR*,
// BSScrapArray<CALCED_OBJECT>*), 14374's one call for the LVLN pick at
// InitItemImpl (an assumed name; its two lab observations held three times
// over); 16155 the outfit-array resolver (BSTArray<TESForm*>*
// a_items, OutfitInitCtx* a_ctx), unnamed in CommonLibSSE-NG, the one
// function every outfit resolution passes through: InitLeveledItems' two
// calls at the inventory's init and InitOutfitItems' (16072) late one from
// the outfit equipper (callers and registers read statically). It replaces
// the 16072 site: the lab read found it never
// entered at the load.
inline REL::Relocation<std::uintptr_t> LeveledRoll{ REL::ID(14752) };
inline REL::Relocation<std::uintptr_t> OutfitResolve{ REL::ID(16155) };
// The hands: the container-path adder every
// CNTO leveled roll passes through (a static read of
// the binary; 16128 at 0x236890 on 1.6.1170), `void
// (InventoryChanges*, BSScrapArray<CALCED_OBJECT>*, uint32 ordinal,
// BGSOutfit*)`, outfit null on the container path
inline REL::Relocation<std::uintptr_t> ContainerAdd{ REL::ID(16128) };
// the reanimated thrall: the
// engine's reanimation proper, `void (Actor* this)`, the one function both
// Reanimate routes reach (ReanimateEffect::Start 34750 directly when the body
// has no live animation graph, the GetUpEnd handler 42880 after its get-up)
// and Actor::MoveToMiddleHigh's post-load re-entry; it sets lifeState
// kReanimate through 37612 (Actor::SetLifeState) and clears the commanding
// actor. Not in CommonLibSSE-NG. Address Library 38820 on 1.6.1170
// (0x6c6e00; a static read, not checked by a
// trace). AE
// only, as DamageActor.
inline REL::Relocation<std::uintptr_t> Reanimate{ REL::ID(38820) };
// ADR-058, the touch: the player's proxy
// character controller's contact callback, bhkCharProxyController::
// ContactPointAddedCallback, the engine's own body of
// hkpCharacterProxyListener slot 2 (CommonLibSSE-NG include/RE/H/
// hkpCharacterProxyListener.h:49; the controller include/RE/B/
// bhkCharProxyController.h:11-38), `void (hkpCharacterProxyListener* this,
// const hkpCharacterProxy*, const hkpRootCdPoint&)`. hkpCharacterProxy::
// UpdateManifold calls it for every manifold point added, with no filter on
// the other body's motion type, so a Keyframed prop's touch arrives here
// where the surface-interaction pass (slot 5) skips it (a static
// read, not checked by a trace).
// Address Library 1.6.1170 79131. AE
// only, as Reanimate.
inline REL::Relocation<std::uintptr_t> CharProxyContactPointAdded{ REL::ID(
  79131) };
// ADR-071 decision 4 (an impulse's cause): the engine's gameplay impulse
// scale,
// TESHavokUtilities::ScaleGameplayImpulseForce, `float (float a_inputForce,
// bhkRigidBody* a_body, bool a_factorMass)` (CommonLibSSE-NG
// include/RE/T/TESHavokUtilities.h:18), the one site every prop push on both
// seats went through (H2), the cone's and the
// arrow's included; and
// the explosion's push of a node tree, AddExplosionImpulse, `void
// (NiAVObject* a_obj3D, hkVector4& a_pos, float a_force, const HitData*
// a_hitData)` (TESHavokUtilities.h:14), a ragdoll's one push (34
// calls in one run, none sized by 26004). The ids are CommonLib's own, copied
// from its bodies since include/RE/Offsets.h names neither:
// src/RE/T/TESHavokUtilities.cpp:38, RELOCATION_ID(25467, 26004), and :10,
// RELOCATION_ID(25468, 26005);
// addrlib: 26004 at 0x3fd450, 26005 at 0x3fd570 (1.6.1170).
// Installed on AE alone, since the reads are 1.6.1170's
inline REL::Relocation<std::uintptr_t> ScaleGameplayImpulseForce{
  RELOCATION_ID(25467, 26004)
};
inline REL::Relocation<std::uintptr_t> AddExplosionImpulse{ RELOCATION_ID(
  25468, 26005) };
inline REL::Relocation<std::uintptr_t> ApplyMasksToRenderTargets{
  RELOCATION_ID(26454, 27040)
};
// a figure with no head on a seat whose own
// player turned vampire:
// TESNPC::HasOverlays, `bool (TESNPC* this)`, whether a head part type's
// current part comes from the overlay list (CommonLibSSE-NG
// src/RE/T/TESNPC.cpp:94-97; its call, :195-200). The ids are named, not
// copied: CommonLibSSE-NG include/RE/Offsets.h:532, Offset::TESNPC::
// HasOverlays (SE and AE, as SendEvent's);
// addrlib: 24790 at 0x3c1b40 on 1.6.1170 (`just addr 24790`)
inline REL::Relocation<std::uintptr_t> HasOverlays{
  RE::Offset::TESNPC::HasOverlays
};
inline REL::Relocation<std::uintptr_t> RenderCursorMenu{ RELOCATION_ID(
  32867, 33632) };
}

// the replay side of the action entry. AE
// only, 1.6.1170's ids from the Address Library (a static read, open
// until the lab's trace): PerformChosenAction is ActorMediator's second
// entry, the tail of PerformAction that performs a TESActionData as given
// (the output's event sent to the actor's graph, the engine's books kept),
// with no validation and no idle selection; ActorMediatorSingleton holds the
// ActorMediator* its constructor stores. The post step the first entry and
// this one both call (39004, the actor-state bookkeeping keyed by the event
// name) is not called again here: it is not the master-behavior variables,
// which applyAnimationVariablesToActor writes before the replay.
namespace Actions {
inline REL::ID PerformChosenAction(38953);
inline REL::ID ActorMediatorSingleton(403567);
}

// the voice slice: the engine's say and the
// first half of the pair that ends a line. A static read of
// 1.6.1170 (checked by instruction; the ids from the Address Library):
// SayTopic 39162 (asm 0x1406d71e0), `bool (AIProcess*,
// Actor* speaker, TESTopic*, TESTopicInfo* info, bool unused, bool flag6,
// bool flag7, bool keepExtra)`, the function Papyrus Say (56220) calls for a
// living actor with (process, actor, topic, 0, 0, 0, 1, 1); a given info
// skips the condition pick (25541 to 25544), the topic must be its parent.
// UpdateVoiceTimer 37752 (asm 0x14068f4e0), `void (Actor*, bool force)`,
// which the AI update (37347) runs right before Actor::UpdateSoundCallBack
// (CommonLibSSE-NG Actor.h:287, vtable slot 0x40) for a live actor and
// skips for an AI-off one. AE only, as the rest of this file.
namespace Voice {
inline REL::ID SayTopic(39162);
inline REL::ID UpdateVoiceTimer(37752);
// the dialogue item's clear on a high process (a static read:
// nulls +0x360, zeros +0x36C, +0x45C
// and +0x454 greetingPlayer; the engine's END paths 37544 and the stop 37741
// call it with actor->currentProcess); `void(RE::AIProcess*)`, the body
// reading ->high and a null high a no-op (0x1406e1b70).
// Voice v4 calls it after a start the engine judged
// inaudible, so the mark never sticks on a puppet a handoff later promotes.
inline REL::ID ClearGreetTopic(39334);
// Quest dialogue (the Riverwood intro scene's lines heard on
// the host's game alone): 25086, assumed name TESQuest::LoadDialogue,
// `void (TESQuest*)`, one argument and no return (disassembly), the engine's
// per-quest loader of dialogue INFOs. Not in CommonLibSSE-NG at the pin.
// 1.6.1170's id (0x3d3310 on addrlib's
// versionlib-1-6-1170-0.bin, the file REL::ID reads: CommonLibSSE-NG
// include/REL/ID.h:316); the body by a static read of the 1.6.1170
// binary: it
// returns at once for a quest that starts
// enabled (TESQuest.h:30), collects the quest's topics whose numTopicInfos
// (TESTopic.h:172) is 0 (25085, 25121), and for each loaded file, the active
// file last, reads each such topic's INFO records (25519, which sets the
// engine's "topic being loaded" global 401555 with no lock). The engine's own
// call ends a quest start's QueuedPromoteQuestTask (25212), which the quest
// start queues to the IOManager (a static read of 25046 and 15321), so
// on an IO thread, as assumed; a trace's
// promoteTask and loadDialogue rows name the thread. PuppetApi.cpp's
// SayTopicInfo makes the call on the main thread
// for a stopped quest's line, waiting while any quest's promote task is in
// flight (the unlocked 401555; any overlap read by the same trace).
inline REL::ID LoadQuestDialogue(25086);
}

// Actor::ClearKeepOffsetFromActor, not in
// CommonLibSSE-NG; `void (RE::Actor*)`, the Papyrus native's body (a
// static read). AE only, 1.6.1170's id from the Address Library.
namespace Puppet {
inline REL::ID ClearKeepOffsetFromActor(37895);
}

// A cell's reset by the game that hosts it (ADR-063; PuppetApi.cpp's
// ResetCellIfDue). Neither function is in CommonLibSSE-NG. AE only,
// 1.6.1170's ids from the Address Library; the bodies by static reads of
// the 1.6.1170 binary.
namespace CellReset {
// `void (TESObjectCELL*, std::uint32_t a_hours, bool a_whileLoading)`: sets
// the cell's detach time (its ExtraDetachTime, in Calendar hours); hours 0
// removes it, 0xFFFFFFFF marks the cell for a forced reset
inline REL::ID SetDetachTime(18986);
// `bool (TESObjectCELL*)`: the reset pass a cell's load from the files runs.
// With a detach time it is due when the hours since it pass the engine's
// respawn setting, or, in an encounter zone, when the zone's two answers
// say so; it walks the cell's references, sends each one it resets the reset
// event, and removes the detach time. Its only gates are the save-loading
// flag and the cell's lock, so it runs on an attached cell as well
inline REL::ID ResetPass(19084);
// `bool (std::uint32_t a_now, std::uint32_t a_since, bool a_cleared)`: the
// engine's hours test, with no call in it. No time (0) is due; otherwise it
// is due when the time is before now and more hours have passed than the
// game setting iHoursToRespawnCell, or iHoursToRespawnCellCleared for a
// cleared location. The pass applies the same rule to a cell with no zone
inline REL::ID HoursTest(19086);
// `bool (BGSEncounterZone*)`: whether a zone may reset. Yes for the default
// zone and for a zone whose level is not set; no for a zone marked never
// resets; else the hours test on the zone's detach time, with the cleared
// flag of the zone's location
inline REL::ID ZoneMayReset(18200);
// `bool (BGSEncounterZone*, TESObjectCELL*)`: whether a cell is behind its
// zone's reset: the zone's reset time is set and the cell's detach time is
// before it. With ZoneMayReset it is the pass's answer for a cell in a zone
inline REL::ID CellBehindZone(18196);
// `void (TESObjectREFR*, NiAVObject* a_root)`: puts a tree's or a flora's
// harvested look onto its 3D as its harvested flag says (a switch node's
// index, or each geometry's alpha threshold between the iFloraFullAlpha and
// iFloraEmptyAlpha settings); it does nothing for another kind or no 3D. The
// engine's revert (19532) and its 3D load (19727) call it after the flag is
// set; 0x1e9450 on 1.6.1170 by `just addr`, its two arguments as those
// callers pass them
inline REL::ID HarvestLook(14865);
}

// the engine calls the fate natives make
// (FateApi.cpp, FateHooks.cpp). AE only, 1.6.1170's ids from
// the Address Library.
namespace Fate {
// the re-roll of a leveled actor `(RE::Actor*, int a_arg)`, -1 skipping its
// level check; it restores the placed base, drops the clone and the 3D and
// re-resolves through 14374, hence through Hooks::LeveledRoll (assumed)
inline REL::ID ActorReroll(37323);
// the ExtraOutfitItem setter `(ExtraDataList*, BGSOutfit*)`
inline REL::ID SetOutfitItemTag(11647);
// the entry adder `(InventoryChanges*, TESForm*, ExtraDataList*, int32
// count, TESObjectREFR* fromRefr)`, 16155's own add (assumed)
inline REL::ID AddEntryWithList(16053);
// Actor::RemoveOutfitItems `(Actor*, BGSOutfit*)` (CommonLib
// name; the pin binds it at src/RE/A/Actor.cpp:1300-1305, so the member is
// what is called and this id is the record)
inline REL::ID RemoveOutfitItems(19690);
// Actor::AddWornOutfit `(Actor*, BGSOutfit*, bool a_forceUpdate)`
// (CommonLib name; bound at src/RE/A/Actor.cpp:1293-1298, called through
// the member; it counted zero in a trace)
inline REL::ID AddWornOutfit(19692);
// Actor::Resurrect's body `(Actor*, bool a_resetInventory, bool a_attach3D)`,
// the pointer Character's vtable holds at slot 0xAB (CommonLib's own
// src/RE/A/Actor.cpp:1355; 0x665ad0).
// The record only, no hook sits here: the console's
// ResurrectActor (22037) and Papyrus's functor (54639) reach it through the
// slot, which Hooks.cpp HostedResurrect holds; PlayerCharacter's override
// (40491) calls it for the player alone, never a hosted body.
inline REL::ID ActorResurrect(37321);
// ADR-060's return: the engine's command
// of a living thrall by a player whose game holds no effect on it
// (FateApi.cpp commandActor), the recipe from a traced run. None is in
// CommonLibSSE-NG at the pin; its one neighbour is 37612,
// Actor::SetLifeState (src/RE/A/Actor.cpp:1031-1036). 1.6.1170's ids by
// the Address Library, AE only, the SE ids unread. The signatures are
// the static read's (pseudocode of the 1.6.1170 exe), unconfirmed
// beyond
// what the traced run showed.
// 37490, offset 0x675130: `void (Actor*, uint8)`, the life state to
// kReanimate (4) through 37612 for 1, the write the engine's own
// reanimation (38820) makes
inline REL::ID CommandLifeState(37490);
// 38798, offset 0x6c5cb0: `void (Actor* commanded, Actor* commander,
// ActiveEffect* effect)`, the command link: AIProcess::SetCommandingActor
// (39950: the commanded's commandingActor and kIsCommandedActor), the
// commander's commandedActors entry {commanded, effect} (40056), default
// object 25's ability (38716) and the follow package (37404)
inline REL::ID CommandLink(38798);
// 38799, offset 0x6c5da0: `void (Actor*, Actor*, ActiveEffect*)`, the
// refresh CommandEffect::Update makes every update: a re-link when the
// commanding actor differs, the follow package rebuilt out of combat
inline REL::ID CommandRefresh(38799);
// 38800, offset 0x6c5fd0: `void (Actor* commanded, ActiveEffect* effect)`,
// the unlink: 39950 with no handle, the entry removed (40057), 38717, a
// package re-read
inline REL::ID CommandUnlink(38800);
}

// ADR-065, system 1: the engine's own
// change-form serializer and apply, called on demand by TESModPlatform's
// SerializeChangeForm and ApplyChangeForm (ChangeForm.cpp). AE only,
// 1.6.1170's ids from the Address Library, the bodies a static
// read (the
// id tables) and traced runs. None has
// a CommonLibSSE-NG binding except SetNumericID
// (BGSNumericIDIndex.h:28, RELOCATION_ID(35027, 35928)), listed for the
// census hook's address.
namespace ChangeForm {
// BGSSaveFormBuffer's ctor `(BGSSaveFormBuffer*) -> BGSSaveFormBuffer*`
// (found by the xrefs of VTABLE_BGSSaveFormBuffer 206723)
inline REL::ID BufferCtor(36035);
// the nine-byte header `(buf, FormID id, uint32 flags, uint32 formType,
// uint8 version)`: SetNumericID at +0x18, the flags at +0x1b, SetFormType at
// +0x1f, the version at +0x20
inline REL::ID BufferInit(36037);
// frees the buffer's data at +0x08 `(buf)`
inline REL::ID BufferDestroy(36044);
// the initial data and the Havok block `(buf, TESForm*, uint32 flags) ->
// uint32 kind` (kind 4 moved, 5 created, 6 cell-changed or promoted)
inline REL::ID InitialData(35715);
// the pack, buffer to record on the engine heap `(void** out, buf)`
inline REL::ID Pack(36081);
// the change form version byte `() -> uint8` (0x4E today)
inline REL::ID SaveVersion(35740);
// the changes map's read `(BGSSaveLoadChangesMap*, FormID, Value*) -> bool`
// and write `(map, FormID, const Value*)`, Value {flags, u32, record}
inline REL::ID ChangesRead(35503);
inline REL::ID ChangesWrite(35509);
// the apply's stack-buffer wrapper `(BGSSaveLoadGame*, TESForm*) -> uint8`:
// the decode, the initial data, LoadGame, the pending array
inline REL::ID ApplyLoaded(35568);
// the finish pass `(BGSSaveLoadGame*, uint8 fromFullLoad)`: InitLoadGame, the
// flush of the queued sub-buffers, FinishLoadGame
inline REL::ID FinishPass(35567);
// the animation manager's flush `(AnimationFileManagerSingleton*)`, a method:
// it takes the singleton's lockA (+0x0C) first, and the engine's calls (35567
// twice, 40438 once) load the singleton into rcx (401579, the object
// AnimationFileManagerSingleton::GetSingleton returns) and skip a null one. It
// dispatches the animation-set callbacks the singleton holds ready (63997), as
// the finish pass runs it for a full load and the far move 40438 at its end;
// Actor::LoadGame and FinishLoadGame queue an actor's (callback 40071 through
// 39430 and 39432, with its AIProcess and that process's lock)
inline REL::ID AnimationFlush(63974);
// BGSNumericIDIndex::SetNumericID `(BGSNumericIDIndex*, FormID)`: the id
// census's replacement site (CommonLibSSE-NG's own id)
inline REL::ID SetNumericID(35928);
// the vtable premises, compared by address: TESObjectREFR::CheckSaveGame
// (slot 0x0D of every actor, TESForm.h:136), Actor::SaveGame and
// Character::SaveGame (slot 0x0E, :137; VTABLE_Actor 207511 and
// VTABLE_Character 207886), Actor::LoadGame and Character::LoadGame (slot
// 0x0F, :138)
inline REL::ID RefrCheckSaveGame(19527);
inline REL::ID ActorSaveGame(37649);
inline REL::ID CharacterSaveGame(40266);
inline REL::ID ActorLoadGame(37650);
inline REL::ID CharacterLoadGame(40267);
}

namespace EventSource {
inline REL::ID ActorKill(REL::Relocate(37390, 38338));
inline REL::ID BooksRead(REL::Relocate(17470, 17865));
inline REL::ID CriticalHit(REL::Relocate(37726, 38671));
inline REL::ID DisarmedEvent(REL::Relocate(37392, 38340));
inline REL::ID DragonSoulsGained(REL::Relocate(37571, 38520));
inline REL::ID ItemHarvested(REL::Relocate(14704, 14875));
inline REL::ID LevelIncrease(REL::Relocate(39247, 40319));
inline REL::ID LocationDiscovery(REL::Relocate(40056, 41067));
// AE only: 1.6.1170's id from the Address Library; the
// SE id is unread, and PoisonedWeaponSource checks the runtime first
inline REL::ID PoisonedWeapon(41069);
inline REL::ID ShoutAttack(REL::Relocate(40060, 41071));
inline REL::ID SkillIncrease(REL::Relocate(39248, 40320));
inline REL::ID SoulsTrapped(REL::Relocate(37916, 38873));
inline REL::ID SpellsLearned(REL::Relocate(37917, 38874));
}

namespace BSRenderManager {
inline REL::ID Singleton(REL::Relocate(524907, 411393));
}

namespace MenuScreenData {
inline REL::ID Singleton(REL::Relocate(517043, 403551));
}

inline REL::ID WinMain(REL::Relocate(35545, 36544));

inline RE::ObjectRefHandle GetInvalidRefHandle()
{
  REL::Relocation<RE::ObjectRefHandle*> handle{ REL::ID(
    REL::Relocate(514164, 400312)) };
  return *handle;
}

/**
 * This is called from CallNative::CallNativeSafe
 * no idea what it does, should be renamed.
 */
inline float Unknown(void* unk1, void* unk2, RE::TESObjectREFR* obj)
{
  using func_t = decltype(&Unknown); // 55622
  REL::Relocation<func_t> func{ REL::ID(REL::Relocate(55622, 56151)) };
  return func(unk1, unk2, obj);
}

inline void PushActorAway(void* vm, StackID stackId, RE::Actor* self,
                          RE::Actor* targetActor, float magnitude)
{
  using func_t = decltype(&PushActorAway);
  REL::Relocation<func_t> func{ REL::ID(REL::Relocate(55682, 56213)) };
  func(vm, stackId, self, targetActor, magnitude);
}

}

class TESDataHandlerExtension
{
public:
  RE::ObjectRefHandle CreateReferenceAtLocationImpl(
    RE::TESBoundObject* a_base, const RE::NiPoint3& a_location,
    const RE::NiPoint3& a_rotation, RE::TESObjectCELL* a_targetCell,
    RE::TESWorldSpace* a_selfWorldSpace,
    RE::TESObjectREFR* a_alreadyCreatedRef, RE::BGSPrimitive* a_primitive,
    const RE::ObjectRefHandle& a_linkedRoomRefHandle, bool a_forcePersist,
    bool a_arg11)
  {
    using func_t =
      decltype(&TESDataHandlerExtension::CreateReferenceAtLocationImpl);

    int id = REL::Relocate(13625, 13723);

    REL::Relocation<func_t> func{ REL::ID(id) };
    return func(this, a_base, a_location, a_rotation, a_targetCell,
                a_selfWorldSpace, a_alreadyCreatedRef, a_primitive,
                a_linkedRoomRefHandle, a_forcePersist, a_arg11);
  }
};
