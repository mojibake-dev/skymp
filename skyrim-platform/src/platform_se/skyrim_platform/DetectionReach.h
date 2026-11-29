#pragma once
#include "FigureNoise.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>

// How far from its player the engine runs an actor's detection (the reach
// hook on the detection queue, Hooks.cpp). The queue's processor (Address
// Library 42742, 0x7b0710 on 1.6.1170) computes CalculateDetection (37774)
// for a detector and a target only when the detector is within 8192 units
// of the reference its player load names and the target within 8192 units
// of the detector; any other pair is stored undetected (-1000). The engine
// names its own player there, so an actor more than 8192 units from this
// game's player detects no one, however near the target stands. Another
// player's figure is that player on this game, so the hook measures a
// detector's reach to a figure from the figure, as the engine measures its
// reach to its own player from the player.
namespace DetectionReach {

struct Point
{
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

// the reach, squared, as the processor compares it: the float 0x4c800000
// (8192 squared) it loads into xmm7 at +0x1f3 from 0x18b93e0
inline constexpr float kReachSquared = 8192.0f * 8192.0f;

// the squared distance the processor's helper (0x29b690) answers for two
// points in one world
inline float SquaredDistance(const Point& a, const Point& b)
{
  const float dx = b.x - a.x;
  const float dy = b.y - a.y;
  const float dz = b.z - a.z;
  return dx * dx + dy * dy + dz * dz;
}

// the processor's test for one pair, all three in one world: the detector
// within reach of the reference the player load names (+0x4fd, `comiss
// xmm0, xmm7` and `jbe`), then the target within reach of the detector
// (+0x520)
inline bool WithinReach(const Point& detector, const Point& measuredFrom,
                        const Point& target)
{
  return SquaredDistance(detector, measuredFrom) <= kReachSquared &&
    SquaredDistance(detector, target) <= kReachSquared;
}

// the reference whose position the player load hands the position getter
// for a pair, in place of the player its own instruction loaded: the target
// itself when it counts as the player (FigureNoise::CountsAsPlayer: the
// engine's own player, and another player's figure, which is that player on
// this game), else the engine's player
inline std::uintptr_t MeasuredFrom(const FigureNoise::Target& t,
                                   std::uintptr_t target,
                                   std::uintptr_t player)
{
  return FigureNoise::ComparedWith(t, target, player);
}

// the processor's code from +0x4a7, read from Ghidra's listing of 1.6.1170:
// the pair's target is loaded into rbx and kept there through the player's
// position call (no jump lands inside the window but its own at +0x4d0,
// which goes to +0x4d7)
//   +0x4a7  48 8b 5c 24 68         mov  rbx, [rsp+0x68]   the target
//   +0x4b1  48 8b 44 24 70         mov  rax, [rsp+0x70]   the detector
//   +0x4bb  48 85 db               test rbx, rbx
//   +0x4c9  f7 43 10 20 08 00 00   test dword [rbx+0x10], 0x820
//   +0x4d7  48 8d 55 e8            lea  rdx, [rbp-0x18]
//   +0x4db  48 8b 4c 24 70         mov  rcx, [rsp+0x70]
//   +0x4e0  e8 d32                 call the position getter: the detector's
//   +0x4e5  48 8d 55 00            lea  rdx, [rbp]
//   +0x4e9  48 8b 0d d32           mov  rcx, [player]
//   +0x4f0  e8 d32                 call the position getter: the player's
//   +0x4f5  48 8d 55 00            lea  rdx, [rbp]
//   +0x4f9  48 8d 4d e8            lea  rcx, [rbp-0x18]
//   +0x4fd  e8 d32                 call the squared distance (0x29b690)
//   +0x502  0f 2f c7               comiss xmm0, xmm7
// The player load reads PlayerCharacter's singleton (CommonLibSSE-NG
// include/RE/Offsets.h:451, Address Library 403521). The position getter
// (0x2ea5e0) copies a reference's location (+0x54) and its world into the
// struct rdx names and returns that struct.
inline constexpr std::size_t kWindow = 0x4a7;
inline constexpr std::size_t kPlayerLoad = 0x4e9;
inline constexpr std::size_t kPositionCall = 0x4f0;
inline constexpr std::array<std::uint8_t, 94> kWindowBytes = {
  0x48, 0x8b, 0x5c, 0x24, 0x68, 0x83, 0xf8, 0x01, 0x76, 0x7e, 0x48, 0x8b,
  0x44, 0x24, 0x70, 0x48, 0x85, 0xc0, 0x74, 0x74, 0x48, 0x85, 0xdb, 0x74,
  0x6f, 0xf7, 0x40, 0x10, 0x20, 0x08, 0x00, 0x00, 0x75, 0x66, 0xf7, 0x43,
  0x10, 0x20, 0x08, 0x00, 0x00, 0x74, 0x05, 0x45, 0x32, 0xff, 0xeb, 0x64,
  0x48, 0x8d, 0x55, 0xe8, 0x48, 0x8b, 0x4c, 0x24, 0x70, 0xe8, 0xeb, 0x99,
  0xb3, 0xff, 0x48, 0x8d, 0x55, 0x00, 0x48, 0x8b, 0x0d, 0xf8, 0x68, 0x9d,
  0x02, 0xe8, 0xdb, 0x99, 0xb3, 0xff, 0x48, 0x8d, 0x55, 0x00, 0x48, 0x8d,
  0x4d, 0xe8, 0xe8, 0x7e, 0xaa, 0xae, 0xff, 0x0f, 0x2f, 0xc7
};
// the bytes the hook reads, from the function's entry
inline constexpr std::size_t kCodeSize = kWindow + kWindowBytes.size();

// the stub the player's position call is rewritten to call: `mov r8, rbx`
// passes the target as the third argument, and `jmp [rip]` goes to the
// function at `fn`, which returns to the site with the rcx and rdx the site
// set (the player and the struct)
inline std::array<std::uint8_t, 17> Stub(std::uint64_t fn)
{
  std::array<std::uint8_t, 17> s = { 0x4c, 0x8b, 0xc3, 0xff, 0x25,
                                     0x00, 0x00, 0x00, 0x00 };
  std::memcpy(s.data() + 9, &fn, sizeof(fn));
  return s;
}

struct Found
{
  // the global the player load reads
  std::uintptr_t playerSlot = 0;
  // the position getter the player's position call reaches
  std::uintptr_t position = 0;
};

// the window read from the processor's code (kCodeSize bytes from its entry,
// the function at `entry`): the player's global and the position getter,
// both RIP-relative, or nothing when the window's bytes differ from the ones
// above, and then nothing is written
inline std::optional<Found> Find(const std::uint8_t* code,
                                 std::uintptr_t entry)
{
  if (std::memcmp(code + kWindow, kWindowBytes.data(), kWindowBytes.size()) !=
      0) {
    return std::nullopt;
  }
  const auto ripTarget = [&](std::size_t insn, std::size_t dispAt,
                             std::size_t size) {
    std::int32_t d;
    std::memcpy(&d, code + insn + dispAt, sizeof(d));
    return entry + insn + size + d;
  };
  Found f;
  f.playerSlot = ripTarget(kPlayerLoad, 3, 7);
  f.position = ripTarget(kPositionCall, 1, 5);
  return f;
}
}
