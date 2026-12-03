#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <optional>
#include <unordered_set>

// The cell reset pass's visit of one reference (Address Library 19286, called
// once, from the pass 19084). A created reference (a form id above
// 0xFEFFFFFF, the engine's own test, 13783) that this game's view placed as
// the server's copy (another player's figure, a server-made NPC or object)
// lives as long as the record says (ADR-063, ADR-095), so the pass leaves it
// alone. A forced pass, which the arrest's step (40656) runs at once on a
// loaded jail cell, deletes every created reference no quest alias or quest
// item exempts, on that game alone. The engine's own creations (a projectile,
// an explosion, its own summon, its own script's placement) are not marked
// and the pass treats them as the engine does. The header is std only, so the
// server's T0 build reaches it by path.
namespace ResetVisit {

// whether this game holds the created reference with this form id as the
// server's copy: a view's copy marks it (setServerMirror) and its destroy
// takes the mark back
// the marked form ids, written by the export on the game thread and read by
// the pass on whichever thread loads a cell: a mutex-guarded set, the
// puppets' idiom (Puppets.h)
inline std::mutex g_mirrorsLock;
inline std::unordered_set<std::uint32_t> g_mirrors;

inline void SetMirror(std::uint32_t formId, bool mirror)
{
  std::lock_guard<std::mutex> lock(g_mirrorsLock);
  if (mirror) {
    g_mirrors.insert(formId);
  } else {
    g_mirrors.erase(formId);
  }
}

// whether the pass leaves the reference with this form id unvisited: a
// created reference this game holds as the server's copy
inline bool Skips(std::uint32_t formId)
{
  if (formId <= 0xFEFFFFFFu) {
    return false;
  }
  std::lock_guard<std::mutex> lock(g_mirrorsLock);
  return g_mirrors.count(formId) != 0;
}

// The pass's code around its call of the visitor, read from 1.6.1170's
// listing (offsets from 19084's entry):
//   +0x1f5  48 8d 55 e7       lea  rdx, [rbp-0x19]  the slot holding the
//                                                    reference, whose count
//                                                    the visitor owns and
//                                                    releases
//   +0x1f9  48 89 45 e7       mov  [rbp-0x19], rax
//   +0x1fd  48 8d 4d ff       lea  rcx, [rbp-0x1]   the pass's flag pointers
//   +0x201  e8 9a e5 00 00    call 19286
//   +0x206  32 d2             xor  dl, dl
// The walk compares the visitor's eax with 1 and goes on to the next
// reference only on 1; nothing reads the slot after the call.
inline constexpr std::size_t kWindow = 0x1f5;
inline constexpr std::size_t kVisitorCall = 0x201;
inline constexpr std::array<std::uint8_t, 19> kWindowBytes = {
  0x48, 0x8d, 0x55, 0xe7, 0x48, 0x89, 0x45, 0xe7, 0x48, 0x8d,
  0x4d, 0xff, 0xe8, 0x9a, 0xe5, 0x00, 0x00, 0x32, 0xd2
};
// the bytes the hook reads, from the pass's entry
inline constexpr std::size_t kCodeSize = kWindow + kWindowBytes.size();
// the visitor's answer that keeps the walk going
inline constexpr std::uint32_t kGoOn = 1;

struct Found
{
  // the function the visitor's call reaches (19286's address)
  std::uintptr_t visitor = 0;
};

// the visitor the call reaches, RIP-relative, read from the pass's code
// (kCodeSize bytes from its entry, the pass at `entry`), or nothing when the
// window's bytes differ from the ones above, and then nothing is written
inline std::optional<Found> Find(const std::uint8_t* code,
                                 std::uintptr_t entry)
{
  if (std::memcmp(code + kWindow, kWindowBytes.data(), kWindowBytes.size()) !=
      0) {
    return std::nullopt;
  }
  std::int32_t d;
  std::memcpy(&d, code + kVisitorCall + 1, sizeof(d));
  Found f;
  f.visitor = entry + kVisitorCall + 5 + d;
  return f;
}
}
