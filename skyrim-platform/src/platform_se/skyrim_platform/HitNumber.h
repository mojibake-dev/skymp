#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>

// The damage the engine hands its damage writer for a weapon hit (the hit
// number hook, Hooks.cpp; ADR-093). ProcessHitVictim
// (Address Library 38586, 0x6b7bc0 on 1.6.1170) calls the writer DamageActor
// (37335) with the victim in RCX, its HitData's totalDamage in XMM1 and the
// attacker in R8, for melee and every projectile alike; the hook notes that
// number per attacker and victim, and the hit report the client sends for the
// same hit takes it.
namespace HitNumber {

struct Note
{
  std::uint32_t attacker = 0;
  std::uint32_t victim = 0;
  float damage = 0.f;
  std::uint64_t atMs = 0;
  // the order the notes were written in
  std::uint64_t seq = 0;
  bool taken = true;
};

// the notes of the last weapon hits on this game, the newest written over the
// oldest
class Notes
{
public:
  static constexpr std::size_t kSize = 32;

  // a hit's number as the writer's call carries it
  void Put(std::uint32_t attacker, std::uint32_t victim, float damage,
           std::uint64_t nowMs)
  {
    notes[next] = Note{ attacker, victim, damage, nowMs, ++written, false };
    next = (next + 1) % kSize;
  }

  // the newest untaken note of the pair no older than maxAgeMs, taken once
  std::optional<float> Take(std::uint32_t attacker, std::uint32_t victim,
                            std::uint64_t nowMs, std::uint64_t maxAgeMs)
  {
    Note* newest = nullptr;
    for (auto& note : notes) {
      if (note.taken || note.attacker != attacker || note.victim != victim ||
          note.atMs > nowMs || nowMs - note.atMs > maxAgeMs) {
        continue;
      }
      if (!newest || note.seq > newest->seq) {
        newest = &note;
      }
    }
    if (!newest) {
      return std::nullopt;
    }
    newest->taken = true;
    return newest->damage;
  }

private:
  std::array<Note, kSize> notes{};
  std::size_t next = 0;
  std::uint64_t written = 0;
};

// ProcessHitVictim's code, read from Ghidra's listing of 1.6.1170: the
// HitData (r13) has its totalDamage (+0x50, CommonLibSSE-NG
// include/RE/H/HitData.h:63) loaded into xmm10 at +0x290, which nothing writes
// again before the writer's call
//   +0x290  f3 45 0f 10 55 50    movss  xmm10, [r13+0x50]
//   +0x49a  45 33 c9             xor    r9d, r9d
//   +0x49d  4c 8b c3             mov    r8, rbx          the attacker
//   +0x4a0  41 0f 28 ca          movaps xmm1, xmm10      the damage
//   +0x4a4  49 8b cf             mov    rcx, r15         the victim
//   +0x4a7  e8 d32               call   DamageActor
//   +0x4ac  84 c0                test   al, al
inline constexpr std::size_t kDamageLoad = 0x290;
inline constexpr std::array<std::uint8_t, 6> kDamageLoadBytes = { 0xf3, 0x45,
                                                                  0x0f, 0x10,
                                                                  0x55, 0x50 };
inline constexpr std::size_t kWindow = 0x49a;
inline constexpr std::size_t kWriterCall = 0x4a7;
inline constexpr std::array<std::uint8_t, 20> kWindowBytes = {
  0x45, 0x33, 0xc9, 0x4c, 0x8b, 0xc3, 0x41, 0x0f, 0x28, 0xca,
  0x49, 0x8b, 0xcf, 0xe8, 0xb4, 0xec, 0xfa, 0xff, 0x84, 0xc0
};
// the bytes the hook reads, from the function's entry
inline constexpr std::size_t kCodeSize = kWindow + kWindowBytes.size();

struct Found
{
  // the function the writer's call reaches (DamageActor's address)
  std::uintptr_t writer = 0;
};

// the two sites read from the function's code (kCodeSize bytes from its
// entry, the function at `entry`): the writer the call reaches, RIP-relative,
// or nothing when either site's bytes differ from the ones above, and then
// nothing is written
inline std::optional<Found> Find(const std::uint8_t* code,
                                 std::uintptr_t entry)
{
  if (std::memcmp(code + kDamageLoad, kDamageLoadBytes.data(),
                  kDamageLoadBytes.size()) != 0 ||
      std::memcmp(code + kWindow, kWindowBytes.data(), kWindowBytes.size()) !=
        0) {
    return std::nullopt;
  }
  std::int32_t d;
  std::memcpy(&d, code + kWriterCall + 1, sizeof(d));
  Found f;
  f.writer = entry + kWriterCall + 5 + d;
  return f;
}
}
