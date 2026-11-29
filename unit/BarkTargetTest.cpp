#include "../skyrim-platform/src/platform_se/skyrim_platform/BarkTarget.h"
#include <catch2/catch_all.hpp>
#include <cstdint>
#include <vector>

// Whom an NPC's bark is aimed at (BarkTarget.h, the bark hook at the say
// call's entry). The header is std only, so the server's T0 build reaches
// it by path, as DetectionReachTest.cpp reaches DetectionReach.h
namespace {
// on the host's game: a guard the host runs, its own player far off, and a
// guest's figure beside the guard
constexpr std::uintptr_t kGuard = 0x3000;
constexpr std::uintptr_t kHostPlayer = 0x1000;
constexpr std::uintptr_t kGuestFigure = 0x2000;
}

TEST_CASE("A guard's flee bark, which the host's engine aims at its own "
          "player, is aimed at a guest's figure standing nearer to the "
          "guard",
          "[BarkTarget]")
{
  const BarkTarget::Candidate guard{ kGuard, 1000.0f, 1000.0f, 0.0f };
  const BarkTarget::Candidate host{ kHostPlayer, 9000.0f, 1000.0f, 0.0f };
  const std::vector<BarkTarget::Candidate> figures{ { kGuestFigure, 1200.0f,
                                                      1000.0f, 0.0f } };
  REQUIRE(BarkTarget::Aim(guard, host, figures) == kGuestFigure);
}
