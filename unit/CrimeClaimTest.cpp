#include "../skyrim-platform/src/platform_se/skyrim_platform/CrimeClaim.h"
#include <catch2/catch_all.hpp>

// A crime's witness (CrimeClaim.h, ActorClaim purpose 4). The header is std
// only, so the server's T0 build reaches it by path, as ForceGreetTest.cpp
// reaches ForceGreet.h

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
  REQUIRE(CrimeClaim::ClaimsAtAlarm(true, false, false, true));
  // another's crime is not this game's
  REQUIRE_FALSE(CrimeClaim::ClaimsAtAlarm(true, false, false, false));
}

TEST_CASE("A copy another game runs that the alarm hands its player's crime "
          "to is claimed whether a puppet or a released copy, and a figure "
          "never is",
          "[CrimeClaim]")
{
  // a released copy (its AI on, not a puppet) another game runs: the guard
  // outside a house whose alarm reached him through its door
  REQUIRE(CrimeClaim::ClaimsAtAlarm(false, false, false, true));
  // another player's figure is never claimed for a crime
  REQUIRE_FALSE(CrimeClaim::ClaimsAtAlarm(false, false, true, true));
}

TEST_CASE("An actor this game runs that its alarm hands its player's crime "
          "to is claimed at the alarm, so his cell's next host never takes "
          "his walk after the criminal",
          "[CrimeClaim]")
{
  // the guard seated on the street this game hosts when its player picks a
  // house's lock and steps inside: the street passes to the other game, and
  // his walk to the house's door stays this game's
  REQUIRE(CrimeClaim::ClaimsAtAlarm(false, true, false, true));
  // a figure this game shows is never claimed, run here or not
  REQUIRE_FALSE(CrimeClaim::ClaimsAtAlarm(false, true, true, true));
}

TEST_CASE("An owner that takes this game's player's trespass package is "
          "claimed whichever game runs it, and one that declines it or a "
          "figure is not",
          "[CrimeClaim]")
{
  // a resident of a house another game hosts, a puppet here, takes the
  // package: claimed, so this game's engine runs its warnings to the alarm
  REQUIRE(CrimeClaim::ClaimsAtTrespass(true, true, false, false));
  // a released copy another game runs takes it: claimed alike
  REQUIRE(CrimeClaim::ClaimsAtTrespass(true, false, false, false));
  // an owner this game runs takes it: claimed alike, so its chase out of
  // the house stays this game's
  REQUIRE(CrimeClaim::ClaimsAtTrespass(true, false, true, false));
  // the engine's own pick declined it (at most two takers)
  REQUIRE_FALSE(CrimeClaim::ClaimsAtTrespass(false, true, false, false));
  // another player's figure witnesses no crime
  REQUIRE_FALSE(CrimeClaim::ClaimsAtTrespass(true, false, false, true));
}

TEST_CASE("An interrupt package's end on a puppet pending a crime claim is "
          "refused until its promote and runs on any other actor",
          "[CrimeClaim]")
{
  REQUIRE(CrimeClaim::RefusesInterruptEnd(true, true, false));
  REQUIRE_FALSE(CrimeClaim::RefusesInterruptEnd(true, false, false));
  REQUIRE_FALSE(CrimeClaim::RefusesInterruptEnd(false, true, false));
  REQUIRE_FALSE(CrimeClaim::RefusesInterruptEnd(false, false, false));
}

// the thief's alarm at a later take calls the owner's reaction (37554, from
// Actor::StealAlarm 37422), which ends the warning's package itself (37474)
// before it hands the alarm's: on a puppet still pending its claim that end is
// the crime path's own and runs
TEST_CASE("An interrupt package's end made inside this game's own crime path "
          "runs on a puppet pending a crime claim",
          "[CrimeClaim]")
{
  REQUIRE_FALSE(CrimeClaim::RefusesInterruptEnd(true, true, true));
  REQUIRE_FALSE(CrimeClaim::RefusesInterruptEnd(false, true, true));
  REQUIRE_FALSE(CrimeClaim::RefusesInterruptEnd(true, false, true));
}
