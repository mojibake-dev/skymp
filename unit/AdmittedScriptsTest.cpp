#include "../skyrim-platform/src/platform_se/skyrim_platform/AdmittedScripts.h"
#include <catch2/catch_all.hpp>
#include <sstream>
#include <string>

// The platform's admitted-scripts table (ADR-044): what a line of
// Data/Platform/papyrus-scripts.txt admits or blocks. The header is std
// only, so the server's T0 build reaches it by path, as HandOffTest.cpp
// reaches HandOff.h
namespace {
AdmittedScriptsTable::Table Parsed(const std::string& text)
{
  std::istringstream in(text);
  return AdmittedScriptsTable::Parse(in);
}
}

TEST_CASE("A plugin's line admits its script classes, without case, and a "
          "comment or a blank line admits nothing",
          "[AdmittedScripts]")
{
  auto table = Parsed("# the admitted plugins\n"
                      "\n"
                      "SkyUI_SE.esp: SKI_ConfigBase SKI_WidgetBase\r\n"
                      "RaceMenu.esp: RaceMenu RaceMenuBase\n");
  REQUIRE(table.plugins == 2);
  REQUIRE(table.admitted.count("ski_configbase") == 1);
  REQUIRE(table.admitted.count("ski_widgetbase") == 1);
  REQUIRE(table.admitted.count("racemenubase") == 1);
  REQUIRE(table.admitted.size() == 4);
  REQUIRE(table.never.empty());
}

TEST_CASE("A host-scoped row, retired, admits nothing and is counted",
          "[AdmittedScripts]")
{
  auto table = Parsed("Skyrim.esm host: TrapSwingingBlade\n");
  REQUIRE(table.hostRows == 1);
  REQUIRE(table.plugins == 0);
  REQUIRE(table.admitted.empty());
}

TEST_CASE("A plugin's never row keeps its classes blocked: they are never "
          "admitted, though a plugin line of the same plugin admits others",
          "[AdmittedScripts]")
{
  auto table = Parsed(
    "Apocalypse - Magic of Skyrim.esp: WB_DestroyAfterDelay_Script\n"
    "Apocalypse - Magic of Skyrim.esp never: WB_InvisProcTeleport_Script\n");
  REQUIRE(table.admitted.count("wb_destroyafterdelay_script") == 1);
  REQUIRE(table.never.count("wb_invisprocteleport_script") == 1);
  REQUIRE(table.admitted.count("wb_invisprocteleport_script") == 0);
  REQUIRE(table.plugins == 1);
  REQUIRE(table.neverRows == 1);
}
