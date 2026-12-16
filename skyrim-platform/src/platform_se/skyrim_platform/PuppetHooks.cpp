#include "FridaHookHandler.h"
#include "Hosted.h"
#include "InterruptPackage.h"
#include "Puppets.h"
#include "SayCut.h"
#include "ScriptNatives.h"
#include "game/Offsets.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

// the two detours of the puppet shape (one AI
// bit plus two hooks). Every prototype below is read from 1.6.1170's
// code (the ids resolved through the Address Library, RVAs
// supporting data): none is written from memory.
namespace {
// 41370 (named here ProcessLists_QueueActorAnimation): the "Actor
// animation" stage's queueing, `void (RE::ProcessLists* self, JobList*
// jobs)`; it partitions highActorHandles with 41466, whose one kProcessMe
// test drops every AI-off actor, and queues the animation job 41453 per
// admitted actor through the engine's push 69349. The detour calls the
// original and queues the same job for each flagged actor the gate dropped,
// so a puppet's graph ticks in the engine's own stage and thread model
// (hook 2a; the CK: an AI-off actor's model otherwise stays behind its
// collision).
using QueueActorAnimationFn = void (*)(RE::ProcessLists* lists, void* jobs);
QueueActorAnimationFn g_queueActorAnimationOriginal = nullptr;

// 69349 (named here JobList_AddJob): `void (JobList* jobs, void* fn,
// uint32_t arg, uint32_t unused)`; every caller zeroes the fourth argument
// and the function never reads it. 41453 takes the 32-bit ActorHandle value.
using JobListPushFn = void (*)(void* jobs, void* fn, uint32_t arg,
                               uint32_t unused);

// 37356 (named here Actor_MovementStep): `void (RE::Actor* self, float
// delta)`, the per-frame movement step (the controller's output moved
// through Actor::Move, SetRotationZ, the feedback speed and direction), no
// kProcessMe test in it or its callers 37350, 41444, 41306.
using MovementStepFn = void (*)(RE::Actor* actor, float delta);
MovementStepFn g_movementStepOriginal = nullptr;

// 41466's admission, without its kProcessMe term (the puppet's bit is clear,
// so the original queued nothing for it; an AI-on actor is already queued and
// a second job would tick its graph twice)
bool AnimatesAsPuppet(RE::Actor& actor)
{
  if (actor.IsAIEnabled() || !Puppets::Is(actor.formID)) {
    return false;
  }
  // CommonLibSSE-NG keeps Actor's runtime-dependent fields behind
  // GetActorRuntimeData() (Actor.h:651 and :647 are its members)
  auto& runtime = actor.GetActorRuntimeData();
  if (!runtime.currentProcess ||
      runtime.boolBits.any(RE::Actor::BOOL_BITS::kInTempChangeList) ||
      actor.IsDeleted() || actor.IsDisabled()) {
    return false;
  }
  auto* cell = actor.GetParentCell();
  if (!cell ||
      cell->cellState.get() != RE::TESObjectCELL::CellState::kAttached) {
    return false;
  }
  auto* node = actor.Get3D();
  return node && node->parent;
}

// the voice slice: a line on a puppet is
// ended by the engine's own pair, which the AI update runs for a live actor
// and skips for an AI-off one (37347 returns at kProcessMe before the voice
// timer and UpdateSoundCallBack): left
// alone, a puppet's line plays its audio and lip sync, shows no subtitle and
// never ends, and the next line is refused while it stands. So the pair
// runs here, once a frame on the game thread, for a puppet
// with a line in flight: the callback state 3 (just started: the subtitle
// and the timer are armed), the timer counting, or 1 and 2 (the timer ran
// out: the end event, the subtitle gone)
using UpdateVoiceTimerFn = void (*)(RE::Actor*, bool);
// the engine's Say with a topic and an info, or with both null for the item
// in progress (PuppetApi.cpp's SayTopicInfo passes the info; the AI update's
// continuation passes null, 39632's own call)
using SayTopicFn = bool (*)(RE::AIProcess*, RE::Actor*, RE::TESTopic*,
                            RE::TESTopicInfo*, bool, bool, bool, bool);

void DriveVoice(RE::Actor& actor)
{
  auto& runtime = actor.GetActorRuntimeData();
  const int state = runtime.soundCallBackSet;
  if (state != 1 && state != 2 && state != 3 && runtime.voiceTimer <= 0.f) {
    return;
  }
  // a puppet's static face (its phoneme sets
  // move like the live NPC's and its mouth does not): the face morph budget
  // inside BSFaceGenNiNode::UpdateDownwardPass draws only the actors the
  // per-frame AI job lists on its kProcessMe branch, so an AI-off puppet's
  // face node is never queued and its evaluated phonemes are never applied,
  // a static face on the watcher. Node flag bit 8 is the engine's own
  // one-shot force (AIProcess::Update3DModel sets it; the pass then queues
  // the node past the budget and the distances, applies every layer and
  // clears it), so it is set each frame while the puppet speaks
  // (BSFaceGenNiNode.h:27 flags, the runtime data at 0x128; the field is
  // CommonLib's, no new id).
  if (auto* face = actor.GetFaceNodeSkinned()) {
    face->GetRuntimeData().flags |= 0x100;
  }
  REL::Relocation<UpdateVoiceTimerFn> updateVoiceTimer{
    Offsets::Voice::UpdateVoiceTimer
  };
  const float timerBefore = runtime.voiceTimer;
  updateVoiceTimer(&actor, false);
  actor.UpdateSoundCallBack(false);
  const int after = runtime.soundCallBackSet;
  // the end shows as the timer's run-out across the pair (voice v2: the
  // state byte passes 1 and back to idle INSIDE one pair call, 37752
  // setting it and UpdateSoundCallBack handling it, so a before-and-after
  // read of the state alone saw nothing in P7 v1)
  const bool ended = (timerBefore > 0.f && runtime.voiceTimer <= 0.f) ||
    ((state == 1 || state == 2) && after != state);
  if (ended) {
    logger::info("[verb:npc-stream] line on {:x} ended (state {} -> {}, "
                 "timer {:.2f} -> {:.2f})",
                 actor.formID, state, after, timerBefore, runtime.voiceTimer);
  }
  // an info's later
  // response lines start from the AI update's SayTopic with a null topic
  // while the high process still marks the item in progress (greetingPlayer,
  // HighProcessData.h:337) and a response remains (DialogueItem.h's
  // currentResponse), a call an AI-off puppet never makes, so its answer
  // stopped after the first line. The puppet's own
  // continuation: once the pair has ended a line and the mark still stands
  // with a response left, the same call, the lip load synchronous (voice
  // v3's flag), which plays the item's current response, raises a BEGIN this
  // seat ignores and advances; the last line's END clears the mark and the
  // loop stops by itself. The engine's busy test (37266, the read; SayCut.h
  // Busy): not free while the two voice bits are not both set or the timer
  // runs.
  auto* high = runtime.currentProcess ? runtime.currentProcess->high : nullptr;
  if (ended && high && high->greetingPlayer && high->greetTopic &&
      high->greetTopic->currentResponse) {
    const SayCut::Voice voice{ (runtime.boolBits.underlying() & 0x180) ==
                                 0x180,
                               runtime.soundCallBackSet, runtime.voiceTimer };
    if (!SayCut::Busy(voice)) {
      REL::Relocation<SayTopicFn> say{ Offsets::Voice::SayTopic };
      const bool went = say(runtime.currentProcess, &actor, nullptr, nullptr,
                            false, high->unk45C != 0, false, false);
      // the engine's facts
      // after the call, as sayTopicInfo logs its own, so the probe reads
      // which path the second response took (state 3 the lip path, a live
      // handle or a running timer the sound path, neither inaudible)
      const bool handleAfter = high->soundHandles[0].IsValid();
      logger::info("[verb:npc-stream] line on {:x} continued: the item's "
                   "next response {} (info {:x}; state {}, timer {:.2f}, "
                   "handle {} after)",
                   actor.formID, went ? "started" : "refused",
                   high->greetTopic->info ? high->greetTopic->info->formID
                                          : 0u,
                   runtime.soundCallBackSet, runtime.voiceTimer,
                   handleAfter ? "live" : "none");
    }
  }
}

// Puppets.h's SetPackageCells: the cell a package
// location names, by CommonLibSSE-NG's PackageLocation (PackageLocation.h:
// locType, data): near a reference, that reference's cell (its handle
// resolved here on the game thread); in a cell, the cell. Every other kind
// names no cell here (0)
uint32_t CellOfPackageLocation(const RE::PackageLocation* location)
{
  if (!location) {
    return 0;
  }
  switch (location->locType.get()) {
    case RE::PackageLocation::Type::kNearReference: {
      const auto ref = location->data.refHandle.get();
      const auto* cell = ref ? ref->GetParentCell() : nullptr;
      return cell ? cell->formID : 0;
    }
    case RE::PackageLocation::Type::kInCell: {
      const auto* form = location->data.object;
      return form && form->Is(RE::FormType::Cell) ? form->formID : 0;
    }
    default:
      return 0;
  }
}

// the cells `actor`'s running package names: its own location (packLoc, a
// pre-template package's) and every Location input of its data (a
// template-built package's, TESCustomPackageData's list, the procedure's
// inputs as the CK names them). The code assumes BGSPackageDataLocation's
// `pointer` sits where CommonLibSSE-NG's layout puts it (its offset is
// marked unread there, BGSPackageDataPointerTemplate.h), so a Location
// input reads its PackageLocation through it
std::vector<uint32_t> PackageCellsOf(RE::Actor& actor)
{
  std::vector<uint32_t> cells;
  const auto* package = actor.GetCurrentPackage();
  if (!package) {
    return cells;
  }
  const auto add = [&cells](uint32_t cell) {
    if (cell != 0 &&
        std::find(cells.begin(), cells.end(), cell) == cells.end()) {
      cells.push_back(cell);
    }
  };
  add(CellOfPackageLocation(package->packLoc));
  if (auto* custom = skyrim_cast<RE::TESCustomPackageData*>(package->data)) {
    for (std::uint16_t i = 0; i < custom->data.dataSize; ++i) {
      auto* input = custom->data.data ? custom->data.data[i] : nullptr;
      if (auto* location = skyrim_cast<RE::BGSPackageDataLocation*>(input)) {
        add(CellOfPackageLocation(location->pointer));
      }
    }
  }
  return cells;
}

void QueueActorAnimationReplacement(RE::ProcessLists* lists, void* jobs)
{
  g_queueActorAnimationOriginal(lists, jobs);
  if (!lists) {
    return;
  }
  // the high-process actors by form id, for the roster and the demote poll
  // (Puppets.h): read here on the game thread where the engine owns the
  // list, a few dozen handles a frame
  {
    std::vector<uint32_t> ids;
    ids.reserve(lists->highActorHandles.size());
    std::unordered_map<uint32_t, std::vector<uint32_t>> packageCells;
    std::vector<uint32_t> interrupted;
    std::unordered_map<uint32_t, uint32_t> currentPackages;
    std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>>
      currentFurniture;
    std::vector<Puppets::FigureAt> figures;
    for (const auto& handle : lists->highActorHandles) {
      auto actor = handle.get();
      if (actor) {
        ids.push_back(actor->formID);
        if (IsPlayerFigure(*actor)) {
          const RE::NiPoint3 at = actor->GetPosition();
          figures.push_back(Puppets::FigureAt{ handle.native_handle(), at.x,
                                               at.y, at.z, actor->formID });
        }
        auto cells = PackageCellsOf(*actor);
        if (!cells.empty()) {
          packageCells.emplace(actor->formID, std::move(cells));
        }
        const auto* package = actor->GetCurrentPackage();
        currentPackages.emplace(actor->formID, package ? package->formID : 0u);
        uint32_t furnitureId = 0;
        uint32_t marker = 0xffffffff;
        if (auto* process = actor->GetActorRuntimeData().currentProcess) {
          if (auto occupied = process->GetOccupiedFurniture().get()) {
            furnitureId = occupied->formID;
            if (process->middleHigh) {
              marker = process->middleHigh->currentFurnitureMarkerID;
            }
          }
        }
        currentFurniture.emplace(actor->formID,
                                 std::make_pair(furnitureId, marker));
        if (package &&
            InterruptPackage::Is(package->packData.packType.get())) {
          interrupted.push_back(actor->formID);
        }
      }
    }
    Puppets::SetHighActors(std::move(ids));
    Puppets::SetPackageCells(std::move(packageCells));
    Puppets::SetInterrupted(std::move(interrupted));
    Puppets::SetCurrentPackages(std::move(currentPackages));
    Puppets::SetCurrentFurniture(std::move(currentFurniture));
    Puppets::SetFigures(std::move(figures));
  }
  if (!jobs || Puppets::Count() == 0) {
    return;
  }
  REL::Relocation<JobListPushFn> push{ Offsets::Hooks::JobListPush };
  auto* job =
    reinterpret_cast<void*>(Offsets::Hooks::ActorAnimationJob.address());
  for (const auto& handle : lists->highActorHandles) {
    auto actor = handle.get();
    if (actor && AnimatesAsPuppet(*actor)) {
      push(jobs, job, handle.native_handle(), 0);
      DriveVoice(*actor);
    }
  }
}

// A puppet's heading is turned toward its sample's in the Move detour, every
// frame: at the host's turn rate, so it turns as the host's actor did, and
// never slower than closing the gap within kHeadingCatchUpS, so the end of a
// turn (or a sample from a sender with no rate) still arrives before the
// next sample of an actor sampled at the far rate (skymp5-client
// movementSettings.ts farMovementMs, 500); never past the heading. Writes
// through Actor::SetRotationZ (CommonLibSSE-NG src/RE/A/Actor.cpp:1060,
// 37230), the call the engine's own movement step turns an actor with.
constexpr float kHeadingCatchUpS = 0.5f;
// a smaller gap is left alone, so a puppet at its heading is not written
constexpr float kHeadingMinGapRad = 0.0017453292f;

// this frame's turn toward a gap of gapRad, signed as the gap
float HeadingStep(float gapRad, float turnRateDeg, float delta)
{
  constexpr float kDegToRad = 0.017453292f;
  const float rate = std::max(std::fabs(turnRateDeg) * kDegToRad,
                              std::fabs(gapRad) / kHeadingCatchUpS);
  const float step = std::min(std::fabs(gapRad), rate * delta);
  return gapRad < 0.f ? -step : step;
}

// A body is its ragdoll's and the knock's, not the sample's: a dead,
// ragdolled or knocked puppet is not turned.
void TurnTowardHeading(RE::Actor& actor, const Puppets::Locomotion& sample,
                       float delta)
{
  if (actor.IsDead() || actor.IsInRagdollState() ||
      actor.AsActorState()->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal) {
    return;
  }
  constexpr float kDegToRad = 0.017453292f;
  constexpr float kPi = 3.14159265f;
  constexpr float kTwoPi = 6.2831853f;
  const float current = actor.GetAngleZ();
  float gap = std::fmod(sample.headingDeg * kDegToRad - current, kTwoPi);
  if (gap > kPi) {
    gap -= kTwoPi;
  } else if (gap < -kPi) {
    gap += kTwoPi;
  }
  if (std::fabs(gap) < kHeadingMinGapRad) {
    return;
  }
  float heading =
    std::fmod(current + HeadingStep(gap, sample.turnRateDeg, delta), kTwoPi);
  if (heading < 0.f) {
    heading += kTwoPi;
  }
  actor.SetRotationZ(heading);
}

// Hook 3. A puppet's movement is the relay's, so the engine's step is not
// run for it. Skyrim Together's plain early return left the character
// controller's step time at zero (the rigid-body controller
// divides a velocity change by stepInfo.deltaTime in SetLinearVelocity and
// SetPosition, so every relayed warp divided by zero and nearby bodies
// glided). The step time is stamped only inside the
// controller's own simulate (78275), reached through Actor::Move (vtable
// 0xC8, 37507), which 37356 itself calls with a zero translation for
// ragdolled actors and sitting riders. So a puppet gets Move(delta, zero):
// the controller ticks and stamps its step at rest where the relay last
// warped it, gravity settles it to the ground, and the divisions stay
// finite; the step's own output, rotation and feedback are skipped. The
// precondition is the engine's: a controller and an attached cell (the
// not-attached path never Moves).
// the locomotion fields as this frame's step left them,
// stored for the getActorLocomotion export: for an actor this game simulates
// its engine's own (sampled after the engine's step, what a host reports),
// for a puppet the relay's feed as the branch below wrote it (what its
// graph's Speed, Direction and TurnDelta channels poll, re-puppet-
// locomotion.md: the watcher's half of the lab's read). In
// setPuppetLocomotion's units: the move direction wrapped into
// [0, 2 pi) and in degrees, the turn rate the negated rotationSpeed.z in
// degrees per second (the puppet branch writes rotationSpeed.z =
// -turnRateDeg in radians). A host's graph variables were the source before:
// "Speed" for a game-file actor, "SpeedSampled" for a runtime one
// (skymp5-client movementGet.ts); a flame atronach's SpeedSampled read 0
// on its owner (its copy moved by the watcher's settle alone,
// the receiver's path for a Standing record)
void SampleStepLocomotion(RE::Actor& actor)
{
  auto* process = actor.GetActorRuntimeData().currentProcess;
  auto* mh = process ? process->middleHigh : nullptr;
  if (!mh) {
    return;
  }
  constexpr float kRadToDeg = 57.29578f;
  constexpr float kTwoPi = 6.2831853f;
  float direction = std::fmod(mh->rotation.z, kTwoPi);
  if (direction < 0.f) {
    direction += kTwoPi;
  }
  Puppets::Locomotion sample;
  sample.speed = mh->currentMovementSpeed;
  sample.directionDeg = direction * kRadToDeg;
  sample.turnRateDeg = -mh->rotationSpeed.z * kRadToDeg;
  Puppets::SetStepLocomotion(actor.formID, sample);
}

void MovementStepReplacement(RE::Actor* actor, float delta)
{
  if (!actor || !Puppets::Is(actor->formID)) {
    g_movementStepOriginal(actor, delta);
    if (actor && Hosted::Is(actor->formID)) {
      SampleStepLocomotion(*actor);
    }
    return;
  }
  auto* cell = actor->GetParentCell();
  auto* controller = actor->GetCharController();
  if (!actor->GetActorRuntimeData().currentProcess || !controller || !cell ||
      cell->cellState.get() != RE::TESObjectCELL::CellState::kAttached) {
    return;
  }
  if (actor->IsInRagdollState()) {
    controller->flags.set(RE::CHARACTER_FLAGS::kFollowRagdoll);
  }
  actor->Move(delta, RE::NiPoint3{ 0.f, 0.f, 0.f });

  // R2: the graph's
  // Speed, Direction and TurnDelta are Actor data channels polled at every
  // graph tick from MiddleHighProcessData::currentMovementSpeed (:197),
  // rotation.z (:138, the move direction feedback in radians clockwise from
  // the facing) and rotationSpeed.z (:139), fields only the skipped step
  // and its feedback tail write; a Papyrus SetAnimationVariableFloat lives
  // less than a frame (the channel push rewrites the slot before the step).
  // So the host's relayed sample is written here, every frame, before the
  // animation stage polls (the stage order assumed); the
  // Speed channel's own threshold at 5.0 then raises moveStart and moveStop,
  // and the Direction channel the move direction actions, as for a live
  // actor. unk2AC is TargetSpeed's source
  // (:198; the graph is taken to read it).
  Puppets::Locomotion sample;
  if (Puppets::GetLocomotion(actor->formID, sample)) {
    if (auto* mh = actor->GetActorRuntimeData().currentProcess->middleHigh) {
      constexpr float kDegToRad = 0.017453292f;
      constexpr float kTwoPi = 6.2831853f;
      float direction = sample.directionDeg * kDegToRad;
      direction = std::fmod(direction, kTwoPi);
      if (direction < 0.f) {
        direction += kTwoPi;
      }
      // a stale sample (no newer one within its own window, staleMs) is a
      // standing record: the host sends a changed sample every 130 ms while
      // the actor moves near another player and every 500 ms far from all of
      // them, and the window follows that cadence, so a walk never goes stale
      // while it is one
      const bool stale = Puppets::NowMs() - sample.stampMs > sample.staleMs;
      const float speed = stale ? 0.f : sample.speed;
      mh->currentMovementSpeed = speed;
      mh->unk2AC = speed;
      mh->rotation.z = direction;
      mh->rotationSpeed.z = -sample.turnRateDeg * kDegToRad;
      // the heading, from a fresh sample alone: a puppet the relay no
      // longer feeds keeps the heading it reached
      if (!stale && sample.hasHeading) {
        TurnTowardHeading(*actor, sample, delta);
      }
    }
  }
  // the fields as this frame left them, the relay's feed on a puppet: what
  // its graph's channels poll, the watcher's half of the lab's read
  SampleStepLocomotion(*actor);
}
}

void Puppets::InstallHooks()
{
  if (!REL::Module::IsAE()) {
    return;
  }
  auto* handler = Frida::HookHandler::GetSingleton();
  const bool animation =
    handler->Replace(Offsets::Hooks::QueueActorAnimation.address(),
                     reinterpret_cast<void*>(&QueueActorAnimationReplacement),
                     reinterpret_cast<void**>(&g_queueActorAnimationOriginal));
  const bool movement =
    handler->Replace(Offsets::Hooks::ActorMovementStep.address(),
                     reinterpret_cast<void*>(&MovementStepReplacement),
                     reinterpret_cast<void**>(&g_movementStepOriginal));
  // the simulated actors' locomotion is sampled inside the step's detour
  // alone: without it getActorLocomotion answers null and the
  // client keeps its graph reads
  Puppets::SetMovementSampled(movement);
  logger::info("[verb:npc-puppet] detours installed: animation queue {}, "
               "movement step {}",
               animation, movement);
}
