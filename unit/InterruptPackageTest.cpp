#include "../skyrim-platform/src/platform_se/skyrim_platform/InterruptPackage.h"
#include <catch2/catch_all.hpp>

// InterruptPackage::Is takes CommonLibSSE-NG's PACKAGE_PROCEDURE_TYPE by its
// names; the platform's headers need the game's, so the test names the same
// procedures in an enum of its own

namespace {
enum class Procedure
{
  kNone,
  kFind,
  kFollow,
  kEscort,
  kEat,
  kSleep,
  kWander,
  kTravel,
  kAccompany,
  kUseItemAt,
  kAmbush,
  kFleeNotCombat,
  kCastMagic,
  kSandbox,
  kPatrol,
  kGuard,
  kDialogue,
  kUseWeapon,
  kFind2,
  kPackage,
  kPackageTemplate,
  kActivate,
  kAlarm,
  kFlee,
  kTrespass,
  kSpectator,
  kReactToDead,
  kGetUpFromChairBed,
  kDoNothing,
  kInGameDialogue,
  kSurface,
  kSearchForAttacker,
  kAvoidPlayer,
  kReactToDestroyedObject,
  kReactToGrenadeOrMine,
  kStealWarning,
  kPickPocketWarning,
  kMovementBlocked,
  kVampireFeed,
  kCannibal,
  kUnk39
};
}

// the owner's steal warning and the alarm the thief's game puts on a copy are
// interrupt packages its promote keeps; the shop owner's own schedule (a
// package of the kPackage procedure) is none
TEST_CASE("A steal warning and an alarm are interrupt packages, a schedule's "
          "package is none",
          "[InterruptPackage]")
{
  REQUIRE(InterruptPackage::Is(Procedure::kStealWarning));
  REQUIRE(InterruptPackage::Is(Procedure::kAlarm));
  REQUIRE(InterruptPackage::Is(Procedure::kPickPocketWarning));
  REQUIRE(InterruptPackage::Is(Procedure::kFlee));
  REQUIRE(InterruptPackage::Is(Procedure::kActivate));
  REQUIRE(InterruptPackage::Is(Procedure::kReactToDead));
  REQUIRE(InterruptPackage::Is(Procedure::kDoNothing));
  REQUIRE(InterruptPackage::Is(Procedure::kSurface));
  REQUIRE(InterruptPackage::Is(Procedure::kAvoidPlayer));
  REQUIRE(InterruptPackage::Is(Procedure::kCannibal));
  REQUIRE_FALSE(InterruptPackage::Is(Procedure::kPackage));
  REQUIRE_FALSE(InterruptPackage::Is(Procedure::kSandbox));
  REQUIRE_FALSE(InterruptPackage::Is(Procedure::kGetUpFromChairBed));
  REQUIRE_FALSE(InterruptPackage::Is(Procedure::kSearchForAttacker));
  REQUIRE_FALSE(InterruptPackage::Is(Procedure::kNone));
  REQUIRE_FALSE(InterruptPackage::Is(Procedure::kUnk39));
}
