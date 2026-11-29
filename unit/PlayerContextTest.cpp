#include "../skyrim-platform/src/platform_se/skyrim_platform/PlayerContext.h"
#include <algorithm>
#include <catch2/catch_all.hpp>
#include <cstdint>
#include <cstring>
#include <vector>

// Which player a condition is about (PlayerContext.h, the conditions hook
// at TESConditionItem::IsTrue's call). The header is std only, so the
// server's T0 build reaches it by path, as DetectionReachTest.cpp reaches
// DetectionReach.h
namespace {
// four actors' addresses on the host's game: its own player, a guest's
// figure, a guard the host runs, a trigger's reference
constexpr std::uintptr_t kHostPlayer = 0x1000;
constexpr std::uintptr_t kGuestFigure = 0x2000;
constexpr std::uintptr_t kGuard = 0x3000;
constexpr std::uintptr_t kTrigger = 0x4000;

// CommonLibSSE-NG include/RE/T/TESCondition.h, FUNCTION_DATA::FunctionID
constexpr std::uint16_t kGetIsRace = 69;
constexpr std::uint16_t kGetPCIsRace = 130;
constexpr std::uint16_t kIsInDialogueWithPlayer = 249;
}

TEST_CASE("A condition run on the player inside a guest's acting scope (its "
          "press of a trigger, relayed to the host) is asked of the guest's "
          "figure",
          "[PlayerContext]")
{
  PlayerContext::Evaluation e;
  e.enginePlayer = kHostPlayer;
  e.scopeFigure = kGuestFigure;
  e.action = kTrigger;
  const std::uintptr_t player = PlayerContext::Choose(e);
  REQUIRE(player == kGuestFigure);
  const auto call = PlayerContext::Substitute(
    PlayerContext::Call{ kHostPlayer, 0, 0 }, kHostPlayer, player);
  REQUIRE(call.subject == kGuestFigure);
}

TEST_CASE("A guard's line spoken to a guest asks the player's race of the "
          "guest's figure",
          "[PlayerContext]")
{
  PlayerContext::Evaluation e;
  e.enginePlayer = kHostPlayer;
  e.action = kGuard;
  e.target = kGuestFigure;
  e.targetIsFigure = true;
  REQUIRE(PlayerContext::Choose(e) == kGuestFigure);
  const auto answer = PlayerContext::AnswerFor(kGetPCIsRace);
  REQUIRE(answer.kind == PlayerContext::Kind::kAskOf);
  REQUIRE(answer.twin == kGetIsRace);
}

TEST_CASE("A guard the host runs is in no dialogue with a guest's figure on "
          "the host's game (a guest's dialogue runs on its own game)",
          "[PlayerContext]")
{
  REQUIRE(PlayerContext::AnswerFor(kIsInDialogueWithPlayer).kind ==
          PlayerContext::Kind::kFalse);
}

TEST_CASE("The host's own evaluation stays about the host's player with a "
          "guest's figure as its target, and one with no figure and no scope "
          "is about the engine's own player",
          "[PlayerContext]")
{
  PlayerContext::Evaluation own;
  own.enginePlayer = kHostPlayer;
  own.action = kHostPlayer;
  own.target = kGuestFigure;
  own.targetIsFigure = true;
  REQUIRE(PlayerContext::Choose(own) == kHostPlayer);

  PlayerContext::Evaluation none;
  none.enginePlayer = kHostPlayer;
  none.action = kGuard;
  none.target = kTrigger;
  REQUIRE(PlayerContext::Choose(none) == kHostPlayer);

  const auto kept = PlayerContext::Substitute(
    PlayerContext::Call{ kGuard, kTrigger, kHostPlayer }, kHostPlayer,
    kGuestFigure);
  REQUIRE(kept.subject == kGuard);
  REQUIRE(kept.param1 == kTrigger);
  REQUIRE(kept.param2 == kGuestFigure);
}

TEST_CASE("The conditions hook reads IsTrue's call window as 1.6.1170 has "
          "it, and writes nothing over other bytes",
          "[PlayerContext]")
{
  // IsTrue at 0x1404a05e0 with the image at 0x140000000
  constexpr std::uintptr_t kEntry = 0x1404a05e0;
  std::vector<std::uint8_t> code(PlayerContext::kCodeSize, 0xcc);
  std::copy(PlayerContext::kWindowBytes.begin(),
            PlayerContext::kWindowBytes.end(),
            code.begin() + PlayerContext::kWindow);
  const auto found = PlayerContext::Find(code.data(), kEntry);
  REQUIRE(found.has_value());
  // the image base the lea at +0x68a reaches, plus the row's function's
  // displacement the load at +0x691 carries
  REQUIRE(found->functions == 0x140000000 + 0x1fdba50);

  code[PlayerContext::kCall] = 0x90;
  REQUIRE_FALSE(PlayerContext::Find(code.data(), kEntry).has_value());
}

TEST_CASE("The conditions hook's stub keeps the site's argument moves and "
          "passes its function the row's function, the function data and "
          "the params",
          "[PlayerContext]")
{
  constexpr std::uint64_t kFn = 0x7ff612345678;
  const auto stub = PlayerContext::Stub(kFn);
  // mov [rsp+0x20], rax; mov [rsp+0x28], r13; mov [rsp+0x30], r15
  REQUIRE(stub[4] == 0x48);
  REQUIRE(stub[9] == 0x4c);
  REQUIRE(stub[14] == 0x4c);
  // the site's own four moves, as its window has them from +0x6ad
  for (std::size_t i = 0; i < 13; ++i) {
    REQUIRE(stub[19 + i] ==
            PlayerContext::kWindowBytes[PlayerContext::kCall -
                                        PlayerContext::kWindow + i]);
  }
  std::uint64_t fn;
  std::memcpy(&fn, stub.data() + 40, sizeof(fn));
  REQUIRE(fn == kFn);
  REQUIRE(stub.back() == 0xc3);
}
