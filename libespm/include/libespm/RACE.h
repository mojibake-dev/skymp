#pragma once
#include "RecordHeader.h"
#include <map>
#include <set>
#include <string>

#pragma pack(push, 1)

namespace espm {

class RACE final : public RecordHeader
{
public:
  static constexpr auto kType = "RACE";

  enum Flags : uint32_t
  {
    kPlayable = 0x00000001,
    kFaceGenHead = 0x00000002,
    kChild = 0x00000004,
    kTiltFrontBack = 0x00000008,
    kTiltLeftRight = 0x00000010,
    kNoShadow = 0x00000020,
    kSwims = 0x00000040,
    kFlies = 0x00000080,
    kWalks = 0x00000100,
    kImmobile = 0x00000200,
    kNotPushable = 0x00000400,
    kNoCombatInWater = 0x00000800,
    kNoRotatingToHeadTrack = 0x00001000,
    kDontShowBloodSpray = 0x00002000,
    kDontShowBloodDecal = 0x00004000,
    kUsesHeadTrackAnims = 0x00008000,
    kSpellsAlignWMagicNode = 0x00010000,
    kUseWorldRaycastsForFootIK = 0x00020000,
    kAllowRagdollCollision = 0x00040000,
    kRegenHPInCombat = 0x00080000,
    kCantOpenDoors = 0x00100000,
    kAllowPCDialogue = 0x00200000,
    kNoKnockdowns = 0x00400000,
    kAllowPickpocket = 0x00800000,
    kAlwaysUseProxyController = 0x01000000,
    kDontShowWeaponBlood = 0x02000000,
    kOverlayHeadPartList = 0x04000000,
    kOverrideHeadPartList = 0x08000000,
    kCanPickupItems = 0x10000000,
    kAllowMultipleMembraneShaders = 0x20000000,
    kCanDualWield = 0x40000000,
    kAvoidsRoads = 0x80000000
  };

  struct Data
  {
    // DATA's body heights (bytes 16 and 20: male, female; UESP, "Skyrim
    // Mod:Mod File Format/RACE"), a factor of an actor's scale
    float height[2] = { 1.f, 1.f };
    uint32_t flags = 0;
    float startingHealth = 0.f;
    float startingMagicka = 0.f;
    float startingStamina = 0.f;
    float healRegen = 0.f;
    float magickaRegen = 0.f;
    float staminaRegen = 0.f;
    float unarmedDamage = 0.f;
    float unarmedReach = 0.f;
    // the widest strike angle among the race's forward attacks (ATKD with an
    // attack angle of 0; the half angle of the engine's hit cone per
    // attack), 0 for a race with none
    float widestStrikeAngle = 0.f;
    // DATA's base mass (byte 52; actor value Mass, 1 for the playable races)
    float baseMass = 1.f;
    // each attack's stagger offset (ATKD byte 24) by the event the ATKE
    // after it names, lower case: an attack's stagger scales with it, 0 for
    // a plain swing in the masters
    std::map<std::string, float> attackStaggerOffsets = {};

    std::set<uint32_t> spells = {};
    // the race's movement types, file-local MOVT form ids, 0 for none: walk,
    // run, swim, fly, sneak and sprint (WKMV, RNMV, SWMV, FLMV, SNMV, SPMV)
    uint32_t movementTypes[6] = {};
  };

  Data GetData(CompressedFieldsCache& compressedFieldsCache) const noexcept;
};

static_assert(sizeof(RACE) == sizeof(RecordHeader));

}

#pragma pack(pop)
