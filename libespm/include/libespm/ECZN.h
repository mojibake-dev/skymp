#pragma once
#include "RecordHeader.h"

#pragma pack(push, 1)

namespace espm {

// An encounter zone (ECZN): its DATA, twelve bytes in the files, in
// CommonLibSSE-NG's ENCOUNTER_ZONE_DATA order (include/RE/B/
// BGSEncounterZone.h:8-28): the owner and the location (form ids), the
// owner's rank, the minimum level, the flags and the maximum level, whose 0
// is none.
class ECZN final : public RecordHeader
{
public:
  static constexpr auto kType = "ECZN";

  // ENCOUNTER_ZONE_DATA::Flag (BGSEncounterZone.h:11-17)
  enum Flags : uint8_t
  {
    NeverResets = 0x01,
    MatchPCBelowMinimumLevel = 0x02,
    DisableCombatBoundary = 0x04
  };

  struct Data
  {
    uint32_t ownerId = 0;
    uint32_t locationId = 0;
    int8_t ownerRank = 0;
    int8_t minLevel = 0;
    uint8_t flags = 0;
    int8_t maxLevel = 0;
  };

  Data GetData(CompressedFieldsCache& compressedFieldsCache) const noexcept;
};

static_assert(sizeof(ECZN) == sizeof(RecordHeader));

}

#pragma pack(pop)
