#pragma once
#include "RecordHeader.h"

#pragma pack(push, 1)

namespace espm {

class CONT final : public RecordHeader
{
public:
  static constexpr auto kType = "CONT";

  struct ContainerObject
  {
    uint32_t formId = 0;
    uint32_t count = 0;
  };

  // DATA's flags byte: CommonLibSSE-NG CONT_DATA::Flag (TESObjectCONT.h:18-24)
  static constexpr uint8_t kRespawn = 1 << 1;

  struct Data
  {
    const char* editorId = "";
    const char* fullName = "";
    std::vector<ContainerObject> objects;
    // DATA's flags, kRespawn among them: whether a cell's reset resets the
    // container (fn 19804)
    uint8_t flags = 0;
  };

  Data GetData(CompressedFieldsCache& compressedFieldsCache) const noexcept;
};
static_assert(sizeof(CONT) == sizeof(RecordHeader));

}

#pragma pack(pop)
