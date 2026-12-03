#include "../skyrim-platform/src/platform_se/skyrim_platform/CrimeClaim.h"
#include <catch2/catch_all.hpp>

// A crime's witness (CrimeClaim.h, ActorClaim purpose 4). The header is std
// only, so the server's T0 build reaches it by path, as ForceGreetTest.cpp
// reaches ForceGreet.h

TEST_CASE("A guest's theft in full view of a guard the host's game runs "
          "claims the guard on the guest's game: its copy holds the guest's "
          "crime and its host relayed seeing the guest",
          "[CrimeClaim]")
{
  // a guard's copy on the thief's game, handed the crime, its host's relayed
  // levels 48 and 83
  REQUIRE(CrimeClaim::Claims(false, true, true, true, 48));
  REQUIRE(CrimeClaim::Claims(false, true, true, true, 83));
}

TEST_CASE("A witness is not claimed when its host never relayed seeing the "
          "thief, when it holds no crime or another's, or when this game "
          "runs it already",
          "[CrimeClaim]")
{
  // relayed unseen, or nothing relayed yet
  REQUIRE_FALSE(CrimeClaim::Claims(false, true, true, true, -1000));
  REQUIRE_FALSE(CrimeClaim::Claims(false, true, true, true, 0));
  REQUIRE_FALSE(CrimeClaim::Claims(false, true, true, false, 83));
  // no crime to react to, or a crime whose criminal is not this game's
  // player
  REQUIRE_FALSE(CrimeClaim::Claims(false, false, true, true, 83));
  REQUIRE_FALSE(CrimeClaim::Claims(false, true, false, true, 83));
  // an actor this game's engine simulates reacts here already
  REQUIRE_FALSE(CrimeClaim::Claims(true, true, true, true, 83));
}

TEST_CASE("Each crime a witness holds is claimed once, and a new crime it "
          "holds after is claimed again",
          "[CrimeClaim]")
{
  CrimeClaim::Once once;
  constexpr std::uint32_t kGuard = 0x1000f7;
  constexpr std::uintptr_t kTheft = 0x1000;
  constexpr std::uintptr_t kSecondTheft = 0x2000;
  REQUIRE(once.First(kGuard, kTheft));
  REQUIRE_FALSE(once.First(kGuard, kTheft));
  REQUIRE(once.First(kGuard, kSecondTheft));
  // the crime reacted to and cleared: the same address reused later is a new
  // crime
  once.Clear(kGuard);
  REQUIRE(once.First(kGuard, kSecondTheft));
}

TEST_CASE("A shop owner the host's game runs, warning the guest at its day's "
          "first theft he saw, is claimed on the guest's game so he walks up "
          "and speaks there; unseen, or run here, he is not",
          "[CrimeClaim]")
{
  // the steal warning sits on the copy here, its AI off, until the claim
  REQUIRE(CrimeClaim::ClaimsWarner(false, true, true, 92));
  REQUIRE_FALSE(CrimeClaim::ClaimsWarner(false, true, true, -1000));
  REQUIRE_FALSE(CrimeClaim::ClaimsWarner(false, true, false, 92));
  REQUIRE_FALSE(CrimeClaim::ClaimsWarner(false, false, true, 92));
  REQUIRE_FALSE(CrimeClaim::ClaimsWarner(true, true, true, 92));
}

TEST_CASE("A guard the host's game runs that would arrest this game's "
          "wanted player on sight is claimed on this game",
          "[CrimeClaim]")
{
  REQUIRE(CrimeClaim::ClaimsWanted(false, true, true, 48));
}

TEST_CASE("A claimed guard running his alarm package is held, so the claim "
          "outlasts his walk-up",
          "[CrimeClaim]")
{
  REQUIRE(CrimeClaim::Holds(false, false, true));
}

TEST_CASE("A guard that would not arrest this game's player on sight, one "
          "its host never reported seeing the player, and one this game "
          "already simulates are not claimed as a wanted player's guard",
          "[CrimeClaim]")
{
  REQUIRE_FALSE(CrimeClaim::ClaimsWanted(false, false, true, 48));
  REQUIRE_FALSE(CrimeClaim::ClaimsWanted(false, true, false, 0));
  REQUIRE_FALSE(CrimeClaim::ClaimsWanted(false, true, true, 0));
  REQUIRE_FALSE(CrimeClaim::ClaimsWanted(true, true, true, 48));
}

TEST_CASE("An actor holding no crime, warning nobody and running no alarm "
          "package is not held, so its claim's quiet window runs; a crime "
          "held or a warning run holds it as before",
          "[CrimeClaim]")
{
  REQUIRE_FALSE(CrimeClaim::Holds(false, false, false));
  REQUIRE(CrimeClaim::Holds(true, false, false));
  REQUIRE(CrimeClaim::Holds(false, true, false));
}

TEST_CASE("A copy the thief's alarm hands its own player's crime to is "
          "claimed at the alarm with no detection gate",
          "[CrimeClaim]")
{
  // a puppet here, the crime its own player's: claimed at the alarm's call
  REQUIRE(CrimeClaim::ClaimsAtAlarm(true, true));
  // an actor this game runs reacts on its own engine; another's crime is
  // not this game's
  REQUIRE_FALSE(CrimeClaim::ClaimsAtAlarm(false, true));
  REQUIRE_FALSE(CrimeClaim::ClaimsAtAlarm(true, false));
}

TEST_CASE("An interrupt package's end on a puppet pending a crime claim is "
          "refused until its promote and runs on any other actor",
          "[CrimeClaim]")
{
  REQUIRE(CrimeClaim::RefusesInterruptEnd(true, true));
  REQUIRE_FALSE(CrimeClaim::RefusesInterruptEnd(true, false));
  REQUIRE_FALSE(CrimeClaim::RefusesInterruptEnd(false, true));
  REQUIRE_FALSE(CrimeClaim::RefusesInterruptEnd(false, false));
}
