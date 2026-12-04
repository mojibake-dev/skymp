#include "libespm/RACE.h"
#include "libespm/RecordHeaderAccess.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <optional>

namespace espm {

RACE::Data RACE::GetData(
  CompressedFieldsCache& compressedFieldsCache) const noexcept
{
  Data result;
  std::optional<float> pendingStaggerOffset;
  RecordHeaderAccess::IterateFields(
    this,
    [&](const char* type, uint32_t size, const char* data) {
      if (!std::memcmp(type, "DATA", 4)) {
        result.height[0] = *reinterpret_cast<const float*>(data + 16);
        result.height[1] = *reinterpret_cast<const float*>(data + 20);
        result.flags = *reinterpret_cast<const uint32_t*>(data + 32);
        result.startingHealth = *reinterpret_cast<const float*>(data + 36);
        result.startingMagicka = *reinterpret_cast<const float*>(data + 40);
        result.startingStamina = *reinterpret_cast<const float*>(data + 44);
        result.healRegen = *reinterpret_cast<const float*>(data + 84);
        result.magickaRegen = *reinterpret_cast<const float*>(data + 88);
        result.staminaRegen = *reinterpret_cast<const float*>(data + 92);
        result.unarmedDamage = *reinterpret_cast<const float*>(data + 96);
        result.unarmedReach = *reinterpret_cast<const float*>(data + 100);
        result.baseMass = *reinterpret_cast<const float*>(data + 52);
      } else if (size >= sizeof(uint32_t) &&
                 (!std::memcmp(type, "WKMV", 4) ||
                  !std::memcmp(type, "RNMV", 4) ||
                  !std::memcmp(type, "SWMV", 4) ||
                  !std::memcmp(type, "FLMV", 4) ||
                  !std::memcmp(type, "SNMV", 4) ||
                  !std::memcmp(type, "SPMV", 4))) {
        static constexpr const char* kSlots[6] = { "WKMV", "RNMV", "SWMV",
                                                   "FLMV", "SNMV", "SPMV" };
        for (size_t i = 0; i < 6; ++i) {
          if (!std::memcmp(type, kSlots[i], 4)) {
            std::memcpy(&result.movementTypes[i], data, sizeof(uint32_t));
          }
        }
      } else if (!std::memcmp(type, "SPLO", 4)) {
        result.spells.emplace(*reinterpret_cast<const uint32_t*>(data));
      } else if (!std::memcmp(type, "ATKD", 4) && size >= 24) {
        // attack angle and strike angle: bytes 16 and 20 of ATKD (UESP;
        // CommonLibSSE-NG BGSAttackData::AttackData's order). Forward attacks
        // only: Update.esm's mounted side attacks (attackStart_MC_*: attack
        // angle 90 or -90, strike 85) aim a rider's cone to its side, and
        // mounted combat is not ruled yet
        const float attackAngle = *reinterpret_cast<const float*>(data + 16);
        if (attackAngle == 0.f) {
          result.widestStrikeAngle =
            std::max(result.widestStrikeAngle,
                     *reinterpret_cast<const float*>(data + 20));
        }
        pendingStaggerOffset.reset();
        if (size >= 28) {
          pendingStaggerOffset = *reinterpret_cast<const float*>(data + 24);
        }
      } else if (!std::memcmp(type, "ATKE", 4) && pendingStaggerOffset) {
        std::string event(data, strnlen(data, size));
        std::transform(event.begin(), event.end(), event.begin(),
                       [](unsigned char c) { return std::tolower(c); });
        result.attackStaggerOffsets[event] = *pendingStaggerOffset;
        pendingStaggerOffset.reset();
      }
    },
    compressedFieldsCache);
  return result;
}

}
