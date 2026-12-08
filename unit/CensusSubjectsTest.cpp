#include "../skyrim-platform/src/platform_se/skyrim_platform/CensusSubjects.h"
#include <catch2/catch_all.hpp>
#include <cstdint>

// the census counts a call run on a self this seat does not own as
// " (not hosted)" by its native alone (ScriptNatives.cpp); its line names the
// call's subject and the script that called it, once per native and self for
// the process, on fixed slots the dispatch path claims with no lock

TEST_CASE("A not-hosted call's census line names its subject and the script "
          "and handler that called it",
          "[CensusSubjects]")
{
  REQUIRE(CensusSubjects::NotHostedLine("ObjectReference", "RemoveItem",
                                        0x9caf9, "ExampleScript", "OnInit") ==
          "[verb:scripts] ObjectReference.RemoveItem on 9caf9: run here on a "
          "self this seat does not own, called by ExampleScript.OnInit");
}

TEST_CASE("A not-hosted call no script frame made names its subject and no "
          "caller",
          "[CensusSubjects]")
{
  REQUIRE(CensusSubjects::NotHostedLine("ObjectReference", "MoveTo", 0x37308,
                                        "", "") ==
          "[verb:scripts] ObjectReference.MoveTo on 37308: run here on a "
          "self this seat does not own, called by no script frame");
}

TEST_CASE("The census names each native's subject once, and the same "
          "subject again under another native",
          "[CensusSubjects]")
{
  CensusSubjects::Slots<4> slots{};
  using CensusSubjects::Claim;
  using CensusSubjects::RowSelfKey;
  REQUIRE(CensusSubjects::ClaimKey(slots, RowSelfKey(7, 0x9caf9)) ==
          Claim::kFirst);
  REQUIRE(CensusSubjects::ClaimKey(slots, RowSelfKey(7, 0x9caf9)) ==
          Claim::kSeen);
  REQUIRE(CensusSubjects::ClaimKey(slots, RowSelfKey(8, 0x9caf9)) ==
          Claim::kFirst);
  REQUIRE(CensusSubjects::ClaimKey(slots, RowSelfKey(7, 0x9cafa)) ==
          Claim::kFirst);
  // row 0's key is never a free slot's 0
  REQUIRE(CensusSubjects::ClaimKey(slots, RowSelfKey(0, 0)) == Claim::kFirst);
}

TEST_CASE("Past its slots the census names no new subject and keeps the "
          "ones it named",
          "[CensusSubjects]")
{
  CensusSubjects::Slots<2> slots{};
  using CensusSubjects::Claim;
  using CensusSubjects::RowSelfKey;
  REQUIRE(CensusSubjects::ClaimKey(slots, RowSelfKey(3, 0x371e9)) ==
          Claim::kFirst);
  REQUIRE(CensusSubjects::ClaimKey(slots, RowSelfKey(3, 0x37308)) ==
          Claim::kFirst);
  REQUIRE(CensusSubjects::ClaimKey(slots, RowSelfKey(3, 0x9caf9)) ==
          Claim::kFull);
  REQUIRE(CensusSubjects::ClaimKey(slots, RowSelfKey(3, 0x371e9)) ==
          Claim::kSeen);
}
