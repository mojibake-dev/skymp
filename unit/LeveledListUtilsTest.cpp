#include "LeveledListUtils.h"
#include "libespm/Loader.h"
#include "libespm/espm.h"
#include <algorithm>
#include <atomic>
#include <catch2/catch_all.hpp>
#include <numeric>
#include <spdlog/spdlog.h>
#include <thread>

extern espm::Loader& GetEspmLoader();

using namespace std::chrono_literals;

TEST_CASE("Bug", "[espm]")
{
  espm::CompressedFieldsCache dummyCache;

  auto chestId = 0x774bf;

  std::atomic<bool> finished = false;

  std::thread([&] {
    auto was = std::chrono::system_clock::now();

    while (finished.load() == false) {
      std::this_thread::sleep_for(1ms);

      auto now = std::chrono::system_clock::now();
      if (now - was > 10s) {
        printf(
          "EvaluateListRecurse didn't finish for a single container after 10s "
          "of waiting. Consider it's an infinite loop\n");
        std::abort();
      }
    }
  }).detach();

  auto chest = espm::Convert<espm::CONT>(
    GetEspmLoader().GetBrowser().LookupById(chestId).rec);
  auto objects = chest->GetData(dummyCache).objects;
  std::vector<espm::LookupResult> leveled;
  for (auto obj : objects) {
    leveled.push_back(GetEspmLoader().GetBrowser().LookupById(obj.formId));
  }

  for (auto lvli : leveled) {
    for (int i = 0; i < 100; ++i) {
      const int pcLevel = 1, count = 1;
      auto result = LeveledListUtils::EvaluateListRecurse(
        GetEspmLoader().GetBrowser(), lvli, count, pcLevel, nullptr);
    }
  }
  finished = true;
}

TEST_CASE("Evaluate LItemFoodCabbage75", "[espm]")
{
  auto LItemFoodCabbage75 = 0x10bf6a;
  auto FoodCabbage = 0x64b3f;
  auto& br = GetEspmLoader().GetBrowser();
  auto leveledList = br.LookupById(LItemFoodCabbage75);

  int totalItems = 0;

  for (int i = 0; i < 100000; ++i) {
    auto res = LeveledListUtils::EvaluateList(br, leveledList);
    if (res.size() > 0) {
      REQUIRE(res.size() == 1);
      REQUIRE(res[0].formId == FoodCabbage);
      REQUIRE(res[0].count == 1);
      totalItems += res[0].count;
    }
  }

  REQUIRE(totalItems > 74000);
  REQUIRE(totalItems < 76000);
}

TEST_CASE("Evaluate recurse LItemFoodCabbage", "[espm]")
{
  auto LItemFoodCabbage = 0x10bf6e;
  auto FoodCabbage = 0x64b3f;
  auto& br = GetEspmLoader().GetBrowser();
  auto leveledList = br.LookupById(LItemFoodCabbage);

  for (int i = 0; i < 100; i++) {
    auto res = LeveledListUtils::EvaluateListRecurse(br, leveledList);
    REQUIRE(res.size() == 1);
    REQUIRE(res[FoodCabbage] >= 1);
    REQUIRE(res[FoodCabbage] <= 5);
  }

  // "Calculate for each" flag is not set
  auto r = LeveledListUtils::EvaluateListRecurse(br, leveledList, 10);
  REQUIRE(r.size() == 1);
  REQUIRE(r[FoodCabbage] % 10 == 0);
}

TEST_CASE("Evaluate LootGoldChange25", "[espm]")
{
  auto LootGoldChange25 = 0x4f78d;
  auto Gold001 = 0xf;
  auto& br = GetEspmLoader().GetBrowser();
  auto leveledList = br.LookupById(LootGoldChange25);

  int n[10] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

  for (int i = 0; i < 100000; ++i) {
    auto res = LeveledListUtils::EvaluateList(br, leveledList);
    if (res.size() == 0) {
      n[0]++;
    }
    if (res.size() > 0) {
      REQUIRE(res.size() == 1);
      REQUIRE(res[0].formId == Gold001);
      n[res[0].count]++;
    }
  }

  int initial_sum = 0;

  REQUIRE(std::accumulate(n, n + 10, initial_sum) == 100000);
  REQUIRE(abs(std::accumulate(n + 1, n + 10, initial_sum) / 9 - n[1]) <
          300); // difference between n[1] and avg(1..9) should be < 300
}

TEST_CASE("Evaluate DeathItemDraugr", "[espm]")
{
  auto DeathItemDraugr = 0x3ad7f;
  auto& br = GetEspmLoader().GetBrowser();
  auto leveledList = br.LookupById(DeathItemDraugr);

  auto res = LeveledListUtils::EvaluateList(br, leveledList);
  REQUIRE(res.size() == 5);
}

TEST_CASE("Evaluate LItemWeaponDaggerTown", "[espm]")
{
  auto LItemWeaponDaggerTown = 0x17177;
  auto& br = GetEspmLoader().GetBrowser();
  auto leveledList = br.LookupById(LItemWeaponDaggerTown);

  // Normally this leveled list returns one of daggers (iron, steel, etc)
  auto res = LeveledListUtils::EvaluateListRecurse(br, leveledList, 1);
  REQUIRE(res.size() == 1);

  // But if we increase count, we will get a lot of different daggers
  // The reason is "Each" flag is set
  res = LeveledListUtils::EvaluateListRecurse(br, leveledList, 1000);

  REQUIRE(res.size() == 5);
  REQUIRE(res[0x1397e] > 100);
  REQUIRE(res[0x13986] > 100);
  REQUIRE(res[0x1398e] > 30);
  REQUIRE(res[0x13996] > 30);
  REQUIRE(res[0x1399e] > 30);

  // PlayerCharacter's level is 1. Only IronDagger should be generated
  res = LeveledListUtils::EvaluateListRecurse(br, leveledList, 1000, 1);
  REQUIRE(res.size() == 1);
  REQUIRE(res[0x1397e] == 1000);
}

TEST_CASE("Evaluate LCharHorse", "[espm]")
{
  auto LCharHorse = 0x68d6f;
  auto& br = GetEspmLoader().GetBrowser();
  auto leveledList = br.LookupById(LCharHorse);

  std::map<uint32_t, uint32_t> results;

  for (int i = 0; i < 1000000; ++i) {
    auto res = LeveledListUtils::EvaluateListRecurse(br, leveledList, 1);
    REQUIRE(res.size() == 1);

    auto pair = *res.begin();
    results[pair.first] += pair.second;
    if (results.size() == 5) {
      break;
    }
  }

  REQUIRE(results.size() == 5);
  REQUIRE(results[0x68d6e] > 0);
  REQUIRE(results[0x68d6d] > 0);
  REQUIRE(results[0x68d6b] > 0);
  REQUIRE(results[0x68d5b] > 0);
  REQUIRE(results[0x68d07] > 0);
}

TEST_CASE("Evaluate LvlHorse template", "[espm]")
{
  auto LvlHorse = 0x68d71;
  auto& br = GetEspmLoader().GetBrowser();
  auto horse = br.LookupById(LvlHorse);

  std::map<uint32_t, uint32_t> results;

  for (int i = 0; i < 1000000; ++i) {
    auto res = LeveledListUtils::EvaluateTemplateChain(br, horse, 1);
    REQUIRE(res.size() == 2);
    REQUIRE(res[0] == LvlHorse);

    results[res[1]] += 1;
    if (results.size() == 5) {
      break;
    }
  }

  REQUIRE(results.size() == 5);
  REQUIRE(results[0x68d6e] > 0);
  REQUIRE(results[0x68d6d] > 0);
  REQUIRE(results[0x68d6b] > 0);
  REQUIRE(results[0x68d5b] > 0);
  REQUIRE(results[0x68d07] > 0);
}

TEST_CASE("Evaluate LvlMudcrab template", "[espm]")
{
  auto LvlMudcrab = 0x8cacc;
  auto& br = GetEspmLoader().GetBrowser();
  auto mudcrab = br.LookupById(LvlMudcrab);

  // its template LCharMudcrab (LVLN 2183e) has LVLF 0, no "all levels", and
  // the entries e4010 at level 1, e4011 at 1, e4010 at 1 and e4011 at 5: a
  // pick takes only the entries at the highest level at or under the roll's
  // (fn 14750), so level 5 rolls e4011 alone, and level 1 rolls its three
  // level-1 entries, e4010 twice as often as e4011
  const auto roll = [&](int level) {
    std::map<uint32_t, uint32_t> countByFormId;
    for (int i = 0; i < 30'000; i++) {
      auto chain = LeveledListUtils::EvaluateTemplateChain(br, mudcrab, level);
      REQUIRE(chain.size() == 2);
      REQUIRE(chain[0] == 0x8cacc);
      ++countByFormId[chain[1]];
    }
    return countByFormId;
  };

  const auto atFive = roll(5);
  REQUIRE(atFive.size() == 1);
  REQUIRE(atFive.count(0xe4011) == 1);

  auto atOne = roll(1);
  REQUIRE(atOne.size() == 2);
  const auto e4010 = static_cast<int64_t>(atOne[0xe4010]);
  const auto e4011 = static_cast<int64_t>(atOne[0xe4011]);
  // usually within a few hundred of 2:1, but we don't want to fail tests
  // randomly
  REQUIRE(std::abs(e4010 - 2 * e4011) < 3000);
}

// the bandits' own weapon
// lists (Skyrim.esm). LItemBanditWeaponBow
// 0x39d2e: chanceNone 0, all levels, 24 entries, the eight at level 1 a
// LongBow or a HuntingBow x1 each.
TEST_CASE("Evaluate LItemBanditWeaponBow at level 1: one bow", "[espm]")
{
  constexpr uint32_t LItemBanditWeaponBow = 0x39d2e;
  constexpr uint32_t HuntingBow = 0x13985;
  constexpr uint32_t LongBow = 0x3b562;
  auto& br = GetEspmLoader().GetBrowser();
  auto list = br.LookupById(LItemBanditWeaponBow);
  for (int i = 0; i < 200; ++i) {
    auto res = LeveledListUtils::EvaluateListRecurse(br, list, 1, 1);
    REQUIRE(res.size() == 1);
    REQUIRE((res.count(HuntingBow) == 1 || res.count(LongBow) == 1));
    REQUIRE(res.begin()->second == 1);
  }
}

// LItemBanditWeaponArrows 0x39d2f: chanceNone 0, all levels, its level-1
// entries BaseArrowIron75 0x37c0d x20, a list of one IronArrow at chanceNone
// 25 with "calculate for each item in count": 20 rolls at 75 percent each,
// 15 arrows on average. The entry's count was dropped by the recursion
// before (one arrow at most).
TEST_CASE("Evaluate LItemBanditWeaponArrows at level 1: the nested count "
          "rolls once per arrow",
          "[espm]")
{
  constexpr uint32_t LItemBanditWeaponArrows = 0x39d2f;
  constexpr uint32_t IronArrow = 0x1397d;
  auto& br = GetEspmLoader().GetBrowser();
  auto list = br.LookupById(LItemBanditWeaponArrows);
  int total = 0;
  for (int i = 0; i < 200; ++i) {
    auto res = LeveledListUtils::EvaluateListRecurse(br, list, 1, 1);
    if (res.empty()) {
      continue;
    }
    REQUIRE(res.size() == 1);
    REQUIRE(res.count(IronArrow) == 1);
    REQUIRE(res[IronArrow] <= 20);
    total += res[IronArrow];
  }
  // 200 rolls of Binomial(20, 0.75): 3000 on average, within a few hundred;
  // the dropped count summed to 150 at most
  REQUIRE(total > 2400);
  REQUIRE(total < 3600);
}

// the bases a list can roll,
// whatever the player's level, the chance of none or the flags, nested lists
// followed, each once. Skyrim.esm read from a cached
// copy: LvlQuestReward02Medium 0xc0405 (MS01's reward, LVLF 0)
// has five entries, all Gold001 0xf (x400 to x1200 by level);
// FavorRewardGoldLarge 0x4a41b has one, LvlQuestReward03Large 0xc0406, whose
// five are Gold001 too; LItemJewelryRing 0x8757e (LVLF 0x03) has 32 entries
// of eight rings, every one an ARMO. Update.esm is no file of that cache, so
// the ring case holds the eight Skyrim.esm names and not their total
TEST_CASE("Reach of a leveled list: every base it can roll, each once, "
          "nested lists followed",
          "[espm]")
{
  constexpr uint32_t Gold001 = 0xf;
  auto& br = GetEspmLoader().GetBrowser();
  REQUIRE(LeveledListUtils::Reach(br, br.LookupById(0xc0405)) ==
          std::vector<uint32_t>{ Gold001 });
  REQUIRE(LeveledListUtils::Reach(br, br.LookupById(0x4a41b)) ==
          std::vector<uint32_t>{ Gold001 });

  const auto rings = LeveledListUtils::Reach(br, br.LookupById(0x8757e));
  const std::vector<uint32_t> skyrimRings = { 0x3b97c, 0x877ab, 0x877a7,
                                              0x1cf2b, 0x877b1, 0x877cb,
                                              0x877ca, 0x877c9 };
  for (uint32_t ring : skyrimRings) {
    INFO("ring 0x" << std::hex << ring);
    REQUIRE(std::count(rings.begin(), rings.end(), ring) == 1);
  }
  for (uint32_t base : rings) {
    INFO("base 0x" << std::hex << base);
    const auto rec = br.LookupById(base).rec;
    REQUIRE(rec);
    REQUIRE(rec->GetType() == espm::ARMO::kType);
  }

  // a form that is no leveled list reaches nothing
  REQUIRE(LeveledListUtils::Reach(br, br.LookupById(Gold001)).empty());
}

// ADR-049: the server rolls a placed leveled item whose list gives exactly
// one item at every roll. Skyrim.esm: LItemArmorHelmetAny 0x16743 (Dustman's
// Cairn's helmet 0x5b27d); LItemArrowsAll 0x68839 gives 12 of one nested
// list per entry (PickupGrantTest); LItemFoodCabbage75 0x10bf6a has a chance
// of none (25 of 100 rolls give nothing, above); LootGoldChange25 0x4f78d
// gives one to nine gold; DeathItemDraugr 0x3ad7f gives all of its five
// entries (UseAll); IronHelmet 0x12e4d is no list
TEST_CASE("A leveled item list rolls one item when every roll gives exactly "
          "one, a count of one",
          "[espm][LeveledPlacementFate]")
{
  auto& br = GetEspmLoader().GetBrowser();
  REQUIRE(LeveledListUtils::RollsOneItem(br, br.LookupById(0x16743)));
  REQUIRE_FALSE(LeveledListUtils::RollsOneItem(br, br.LookupById(0x68839)));
  REQUIRE_FALSE(LeveledListUtils::RollsOneItem(br, br.LookupById(0x10bf6a)));
  REQUIRE_FALSE(LeveledListUtils::RollsOneItem(br, br.LookupById(0x4f78d)));
  REQUIRE_FALSE(LeveledListUtils::RollsOneItem(br, br.LookupById(0x3ad7f)));
  REQUIRE_FALSE(LeveledListUtils::RollsOneItem(br, br.LookupById(0x12e4d)));
  REQUIRE_FALSE(LeveledListUtils::RollsOneItem(br, espm::LookupResult()));
}
