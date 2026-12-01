#pragma once
#include <cstdint>

// An encounter zone's level bounds (libespm ECZN's DATA): the minimum, the
// flags (ECZN::Flags) and the maximum, whose 0 is none, with the zone's form
// id
struct EncounterZoneLevels
{
  uint32_t zoneId = 0;
  int8_t minLevel = 0;
  uint8_t flags = 0;
  int8_t maxLevel = 0;
};

// The level an actor placed in `zone` rolls its leveled base at, for the
// level the server rolls at (ADR-049 decision 1)
inline uint16_t ZoneRollLevel(uint16_t level, const EncounterZoneLevels&)
{
  return level;
}
