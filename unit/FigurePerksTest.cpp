#include "../skyrim-platform/src/platform_se/skyrim_platform/FigurePerks.h"
#include <catch2/catch_all.hpp>
#include <vector>

// Another player's figure holds that player's perks on this game
// (FigurePerks.h). The header is std only, so the server's T0 build reaches
// it by path

TEST_CASE("A figure is given its player's ability and entry point perk "
          "entries, never a quest stage's nor one of the five that apply a "
          "spell",
          "[FigurePerks]")
{
  using namespace FigurePerks;
  REQUIRE(Applies(kAbility, 0));
  // ModDetectionLight, IgnoreRunningDuringDetection, SetBooleanGraphVariable
  REQUIRE(Applies(kEntryPoint, 47));
  REQUIRE(Applies(kEntryPoint, 15));
  REQUIRE(Applies(kEntryPoint, 54));
  REQUIRE_FALSE(Applies(kQuest, 0));
  for (std::uint32_t spell : { 51u, 52u, 53u, 67u, 69u }) {
    REQUIRE_FALSE(Applies(kEntryPoint, spell));
  }
}

TEST_CASE("A figure's perks going from one list to another apply the new "
          "ones and remove the gone ones",
          "[FigurePerks]")
{
  const auto change = FigurePerks::Diff({ 0xbe126, 0x58210, 0x105f19 },
                                        { 0x105f19, 0xbe126, 0x1711e });
  REQUIRE(change.add == std::vector<std::uint32_t>{ 0x1711e });
  REQUIRE(change.remove == std::vector<std::uint32_t>{ 0x58210 });
  REQUIRE(FigurePerks::Diff({}, {}).add.empty());
}

TEST_CASE("A figure made or loaded anew has the entries of its last list and "
          "of this one removed, then this one's applied, so no entry is "
          "applied twice",
          "[FigurePerks]")
{
  const auto change =
    FigurePerks::Fresh({ 0xbe126, 0x58210 }, { 0x105f19, 0xbe126 });
  REQUIRE(change.remove ==
          std::vector<std::uint32_t>{ 0x58210, 0xbe126, 0x105f19 });
  REQUIRE(change.add == std::vector<std::uint32_t>{ 0xbe126, 0x105f19 });
}
