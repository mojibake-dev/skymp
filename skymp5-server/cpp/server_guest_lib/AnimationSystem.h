#pragma once
#include "papyrus-vm/CIString.h"
#include <chrono>
#include <functional>
#include <string>
#include <unordered_map>

class MpActor;
class WorldState;
struct AnimationData;

class AnimationSystem
{
public:
  AnimationSystem();
  void Init(WorldState* worldState);
  void Process(MpActor* actor, const AnimationData& animData);
  void ClearInfo(MpActor* actor);

  // When the actor last started a power attack (any attackPowerStart event
  // its client sent), the epoch if never: the damage flag rule's fact
  std::chrono::steady_clock::time_point GetLastPowerAttackStartTime(
    const MpActor& actor) const;
  // When the actor last started a bash (bashStart), the epoch if never:
  // the damage flag rule's fact for a bash claim
  std::chrono::steady_clock::time_point GetLastBashStartTime(
    const MpActor& actor) const;
  // The last attack the actor started (an attackStart, attackPowerStart,
  // bashStart or bashPowerStart event, the name its race's ATKE gives it,
  // in lower case), empty if none: its stagger offset is that attack's
  std::string GetLastAttackStartName(const MpActor& actor) const;

private:
  using AnimationCallback = std::function<void(MpActor*)>;
  using AnimationCallbacks = CIMap<AnimationCallback>;
  using AnimationTimePoints =
    std::unordered_map<uint32_t, std::chrono::steady_clock::time_point>;

  bool IsWorldStateAttached() const noexcept;

private:
  AnimationCallbacks animationCallbacks;
  AnimationTimePoints lastPowerAttackStartTimePoints;
  AnimationTimePoints lastBashStartTimePoints;
  std::unordered_map<uint32_t, std::string> lastAttackStartNames;
  WorldState* worldState = nullptr;
};
