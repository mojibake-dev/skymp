#include "../skymp5-server/cpp/server_guest_lib/CrimeReach.h"
#include <catch2/catch_all.hpp>

// A crime's alarm reaches past the criminal's own cell as the engine's walk
// does (CrimeReach.h): through a load door within 4000 units of the criminal,
// to an actor standing within 2000 units of where that door lands

TEST_CASE("A guard outside the house a thief is in is reached through its "
          "door, and no farther",
          "[CrimeReach]")
{
  using CrimeReach::Door;
  using CrimeReach::Point;
  constexpr std::uint32_t kHouse = 0x165a0;
  constexpr std::uint32_t kTamriel = 0x3c;
  const Point thief{ -100.f, -300.f, 68.f };
  // the house's door inside, landing on the street outside
  const std::vector<Door> doors{
    { { 0.f, -1200.f, 64.f }, kTamriel, { 17400.f, -9600.f, -4600.f } },
  };
  // a guard 300 units from the street landing hears it
  REQUIRE(CrimeReach::Reaches(kHouse, thief, kTamriel,
                              { 17700.f, -9600.f, -4600.f }, doors));
  // a guard 2500 units from the landing does not
  REQUIRE_FALSE(CrimeReach::Reaches(kHouse, thief, kTamriel,
                                    { 19900.f, -9600.f, -4600.f }, doors));
  // a door 4500 units from the thief is beyond the walk
  const std::vector<Door> far{
    { { 0.f, -4800.f, 64.f }, kTamriel, { 17400.f, -9600.f, -4600.f } },
  };
  REQUIRE_FALSE(CrimeReach::Reaches(kHouse, thief, kTamriel,
                                    { 17700.f, -9600.f, -4600.f }, far));
  // the thief's own space is reached as before, at any distance
  REQUIRE(CrimeReach::Reaches(kHouse, thief, kHouse, { 900.f, 0.f, 0.f }, {}));
}
