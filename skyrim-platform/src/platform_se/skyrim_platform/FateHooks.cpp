#include "FatePick.h"
#include "FateRoute.h"
#include "Fates.h"
#include "FridaHookHandler.h"
#include "game/Offsets.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

// ADR-046 decision 1, ADR-049: the two detours
// that make the engine roll what the server rolled, one for the species
// and one for the
// outfit, on the outfit-array resolver, not on InitOutfitItems:
// on 1.6.1170 the load-time outfit roll never passes InitOutfitItems
// (16072); InitLeveledItems rolls both outfits through the outfit-array
// resolver 16155 at the inventory's init, and 16072 is the late path from
// the outfit equipper. Every engine prototype below is a static read of
// 1.6.1170 (the ids from the Address Library)
// or CommonLibSSE-NG's own declaration, cited where
// it is used: none is written from memory.
//
// The leveled detour's observations:
//   1. 14374 runs once per placement inside InitItemImpl at the cell's load
//      and never at 3D load (the pin stays on 14752); a placed leveled item
//      (a REFR whose XLIB names an LVLI) is rolled through 14752 once per
//      session at its first load, its list the LVLI (ADR-049's item route,
//      FateRoute.h);
//   2. 14752's out array holds exactly one NPC_ after the engine's own roll
//      (the detour's out shape: one CALCED_OBJECT, count 1).
// Measured as well: every load is a fresh engine roll (an earlier
// persistence guess did not hold), so the pin applies at every load and a
// fate that arrives late goes through rerollActor or redressActor.
//
// The outfit detour's expected chain per fresh actor,
// unconfirmed until a trace shows it on a
// seat: InitInventoryIfRequired
// (16038) from InitItemImpl (19507); RemoveOutfitItems(nullptr) (19690)
// returning to 16038+0xb4, which strips every outfit-tagged entry before the
// roll; InitLeveledItems (16129); 16155 once per non-null outfit with
// its CalculateCurrentFormList (14751) calls returning to 16155+0xca; then
// the outfit equipper (418622) at the biped init with HasOutfitItems true
// and no InitOutfitItems (16072). Falsifiers: a 16155 return outside 16129
// and 16072; a 14751 return into 16155 with no 16155 entry on the thread;
// tagged entries surviving a 19690 from 16038. Until the switch is on
// (setActorFateEnabled, off by default) both detours pass every call
// through.
//
// Declared gap: the sleep outfit. 16129's second 16155 call, for TESNPC::
// sleepOutfit, falls through to the engine's roll, so a fated actor sleeps
// in the engine's picks (the server's record carries no sleep list). Open
// question: AddWornOutfit (19692) counted zero across 65 418622 calls in the
// lab read while the actors came out dressed; what wears the outfit when it
// stays zero is the trace's EquipObject (38894) question, and the redress
// native's AddWornOutfit call stands on CommonLib's SetDefaultOutfit
// sequence (src/RE/A/Actor.cpp:1016-1029) until it is answered.
namespace {
// (a) 14752 (assumed name: the per-reference roll wrapper), `(RE::
// TESLeveledList* a_list, RE::TESObjectREFR* a_ref, RE::BSScrapArray<RE::
// CALCED_OBJECT>* a_out)`, 14374's one call for the LVLN pick at InitItemImpl
// (step 1): it reads the reference's
// LevCreaModifier, floors the level and calls CalculateCurrentFormList(a_list,
// level, 1, *a_out, arg5, false) (CommonLibSSE-NG include/RE/T/
// TESLeveledList.h:65). Its caller reads a_out, not a return value: no pick,
// or a pick that is not an NPC_, deletes the placement; a pick is cloned,
// tagged ExtraLeveledCreature and swapped in as the base (steps 2 to 6). The
// detour is typed with a word-sized return so a pass-through hands the caller
// the original's rax whatever the true return type is; the fated path returns
// 0. The original's return type is unknown.
using LeveledRollFn =
  std::uintptr_t (*)(RE::TESLeveledList* list, RE::TESObjectREFR* ref,
                     RE::BSScrapArray<RE::CALCED_OBJECT>* out);
LeveledRollFn g_leveledRollOriginal = nullptr;

// For a fated reference the engine's roll is replaced by the server's: a_out
// is emptied and the server's NPC_ (for a placed leveled item, the server's
// item, ADR-049) written as its one CALCED_OBJECT (include/
// RE/T/TESLeveledList.h:27-37: form, count, two pads and the engine's empty
// container extra, FatePick.h), through CommonLib's own BSScrapArray API:
// BSTArray::clear (include/RE/B/BSTArray.h:518), emplace_back (:544-553,
// value-initializing the element), the alias BSScrapArray (:652), the scrap
// allocator (:285-371, whose allocate takes the calling thread's scrap heap
// when the array has none yet, src/RE/B/BSTArray.cpp:14-26) so the caller's
// own destructor frees what the detour grew (assuming the caller's array
// is fresh and the engine's BSScrapArray matches the header's 0x18 allocator
// plus the size word). A fate of none leaves a_out empty: the engine deletes
// the placement (step 1), consistent with the server holding no actor there;
// an item's fate of none leaves the engine's roll alone (the server sends
// none). A base this game cannot find is a load-order mismatch, not a roll:
// the warn names it and the engine's own roll stands.
std::uintptr_t LeveledRollReplacement(RE::TESLeveledList* list,
                                      RE::TESObjectREFR* ref,
                                      RE::BSScrapArray<RE::CALCED_OBJECT>* out)
{
  Fates::Fate fate;
  // TESForm::formID (include/RE/T/TESForm.h:354); a new copy of an armed
  // base takes its armed fate here (ADR-050 decision 3, Fates::BindArmed)
  if (!Fates::Enabled() || !ref || !out) {
    return g_leveledRollOriginal(list, ref, out);
  }
  if (!Fates::Get(ref->formID, fate) &&
      !(Fates::BindArmed(ref) && Fates::Get(ref->formID, fate))) {
    return g_leveledRollOriginal(list, ref, out);
  }
  // ADR-049: the route by the fate's base and what the engine handed the
  // roll (FateRoute.h). LookupByID<T> is As<T> on the form (include/RE/T/
  // TESForm.h:223-227), TESNPC::FORMTYPE = FormType::NPC (include/RE/T/
  // TESNPC.h:42); a TESLevItem is a TESLeveledList at 0x30 (include/RE/T/
  // TESLevItem.h:9-11), found from the list by the engine's RTTI
  // (skyrim_cast, include/RE/RTTI.h:226)
  RE::TESForm* base =
    fate.baseId != 0 ? RE::TESForm::LookupByID(fate.baseId) : nullptr;
  RE::TESNPC* npc = base ? base->As<RE::TESNPC>() : nullptr;
  RE::TESBoundObject* bound = base ? base->As<RE::TESBoundObject>() : nullptr;
  FateRoute::Facts facts;
  facts.baseId = fate.baseId;
  facts.baseIsNpc = npc != nullptr;
  facts.baseIsBound = bound != nullptr;
  facts.refIsActor = ref->As<RE::Actor>() != nullptr;
  facts.listIsItemList = list && skyrim_cast<RE::TESLevItem*>(list) != nullptr;
  switch (FateRoute::Route(facts)) {
    case FateRoute::Pin::Npc:
      out->clear();
      FatePick::Append(*out, npc, 1);
      logger::info("[verb:npc-fate] pinned {:x} to {:x}", ref->formID,
                   npc->formID);
      return 0;
    case FateRoute::Pin::None:
      out->clear();
      logger::info("[verb:npc-fate] pinned {:x} to none: the placement is "
                   "the engine's to delete",
                   ref->formID);
      return 0;
    case FateRoute::Pin::Item:
      // one of the server's item, the roll's one row (the server rolls only
      // a list whose every roll gives one item of a count of one); the item
      // caller, the placed reference's inventory init from InitItemImpl
      // (19507), takes the row as the reference's base as the actor's
      // caller takes its NPC_ pick (assumed: a static read, unconfirmed by
      // a trace)
      out->clear();
      FatePick::Append(*out, bound, 1);
      logger::info("[verb:npc-fate] pinned placed leveled item {:x} to {:x}",
                   ref->formID, bound->formID);
      return 0;
    case FateRoute::Pin::Mismatch:
      logger::warn("[verb:npc-fate] fate for {:x} names {:x}, no {} in this "
                   "game: the engine's roll stands",
                   ref->formID, fate.baseId,
                   facts.listIsItemList && !facts.refIsActor ? "item"
                                                             : "NPC_");
      return g_leveledRollOriginal(list, ref, out);
    case FateRoute::Pin::Pass:
    default:
      return g_leveledRollOriginal(list, ref, out);
  }
}

// (c) 16155, the outfit-array resolver (unnamed in
// CommonLibSSE-NG): `bool (RE::
// BSTArray<RE::TESForm*>* a_items, OutfitInitCtx* a_ctx)`, rcx the outfit's
// item array (BGSOutfit::outfitItems, include/RE/B/BGSOutfit.h:43, a
// BSTArray<TESForm*>, include/RE/B/BSTArray.h:373-377), rdx the context its
// two callers build on their stack; it returns MOV EAX,1, hence the
// bool. Called by InventoryChanges::InitLeveledItems (16129, CommonLib's
// binding src/RE/I/InventoryChanges.cpp:140-145) once for the base's
// defaultOutfit and once for its sleepOutfit at the inventory's init, and by
// InventoryChanges::InitOutfitItems (16072, :147-152), the late path from
// the outfit equipper 418622. Per item it rolls an LVLI through
// CalculateCurrentFormList and tags the picks, or adds a plain form tagged,
// a form whose entry already carries this outfit's tag skipped. For a
// fated owner and its default outfit the detour answers the server's worn
// list through the engine's own tag setter and entry adder and returns true
// without touching a_items; the one site covers the load (16129), every
// later InitInventoryIfRequired (which strips the tags first) and the
// late re-dress (16072 from 418622): idempotent by construction.
struct OutfitInitCtx
{
  RE::BGSOutfit* outfit;         // 00, [RBP-0x31] in 16129
  RE::InventoryChanges* changes; // 08, [RBP-0x29]: this, the InventoryChanges
  std::uint16_t level;           // 10, [RBP-0x21]: the NPC's level, u16
};
// the layout {BGSOutfit* outfit; InventoryChanges* changes; uint16 level},
// read from both callers' stores and 16155's reads
static_assert(offsetof(OutfitInitCtx, outfit) == 0x0);
static_assert(offsetof(OutfitInitCtx, changes) == 0x8);
static_assert(offsetof(OutfitInitCtx, level) == 0x10);

using OutfitResolveFn = bool (*)(RE::BSTArray<RE::TESForm*>* items,
                                 OutfitInitCtx* ctx);
OutfitResolveFn g_outfitResolveOriginal = nullptr;

// 11647, the engine's ExtraOutfitItem setter (read statically):
// `(RE::ExtraDataList* a_list, RE::BGSOutfit* a_outfit)`;
// under the list's lock at +0x18 it finds the list's ExtraOutfitItem and
// writes the outfit's id into it, or allocates one (0x18 bytes) on
// VTABLE_ExtraOutfitItem with the id at +0x10 and adds it to the list. Taken
// over the hand-written insert this file carried, since every byte it
// touches is the fork's own list layout (CreateExtraList below) and the
// call's two arguments are confirmed. RE this: its return (called as void,
// the value unread).
using SetOutfitItemTagFn = void (*)(RE::ExtraDataList* list,
                                    RE::BGSOutfit* outfit);

// 16053, the entry adder 16155 and 16128 add through (assumed):
// `(RE::InventoryChanges* a_this, RE::TESForm* a_form,
// RE::ExtraDataList* a_list, std::int32_t a_count, RE::TESObjectREFR*
// a_fromRefr)`, a_fromRefr nullptr at this site, the list the entry's from
// here. It is the engine's own call inside the init; TESObjectREFR::
// AddObjectToContainer (vfunc 0x5A, include/RE/T/TESObjectREFR.h:286) is the
// CommonLib-named fallback but may raise container events mid-init
// (assumed). Its return is called as void, the value unread.
using AddEntryWithListFn = void (*)(RE::InventoryChanges* changes,
                                    RE::TESForm* form, RE::ExtraDataList* list,
                                    std::int32_t count,
                                    RE::TESObjectREFR* fromRefr);

// A fresh, empty ExtraDataList the way this plugin's AddItemEx makes one for
// AddObjectToContainer (PapyrusTESModPlatform.cpp:597-624, the fork's
// idiom): CommonLibSSE-NG declares ExtraDataList() (include/RE/E/
// ExtraDataList.h:136) and the pin's sources do not define it (8.4's "if the
// pin defines it": it does not), and under ENABLE_SKYRIM_AE the type carries
// no lock member (:207-209: the lock sits at 0x18 on AE .629 and later,
// reached through GetLock(), :202), so the engine's size is the fork's
// constant: BaseExtraList's data and presence pointers (:18-38) and the
// lock, all zeroed (a zero BSReadWriteLock is unlocked, include/RE/B/
// BSAtomic.h:70), 0x20 in all, the engine's own Allocate size at this site.
// The presence bitfield (0x18 bytes, :21-28) is allocated and zeroed
// as the idiom does; the tag is the engine's to add (11647).
RE::ExtraDataList* CreateExtraList()
{
  constexpr size_t kBaseExtraListSizeMax = 24;
  constexpr size_t kSpinLockSizeMax = 8;
  constexpr size_t kExtraListSize = kBaseExtraListSizeMax + kSpinLockSizeMax;
  auto* memory = static_cast<uint8_t*>(RE::malloc(kExtraListSize));
  if (!memory) {
    return nullptr;
  }
  auto* presence = RE::malloc<RE::BaseExtraList::PresenceBitfield>();
  if (!presence) {
    // include/RE/M/MemoryManager.h:187
    RE::free(memory);
    return nullptr;
  }
  std::memset(memory, 0, kExtraListSize);
  std::memset(presence, 0, sizeof(*presence));
  auto* list = reinterpret_cast<RE::ExtraDataList*>(memory);
  list->_extraData.GetPresence() = presence;
  return list;
}

// The engine's own skip at this site (16133 finds the
// owner's entry for the form, 15988 asks it for an ExtraOutfitItem, 15989
// reads that tag's id; a pick whose entry already carries this outfit's tag
// is not added again), done through CommonLibSSE-NG's names instead of those
// three assumed ids: InventoryChanges::entryList (include/RE/I/
// InventoryChanges.h:63), InventoryEntryData::object and extraLists
// (include/RE/I/InventoryEntryData.h:59-60), BSSimpleList's range iteration
// (include/RE/B/BSTList.h:9, :170, :225-228; the fork's shape at
// PapyrusTESModPlatform.cpp:1142-1144 and EventHandler.cpp:2345-2346),
// ExtraDataList::GetByType<T> (include/RE/E/ExtraDataList.h:152-155),
// ExtraOutfitItem::id (include/RE/E/ExtraOutfitItem.h:20). It is what keeps
// 16129's second call (a sleepOutfit that is the same form as the
// defaultOutfit) from dressing twice.
bool CarriesOutfitTag(RE::InventoryChanges* changes, RE::TESBoundObject* form,
                      RE::FormID outfitId)
{
  if (!changes->entryList) {
    return false;
  }
  for (auto* entry : *changes->entryList) {
    if (!entry || entry->object != form || !entry->extraLists) {
      continue;
    }
    for (auto* list : *entry->extraLists) {
      const auto* tag =
        list ? list->GetByType<RE::ExtraOutfitItem>() : nullptr;
      if (tag && tag->id == outfitId) {
        return true;
      }
    }
  }
  return false;
}

// What the copy holds already, by base id: the base's fixed (non-leveled)
// CNTO rows the engine keeps without a changes entry (TESContainer::
// ForEachContainerObject, include/RE/T/TESContainer.h:44; the owner's base
// is a TESNPC, a TESContainer) and the changes made so far
// (InventoryChanges::entryList, include/RE/I/InventoryChanges.h:63; the
// entry's countDelta, include/RE/I/InventoryEntryData.h:61). The two
// writers of a fate's rows (the outfit detour's AddWornTagged and the
// container detour) take from it, so a row lands once.
std::unordered_map<std::uint32_t, std::int64_t> HeldCounts(
  RE::InventoryChanges* changes)
{
  std::unordered_map<std::uint32_t, std::int64_t> held;
  if (!changes) {
    return held;
  }
  if (changes->owner) {
    if (auto* base = changes->owner->GetBaseObject()) {
      if (auto* container = base->As<RE::TESContainer>()) {
        container->ForEachContainerObject([&](RE::ContainerObject& co) {
          if (co.obj && !co.obj->Is(RE::FormType::LeveledItem)) {
            held[co.obj->formID] += co.count;
          }
          return RE::BSContainer::ForEachResult::kContinue;
        });
      }
    }
  }
  if (changes->entryList) {
    for (auto* entry : *changes->entryList) {
      if (entry && entry->object) {
        held[entry->object->formID] += entry->countDelta;
      }
    }
  }
  return held;
}

// A worn weapon of the fate the copy holds already, taken from `held` when
// it does (before, both writers wrote
// every worn weapon, so each fated copy with an outfit held its server
// weapon twice, and the late redress's reconcile took the spare off the
// live copy while its AI equipped the weapon, a draugr 380bb: "dressed ...
// 3 of 3 tagged", "armed ... 1 of
// the server's weapons", then "3 worn, 1 removed, 2 kept, 0 added").
// TESForm::IsWeapon, include/RE/T/TESForm.h:347.
bool TakeHeldWeapon(std::unordered_map<std::uint32_t, std::int64_t>& held,
                    const RE::TESForm& form)
{
  if (!form.IsWeapon()) {
    return false;
  }
  const auto it = held.find(form.formID);
  if (it == held.end() || it->second <= 0) {
    return false;
  }
  --it->second;
  return true;
}

bool OutfitResolveReplacement(RE::BSTArray<RE::TESForm*>* items,
                              OutfitInitCtx* ctx)
{
  if (!Fates::Enabled() || !ctx || !ctx->outfit || !ctx->changes) {
    return g_outfitResolveOriginal(items, ctx);
  }
  // InventoryChanges::owner (include/RE/I/InventoryChanges.h:64); the outfit
  // must be the owner's base's defaultOutfit: TESForm::As<T> (include/RE/T/
  // TESForm.h:257), Actor::GetActorBase (include/RE/A/Actor.h:524, the base
  // object As<TESNPC>, src/RE/A/Actor.cpp:256-260), TESNPC::defaultOutfit
  // (include/RE/T/TESNPC.h:281). The sleepOutfit call (:282), a container
  // owner and an unfated actor fall through to the engine's roll; the outfit
  // test comes before the table's lock so the common case costs no lock.
  RE::TESObjectREFR* owner = ctx->changes->owner;
  auto* actor = owner ? owner->As<RE::Actor>() : nullptr;
  auto* npc = actor ? actor->GetActorBase() : nullptr;
  if (!npc || npc->defaultOutfit != ctx->outfit) {
    return g_outfitResolveOriginal(items, ctx);
  }
  Fates::Fate fate;
  // TESForm::formID (include/RE/T/TESForm.h:354); a new copy of an armed
  // base takes its armed fate here (ADR-050 decision 3, Fates::BindArmed)
  if (!Fates::Get(owner->formID, fate) &&
      !(Fates::BindArmed(owner) && Fates::Get(owner->formID, fate))) {
    return g_outfitResolveOriginal(items, ctx);
  }
  const auto dressed =
    Fates::AddWornTagged(ctx->changes, ctx->outfit, fate, owner->formID);
  logger::info("[verb:npc-fate] dressed {:x} from the server's roll inside "
               "the outfit roll: {} of {} tagged for outfit {:x} (npc level "
               "{}, {} already tagged, {} worn weapon(s) held already, the "
               "engine's outfit roll skipped)",
               owner->formID, dressed.added, fate.worn.size(),
               ctx->outfit->formID, ctx->level, dressed.carried, dressed.held);
  return true;
}
}

Fates::Dressing Fates::AddWornTagged(RE::InventoryChanges* changes,
                                     RE::BGSOutfit* outfit, const Fate& fate,
                                     uint32_t ownerId)
{
  Dressing result;
  if (!changes || !outfit) {
    return result;
  }
  REL::Relocation<SetOutfitItemTagFn> setTag{
    Offsets::Fate::SetOutfitItemTag
  };
  REL::Relocation<AddEntryWithListFn> addEntry{
    Offsets::Fate::AddEntryWithList
  };
  // a worn weapon the copy holds already is not added again (TakeHeldWeapon):
  // the container detour writes the fate's worn weapons too, and whichever
  // of the two runs second finds it held
  auto held = HeldCounts(changes);
  for (const auto wornId : fate.worn) {
    // an inventory entry needs a bound object (InventoryEntryData::object,
    // include/RE/I/InventoryEntryData.h:59; AddObjectToContainer's first
    // argument, include/RE/T/TESObjectREFR.h:286); LookupByID<TESBoundObject>
    // is As<TESBoundObject> on the form (include/RE/T/TESForm.h:223-227)
    auto* bound = RE::TESForm::LookupByID<RE::TESBoundObject>(wornId);
    if (!bound) {
      logger::warn("[verb:npc-fate] worn item {:x} for {:x} is no bound "
                   "object in this game, skipped",
                   wornId, ownerId);
      continue;
    }
    if (CarriesOutfitTag(changes, bound, outfit->formID)) {
      // the tagged entry is in `held` too: it answers for this worn item
      (void)TakeHeldWeapon(held, *bound);
      ++result.carried;
      continue;
    }
    if (TakeHeldWeapon(held, *bound)) {
      ++result.held;
      continue;
    }
    auto* list = CreateExtraList();
    if (!list) {
      logger::warn("[verb:npc-fate] no memory for {:x}'s outfit tag, the "
                   "rest of the list skipped",
                   ownerId);
      break;
    }
    // the engine's tag (11647), then the engine's add (16053): one entry,
    // count 1, no source reference; the list is the entry's from here
    setTag(list, outfit);
    addEntry(changes, bound, list, 1, nullptr);
    ++result.added;
  }
  return result;
}

// (d) 16128, the container-path adder (its callers
// and arguments read statically, unnamed in CommonLibSSE-NG): `void (RE::
// InventoryChanges* changes, RE::BSScrapArray<RE::CALCED_OBJECT>* picks,
// std::uint32_t ordinal, RE::BGSOutfit* outfit)`, called by InitLeveledItems
// 16129 with outfit null for each CNTO leveled entry's roll (the rows the
// per-entry roll 14751 wrote, which carries no owner) and by 16155 with the
// init's outfit (OutfitResolveReplacement's path, left alone here). The
// engine's own dresser (418622) equips the best weapon by score over the
// base's and the added entries, so a server weapon merely added competes
// with the engine's roll and loses to a better one (once, the engine's
// steel sword over the server's iron mace): the robust shape makes the
// inventory the server's here. For a fated owner on the container path the
// WEAP rows (the base's weapon list, LItemBanditWeapon1H for a bandit)
// are dropped and the fate's worn WEAP forms written in their
// place (count 1, the pads written as the 14752 detour does), once per init
// pass (the first ordinal arms, later ones only drop); then the original
// runs and tags them as the engine would (the ordinal, the count, the entry,
// the change flag). And
// every row of a fated owner is the server's: the engine's picks are dropped
// whole, weapons and loot alike, and the fate's inventory rows are written at
// the arming entry, each less what the copy already holds (the base's fixed
// CNTO rows the engine keeps without a changes entry, and the changes
// already made), so a row lands once. Re-asked at every re-init (the first
// InitItemImpl, the attach's ResetInventory, SetOutfit), idempotent like
// 16155's, the copy left equal to the
// record.
using ContainerAddFn = void (*)(RE::InventoryChanges* changes,
                                RE::BSScrapArray<RE::CALCED_OBJECT>* picks,
                                std::uint32_t ordinal, RE::BGSOutfit* outfit);
ContainerAddFn g_containerAddOriginal = nullptr;

// the owner armed in the current init pass and at which ordinal (the pass
// runs on one thread, its ordinals rising)
thread_local std::uint32_t t_armedOwner = 0;
thread_local std::uint32_t t_armedOrdinal = 0;

// the innermost arm witness open on this thread (Fates::ArmWitness)
static thread_local Fates::ArmWitness* t_armWitness = nullptr;

void ContainerAddReplacement(RE::InventoryChanges* changes,
                             RE::BSScrapArray<RE::CALCED_OBJECT>* picks,
                             std::uint32_t ordinal, RE::BGSOutfit* outfit)
{
  Fates::Fate fate;
  // InventoryChanges::owner (include/RE/I/InventoryChanges.h:64); a new copy
  // of an armed base takes its armed fate here (Fates::BindArmed)
  if (outfit || !Fates::Enabled() || !changes || !picks || !changes->owner) {
    return g_containerAddOriginal(changes, picks, ordinal, outfit);
  }
  if (!Fates::Get(changes->owner->formID, fate) &&
      !(Fates::BindArmed(changes->owner) &&
        Fates::Get(changes->owner->formID, fate))) {
    return g_containerAddOriginal(changes, picks, ordinal, outfit);
  }
  // for a fated owner the
  // engine's container roll is dropped whole, weapons and loot alike, and
  // the record's own rows are written at the arming entry beside the fate's
  // worn weapons: the copy's inventory is the server's record, so its loot
  // window lists what a take can move. Before 1c the weapons alone were
  // the server's and the rest stayed the engine's (the longbow's leak).
  const auto ownerId = changes->owner->formID;
  const bool arm = !(t_armedOwner == ownerId && ordinal > t_armedOrdinal);
  std::size_t dropped = 0;
  std::size_t droppedWeapons = 0;
  for (const auto& row : *picks) {
    ++dropped;
    // TESForm::IsWeapon (include/RE/T/TESForm.h:347)
    if (row.form && row.form->IsWeapon()) {
      ++droppedWeapons;
    }
  }
  picks->clear();
  std::size_t written = 0;
  std::size_t rows = 0;
  std::size_t heldWeapons = 0;
  if (arm) {
    // the record's rows, each less what the copy holds already (HeldCounts:
    // the base's fixed CNTO rows and the changes made so far), so a
    // reconciled or re-rolled copy gets no second copy, and the worn
    // weapons the same way: the
    // outfit detour, which runs first in one init (its "dressed" line comes
    // before this "armed" one), adds every worn form, weapons included, and
    // a weapon it added is not written again here
    auto held = HeldCounts(changes);
    for (const auto id : fate.worn) {
      auto* weapon = RE::TESForm::LookupByID<RE::TESObjectWEAP>(id);
      if (!weapon) {
        continue;
      }
      if (TakeHeldWeapon(held, *weapon)) {
        ++heldWeapons;
        continue;
      }
      FatePick::Append(*picks, weapon, 1);
      ++written;
    }
    // the inventory rows next, from what the worn weapons left in `held`
    // (a worn weapon the copy held answers for its worn copy, so an
    // inventory row of the same weapon still lands)
    for (const auto& [baseId, count] : fate.inv) {
      auto* bound = RE::TESForm::LookupByID<RE::TESBoundObject>(baseId);
      if (!bound || count == 0) {
        continue;
      }
      const auto it = held.find(baseId);
      const std::int64_t have = it == held.end() ? 0 : it->second;
      const std::int64_t missing = static_cast<std::int64_t>(count) - have;
      if (missing <= 0) {
        continue;
      }
      FatePick::Append(*picks, bound, missing);
      ++rows;
    }
    t_armedOwner = ownerId;
    t_armedOrdinal = ordinal;
    logger::info("[verb:npc-fate] armed {:x} from the server's roll at entry "
                 "{}: {} engine pick(s) dropped ({} weapon(s)), {} of the "
                 "server's weapons and {} inventory row(s) written, {} worn "
                 "weapon(s) held already",
                 ownerId, ordinal, dropped, droppedWeapons, written, rows,
                 heldWeapons);
    Fates::ArmWitness::Note(ownerId);
  } else {
    logger::debug("[verb:npc-fate] {:x}'s entry {}: {} engine pick(s) "
                  "dropped, the record's rows written at entry {}",
                  ownerId, ordinal, dropped, t_armedOrdinal);
  }
  return g_containerAddOriginal(changes, picks, ordinal, outfit);
}

Fates::ArmWitness::ArmWitness(uint32_t ownerId)
  : owner(ownerId)
  , outer(t_armWitness)
{
  t_armWitness = this;
}

Fates::ArmWitness::~ArmWitness()
{
  t_armWitness = outer;
}

void Fates::ArmWitness::Note(uint32_t ownerId)
{
  for (auto* w = t_armWitness; w; w = w->outer) {
    if (w->owner == ownerId) {
      ++w->arms;
    }
  }
}

void Fates::InstallHooks()
{
  if (!REL::Module::IsAE()) {
    return;
  }
  auto* handler = Frida::HookHandler::GetSingleton();
  const bool roll =
    handler->Replace(Offsets::Hooks::LeveledRoll.address(),
                     reinterpret_cast<void*>(&LeveledRollReplacement),
                     reinterpret_cast<void**>(&g_leveledRollOriginal));
  const bool outfit =
    handler->Replace(Offsets::Hooks::OutfitResolve.address(),
                     reinterpret_cast<void*>(&OutfitResolveReplacement),
                     reinterpret_cast<void**>(&g_outfitResolveOriginal));
  const bool container =
    handler->Replace(Offsets::Hooks::ContainerAdd.address(),
                     reinterpret_cast<void*>(&ContainerAddReplacement),
                     reinterpret_cast<void**>(&g_containerAddOriginal));
  logger::info("[verb:npc-fate] detours installed, inert until "
               "setActorFateEnabled(true): leveled roll {}, outfit resolve "
               "{}, container add {}",
               roll, outfit, container);
}
