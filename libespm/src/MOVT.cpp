#include "libespm/MOVT.h"
#include "libespm/RecordHeaderAccess.h"
#include <algorithm>
#include <cstring>

namespace espm {

float MOVT::Data::TopSpeed() const noexcept
{
  return *std::max_element(std::begin(speeds), std::end(speeds));
}

MOVT::Data MOVT::GetData(
  CompressedFieldsCache& compressedFieldsCache) const noexcept
{
  Data result;
  RecordHeaderAccess::IterateFields(
    this,
    [&](const char* type, uint32_t size, const char* data) {
      if (!std::memcmp(type, "SPED", 4) && size >= sizeof(result.speeds)) {
        std::memcpy(result.speeds, data, sizeof(result.speeds));
      }
    },
    compressedFieldsCache);
  return result;
}

}
