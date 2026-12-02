#include "../skyrim-platform/src/platform_se/skyrim_platform/ResetVisit.h"
#include <catch2/catch_all.hpp>
#include <cstdint>
#include <vector>

// The cell reset pass's visit of one reference (ResetVisit.h, the hook on the
// pass's call of its visitor). The header is std only, so the server's T0
// build reaches it by path, as DetectionReachTest.cpp reaches DetectionReach.h
namespace {
// the pass's entry as a game would place it, and the bytes from it the hook
// reads, the window laid where 1.6.1170's listing has it
constexpr std::uintptr_t kEntry = 0x1402be050;

std::vector<std::uint8_t> PassCode()
{
  std::vector<std::uint8_t> code(ResetVisit::kCodeSize, 0xcc);
  for (std::size_t i = 0; i < ResetVisit::kWindowBytes.size(); ++i) {
    code[ResetVisit::kWindow + i] = ResetVisit::kWindowBytes[i];
  }
  return code;
}
}

TEST_CASE("A reset pass leaves a created reference unvisited only while "
          "this game holds it as the server's copy, and visits the engine's "
          "own creations and the files' references as the engine does",
          "[ResetVisit]")
{
  // another player's figure and a server-made copy, as this game's views
  // place them, and an arrow this game's engine shot
  constexpr std::uint32_t kFigure = 0xff000c01u;
  constexpr std::uint32_t kServerCopy = 0xff0012abu;
  constexpr std::uint32_t kArrow = 0xff0012acu;
  ResetVisit::SetMirror(kFigure, true);
  ResetVisit::SetMirror(kServerCopy, true);
  REQUIRE(ResetVisit::Skips(kFigure));
  REQUIRE(ResetVisit::Skips(kServerCopy));
  REQUIRE_FALSE(ResetVisit::Skips(kArrow));

  // a copy its view destroyed is the engine's to clean again
  ResetVisit::SetMirror(kServerCopy, false);
  REQUIRE_FALSE(ResetVisit::Skips(kServerCopy));
  REQUIRE(ResetVisit::Skips(kFigure));

  // a reference from the files is visited whatever a view says of it:
  // Whiterun's belongings chest, the player, the last id below the range
  ResetVisit::SetMirror(0x000267e8u, true);
  REQUIRE_FALSE(ResetVisit::Skips(0x000267e8u));
  REQUIRE_FALSE(ResetVisit::Skips(0x00000014u));
  REQUIRE_FALSE(ResetVisit::Skips(0xfeffffffu));
  ResetVisit::SetMirror(0x000267e8u, false);
  ResetVisit::SetMirror(kFigure, false);
  REQUIRE_FALSE(ResetVisit::Skips(kFigure));
  // a skipped visit answers what keeps the walk going
  REQUIRE(ResetVisit::kGoOn == 1u);
}

TEST_CASE("The reset pass's call of its visitor is found only where "
          "1.6.1170's bytes stand, and the visitor is read from the call",
          "[ResetVisit]")
{
  auto code = PassCode();
  const auto found = ResetVisit::Find(code.data(), kEntry);
  REQUIRE(found.has_value());
  // the call's rel32 (0xe59a) from the instruction after it: 19286 at
  // 0x1402cc7f0
  REQUIRE(found->visitor == 0x1402cc7f0u);
  REQUIRE(ResetVisit::kVisitorCall + 5 == ResetVisit::kWindow + 17);

  // a game whose pass differs by one byte in the window gets no hook
  code[ResetVisit::kWindow + 2] ^= 0x01;
  REQUIRE_FALSE(ResetVisit::Find(code.data(), kEntry).has_value());
  code = PassCode();
  code[ResetVisit::kVisitorCall] = 0x90;
  REQUIRE_FALSE(ResetVisit::Find(code.data(), kEntry).has_value());
}
