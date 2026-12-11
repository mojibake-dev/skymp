#pragma once
#include <cmath>
#include <cstdint>
#include <vector>

// Whether a crime's alarm reaches an actor, as the criminal's engine walks it:
// the crime's walk of the references near the criminal (39361), which follows
// load doors into further spaces, then the walk of the process lists (39695),
// where an actor in another space answers when it stands near a load door the
// walk found (the engine's iCrimeAlarmRecDistance and
// iCrimeAlarmLowRecDistance at their defaults). The server's gate of a crime
// witness's claim (ActionListener::OnActorClaim, purpose 4) asks it. The
// header is std only, so the unit build reaches it by path
namespace CrimeReach {

struct Point
{
  float x = 0.f;
  float y = 0.f;
  float z = 0.f;
};

// a load door in the criminal's own space and the far side it lands on
struct Door
{
  Point at;
  std::uint32_t farSpace = 0;
  Point farAt;
};

// iCrimeAlarmRecDistance: the walk's reach from the criminal
inline constexpr float kAlarmReach = 4000.f;
// iCrimeAlarmLowRecDistance: an actor's reach to a door the walk found
inline constexpr float kDoorReach = 2000.f;

inline float Distance(const Point& a, const Point& b)
{
  const float dx = a.x - b.x;
  const float dy = a.y - b.y;
  const float dz = a.z - b.z;
  return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// whether the alarm of a crime at `criminal` in `criminalSpace` reaches an
// actor at `actor` in `actorSpace`, given the load doors of the criminal's
// space
inline bool Reaches(std::uint32_t criminalSpace, const Point& criminal,
                    std::uint32_t actorSpace, const Point& actor,
                    const std::vector<Door>& doors)
{
  if (criminalSpace == actorSpace) {
    return true;
  }
  for (const auto& door : doors) {
    if (door.farSpace == actorSpace &&
        Distance(door.at, criminal) <= kAlarmReach &&
        Distance(door.farAt, actor) <= kDoorReach) {
      return true;
    }
  }
  return false;
}
}
