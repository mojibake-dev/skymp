#include "../skyrim-platform/src/platform_se/skyrim_platform/FatePick.h"
#include <catch2/catch_all.hpp>
#include <cstdint>
#include <vector>

// The rows the fate writes into the engine's picks (FatePick.h). The header
// is std only, so the server's unit build reaches it by path, as
// HandOffTest.cpp reaches HandOff.h. The stand-ins mirror
// CALCED_OBJECT and ContainerItemExtra (CommonLibSSE-NG include/RE/T/
// TESLeveledList.h:27-37, include/RE/C/ContainerItemExtra.h:29-34), their
// defaults as CommonLibSSE-NG's constructor sets them (src/RE/C/
// ContainerItemExtra.cpp:14-19): healthMult 100
namespace {
struct FormStandIn
{
  std::uint32_t formID = 0;
};

struct ContainerItemExtraStandIn
{
  FormStandIn* owner = nullptr;
  std::int32_t rank = 0;
  float healthMult = 100.0f;
  std::uint32_t pad14 = 0;
};

struct CalcedObjectStandIn
{
  FormStandIn* form = nullptr;
  std::uint16_t count = 0;
  std::uint16_t pad0A = 7;
  std::uint32_t pad0C = 7;
  ContainerItemExtraStandIn containerItem;
};
}

TEST_CASE("A row the fate writes carries no owner and the engine's "
          "condition of 1.0",
          "[FatePick]")
{
  FormStandIn bow{ 0x302ca };
  std::vector<CalcedObjectStandIn> picks;
  FatePick::Append(picks, &bow, 1);
  REQUIRE(picks.size() == 1);
  REQUIRE(picks[0].form == &bow);
  REQUIRE(picks[0].count == 1);
  REQUIRE(picks[0].pad0A == 0);
  REQUIRE(picks[0].pad0C == 0);
  REQUIRE(picks[0].containerItem.owner == nullptr);
  REQUIRE(picks[0].containerItem.healthMult == 1.0f);
}

TEST_CASE("A row of many the fate writes keeps its count and the engine's "
          "condition of 1.0",
          "[FatePick]")
{
  FormStandIn arrows{ 0x34182 };
  std::vector<CalcedObjectStandIn> picks;
  FatePick::Append(picks, &arrows, std::int64_t{ 24 });
  REQUIRE(picks.size() == 1);
  REQUIRE(picks[0].count == 24);
  REQUIRE(picks[0].containerItem.healthMult == 1.0f);
}
