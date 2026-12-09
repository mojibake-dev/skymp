#include "../skyrim-platform/src/platform_se/skyrim_platform/ResetPass.h"
#include <catch2/catch_all.hpp>
#include <cstdint>

// The reset pass sends a reset event for every reference it resets (2514 in
// one pass of Bleak Falls Temple): the platform's sink passes on the game
// that owns the reference for the record, and only a reference whose reset a
// server record follows (a container, an actor, a flora or a tree, an item,
// a scripted reference), so the batch carries none of the statics, markers
// and fixed lights (filtered before anything crosses into JS).
namespace {
// FormType::Static, FormType::Activator and FormType::NPC (FormTypes.h:174,
// :164, :183)
constexpr std::uint8_t kStatic = 0x22;
constexpr std::uint8_t kActivator = 0x18;
constexpr std::uint8_t kNpc = 0x2B;

ResetPass::Reached Owned(std::uint8_t baseFormType)
{
  ResetPass::Reached r;
  r.baseFormType = baseFormType;
  r.ownedForRecord = true;
  return r;
}
}

TEST_CASE("A reset container, flora, tree or item is queued as its owner's "
          "Reset, and only on the game that owns it",
          "[ResetPass]")
{
  for (const std::uint8_t kind :
       { ResetPass::kContainer, ResetPass::kFlora, ResetPass::kTree,
         ResetPass::kMisc, ResetPass::kWeapon, ResetPass::kIngredient }) {
    REQUIRE(ResetPass::Queues(Owned(kind)));
    auto notOwned = Owned(kind);
    notOwned.ownedForRecord = false;
    REQUIRE_FALSE(ResetPass::Queues(notOwned));
  }
}

TEST_CASE("A reset actor is queued as its owner's Reset", "[ResetPass]")
{
  auto bandit = Owned(kNpc);
  bandit.actor = true;
  REQUIRE(ResetPass::Queues(bandit));
}

TEST_CASE("A reset reference with a script attached is queued, whatever its "
          "kind",
          "[ResetPass]")
{
  auto lever = Owned(kActivator);
  REQUIRE_FALSE(ResetPass::Queues(lever));
  lever.scripted = true;
  REQUIRE(ResetPass::Queues(lever));
}

TEST_CASE("A reset static, an unscripted activator and a fixed light are "
          "never queued",
          "[ResetPass]")
{
  REQUIRE_FALSE(ResetPass::Queues(Owned(kStatic)));
  REQUIRE_FALSE(ResetPass::Queues(Owned(kActivator)));
  REQUIRE_FALSE(ResetPass::Queues(Owned(ResetPass::kLight)));
  auto torch = Owned(ResetPass::kLight);
  torch.carriedLight = true;
  REQUIRE(ResetPass::Queues(torch));
}

TEST_CASE("A reset tree or flora whose 3D stands has its harvested look put "
          "back on this game, whoever owns it for the record",
          "[ResetPass]")
{
  for (const std::uint8_t kind : { ResetPass::kTree, ResetPass::kFlora }) {
    REQUIRE(ResetPass::ReappliesLook(kind, true));
    // no 3D: the look is drawn when its 3D loads
    REQUIRE_FALSE(ResetPass::ReappliesLook(kind, false));
  }
  for (const std::uint8_t kind :
       { ResetPass::kContainer, ResetPass::kMisc, kStatic, kActivator }) {
    REQUIRE_FALSE(ResetPass::ReappliesLook(kind, true));
  }
}

TEST_CASE("A reset door is queued as its owner's Reset: its lock and its open "
          "state are records the server keeps",
          "[ResetPass]")
{
  // FormType::Door (FormTypes.h:169)
  constexpr std::uint8_t kDoorType = 0x1D;
  REQUIRE(ResetPass::RecordedKind(kDoorType, false));
  REQUIRE(ResetPass::Queues(Owned(kDoorType)));
  auto notOwned = Owned(kDoorType);
  notOwned.ownedForRecord = false;
  REQUIRE_FALSE(ResetPass::Queues(notOwned));
}
