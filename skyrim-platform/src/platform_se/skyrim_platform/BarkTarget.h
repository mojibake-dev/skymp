#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

// Whom an NPC's bark is aimed at (the bark hook, Hooks.cpp; ADR-094). The
// engine's barks (an NPC's flee and trespass lines) each test their game's
// player and then speak toward it through one say call (Address Library
// 39333: process, actor, dialogue type, subtype, target as the fifth
// argument), whose target each bark sets right before the call from the
// player's own pointer. The hook stands at the say call's entry, for a call
// that returns into one of the barks. As the engine has it, a bark is
// aimed at the engine's own player; on a game with other players' figures, at
// the player nearest the speaker (Aim).
namespace BarkTarget {

// a bark's say call, by the function that makes it (its Address Library id)
// and the offset of the instruction after the call from that function's
// entry, read from Ghidra's listings of 1.6.1170
struct Bark
{
  std::uint32_t function = 0;
  std::uint32_t returnOffset = 0;
};

// the flee barks (Subtype kFlee, 30: 28555, 28556, 39641) and the trespass
// barks (kTrespass, 49: 39442, 39667, 39674), each setting the target from
// the player's pointer right before its say call
inline constexpr std::array<Bark, 6> kBarks = { {
  { 28555, 0xaf },
  { 28556, 0x1a0 },
  { 39641, 0x4a4 },
  { 39442, 0xbd },
  { 39667, 0x4d4 },
  { 39674, 0x160 },
} };

// whether the call ending before `returnAddress` is the 5-byte `call rel32`
// to `target` (code points at the call's first byte)
inline bool CallsTarget(const std::uint8_t* code, std::uintptr_t returnAddress,
                        std::uintptr_t target)
{
  if (code[0] != 0xe8) {
    return false;
  }
  std::int32_t rel;
  std::memcpy(&rel, code + 1, sizeof(rel));
  return returnAddress + static_cast<std::intptr_t>(rel) == target;
}

// an actor a bark may be aimed at, with its position
struct Candidate
{
  std::uintptr_t ref = 0;
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

inline float SquaredDistance(const Candidate& a, const Candidate& b)
{
  const float dx = b.x - a.x;
  const float dy = b.y - a.y;
  const float dz = b.z - a.z;
  return dx * dx + dy * dy + dz * dz;
}

// the actor the bark is aimed at: the player nearest the speaker, the
// engine's own or another player's figure, the engine's own on a tie (a
// bark's lines then see that player as their target, and the conditions
// hook answers "the player" in them with it). A speaker that is itself a
// figure, its candidate carrying its handle, is never aimed at itself: this
// game's engine runs a figure's AI update, its hello included, and the
// figure's own distance, 0, would win every time
inline std::uintptr_t Aim(const Candidate& speaker,
                          const Candidate& enginePlayer,
                          const std::vector<Candidate>& figures)
{
  std::uintptr_t aim = enginePlayer.ref;
  float best = SquaredDistance(speaker, enginePlayer);
  for (const Candidate& figure : figures) {
    if (figure.ref == 0 || figure.ref == speaker.ref) {
      continue;
    }
    const float d = SquaredDistance(speaker, figure);
    if (d < best) {
      best = d;
      aim = figure.ref;
    }
  }
  return aim;
}

// the hello on an actor's AI update (Address Library 39632): it greets only
// the player its tests pass, and three of them are about that player as the
// greeted target, each a 5-byte call whose target argument is loaded from the
// player global (Address Library 403521) right before: the speaker's
// detection of it (Actor::RequestDetectionLevel, 37764, its second argument),
// 37762 (its second) and its squared distance (19824, its first), compared
// with fAIMinGreetingDistance's square; by the callee and the offset of the
// instruction after its call from 39632's entry, read from Ghidra's listing
// of 1.6.1170. Its tests of the engine's player's own state (an AI
// conversation, a greeting under way, combat, trespassing) stay the engine's:
// two read fields only PlayerCharacter has
struct HelloTest
{
  std::uint32_t callee = 0;
  std::uint32_t returnOffset = 0;
};
inline constexpr std::uint32_t kHelloFunction = 39632;
inline constexpr std::array<HelloTest, 3> kHelloTests = { {
  { 37764, 0x184 },
  { 37762, 0x20a },
  { 19824, 0x1c7 },
} };

// the player a hello's tests of whom it greets are asked of: the figure
// nearest the speaker when one stands nearer than the engine's own player
// (Aim, the barks' and the greeting's own rule), else 0, the engine's own
// player, its tests untouched
inline std::uintptr_t HelloPlayer(const Candidate& speaker,
                                  const Candidate& enginePlayer,
                                  const std::vector<Candidate>& figures)
{
  const std::uintptr_t aim = Aim(speaker, enginePlayer, figures);
  return aim == enginePlayer.ref ? 0 : aim;
}

// the acting scope a hello's call runs in (PlayerContext::t_scopeFigure),
// given the address of the figure it greets (0 for the engine's own player)
// and the scope it was called in: the figure it greets, so the line its
// greeting picks (19519, inside the greeting 37367, which the hello calls)
// answers its conditions about the player (GetPCIsRace, GetPCIsSex,
// GetPCInFaction, the player as subject or parameter) with that figure
// (ADR-094); the scope it was called in when it greets the engine's own player
inline std::uintptr_t HelloScope(std::uintptr_t helloFigure,
                                 std::uintptr_t outerScope)
{
  return helloFigure != 0 ? helloFigure : outerScope;
}

// the hello's one call of the greeting (37367), the speaker in RCX and no
// line given in EDX, by the offset of the instruction after it from 39632's
// entry, read from Ghidra's listing of 1.6.1170
inline constexpr HelloTest kHelloGreeting = { 37367, 0x2c2 };

// whether a hello's greeting starts the speaker's greeting timer itself once
// the engine's greeting returns, given whether the hello greets another
// player's figure and whether the greeting said a line (the second say
// wrapper ran from it). The hello calls the greeting while whom it greets
// stands within fAIMinGreetingDistance and the speaker's greeting timer
// (HighProcessData::greetingTimer, CommonLibSSE-NG
// include/RE/H/HighProcessData.h:283) has run out; the greeting asks its pick
// (19519) for a line, and only after it says one does it start that timer
// (39413, with fAIGreetingTimer's value). A speaker with no line for whom it
// greets leaves the timer run out, and its hello walks the whole pick again
// on every AI update while whom it greets stays near. A greeting of a figure
// that says nothing starts the timer as a said line would; the engine's own
// player's greeting stays the engine's. Read from Ghidra's decompiles of
// 1.6.1170's 39632, 37367 and 39413
inline bool StartsGreetingTimer(bool greetsFigure, bool lineSaid)
{
  return greetsFigure && !lineSaid;
}

// an NPC's greeting (the hello): the function that greets (Address Library
// 37367) writes its game's player's handle to the speaker's
// dialogueItemTarget (CommonLibSSE-NG include/RE/A/Actor.h,
// ACTOR_RUNTIME_DATA) and then calls the second say wrapper (39162), which
// speaks to that handle on either process path; the instruction after that
// call, from 37367's entry, read from Ghidra's listing of 1.6.1170
inline constexpr Bark kHello = { 37367, 0x10f };

// the handle a greeting speaks to, given `current`, the speaker's dialogue
// target at the say wrapper's entry: when that is the engine's own player,
// the handle of the player nearest the speaker (Aim; each figure's candidate
// carries its handle), the engine's own player's on a tie; any other target
// is left as it is. The greeting's decision (its game's player detected and
// within greeting distance) and the greet target the greeting function sets
// stay the engine's own
inline std::uint32_t GreetingTarget(std::uint32_t current,
                                    std::uint32_t enginePlayerHandle,
                                    const Candidate& speaker,
                                    const Candidate& enginePlayer,
                                    const std::vector<Candidate>& figures)
{
  if (current != enginePlayerHandle) {
    return current;
  }
  const std::uintptr_t aim = Aim(speaker, enginePlayer, figures);
  if (aim == enginePlayer.ref) {
    return current;
  }
  return static_cast<std::uint32_t>(aim);
}
}
