#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>

// Which player a condition is about (the conditions hook, Hooks.cpp;
// ADR-094). The engine holds one player and every
// condition that names "the player" reaches it: run on the player's
// reference, the player's reference as a parameter, or a function that reads
// the player itself (GetPCIsRace and its kin). TESConditionItem::IsTrue
// (Address Library 29924, CommonLibSSE-NG src/RE/T/TESCondition.cpp:49)
// resolves a condition's subject and its two parameters, then makes one call
// through the condition function table with them; the hook stands at that
// call. As the engine has it, "the player" in every evaluation is the
// engine's own player; on a game with other players' figures, an evaluation
// about one of them names that player instead (Choose).
namespace PlayerContext {

// one evaluation's actors, as addresses: the engine's own player, the
// figure of the acting scope this thread runs a native inside (0 for none),
// and the evaluation's own subject and target (ConditionCheckParams'
// actionRef and targetRef, CommonLibSSE-NG include/RE/T/TESCondition.h),
// each with whether it is another player's figure
struct Evaluation
{
  std::uintptr_t enginePlayer = 0;
  std::uintptr_t scopeFigure = 0;
  std::uintptr_t action = 0;
  bool actionIsFigure = false;
  std::uintptr_t target = 0;
  bool targetIsFigure = false;
};

// the player the evaluation is about: the acting scope's figure, inside one
// (a native the scope's stack runs: a relayed press, a quest stage another
// player's game set); else its subject, when that is the engine's own player
// (content about this game's own player, its perk while it attacks a figure)
// or a figure (a spell's effect on a figure); else a figure as its target (a
// guard's line spoken to a guest); else the engine's own player
inline std::uintptr_t Choose(const Evaluation& e)
{
  if (e.scopeFigure != 0) {
    return e.scopeFigure;
  }
  if (e.action != 0 && e.action == e.enginePlayer) {
    return e.enginePlayer;
  }
  if (e.action != 0 && e.actionIsFigure) {
    return e.action;
  }
  if (e.target != 0 && e.targetIsFigure) {
    return e.target;
  }
  return e.enginePlayer;
}

// what the hook does with a condition function about a player other than
// the engine's own: kPass calls it with that player wherever the engine's
// player stands as its subject or a parameter; kAskOf calls its twin (a
// function asked of its subject) with that player as the subject; kFalse
// answers 0
enum class Kind : std::uint8_t
{
  kPass,
  kAskOf,
  kFalse
};

struct Answer
{
  Kind kind = Kind::kPass;
  std::uint16_t twin = 0;
};

// the function's answer for a player other than the engine's own, by its id
// (CommonLibSSE-NG include/RE/T/TESCondition.h, FUNCTION_DATA::FunctionID):
// - the three that ask the player's own race, sex or faction ask them of the
//   player, through the function that asks them of its subject
// - the three about the subject's dialogue with the player are false: a
//   player's dialogue with an NPC runs on that player's own game, so on this
//   game the NPC is in none with the figure
// - the relations the engine keeps for its own player alone (its teammates,
//   friends, bribes and last mount) are false for a figure
// - the player's own movement, action and camera are its own game's
// - every other function is called with the player wherever the engine's
//   player stands
inline Answer AnswerFor(std::uint16_t functionId)
{
  switch (functionId) {
    case 130:                            // GetPCIsRace
      return Answer{ Kind::kAskOf, 69 }; // GetIsRace
    case 131:                            // GetPCIsSex
      return Answer{ Kind::kAskOf, 70 }; // GetIsSex
    case 132:                            // GetPCInFaction
      return Answer{ Kind::kAskOf, 71 }; // GetInFaction
    case 249:                            // IsInDialogueWithPlayer
    case 50:                             // GetTalkedToPC
    case 123:                            // IsGreetingPlayer
    case 453:                            // GetPlayerTeammate
    case 638:                            // IsInFriendStateWithPlayer
    case 402:                            // IsBribedbyPlayer
    case 339:                            // IsPlayersLastRiddenMount
    case 358:                            // IsPlayerMovingIntoNewSpace
    case 305:                            // GetPlayerAction
    case 391:                            // IsPC1stPerson
      return Answer{ Kind::kFalse, 0 };
    default:
      return Answer{};
  }
}

struct Call
{
  std::uintptr_t subject = 0;
  std::uintptr_t param1 = 0;
  std::uintptr_t param2 = 0;
};

// the call's subject and parameters with `player` wherever the engine's
// player stands (a run-on PlayerRef resolves to it, and a PlayerRef
// parameter is a pointer to it fixed at load)
inline Call Substitute(const Call& c, std::uintptr_t enginePlayer,
                       std::uintptr_t player)
{
  const auto swap = [&](std::uintptr_t v) {
    return v == enginePlayer ? player : v;
  };
  return Call{ swap(c.subject), swap(c.param1), swap(c.param2) };
}

// IsTrue's call through the function table, read from Ghidra's listing of
// 1.6.1170 (the function at 0x4a05e0). R13 holds the condition's function
// data (its id a word at +0), R15 the ConditionCheckParams IsTrue was given
// (written once, at +0x2d), RDI the subject, RSI and RBX the parameters:
//   +0x67e  41 0f b7 45 00            movzx eax, word [r13]      the id
//   +0x683  48 8d 0c 80               lea   rcx, [rax+rax*4]
//   +0x687  48 03 c9                  add   rcx, rcx             id * 10
//   +0x68a  48 8d 15 d32              lea   rdx, [image base]
//   +0x691  48 8b 84 ca d32           mov   rax, [rdx+rcx*8+fn]  the row's
//                                                                function
//   +0x699  48 85 c0                  test  rax, rax
//   +0x69c  74 68                     jz    false
//   +0x69e  80 bc ca d32 00           cmp   byte [rdx+rcx*8+row], 0
//   +0x6a6  74 05                     jz    +0x6ad
//   +0x6a8  48 85 ff                  test  rdi, rdi
//   +0x6ab  74 59                     jz    false
//   +0x6ad  4c 8d 4d a7               lea   r9, [rbp-0x59]       the result
//   +0x6b1  4c 8b c3                  mov   r8, rbx
//   +0x6b4  48 8b d6                  mov   rdx, rsi
//   +0x6b7  48 8b cf                  mov   rcx, rdi
//   +0x6ba  ff d0                     call  rax
// No jump lands inside +0x6ad to +0x6bb but the one at +0x6a6, at its
// start. A row of the table is 0x50 bytes (id * 10 * 8), its function at the
// displacement the load at +0x691 carries.
inline constexpr std::size_t kWindow = 0x67e;
inline constexpr std::size_t kBaseLoad = 0x68a;
inline constexpr std::size_t kFunctionLoad = 0x691;
inline constexpr std::size_t kCall = 0x6ad;
inline constexpr std::size_t kCallSize = 15;
inline constexpr std::size_t kRowSize = 0x50;
inline constexpr std::array<std::uint8_t, 62> kWindowBytes = {
  0x41, 0x0f, 0xb7, 0x45, 0x00, 0x48, 0x8d, 0x0c, 0x80, 0x48, 0x03, 0xc9, 0x48,
  0x8d, 0x15, 0x8f, 0xf3, 0xb5, 0xff, 0x48, 0x8b, 0x84, 0xca, 0x50, 0xba, 0xfd,
  0x01, 0x48, 0x85, 0xc0, 0x74, 0x68, 0x80, 0xbc, 0xca, 0x30, 0xba, 0xfd, 0x01,
  0x00, 0x74, 0x05, 0x48, 0x85, 0xff, 0x74, 0x59, 0x4c, 0x8d, 0x4d, 0xa7, 0x4c,
  0x8b, 0xc3, 0x48, 0x8b, 0xd6, 0x48, 0x8b, 0xcf, 0xff, 0xd0
};
// the bytes the hook reads, from the function's entry
inline constexpr std::size_t kCodeSize = kWindow + kWindowBytes.size();

// the stub the call's 15 bytes are rewritten to call (a 5-byte call, then
// 10 nops): it keeps the site's own four argument moves, then passes the
// row's function (rax), the function data (r13) and the params (r15) as the
// fifth to seventh arguments to the function at `fn`, whose bool comes back
// in al as the row's would. At its entry rsp is 8 past a 16-byte boundary
// (the site's call), so 0x48 keeps the call to `fn` aligned
inline std::array<std::uint8_t, 53> Stub(std::uint64_t fn)
{
  std::array<std::uint8_t, 53> s = {
    0x48, 0x83, 0xec, 0x48,             // sub  rsp, 0x48
    0x48, 0x89, 0x44, 0x24, 0x20,       // mov  [rsp+0x20], rax
    0x4c, 0x89, 0x6c, 0x24, 0x28,       // mov  [rsp+0x28], r13
    0x4c, 0x89, 0x7c, 0x24, 0x30,       // mov  [rsp+0x30], r15
    0x4c, 0x8d, 0x4d, 0xa7,             // lea  r9, [rbp-0x59]
    0x4c, 0x8b, 0xc3,                   // mov  r8, rbx
    0x48, 0x8b, 0xd6,                   // mov  rdx, rsi
    0x48, 0x8b, 0xcf,                   // mov  rcx, rdi
    0xff, 0x15, 0x02, 0x00, 0x00, 0x00, // call [rip+2]
    0xeb, 0x08,                         // jmp  past fn
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x48, 0x83, 0xc4, 0x48, // add  rsp, 0x48
    0xc3                                // ret
  };
  std::memcpy(s.data() + 40, &fn, sizeof(fn));
  return s;
}

struct Found
{
  // the address of the table's first row's function: a row's function is
  // here plus id * kRowSize
  std::uintptr_t functions = 0;
};

// the window read from IsTrue's code (kCodeSize bytes from its entry, the
// function at `entry`): the table, or nothing when the window's bytes differ
// from the ones above, and then nothing is written
inline std::optional<Found> Find(const std::uint8_t* code,
                                 std::uintptr_t entry)
{
  if (std::memcmp(code + kWindow, kWindowBytes.data(), kWindowBytes.size()) !=
      0) {
    return std::nullopt;
  }
  std::int32_t baseDisp;
  std::memcpy(&baseDisp, code + kBaseLoad + 3, sizeof(baseDisp));
  const std::uintptr_t base = entry + kBaseLoad + 7 + baseDisp;
  std::int32_t fnDisp;
  std::memcpy(&fnDisp, code + kFunctionLoad + 4, sizeof(fnDisp));
  return Found{ base + static_cast<std::uintptr_t>(fnDisp) };
}

// the figure of the acting scope the native this thread runs belongs to
// (ScriptNatives.cpp's NativeCallReplacement sets it for the native's call),
// 0 outside one
inline thread_local std::uintptr_t t_scopeFigure = 0;

// sets t_scopeFigure for one native's call and puts back what was there
class ScopedFigure
{
public:
  explicit ScopedFigure(std::uintptr_t figure)
    : previous_(t_scopeFigure)
  {
    t_scopeFigure = figure;
  }
  ~ScopedFigure() { t_scopeFigure = previous_; }
  ScopedFigure(const ScopedFigure&) = delete;
  ScopedFigure& operator=(const ScopedFigure&) = delete;

private:
  std::uintptr_t previous_;
};
}
