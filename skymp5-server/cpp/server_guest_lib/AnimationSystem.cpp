#include "AnimationSystem.h"
#include "ActiveMagicEffectsMap.h"
#include "AnimationData.h"
#include "MathUtils.h"
#include "MpActor.h"
#include "WorldState.h"
#include "libespm/espm.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <unordered_map>

AnimationSystem::AnimationSystem()
{
  animationCallbacks = {
    {
      "blockStart",
      [this](MpActor* actor) { actor->SetIsBlockActive(true); },
    },
    {
      "blockStop",
      [this](MpActor* actor) { actor->SetIsBlockActive(false); },
    }
  };
}

void AnimationSystem::Init(WorldState* pWorldState)
{
  if (!pWorldState) {
    spdlog::error("No worldState attached to animation system");
    return;
  }
  worldState = pWorldState;
}

void AnimationSystem::Process(MpActor* actor, const AnimationData& animData)
{
  // every power attack variant starts with this, whatever the hands and the
  // direction (attackPowerStartForward, attackPowerStart_2HMSprint, ...)
  static const CIString kPowerAttackStart = "attackPowerStart";
  CIString s = animData.animEventName.data();
  if (s.compare(0, kPowerAttackStart.size(), kPowerAttackStart) == 0) {
    lastPowerAttackStartTimePoints[actor->GetFormId()] =
      std::chrono::steady_clock::now();
  }
  // a bash's start (bashStart, its hit 951
  // ms later)
  static const CIString kBashStart = "bashStart";
  if (s.compare(0, kBashStart.size(), kBashStart) == 0) {
    lastBashStartTimePoints[actor->GetFormId()] =
      std::chrono::steady_clock::now();
  }
  // the attack itself, by its race's name for it: the start events the
  // masters' ATKE name
  // (attackStart, attackStartLeftHand, AttackStartH2HRight,
  // attackPowerStartForward, bashStart, bashPowerStart, ...)
  static const std::array<CIString, 4> kAttackStarts = {
    "attackStart", "attackPowerStart", "bashStart", "bashPowerStart"
  };
  for (const auto& prefix : kAttackStarts) {
    if (s.compare(0, prefix.size(), prefix) == 0) {
      std::string name(animData.animEventName.data());
      std::transform(name.begin(), name.end(), name.begin(),
                     [](unsigned char c) { return std::tolower(c); });
      lastAttackStartNames[actor->GetFormId()] = std::move(name);
      break;
    }
  }
  auto it = animationCallbacks.find(s);
  if (it == animationCallbacks.end()) {
    return;
  }
  it->second(actor);
}

void AnimationSystem::ClearInfo(MpActor* actor)
{
  lastPowerAttackStartTimePoints.erase(actor->GetFormId());
  lastBashStartTimePoints.erase(actor->GetFormId());
  lastAttackStartNames.erase(actor->GetFormId());
}

std::string AnimationSystem::GetLastAttackStartName(const MpActor& actor) const
{
  auto it = lastAttackStartNames.find(actor.GetFormId());
  return it == lastAttackStartNames.end() ? std::string() : it->second;
}

std::chrono::steady_clock::time_point AnimationSystem::GetLastBashStartTime(
  const MpActor& actor) const
{
  auto it = lastBashStartTimePoints.find(actor.GetFormId());
  if (it == lastBashStartTimePoints.end()) {
    return std::chrono::steady_clock::time_point();
  }
  return it->second;
}

std::chrono::steady_clock::time_point
AnimationSystem::GetLastPowerAttackStartTime(const MpActor& actor) const
{
  auto it = lastPowerAttackStartTimePoints.find(actor.GetFormId());
  if (it == lastPowerAttackStartTimePoints.end()) {
    return std::chrono::steady_clock::time_point();
  }
  return it->second;
}

bool AnimationSystem::IsWorldStateAttached() const noexcept
{
  return worldState != nullptr;
}
