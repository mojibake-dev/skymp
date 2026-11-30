#include "../skyrim-platform/src/platform_se/skyrim_platform/HitNumber.h"
#include <algorithm>
#include <catch2/catch_all.hpp>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <vector>

// The damage the engine hands its damage writer for a weapon hit, noted for
// the client's hit report (HitNumber.h, the hit number hook; ADR-093). The
// header is std only, so the server's T0 build reaches it by path, as
// FigureNoiseTest.cpp reaches FigureNoise.h
namespace {
constexpr std::uint32_t kPlayer = 0x14;
constexpr std::uint32_t kBandit = 0x39fe4;
constexpr std::uint32_t kOther = 0x39fe2;
constexpr std::uint64_t kAge = 2000;
}

TEST_CASE("A weapon hit's number is taken by the report of its attacker and "
          "victim, once",
          "[HitNumber]")
{
  HitNumber::Notes notes;
  notes.Put(kPlayer, kBandit, { 23.5f, 0.f }, 1000);
  const auto taken = notes.Take(kPlayer, kBandit, 1010, kAge);
  REQUIRE(taken.has_value());
  REQUIRE(taken->damage == 23.5f);
  REQUIRE_FALSE(notes.Take(kPlayer, kBandit, 1020, kAge).has_value());
}

TEST_CASE("Of two hits on one victim, the report takes the newest number",
          "[HitNumber]")
{
  HitNumber::Notes notes;
  notes.Put(kPlayer, kBandit, { 10.f, 0.f }, 1000);
  notes.Put(kPlayer, kBandit, { 30.f, 0.f }, 1005);
  const auto taken = notes.Take(kPlayer, kBandit, 1010, kAge);
  REQUIRE(taken.has_value());
  REQUIRE(taken->damage == 30.f);
}

TEST_CASE("Another pair's hit, and a hit older than the report's age, give "
          "no number",
          "[HitNumber]")
{
  HitNumber::Notes notes;
  notes.Put(kPlayer, kOther, { 12.f, 0.f }, 1000);
  REQUIRE_FALSE(notes.Take(kPlayer, kBandit, 1010, kAge).has_value());
  notes.Put(kPlayer, kBandit, { 12.f, 0.f }, 1000);
  REQUIRE_FALSE(
    notes.Take(kPlayer, kBandit, 1000 + kAge + 1, kAge).has_value());
}

TEST_CASE("A note carries the share of the hit its engine saw blocked",
          "[HitNumber]")
{
  HitNumber::Notes notes;
  notes.Put(kPlayer, kBandit, { 18.75f, 0.25f }, 1000);
  const auto taken = notes.Take(kPlayer, kBandit, 1010, kAge);
  REQUIRE(taken.has_value());
  REQUIRE(taken->damage == 18.75f);
  REQUIRE(taken->blockedShare == 0.25f);
}

TEST_CASE("The share is read from a hit its engine flagged blocked, held to "
          "0 to 1, and none from a hit it did not flag",
          "[HitNumber]")
{
  constexpr std::uint32_t kPowerAttack = 1u << 16;
  REQUIRE(HitNumber::SeenBlocked(HitNumber::kBlockedFlag, 0.3f) == 0.3f);
  REQUIRE(HitNumber::SeenBlocked(HitNumber::kBlockedFlag | kPowerAttack,
                                 0.3f) == 0.3f);
  REQUIRE(HitNumber::SeenBlocked(kPowerAttack, 0.3f) == 0.f);
  REQUIRE(HitNumber::SeenBlocked(HitNumber::kBlockedFlag, 1.5f) == 1.f);
  REQUIRE(HitNumber::SeenBlocked(HitNumber::kBlockedFlag, -0.2f) == 0.f);
  REQUIRE(HitNumber::SeenBlocked(HitNumber::kBlockedFlag,
                                 std::numeric_limits<float>::quiet_NaN()) ==
          0.f);
}

TEST_CASE("The writer's call reaches the hook through a stub that hands it "
          "the HitData in r9",
          "[HitNumber]")
{
  // mov r9, r13; jmp [rip]; the hook's address
  const std::array<std::uint8_t, 17> expected = { 0x4d, 0x8b, 0xcd, 0xff, 0x25,
                                                  0x00, 0x00, 0x00, 0x00, 0x88,
                                                  0x77, 0x66, 0x55, 0x44, 0x33,
                                                  0x22, 0x11 };
  REQUIRE(HitNumber::Stub(0x1122334455667788) == expected);
}

namespace {
// ProcessHitVictim's code as the hook reads it: each site's bytes at its
// offset, every other byte zero
std::vector<std::uint8_t> Code()
{
  std::vector<std::uint8_t> code(HitNumber::kCodeSize, 0);
  std::copy(HitNumber::kDamageLoadBytes.begin(),
            HitNumber::kDamageLoadBytes.end(),
            code.begin() + HitNumber::kDamageLoad);
  std::copy(HitNumber::kBlockLoadBytes.begin(),
            HitNumber::kBlockLoadBytes.end(),
            code.begin() + HitNumber::kBlockLoad);
  std::copy(HitNumber::kWindowBytes.begin(), HitNumber::kWindowBytes.end(),
            code.begin() + HitNumber::kWindow);
  return code;
}
}

TEST_CASE("The hit number hook finds DamageActor's call in ProcessHitVictim, "
          "wherever the game is loaded",
          "[HitNumber]")
{
  const auto code = Code();
  // 1.6.1170 at its preferred base: 38586 at 0x6b7bc0, DamageActor (37335) at
  // 0x666d20
  const auto found = HitNumber::Find(code.data(), 0x1406b7bc0);
  REQUIRE(found.has_value());
  REQUIRE(found->writer == 0x140666d20);
  const auto moved = HitNumber::Find(code.data(), 0x7ff7006b7bc0);
  REQUIRE(moved.has_value());
  REQUIRE(moved->writer == 0x7ff700666d20);
}

TEST_CASE("ProcessHitVictim is left unwritten when either site holds other "
          "bytes",
          "[HitNumber]")
{
  for (const std::size_t at :
       { HitNumber::kDamageLoad + 5, HitNumber::kWindow + 7,
         HitNumber::kWriterCall + 2,
         HitNumber::kWindow + HitNumber::kWindowBytes.size() - 1 }) {
    auto code = Code();
    code[at] ^= 0xff;
    REQUIRE_FALSE(HitNumber::Find(code.data(), 0x1406b7bc0).has_value());
  }
}

TEST_CASE("ProcessHitVictim is left unwritten when its load of percentBlocked "
          "from the HitData holds other bytes",
          "[HitNumber]")
{
  for (const std::size_t at :
       { HitNumber::kBlockLoad + 4, HitNumber::kBlockLoad + 5 }) {
    auto code = Code();
    code[at] ^= 0xff;
    REQUIRE_FALSE(HitNumber::Find(code.data(), 0x1406b7bc0).has_value());
  }
}
