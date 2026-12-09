#pragma once
#include <cstdint>

// A cell's reset as the engine makes it: the reset pass's visitor (Address
// Library 19286) resets each reference of the cell (19804: a container by its
// base's CONT_DATA kRespawn, TESObjectCONT.h:22), then sends the reference's
// reset event (19365, TESResetEvent through ScriptEventSourceHolder,
// ScriptEventSourceHolder.h:98), some 2500 of them in one pass of a dungeon.
// One clock, the host's engine's (ADR-095 decision 1): what the server
// records of a reference returns at its cell's reset, so the game that owns
// the reference for the record queues its reset as the owner's
// ObjectReference.Reset on it, the one script channel's row (ADR-068). The
// pass's references are filtered here, before anything crosses into JS: only
// a kind whose reset a server record follows is queued. The header is std
// only, so the server's T0 build reaches it by path.
namespace ResetPass {

// FormType values (CommonLibSSE-NG FormTypes.h:163-192)
constexpr std::uint8_t kScroll = 0x17;
constexpr std::uint8_t kArmor = 0x1A;
constexpr std::uint8_t kBook = 0x1B;
constexpr std::uint8_t kContainer = 0x1C;
constexpr std::uint8_t kDoor = 0x1D;
constexpr std::uint8_t kIngredient = 0x1E;
constexpr std::uint8_t kLight = 0x1F;
constexpr std::uint8_t kMisc = 0x20;
constexpr std::uint8_t kTree = 0x26;
constexpr std::uint8_t kFlora = 0x27;
constexpr std::uint8_t kWeapon = 0x29;
constexpr std::uint8_t kAmmo = 0x2A;
constexpr std::uint8_t kKey = 0x2D;
constexpr std::uint8_t kAlchemy = 0x2E;
constexpr std::uint8_t kSoulGem = 0x34;

// a reference the reset pass reached, as the filter reads it
struct Reached
{
  // its base's FormType
  std::uint8_t baseFormType = 0;
  // an actor (FormType::ActorCharacter): its death is the record's
  bool actor = false;
  // a light its base lets a player carry (TESObjectLIGH::CanBeCarried)
  bool carriedLight = false;
  // a script attached to it, whose record the server may hold
  bool scripted = false;
  // this game owns it for the record
  bool ownedForRecord = false;
};

// a base whose reference's reset a server record follows with no script: a
// container (its contents), a door (its lock and its open state), a flora or
// a tree (its harvest), an item (its take, the server's item kinds,
// espm::utils::IsItem; a light only when it is carried)
inline bool RecordedKind(std::uint8_t a_baseFormType, bool a_carriedLight)
{
  switch (a_baseFormType) {
    case kContainer:
    case kDoor:
    case kTree:
    case kFlora:
    case kScroll:
    case kArmor:
    case kBook:
    case kIngredient:
    case kMisc:
    case kWeapon:
    case kAmmo:
    case kKey:
    case kAlchemy:
    case kSoulGem:
      return true;
    case kLight:
      return a_carriedLight;
    default:
      return false;
  }
}

// whether a reset reference's harvested look is put back onto its 3D after
// the pass: a tree or a flora whose 3D stands, whoever owns it for the
// record, since the look is this game's own drawing. The visitor clears the
// harvested flag alone (Address Library 14647, called from 19286) and never
// puts the flag's look onto 3D that already stands; the engine's own revert
// (19532) and its 3D load (19727) both do, with 14865. A reference with no 3D
// gets the look when its 3D loads
inline bool ReappliesLook(std::uint8_t a_baseFormType, bool a_has3d)
{
  return a_has3d && (a_baseFormType == kTree || a_baseFormType == kFlora);
}

// whether a reset event's reference is queued as its owner's Reset: this
// game owns it for the record, and it is an actor, a scripted reference or
// a recorded kind
inline bool Queues(const Reached& a_ref)
{
  return a_ref.ownedForRecord &&
    (a_ref.actor || a_ref.scripted ||
     RecordedKind(a_ref.baseFormType, a_ref.carriedLight));
}
}
