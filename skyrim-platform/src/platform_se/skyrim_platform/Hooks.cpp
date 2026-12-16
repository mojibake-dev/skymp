#include "Hooks.h"
#include "BarkTarget.h"
#include "CrimeClaim.h"
#include "CrimeWitness.h"
#include "DetectionReach.h"
#include "EventHandler.h"
#include "EventsApi.h"
#include "FigureNoise.h"
#include "FigurePerks.h"
#include "ForceGreet.h"
#include "FridaHookHandler.h"
#include "FridaHooks.h"
#include "HitNumber.h"
#include "Hosted.h"
#include "JsUtils.h"
#include "MpClientPluginApi.h"
#include "PackageTargetRoute.h"
#include "PapyrusTESModPlatform.h"
#include "PlayerContext.h"
#include "Puppets.h"
#include "ResetVisit.h"
#include "ScriptNatives.h"
#include "SkyrimPlatform.h"
#include <RE/B/BGSPerkRankArray.h>
#include <RE/B/BSContainer.h>
#include <RE/D/DelayFunctor.h>
#include <RE/G/GameSettingCollection.h>
#include <RE/P/PerkEntryVisitor.h>
#include <RE/T/TESPackage.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace hook::internal {

uintptr_t GetAllocationBase(void* ptr)
{
  MEMORY_BASIC_INFORMATION mbi{};
  if (VirtualQuery(ptr, &mbi, sizeof(mbi))) {
    return reinterpret_cast<uintptr_t>(mbi.AllocationBase);
  }
  return 0;
}

std::mutex g_mutex;
std::vector<std::tuple<std::string, std::string, RE::BSScript::IFunction*,
                       uintptr_t, uintptr_t, uintptr_t>>
  g_boundNatives;
}

/**
 * @brief This hooks into the game main cycle
 * which behaves much like "our" tick cycle
 * but with a slight artificial delay between ticks.
 * Is mostly used for testing atm.
 */
struct OnFrameUpdate
{
  static void thunk(std::int64_t unk) { func(unk); };
  static inline REL::Relocation<decltype(&thunk)> func;
};

void InstallOnFrameUpdateHook()
{
  Hooks::write_thunk_call<OnFrameUpdate>(
    Offsets::Hooks::FrameUpdate.address());
}

struct OnConsoleVPrint
{
  static void thunk(void* unk1, const char* msg)
  {
    if (msg) {
      EventHandler::SendEventConsoleMsg(msg);
    }

    func(unk1, msg);
  };
  static inline REL::Relocation<decltype(&thunk)> func;
};

void InstallOnConsoleVPrintHook()
{
  Hooks::write_thunk_call<OnConsoleVPrint>(Offsets::Hooks::VPrint.address());
}

// the quitting host, ADR-047: the
// one call WinMain (36544) makes to the engine's shutdown routine (36551)
// once Main::quitGame is seen true, at WinMain+0x1ae. Every quit sets that
// byte and passes here on the main thread with the network thread alive:
// the console's qqq, the main and system menus' Quit, Alt-F4 and the
// title bar's X (WM_DESTROY), Skyrim Platform's own exitProcess; the engine
// never calls ExitProcess itself, the CRT does after WinMain returns (a
// static read, not yet traced).
// The client is torn down first, so its disconnect
// datagram goes out before the engine's teardown and the server passes the
// quitter's cells at once, not at the 4 s stale rule or netcode's 15 s
// timeout (a 24 s wait). The teardown's wait
// is bounded in the client (wire-client-ffi, 200 ms). The shutdown
// routine's arguments are unread: the four integer-register arguments are
// forwarded as they came, the result as it returns.
struct OnQuitShutdown
{
  static std::int64_t thunk(std::int64_t a1, std::int64_t a2, std::int64_t a3,
                            std::int64_t a4)
  {
    const auto started = std::chrono::steady_clock::now();
    bool destroyed = false;
    try {
      destroyed = MpClientPluginApi::DestroyClientAtQuit();
    } catch (std::exception& e) {
      logger::error("[verb:cell-host] quit: the client's teardown threw: {}",
                    e.what());
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - started)
                      .count();
    const bool fastExit = MpClientPluginApi::QuitFastExit();
    logger::info(
      "[verb:cell-host] quit: {} in {} ms; the engine's shutdown {}",
      destroyed ? "the client disconnected" : "no client to disconnect", ms,
      fastExit ? "is skipped (fast exit)" : "follows");
    // the
    // engine's shutdown crashes at every quit in the Scaleform heap teardown,
    // since two SKSE plugins hold the always-open Loading Menu's IMenu in
    // statics that nothing clears (NextGenDecapitations.dll,
    // DeathDropOverhaul.dll).
    // Nothing of ours needs that teardown: the client is
    // gone above and the logs are flushed here, so the process ends the way
    // the fast-exit plugins end it. skymp5-client's quitFastExit setting
    // (default on) turns it off for a read of the engine's own shutdown
    if (fastExit) {
      try {
        spdlog::default_logger()->flush();
      } catch (...) {
      }
      TerminateProcess(GetCurrentProcess(), 0);
    }
    return func(a1, a2, a3, a4);
  };
  static inline REL::Relocation<decltype(&thunk)> func;
};

void InstallQuitDisconnectHook()
{
  if (!REL::Module::IsAE()) {
    logger::info("[verb:cell-host] the quit hook installs on AE only; the "
                 "disconnect waits for netcode's timeout here");
    return;
  }
  Hooks::write_thunk_call<OnQuitShutdown>(
    Offsets::Hooks::QuitShutdownCall.address());
}

/**
 * One enchanted weapon's hit on an actor reaches that actor's AddTarget twice
 * in the game that runs it (the struck player's own, an NPC's host): from the
 * engine, as the attacker's figure's weapon hits the actor in this game
 * (through the weapon's hand), and from the server's relay of the hit the
 * attacker's own game registered, which skymp5-client casts from the figure
 * through its instant caster (castSpellImmediate; kInstant,
 * include/RE/M/MagicSystem.h:23-29). Both carry the same caster, magic item
 * and effect. The first add of an effect on a target lands; an add from the
 * other source within kHitPairWindow is the same hit's second and is
 * refused, so one effect lands whichever arrives first. A pair closes at its
 * second add, so the weapon's next hit opens a new one, and an add whose
 * other half never comes (the figure's swing missing in this game, or a hit
 * the server never relayed) lands alone. The window outlasts the gap between
 * the two adds of one hit, each a server trip from the attacker's game, and
 * the pairing keeps one effect a hit even where it spans two hits. A first
 * add the engine refuses is dropped from the pairing, so its other half can
 * land.
 */
struct EnchantedHitAdds
{
  struct HitAdd
  {
    std::uint64_t id = 0;
    RE::FormID target = 0;
    RE::FormID caster = 0;
    RE::FormID item = 0;
    RE::FormID mgef = 0;
    bool relayed = false;
    std::chrono::steady_clock::time_point at;
  };
  static constexpr auto kHitPairWindow = std::chrono::milliseconds(1000);
  static inline std::mutex heldMutex;
  static inline std::vector<HitAdd> held;
  static inline std::uint64_t nextId = 0;
  static inline std::atomic<std::uint32_t> secondAdds{ 0 };

  // true when this add is the second of a hit whose first is held; else
  // this add is held as its hit's first, under a_id, until it lands or
  // Forget drops it
  static bool IsSecond(RE::FormID a_target, const RE::Actor& a_caster,
                       const RE::MagicTarget::AddTargetData& a_data,
                       std::uint64_t& a_id)
  {
    const auto mgef = a_data.effect ? a_data.effect->baseEffect : nullptr;
    if (!mgef) {
      return false;
    }
    HitAdd add;
    add.target = a_target;
    add.caster = a_caster.GetFormID();
    add.item = a_data.magicItem->GetFormID();
    add.mgef = mgef->GetFormID();
    add.relayed =
      a_data.castingSource == RE::MagicSystem::CastingSource::kInstant;
    add.at = std::chrono::steady_clock::now();

    std::lock_guard<std::mutex> lock(heldMutex);
    held.erase(std::remove_if(held.begin(), held.end(),
                              [&](const HitAdd& h) {
                                return add.at - h.at > kHitPairWindow;
                              }),
               held.end());
    const auto first =
      std::find_if(held.begin(), held.end(), [&](const HitAdd& h) {
        return h.target == add.target && h.caster == add.caster &&
          h.item == add.item && h.mgef == add.mgef && h.relayed != add.relayed;
      });
    if (first != held.end()) {
      held.erase(first);
      return true;
    }
    add.id = ++nextId;
    a_id = add.id;
    held.push_back(add);
    return false;
  }

  static void Forget(std::uint64_t a_id)
  {
    std::lock_guard<std::mutex> lock(heldMutex);
    held.erase(std::remove_if(held.begin(), held.end(),
                              [&](const HitAdd& h) { return h.id == a_id; }),
               held.end());
  }

  // the add through the pairing: a hit's second refused, else the engine's
  // own AddTarget (a_func), a refused first forgotten
  template <class Func>
  static bool Add(RE::MagicTarget* a_this,
                  RE::MagicTarget::AddTargetData& a_data,
                  const RE::Actor& a_caster, RE::FormID a_target, Func& a_func)
  {
    std::uint64_t id = 0;
    if (IsSecond(a_target, a_caster, a_data, id)) {
      const std::uint32_t n = ++secondAdds;
      if ((n & (n - 1)) == 0) {
        logger::info(
          "[verb:magic-effects] an enchanted hit's second add on "
          "{:x} refused ({} so far; the latest {:x}'s {:x}, {})",
          a_target, n, a_caster.GetFormID(), a_data.magicItem->GetFormID(),
          a_data.castingSource == RE::MagicSystem::CastingSource::kInstant
            ? "the relay's"
            : "the engine's");
      }
      return false;
    }
    const bool added = a_func(a_this, a_data);
    if (!added && id) {
      Forget(id);
    }
    return added;
  }
};

/**
 * While skymp5-client holds the server's values for the player
 * (TESModPlatform.SetPotionEffectsBlocked), the server computes every number
 * another actor deals the player, and the player's own game plays the rest of
 * that actor's cast as the engine does: its effect, its shader and art, its
 * stagger and paralysis, and its script (a vampire's drain rolls its disease
 * at OnEffectStart; Unrelenting Force's VoicePushEffectScript throws the
 * player from the caster's figure).
 *
 * The player's MagicTarget vtable is the fifth of PlayerCharacter's:
 * TESObjectREFR has four (VTABLE_TESObjectREFR) and Actor's MagicTarget base
 * follows them (CommonLibSSE-NG include/RE/A/Actor.h:126), as VTABLE_Actor's
 * ten count. Two of its virtuals are replaced
 * (include/RE/M/MagicTarget.h:78, :85):
 * - AddTarget (01), called once per effect with its caster, magic item and
 *   effect (AddTargetData, :56-67), refuses every effect of an alchemy item
 *   (a potion, a food, a poison: spell type kAlchemy), the player's own
 *   drinks being the server's alone, and lets one add through for each
 *   enchanted weapon's hit on the player (EnchantedHitAdds).
 *   It passes AddTargetData's magnitude on as it came: the engine's AddTarget
 *   (Address Library 38786) answers false for a fire damage enchantment's
 *   effect handed a zero magnitude and adds nothing, shader and script
 *   included;
 * - EffectAdded (08) zeroes the added ActiveEffect's own magnitude
 *   (include/RE/A/ActiveEffect.h:110) where another actor's cast lands an
 *   effect on the player that modifies Health, Magicka or Stamina
 *   (PlayerEffectAdded), so the effect runs whole with no number of its own.
 *   EffectAdded runs inside AddTarget, before the effect's start and its
 *   first update, so none of the engine's number lands from the add on.
 */
struct PlayerAddTarget
{
  static bool IsServerValue(RE::ActorValue a_av)
  {
    return a_av == RE::ActorValue::kHealth ||
      a_av == RE::ActorValue::kMagicka || a_av == RE::ActorValue::kStamina;
  }

  // a value modifier archetype (include/RE/E/EffectArchetypes.h:10-44) by
  // its primary or second actor value (include/RE/E/EffectSetting.h:89, :94)
  static bool ChangesServerValue(const RE::Effect* a_effect)
  {
    const auto mgef = a_effect ? a_effect->baseEffect : nullptr;
    if (!mgef) {
      return false;
    }
    using Archetype = RE::EffectSetting::Archetype;
    switch (mgef->GetArchetype()) {
      case Archetype::kValueModifier:
      case Archetype::kPeakValueModifier:
      case Archetype::kAccumulateMagnitude:
      case Archetype::kValueAndParts:
        return IsServerValue(mgef->data.primaryAV);
      case Archetype::kDualValueModifier:
      case Archetype::kAbsorb:
        return IsServerValue(mgef->data.primaryAV) ||
          IsServerValue(mgef->data.secondaryAV);
      default:
        return false;
    }
  }

  // an actor's cast: a spell, power, shout or scroll, and an enchantment,
  // whether its enchanted weapon's hit, its staff's or its explosion's (an
  // explosion casts its EXPL's enchantment through the owner's instant
  // caster); include/RE/M/MagicSystem.h:60-80 for the types
  static bool IsCast(const RE::MagicItem* a_item)
  {
    using SpellType = RE::MagicSystem::SpellType;
    switch (a_item->GetSpellType()) {
      case SpellType::kSpell:
      case SpellType::kPower:
      case SpellType::kLesserPower:
      case SpellType::kVoicePower:
      case SpellType::kScroll:
      case SpellType::kEnchantment:
      case SpellType::kStaffEnchantment:
        return true;
      default:
        return false;
    }
  }

  static bool thunk(RE::MagicTarget* a_this,
                    RE::MagicTarget::AddTargetData& a_data)
  {
    if (!TESModPlatform::ArePotionEffectsBlocked() || !a_data.magicItem) {
      return func(a_this, a_data);
    }
    using SpellType = RE::MagicSystem::SpellType;
    const auto spellType = a_data.magicItem->GetSpellType();
    if (spellType == SpellType::kAlchemy) {
      return false;
    }
    auto caster = a_data.caster ? a_data.caster->As<RE::Actor>() : nullptr;
    if (spellType != SpellType::kEnchantment || !caster ||
        caster->IsPlayerRef()) {
      return func(a_this, a_data);
    }
    return EnchantedHitAdds::Add(a_this, a_data, *caster, 0x14, func);
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

// The added effect's magnitude (ActiveEffect +0x78) is the number its
// archetype works on the actor value with. Zeroed here, before the engine's
// own EffectAdded runs, the effect keeps its shader, art, hit visuals and
// script, and the server's number stays the only one. The caster is the
// effect's own, its handle resolved (include/RE/A/ActiveEffect.h:93, :100),
// so an effect added later than its AddTarget is judged the same way.
struct PlayerEffectAdded
{
  static void thunk(RE::MagicTarget* a_this, RE::ActiveEffect* a_effect)
  {
    if (a_effect && a_effect->spell &&
        TESModPlatform::ArePotionEffectsBlocked() &&
        PlayerAddTarget::IsCast(a_effect->spell) &&
        PlayerAddTarget::ChangesServerValue(a_effect->effect)) {
      const auto caster = a_effect->GetCasterActor();
      if (caster && !caster->IsPlayerRef()) {
        a_effect->magnitude = 0.f;
        const std::uint32_t n = ++zeroed;
        if ((n & (n - 1)) == 0) {
          const auto mgef = a_effect->GetBaseObject();
          logger::info("[verb:magic-effects] another actor's effect on the "
                       "player zeroed at its add ({} so far; the latest "
                       "{:x}'s {:x}, effect {:x})",
                       n, caster->GetFormID(), a_effect->spell->GetFormID(),
                       mgef ? mgef->GetFormID() : 0);
        }
      }
    }
    func(a_this, a_effect);
  }
  static inline REL::Relocation<decltype(thunk)> func;
  static inline std::atomic<std::uint32_t> zeroed{ 0 };
};

void InstallPlayerAddTargetHook()
{
  REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_PlayerCharacter[4] };
  PlayerAddTarget::func = vtbl.write_vfunc(0x1, PlayerAddTarget::thunk);
  PlayerEffectAdded::func = vtbl.write_vfunc(0x8, PlayerEffectAdded::thunk);
}

/**
 * The player's arrest is its own game's, and its sentence runs on the shared
 * clock. PlayerCharacter's own virtuals, its primary vtable
 * (VTABLE_PlayerCharacter[0], Address Library 208040 on 1.6.1170), slots
 * from CommonLibSSE-NG include/RE/A/Actor.h: SetCrimeGoldValue 0xB5,
 * ModCrimeGoldValue 0xB6, RemoveCrimeGoldValue 0xB7 (:379-381), GoToPrison
 * 0xB9 and ServePrisonTime 0xBA (:383-384), and
 * include/RE/P/PlayerCharacter.h:538's ClearAllCrimeGold 0x12D, and
 * PickUpObject 0xCC (Actor.h:402).
 * - GoToPrison: the arrest reported at its entry, a real jail only, before
 *   the engine strips and moves the player (EventHandler::OnArrest);
 * - ServePrisonTime: never run (its time skip would be one player's alone),
 *   what was asked reported (EventHandler::OnServePrisonTime);
 * - the crime gold setters: each change reported after the engine's
 *   (EventHandler::OnCrimeGoldChanged). Assumed, not yet traced: the
 *   engine's witnessed crimes reach these virtuals rather than writing the
 *   player's crimeGoldMap themselves;
 * - PayFine 0xBB (:385): the fine's crime gold change reported once after
 *   it with the gold it took from the player, measured around the call as
 *   the player's count of the gold form (GoldHeld), since the engine removes
 *   that gold with no destination container (EventHandler::OnFineBegin,
 *   OnFinePaid);
 * - PickUpObject 0xCC: the engine's own pickup of a world reference into
 *   the player's inventory (an activation's default processing, the Book
 *   Menu's Take), its owner test, steal alarm and stolen mark inside it,
 *   reported once after it with what the player's inventory gained
 *   (EventHandler::OnPickUpObject).
 */
struct PlayerGoToPrison
{
  static void thunk(RE::PlayerCharacter* a_this, RE::TESFaction* a_faction,
                    bool a_removeInventory, bool a_realJail)
  {
    if (a_realJail) {
      EventHandler::OnArrest(a_this, a_faction);
    }
    func(a_this, a_faction, a_removeInventory, a_realJail);
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

struct PlayerServePrisonTime
{
  static void thunk(RE::PlayerCharacter* a_this)
  {
    EventHandler::OnServePrisonTime(a_this);
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

struct PlayerSetCrimeGoldValue
{
  static void thunk(RE::PlayerCharacter* a_this, RE::TESFaction* a_faction,
                    bool a_violent, std::uint32_t a_amount)
  {
    func(a_this, a_faction, a_violent, a_amount);
    EventHandler::OnCrimeGoldChanged(a_faction);
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

struct PlayerModCrimeGoldValue
{
  static void thunk(RE::PlayerCharacter* a_this, RE::TESFaction* a_faction,
                    bool a_violent, std::int32_t a_amount)
  {
    func(a_this, a_faction, a_violent, a_amount);
    EventHandler::OnCrimeGoldChanged(a_faction);
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

struct PlayerRemoveCrimeGoldValue
{
  static void thunk(RE::PlayerCharacter* a_this, RE::TESFaction* a_faction,
                    bool a_violent, std::int32_t a_amount)
  {
    func(a_this, a_faction, a_violent, a_amount);
    EventHandler::OnCrimeGoldChanged(a_faction);
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

namespace {
// The player's count of the gold form (TESForm::IsGold, formID 0xF,
// include/RE/T/TESForm.h:327), from its inventory counts
// (TESObjectREFR::GetInventoryCounts, include/RE/T/TESObjectREFR.h:404).
// Not Actor::GetGoldAmount: it finds the gold form through
// BGSDefaultObjectManager::GetObject(DefaultObjectID), which indexes through
// the first default object's pointer instead of the objects array
// (src/RE/B/BGSDefaultObjectManager.cpp:34; the array is inline at +0x20,
// include/RE/B/BGSDefaultObjectManager.h:1073) and reads an invalid address
std::int32_t GoldHeld(RE::PlayerCharacter* a_player)
{
  std::int32_t gold = 0;
  for (const auto& entry : a_player->GetInventoryCounts(
         [](RE::TESBoundObject& a_object) { return a_object.IsGold(); })) {
    gold += entry.second;
  }
  return gold;
}
}

struct PlayerPayFine
{
  static void thunk(RE::PlayerCharacter* a_this, RE::TESFaction* a_faction,
                    bool a_goToJail, bool a_removeStolenItems)
  {
    const std::int32_t goldBefore = GoldHeld(a_this);
    EventHandler::OnFineBegin(a_faction);
    func(a_this, a_faction, a_goToJail, a_removeStolenItems);
    const std::int32_t goldAfter = GoldHeld(a_this);
    EventHandler::OnFinePaid(
      a_faction,
      goldBefore > goldAfter
        ? static_cast<std::uint32_t>(goldBefore - goldAfter)
        : 0);
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

// The reference's id and the owner the engine marks a taken stack with are
// read before the call, the way PickUpObject reads them (IsAnOwner with the
// faction and no owner required, then GetOwner: include/RE/T/TESObjectREFR.h
// :440, :412), since the reference may be gone after it. The base and count
// are what the player's inventory gained across the call: the reference's
// own base (GetBaseObject, the object PickUpObject moves) when it rose, else
// the one base that rose. A call that gained nothing raises nothing
struct PlayerPickUpObject
{
  static void thunk(RE::PlayerCharacter* a_this, RE::TESObjectREFR* a_object,
                    std::int32_t a_count, bool a_arg3, bool a_playSound)
  {
    if (!a_object) {
      return func(a_this, a_object, a_count, a_arg3, a_playSound);
    }
    const std::uint32_t refId = a_object->GetFormID();
    const RE::TESBoundObject* refBase = a_object->GetBaseObject();
    const RE::TESForm* owner = a_object->IsAnOwner(a_this, true, false)
      ? nullptr
      : a_object->GetOwner();
    const std::uint32_t ownerId = owner ? owner->GetFormID() : 0;
    const auto before = a_this->GetInventoryCounts();

    func(a_this, a_object, a_count, a_arg3, a_playSound);

    const auto after = a_this->GetInventoryCounts();
    const RE::TESBoundObject* gainedBase = nullptr;
    std::int32_t gained = 0;
    std::size_t basesGained = 0;
    for (const auto& [object, count] : after) {
      const auto was = before.find(object);
      const std::int32_t rise =
        count - (was != before.end() ? was->second : 0);
      if (rise <= 0) {
        continue;
      }
      ++basesGained;
      if (object == refBase || gainedBase == nullptr) {
        gainedBase = object;
        gained = rise;
      }
      if (object == refBase) {
        basesGained = 1;
        break;
      }
    }
    if (!gainedBase) {
      return;
    }
    if (basesGained > 1) {
      logger::info("[verb:pickup] PickUpObject of {:x}: {} bases rose and "
                   "none is its own base; nothing reported",
                   refId, basesGained);
      return;
    }
    EventHandler::OnPickUpObject(refId, gainedBase->GetFormID(),
                                 static_cast<std::uint32_t>(gained), ownerId);
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

struct PlayerClearAllCrimeGold
{
  static void thunk(RE::PlayerCharacter* a_this, RE::TESFaction* a_faction)
  {
    func(a_this, a_faction);
    EventHandler::OnCrimeGoldChanged(a_faction);
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

void InstallPlayerPrisonHooks()
{
  REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_PlayerCharacter[0] };
  PlayerSetCrimeGoldValue::func =
    vtbl.write_vfunc(0xB5, PlayerSetCrimeGoldValue::thunk);
  PlayerModCrimeGoldValue::func =
    vtbl.write_vfunc(0xB6, PlayerModCrimeGoldValue::thunk);
  PlayerRemoveCrimeGoldValue::func =
    vtbl.write_vfunc(0xB7, PlayerRemoveCrimeGoldValue::thunk);
  PlayerGoToPrison::func = vtbl.write_vfunc(0xB9, PlayerGoToPrison::thunk);
  PlayerServePrisonTime::func =
    vtbl.write_vfunc(0xBA, PlayerServePrisonTime::thunk);
  PlayerClearAllCrimeGold::func =
    vtbl.write_vfunc(0x12D, PlayerClearAllCrimeGold::thunk);
  PlayerPayFine::func = vtbl.write_vfunc(0xBB, PlayerPayFine::thunk);
  PlayerPickUpObject::func = vtbl.write_vfunc(0xCC, PlayerPickUpObject::thunk);
}

/**
 * The raise's owner (ADR-060: a thrall is its commander's game's
 * for the effect's life; ADR-063: one engine owns each piece of the world,
 * and a non-owner renders and never simulates):
 * a magic item that
 * carries an effect of archetype kReanimate (CommonLibSSE-NG
 * include/RE/E/EffectArchetypes.h:32) lands on a Character here only when
 * this game runs the raise. A cast relayed from another seat is a real cast
 * from its caster's figure (MagicApi.cpp castSpellImmediate), so a watcher's
 * engine would raise its own copy of the body beside the commander's, a
 * second simulator of one body (as the code assumes: the live word's
 * Resurrect(true, true), FateApi.cpp, resets the copy's inventory, a relayed
 * underskin with it, and the copy's own effect kills it a second time at its
 * end).
 *
 * The raise is the caster's game's, as the server names the commander
 * (ActionListener::ClaimReanimated: the caster's user for a player, else the
 * caster's host): this game's own player, or an actor this game simulates
 * (Hosted::SimulatedHere); a raise with no actor behind it, the body's
 * simulator's. The caster is read and not the body: the commander's engine
 * raises its copy at its own hit, before the server's grant makes the body
 * this game's (ADR-060's H2: a body this game neither hosts nor holds as a
 * puppet then), and the watcher still hosts its copy when the relayed
 * missile lands, the caster's report of its hit waiting two updates
 * (hitService.ts) before the grant's UpdateHoster can leave the server
 * (an order not yet traced).
 *
 * Every effect of such an item is refused, one AddTarget per effect
 * (MagicTarget.h:58-60) as PlayerAddTarget refuses a potion's: the item is
 * its commander's whole, so the relayed cast lands nothing on the watcher's
 * copy, Reanimate Corpse's ash carrier 0xf52ab (ReanimateAshPile) and Dark
 * Souls rider 0xcab63, Dead Thrall's 0x8bb2a and a mod's added effects
 * alike. An item raises when its effect list (include/RE/M/MagicItem.h:127)
 * holds an effect whose base (include/RE/E/Effect.h:39) has the archetype
 * (include/RE/E/EffectSetting.h:141); with no item, the effect in hand
 * alone. Filtered in native, nothing crosses into JS: the item's few
 * effects compared per AddTarget on a Character, no engine call, and the
 * two sets read for a raising item alone. Each refused effect logs one line
 * under its own effect id.
 *
 * The slot is AddTarget, vfunc 01 (include/RE/M/MagicTarget.h:78), of
 * Character's MagicTarget vtable, RE::VTABLE_Character[4]
 * (include/RE/Offsets_VTABLE.h:2215, AE id 207894 on 1.6.1170):
 * TESObjectREFR's four vtables
 * (include/RE/T/TESObjectREFR.h:108-112), then Actor's MagicTarget base
 * (include/RE/A/Actor.h:126), the player's [4] above counted the same way.
 * The table's complete object locator on the 1.6.1170 image (read
 * statically) names Character with the MagicTarget base at offset 0xA0, and
 * its slot 01 holds the function the player's and Actor's tables hold
 * (Address Library 38786), so this write leaves PlayerAddTarget's table
 * alone. The body is GetTargetStatsObject, vfunc 02 (MagicTarget.h:79),
 * Actor's override answering the actor (include/RE/A/Actor.h:354; the
 * slot's body on the image is `lea rax, [rcx-0A0h]; ret`).
 */
struct CharacterAddTarget
{
  // a player's conjured atronach as an owned actor, ADR-063: a
  // summon is its caster's game's as a raise is. An item
  // carrying an effect of archetype kSummonCreature (CommonLibSSE-NG
  // include/RE/E/EffectArchetypes.h:28) is refused here exactly as a raise
  // is, so a cast relayed to a watcher's figure (MagicApi.cpp
  // castSpellImmediate) summons nothing on the watcher's engine: the
  // caster's engine summons, the server records its summon and every other
  // game shows the server's copy. The summon's own effect lands on its
  // caster (a Self or a target-location summon alike, as assumed), so the
  // caster read below is the summoner, a figure's on a watcher. Returns the
  // archetype that makes the item its caster's game's, kNone for any other
  static RE::EffectSetting::Archetype OwnedArchetype(
    const RE::Effect* a_effect)
  {
    if (a_effect && a_effect->baseEffect) {
      const auto archetype = a_effect->baseEffect->GetArchetype();
      if (archetype == RE::EffectSetting::Archetype::kReanimate ||
          archetype == RE::EffectSetting::Archetype::kSummonCreature) {
        return archetype;
      }
    }
    return RE::EffectSetting::Archetype::kNone;
  }

  static RE::EffectSetting::Archetype Owned(RE::MagicItem* a_item,
                                            const RE::Effect* a_effect)
  {
    if (!a_item) {
      return OwnedArchetype(a_effect);
    }
    for (auto* effect : a_item->effects) {
      const auto archetype = OwnedArchetype(effect);
      if (archetype != RE::EffectSetting::Archetype::kNone) {
        return archetype;
      }
    }
    return RE::EffectSetting::Archetype::kNone;
  }

  // Another actor's enchantment landing on an actor this game simulates
  // goes through the pairing (EnchantedHitAdds): the server tells an
  // enchanted hit on an NPC to its host's game alone, so the host's copy is
  // where the engine's add and the relay's meet
  static bool Unowned(RE::MagicTarget* a_this,
                      RE::MagicTarget::AddTargetData& a_data)
  {
    if (!TESModPlatform::ArePotionEffectsBlocked() || !a_data.magicItem ||
        a_data.magicItem->GetSpellType() !=
          RE::MagicSystem::SpellType::kEnchantment) {
      return func(a_this, a_data);
    }
    const auto caster =
      a_data.caster ? a_data.caster->As<RE::Actor>() : nullptr;
    const auto body = a_this ? a_this->GetTargetStatsObject() : nullptr;
    if (!caster || caster->IsPlayerRef() || !body || caster == body ||
        !Hosted::SimulatedHere(body->formID)) {
      return func(a_this, a_data);
    }
    return EnchantedHitAdds::Add(a_this, a_data, *caster, body->formID, func);
  }

  static bool thunk(RE::MagicTarget* a_this,
                    RE::MagicTarget::AddTargetData& a_data)
  {
    const auto owned = Owned(a_data.magicItem, a_data.effect);
    if (owned == RE::EffectSetting::Archetype::kNone) {
      return Unowned(a_this, a_data);
    }
    const auto caster =
      a_data.caster ? a_data.caster->As<RE::Actor>() : nullptr;
    const auto body = a_this ? a_this->GetTargetStatsObject() : nullptr;
    const RE::TESObjectREFR* raiser = caster ? caster : body;
    if (!raiser || raiser->IsPlayerRef() ||
        Hosted::SimulatedHere(raiser->formID)) {
      return func(a_this, a_data);
    }
    const auto mgef = a_data.effect ? a_data.effect->baseEffect : nullptr;
    if (owned == RE::EffectSetting::Archetype::kSummonCreature) {
      logger::info("[verb:summon] summon {:x} (effect {:x}) on {:x} refused "
                   "here: the summon is {:x}'s game's, its caster's engine "
                   "summons",
                   a_data.magicItem ? a_data.magicItem->formID : 0,
                   mgef ? mgef->formID : 0, body ? body->formID : 0,
                   raiser->formID);
      return false;
    }
    logger::info("[verb:npc-fate] reanimate {:x} (effect {:x}) on {:x} "
                 "refused here: the raise is {:x}'s game's, its commander's "
                 "engine raises the body (ADR-060)",
                 a_data.magicItem ? a_data.magicItem->formID : 0,
                 mgef ? mgef->formID : 0, body ? body->formID : 0,
                 raiser->formID);
    return false;
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

void InstallCharacterAddTargetHook()
{
  REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_Character[4] };
  CharacterAddTarget::func = vtbl.write_vfunc(0x1, CharacterAddTarget::thunk);
}

/**
 * A player's conjured atronach as an owned actor: the summon
 * tracker's two seams, SummonCreatureEffect's own Update and Finish
 * (CommonLibSSE-NG include/RE/S/SummonCreatureEffect.h:17, :28; ActiveEffect's
 * slots 0x04 and 0x15, include/RE/A/ActiveEffect.h:66, :85) on its vtable,
 * RE::VTABLE_SummonCreatureEffect[0] (include/RE/Offsets_VTABLE.h:1942, AE
 * 206083 on 1.6.1170). The class overrides
 * both, so the write touches summon effects alone. Update runs the engine's
 * first (it places the summon, a static read),
 * then the tracker, which raises
 * summonStart once the actor is there; Finish runs the tracker first, while
 * the summon still stands, then the engine's (which kills, fades and deletes
 * it). Nothing here changes what the engine does.
 */
struct SummonCreatureEffectHooks
{
  static void Update(RE::SummonCreatureEffect* a_this, float a_delta)
  {
    update(a_this, a_delta);
    EventHandler::OnSummonUpdate(a_this);
  }

  static void Finish(RE::SummonCreatureEffect* a_this)
  {
    EventHandler::OnSummonFinish(a_this);
    finish(a_this);
  }

  static inline REL::Relocation<decltype(Update)> update;
  static inline REL::Relocation<decltype(Finish)> finish;
};

void InstallSummonCreatureEffectHooks()
{
  REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_SummonCreatureEffect[0] };
  SummonCreatureEffectHooks::update =
    vtbl.write_vfunc(0x4, SummonCreatureEffectHooks::Update);
  SummonCreatureEffectHooks::finish =
    vtbl.write_vfunc(0x15, SummonCreatureEffectHooks::Finish);
}

/**
 * The leveled gap:
 * SkyrimScript::AddItemFunctor's operator(), the latent AddItem's body that
 * lands a leveled list's roll in the container (it runs
 * on a worker thread, 3.0 to 3.4 ms after the native's
 * kInProgress, its stackID the call's six of six, one container event per
 * landing inside it). Its vtable is CommonLibSSE-NG's
 * include/RE/Offsets_VTABLE.h:4616, VTABLE_SkyrimScript____AddItemFunctor
 * (AE id 218372 on 1.6.1170), its slot 01
 * the header's own (include/RE/D/DelayFunctor.h:35, operator(), `// 01`),
 * written with REL::Relocation::write_vfunc (include/REL/Relocation.h:
 * 392-399: the slot's old value returned, the new one written through
 * safe_write), the fork's idiom above. The thunk opens ScriptNatives'
 * FunctorWindow for the functor's stack (DelayFunctor.h:43, stackID) around
 * the original, so the container events the roll raises inside it name that
 * stack's parked call (ScriptNatives.h). operator() returns
 * BSScript::Variable by value: a member function returning a class by value
 * takes `this` in RCX and the caller's return buffer in RDX and returns the
 * buffer in RAX (the Microsoft x64 convention's return values; Raymond Chen,
 * The Old New Thing: "The this pointer goes ahead of the output
 * structure pointer"; LLVM review D3618), as the trace measured on this
 * build (rax equal to rdx at entry, six of six), so the thunk names both,
 * `this` first: a static thunk declared to return Variable by value would
 * take its hidden pointer first and be wrong. Observe only: the original
 * runs whole, nothing is suppressed. The switch is the seam's
 * (scriptLeveledLandings, ScriptNatives.cpp): off, nothing is parked and the
 * window notes nothing. The slot's target is checked by a live read at
 * load against the
 * type's RTTI.
 */
constexpr std::size_t kAddItemFunctorCallSlot = 0x1;

struct AddItemFunctorCall
{
  static RE::BSScript::Variable* thunk(RE::SkyrimScript::DelayFunctor* a_this,
                                       RE::BSScript::Variable* a_result)
  {
    const ScriptNatives::FunctorWindow window(a_this ? a_this->stackID : 0);
    return func(a_this, a_result);
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

// the slot's address and what it held before the write (Hooks.h: the seam's
// install line and its read-back), 0 before the install
namespace {
std::uintptr_t g_addItemFunctorSlot = 0;
std::uintptr_t g_addItemFunctorSlotWas = 0;
}

void InstallAddItemFunctorHook()
{
  REL::Relocation<std::uintptr_t> vtbl{
    RE::VTABLE_SkyrimScript____AddItemFunctor[0]
  };
  g_addItemFunctorSlot =
    vtbl.address() + sizeof(void*) * kAddItemFunctorCallSlot;
  AddItemFunctorCall::func =
    vtbl.write_vfunc(kAddItemFunctorCallSlot, AddItemFunctorCall::thunk);
  g_addItemFunctorSlotWas = AddItemFunctorCall::func.address();
}

/**
 * ADR-037: the server's numbers alone reach a player (ADR-028),
 * and an explosion a figure owns deals its EXPL record's damage to the
 * player through the engine's own damage chain with the figure as attacker,
 * never through AddTarget (43849, then
 * 37335, then the write to Health). Where the engine hands the player's
 * actor its health damage, Actor::HandleHealthDamage (CommonLibSSE-NG
 * include/RE/A/Actor.h:458, vfunc 0x104: the attacker and the damage),
 * damage from a figure (a dynamic form, the other players' actors in this
 * game) is dropped. Melee and arrows from figures are already dropped by the
 * DamageActor replacement (FridaHooks.cpp), so this changes nothing for
 * them. Until a lab run reads it, this virtual is taken to apply the
 * number rather than reporting it after (Skyrim Together gates 37335, one
 * call earlier; the fallback). The player's own and an
 * NPC's damage pass as before.
 */
struct PlayerHealthDamage
{
  static void thunk(RE::Actor* a_this, RE::Actor* a_attacker, float a_damage)
  {
    if (a_attacker && a_attacker != a_this &&
        a_attacker->formID >= 0xFF000000) {
      return;
    }
    func(a_this, a_attacker, a_damage);
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

void InstallPlayerHealthDamageHook()
{
  REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_PlayerCharacter[0] };
  PlayerHealthDamage::func =
    vtbl.write_vfunc(0x104, PlayerHealthDamage::thunk);
}

/**
 * A necromancer
 * hosted by one seat reanimated a dead bandit; the body stood on that
 * screen alone, attacked nobody, and the server never learned it was alive,
 * so the other seat's puppet stayed a body. On its host a dead actor keeps
 * its AI off (PuppetApi.cpp Promote, npc-fate H-54e: a package would walk a
 * body), so the engine revived a body with no AI, and it stood with no NPC
 * in it. For an actor this seat hosts (Hosted.h, the server's word per
 * actor) the AI is enabled before the engine's own Actor::Resurrect
 * (CommonLibSSE-NG include/RE/A/Actor.h:369, vfunc 0AB) runs, and left on
 * after it.
 *
 * The slot serves the console's ResurrectActor and Papyrus's Actor.Resurrect
 * (the console executor
 * 22037 and the VM functor 54639 both call slot 0xAB; the slot holds 37321,
 * Actor::Resurrect's body, which CommonLib's own src/RE/A/Actor.cpp:1355
 * relocates there on SE and AE). It does not serve the Reanimate effect:
 * ReanimateEffect::Start (34750) never calls the slot or 37321; it reaches
 * the body through its own function, 38820, which the Frida hook in
 * FridaHooks.cpp (OnReanimateEnter) covers. A reanimation logged
 * nothing here for that reason, not because the slot was wrong.
 *
 * The life state is read before and after through CommonLib's accessor
 * (Actor::AsActorState, Actor.h:736; ActorState::GetLifeState,
 * include/RE/A/ActorState.h:158; the enum at ActorState.h:7-18: kAlive 0,
 * kDying 1, kDead 2, kUnconcious 3, kReanimate 4, kRecycle 5). 37321 zeroes
 * actorState1 inside the call (38989 in the read), so the after read needs
 * no deferral. The AI is not turned off again whatever the after read says:
 * the dead state clears inside the call, and a body left with its AI off is
 * the body found standing. The code assumes (a static read) the AI bit
 * (Actor::BOOL_BITS::kProcessMe, Actor.h:160, what EnableAI writes,
 * Actor.h:521) is what kept the lab's earlier Resurrect from taking on an
 * AI-off actor, the reason FateApi::ResurrectActor wraps its call in
 * EnableAI(true); the read lists no AI check inside 37321, so the two life
 * states logged here are the evidence. The host's sampler (skymp5-client
 * hostedStateService) then reads the flip through IsDead (Actor.h:345,
 * actorState1 alone) and the server records the resurrection
 * (ActionListener::OnHostedActorState, a Respawn without a teleport), whose
 * live word stands the puppets up. A puppet is not touched here: a
 * watcher's copy follows the server's word as today (FateApi.cpp
 * resurrectActor). The slot is written on Character's primary vtable
 * (RE::VTABLE_Character[0], include/RE/Offsets_VTABLE.h:2215), the class
 * every NPC and creature is; Character overrides no Resurrect
 * (include/RE/C/Character.h:30-57), and the player has its own vtable
 * (VTABLE_PlayerCharacter, include/RE/P/PlayerCharacter.h:245) that this
 * write never touches. PlayerHealthDamage's shape above (write_vfunc,
 * include/REL/Relocation.h:392-406).
 */
struct HostedResurrect
{
  static void thunk(RE::Actor* a_this, bool a_resetInventory, bool a_attach3D)
  {
    // Actor::IsAIEnabled (Actor.h:579), TESForm::formID (include/RE/T/
    // TESForm.h:354); a hosted actor with its AI on has nothing to enable
    const bool taken = a_this && !a_this->IsAIEnabled() &&
      Hosted::SimulatedHere(a_this->formID);
    if (!taken) {
      func(a_this, a_resetInventory, a_attach3D);
      return;
    }
    // Actor::AsActorState (Actor.h:736), ActorState::GetLifeState
    // (ActorState.h:158), Actor::EnableAI (Actor.h:521)
    const auto before =
      static_cast<uint32_t>(a_this->AsActorState()->GetLifeState());
    a_this->EnableAI(true);
    func(a_this, a_resetInventory, a_attach3D);
    const auto after =
      static_cast<uint32_t>(a_this->AsActorState()->GetLifeState());
    logger::info("[verb:npc-fate] resurrect {:x}: hosted body, AI enabled "
                 "for the engine's own resurrection (life state before {}, "
                 "after {})",
                 a_this->formID, before, after);
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

void InstallHostedResurrectHook()
{
  REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_Character[0] };
  HostedResurrect::func = vtbl.write_vfunc(0xAB, HostedResurrect::thunk);
}

/**
 * The hearing hooks (FigureNoise.h): another player's figure counts as this
 * game's player where CalculateDetection (Address Library 37774) tests a
 * detection target against its player, so an NPC this game runs hears that
 * player's noise and watches its arrows as it does its own player's. Three
 * sites, read statically: the gate before the target's noise is
 * read out of combat, whose jump past Actor::GetHostileToActor (37537) for a
 * target that is not the player becomes no-ops so the call's thunk decides;
 * and the noise's distance and the projectile watch, whose
 * `mov rcx, [player]` becomes a call to a stub that passes the target (r14)
 * to FigureNoiseCompared, then `xchg rax, rcx`; and the in-combat sight
 * test, whose `cmp r14, [player]` and `jz` become a call to a stub that
 * passes the target to FigureSightCounts, then `test al, al` and `jnz` to
 * the jump's own target, so a detector fighting someone else sees a figure
 * at its whole sight distance as it sees the player. Volatile registers are
 * dead at all four (each is followed by a call, or by code that writes them
 * before reading). AE only, 1.6.1170's code: a site whose bytes differ
 * leaves the function unwritten. Written at plugin load, before any
 * detection runs; the thunks run on the detection job's threads, so they
 * read the target and the player's global and take no lock
 */
namespace {
// the global the engine reads its player from (Address Library 401069),
// as the sites' own instructions name it
std::uintptr_t g_figureNoisePlayer = 0;
std::atomic<std::uint64_t> g_figureNoiseGateReads{ 0 };
std::atomic<std::uint64_t> g_figureSightReads{ 0 };

FigureNoise::Target FigureNoiseTarget(RE::Actor* a_target)
{
  FigureNoise::Target t;
  if (!a_target) {
    return t;
  }
  t.isEnginePlayer = reinterpret_cast<std::uintptr_t>(a_target) ==
    *reinterpret_cast<const std::uintptr_t*>(g_figureNoisePlayer);
  t.isPlayerFigure = !t.isEnginePlayer && IsPlayerFigure(*a_target);
  return t;
}

// the gate's call: GetHostileToActor runs for a target that counts as the
// player, as it ran for the player alone; any other target is answered not
// hostile, so its noise stays unread out of combat as the engine has it
struct FigureNoiseGate
{
  static bool thunk(RE::Actor* a_detector, RE::Actor* a_target)
  {
    const FigureNoise::Target t = FigureNoiseTarget(a_target);
    if (!FigureNoise::CountsAsPlayer(t)) {
      return false;
    }
    const bool hostile = func(a_detector, a_target);
    if (t.isPlayerFigure) {
      const uint64_t n = ++g_figureNoiseGateReads;
      if (n <= 5 || n % 1000 == 0) {
        logger::info("[verb:figure-noise] {:x} hears figure {:x}'s noise "
                     "out of combat as the player's: hostile {} (read {})",
                     a_detector ? a_detector->formID : 0, a_target->formID,
                     hostile, n);
      }
    }
    return hostile;
  }
  static inline REL::Relocation<decltype(&thunk)> func;
};

// the noise's distance and the projectile watch: what the engine's
// `cmp r14, rcx` compares the target with (FigureNoise::ComparedWith)
RE::Actor* FigureNoiseCompared(RE::Actor* a_target)
{
  const auto player =
    *reinterpret_cast<const std::uintptr_t*>(g_figureNoisePlayer);
  return reinterpret_cast<RE::Actor*>(FigureNoise::ComparedWith(
    FigureNoiseTarget(a_target), reinterpret_cast<std::uintptr_t>(a_target),
    player));
}

// the in-combat sight test: whether the target counts as the player, so
// the detector's sight distance skips the share for a combatant's
// non-target; a figure's answer logs the detector and whether it is in
// combat, the first five and every thousandth
bool FigureSightCounts(RE::Actor* a_target, RE::Actor* a_detector)
{
  const FigureNoise::Target t = FigureNoiseTarget(a_target);
  if (t.isPlayerFigure) {
    const uint64_t n = ++g_figureSightReads;
    if (n <= 5 || n % 1000 == 0) {
      logger::info("[verb:figure-noise] {:x} sees figure {:x} at the "
                   "player's whole sight distance: in combat {} (read {})",
                   a_detector ? a_detector->formID : 0, a_target->formID,
                   a_detector && a_detector->IsInCombat(), n);
    }
  }
  return FigureNoise::CountsAsPlayer(t);
}
}

void InstallFigureNoiseHooks()
{
  if (!REL::Module::IsAE()) {
    logger::info("[verb:figure-noise] the hearing hooks install on AE only");
    return;
  }
  const std::uintptr_t entry = Offsets::Hooks::CalculateDetection.address();
  const auto found =
    FigureNoise::Find(reinterpret_cast<const std::uint8_t*>(entry), entry);
  if (!found ||
      found->hostileCall != Offsets::Hooks::GetHostileToActor.address()) {
    logger::warn("[verb:figure-noise] CalculateDetection's code is not "
                 "1.6.1170's: the hearing hooks are not written, and a "
                 "figure's noise stays unread out of combat");
    return;
  }
  g_figureNoisePlayer = found->playerSlot;

  REL::safe_fill(entry + FigureNoise::kGateJump, 0x90,
                 FigureNoise::kGateJumpSize);
  Hooks::write_thunk_call<FigureNoiseGate>(entry + FigureNoise::kGateCall);

  auto& trampoline = SKSE::GetTrampoline();
  const auto stubBytes =
    FigureNoise::Stub(reinterpret_cast<std::uint64_t>(&FigureNoiseCompared));
  void* stub = trampoline.allocate(stubBytes.size());
  std::memcpy(stub, stubBytes.data(), stubBytes.size());
  for (const std::size_t site :
       { FigureNoise::kNoiseDistance, FigureNoise::kProjectileWatch }) {
    REL::safe_write(entry + site + 5, FigureNoise::kXchgRaxRcx.data(),
                    FigureNoise::kXchgRaxRcx.size());
    trampoline.write_call<5>(entry + site,
                             reinterpret_cast<std::uintptr_t>(stub));
  }

  const auto sightBytes = FigureNoise::SightStub(
    reinterpret_cast<std::uint64_t>(&FigureSightCounts));
  void* sightStub = trampoline.allocate(sightBytes.size());
  std::memcpy(sightStub, sightBytes.data(), sightBytes.size());
  REL::safe_write(entry + FigureNoise::kCombatSight + 5,
                  FigureNoise::kCombatSightTail.data(),
                  FigureNoise::kCombatSightTail.size());
  trampoline.write_call<5>(entry + FigureNoise::kCombatSight,
                           reinterpret_cast<std::uintptr_t>(sightStub));
  logger::info("[verb:figure-noise] hearing hooks installed: a figure counts "
               "as the player at CalculateDetection's gate (+{:x}), noise "
               "distance (+{:x}), projectile watch (+{:x}) and in-combat "
               "sight test (+{:x}, its whole distance at +{:x})",
               FigureNoise::kGateCall, FigureNoise::kNoiseDistance,
               FigureNoise::kProjectileWatch, FigureNoise::kCombatSight,
               found->combatSightWhole - entry);
}

/**
 * The detection queue's reach (DetectionReach.h). The queue's processor
 * (42742) runs CalculateDetection for a pair only when the detector is within
 * 8192 units of the reference its player load names, the engine's player;
 * its position call for that player (+0x4f0) becomes a call to a stub that
 * passes the pair's target (rbx) to DetectionReachPosition, which reads the
 * position of the reference DetectionReach::MeasuredFrom names: a figure for
 * a figure, as the engine's player for the engine's player. rcx and rdx stay
 * as the site set them, r8 is free there (the getter takes two arguments),
 * and xmm7, the reach the compare after it reads, is callee-saved. AE only,
 * 1.6.1170's code: a window whose bytes differ leaves the processor
 * unwritten. Written at plugin load, before any detection runs; the function
 * runs on the detection job's threads, so it reads the target and the player
 * and takes no lock
 */
namespace {
using DetectionReachGetter = void* (*)(RE::TESObjectREFR*, void*);
DetectionReachGetter g_detectionReachGetter = nullptr;
std::atomic<std::uint64_t> g_detectionReachFigureReads{ 0 };

void* DetectionReachPosition(RE::TESObjectREFR* a_player, void* a_out,
                             RE::TESObjectREFR* a_target)
{
  FigureNoise::Target t;
  t.isEnginePlayer = a_target == a_player;
  t.isPlayerFigure =
    !t.isEnginePlayer && a_target && IsPlayerFigure(*a_target);
  auto* from = reinterpret_cast<RE::TESObjectREFR*>(
    DetectionReach::MeasuredFrom(t, reinterpret_cast<std::uintptr_t>(a_target),
                                 reinterpret_cast<std::uintptr_t>(a_player)));
  if (t.isPlayerFigure) {
    const std::uint64_t n = ++g_detectionReachFigureReads;
    if (n <= 5 || n % 1000 == 0) {
      logger::info("[verb:figure-noise] detection of figure {:x} is within "
                   "reach as measured from it, not from this game's player "
                   "(read {})",
                   a_target->formID, n);
    }
  }
  return g_detectionReachGetter(from, a_out);
}
}

void InstallDetectionReachHook()
{
  if (!REL::Module::IsAE()) {
    logger::info("[verb:figure-noise] the reach hook installs on AE only");
    return;
  }
  const std::uintptr_t entry = Offsets::Hooks::DetectionQueueProcess.address();
  const auto found =
    DetectionReach::Find(reinterpret_cast<const std::uint8_t*>(entry), entry);
  const REL::Relocation<std::uintptr_t> playerSlot{
    RE::Offset::PlayerCharacter::Singleton
  };
  if (!found || found->playerSlot != playerSlot.address()) {
    logger::warn("[verb:figure-noise] the detection queue's code is not "
                 "1.6.1170's: the reach hook is not written, and an actor "
                 "beyond 8192 units of this game's player detects no figure");
    return;
  }
  g_detectionReachGetter =
    reinterpret_cast<DetectionReachGetter>(found->position);

  auto& trampoline = SKSE::GetTrampoline();
  const auto stubBytes = DetectionReach::Stub(
    reinterpret_cast<std::uint64_t>(&DetectionReachPosition));
  void* stub = trampoline.allocate(stubBytes.size());
  std::memcpy(stub, stubBytes.data(), stubBytes.size());
  trampoline.write_call<5>(entry + DetectionReach::kPositionCall,
                           reinterpret_cast<std::uintptr_t>(stub));
  logger::info("[verb:figure-noise] reach hook installed: a detector's reach "
               "to a figure is measured from the figure at the detection "
               "queue's player position call (+{:x})",
               DetectionReach::kPositionCall);
}

/**
 * A weapon hit's number (ADR-093; HitNumber.h): the
 * damage the engine hands its writer, which the client's hit report carries.
 * ProcessHitVictim (38586) calls DamageActor with the victim, its HitData's
 * totalDamage and the attacker, for melee and every projectile alike; that
 * call (+0x4a7) becomes a call to HitNumber::Stub, which hands
 * HitNumberWrite the HitData (r13) in the fourth argument's place. It notes
 * the number for the pair with the share of the hit the engine saw blocked
 * (HitNumber::SeenBlocked) and calls the writer it replaced with the site's
 * own arguments (the DamageActor replacement's cut runs after it as before).
 * The call's arguments are the writer's own (Windows x64: the damage in
 * XMM1). AE only, 1.6.1170's code: a site whose bytes differ, or a call that
 * reaches another function than DamageActor, leaves the function unwritten.
 * The notes are written on the game's hit path and taken on the JavaScript
 * side, so they sit behind a lock
 */
namespace {
std::mutex g_hitNumberLock;
HitNumber::Notes g_hitNumbers;
std::atomic<bool> g_hitNumberIn{ false };
constexpr std::uint64_t kHitNumberAgeMs = 2000;

std::uint64_t HitNumberNowMs()
{
  return static_cast<std::uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

// DamageActor as ProcessHitVictim calls it: the victim, the damage, the
// attacker and a fourth argument the site sets to 0
using HitNumberWriter = bool (*)(RE::Actor*, float, RE::Actor*,
                                 std::uintptr_t);
HitNumberWriter g_hitNumberWriter = nullptr;

bool HitNumberWrite(RE::Actor* a_victim, float a_damage, RE::Actor* a_attacker,
                    const RE::HitData* a_hit)
{
  if (a_victim && a_attacker && a_attacker != a_victim) {
    const float seen = a_hit
      ? HitNumber::SeenBlocked(a_hit->flags.underlying(),
                               a_hit->percentBlocked)
      : 0.f;
    std::lock_guard lock(g_hitNumberLock);
    g_hitNumbers.Put(a_attacker->formID, a_victim->formID,
                     HitNumber::Number{ a_damage, seen }, HitNumberNowMs());
  }
  return g_hitNumberWriter(a_victim, a_damage, a_attacker, 0);
}
}

std::optional<HitNumber::Number> Hooks::TakeHitNumber(std::uint32_t attacker,
                                                      std::uint32_t victim)
{
  if (!g_hitNumberIn.load(std::memory_order_relaxed)) {
    return std::nullopt;
  }
  std::lock_guard lock(g_hitNumberLock);
  return g_hitNumbers.Take(attacker, victim, HitNumberNowMs(),
                           kHitNumberAgeMs);
}

void InstallHitNumberHook()
{
  if (!REL::Module::IsAE()) {
    logger::info("[verb:hit-number] the hit number hook installs on AE only");
    return;
  }
  const std::uintptr_t entry = Offsets::Hooks::ProcessHitVictim.address();
  const auto found =
    HitNumber::Find(reinterpret_cast<const std::uint8_t*>(entry), entry);
  if (!found || found->writer != Offsets::Hooks::DamageActor.address()) {
    logger::warn("[verb:hit-number] ProcessHitVictim's code is not "
                 "1.6.1170's: the hit number hook is not written, and a "
                 "weapon hit's report carries no number");
    return;
  }
  g_hitNumberWriter = reinterpret_cast<HitNumberWriter>(found->writer);
  auto& trampoline = SKSE::GetTrampoline();
  const auto stubBytes =
    HitNumber::Stub(reinterpret_cast<std::uint64_t>(&HitNumberWrite));
  void* stub = trampoline.allocate(stubBytes.size());
  std::memcpy(stub, stubBytes.data(), stubBytes.size());
  trampoline.write_call<5>(entry + HitNumber::kWriterCall,
                           reinterpret_cast<std::uintptr_t>(stub));
  g_hitNumberIn.store(true, std::memory_order_relaxed);
  logger::info("[verb:hit-number] hit number hook installed at "
               "ProcessHitVictim's call of DamageActor (+{:x}), the HitData "
               "handed to it for the share its engine saw blocked",
               HitNumber::kWriterCall);
}

/**
 * The cell reset pass's visit of one reference (ResetVisit.h; ADR-063,
 * ADR-095). The pass (19084) calls its visitor (19286) once for each reference
 * of the cell (+0x201), handing it a slot that holds the reference with one
 * count the visitor owns and releases on every exit; the walk goes on to the
 * next reference only when the visitor answers 1. That call becomes a call to
 * ResetVisitCall, which for a created reference this game holds as the
 * server's copy empties the slot, releases the count and answers 1, and
 * otherwise calls the visitor with the pass's own arguments.
 */
namespace {
using ResetVisitor = std::uint64_t (*)(void*, RE::TESObjectREFR**);
ResetVisitor g_resetVisitor = nullptr;
std::atomic<std::uint64_t> g_resetVisitsSkipped{ 0 };

std::uint64_t ResetVisitCall(void* a_pass, RE::TESObjectREFR** a_slot)
{
  RE::TESObjectREFR* ref = a_slot ? *a_slot : nullptr;
  if (ref && ResetVisit::Skips(ref->formID)) {
    const std::uint64_t n = ++g_resetVisitsSkipped;
    if (n <= 20 || n % 100 == 0) {
      logger::info("[verb:cell-reset] the reset pass left created reference "
                   "{:x} unvisited: this game holds it as the server's copy "
                   "(skip {})",
                   ref->formID, n);
    }
    *a_slot = nullptr;
    ref->DecRefCount();
    return ResetVisit::kGoOn;
  }
  return g_resetVisitor(a_pass, a_slot);
}
}

void InstallResetVisitHook()
{
  if (!REL::Module::IsAE()) {
    logger::info("[verb:cell-reset] the reset visit hook installs on AE only");
    return;
  }
  const std::uintptr_t entry = Offsets::Hooks::CellResetPass.address();
  const auto found =
    ResetVisit::Find(reinterpret_cast<const std::uint8_t*>(entry), entry);
  if (!found || found->visitor != Offsets::Hooks::CellResetVisitor.address()) {
    logger::warn("[verb:cell-reset] the cell reset pass's code is not "
                 "1.6.1170's: the reset visit hook is not written, and a "
                 "forced pass deletes this game's copies of the server's "
                 "references");
    return;
  }
  g_resetVisitor = reinterpret_cast<ResetVisitor>(found->visitor);
  SKSE::GetTrampoline().write_call<5>(
    entry + ResetVisit::kVisitorCall,
    reinterpret_cast<std::uintptr_t>(&ResetVisitCall));
  logger::info("[verb:cell-reset] reset visit hook installed at the cell "
               "reset pass's call of its visitor (+{:x}): a created reference "
               "this game holds as the server's copy is left unvisited",
               ResetVisit::kVisitorCall);
}

/**
 * The conditions hook (PlayerContext.h; ADR-094). TESConditionItem::IsTrue's
 * one call through the condition function table (+0x6ad) is rewritten to
 * call a stub that hands ConditionCall the call's own subject, parameters
 * and result, the row's function, the condition's function data and the
 * ConditionCheckParams IsTrue was given. ConditionCall makes the engine's
 * own call when the evaluation is about the engine's player
 * (PlayerContext::Choose), and otherwise answers it about the player it is
 * about: the row's function with that player where the engine's player
 * stands, the function that asks the same of its subject (GetPCIsRace's
 * GetIsRace) with that player as the subject, or false. AE only, 1.6.1170's
 * code: a window whose bytes differ leaves IsTrue unwritten. Written at
 * plugin load, before any condition is evaluated. It runs on every thread
 * that evaluates conditions, the AI jobs' included: it reads the params, two
 * fields of each actor (IsPlayerFigure) and this thread's scope figure
 * (PlayerContext::t_scopeFigure, set only inside a scoped native's call), and
 * takes no lock
 */
namespace {
using ConditionFunction = bool (*)(RE::TESObjectREFR*, void*, void*, double&);
std::uintptr_t g_conditionFunctions = 0;
std::atomic<std::uint64_t> g_conditionAnswers{ 0 };

const char* ConditionAnswerText(PlayerContext::Kind kind)
{
  switch (kind) {
    case PlayerContext::Kind::kAskOf:
      return "asked of it";
    case PlayerContext::Kind::kFalse:
      return "false for it";
    default:
      return "with it in the player's place";
  }
}

bool ConditionCall(RE::TESObjectREFR* a_subject, void* a_param1,
                   void* a_param2, double* a_result,
                   ConditionFunction a_function,
                   const std::uint16_t* a_functionData,
                   const RE::ConditionCheckParams* a_params)
{
  RE::PlayerCharacter* player = RE::PlayerCharacter::GetSingleton();
  PlayerContext::Evaluation e;
  e.enginePlayer = reinterpret_cast<std::uintptr_t>(player);
  e.scopeFigure = PlayerContext::t_scopeFigure;
  if (a_params) {
    RE::TESObjectREFR* action = a_params->actionRef;
    RE::TESObjectREFR* target = a_params->targetRef;
    e.action = reinterpret_cast<std::uintptr_t>(action);
    e.actionIsFigure = action && action != player && IsPlayerFigure(*action);
    e.target = reinterpret_cast<std::uintptr_t>(target);
    e.targetIsFigure = target && target != player && IsPlayerFigure(*target);
  }
  const std::uintptr_t chosen = PlayerContext::Choose(e);
  if (!player || chosen == e.enginePlayer) {
    return a_function(a_subject, a_param1, a_param2, *a_result);
  }
  auto* figure = reinterpret_cast<RE::TESObjectREFR*>(chosen);
  const std::uint16_t id = a_functionData ? *a_functionData : 0;
  const PlayerContext::Answer answer = PlayerContext::AnswerFor(id);
  const std::uint64_t n = ++g_conditionAnswers;
  if (n <= 5 || n % 1000 == 0) {
    logger::info("[verb:the-player] condition function {} on {:x} is about "
                 "figure {:x}, answered {} (answer {})",
                 id, a_subject ? a_subject->formID : 0, figure->formID,
                 ConditionAnswerText(answer.kind), n);
  }
  switch (answer.kind) {
    case PlayerContext::Kind::kFalse:
      *a_result = 0.0;
      return true;
    case PlayerContext::Kind::kAskOf: {
      const auto twin = *reinterpret_cast<const ConditionFunction*>(
        g_conditionFunctions + answer.twin * PlayerContext::kRowSize);
      if (!twin) {
        *a_result = 0.0;
        return true;
      }
      return twin(figure, a_param1, a_param2, *a_result);
    }
    default: {
      const PlayerContext::Call c = PlayerContext::Substitute(
        PlayerContext::Call{ reinterpret_cast<std::uintptr_t>(a_subject),
                             reinterpret_cast<std::uintptr_t>(a_param1),
                             reinterpret_cast<std::uintptr_t>(a_param2) },
        e.enginePlayer, chosen);
      return a_function(reinterpret_cast<RE::TESObjectREFR*>(c.subject),
                        reinterpret_cast<void*>(c.param1),
                        reinterpret_cast<void*>(c.param2), *a_result);
    }
  }
}
}

void InstallConditionPlayerHook()
{
  if (!REL::Module::IsAE()) {
    logger::info("[verb:the-player] the conditions hook installs on AE only");
    return;
  }
  const std::uintptr_t entry = Offsets::Hooks::ConditionItemIsTrue.address();
  const auto found =
    PlayerContext::Find(reinterpret_cast<const std::uint8_t*>(entry), entry);
  if (!found) {
    logger::warn("[verb:the-player] IsTrue's code is not 1.6.1170's: the "
                 "conditions hook is not written, and every condition on "
                 "the player stays about this game's own player");
    return;
  }
  g_conditionFunctions = found->functions;

  auto& trampoline = SKSE::GetTrampoline();
  const auto stubBytes =
    PlayerContext::Stub(reinterpret_cast<std::uint64_t>(&ConditionCall));
  void* stub = trampoline.allocate(stubBytes.size());
  std::memcpy(stub, stubBytes.data(), stubBytes.size());
  REL::safe_fill(entry + PlayerContext::kCall + 5, 0x90,
                 PlayerContext::kCallSize - 5);
  trampoline.write_call<5>(entry + PlayerContext::kCall,
                           reinterpret_cast<std::uintptr_t>(stub));
  logger::info("[verb:the-player] conditions hook installed: IsTrue's call "
               "through the condition function table (+{:x}) answers an "
               "evaluation about another player's figure about that figure",
               PlayerContext::kCall);
}

namespace {
// a speaker's candidate for BarkTarget::Aim, at its position: its handle
// when it is another player's figure, so a figure's own bark, greeting or
// hello is never aimed at itself; none for any other speaker
BarkTarget::Candidate SpeakerCandidate(RE::TESObjectREFR& a_speaker)
{
  const RE::NiPoint3 s = a_speaker.GetPosition();
  const std::uintptr_t ref =
    IsPlayerFigure(a_speaker) ? a_speaker.GetHandle().native_handle() : 0;
  return BarkTarget::Candidate{ ref, s.x, s.y, s.z };
}
}

/**
 * The bark hook (BarkTarget.h; ADR-094). A flee or trespass bark tests its
 * game's player and speaks toward it through the say call (Address Library
 * 39333), the target its fifth argument, set from the player's pointer right
 * before the call. At the say call's entry, for a call returning into one of
 * the six barks (each call site checked at install to be a call to 39333)
 * whose target is this game's own player, the target becomes the player
 * nearest the speaker: another player's figure when one stands nearer
 * (Puppets::GetFigures, the figures by handle and position as of the last
 * "Actor animation" stage). The bark's own tests of its player stay this
 * game's (its menus and its spoken-to flag are its own); only whom the line
 * is aimed at changes, and the line's conditions then see that player as
 * their target (the conditions hook). Attached through Gum (HookHandler), on
 * whatever thread speaks the bark: it reads the figures' snapshot under its
 * mutex, the speaker's and the player's positions, and resolves the chosen
 * figure's handle, and takes no other lock
 */
namespace {
std::array<std::uintptr_t, BarkTarget::kBarks.size()> g_barkReturns{};
std::atomic<std::uint64_t> g_barkAims{ 0 };

void OnBarkSayEnter(GumInvocationContext* ic)
{
  const auto ret = reinterpret_cast<std::uintptr_t>(
    gum_invocation_context_get_return_address(ic));
  if (std::find(g_barkReturns.begin(), g_barkReturns.end(), ret) ==
      g_barkReturns.end()) {
    return;
  }
  RE::PlayerCharacter* player = RE::PlayerCharacter::GetSingleton();
  auto* slot = reinterpret_cast<RE::TESObjectREFR**>(
    static_cast<std::uintptr_t>(ic->cpu_context->rsp) + 0x28);
  if (!player || *slot != player) {
    return;
  }
  auto* speaker = static_cast<RE::TESObjectREFR*>(
    gum_invocation_context_get_nth_argument(ic, 1));
  if (!speaker) {
    return;
  }
  const std::vector<Puppets::FigureAt> figures = Puppets::GetFigures();
  if (figures.empty()) {
    return;
  }
  std::vector<BarkTarget::Candidate> candidates;
  candidates.reserve(figures.size());
  for (const Puppets::FigureAt& f : figures) {
    candidates.push_back(BarkTarget::Candidate{ f.handle, f.x, f.y, f.z });
  }
  const RE::NiPoint3 p = player->GetPosition();
  const std::uintptr_t enginePlayer = reinterpret_cast<std::uintptr_t>(player);
  const std::uintptr_t aim = BarkTarget::Aim(
    SpeakerCandidate(*speaker),
    BarkTarget::Candidate{ enginePlayer, p.x, p.y, p.z }, candidates);
  if (aim == enginePlayer) {
    return;
  }
  const RE::NiPointer<RE::TESObjectREFR> figure =
    RE::TESObjectREFR::LookupByHandle(static_cast<RE::RefHandle>(aim));
  if (!figure) {
    return;
  }
  *slot = figure.get();
  const std::uint64_t n = ++g_barkAims;
  if (n <= 5 || n % 1000 == 0) {
    logger::info("[verb:the-player] a bark by {:x} is aimed at figure {:x}, "
                 "nearer to it than this game's player (aim {})",
                 speaker->formID, figure->formID, n);
  }
}
}

void InstallBarkHook()
{
  if (!REL::Module::IsAE()) {
    logger::info("[verb:the-player] the bark hook installs on AE only");
    return;
  }
  const std::uintptr_t say = REL::ID(39333).address();
  std::size_t checked = 0;
  for (std::size_t i = 0; i < BarkTarget::kBarks.size(); ++i) {
    const BarkTarget::Bark& bark = BarkTarget::kBarks[i];
    const std::uintptr_t ret =
      REL::ID(bark.function).address() + bark.returnOffset;
    if (BarkTarget::CallsTarget(reinterpret_cast<const std::uint8_t*>(ret - 5),
                                ret, say)) {
      g_barkReturns[i] = ret;
      ++checked;
    } else {
      logger::warn("[verb:the-player] bark {} +{:x} is not a call to the say "
                   "call on this game's code: its bark stays aimed at this "
                   "game's player",
                   bark.function, bark.returnOffset);
    }
  }
  if (checked == 0) {
    return;
  }
  auto* handler = Frida::HookHandler::GetSingleton();
  handler->Register(Frida::HookID::HOOK_BARK_SAY,
                    std::make_shared<Frida::Hook>(
                      OnBarkSayEnter, [](GumInvocationContext*) {}));
  const bool attached = handler->Attach(Frida::HookID::HOOK_BARK_SAY, say);
  logger::info("[verb:the-player] bark hook on the say call (39333): {}, {} "
               "of {} barks' call sites checked",
               attached ? "attached" : "NOT attached", checked,
               BarkTarget::kBarks.size());
}

/**
 * The greeting hook (BarkTarget.h; ADR-094). The greeting function (37367)
 * greets its game's player once that player is detected and within greeting
 * distance: it writes the player's handle to the speaker's dialogueItemTarget
 * and calls the second say wrapper (39162), which speaks to that handle on
 * either process path. At the wrapper's entry, for the call returning into
 * the greeting function (its call site checked at install), a target that is
 * this game's own player becomes the player nearest the speaker
 * (BarkTarget::GreetingTarget). The wrapper runs many times a second on the
 * AI threads, so the return address is compared before anything else is
 * read. The greeting's decision and the greet target 37367 sets stay this
 * game's
 */
namespace {
std::uintptr_t g_greetingReturn = 0;
std::atomic<std::uint64_t> g_greetingAims{ 0 };
// set when the greeting's say runs on this thread: the hello's call of the
// greeting (HelloGreet) clears it before the call and reads it after
thread_local bool t_greetingSaid = false;

void OnGreetingSayEnter(GumInvocationContext* ic)
{
  const auto ret = reinterpret_cast<std::uintptr_t>(
    gum_invocation_context_get_return_address(ic));
  if (ret != g_greetingReturn) {
    return;
  }
  t_greetingSaid = true;
  RE::PlayerCharacter* player = RE::PlayerCharacter::GetSingleton();
  auto* speaker =
    static_cast<RE::Actor*>(gum_invocation_context_get_nth_argument(ic, 1));
  if (!player || !speaker) {
    return;
  }
  RE::ObjectRefHandle& target =
    speaker->GetActorRuntimeData().dialogueItemTarget;
  const std::uint32_t current = target.native_handle();
  const std::uint32_t playerHandle = player->GetHandle().native_handle();
  if (current != playerHandle) {
    return;
  }
  const std::vector<Puppets::FigureAt> figures = Puppets::GetFigures();
  if (figures.empty()) {
    return;
  }
  std::vector<BarkTarget::Candidate> candidates;
  candidates.reserve(figures.size());
  for (const Puppets::FigureAt& f : figures) {
    candidates.push_back(BarkTarget::Candidate{ f.handle, f.x, f.y, f.z });
  }
  const RE::NiPoint3 p = player->GetPosition();
  const std::uint32_t aim = BarkTarget::GreetingTarget(
    current, playerHandle, SpeakerCandidate(*speaker),
    BarkTarget::Candidate{ reinterpret_cast<std::uintptr_t>(player), p.x, p.y,
                           p.z },
    candidates);
  if (aim == current) {
    return;
  }
  const RE::NiPointer<RE::TESObjectREFR> figure =
    RE::TESObjectREFR::LookupByHandle(static_cast<RE::RefHandle>(aim));
  if (!figure) {
    return;
  }
  target = figure->CreateRefHandle();
  // the greeting's head-track turns with its target: the greeting function
  // points it at the engine's own player (HighProcessData's head-track,
  // kDialogue) just before it sets the dialogue target
  auto* process = speaker->GetActorRuntimeData().currentProcess;
  if (process && process->high) {
    process->high->SetHeadtrackTarget(
      RE::HighProcessData::HEAD_TRACK_TYPE::kDialogue, figure.get());
  }
  const std::uint64_t n = ++g_greetingAims;
  if (n <= 5 || n % 1000 == 0) {
    logger::info("[verb:the-player] a greeting by {:x} is spoken to figure "
                 "{:x}, nearer to it than this game's player (greeting {})",
                 speaker->formID, figure->formID, n);
  }
}
}

/**
 * The hello (BarkTarget::kHelloFunction, ADR-094): an actor's hello on its AI
 * update greets only the engine's own player, its tests of whom it greets
 * (the speaker's detection, a line of sight and the distance against
 * fAIMinGreetingDistance) each a call with that player as an argument. The
 * hello is replaced through Gum to pick, once per call on its thread, the
 * player those tests are asked of (BarkTarget::HelloPlayer: a figure nearer
 * the speaker than the engine's own player), and the three calls are
 * rewritten to pass it; the greeting hook above then speaks to that figure.
 * The call runs in the acting scope BarkTarget::HelloScope names
 * (PlayerContext::ScopedFigure), which the conditions hook reads. Its one
 * call of the greeting (BarkTarget::kHelloGreeting) is rewritten too: a
 * greeting of a figure that says no line starts the speaker's greeting timer
 * (HelloGreet), so a speaker with no line for that figure picks again only
 * once the timer runs out, not on every AI update
 */
namespace {
thread_local RE::Actor* t_helloPlayer = nullptr;
using HelloFn = void (*)(RE::AIProcess*, RE::Actor*);
using DetectFn = std::int32_t (*)(RE::Actor*, RE::Actor*, std::uint32_t);
using SightFn = std::uint8_t (*)(RE::Actor*, RE::Actor*, std::uint32_t);
using DistanceFn = float (*)(RE::TESObjectREFR*, RE::TESObjectREFR*,
                             std::uint32_t, std::uint32_t);
HelloFn g_helloOriginal = nullptr;
std::uintptr_t g_helloDetect = 0;
std::uintptr_t g_helloSight = 0;
std::uintptr_t g_helloDistance = 0;
std::atomic<std::uint64_t> g_helloFigures{ 0 };
using GreetFn = void (*)(RE::Actor*, void*);
std::uintptr_t g_helloGreet = 0;
std::atomic<std::uint64_t> g_greetingTimers{ 0 };

std::int32_t HelloDetect(RE::Actor* a_speaker, RE::Actor* a_target,
                         std::uint32_t a_priority)
{
  return reinterpret_cast<DetectFn>(g_helloDetect)(
    a_speaker, t_helloPlayer ? t_helloPlayer : a_target, a_priority);
}

std::uint8_t HelloSight(RE::Actor* a_speaker, RE::Actor* a_target,
                        std::uint32_t a_arg)
{
  return reinterpret_cast<SightFn>(g_helloSight)(
    a_speaker, t_helloPlayer ? t_helloPlayer : a_target, a_arg);
}

float HelloDistance(RE::TESObjectREFR* a_player, RE::TESObjectREFR* a_speaker,
                    std::uint32_t a_arg3, std::uint32_t a_arg4)
{
  return reinterpret_cast<DistanceFn>(g_helloDistance)(
    t_helloPlayer ? t_helloPlayer : a_player, a_speaker, a_arg3, a_arg4);
}

// the hello's call of the greeting (BarkTarget::kHelloGreeting): the
// engine's greeting, then, for a hello of another player's figure whose
// greeting said no line (BarkTarget::StartsGreetingTimer), the speaker's
// greeting timer (HighProcessData::greetingTimer, CommonLibSSE-NG
// include/RE/H/HighProcessData.h:283) set to fAIGreetingTimer's value, as
// the greeting sets it after a said line; the engine counts it down each
// frame
void HelloGreet(RE::Actor* a_speaker, void* a_line)
{
  const bool greetsFigure = t_helloPlayer != nullptr;
  t_greetingSaid = false;
  reinterpret_cast<GreetFn>(g_helloGreet)(a_speaker, a_line);
  if (!a_speaker ||
      !BarkTarget::StartsGreetingTimer(greetsFigure, t_greetingSaid)) {
    return;
  }
  RE::AIProcess* process = a_speaker->GetActorRuntimeData().currentProcess;
  RE::HighProcessData* high = process ? process->high : nullptr;
  auto* settings = RE::GameSettingCollection::GetSingleton();
  RE::Setting* timer =
    settings ? settings->GetSetting("fAIGreetingTimer") : nullptr;
  if (!high || !timer) {
    return;
  }
  const float seconds = timer->GetFloat();
  high->greetingTimer = seconds;
  const std::uint64_t n = ++g_greetingTimers;
  if (n <= 5 || n % 1000 == 0) {
    logger::info("[verb:the-player] a hello by {:x} of figure {:x} said no "
                 "line: its greeting timer started at {} s (timer {})",
                 a_speaker->formID, t_helloPlayer->formID, seconds, n);
  }
}

void HelloReplacement(RE::AIProcess* a_process, RE::Actor* a_speaker)
{
  RE::NiPointer<RE::TESObjectREFR> figure;
  RE::PlayerCharacter* player = RE::PlayerCharacter::GetSingleton();
  if (a_speaker && player) {
    const std::vector<Puppets::FigureAt> figures = Puppets::GetFigures();
    if (!figures.empty()) {
      std::vector<BarkTarget::Candidate> candidates;
      candidates.reserve(figures.size());
      for (const Puppets::FigureAt& f : figures) {
        candidates.push_back(BarkTarget::Candidate{ f.handle, f.x, f.y, f.z });
      }
      const RE::NiPoint3 p = player->GetPosition();
      const std::uintptr_t aim = BarkTarget::HelloPlayer(
        SpeakerCandidate(*a_speaker),
        BarkTarget::Candidate{ reinterpret_cast<std::uintptr_t>(player), p.x,
                               p.y, p.z },
        candidates);
      if (aim != 0) {
        figure =
          RE::TESObjectREFR::LookupByHandle(static_cast<RE::RefHandle>(aim));
      }
    }
  }
  RE::Actor* const previous = t_helloPlayer;
  t_helloPlayer = figure ? figure->As<RE::Actor>() : nullptr;
  if (t_helloPlayer) {
    const std::uint64_t n = ++g_helloFigures;
    if (n <= 5 || n % 1000 == 0) {
      logger::info("[verb:the-player] a hello by {:x} asks its tests of "
                   "figure {:x}, nearer to it than this game's player "
                   "(hello {})",
                   a_speaker->formID, t_helloPlayer->formID, n);
    }
  }
  {
    const PlayerContext::ScopedFigure scope(
      BarkTarget::HelloScope(reinterpret_cast<std::uintptr_t>(t_helloPlayer),
                             PlayerContext::t_scopeFigure));
    g_helloOriginal(a_process, a_speaker);
  }
  t_helloPlayer = previous;
}
}

/**
 * A crime's reaction claimed at this game's alarm (ADR-063, ADR-094; the
 * tests in CrimeClaim.h): the alarm this game's engine raises for its own
 * player's crime hands each witness its reaction (the steal warning, Address
 * Library 37556, inside Actor::StealAlarm 37422; the crime reaction 37554;
 * the crime handed to a witness's process 39557), and that reaction runs only
 * on the game that runs the witness. Each witness but a figure is claimed at
 * the call: a copy another game runs is taken, and one this game runs is
 * held, so its cell's next host never takes it while it walks after this
 * player (through the door this player unloaded its cell by). A copy stays
 * pending until its promote; while it
 * does, an interrupt package's end on it (Actor::EndInterruptPackage, 37474:
 * a quest's reference alias applied at its promote task, 24011, ends one, as
 * does ReferenceAlias.ForceRefTo) is refused, so the package the alarm put on
 * it is the one its engine runs once live (EvaluatePackage 37401 keeps an
 * interrupt package at the promote). An end made inside this game's own crime
 * path runs: the reaction ends the warning's package itself before it hands
 * the alarm's (37474 under 37554, under StealAlarm). A pending entry lapses
 * after kPendingMs with no promote.
 */
namespace {
constexpr std::uint64_t kPendingMs = 15000;
// a crime's criminal: its handle at +0xC, the upper half of Crime's unk08
// (CommonLibSSE-NG include/RE/C/Crime.h:39), as the witness's reaction
// (Address Library 39631) reads it, read from Ghidra's decompile
constexpr std::size_t kCrimeCriminal = 0xC;
std::mutex g_alarmMutex;
std::vector<std::uint32_t> g_alarmClaims;
std::unordered_map<std::uint32_t, std::uint64_t> g_pendingUntil;
thread_local bool t_playerStealAlarm = false;
// how deep this thread is inside this game's own crime path (StealAlarm, the
// warning, the reaction, the crime handed to a process): the reaction ends
// the warning's package itself (37474 under 37554) before it hands the
// alarm's, and that end is never refused
thread_local int t_crimePathDepth = 0;
std::atomic<std::uint64_t> g_endInterruptRefused{ 0 };
using EndInterruptFn = void (*)(RE::Actor*, bool);
EndInterruptFn g_endInterruptOriginal = nullptr;

std::uint64_t AlarmNowMs()
{
  return static_cast<std::uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

bool IsThisPlayersHandle(std::uint32_t handle)
{
  auto* player = RE::PlayerCharacter::GetSingleton();
  return player && handle != 0 &&
    handle == player->CreateRefHandle().native_handle();
}

bool CrimeIsThisPlayers(const void* crime)
{
  if (!crime) {
    return false;
  }
  std::uint32_t handle = 0;
  std::memcpy(&handle,
              static_cast<const std::uint8_t*>(crime) + kCrimeCriminal,
              sizeof(handle));
  return IsThisPlayersHandle(handle);
}

void NoteAlarmReaction(RE::Actor* actor, const char* what)
{
  if (!actor) {
    return;
  }
  const std::uint32_t id = actor->formID;
  if (!CrimeClaim::ClaimsAtAlarm(IsPlayerFigure(*actor), true)) {
    return;
  }
  bool fresh = false;
  {
    std::lock_guard lock(g_alarmMutex);
    const std::uint64_t now = AlarmNowMs();
    auto it = g_pendingUntil.find(id);
    fresh = it == g_pendingUntil.end() || it->second < now;
    g_pendingUntil[id] = now + kPendingMs;
    if (fresh) {
      g_alarmClaims.push_back(id);
    }
  }
  if (fresh) {
    logger::info("[verb:guest-witness] {:x}: this game's alarm hands it this "
                 "game's player's crime ({}): claimed at the alarm, {}",
                 id, what,
                 Hosted::SimulatedHere(id)
                   ? "held here so its cell's next host never takes it"
                   : "its interrupt package held until the promote");
  }
}

bool PendingCrimeClaim(std::uint32_t id)
{
  std::lock_guard lock(g_alarmMutex);
  auto it = g_pendingUntil.find(id);
  return it != g_pendingUntil.end() && it->second >= AlarmNowMs();
}

void OnCrimePathLeave(GumInvocationContext*)
{
  --t_crimePathDepth;
}

void OnStealAlarmEnter(GumInvocationContext* ic)
{
  ++t_crimePathDepth;
  auto* thief =
    static_cast<RE::Actor*>(gum_invocation_context_get_nth_argument(ic, 0));
  t_playerStealAlarm = thief && thief == RE::PlayerCharacter::GetSingleton();
}

void OnStealAlarmLeave(GumInvocationContext*)
{
  --t_crimePathDepth;
  t_playerStealAlarm = false;
}

void OnStealWarningEnter(GumInvocationContext* ic)
{
  ++t_crimePathDepth;
  if (!t_playerStealAlarm) {
    return;
  }
  NoteAlarmReaction(
    static_cast<RE::Actor*>(gum_invocation_context_get_nth_argument(ic, 0)),
    "the steal warning");
}

// an owner's taking of the trespass package (40257) is a step of this game's
// crime path, so the EndInterruptPackage it makes on the owner runs
// (RefusesInterruptEnd); an owner that took it is claimed, whichever game
// runs it (CrimeClaim::ClaimsAtTrespass)
thread_local std::vector<RE::Actor*> t_trespassOwners;

void OnTrespassPackageEnter(GumInvocationContext* ic)
{
  ++t_crimePathDepth;
  t_trespassOwners.push_back(
    static_cast<RE::Actor*>(gum_invocation_context_get_nth_argument(ic, 0)));
}

void OnTrespassPackageLeave(GumInvocationContext* ic)
{
  RE::Actor* owner = nullptr;
  if (!t_trespassOwners.empty()) {
    owner = t_trespassOwners.back();
    t_trespassOwners.pop_back();
  }
  const bool took = (reinterpret_cast<std::uintptr_t>(
                       gum_invocation_context_get_return_value(ic)) &
                     0xff) != 0;
  if (owner && CrimeClaim::ClaimsAtTrespass(took, IsPlayerFigure(*owner))) {
    NoteAlarmReaction(owner, "the trespass package");
  }
  --t_crimePathDepth;
}

// no figure ever witnesses a crime (CrimeWitness.h): the crime reaction
// (37554) and the crime handed to a process (39557) are replaced, so another
// player's figure never takes a crime or reacts to one, while every other
// actor runs the engine's own; the claim's bookkeeping runs as it did when
// they were attached
using CrimeReactionFn = void (*)(RE::Actor* actor, void* crime,
                                 std::uint32_t arg3, char arg4,
                                 RE::Actor* criminal);
CrimeReactionFn g_crimeReactionOriginal = nullptr;
using ReactToCrimeFn = void (*)(RE::AIProcess* process, void* crime);
ReactToCrimeFn g_reactToCrimeOriginal = nullptr;
std::atomic<std::uint64_t> g_figureCrimesRefused{ 0 };

void NoteFigureRefused(std::uint32_t formId, const char* what)
{
  const std::uint64_t n = ++g_figureCrimesRefused;
  if (n <= 5 || n % 100 == 0) {
    logger::info("[verb:guest-witness] figure {:x}: {} refused, no figure "
                 "witnesses a crime ({})",
                 formId, what, n);
  }
}

void CrimeReactionReplacement(RE::Actor* actor, void* crime,
                              std::uint32_t arg3, char arg4,
                              RE::Actor* criminal)
{
  if (actor && !CrimeWitness::TakesCrime(IsPlayerFigure(*actor))) {
    NoteFigureRefused(actor->formID, "the crime reaction");
    return;
  }
  ++t_crimePathDepth;
  const bool ours =
    (criminal && criminal == RE::PlayerCharacter::GetSingleton()) ||
    CrimeIsThisPlayers(crime);
  if (ours) {
    NoteAlarmReaction(actor, "the crime reaction");
  }
  g_crimeReactionOriginal(actor, crime, arg3, arg4, criminal);
  --t_crimePathDepth;
}

// the actor whose process this is, among the high-process actors
RE::Actor* ActorOfProcess(RE::AIProcess* process)
{
  auto* lists = RE::ProcessLists::GetSingleton();
  if (!process || !lists) {
    return nullptr;
  }
  for (auto& handle : lists->highActorHandles) {
    auto actor = handle.get();
    if (actor && actor->GetActorRuntimeData().currentProcess == process) {
      return actor.get();
    }
  }
  return nullptr;
}

void ReactToCrimeReplacement(RE::AIProcess* process, void* crime)
{
  RE::Actor* actor = crime ? ActorOfProcess(process) : nullptr;
  if (actor && !CrimeWitness::TakesCrime(IsPlayerFigure(*actor))) {
    NoteFigureRefused(actor->formID, "a crime handed to it");
    return;
  }
  ++t_crimePathDepth;
  if (actor && CrimeIsThisPlayers(crime)) {
    NoteAlarmReaction(actor, "the crime handed to it");
  }
  g_reactToCrimeOriginal(process, crime);
  --t_crimePathDepth;
}

void EndInterruptPackageReplacement(RE::Actor* a_actor, bool a_skipDialogue)
{
  if (a_actor &&
      CrimeClaim::RefusesInterruptEnd(Puppets::Is(a_actor->formID),
                                      PendingCrimeClaim(a_actor->formID),
                                      t_crimePathDepth > 0)) {
    const std::uint64_t n = ++g_endInterruptRefused;
    if (n <= 5 || n % 100 == 0) {
      logger::info("[verb:guest-witness] {:x}: an interrupt package's end "
                   "refused while its crime claim is pending ({})",
                   a_actor->formID, n);
    }
    return;
  }
  g_endInterruptOriginal(a_actor, a_skipDialogue);
}
}

void InstallCrimeAlarmHooks()
{
  if (!REL::Module::IsAE()) {
    logger::info("[verb:guest-witness] the crime alarm's claim installs on "
                 "AE only");
    return;
  }
  auto* handler = Frida::HookHandler::GetSingleton();
  handler->Install(
    Frida::HookID::HOOK_CRIME_STEAL_ALARM,
    Offsets::Hooks::StealAlarm.address(),
    std::make_shared<Frida::Hook>(OnStealAlarmEnter, OnStealAlarmLeave));
  handler->Install(
    Frida::HookID::HOOK_CRIME_WARNING, Offsets::Hooks::StealWarning.address(),
    std::make_shared<Frida::Hook>(OnStealWarningEnter, OnCrimePathLeave));
  handler->Install(Frida::HookID::HOOK_TRESPASS_PACKAGE,
                   Offsets::Hooks::TrespassPackage.address(),
                   std::make_shared<Frida::Hook>(OnTrespassPackageEnter,
                                                 OnTrespassPackageLeave));
  const bool reaction =
    handler->Replace(Offsets::Hooks::CrimeReaction.address(),
                     reinterpret_cast<void*>(&CrimeReactionReplacement),
                     reinterpret_cast<void**>(&g_crimeReactionOriginal));
  const bool handed =
    handler->Replace(Offsets::Hooks::ReactToCrime.address(),
                     reinterpret_cast<void*>(&ReactToCrimeReplacement),
                     reinterpret_cast<void**>(&g_reactToCrimeOriginal));
  const bool replaced =
    handler->Replace(Offsets::Hooks::EndInterruptPackage.address(),
                     reinterpret_cast<void*>(&EndInterruptPackageReplacement),
                     reinterpret_cast<void**>(&g_endInterruptOriginal));
  logger::info(
    "[verb:guest-witness] the crime alarm's claim installed: "
    "StealAlarm, the warning and the trespass package attached; the "
    "reaction replaced {}, the crime handed replaced {} (no figure takes "
    "one); "
    "EndInterruptPackage replaced {}",
    reaction, handed, replaced);
}

std::vector<std::uint32_t> Hooks::TakeAlarmCrimeClaims()
{
  std::lock_guard lock(g_alarmMutex);
  std::vector<std::uint32_t> out;
  out.swap(g_alarmClaims);
  return out;
}

bool Hooks::InsideCrimePath()
{
  return t_crimePathDepth > 0;
}

void Hooks::ClearPendingCrimeClaim(std::uint32_t formId)
{
  std::lock_guard lock(g_alarmMutex);
  g_pendingUntil.erase(formId);
}

namespace {
// TESFaction's lastDayReset while unset (the restock's own test, 24495)
constexpr std::uint32_t kVendorDayUnset = 0xffffffff;

std::mutex g_barterMutex;
// a merchant's container's recorded restock day, by its form id
std::unordered_map<std::uint32_t, std::uint32_t> g_vendorResetDays;
std::vector<Hooks::BarterFill> g_barterFills;

// the fill in flight on this thread: its vendor faction, merchant and
// container, and the faction's last reset day as the fill began
struct FillInFlight
{
  RE::TESFaction* faction = nullptr;
  Hooks::BarterFill fill;
};
thread_local std::optional<FillInFlight> t_barterFill;

// The barter's target (BarterMenu::GetTargetRefHandle, CommonLibSSE-NG
// src/RE/B/BarterMenu.cpp) is the merchant; its vendor faction
// (Actor::GetVendorFaction) names the container the fill restocks
// (FACTION_VENDOR_DATA::merchantContainer, TESFaction.h:100). A merchant
// without one, or a container of this game's own making, is no barter's to
// hold. The day laid is the server's record, or unset when the world holds
// none yet, so the engine restocks and its roll becomes the record
void OnBarterFillEnter(GumInvocationContext*)
{
  t_barterFill.reset();
  RE::NiPointer<RE::TESObjectREFR> target;
  if (!RE::TESObjectREFR::LookupByHandle(RE::BarterMenu::GetTargetRefHandle(),
                                         target) ||
      !target) {
    return;
  }
  auto* merchant = target->As<RE::Actor>();
  auto* faction = merchant ? merchant->GetVendorFaction() : nullptr;
  auto* container = faction ? faction->vendorData.merchantContainer : nullptr;
  if (!container || container->formID >= 0xff000000) {
    return;
  }
  std::uint32_t day = kVendorDayUnset;
  {
    std::lock_guard lock(g_barterMutex);
    if (auto it = g_vendorResetDays.find(container->formID);
        it != g_vendorResetDays.end()) {
      day = it->second;
    }
  }
  faction->vendorData.lastDayReset = day;
  FillInFlight inFlight;
  inFlight.faction = faction;
  inFlight.fill.merchant = merchant->formID;
  inFlight.fill.container = container->formID;
  inFlight.fill.day = day;
  t_barterFill = inFlight;
}

// the fill's restock is the faction's last reset day moved by the fill
void OnBarterFillLeave(GumInvocationContext*)
{
  if (!t_barterFill) {
    return;
  }
  FillInFlight inFlight = *t_barterFill;
  t_barterFill.reset();
  const std::uint32_t before = inFlight.fill.day;
  inFlight.fill.day = inFlight.faction->vendorData.lastDayReset;
  inFlight.fill.restocked = inFlight.fill.day != before;
  logger::info("[verb:barter] {:x}'s fill: container {:x}, last reset day "
               "{} laid, {} after the fill: {}",
               inFlight.fill.merchant, inFlight.fill.container, before,
               inFlight.fill.day,
               inFlight.fill.restocked ? "restocked" : "not restocked");
  std::lock_guard lock(g_barterMutex);
  g_barterFills.push_back(inFlight.fill);
}
}

void Hooks::SetVendorResetDay(std::uint32_t container, std::uint32_t day)
{
  std::lock_guard lock(g_barterMutex);
  g_vendorResetDays[container] = day;
}

std::vector<Hooks::BarterFill> Hooks::TakeBarterFills()
{
  std::lock_guard lock(g_barterMutex);
  std::vector<BarterFill> out;
  out.swap(g_barterFills);
  return out;
}

void InstallBarterFillHook()
{
  if (!REL::Module::IsAE()) {
    logger::info("[verb:barter] the barter fill hook installs on AE only");
    return;
  }
  Frida::HookHandler::GetSingleton()->Install(
    Frida::HookID::HOOK_BARTER_FILL, Offsets::Hooks::BarterFill.address(),
    std::make_shared<Frida::Hook>(OnBarterFillEnter, OnBarterFillLeave));
  logger::info("[verb:barter] the barter fill hook installed");
}

void InstallHelloHook()
{
  if (!REL::Module::IsAE()) {
    logger::info("[verb:the-player] the hello hook installs on AE only");
    return;
  }
  const std::uintptr_t entry = REL::ID(BarkTarget::kHelloFunction).address();
  for (const BarkTarget::HelloTest& test : BarkTarget::kHelloTests) {
    const std::uintptr_t ret = entry + test.returnOffset;
    if (!BarkTarget::CallsTarget(
          reinterpret_cast<const std::uint8_t*>(ret - 5), ret,
          REL::ID(test.callee).address())) {
      logger::warn("[verb:the-player] the hello's +{:x} is not a call to {} "
                   "on this game's code: hellos stay the engine's own "
                   "player's",
                   test.returnOffset, test.callee);
      return;
    }
  }
  auto& trampoline = SKSE::GetTrampoline();
  const auto at = [&](std::size_t i) {
    return entry + BarkTarget::kHelloTests[i].returnOffset - 5;
  };
  g_helloDetect = trampoline.write_call<5>(
    at(0), reinterpret_cast<std::uintptr_t>(&HelloDetect));
  g_helloSight = trampoline.write_call<5>(
    at(1), reinterpret_cast<std::uintptr_t>(&HelloSight));
  g_helloDistance = trampoline.write_call<5>(
    at(2), reinterpret_cast<std::uintptr_t>(&HelloDistance));
  // the hello's call of the greeting, checked as the tests are; a different
  // call leaves the greeting the engine's alone, the tests rewritten
  const std::uintptr_t greetRet =
    entry + BarkTarget::kHelloGreeting.returnOffset;
  const bool greetFound = BarkTarget::CallsTarget(
    reinterpret_cast<const std::uint8_t*>(greetRet - 5), greetRet,
    REL::ID(BarkTarget::kHelloGreeting.callee).address());
  if (greetFound) {
    g_helloGreet = trampoline.write_call<5>(
      greetRet - 5, reinterpret_cast<std::uintptr_t>(&HelloGreet));
  } else {
    logger::warn("[verb:the-player] the hello's +{:x} is not a call to {} "
                 "on this game's code: a hello of a figure whose greeting "
                 "says no line starts no greeting timer",
                 BarkTarget::kHelloGreeting.returnOffset,
                 BarkTarget::kHelloGreeting.callee);
  }
  const bool replaced = Frida::HookHandler::GetSingleton()->Replace(
    entry, reinterpret_cast<void*>(&HelloReplacement),
    reinterpret_cast<void**>(&g_helloOriginal));
  logger::info("[verb:the-player] hello hook on {}: its three tests "
               "rewritten, its greeting call {}, the hello {}",
               BarkTarget::kHelloFunction,
               greetFound ? "rewritten" : "the engine's",
               replaced ? "replaced" : "NOT replaced");
}

void InstallGreetingHook()
{
  if (!REL::Module::IsAE()) {
    logger::info("[verb:the-player] the greeting hook installs on AE only");
    return;
  }
  const std::uintptr_t sayTopic = REL::ID(39162).address();
  const std::uintptr_t ret = REL::ID(BarkTarget::kHello.function).address() +
    BarkTarget::kHello.returnOffset;
  if (!BarkTarget::CallsTarget(reinterpret_cast<const std::uint8_t*>(ret - 5),
                               ret, sayTopic)) {
    logger::warn("[verb:the-player] greeting {} +{:x} is not a call to the "
                 "second say wrapper on this game's code: greetings stay "
                 "spoken to this game's player",
                 BarkTarget::kHello.function, BarkTarget::kHello.returnOffset);
    return;
  }
  g_greetingReturn = ret;
  auto* handler = Frida::HookHandler::GetSingleton();
  handler->Register(Frida::HookID::HOOK_GREETING_SAY,
                    std::make_shared<Frida::Hook>(
                      OnGreetingSayEnter, [](GumInvocationContext*) {}));
  const bool attached =
    handler->Attach(Frida::HookID::HOOK_GREETING_SAY, sayTopic);
  logger::info("[verb:the-player] greeting hook on the second say wrapper "
               "(39162): {}",
               attached ? "attached" : "NOT attached");
}

/**
 * The graph's answers to a cast request.
 * The engine's caster sets the hand's want variable and performs the Attack
 * action only when the graph answers with the BeginCastRight (BeginCastLeft,
 * BeginCastVoice) graph event; the response dispatcher (38447 on 1.6.1170)
 * hands it to the hand's functor through slot 1 of its vtable
 * (RightHandSpellCastHandler and kin, CommonLibSSE-NG
 * include/RE/Offsets_VTABLE.h:2392-2394; a static read:
 * slot 1 is 42820, 42819, 42821, the only way in). SKSE owns that
 * slot: skse64 writes its own function there for its action events, over
 * any plugin's write (an earlier write_vfunc there never fired; a probe
 * on the running game found skse64_1_6_1170.dll+0xd760 in it). So the
 * answer is read where SKSE publishes it: SKSE::ActionEvent kSpellCast
 * (slot kLeft, kRight) and kVoiceCast (include/SKSE/Events.h:37-67), through
 * SKSE::GetActionEventSource() (include/SKSE/API.h:31), one event per answer
 * for every actor. The sink notes the answer for its hand by the actor's
 * form id; the view performs the start when castReady says so. The player's
 * own answers are the engine's business and are not noted. Registered at
 * kDataLoaded, once.
 */
class CastAnswerSink final : public RE::BSTEventSink<SKSE::ActionEvent>
{
public:
  static CastAnswerSink* GetSingleton()
  {
    static CastAnswerSink singleton;
    return &singleton;
  }

  RE::BSEventNotifyControl ProcessEvent(
    const SKSE::ActionEvent* a_event,
    RE::BSTEventSource<SKSE::ActionEvent>*) override
  {
    if (!a_event || !a_event->actor) {
      return RE::BSEventNotifyControl::kContinue;
    }
    if (a_event->actor == RE::PlayerCharacter::GetSingleton()) {
      // the player's own action events go to JS as skseAction (ADR-034: an
      // engine moment comes from SKSE's event where SKSE publishes one): the
      // shout's fire for the breath report, later the
      // cast's hand and the draw state. Raised on the next tick, the way
      // actionPerformed is; no game call in its handler
      const uint32_t type = static_cast<uint32_t>(a_event->type.get());
      const uint32_t slot = static_cast<uint32_t>(a_event->slot.get());
      const uint32_t sourceForm =
        a_event->sourceForm ? a_event->sourceForm->formID : 0;
      SkyrimPlatform::GetSingleton()->AddTickTask(
        [type, slot, sourceForm](Napi::Env env) {
          auto obj = Napi::Object::New(env);
          AddObjProperty(
            &obj, "actor",
            static_cast<RE::TESForm*>(RE::PlayerCharacter::GetSingleton()),
            "Actor");
          AddObjProperty(&obj, "type", type);
          AddObjProperty(&obj, "slot", slot);
          AddObjProperty(&obj, "sourceForm", sourceForm);
          EventsApi::SendEvent("skseAction", { obj });
        });
      return RE::BSEventNotifyControl::kContinue;
    }
    uint32_t bit = 0;
    if (a_event->type == SKSE::ActionEvent::Type::kSpellCast) {
      bit = a_event->slot == SKSE::ActionEvent::Slot::kLeft ? 1 : 2;
    } else if (a_event->type == SKSE::ActionEvent::Type::kVoiceCast) {
      bit = 4;
    }
    if (bit) {
      Frida::NoteCastReady(a_event->actor->formID, bit);
    }
    return RE::BSEventNotifyControl::kContinue;
  }
};

void Hooks::InstallCastAnswerSink()
{
  static bool installed = false;
  if (installed) {
    return;
  }
  auto* source = SKSE::GetActionEventSource();
  if (!source) {
    logger::error("[verb:cast-action] no SKSE action event source; a "
                  "figure's start goes without the graph's answer");
    return;
  }
  source->AddEventSink(CastAnswerSink::GetSingleton());
  installed = true;
  logger::info("[verb:cast-action] cast answer sink on SKSE's action events "
               "(the player's raised to JS as skseAction)");
}

void BindNativeMethod(RE::BSScript::Internal::VirtualMachine* thisArg,
                      RE::BSScript::IFunction* func);

decltype(&BindNativeMethod) _BindNativeMethod;

void HookVirtualMachineBind()
{
  spdlog::info("Hooking VirtualMachine::Bind");
  REL::Relocation<std::uintptr_t> Vtbl{
    RE::BSScript::Internal::VirtualMachine::VTABLE[0]
  };
  _BindNativeMethod = reinterpret_cast<decltype(_BindNativeMethod)>(
    Vtbl.write_vfunc(0x18, BindNativeMethod));
}

void BindNativeMethod(RE::BSScript::Internal::VirtualMachine* thisArg,
                      RE::BSScript::IFunction* func)
{
  std::stringstream memory;

  for (int i = 0; i < 100; i++) {
    uint8_t* funcPtr = reinterpret_cast<uint8_t*>(func);
    if (i % 8 == 0) {
      memory << std::hex << '[' << (int)i << ']' << ' ';
    }
    memory << std::hex << (int)funcPtr[i] << ' ';
  }

  uint8_t* raw = reinterpret_cast<uint8_t*>(func);
  uintptr_t realFunc = *reinterpret_cast<uintptr_t*>(raw + 0x50);

  uintptr_t moduleBase =
    hook::internal::GetAllocationBase(reinterpret_cast<void*>(realFunc));
  uintptr_t funcOffset = realFunc - moduleBase;

  // The SKSE runtime DLL is named after the game version it was built for
  // (skse64_1_6_1170.dll, skse64_1_7_104.dll); derive it from the running
  // executable instead of pinning one version here.
  const auto gameVersion = REL::Module::get().version();
  const std::string skseDll =
    fmt::format("skse64_{}_{}_{}.dll", gameVersion.major(),
                gameVersion.minor(), gameVersion.patch());
  auto skse = (uintptr_t)GetModuleHandleA(skseDll.c_str());

  uintptr_t isLongSignature =
    moduleBase == skse ? *reinterpret_cast<uint8_t*>(raw + 0x58) : 0;

  const char* funcName = func ? func->GetName().data() : "<null func>";
  const char* className =
    func ? func->GetObjectTypeName().data() : "<null IFunction>";
  spdlog::trace("VirtualMachine::Bind called {} {} {} funcOffset={:x}, "
                "realFunc={:x}, moduleBase={:x}",
                className, funcName, memory.str(), funcOffset, realFunc,
                moduleBase);

  if (func) {
    std::lock_guard<std::mutex> lock(hook::internal::g_mutex);
    hook::internal::g_boundNatives.push_back(
      { className, funcName, func, moduleBase, funcOffset, isLongSignature });
  }

  _BindNativeMethod(thisArg, func);
}

std::pair<std::uintptr_t, std::uintptr_t> Hooks::AddItemFunctorSlotWas()
{
  if (g_addItemFunctorSlotWas == 0) {
    return { 0, 0 };
  }
  const std::uintptr_t base = hook::internal::GetAllocationBase(
    reinterpret_cast<void*>(g_addItemFunctorSlotWas));
  return { base, g_addItemFunctorSlotWas - base };
}

bool Hooks::AddItemFunctorSlotHolds()
{
  return g_addItemFunctorSlot != 0 &&
    *reinterpret_cast<const std::uintptr_t*>(g_addItemFunctorSlot) ==
    stl::unrestricted_cast<std::uintptr_t>(AddItemFunctorCall::thunk);
}

std::vector<std::tuple<std::string, std::string, RE::BSScript::IFunction*,
                       uintptr_t, uintptr_t, uintptr_t>>
Hooks::GetBoundNatives()
{
  std::lock_guard<std::mutex> lock(hook::internal::g_mutex);
  return hook::internal::g_boundNatives;
}

/**
 * The force-greet hook (ForceGreet.h; ADR-063). A force-greet opens its
 * dialogue through Actor::SetDialogueWithPlayer (Address Library 37200, the
 * slot 0x41 override of Character's vtable, CommonLibSSE-NG
 * include/RE/A/Actor.h:288) with its force-greet argument true, aimed at this
 * game's own player. A force-greet runs on the game whose engine simulates
 * the actor (Hosted::SimulatedHere): this game's own NPC, or one whose claim
 * this game holds. A copy's start is refused, as when a copy's AI runs while
 * its seat is awaited. A start that runs is queued for the client
 * (TakeForceGreetStarts), which claims the actor for this game's player so
 * no other game greets with it at the same time. A dialogue the player opens
 * passes the false argument and is not touched
 */
namespace {
std::mutex g_forceGreetMutex;
std::vector<std::uint32_t> g_forceGreetStarts;
ForceGreet::Deferred g_forceGreetDeferred;
std::atomic<std::uint64_t> g_forceGreetsRefused{ 0 };

struct CharacterSetDialogueWithPlayer
{
  static bool thunk(RE::Character* a_this, bool a_flag, bool a_forceGreet,
                    RE::TESTopicInfo* a_topic)
  {
    if (a_this && a_forceGreet) {
      const std::uint32_t id = a_this->GetFormID();
      if (ForceGreet::Refuse(a_forceGreet, Hosted::SimulatedHere(id))) {
        const std::uint64_t n = ++g_forceGreetsRefused;
        if ((n & (n - 1)) == 0) {
          logger::info("[verb:npc-talk] a force-greet by {:x} refused: this "
                       "game does not simulate it ({} so far)",
                       id, n);
        }
        std::lock_guard lock(g_forceGreetMutex);
        g_forceGreetDeferred.Refused(id, Hosted::Is(id), Puppets::Is(id));
        return false;
      }
      std::lock_guard lock(g_forceGreetMutex);
      if (g_forceGreetStarts.size() < 64) {
        g_forceGreetStarts.push_back(id);
      }
    }
    return func(a_this, a_flag, a_forceGreet, a_topic);
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

/**
 * The run-once stamp (ForceGreet::StampsRunOnce; ADR-063): a once-a-day
 * package's run is stamped on the actor reference by Address Library 37712,
 * replaced here through Gum, every call forwarded but one for an actor this
 * game's engine does not simulate. The cell's host candidate and the other
 * game's copy both run an actor's AI before the server's word names its
 * simulation; a force-greet run then is refused at its start and stamps
 * nothing, so the host's package pick at the take finds it again
 */
using RunOnceStampFn = void (*)(RE::TESObjectREFR*, RE::TESPackage*,
                                std::uint8_t);
RunOnceStampFn g_runOnceStampOriginal = nullptr;
std::atomic<std::uint64_t> g_runOnceSkipped{ 0 };

void RunOnceStampReplacement(RE::TESObjectREFR* a_ref,
                             RE::TESPackage* a_package, std::uint8_t a_day)
{
  if (a_ref) {
    const std::uint32_t id = a_ref->GetFormID();
    if (!ForceGreet::StampsRunOnce(a_ref->IsPlayerRef(),
                                   Hosted::SimulatedHere(id))) {
      const std::uint64_t n = ++g_runOnceSkipped;
      if ((n & (n - 1)) == 0) {
        logger::info(
          "[verb:npc-talk] a once-a-day run of package {:x} by {:x} "
          "not stamped: this game does not simulate it ({} so far)",
          a_package ? a_package->GetFormID() : 0, id, n);
      }
      return;
    }
  }
  g_runOnceStampOriginal(a_ref, a_package, a_day);
}

void InstallRunOnceHook()
{
  if (!REL::Module::IsAE()) {
    logger::info("[verb:npc-talk] the run-once hook installs on AE only");
    return;
  }
  const bool installed = Frida::HookHandler::GetSingleton()->Replace(
    Offsets::Hooks::RunOnceStamp.address(),
    reinterpret_cast<void*>(&RunOnceStampReplacement),
    reinterpret_cast<void**>(&g_runOnceStampOriginal));
  logger::info("[verb:npc-talk] run-once hook on the stamp (37712): {}",
               installed ? "installed" : "NOT installed");
}

void InstallForceGreetHook()
{
  REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_Character[0] };
  CharacterSetDialogueWithPlayer::func =
    vtbl.write_vfunc(0x41, CharacterSetDialogueWithPlayer::thunk);
  logger::info("[verb:npc-talk] force-greet hook installed on Character's "
               "SetDialogueWithPlayer (37200)");
}
}

std::vector<std::uint32_t> Hooks::TakeForceGreetStarts()
{
  std::vector<std::uint32_t> starts;
  std::lock_guard lock(g_forceGreetMutex);
  starts.swap(g_forceGreetStarts);
  return starts;
}

bool Hooks::TakeDeferredForceGreet(std::uint32_t formId)
{
  std::lock_guard lock(g_forceGreetMutex);
  return g_forceGreetDeferred.Taken(formId);
}

void Hooks::DropDeferredForceGreet(std::uint32_t formId)
{
  std::lock_guard lock(g_forceGreetMutex);
  g_forceGreetDeferred.Puppeted(formId);
}

/**
 * Another player's figure holds its player's perks (FigurePerks.h; ADR-094).
 * HasPerk asks an actor's ForEachPerk (Actor's slot 0xFA, CommonLibSSE-NG
 * include/RE/A/Actor.h:448), which for an actor other than the player visits
 * its base record's perk list; a figure is on base 0x7. Character's slot is
 * replaced: a figure holding its player's perks has them visited, each as a
 * PerkRankData the visitor reads as the base's (a perk and its rank), every
 * other actor the engine's own. A held list stays whole while a later one
 * replaces it (the retired one), since HasPerk reads the entry it found after
 * the visit returns
 */
namespace {
using PerkRanks = std::vector<RE::PerkRankData>;
struct
{
  std::mutex m;
  std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> noted;
  std::unordered_map<std::uint32_t, std::shared_ptr<const PerkRanks>> held;
  std::unordered_map<std::uint32_t, std::shared_ptr<const PerkRanks>> retired;
} g_figurePerks;

struct CharacterForEachPerk
{
  static void thunk(const RE::Character* a_this,
                    RE::PerkEntryVisitor& a_visitor)
  {
    std::shared_ptr<const PerkRanks> held;
    if (a_this) {
      std::lock_guard lock(g_figurePerks.m);
      const auto it = g_figurePerks.held.find(a_this->formID);
      if (it != g_figurePerks.held.end()) {
        held = it->second;
      }
    }
    if (!held) {
      return func(a_this, a_visitor);
    }
    for (const auto& rank : *held) {
      auto* entry = reinterpret_cast<RE::BGSPerkEntry*>(
        const_cast<RE::PerkRankData*>(&rank));
      if (a_visitor.Visit(entry) !=
          RE::BSContainer::ForEachResult::kContinue) {
        break;
      }
    }
  }
  static inline REL::Relocation<decltype(thunk)> func;
};

void InstallFigurePerksHook()
{
  REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_Character[0] };
  CharacterForEachPerk::func =
    vtbl.write_vfunc(0xFA, CharacterForEachPerk::thunk);
  logger::info("[verb:the-player] figure perk hook installed on Character's "
               "ForEachPerk (slot 0xFA)");
}
}

FigurePerks::Change Hooks::NoteFigurePerks(
  std::uint32_t formId, const std::vector<std::uint32_t>& perks, bool fresh)
{
  std::lock_guard lock(g_figurePerks.m);
  auto& noted = g_figurePerks.noted[formId];
  auto change =
    fresh ? FigurePerks::Fresh(noted, perks) : FigurePerks::Diff(noted, perks);
  noted = perks;
  return change;
}

void Hooks::HoldFigurePerks(std::uint32_t formId,
                            const std::vector<std::uint32_t>& perks)
{
  auto list = std::make_shared<PerkRanks>();
  for (std::uint32_t id : perks) {
    if (auto* perk = RE::TESForm::LookupByID<RE::BGSPerk>(id)) {
      list->emplace_back(perk, static_cast<std::int8_t>(1));
    }
  }
  std::lock_guard lock(g_figurePerks.m);
  const auto it = g_figurePerks.held.find(formId);
  if (it != g_figurePerks.held.end()) {
    g_figurePerks.retired[formId] = it->second;
  }
  if (list->empty()) {
    // the id back to the engine's own ForEachPerk: a figure gone or made
    // anew elsewhere, its id free for another actor
    if (it != g_figurePerks.held.end()) {
      g_figurePerks.held.erase(it);
    }
    return;
  }
  g_figurePerks.held[formId] = std::move(list);
}

/**
 * The package target hook (PackageTargetRoute.h; ADR-063). Address Library
 * 29846 resolves a package's target to a reference handle for the actor
 * running the package (game/Offsets.h PackageTargetResolve). At its entry the
 * target, the output's address and the context block are kept on this
 * thread; at its return, for a target naming one reference that resolved to
 * this game's player, in a package an actor no player is runs for a quest
 * whose acting player is another player (the table skymp5-client writes
 * through setQuestActingFigure), the handle written becomes that player's
 * figure's (Puppets::FigureHandle: the figures' handles as of the last
 * "Actor animation" stage, taken on the game thread), so the package follows
 * or faces the player whose act moved the quest. The resolve runs many times
 * a second on the AI threads: while the table is empty its return reads one
 * atomic, and the table's lock and this game's player's handle are read only
 * for a quest the table holds
 */
namespace {
struct PackageTargetCall
{
  const RE::PackageTarget* target = nullptr;
  std::uint32_t* out = nullptr;
  void* const* context = nullptr;
};
// the resolves this thread is inside, innermost last
thread_local std::vector<PackageTargetCall> t_packageTargets;
std::mutex g_actingFiguresMutex;
PackageTargetRoute::ActingFigures g_actingFigures;
// the table's size, for the return's read that takes no lock
std::atomic<std::size_t> g_actingFiguresCount{ 0 };
std::atomic<std::uint64_t> g_packageTargetsSwapped{ 0 };
std::atomic<std::uint64_t> g_packageTargetsUnheld{ 0 };

std::uint32_t ActingFigureOf(std::uint32_t quest)
{
  std::lock_guard lock(g_actingFiguresMutex);
  return g_actingFigures.Of(quest);
}

void OnPackageTargetEnter(GumInvocationContext* ic)
{
  t_packageTargets.push_back(
    PackageTargetCall{ static_cast<const RE::PackageTarget*>(
                         gum_invocation_context_get_nth_argument(ic, 0)),
                       static_cast<std::uint32_t*>(
                         gum_invocation_context_get_nth_argument(ic, 1)),
                       static_cast<void* const*>(
                         gum_invocation_context_get_nth_argument(ic, 2)) });
}

void OnPackageTargetLeave(GumInvocationContext*)
{
  if (t_packageTargets.empty()) {
    return;
  }
  const PackageTargetCall call = t_packageTargets.back();
  t_packageTargets.pop_back();
  if (g_actingFiguresCount.load(std::memory_order_relaxed) == 0 ||
      !call.target || !call.out || !call.context) {
    return;
  }
  // the context's +8, the package's quest, and +0, the actor running it
  auto* quest = static_cast<RE::TESForm*>(call.context[1]);
  if (!quest || quest->GetFormType() != RE::FormType::Quest) {
    return;
  }
  PackageTargetRoute::Facts f;
  f.targetType = call.target->targType;
  f.actingFigure = ActingFigureOf(quest->GetFormID());
  if (f.actingFigure == 0) {
    return;
  }
  auto* actor = static_cast<RE::TESObjectREFR*>(call.context[0]);
  RE::PlayerCharacter* player = RE::PlayerCharacter::GetSingleton();
  if (!actor || !player ||
      actor->GetFormType() != RE::FormType::ActorCharacter) {
    return;
  }
  f.written = *call.out;
  // this game's player's handle as IsThisPlayersHandle reads it
  f.playerHandle = player->CreateRefHandle().native_handle();
  f.actorIsPlayer = actor == player;
  f.actorIsFigure = IsPlayerFigure(*actor);
  if (!PackageTargetRoute::Swaps(f)) {
    return;
  }
  const std::uint32_t target =
    PackageTargetRoute::Target(f, Puppets::FigureHandle(f.actingFigure));
  if (target == f.written) {
    const std::uint64_t n = ++g_packageTargetsUnheld;
    if (n <= 5 || n % 1000 == 0) {
      logger::info("[verb:the-player] a package of quest {:x} run by {:x} "
                   "names the player, but figure {:x}, the quest's acting "
                   "player, is not among the high-process actors here: "
                   "this game's player kept ({})",
                   quest->GetFormID(), actor->GetFormID(), f.actingFigure, n);
    }
    return;
  }
  *call.out = target;
  const std::uint64_t n = ++g_packageTargetsSwapped;
  if (n <= 5 || n % 1000 == 0) {
    logger::info("[verb:the-player] a package of quest {:x} run by {:x} "
                 "names the player: resolved to figure {:x}, the quest's "
                 "acting player ({})",
                 quest->GetFormID(), actor->GetFormID(), f.actingFigure, n);
  }
}

void InstallPackageTargetHook()
{
  if (!REL::Module::IsAE()) {
    logger::info("[verb:the-player] the package target hook installs on AE "
                 "only");
    return;
  }
  Frida::HookHandler::GetSingleton()->Install(
    Frida::HookID::HOOK_PACKAGE_TARGET,
    Offsets::Hooks::PackageTargetResolve.address(),
    std::make_shared<Frida::Hook>(OnPackageTargetEnter, OnPackageTargetLeave));
  logger::info("[verb:the-player] package target hook on the target's "
               "resolve (29846): a quest's package that names the player "
               "resolves to the quest's acting player's figure");
}
}

bool Hooks::SetQuestActingFigure(std::uint32_t quest, std::uint32_t figure)
{
  std::lock_guard lock(g_actingFiguresMutex);
  const bool stored = g_actingFigures.Set(quest, figure);
  g_actingFiguresCount.store(g_actingFigures.Size(),
                             std::memory_order_relaxed);
  return stored;
}

std::size_t Hooks::QuestActingFigures()
{
  return g_actingFiguresCount.load(std::memory_order_relaxed);
}

void Hooks::Install()
{
  // InstallOnFrameUpdateHook();
  InstallOnConsoleVPrintHook();
  InstallQuitDisconnectHook();
  HookVirtualMachineBind();
  InstallPlayerAddTargetHook();
  InstallPlayerPrisonHooks();
  InstallCharacterAddTargetHook();
  InstallSummonCreatureEffectHooks();
  InstallPlayerHealthDamageHook();
  InstallHostedResurrectHook();
  InstallAddItemFunctorHook();
  InstallFigureNoiseHooks();
  InstallDetectionReachHook();
  InstallHitNumberHook();
  InstallResetVisitHook();
  InstallConditionPlayerHook();
  InstallBarkHook();
  InstallGreetingHook();
  InstallHelloHook();
  InstallForceGreetHook();
  InstallRunOnceHook();
  InstallCrimeAlarmHooks();
  InstallBarterFillHook();
  InstallFigurePerksHook();
  InstallPackageTargetHook();

  logger::info("CommonLib hooks installed.");
}
