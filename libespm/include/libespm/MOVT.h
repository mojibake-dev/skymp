#pragma once
#include "RecordHeader.h"

#pragma pack(push, 1)

namespace espm {

// movement type
class MOVT final : public RecordHeader
{
public:
  static constexpr auto kType = "MOVT";

  struct Data
  {
    // SPED's linear speeds, units a second: left walk and run, right walk
    // and run, forward walk and run, back walk and run (its first eight
    // floats; the three after are rotation rates). Skyrim.esm's
    // NPC_Sprinting_MT 0x34d9c holds forward run 500, NPC_Default_MT
    // 0x3580d 370, Deer_Default_MT 0x59658 833
    float speeds[8] = {};

    // the fastest of them
    float TopSpeed() const noexcept;
  };

  Data GetData(CompressedFieldsCache& compressedFieldsCache) const noexcept;
};

static_assert(sizeof(MOVT) == sizeof(RecordHeader));

}

#pragma pack(pop)
