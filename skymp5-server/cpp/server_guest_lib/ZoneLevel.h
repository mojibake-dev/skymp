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
// level the server rolls at (ADR-049 decision 1), as the engine computes a
// zone's level from the player's (fn 18198, 1.6.1170): below the zone's
// minimum, the minimum, or that level when the zone has
// MatchPCBelowMinimumLevel; at or above it, the minimum plus 0.6 of the
// levels above it, truncated (the binary's constant); then the maximum, when
// it is not 0, caps it
inline uint16_t ZoneRollLevel(uint16_t level, const EncounterZoneLevels& zone)
{
  constexpr float kAboveMinimum = 0.6f;
  constexpr uint8_t kMatchPCBelowMinimumLevel = 0x02;
  const uint16_t minLevel = static_cast<uint8_t>(zone.minLevel);
  const uint16_t maxLevel = static_cast<uint8_t>(zone.maxLevel);
  uint16_t out = level;
  if (level < minLevel) {
    if (!(zone.flags & kMatchPCBelowMinimumLevel)) {
      out = minLevel;
    }
  } else {
    out = static_cast<uint16_t>(static_cast<float>(level - minLevel) *
                                  kAboveMinimum +
                                static_cast<float>(minLevel));
  }
  if (maxLevel != 0 && out > maxLevel) {
    out = maxLevel;
  }
  return out;
}
