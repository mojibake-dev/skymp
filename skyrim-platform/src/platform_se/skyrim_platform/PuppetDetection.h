#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// Whose answer the engine's detection reader gives on this game (the hook on
// Actor::RequestDetectionLevel, CommonLibSSE-NG include/RE/A/Actor.h:619,
// FridaHooks.cpp). The reader returns the detector's own knowledge of the
// target (its ActorKnowledge's DetectionState::level, CommonLibSSE-NG
// include/RE/D/DetectionState.h), which the detector's AI fills, and -1000
// for a detector that is not a high process. A puppet's AI is off on this
// game, so it never fills a level for this game's player, and a theft in its
// full view finds no witness in the thief's StealAlarm. The actor's host
// computes that level (its CalculateDetection, where another player's figure
// counts as the player) and relays it in HostedActorState; a puppet's
// detection of this game's own player answers that relayed level. Every other
// detector and target keeps the engine's own answer.
namespace PuppetDetection {

// RequestDetectionLevel's answer for a detector with no state (0xfffffc18)
inline constexpr std::int32_t kUndetected = -1000;

// the level the actor's host last relayed for its detection of this game's
// player, if any came since it became a puppet here
struct Relayed
{
  bool has = false;
  std::int32_t level = kUndetected;
};

// undetected when the detector is another player's figure and the target this
// game's own player: no figure ever witnesses a crime. In Skyrim alone there
// is no second player to see one, and a figure runs its AI update here, its
// detection included, so its knowledge of this game's player would make it
// the witness of every theft, trespass and broken lockpick in its view. The
// relayed level when the detector is a puppet and the target this game's own
// player, and the host relayed one; nothing, the engine's own answer,
// otherwise
inline std::optional<std::int32_t> Answer(bool targetIsPlayer,
                                          bool detectorIsPuppet,
                                          bool detectorIsFigure,
                                          const Relayed& relayed)
{
  if (targetIsPlayer && detectorIsFigure) {
    return kUndetected;
  }
  if (!targetIsPlayer || !detectorIsPuppet || !relayed.has) {
    return std::nullopt;
  }
  return relayed.level;
}

// the stealth eye's answer for this game's player (the replacement of
// ProcessLists::RequestHighestDetectionLevelAgainstActor, Address Library
// 41408, CommonLibSSE-NG src/RE/P/ProcessLists.cpp:89-92): the scan reads each
// high actor's own detection state of the player, which a puppet never fills
// here, so its highest level is the engine's own or any puppet's relayed
// level, whichever is higher
inline std::int32_t HighestWithRelayed(std::int32_t engineHighest,
                                       const std::int32_t* relayed,
                                       std::size_t count)
{
  std::int32_t highest = engineHighest;
  for (std::size_t i = 0; relayed && i < count; ++i) {
    if (relayed[i] > highest) {
      highest = relayed[i];
    }
  }
  return highest;
}

// one member of a combat group, as the group's stand-in pass reads it
struct GroupMember
{
  std::uint32_t formId = 0;
  bool isPuppet = false;
  Relayed relayed;
};

// a detection level handed to a combat group's detection update for one member
struct StandIn
{
  std::uint32_t member = 0;
  std::int32_t level = kUndetected;
};

// the levels this game hands a combat group's detection update for one of its
// targets after the engine's own stand-in pass (the replacement of the
// group's stand-in pass, Address Library 44804): a puppet's AI is off, so it
// never asks for detection and its group's target stays undetected until it
// is lost; each puppet member's level of this game's player is its host's
// relayed level (Answer), in the members' order
inline std::vector<StandIn> StandIns(bool targetIsPlayer,
                                     const std::vector<GroupMember>& members)
{
  std::vector<StandIn> out;
  for (const auto& member : members) {
    if (const auto level =
          Answer(targetIsPlayer, member.isPuppet, false, member.relayed)) {
      out.push_back({ member.formId, *level });
    }
  }
  return out;
}

}
