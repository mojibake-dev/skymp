#pragma once
#include "RecordHeader.h"

#pragma pack(push, 1)

namespace espm {

// furniture
class FURN final : public RecordHeader
{
public:
  static constexpr auto kType = "FURN";

  // MNAM, the furniture's active markers and flags. The engine lets the
  // player sleep in furniture with this bit (CommonLibSSE-NG
  // include/RE/T/TESFurniture.h:50, TESFurniture::ActiveMarker::kCanSleep):
  // Skyrim.esm's beds, bedrolls and cots carry it, its chairs do not
  static constexpr uint32_t kCanSleep = 1u << 31;

  // WBDT's first byte, the workbench's type: the menu the engine opens at
  // the furniture (CommonLibSSE-NG include/RE/T/TESFurniture.h:71-81,
  // TESFurniture::WorkBenchData::BenchType). A furniture with no WBDT is
  // kNone
  enum class BenchType : uint8_t
  {
    kNone = 0,
    kCreateObject = 1,
    kSmithingWeapon = 2,
    kEnchanting = 3,
    kEnchantingExperiment = 4,
    kAlchemy = 5,
    kAlchemyExperiment = 6,
    kSmithingArmor = 7,
  };

  struct Data
  {
    uint32_t activeMarkers = 0;
    BenchType benchType = BenchType::kNone;
  };

  Data GetData(CompressedFieldsCache& compressedFieldsCache) const noexcept;
};

static_assert(sizeof(FURN) == sizeof(RecordHeader));

}

#pragma pack(pop)
