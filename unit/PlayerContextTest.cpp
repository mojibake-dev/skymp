#include "../skyrim-platform/src/platform_se/skyrim_platform/PlayerContext.h"
#include <catch2/catch_all.hpp>
#include <cstdint>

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
