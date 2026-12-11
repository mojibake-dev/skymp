#include "../skymp5-server/cpp/server_guest_lib/CrimeReach.h"
#include <catch2/catch_all.hpp>

// A crime's alarm reaches past the criminal's own cell (CrimeReach.h): through
// a load door within 4000 units of the criminal, to an actor standing within
// 4000 units of where that door lands, the alarm raised on either side of it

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
  // a guard 4500 units from the landing does not
  REQUIRE_FALSE(CrimeReach::Reaches(kHouse, thief, kTamriel,
                                    { 21900.f, -9600.f, -4600.f }, doors));
  // a door 4500 units from the thief is beyond the walk
  const std::vector<Door> far{
    { { 0.f, -4800.f, 64.f }, kTamriel, { 17400.f, -9600.f, -4600.f } },
  };
  REQUIRE_FALSE(CrimeReach::Reaches(kHouse, thief, kTamriel,
                                    { 17700.f, -9600.f, -4600.f }, far));
  // the thief's own space is reached as before, at any distance
  REQUIRE(CrimeReach::Reaches(kHouse, thief, kHouse, { 900.f, 0.f, 0.f }, {}));
}

TEST_CASE("A guard seated 3000 units from a house's door, whose alarm the "
          "thief raised picking its lock outside, is reached once the thief "
          "stands inside",
          "[CrimeReach]")
{
  using CrimeReach::Door;
  using CrimeReach::Point;
  constexpr std::uint32_t kHouse = 0x165a0;
  constexpr std::uint32_t kTamriel = 0x3c;
  // the thief just inside the door it opened, the claim judged there
  const Point thief{ -180.f, -300.f, 148.f };
  // the house's door inside, landing by its street door outside
  const std::vector<Door> doors{
    { { -184.f, -376.f, 148.f }, kTamriel, { 17752.f, -10389.f, -4552.f } },
  };
  // the guard on his seat by the gate, 3012 units from the landing
  REQUIRE(CrimeReach::Reaches(kHouse, thief, kTamriel,
                              { 19126.f, -7709.f, -3592.f }, doors));
}
