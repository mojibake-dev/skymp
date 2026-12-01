#include "libespm/ECZN.h"
#include "libespm/RecordHeaderAccess.h"
#include <cstring>

namespace espm {

ECZN::Data ECZN::GetData(
  CompressedFieldsCache& compressedFieldsCache) const noexcept
{
  Data result;
  RecordHeaderAccess::IterateFields(
    this,
    [&](const char* type, uint32_t size, const char* data) {
      if (!std::memcmp(type, "DATA", 4) && size >= 12) {
        std::memcpy(&result.ownerId, data, 4);
        std::memcpy(&result.locationId, data + 4, 4);
        std::memcpy(&result.ownerRank, data + 8, 1);
        std::memcpy(&result.minLevel, data + 9, 1);
        std::memcpy(&result.flags, data + 10, 1);
        std::memcpy(&result.maxLevel, data + 11, 1);
      }
    },
    compressedFieldsCache);
  return result;
}

}
