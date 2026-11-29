#include "../skyrim-platform/src/platform_se/skyrim_platform/DetectionReach.h"
#include <algorithm>
#include <catch2/catch_all.hpp>
#include <cstdint>
#include <initializer_list>
#include <vector>

// How far from its player the engine runs an actor's detection
// (DetectionReach.h, the reach hook on the detection queue). The header is
// std only, so the server's T0 build reaches it by path, as
// FigureNoiseTest.cpp reaches FigureNoise.h
namespace {
// three actors' addresses on a game: its own player, another player's
// figure, an NPC
constexpr std::uintptr_t kPlayer = 0x1000;
constexpr std::uintptr_t kFigure = 0x2000;
constexpr std::uintptr_t kNpc = 0x3000;

FigureNoise::Target Player()
{
  FigureNoise::Target t;
  t.isEnginePlayer = true;
  return t;
}

FigureNoise::Target Figure()
{
  FigureNoise::Target t;
  t.isPlayerFigure = true;
  return t;
}

FigureNoise::Target Npc()
{
  return FigureNoise::Target{};
}

// Bleak Falls Sanctum (cell 0x371dd): the boss draugr where it stands
// (Skyrim.esm's placement 0x9bcd6), the trigger that wakes it (0x493b7),
// and a spot in the same cell about 14,400 units from the boss
constexpr DetectionReach::Point kBoss{ -7167.8f, -432.5f, 603.7f };
constexpr DetectionReach::Point kAtTrigger{ -7488.0f, -106.5f, 738.9f };
constexpr DetectionReach::Point kFarInCell{ 7111.0f, 1416.0f, -630.0f };
}

TEST_CASE("An NPC detects this game's own player standing within its reach, "
          "as the engine has it",
          "[DetectionReach]")
{
  const std::uintptr_t from =
    DetectionReach::MeasuredFrom(Player(), kPlayer, kPlayer);
  REQUIRE(from == kPlayer);
  REQUIRE(DetectionReach::WithinReach(kBoss, kAtTrigger, kAtTrigger));
}

TEST_CASE("An NPC more than 8192 units from this game's player detects no "
          "other NPC, however near it stands, as the engine has it",
          "[DetectionReach]")
{
  const std::uintptr_t from =
    DetectionReach::MeasuredFrom(Npc(), kNpc, kPlayer);
  REQUIRE(from == kPlayer);
  REQUIRE_FALSE(DetectionReach::WithinReach(kBoss, kFarInCell, kAtTrigger));
}

TEST_CASE("The boss draugr a game runs, risen while that game's own player "
          "is more than 8192 units off in the same cell, detects another "
          "player's figure standing at its trigger: its reach is measured "
          "from the figure, as from the player",
          "[DetectionReach]")
{
  const std::uintptr_t from =
    DetectionReach::MeasuredFrom(Figure(), kFigure, kPlayer);
  REQUIRE(from == kFigure);
  const DetectionReach::Point at = from == kFigure ? kAtTrigger : kFarInCell;
  REQUIRE(DetectionReach::WithinReach(kBoss, at, kAtTrigger));
}

namespace {
// the detection queue's code as the hook reads it: the window's bytes at
// its offset, every other byte zero
std::vector<std::uint8_t> Code()
{
  std::vector<std::uint8_t> code(DetectionReach::kCodeSize, 0);
  std::copy(DetectionReach::kWindowBytes.begin(),
            DetectionReach::kWindowBytes.end(),
            code.begin() + DetectionReach::kWindow);
  return code;
}
}

TEST_CASE("The reach hook finds the player's global and the position getter "
          "in the detection queue's code, wherever the game is loaded",
          "[DetectionReach]")
{
  const auto code = Code();
  // 1.6.1170 at its preferred base: 42742 at 0x7b0710, PlayerCharacter's
  // singleton (403521) at 0x31874f8, the position getter at 0x2ea5e0
  const auto found = DetectionReach::Find(code.data(), 0x1407b0710);
  REQUIRE(found.has_value());
  REQUIRE(found->playerSlot == 0x1431874f8);
  REQUIRE(found->position == 0x1402ea5e0);
  // the same image at another base
  const auto moved = DetectionReach::Find(code.data(), 0x7ff7007b0710);
  REQUIRE(moved.has_value());
  REQUIRE(moved->playerSlot == 0x7ff7031874f8);
  REQUIRE(moved->position == 0x7ff7002ea5e0);
}

TEST_CASE("The detection queue is left unwritten when its window holds other "
          "bytes",
          "[DetectionReach]")
{
  for (const std::size_t at :
       { DetectionReach::kWindow, DetectionReach::kWindow + 0x14,
         DetectionReach::kPlayerLoad + 3, DetectionReach::kPositionCall + 1,
         DetectionReach::kWindow + DetectionReach::kWindowBytes.size() - 1 }) {
    auto code = Code();
    code[at] ^= 0xff;
    REQUIRE_FALSE(DetectionReach::Find(code.data(), 0x1407b0710).has_value());
  }
}
