#include "../skyrim-platform/src/platform_se/skyrim_platform/BarkTarget.h"
#include "../skyrim-platform/src/platform_se/skyrim_platform/PlayerContext.h"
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

TEST_CASE("A bark stays aimed at the host's player when no figure stands "
          "nearer to the speaker, and with no figure at all",
          "[BarkTarget]")
{
  const BarkTarget::Candidate guard{ kGuard, 1000.0f, 1000.0f, 0.0f };
  const BarkTarget::Candidate host{ kHostPlayer, 1100.0f, 1000.0f, 0.0f };
  const std::vector<BarkTarget::Candidate> farFigure{ { kGuestFigure, 9000.0f,
                                                        1000.0f, 0.0f } };
  REQUIRE(BarkTarget::Aim(guard, host, farFigure) == kHostPlayer);
  REQUIRE(BarkTarget::Aim(guard, host, {}) == kHostPlayer);
}

TEST_CASE("A guard's greeting, which the host's engine speaks to its own "
          "player, is spoken to a guest's figure standing nearer to the "
          "guard",
          "[BarkTarget]")
{
  // handles as the handle table numbers them: the host's player, the guest's
  // figure (its candidate carries its handle, as the figures' snapshot does)
  constexpr std::uint32_t kHostHandle = 0x100014;
  constexpr std::uint32_t kFigureHandle = 0x200e1a;
  const BarkTarget::Candidate guard{ kGuard, 1000.0f, 1000.0f, 0.0f };
  const BarkTarget::Candidate host{ kHostPlayer, 1400.0f, 1000.0f, 0.0f };
  const std::vector<BarkTarget::Candidate> figures{ { kFigureHandle, 1100.0f,
                                                      1000.0f, 0.0f } };
  REQUIRE(BarkTarget::GreetingTarget(kHostHandle, kHostHandle, guard, host,
                                     figures) == kFigureHandle);
}

TEST_CASE("A greeting stays the host's when its player stands nearest, and a "
          "greeting spoken to someone else is left alone",
          "[BarkTarget]")
{
  constexpr std::uint32_t kHostHandle = 0x100014;
  constexpr std::uint32_t kFigureHandle = 0x200e1a;
  constexpr std::uint32_t kOtherHandle = 0x300abc;
  const BarkTarget::Candidate guard{ kGuard, 1000.0f, 1000.0f, 0.0f };
  const BarkTarget::Candidate host{ kHostPlayer, 1100.0f, 1000.0f, 0.0f };
  const std::vector<BarkTarget::Candidate> figures{ { kFigureHandle, 1400.0f,
                                                      1000.0f, 0.0f } };
  REQUIRE(BarkTarget::GreetingTarget(kHostHandle, kHostHandle, guard, host,
                                     figures) == kHostHandle);
  const std::vector<BarkTarget::Candidate> nearFigure{
    { kFigureHandle, 1050.0f, 1000.0f, 0.0f }
  };
  REQUIRE(BarkTarget::GreetingTarget(kOtherHandle, kHostHandle, guard, host,
                                     nearFigure) == kOtherHandle);
}

TEST_CASE("The greeting's call site is a call to the second say wrapper as "
          "1.6.1170's code has it",
          "[BarkTarget]")
{
  // the second say wrapper at 0x1406d71e0; 37367's call at 0x14066b51a, its
  // bytes as the listing reads them, ending kHello's offset past 37367's
  // entry 0x14066b410
  constexpr std::uintptr_t kSayTopic = 0x1406d71e0;
  constexpr std::uintptr_t kGreet = 0x14066b410;
  const std::uint8_t greet[] = { 0xe8, 0xc1, 0xbc, 0x06, 0x00 };
  REQUIRE(BarkTarget::kHello.function == 37367);
  REQUIRE(BarkTarget::CallsTarget(
    greet, kGreet + BarkTarget::kHello.returnOffset, kSayTopic));
}

TEST_CASE("A bark's call site is a call to the say call as 1.6.1170's code "
          "has it, and other bytes are not",
          "[BarkTarget]")
{
  // the say call at 0x1406e1a10; 28555's call at 0x1404650fa and 39641's at
  // 0x1406f6bdf, their bytes as the listings read them
  constexpr std::uintptr_t kSay = 0x1406e1a10;
  const std::uint8_t flee28555[] = { 0xe8, 0x11, 0xc9, 0x27, 0x00 };
  const std::uint8_t flee39641[] = { 0xe8, 0x2c, 0xae, 0xfe, 0xff };
  REQUIRE(BarkTarget::CallsTarget(flee28555, 0x1404650ff, kSay));
  REQUIRE(BarkTarget::CallsTarget(flee39641, 0x1406f6be4, kSay));
  REQUIRE_FALSE(BarkTarget::CallsTarget(flee28555, 0x1406f6be4, kSay));
  const std::uint8_t notACall[] = { 0x90, 0x11, 0xc9, 0x27, 0x00 };
  REQUIRE_FALSE(BarkTarget::CallsTarget(notACall, 0x1404650ff, kSay));
}

TEST_CASE("A guard's hello on the host's engine asks its tests of whom it "
          "greets of the guest's figure standing nearer to him than the "
          "host's player",
          "[BarkTarget]")
{
  // the guard at the market, the guest's figure 120 units off, the host's
  // player 900 units off: the hello greets within 150 units
  const BarkTarget::Candidate guard{ 0, 0.f, 0.f, 0.f };
  const BarkTarget::Candidate host{ 0x1000, 900.f, 0.f, 0.f };
  const std::vector<BarkTarget::Candidate> figures{ { 0x2000, 120.f, 0.f,
                                                      0.f } };
  REQUIRE(BarkTarget::HelloPlayer(guard, host, figures) == 0x2000);
}

TEST_CASE("A guard's greeting line picked inside his hello of a guest's "
          "figure is about that figure: a condition naming the player, "
          "asked with the guard acting and the host's player as the target, "
          "is answered with the guest",
          "[BarkTarget][PlayerContext]")
{
  PlayerContext::Evaluation e;
  e.enginePlayer = kHostPlayer;
  e.scopeFigure = BarkTarget::HelloScope(kGuestFigure, 0);
  e.action = kGuard;
  e.target = kHostPlayer;
  REQUIRE(PlayerContext::Choose(e) == kGuestFigure);
}

TEST_CASE("A hello that greets the host's own player keeps the scope it "
          "was called in, so its line stays about the host's player",
          "[BarkTarget][PlayerContext]")
{
  PlayerContext::Evaluation e;
  e.enginePlayer = kHostPlayer;
  e.scopeFigure = BarkTarget::HelloScope(0, 0);
  e.action = kGuard;
  e.target = kHostPlayer;
  REQUIRE(PlayerContext::Choose(e) == kHostPlayer);
  REQUIRE(BarkTarget::HelloScope(0, kGuestFigure) == kGuestFigure);
}

TEST_CASE("A hello's tests stay about the host's player when it stands "
          "nearest, on a tie, or with no figure",
          "[BarkTarget]")
{
  const BarkTarget::Candidate guard{ 0, 0.f, 0.f, 0.f };
  const BarkTarget::Candidate host{ 0x1000, 100.f, 0.f, 0.f };
  REQUIRE(BarkTarget::HelloPlayer(guard, host,
                                  { { 0x2000, 300.f, 0.f, 0.f } }) == 0);
  REQUIRE(BarkTarget::HelloPlayer(guard, host,
                                  { { 0x2000, 0.f, 100.f, 0.f } }) == 0);
  REQUIRE(BarkTarget::HelloPlayer(guard, host, {}) == 0);
}

TEST_CASE("The hello's three tests of whom it greets are calls to the "
          "detection request, 37762 and the squared distance as 1.6.1170's "
          "code has them",
          "[BarkTarget]")
{
  // 39632 at 0x1406f16d0; the calls at 0x1406f184f, 0x1406f18d5 and
  // 0x1406f1892, their bytes as the listing reads them; 37764 at 0x14068f9f0,
  // 37762 at 0x14068f930, 19824 at 0x1402edc50
  constexpr std::uintptr_t kEntry = 0x1406f16d0;
  const std::uint8_t detect[] = { 0xe8, 0x9c, 0xe1, 0xf9, 0xff };
  const std::uint8_t sight[] = { 0xe8, 0x56, 0xe0, 0xf9, 0xff };
  const std::uint8_t distance[] = { 0xe8, 0xb9, 0xc3, 0xbf, 0xff };
  const std::uintptr_t targets[] = { 0x14068f9f0, 0x14068f930, 0x1402edc50 };
  const std::uint8_t* codes[] = { detect, sight, distance };
  for (std::size_t i = 0; i < BarkTarget::kHelloTests.size(); ++i) {
    REQUIRE(BarkTarget::CallsTarget(
      codes[i], kEntry + BarkTarget::kHelloTests[i].returnOffset, targets[i]));
  }
  REQUIRE(BarkTarget::kHelloTests[0].callee == 37764);
  REQUIRE(BarkTarget::kHelloTests[1].callee == 37762);
  REQUIRE(BarkTarget::kHelloTests[2].callee == 19824);
}

TEST_CASE("A guest's figure's own hello, which this game's engine runs on "
          "its AI update, greets another figure or the host's player, never "
          "the figure itself",
          "[BarkTarget]")
{
  // handles as the handle table numbers them: the speaking figure, a second
  // figure 400 units off, the host's player 900 units off
  constexpr std::uintptr_t kSpeakingFigure = 0x200e1a;
  constexpr std::uintptr_t kOtherFigure = 0x300abc;
  const BarkTarget::Candidate speaker{ kSpeakingFigure, 0.f, 0.f, 0.f };
  const BarkTarget::Candidate host{ kHostPlayer, 900.f, 0.f, 0.f };
  REQUIRE(BarkTarget::HelloPlayer(speaker, host,
                                  { { kSpeakingFigure, 0.f, 0.f, 0.f },
                                    { kOtherFigure, 400.f, 0.f, 0.f } }) ==
          kOtherFigure);
  REQUIRE(BarkTarget::HelloPlayer(
            speaker, host, { { kSpeakingFigure, 0.f, 0.f, 0.f } }) == 0);
}

TEST_CASE("A figure's own bark and greeting are aimed at the host's player, "
          "not at the figure itself",
          "[BarkTarget]")
{
  constexpr std::uint32_t kHostHandle = 0x100014;
  constexpr std::uint32_t kSpeakingFigure = 0x200e1a;
  const BarkTarget::Candidate speaker{ kSpeakingFigure, 50.f, 0.f, 0.f };
  const BarkTarget::Candidate host{ kHostPlayer, 300.f, 0.f, 0.f };
  const std::vector<BarkTarget::Candidate> figures{ { kSpeakingFigure, 50.f,
                                                      0.f, 0.f } };
  REQUIRE(BarkTarget::Aim(speaker, host, figures) == kHostPlayer);
  REQUIRE(BarkTarget::GreetingTarget(kHostHandle, kHostHandle, speaker, host,
                                     figures) == kHostHandle);
}

TEST_CASE("A hello's greeting of a guest's figure that says no line starts "
          "the speaker's greeting timer, as the engine's own greeting does "
          "after a said line",
          "[BarkTarget]")
{
  REQUIRE(BarkTarget::StartsGreetingTimer(true, false));
}

TEST_CASE("A greeting that says a line leaves its timer to the engine, and a "
          "hello of the host's own player starts none of its own",
          "[BarkTarget]")
{
  REQUIRE_FALSE(BarkTarget::StartsGreetingTimer(true, true));
  REQUIRE_FALSE(BarkTarget::StartsGreetingTimer(false, false));
  REQUIRE_FALSE(BarkTarget::StartsGreetingTimer(false, true));
}

TEST_CASE("A non-figure speaker's bark still goes to a figure standing nearer "
          "to it than the host's player",
          "[BarkTarget]")
{
  const BarkTarget::Candidate guard{ 0, 0.f, 0.f, 0.f };
  const BarkTarget::Candidate host{ kHostPlayer, 900.f, 0.f, 0.f };
  REQUIRE(BarkTarget::Aim(guard, host, { { kGuestFigure, 0.f, 0.f, 0.f } }) ==
          kGuestFigure);
}

TEST_CASE("The hello's call of the greeting is a call to 37367 as 1.6.1170's "
          "code has it",
          "[BarkTarget]")
{
  // 39632 at 0x1406f16d0; its call of the greeting at 0x1406f198d, its bytes
  // as the listing reads them; 37367 at 0x14066b410
  constexpr std::uintptr_t kEntry = 0x1406f16d0;
  const std::uint8_t greet[] = { 0xe8, 0x7e, 0x9a, 0xf7, 0xff };
  REQUIRE(BarkTarget::kHelloGreeting.callee == 37367);
  REQUIRE(BarkTarget::CallsTarget(
    greet, kEntry + BarkTarget::kHelloGreeting.returnOffset, 0x14066b410));
}
