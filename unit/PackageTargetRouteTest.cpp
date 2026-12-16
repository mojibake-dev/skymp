#include "../skyrim-platform/src/platform_se/skyrim_platform/PackageTargetRoute.h"
#include <catch2/catch_all.hpp>
#include <cstdint>

// Whom a quest's NPC follows or faces (PackageTargetRoute.h, the package
// target hook at Address Library 29846). The guest persuades Brother Verulus
// (BrotherVerulusREF 0x1bb8f) in Markarth's Hall of the Dead, DA11's stage
// 40, while the host's game runs him: the server stamps the stage with the
// guest as DA11's acting player, and on the host Verulus's DA11 package that
// follows the player resolves to the guest's figure there, not to the host's
// player. The header is std only, so the server's T0 build reaches it by
// path, as OneTimeHoldTest.cpp reaches OneTimeHold.h
namespace {
constexpr std::uint32_t kDA11 = 0x2c358;
// another quest no player's act named here, illustrative
constexpr std::uint32_t kOtherQuest = 0x2c359;
// the guest's figure on the host's game (a form this game made, its top
// byte 0xff) and its reference handle there, and the host player's handle,
// illustrative
constexpr std::uint32_t kFigure = (0xffu << 24) + 0xd2f;
constexpr std::uint32_t kFigureHandle = (0x2au << 16) + 0xd41;
constexpr std::uint32_t kPlayerHandle = 1u << 20;
// a reference that is neither player, illustrative
constexpr std::uint32_t kOtherHandle = (0x3bu << 16) + 0x112;
// a target that searches for an object type
constexpr std::int8_t kObjectType = 2;

// Verulus's DA11 package naming the player, its quest's acting player the
// guest, as the host's game resolves it
PackageTargetRoute::Facts VerulusFollows()
{
  PackageTargetRoute::Facts f;
  f.targetType = PackageTargetRoute::kReference;
  f.written = kPlayerHandle;
  f.playerHandle = kPlayerHandle;
  f.actingFigure = kFigure;
  return f;
}
}

TEST_CASE("On the game that runs Brother Verulus, his DA11 package's target "
          "that names the player resolves to the guest's figure, DA11's "
          "acting player, by a reference or by a quest alias",
          "[PackageTargetRoute]")
{
  PackageTargetRoute::Facts f = VerulusFollows();
  REQUIRE(PackageTargetRoute::Swaps(f));
  REQUIRE(PackageTargetRoute::Target(f, kFigureHandle) == kFigureHandle);

  f.targetType = PackageTargetRoute::kQuestAlias;
  REQUIRE(PackageTargetRoute::Target(f, kFigureHandle) == kFigureHandle);
}

TEST_CASE("A player running a quest's package, this game's own or another "
          "player's figure, keeps the engine's target, where an NPC's "
          "becomes the acting player's figure",
          "[PackageTargetRoute]")
{
  PackageTargetRoute::Facts f = VerulusFollows();
  REQUIRE(PackageTargetRoute::Target(f, kFigureHandle) == kFigureHandle);

  PackageTargetRoute::Facts figure = VerulusFollows();
  figure.actorIsFigure = true;
  REQUIRE_FALSE(PackageTargetRoute::Swaps(figure));
  REQUIRE(PackageTargetRoute::Target(figure, kFigureHandle) == kPlayerHandle);

  PackageTargetRoute::Facts player = VerulusFollows();
  player.actorIsPlayer = true;
  REQUIRE(PackageTargetRoute::Target(player, kFigureHandle) == kPlayerHandle);
}

TEST_CASE("A package with no quest, or of a quest whose acting player this "
          "game holds none for, keeps the engine's target, where DA11's "
          "held figure becomes it",
          "[PackageTargetRoute]")
{
  PackageTargetRoute::ActingFigures figures;
  REQUIRE(figures.Set(kDA11, kFigure));
  REQUIRE(figures.Of(kDA11) == kFigure);

  PackageTargetRoute::Facts f = VerulusFollows();
  f.actingFigure = figures.Of(kDA11);
  REQUIRE(PackageTargetRoute::Target(f, kFigureHandle) == kFigureHandle);

  // no quest: the hook reads none from the table
  REQUIRE_FALSE(figures.Set(0, kFigure));
  f.actingFigure = figures.Of(0);
  REQUIRE(PackageTargetRoute::Target(f, kFigureHandle) == kPlayerHandle);

  // a quest no other player's act named
  f.actingFigure = figures.Of(kOtherQuest);
  REQUIRE(PackageTargetRoute::Target(f, kFigureHandle) == kPlayerHandle);
}

TEST_CASE("An acting player that is this game's own is never held: the "
          "client's clear lets the guest's figure go, and its quest's "
          "package keeps the engine's target",
          "[PackageTargetRoute]")
{
  PackageTargetRoute::ActingFigures figures;
  REQUIRE(figures.Set(kDA11, kFigure));
  // the host's own player took DA11's next step: the client clears it
  REQUIRE(figures.Set(kDA11, 0));
  REQUIRE(figures.Of(kDA11) == 0);
  REQUIRE(figures.Size() == 0);

  // this game's own player as the figure is refused
  REQUIRE_FALSE(figures.Set(kDA11, PackageTargetRoute::kPlayer));
  REQUIRE(figures.Of(kDA11) == 0);

  PackageTargetRoute::Facts f = VerulusFollows();
  f.actingFigure = PackageTargetRoute::kPlayer;
  REQUIRE(PackageTargetRoute::Target(f, kFigureHandle) == kPlayerHandle);
}

TEST_CASE("A resolve to anyone but this game's player, or a target of "
          "another type, keeps the engine's handle, where the player's "
          "becomes the acting player's figure",
          "[PackageTargetRoute]")
{
  PackageTargetRoute::Facts f = VerulusFollows();
  REQUIRE(PackageTargetRoute::Target(f, kFigureHandle) == kFigureHandle);

  PackageTargetRoute::Facts other = VerulusFollows();
  other.written = kOtherHandle;
  REQUIRE(PackageTargetRoute::Target(other, kFigureHandle) == kOtherHandle);

  // a target that resolved to none, before this game's player's handle reads
  PackageTargetRoute::Facts none = VerulusFollows();
  none.written = 0;
  none.playerHandle = 0;
  REQUIRE(PackageTargetRoute::Target(none, kFigureHandle) == 0);

  // a search for an object type that found the player
  PackageTargetRoute::Facts search = VerulusFollows();
  search.targetType = kObjectType;
  REQUIRE(PackageTargetRoute::Target(search, kFigureHandle) == kPlayerHandle);
}

TEST_CASE("A figure whose handle this game does not hold keeps the engine's "
          "target, where a held one becomes it",
          "[PackageTargetRoute]")
{
  const PackageTargetRoute::Facts f = VerulusFollows();
  REQUIRE(PackageTargetRoute::Target(f, kFigureHandle) == kFigureHandle);
  REQUIRE(PackageTargetRoute::Target(f, 0) == kPlayerHandle);
}

TEST_CASE("The table of acting figures is bounded: past its cap a new quest "
          "is refused, a held one changes, and a quest let go makes room",
          "[PackageTargetRoute]")
{
  PackageTargetRoute::ActingFigures figures;
  for (std::uint32_t quest = 1; quest <= PackageTargetRoute::kMaxQuests;
       ++quest) {
    REQUIRE(figures.Set(quest, kFigure));
  }
  REQUIRE(figures.Size() == PackageTargetRoute::kMaxQuests);
  const std::uint32_t past = PackageTargetRoute::kMaxQuests + 1;
  REQUIRE_FALSE(figures.Set(past, kFigure));
  REQUIRE(figures.Of(past) == 0);

  REQUIRE(figures.Set(1, kFigure + 1));
  REQUIRE(figures.Of(1) == kFigure + 1);

  REQUIRE(figures.Set(1, 0));
  REQUIRE(figures.Set(past, kFigure));
  REQUIRE(figures.Of(past) == kFigure);
  REQUIRE(figures.Size() == PackageTargetRoute::kMaxQuests);
}
