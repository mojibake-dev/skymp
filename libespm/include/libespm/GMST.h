#pragma once
#include "RecordHeader.h"

#pragma pack(push, 1)

namespace espm {

// game settings
class GMST final : public RecordHeader
{
public:
  static constexpr auto kType = "GMST";

  static constexpr uint32_t kFCombatDistance = 0x00055640;
  static constexpr uint32_t kFCombatBashReach = 0x00055641;
  static constexpr uint32_t kFMaxArmorRating = 0x00037DEB;
  static constexpr uint32_t kFArmorScalingFactor = 0x00021A72;
  // The base sneak attack multipliers by weapon type, as Skyrim.esm holds
  // them (an ESM reader's find GMST CombatSneak)
  static constexpr uint32_t kFCombatSneakHandMult = 0x00050DA3;
  static constexpr uint32_t kFCombatSneak1HSwordMult = 0x00050DA2;
  static constexpr uint32_t kFCombatSneak1HMaceMult = 0x00050DA1;
  static constexpr uint32_t kFCombatSneak1HAxeMult = 0x00050DA0;
  static constexpr uint32_t kFCombatSneak1HDaggerMult = 0x00050D9F;
  static constexpr uint32_t kFCombatSneak2HSwordMult = 0x00069F47;
  static constexpr uint32_t kFCombatSneak2HAxeMult = 0x00069F48;
  // The block settings, as Skyrim.esm holds them (an ESM reader's find
  // GMST Block and Shield)
  static constexpr uint32_t kFShieldBaseFactor = 0x000130FE;
  static constexpr uint32_t kFShieldScalingFactor = 0x0003189B;
  static constexpr uint32_t kFBlockWeaponBase = 0x00045C4F;
  static constexpr uint32_t kFBlockWeaponScaling = 0x00045C50;
  static constexpr uint32_t kFBlockPowerAttackMult = 0x0004E609;
  static constexpr uint32_t kFArmorRatingBase = 0x0001A157;
  static constexpr uint32_t kFArmorRatingMax = 0x0001A158;
  // The stagger settings Skyrim.esm sets (an ESM reader's find GMST
  // Stagger; Update, Dawnguard and Dragonborn set none); the others keep the
  // executable's defaults
  static constexpr uint32_t kFStaggerPlayerMassMult = 0x000C3CBC;
  static constexpr uint32_t kFStaggerMassOffsetBase = 0x000E6C4E;
  static constexpr uint32_t kFStaggerMin = 0x000D33A3;
  static constexpr uint32_t kFStaggerBlockBase = 0x00055A99;
  static constexpr uint32_t kFStaggerBlockMult = 0x0003189C;
  static constexpr uint32_t kFStaggerBlockAttackShieldBase = 0x0004E50B;
  static constexpr uint32_t kFStaggerBlockAttackShieldMult = 0x00055A98;
  static constexpr uint32_t kFStaggerBlockingMult = 0x00015BDD;
  static constexpr uint32_t kIStaggerAttackChance = 0x0010B0DE;
  // The cell reset hours, as Skyrim.esm holds them (an ESM reader on
  // Skyrim.esm: 240 and 720; none of the lab's other 93
  // plugins carries either, the deaths)
  static constexpr uint32_t kIHoursToRespawnCell = 0x000D3646;
  static constexpr uint32_t kIHoursToRespawnCellCleared = 0x000D3647;
  // The count of friendly hits the engine tolerates in combat, 4 in
  // Skyrim.esm (an ESM reader's find GMST Friend, Ally and Hit on the masters
  // Skyrim.esm, Dawnguard.esm and Dragonborn.esm, the one
  // friendly-hit setting the three set; Update.esm unread); the executable's
  // other friendly-hit settings keep its defaults (ADR-077 decision 5)
  static constexpr uint32_t kIFriendHitCombatAllowed = 0x0001A23D;
  // An auto-calc NPC's level settings, as Skyrim.esm holds them (Update,
  // Dawnguard, HearthFires and Dragonborn set
  // none): the health each level past the first adds, the player base's
  // own, and the points each level past the first shares out by the class's
  // weights
  static constexpr uint32_t kFNPCHealthLevelBonus = 0x00023BB9;
  static constexpr uint32_t kFPCHealthLevelBonus = 0x0010CFB7;
  static constexpr uint32_t kIAVDhmsLevelUp = 0x00021A73;
  // Update.esm's record of the multiplier on the damage the player takes at
  // Legendary, 3 over the executable's 2.5: the id within Update.esm, which
  // the load order places (FormDesc). No master file sets the other eleven
  // fDiffMultHPToPC* and fDiffMultHPByPC* settings
  static constexpr uint32_t kUpdateFDiffMultHPToPCL = 0x000009D5;

  struct Data
  {
    float value = 0.f;
    // the same four bytes for an integer setting (an "i" name)
    int32_t intValue = 0;
  };

  Data GetData(CompressedFieldsCache& compressedFieldsCache) const noexcept;
};

static_assert(sizeof(GMST) == sizeof(RecordHeader));

}

#pragma pack(pop)
