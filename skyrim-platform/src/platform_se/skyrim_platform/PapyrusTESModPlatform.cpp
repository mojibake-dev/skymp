#include "PapyrusTESModPlatform.h"
#include "ActingScope.h"
#include "CallNativeApi.h"
#include "ChangeForm.h"
#include "ConsoleApi.h"
#include "ExceptionPrinter.h"
#include "FridaHooks.h"
#include "GraphState.h"
#include "ItemMenuRefresh.h"
#include "JailEscape.h"
#include "NullPointerException.h"
#include "QuestCause.h"
#include "ScriptNatives.h"
#include "ScriptState.h"
#include "TrapFamily.h"

#include <RE/B/BGSArtObject.h>
#include <RE/B/BGSLocation.h>
#include <RE/B/BGSStoryEventManager.h>
#include <RE/B/BSPointerHandle.h>
#include <RE/C/Calendar.h>
#include <RE/E/ExtraHotkey.h>
#include <RE/E/ExtraOwnership.h>
#include <RE/E/ExtraTeleport.h>
#include <RE/I/InventoryChanges.h>
#include <RE/I/InventoryEntryData.h>
#include <RE/M/MagicFavorites.h>
#include <RE/M/ModelReferenceEffect.h>
#include <RE/N/NiPoint3.h>
#include <RE/P/ProcessLists.h>
#include <RE/P/Projectile.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESGlobal.h>
#include <REL/Relocation.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <fmt/format.h>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

extern CallNativeApi::NativeCallRequirements g_nativeCallRequirements;

namespace TESModPlatform {
bool papyrusUpdateAllowed = false;
bool vmCallAllowed = true;
std::atomic<bool> moveRefrBlocked = false;
std::function<void(IVM* vm, StackID stackId)> onPapyrusUpdate = nullptr;
std::atomic<uint64_t> numPapyrusUpdates = 0;
struct
{
  std::unordered_map<uint32_t, int> weapDrawnMode;
  std::recursive_mutex m;
} share;
std::atomic<bool> papyrusEventsBlocked;
// the player's own game applies no drink
// of its own while skymp5-client says so
std::atomic<bool> potionEffectsBlocked;

struct
{
  // index is formID-0xff000000
  std::vector<std::shared_ptr<RE::BSTArray<RE::TintMask*>>> actorsTints;
  std::recursive_mutex m;
} share2;

namespace {
template <class T>
[[nodiscard]] T* CreateForm()
{
  auto form = RE::IFormFactory::GetConcreteFormFactoryByType<T>()->Create();
  return form ? form->As<T>() : nullptr;
}

RE::BSTArray<RE::TintMask*> Clone(const RE::BSTArray<RE::TintMask*>& original)
{
  RE::BSTArray<RE::TintMask*> res;
  for (auto& tint : original) {
    res.push_back(nullptr);
    res.back() = RE::malloc<RE::TintMask>(sizeof(::TintMask));
    memcpy(res.back(), tint, sizeof(::TintMask));
  }
  return res;
}
}

class FunctionArguments : public RE::BSScript::IFunctionArguments
{
public:
  bool operator()(RE::BSScrapArray<Variable>& a_dst) const override
  {
    a_dst.resize(12);
    for (int i = 0; i < 12; i++) {
      a_dst[i].SetSInt(100 + i);
    }
    return true;
  }
};

class StackCallbackFunctor : public RE::BSScript::IStackCallbackFunctor
{
public:
  void operator()(Variable a_result) override { return; }
  bool CanSave() const override { return false; }
  void SetObject(
    const RE::BSTSmartPointer<RE::BSScript::Object>& a_object) override
  {
    return;
  };
};

// This class has been added as an issue 52 workaround
class LoadGameEvent : public RE::BSTEventSink<RE::TESLoadGameEvent>
{
public:
  LoadGameEvent()
  {
    auto holder = RE::ScriptEventSourceHolder::GetSingleton();
    if (!holder) {
      throw NullPointerException("holder");
    }

    holder->AddEventSink(this);
  }

private:
  RE::BSEventNotifyControl ProcessEvent(
    const RE::TESLoadGameEvent* event_,
    RE::BSTEventSource<RE::TESLoadGameEvent>* eventSource) override
  {
    vmCallAllowed = true;
    // ADR-068 rung 3: the lifecycle events served before a load name
    // the old world's references (ScriptState.h's seen set)
    ScriptState::Seen::Clear();
    // a firing window names the old world's triggers too
    // (TrapFamily.h, Firing); no exception leaves this sink
    try {
      TrapFamily::Firing::Clear();
    } catch (...) {
    }
    // ADR-068 rung 5: the acting scope's stack ids and requests name
    // the old world's stacks and stages (ActingScope.h)
    try {
      ActingScope::Clear();
    } catch (...) {
    }
    // and the cause's joined stacks (QuestCause.h); its marks and arms, keyed
    // by form ids, expire on their own, so a load's own lifecycle calls
    // keep the roots they marked whichever comes first
    try {
      QuestCause::ClearStacks();
    } catch (...) {
    }
    // and the seam's own (ScriptNatives.h): its effect helpers, whose
    // ids name the old world's references
    try {
      ScriptNatives::ClearAtLoad();
    } catch (...) {
    }
    return RE::BSEventNotifyControl::kContinue;
  }
};
}

int32_t TESModPlatform::Add(IVM* vm, StackID stackId, RE::StaticFunctionTag*,
                            int32_t, int32_t, int32_t, int32_t, int32_t,
                            int32_t, int32_t, int32_t, int32_t, int32_t,
                            int32_t, int32_t)
{
  if (!papyrusUpdateAllowed)
    return 0;
  papyrusUpdateAllowed = false;

  try {
    ++numPapyrusUpdates;
    if (!onPapyrusUpdate) {
      throw NullPointerException("onPapyrusUpdate");
    }
    onPapyrusUpdate(vm, stackId);

  } catch (std::exception& e) {
    if (auto console = RE::ConsoleLog::GetSingleton()) {
      console->Print("Papyrus context exception: %s", e.what());
    }
  }

  vmCallAllowed = true;

  return 0;
}

void TESModPlatform::MoveRefrToPosition(
  IVM* vm, StackID stackId, RE::StaticFunctionTag*, RE::TESObjectREFR* refr,
  RE::TESObjectCELL* cell, RE::TESWorldSpace* world, float posX, float posY,
  float posZ, float rotX, float rotY, float rotZ)
{
  if (!refr || (!cell && !world) || moveRefrBlocked) {
    return;
  }

  auto handle = Offsets::GetInvalidRefHandle();
  RE::NiPoint3 pos = { posX, posY, posZ }, rot = { rotX, rotY, rotZ };
  refr->MoveTo_Impl(handle, cell, world, pos, rot);
}

void TESModPlatform::BlockMoveRefrToPosition(bool blocked)
{
  moveRefrBlocked = blocked;
}

void TESModPlatform::SetWeaponDrawnMode(IVM* vm, StackID stackId,
                                        RE::StaticFunctionTag*,
                                        RE::Actor* actor,
                                        int32_t weapDrawnMode)
{
  if (!actor || weapDrawnMode < WEAP_DRAWN_MODE_MIN ||
      weapDrawnMode > WEAP_DRAWN_MODE_MAX) {
    return;
  }

  if (g_nativeCallRequirements.gameThrQ) {
    auto formId = actor->formID;
    g_nativeCallRequirements.gameThrQ->AddTask([=](Viet::Void) {
      if (RE::TESForm::LookupByID<RE::Actor>(formId) != actor) {
        return;
      }

      if (!actor->AsActorState()->IsWeaponDrawn() &&
          weapDrawnMode == WEAP_DRAWN_MODE_ALWAYS_TRUE) {
        actor->DrawWeaponMagicHands(true);
      }

      if (actor->AsActorState()->IsWeaponDrawn() &&
          weapDrawnMode == WEAP_DRAWN_MODE_ALWAYS_FALSE) {
        actor->DrawWeaponMagicHands(false);
      }
    });
  }

  std::lock_guard l(share.m);
  share.weapDrawnMode[actor->formID] = weapDrawnMode;
}

int32_t TESModPlatform::GetNthVtableElement(IVM* vm, StackID stackId,
                                            RE::StaticFunctionTag*,
                                            RE::TESForm* pointer,
                                            int32_t pointerOffset,
                                            int32_t elementIndex)
{
  static auto getNthVTableElement = [](void* obj, size_t idx) {
    using VTable = size_t*;
    auto vtable = *(VTable*)obj;
    return vtable[idx];
  };

  if (pointer && elementIndex >= 0) {
    __try {
      return getNthVTableElement(reinterpret_cast<uint8_t*>(pointer) +
                                   pointerOffset,
                                 elementIndex) -
        Offsets::BaseAddress;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
  }
  return -1;
}

bool TESModPlatform::IsPlayerRunningEnabled(IVM* vm, StackID stackId,
                                            RE::StaticFunctionTag*)
{
  if (auto controls = RE::PlayerControls::GetSingleton())
    return controls->data.running;
  return false;
}

RE::BGSColorForm* TESModPlatform::GetSkinColor(IVM* vm, StackID stackId,
                                               RE::StaticFunctionTag*,
                                               RE::TESNPC* base)
{
  auto col = CreateForm<RE::BGSColorForm>();
  if (!col) {
    return nullptr;
  }
  col->color = base->bodyTintColor;
  return col;
}

enum class AiPackagesMode
{
  KeepOriginal,
  ReplaceWithDoNothing
};

static RE::TESNPC* CloneNpc(uint32_t npcId, AiPackagesMode aiPackagesMode)
{
  auto npc = TESModPlatform::CreateForm<RE::TESNPC>();
  if (!npc) {
    return nullptr;
  }

  const auto srcNpc = RE::TESForm::LookupByID<RE::TESNPC>(npcId);
  if (!srcNpc || srcNpc->formType != RE::FormType::NPC) {
    return nullptr;
  }
  auto backup = npc->formID;
  memcpy(npc, srcNpc, sizeof RE::TESNPC);
  npc->formID = backup;

  auto npc_ = npc;
  npc_->numContainerObjects = 0;
  npc_->containerObjects = nullptr;
  npc_->crimeFaction = nullptr;
  npc_->faceNPC = nullptr;
  npc_->actorData.actorBaseFlags.set(RE::ACTOR_BASE_DATA::Flag::kPCLevelMult);
  npc_->actorData.actorBaseFlags.set(RE::ACTOR_BASE_DATA::Flag::kUnique);
  npc_->actorData.actorBaseFlags.set(RE::ACTOR_BASE_DATA::Flag::kSimpleActor);

  switch (aiPackagesMode) {
    case AiPackagesMode::ReplaceWithDoNothing: {
      // Clear AI Packages to prevent idle animations with Furniture
      enum
      {
        DoNothing = 0x654e2,
        DefaultMoveToCustom02IgnoreCombat = 0x6af62
      };
      // ignore combat && no combat alert
      auto doNothing = RE::TESForm::LookupByID<RE::TESPackage>(DoNothing);
      auto flagsSource = RE::TESForm::LookupByID<RE::TESPackage>(
        DefaultMoveToCustom02IgnoreCombat);

      doNothing->packData = flagsSource->packData;
      npc_->aiPackages.packages.clear();
      npc_->aiPackages.packages.push_front(doNothing);
      break;
    }
    case AiPackagesMode::KeepOriginal:
      break;
    default:
      break;
  }

  auto sourceFaceData = npc_->faceData;
  npc_->faceData = new RE::TESNPC::FaceData;
  if (!npc_->faceData) {
    return nullptr;
  }
  *npc_->faceData = *sourceFaceData;

  return npc;
}

template <class VectorT>
static void FillFormsArray(VectorT& leak, std::vector<RE::TESNPC*> cursorStack)
{
  leak.reserve(cursorStack.size());
  for (auto it = cursorStack.begin(); it != cursorStack.end(); ++it) {
    leak.push_back(*it);
  }
}

RE::TESNPC* TESModPlatform::CreateNpc(IVM* vm, StackID stackId,
                                      RE::StaticFunctionTag*)
{
  constexpr uint32_t kAADeleteWhenDoneTestJeremyRegular = 0x0010D13E;
  return CloneNpc(kAADeleteWhenDoneTestJeremyRegular,
                  AiPackagesMode::ReplaceWithDoNothing);
}

RE::TESNPC* TESModPlatform::EvaluateLeveledNpc(
  IVM* vm, StackID stackId, RE::StaticFunctionTag*,
  FixedString commaSeparatedListOfIds)
{
  auto str = std::string(commaSeparatedListOfIds.data());

  thread_local std::unordered_map<std::string, RE::TESNPC*> g_cache;
  auto& cachedNpc = g_cache[str];
  if (cachedNpc) {
    return cachedNpc;
  }

  std::vector<uint32_t> formIds;
  formIds.reserve(10);

  std::istringstream iss(str);
  std::string id;
  while (std::getline(iss, id, ',')) {
    auto formId = static_cast<uint32_t>(atoll(id.data()));
    const auto srcNpc = RE::TESForm::LookupByID<RE::TESNPC>(formId);
    if (!srcNpc || srcNpc->formType != RE::FormType::NPC) {
      return nullptr;
    }
    formIds.push_back(formId);
  }

  std::vector<RE::TESNPC*> cursorStack;
  cursorStack.reserve(10);

  for (auto it = formIds.rbegin(); it != formIds.rend(); ++it) {
    uint32_t formId = *it;
    // TODO: replace with DoNothing for humanoids? and how to determine
    // humanoids in case of leveled?
    auto copiedNpc = CloneNpc(formId, AiPackagesMode::KeepOriginal);
    if (!copiedNpc) {
      return nullptr;
    }

    {
      std::stringstream ss;
      ss << std::hex << "working on " << formId << "\n";
      auto str = ss.str();
      OutputDebugStringA(str.data());
    }

    if (cursorStack.size() > 0) {
      OutputDebugStringA("cursorStack.size() > 0\n");
      str =
        "cursorStack.size() is " + std::to_string(cursorStack.size()) + "\n";
      OutputDebugStringA(str.data());
      for (auto v : cursorStack) {
        std::stringstream ss;
        ss << " - " << v << std::endl;
        str = ss.str();
        OutputDebugStringA(str.data());
      }
      copiedNpc->baseTemplateForm = cursorStack.back();
      // copiedNpc->baseTemplateForm = nullptr;

      // auto leak = new std::vector<RE::TESActorBase *>();
      // leak->reserve(10);
      auto leak = new RE::BSTArray<RE::TESActorBase*>();
      FillFormsArray(*leak, cursorStack);

      // copiedNpc->CopyFromTemplateForms(leak->data());

      auto leak2 = new RE::BSTArray<RE::TESActorBase*>();
      leak2->resize(100, 0);

      // copiedNpc->templateForms = reinterpret_cast<RE::TESForm**>(leak2);

      copiedNpc->CopyFromTemplateForms(
        reinterpret_cast<RE::TESActorBase**>(leak));
    } else {
      OutputDebugStringA("cursorStack.size() == 0\n");
    }
    cursorStack.push_back(copiedNpc);
  }

  if (cursorStack.empty()) {
    return nullptr;
  }

  cachedNpc = cursorStack.back();
  return cachedNpc;
}

void TESModPlatform::SetNpcSex(IVM* vm, StackID stackId,
                               RE::StaticFunctionTag*, RE::TESNPC* npc,
                               int32_t sex)
{
  if (npc) {
    if (sex == 1) {
      npc->actorData.actorBaseFlags.set(RE::ACTOR_BASE_DATA::Flag::kFemale);
    } else {
      npc->actorData.actorBaseFlags.reset(RE::ACTOR_BASE_DATA::Flag::kFemale);
    }
  }
}

void TESModPlatform::SetNpcRace(IVM* vm, StackID stackId,
                                RE::StaticFunctionTag*, RE::TESNPC* npc,
                                RE::TESRace* race)
{
  if (npc && race) {
    npc->race = race;
  }
}

void TESModPlatform::SetNpcSkinColor(IVM* vm, StackID stackId,
                                     RE::StaticFunctionTag*, RE::TESNPC* npc,
                                     int32_t color)
{
  if (!npc) {
    return;
  }
  npc->bodyTintColor.red = COLOR_RED(color);
  npc->bodyTintColor.green = COLOR_GREEN(color);
  npc->bodyTintColor.blue = COLOR_BLUE(color);
}

void TESModPlatform::SetNpcHairColor(IVM* vm, StackID stackId,
                                     RE::StaticFunctionTag*, RE::TESNPC* npc,
                                     int32_t color)
{
  auto colorForm = CreateForm<RE::BGSColorForm>();
  colorForm->color.red = COLOR_RED(color);
  colorForm->color.green = COLOR_GREEN(color);
  colorForm->color.blue = COLOR_BLUE(color);

  npc->SetHairColor(colorForm);
}

void TESModPlatform::ResizeHeadpartsArray(IVM* vm, StackID stackId,
                                          RE::StaticFunctionTag*,
                                          RE::TESNPC* npc, int8_t newSize)
{
  if (!npc)
    return;
  if (newSize <= 0) {
    npc->headParts = nullptr;
    npc->numHeadParts = 0;
  } else {
    npc->headParts = new RE::BGSHeadPart*[newSize];
    npc->numHeadParts = newSize;

    for (int8_t i = 0; i < npc->numHeadParts; ++i) {
      npc->headParts[i] = nullptr;
    }
  }
}

void TESModPlatform::ResizeTintsArray(IVM* vm, StackID stackId,
                                      RE::StaticFunctionTag*, int32_t newSize)
{
  auto pc = RE::PlayerCharacter::GetSingleton();
  if (!pc) {
    return;
  }

  auto prevSize = pc->GetTintList()->size();

  if (newSize < 0 || newSize > 1024 || newSize == prevSize) {
    return;
  }

  pc->GetTintList()->resize(newSize);
  for (auto& mask : *pc->GetTintList()) {
    mask = (RE::TintMask*)new ::TintMask;
  }
}

void TESModPlatform::SetFormIdUnsafe(IVM* vm, StackID stackId,
                                     RE::StaticFunctionTag*, RE::TESForm* form,
                                     uint32_t newId)
{
  if (form) {
    form->formID = newId;
  }
}

void TESModPlatform::ClearTintMasks(IVM* vm, StackID stackId,
                                    RE::StaticFunctionTag*,
                                    RE::Actor* targetActor)
{
  if (!targetActor) {
    auto pc = RE::PlayerCharacter::GetSingleton();
    return pc->GetTintList()->clear();
  }

  if (targetActor->formID < 0xff000000) {
    return;
  }
  size_t i = targetActor->formID - 0xff000000;

  std::lock_guard l(share2.m);
  if (share2.actorsTints.size() > i)
    share2.actorsTints[i].reset();
}

void TESModPlatform::PushTintMask(RE::BSScript::IVirtualMachine* vm,
                                  RE::VMStackID stackId,
                                  RE::StaticFunctionTag*,
                                  RE::Actor* targetActor, int32_t type,
                                  uint32_t argb, RE::BSFixedString texturePath)
{
  auto newTm = RE::malloc<::TintMask>();
  if (!newTm)
    return;

  float alpha = COLOR_ALPHA(argb) / 255.f;
  if (alpha > 1.0)
    alpha = 1.f;
  if (alpha < 0.0)
    alpha = 0.f;
  newTm->color.alpha = COLOR_ALPHA(argb);
  newTm->alpha = alpha;
  newTm->color.red = COLOR_RED(argb);
  newTm->color.green = COLOR_GREEN(argb);
  newTm->color.blue = COLOR_BLUE(argb);

  newTm->texture = RE::malloc<RE::TESTexture>();
  if (!newTm->texture)
    return;

  // Not even trying to copy BSFixedString since we do not construct
  // BSFixedString properly
  reinterpret_cast<const char*&>(newTm->texture->textureName) =
    texturePath.c_str();

  newTm->tintType = type;

  if (targetActor == nullptr) {
    auto targetArray = RE::PlayerCharacter::GetSingleton()->GetTintList();
    auto n = targetArray->size();
    targetArray->resize(1 + n);
    if (targetArray->size() == 1 + n) {
      targetArray->back() = (RE::TintMask*)newTm;
    }
    return;
  }

  if (targetActor->formID < 0xff000000)
    return;

  size_t i = targetActor->formID - 0xff000000;
  std::lock_guard l(share2.m);
  share2.actorsTints.resize(std::max(i + 1, share2.actorsTints.size()));

  std::shared_ptr<RE::BSTArray<RE::TintMask*>> tints(
    new RE::BSTArray<RE::TintMask*>);
  if (share2.actorsTints[i]) {
    *tints = Clone(*share2.actorsTints[i]);
  }
  auto n = tints->size();
  tints->resize(1 + n);
  if (tints->size() == 1 + n) {
    tints->back() = (RE::TintMask*)newTm;
  }

  share2.actorsTints[i] = tints;
}

namespace {
thread_local bool g_worn = false;
thread_local bool g_wornLeft = false;
}

void TESModPlatform::PushWornState(IVM* vm, StackID stackId,
                                   RE::StaticFunctionTag*, bool worn,
                                   bool wornLeft)
{
  g_worn = worn;
  g_wornLeft = wornLeft;
}

// the owner the next AddItemEx marks its stack with (an ExtraOwnership, the
// engine's stolen mark: CommonLibSSE-NG include/RE/E/ExtraOwnership.h),
// PushWornState's shape; that call takes it and clears it, whether it adds or
// returns early
namespace {
thread_local RE::TESForm* g_owner = nullptr;
}

void TESModPlatform::PushOwner(IVM* vm, StackID stackId,
                               RE::StaticFunctionTag*, RE::TESForm* owner)
{
  g_owner = owner;
}

namespace {
RE::ExtraDataList* CreateExtraDataList()
{
  constexpr size_t kBaseExtraListSizeMax = 24;
  constexpr size_t kSpinLockSizeMax = 8;
  constexpr size_t kSizeToMakeAllSkyrimEditionsHappy =
    kBaseExtraListSizeMax + kSpinLockSizeMax;

  auto extraListMemory =
    reinterpret_cast<uint8_t*>(RE::malloc(kSizeToMakeAllSkyrimEditionsHappy));

  // SpinLock should enjoy currentThreadId=0 and lock=0
  // Presence we'll be setting later in this function. So I guess we're happy
  // with zeros.
  for (size_t i = 0; i < kSizeToMakeAllSkyrimEditionsHappy; ++i) {
    extraListMemory[i] = 0;
  }

  RE::ExtraDataList* extraList =
    reinterpret_cast<RE::ExtraDataList*>(extraListMemory);

  auto presence = reinterpret_cast<uint8_t*>(RE::malloc(0x18));
  for (int i = 0; i < 0x18; ++i) {
    presence[i] = 0;
  }
  reinterpret_cast<void*&>(extraList->_extraData.GetPresence()) = presence;

  return extraList;
}

// A removal names the container's own stack of that object whose extras match
// the record's row. The engine's RemoveItem takes an extra list by pointer, so
// a list built fresh for the removal would match none of the container's and
// the removal would take a plain copy. The extras compared are the ones the
// client's extrasEqual compares (sync/inventory.ts): health at one decimal,
// the enchantment with its charge and unequip flag, the soul, the poison with
// its doses; the charge left and the name are not compared. Read on the game
// thread inside the task below (CommonLibSSE-NG InventoryChanges.h:63,
// InventoryEntryData.h:59-60, ExtraHealth.h:24, ExtraEnchantment.h:25-27,
// ExtraSoul.h:27, ExtraPoison.h:26-27)
RE::ExtraDataList* FindStackExtraList(
  RE::TESObjectREFR* refr, const RE::TESBoundObject* object, float health,
  const RE::EnchantmentItem* enchantment, int32_t maxCharge,
  bool removeEnchantmentOnUnequip, int32_t soul, const RE::AlchemyItem* poison,
  int32_t poisonCount)
{
  auto changes = refr ? refr->GetInventoryChanges() : nullptr;
  if (!changes || !changes->entryList) {
    return nullptr;
  }
  const auto tenths = [](float h) {
    return static_cast<int>(std::lround(h * 10.f));
  };
  const int wantHealth = health > 1.f ? tenths(health) : 10;
  for (auto* entry : *changes->entryList) {
    if (!entry || entry->object != object || !entry->extraLists) {
      continue;
    }
    for (auto* list : *entry->extraLists) {
      if (!list) {
        continue;
      }
      const auto* h = list->GetByType<RE::ExtraHealth>();
      if ((h ? tenths(h->health) : 10) != wantHealth) {
        continue;
      }
      const auto* e = list->GetByType<RE::ExtraEnchantment>();
      if ((e ? e->enchantment : nullptr) != enchantment) {
        continue;
      }
      if (e &&
          (static_cast<int32_t>(e->charge) != maxCharge ||
           e->removeOnUnequip != removeEnchantmentOnUnequip)) {
        continue;
      }
      const auto* s = list->GetByType<RE::ExtraSoul>();
      if ((s ? static_cast<int32_t>(s->soul.underlying()) : 0) !=
          (soul > 0 && soul <= 5 ? soul : 0)) {
        continue;
      }
      const auto* p = list->GetByType<RE::ExtraPoison>();
      if ((p ? p->poison : nullptr) != poison) {
        continue;
      }
      if (p && static_cast<int32_t>(p->count) != poisonCount) {
        continue;
      }
      return list;
    }
  }
  return nullptr;
}
}

void TESModPlatform::AddItemEx(
  IVM* vm, StackID stackId, RE::StaticFunctionTag*,
  RE::TESObjectREFR* containerRefr, RE::TESForm* item, int32_t countDelta,
  float health, RE::EnchantmentItem* enchantment, int32_t maxCharge,
  bool removeEnchantmentOnUnequip, float chargePercent,
  FixedString textDisplayData, int32_t soul, RE::AlchemyItem* poison,
  int32_t poisonCount)
{
  // the owner PushOwner named, for this call alone
  RE::TESForm* const owner = g_owner;
  g_owner = nullptr;

  auto markType = [](RE::BaseExtraList::PresenceBitfield* presence,
                     uint32_t type, bool bCleared) {
    uint32_t index = (type >> 3);
    uint8_t bitMask = 1 << (type % 8);
    uint8_t& flag = presence->bits[index];
    if (bCleared) {
      flag &= ~bitMask;
    } else {
      flag |= bitMask;
    }
  };

  auto addExtra = [markType](void* this__, uint32_t extraType,
                             RE::BSExtraData* toAdd) {
    auto this_ = reinterpret_cast<RE::ExtraDataList*>(this__);

    if (!toAdd || this_->HasType(static_cast<RE::ExtraDataType>(extraType))) {
      return false;
    }

    RE::BSWriteLockGuard locker(this_->GetLock());
    auto* next = this_->_extraData.GetData();
    this_->_extraData.GetData() = toAdd;
    toAdd->next = next;
    markType(this_->_extraData.GetPresence(), extraType, false);
    return true;
  };

  auto ui = RE::UI::GetSingleton();
  if (!containerRefr || !item || !ui)
    return;
  // Item menu refresh: upstream dropped every change while the
  // game is paused, and the ContainerMenu pauses it (CommonLib
  // ContainerMenu.h:14, kPausesGame), so a shared chest's re-sent inventory
  // never landed under the open menu and only a close and reopen showed it.
  // A pause by an item menu is the one case the engine itself handles: the
  // change lands and the menu is told below, Papyrus AddItem's shape. A pause
  // by anything else (the map, the journal, a message box) keeps upstream's
  // drop; the client applies again when the menu closes. The item menus by
  // name (ItemMenuRefresh::ItemMenuOpen): UI::IsItemMenuOpen read false with
  // the ContainerMenu open, so it gated nothing
  if (ui->GameIsPaused() && !ItemMenuRefresh::Shows(*containerRefr))
    return;

  const auto refrId = containerRefr->GetFormID();

  auto boundObject = item->As<RE::TESBoundObject>();
  if (!boundObject) {
    return;
  }

  RE::ExtraDataList* extraList = nullptr;

  const bool isShieldLike =
    (item->formType == RE::FormType::Armor &&
     reinterpret_cast<RE::TESObjectARMO*>(item)->IsShield());

  const bool isTorch = item->formType == RE::FormType::Light;

  const bool isClothes =
    (item->formType == RE::FormType::Armor && !isShieldLike) ||
    item->formType == RE::FormType::Light;

  if (health > 1 || enchantment || chargePercent > 0 ||
      strlen(textDisplayData.data()) > 0 || (soul > 0 && soul <= 5) ||
      poison || owner) {
    extraList = CreateExtraDataList();

    auto extraList_ = reinterpret_cast<void*>(extraList);

    if (health > 1) {
      auto extra = RE::malloc<RE::ExtraHealth>();
      if (extra) {
        ::new (extra) RE::ExtraHealth(health);
        addExtra(extraList_, static_cast<uint32_t>(RE::ExtraDataType::kHealth),
                 extra);
      }
    }

    if (enchantment) {
      auto extra = RE::malloc<RE::ExtraEnchantment>();
      if (extra) {
        ::new (extra) RE::ExtraEnchantment(enchantment, maxCharge,
                                           removeEnchantmentOnUnequip);
        addExtra(extraList_,
                 static_cast<uint32_t>(RE::ExtraDataType::kEnchantment),
                 extra);
      }
    }

    if (chargePercent > 0) {
      auto extra = RE::malloc<RE::ExtraCharge>();
      if (extra) {
        ::new (extra) RE::ExtraCharge();
        extra->charge = chargePercent;
        addExtra(extraList_, static_cast<uint32_t>(RE::ExtraDataType::kCharge),
                 extra);
      }
    }

    if (strlen(textDisplayData.data()) > 0) {
      auto extra = RE::malloc<RE::ExtraTextDisplayData>();
      if (extra) {
        ::new (extra) RE::ExtraTextDisplayData(textDisplayData.data());
        addExtra(extraList_,
                 static_cast<uint32_t>(RE::ExtraDataType::kTextDisplayData),
                 extra);
      }
    }

    if (soul > 0 && soul <= 5) {
      auto extra = RE::malloc<RE::ExtraSoul>();
      if (extra) {
        ::new (extra) RE::ExtraSoul(static_cast<RE::SOUL_LEVEL>(soul));
        addExtra(extraList_, static_cast<uint32_t>(RE::ExtraDataType::kSoul),
                 extra);
      }
    }

    if (poison) {
      auto extra = RE::malloc<RE::ExtraPoison>();
      if (extra) {
        ::new (extra) RE::ExtraPoison(poison, poisonCount);
        addExtra(extraList_, static_cast<uint32_t>(RE::ExtraDataType::kPoison),
                 extra);
      }
    }

    if (owner) {
      auto extra = RE::malloc<RE::ExtraOwnership>();
      if (extra) {
        ::new (extra) RE::ExtraOwnership(owner);
        addExtra(extraList_,
                 static_cast<uint32_t>(RE::ExtraDataType::kOwnership), extra);
      }
    }
  }

  g_nativeCallRequirements.gameThrQ->AddTask([=](Viet::Void) {
    if (containerRefr != RE::TESForm::LookupByID<RE::TESObjectREFR>(refrId))
      return;

    auto optExtraList =
      item->formType == RE::FormType::Ammo ? nullptr : extraList;

    if (countDelta > 0) {
      containerRefr->AddObjectToContainer(boundObject, optExtraList,
                                          countDelta, nullptr);
    } else if (countDelta < 0) {
      // the container's own stack with these extras (FindStackExtraList,
      // above); a row with extras the container no longer holds removes
      // nothing, said once a second, and the next apply reads again
      RE::ExtraDataList* own = nullptr;
      if (optExtraList) {
        own = FindStackExtraList(
          containerRefr, boundObject, health, enchantment, maxCharge,
          removeEnchantmentOnUnequip, soul, poison, poisonCount);
        if (!own) {
          static std::atomic<int64_t> s_lastMissMs{ 0 };
          const int64_t nowMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::steady_clock::now().time_since_epoch())
              .count();
          if (nowMs - s_lastMissMs.exchange(nowMs) >= 1000) {
            logger::info("[verb:craft] removal of {} {:x} with extras from "
                         "{:x}: no stack of the container's has them; "
                         "nothing removed",
                         -countDelta, boundObject->GetFormID(), refrId);
          }
          return;
        }
      }
      containerRefr->RemoveItem(boundObject, -countDelta,
                                RE::ITEM_REMOVE_REASON::kRemove, own, nullptr);
    }
    // the engine's own word to an open item menu, after the change has
    // landed and from the thread that landed it (RemoveItem marks its object
    // dirty by itself, AddObjectToContainer says nothing; the message with no
    // object redraws the dirty rows, or everything when none is dirty).
    if (countDelta != 0) {
      const auto result = ItemMenuRefresh::TryPost(*containerRefr);
      std::uint32_t menuHandle = 0;
      if (result == ItemMenuRefresh::PostResult::kPosted) {
        logger::info(
          "[verb:containers] addItemEx {:x}: {} x{} landed under an "
          "open item menu, the menu told",
          refrId, boundObject->GetFormID(), countDelta);
      } else if (result != ItemMenuRefresh::PostResult::kNotShown ||
                 ItemMenuRefresh::TargetByFormId(*containerRefr, menuHandle)) {
        // the one silence worth a line: the open menu's target is this very
        // reference by form id and the message still did not go (the handle
        // comparison in Shows, or the queue); every other container's change
        // under a menu is rightly silent
        logger::info(
          "[verb:containers] addItemEx {:x}: {} x{} landed under an "
          "open item menu, the menu NOT told: {} (the menu's target "
          "handle {:x}, the reference's {:x})",
          refrId, boundObject->GetFormID(), countDelta,
          ItemMenuRefresh::Name(result), menuHandle,
          containerRefr->CreateRefHandle().native_handle());
      }
    }
  });

  const bool needEquipWeap =
    (g_worn || g_wornLeft) && item->formType == RE::FormType::Weapon;

  const bool needEquipShieldLike = (g_worn || g_wornLeft) && isShieldLike;

  const bool needEquipAmmo =
    (g_worn || g_wornLeft) && item->formType == RE::FormType::Ammo;

  if (needEquipWeap || needEquipShieldLike || needEquipAmmo) {
    auto s = RE::ActorEquipManager::GetSingleton();
    if (containerRefr->formType == RE::FormType::ActorCharacter) {

      auto actor = reinterpret_cast<RE::Actor*>(containerRefr);
      auto om = RE::BGSDefaultObjectManager::GetSingleton();
      if (s && om) {
        // the engine's own hand slots, its default objects (DEFAULT_OBJECT
        // overload: the DefaultObjectID one indexes the array wrongly,
        // src/RE/B/BGSDefaultObjectManager.cpp:34)
        auto slot = om->GetObject<RE::BGSEquipSlot>(
          RE::DEFAULT_OBJECTS::kRightHandEquip);

        if (g_wornLeft && !needEquipShieldLike) // wornLeft + shield = deadlock
          slot = om->GetObject<RE::BGSEquipSlot>(
            RE::DEFAULT_OBJECTS::kLeftHandEquip);

        if (item->formType == RE::FormType::Ammo) {
          extraList = nullptr;
          slot = nullptr;
        }

        if (countDelta > 0) {
          g_nativeCallRequirements.gameThrQ->AddTask([=](Viet::Void) {
            if (actor != (void*)RE::TESForm::LookupByID(refrId))
              return;
            s->EquipObject(actor, boundObject, extraList, 1, slot);
          });
        } else if (countDelta < 0)
          g_nativeCallRequirements.gameThrQ->AddTask([=](Viet::Void) {
            if (actor != (void*)RE::TESForm::LookupByID(refrId))
              return;
            s->UnequipObject(actor, boundObject, extraList, 1, slot);
          });
      }
    }
  }

  g_worn = false;
  g_wornLeft = false;
}

void TESModPlatform::UpdateEquipment(IVM* vm, StackID stackId,
                                     RE::StaticFunctionTag*, RE::Actor* actor,
                                     RE::TESForm* item, bool leftHand)
{

  if (!actor || !actor->GetActorRuntimeData().currentProcess) {
    return;
  }
  auto ref = leftHand
    ? actor->GetActorRuntimeData().currentProcess->GetEquippedLeftHand()
    : actor->GetActorRuntimeData().currentProcess->GetEquippedRightHand();
  const auto backup = ref;

  ref = item;
}

void TESModPlatform::ResetContainer(IVM* vm, StackID stackId,
                                    RE::StaticFunctionTag*, RE::TESForm* form)
{
  if (!form) {
    return;
  }

  auto pContainer = form->As<RE::TESContainer>();
  if (!pContainer) {
    return;
  }

  pContainer->numContainerObjects = 0;
  pContainer->containerObjects = nullptr;
}

void TESModPlatform::BlockPapyrusEvents(IVM* vm, StackID stackId,
                                        RE::StaticFunctionTag*, bool blocked)
{
  papyrusEventsBlocked = blocked;
}

RE::TESObjectREFR* TESModPlatform::CreateReferenceAtLocation(
  IVM* vm, StackID stackId, RE::StaticFunctionTag*, RE::TESForm* baseForm,
  RE::TESObjectCELL* cell, RE::TESWorldSpace* world, float posX, float posY,
  float posZ, float rotX, float rotY, float rotZ, bool persist)
{
  if (!baseForm || (!cell && !world)) {
    return nullptr;
  }

  auto dataHandler = reinterpret_cast<TESDataHandlerExtension*>(
    RE::TESDataHandler::GetSingleton());
  if (!dataHandler) {
    return nullptr;
  }

  constexpr bool kUnknownBool = true;

  RE::ObjectRefHandle objectRefHandle =
    dataHandler->CreateReferenceAtLocationImpl(
      reinterpret_cast<RE::TESBoundObject*>(baseForm),
      RE::NiPoint3{ posX, posY, posZ }, RE::NiPoint3{ rotX, rotY, rotZ }, cell,
      world, nullptr, nullptr, RE::ObjectRefHandle(), persist, kUnknownBool);

  RE::TESObjectREFR* result = objectRefHandle.get().get();
  return result;
}

int TESModPlatform::GetWeapDrawnMode(uint32_t actorId)
{
  std::lock_guard l(share.m);
  auto it = share.weapDrawnMode.find(actorId);
  return it == share.weapDrawnMode.end() ? WEAP_DRAWN_MODE_DEFAULT
                                         : it->second;
}

class PapyrusSourcesChecker
{
public:
  PapyrusSourcesChecker()
  {
    auto missing = GetMissingFiles();
    if (!missing.empty()) {
      std::stringstream ss;
      ss << "Missing files: " << nlohmann::json(missing).dump(2)
         << ", reinstalling SkyrimPlatform or/and SKSE may fix that";
      throw std::runtime_error(ss.str());
    }
  }

  std::vector<std::string> GetMissingFiles()
  {
    std::vector<std::string> missing;
    std::istringstream stream(PAPYRUS_SOURCES);
    std::string tmp;
    while (std::getline(stream, tmp, ' ')) {
      tmp.replace(tmp.begin() + tmp.find(".psc"), tmp.end(), ".pex");
      std::filesystem::path path;
      path /= "Data";
      path /= "Scripts";
      path /= tmp;
      if (!std::filesystem::exists(path)) {
        // WorldSpace doesn't have any functions declared so isn't required
        if (tmp != "WorldSpace.pex") {
          missing.push_back(tmp);
        }
      }
    }
    std::sort(missing.begin(), missing.end());
    return missing;
  }
};

void TESModPlatform::Update()
{
  if (!vmCallAllowed) {
    return;
  }
  vmCallAllowed = false;

  papyrusUpdateAllowed = true;

  auto console = RE::ConsoleLog::GetSingleton();
  if (!console) {
    return;
  }

  auto vm = RE::SkyrimVM::GetSingleton();
  if (!vm || !vm->GetImpl()) {
    return console->Print("VM was nullptr");
  }

  FunctionArguments args;
  RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> functor(
    new StackCallbackFunctor);

  // Prevents calling DispatchStaticCall by throwing an exception if we know
  // it's going to crash
  try {
    static PapyrusSourcesChecker checker;

    // DispatchStaticCall is gonna crash if TESModPlatform.pex or any of its
    // dependencies (like Actor.pex) is missing
    FixedString className("TESModPlatform");
    FixedString funcName("Add");
    vm->GetImpl()->DispatchStaticCall(className, funcName, &args, functor);
  } catch (std::exception& e) {
    // We are not interested in crashing the game thread, so just printing
    static std::once_flag flag;
    std::call_once(flag, [&] { ExceptionPrinter::Print(e); });
  }
}

uint64_t TESModPlatform::GetNumPapyrusUpdates()
{
  return numPapyrusUpdates;
}

std::shared_ptr<RE::BSTArray<RE::TintMask*>> TESModPlatform::GetTintsFor(
  uint32_t actorId)
{
  if (actorId < 0xff000000) {
    return nullptr;
  }

  std::lock_guard l(share2.m);
  auto i = actorId - 0xff000000;
  if (i >= share2.actorsTints.size()) {
    return nullptr;
  }
  return share2.actorsTints[i];
}

bool TESModPlatform::GetPapyrusEventsBlocked()
{
  return papyrusEventsBlocked;
}

void TESModPlatform::CloseMenu(IVM* vm, StackID stackId,
                               RE::StaticFunctionTag*, std::string_view name)
{
  RE::UIMessageQueue::GetSingleton()->AddMessage(
    name, RE::UI_MESSAGE_TYPE::kHide, nullptr);
}

void TESModPlatform::SetCellHosted(IVM* vm, StackID stackId,
                                   RE::StaticFunctionTag*, int32_t cellFormId,
                                   bool hosted)
{
  Frida::SetCellHosted(static_cast<uint32_t>(cellFormId), hosted);
  if (!hosted) {
    // the released cell's objects are another game's to drive: what this
    // game's graph was owed on them goes with the hosting
    ScriptNatives::ForgetOwedTurns(static_cast<uint32_t>(cellFormId));
  }
}

// The engine's clock step rebuilds GameDaysPassed every frame as GameHour /
// 24 plus Calendar::rawDaysPassed (CommonLibSSE-NG Calendar.h; the step is
// Address Library 36291 on 1.7.104, a static read), so a script's SetValue
// on the global lasts one frame. This
// sets the day count the step builds from, so the global reads daysPassed
// and runs on from it; the next midnight the engine crosses adds one to it
// as before.
void TESModPlatform::SetGameDaysPassed(IVM* vm, StackID stackId,
                                       RE::StaticFunctionTag*,
                                       float daysPassed)
{
  auto calendar = RE::Calendar::GetSingleton();
  if (!calendar || !calendar->gameHour || !calendar->gameDaysPassed) {
    return;
  }
  calendar->rawDaysPassed = daysPassed - calendar->gameHour->value / 24.f;
  calendar->gameDaysPassed->value = daysPassed;
}

// The origin as the four-argument
// Projectile::LaunchArrow finds it (CommonLibSSE-NG
// src/RE/P/Projectile.cpp:296-322), the angles the shooter's aim (pitch,
// heading, radians, as Skyrim Platform's spell launch takes them, MagicApi),
// the power the shooter's draw
bool TESModPlatform::LaunchArrow(IVM* vm, StackID stackId,
                                 RE::StaticFunctionTag*, RE::Actor* shooter,
                                 RE::TESObjectWEAP* weapon, RE::TESAmmo* ammo,
                                 float power, float aimAngle, float aimHeading)
{
  if (!shooter || !weapon || !ammo || !std::isfinite(power) ||
      !std::isfinite(aimAngle) || !std::isfinite(aimHeading)) {
    return false;
  }
  RE::NiAVObject* fireNode = nullptr;
  if (const auto process = shooter->GetActorRuntimeData().currentProcess) {
    const auto& biped = shooter->GetBiped2();
    fireNode = weapon->IsCrossbow() ? process->GetMagicNode(biped)
                                    : process->GetWeaponNode(biped);
  } else {
    fireNode = weapon->GetFireNode(shooter->Get3D2());
  }
  RE::NiPoint3 origin =
    fireNode ? fireNode->world.translate : shooter->GetPosition();
  if (!fireNode) {
    origin.z += 96.0f;
  }
  const RE::Projectile::ProjectileRot angles{ aimAngle, aimHeading };
  RE::Projectile::LaunchData data(shooter, origin, angles, ammo, weapon);
  data.power = std::clamp(power, 0.f, 1.f);
  RE::ProjectileHandle handle{};
  {
    // the relayed shot's arrow: the launch hook drops any other arrow a
    // figure launches (FridaHooks.h)
    Frida::RelayedArrowScope relayed;
    RE::Projectile::Launch(&handle, data);
  }
  // Launch keeps LaunchData's power only for a spell: an arrow keeps its
  // constructor's 1.0 and flies at full speed whatever the shooter's draw,
  // and its speed is set on its first update, so the power set here still
  // counts (a static read of Address
  // Library IDs 44100, 44108 and 44139; a half draw's arrow flew
  // 1437 units in the shooter's
  // game and 5539 from its figure in the observer's)
  if (const auto projectile = handle.get()) {
    projectile->GetProjectileRuntimeData().power = data.power;
  }
  return true;
}

// the arrow's path identical on both screens. The shooter's engine launched
// its arrow at an origin
// with a pitch and a heading (Projectile::Launch's LaunchData, read by the
// fork's projectileLaunched event); the figure's arrow is launched at that
// same origin in that same direction, LaunchData's useOrigin set by its
// constructor, so the engine's own physics flies the same path from the same
// point. The power the shooter's draw, as LaunchArrow. False when an argument
// is missing or not a number.
bool TESModPlatform::LaunchArrowAt(IVM* vm, StackID stackId,
                                   RE::StaticFunctionTag*, RE::Actor* shooter,
                                   RE::TESObjectWEAP* weapon,
                                   RE::TESAmmo* ammo, float power,
                                   float angleX, float angleZ, float originX,
                                   float originY, float originZ)
{
  if (!shooter || !weapon || !ammo || !std::isfinite(power) ||
      !std::isfinite(angleX) || !std::isfinite(angleZ) ||
      !std::isfinite(originX) || !std::isfinite(originY) ||
      !std::isfinite(originZ)) {
    return false;
  }
  const RE::NiPoint3 origin{ originX, originY, originZ };
  const RE::Projectile::ProjectileRot angles{ angleX, angleZ };
  RE::Projectile::LaunchData data(shooter, origin, angles, ammo, weapon);
  data.power = std::clamp(power, 0.f, 1.f);
  RE::ProjectileHandle handle{};
  {
    Frida::RelayedArrowScope relayed;
    RE::Projectile::Launch(&handle, data);
  }
  if (const auto projectile = handle.get()) {
    projectile->GetProjectileRuntimeData().power = data.power;
  }
  return true;
}

namespace {
// An item is a favorite when an extra list of
// its inventory entry carries ExtraHotkey (InventoryEntryData::IsFavorited);
// its slot is 0 to 7, the unbound -1 kept as 0xff in the byte
// (CommonLibSSE-NG include/RE/E/ExtraHotkey.h).
RE::ExtraHotkey* FindHotkey(RE::InventoryEntryData* entry)
{
  if (!entry || !entry->extraLists) {
    return nullptr;
  }
  for (auto* xList : *entry->extraLists) {
    if (auto* xHotkey =
          xList ? xList->GetByType<RE::ExtraHotkey>() : nullptr) {
      return xHotkey;
    }
  }
  return nullptr;
}

int32_t SlotOf(const RE::ExtraHotkey& xHotkey)
{
  const auto raw = xHotkey.hotkey.underlying();
  return raw <= 7 ? static_cast<int32_t>(raw) : -1;
}

RE::InventoryEntryData* EntryOf(RE::InventoryChanges* changes,
                                RE::TESForm* form)
{
  if (!changes || !changes->entryList) {
    return nullptr;
  }
  for (auto* entry : *changes->entryList) {
    if (entry && entry->object == form) {
      return entry;
    }
  }
  return nullptr;
}
}

// Magic is a favorite when MagicFavorites' spells holds it; the key bound to
// slot i is hotkeys[i] (CommonLibSSE-NG include/RE/M/MagicFavorites.h; how
// SKSE's Game.GetHotkeyBoundObject reads it).
std::vector<int32_t> TESModPlatform::GetFavorites(IVM* vm, StackID stackId,
                                                  RE::StaticFunctionTag*)
{
  std::vector<int32_t> out;
  auto player = RE::PlayerCharacter::GetSingleton();
  if (!player) {
    return out;
  }
  if (auto changes = player->GetInventoryChanges();
      changes && changes->entryList) {
    for (auto* entry : *changes->entryList) {
      if (auto* xHotkey = FindHotkey(entry); xHotkey && entry->object) {
        out.push_back(static_cast<int32_t>(entry->object->GetFormID()));
        out.push_back(SlotOf(*xHotkey));
      }
    }
  }
  if (auto favorites = RE::MagicFavorites::GetSingleton()) {
    for (auto* form : favorites->spells) {
      if (!form) {
        continue;
      }
      int32_t slot = -1;
      for (uint32_t i = 0; i < favorites->hotkeys.size(); ++i) {
        if (favorites->hotkeys[i] == form) {
          slot = static_cast<int32_t>(i);
          break;
        }
      }
      out.push_back(static_cast<int32_t>(form->GetFormID()));
      out.push_back(slot);
    }
  }
  return out;
}

// Marks a favorite of the player: an item it holds (the engine's
// InventoryChanges::SetFavorite on the entry's first extra list, or none,
// confirmed for an item without extra data on 1.7.104 and
// 1.6.1170) or a
// spell or shout it knows (Actor::HasSpell or HasShout, then
// MagicFavorites::SetFavorite). Then binds `hotkey`, 0 to 7, unbinding that
// key from any other favorite first, as the favorites menu does; -1 binds
// none. False when the player holds no such item or does not know the magic.
bool TESModPlatform::SetFavorite(IVM* vm, StackID stackId,
                                 RE::StaticFunctionTag*, RE::TESForm* form,
                                 int32_t hotkey)
{
  auto player = RE::PlayerCharacter::GetSingleton();
  auto favorites = RE::MagicFavorites::GetSingleton();
  if (!player || !form || hotkey < -1 || hotkey > 7) {
    return false;
  }
  auto changes = player->GetInventoryChanges();

  const bool isSpell = form->Is(RE::FormType::Spell);
  const bool isMagic = isSpell || form->Is(RE::FormType::Shout);
  RE::InventoryEntryData* entry = nullptr;
  if (isMagic) {
    const bool knows = isSpell ? player->HasSpell(form->As<RE::SpellItem>())
                               : player->HasShout(form->As<RE::TESShout>());
    if (!favorites || !knows) {
      return false;
    }
    const auto& spells = favorites->spells;
    if (std::find(spells.begin(), spells.end(), form) == spells.end()) {
      favorites->SetFavorite(form);
    }
  } else {
    entry = EntryOf(changes, form);
    if (!entry) {
      return false;
    }
    if (!FindHotkey(entry)) {
      auto* xList = entry->extraLists && !entry->extraLists->empty()
        ? entry->extraLists->front()
        : nullptr;
      changes->SetFavorite(entry, xList);
    }
  }
  if (hotkey < 0) {
    return true;
  }

  // the key leaves whatever held it, and the magic leaves its old key
  if (favorites) {
    for (uint32_t i = 0; i < favorites->hotkeys.size(); ++i) {
      if (static_cast<int32_t>(i) == hotkey || favorites->hotkeys[i] == form) {
        favorites->hotkeys[i] = nullptr;
      }
    }
  }
  if (changes && changes->entryList) {
    for (auto* other : *changes->entryList) {
      auto* xHotkey = other != entry ? FindHotkey(other) : nullptr;
      if (xHotkey && SlotOf(*xHotkey) == hotkey) {
        xHotkey->hotkey = RE::ExtraHotkey::Hotkey::kUnbound;
      }
    }
  }

  if (isMagic) {
    if (favorites) {
      // A fresh save's hotkey array is empty until a key is first bound
      // (Flames marked but no key read
      // back), and SKSE's own SetHotkey refuses an index past its size.
      // Grow it to the eight keys first, empty slots null as an unbound
      // key leaves them; BSTArray allocates on the game's heap.
      if (favorites->hotkeys.size() < 8) {
        favorites->hotkeys.resize(8, static_cast<RE::TESForm*>(nullptr));
      }
      favorites->hotkeys[static_cast<uint32_t>(hotkey)] = form;
    }
  } else if (auto* xHotkey = FindHotkey(entry)) {
    xHotkey->hotkey = static_cast<RE::ExtraHotkey::Hotkey>(hotkey);
  }
  return true;
}

namespace {
// the engine's actor values
// (CommonLibSSE-NG include/RE/A/ActorValues.h, kTotal) and the player's
// skills in its progress (PlayerCharacter.h, PlayerSkills::Skills::kTotal)
constexpr size_t kActorValues = static_cast<size_t>(RE::ActorValue::kTotal);
constexpr size_t kSkills =
  static_cast<size_t>(RE::PlayerCharacter::PlayerSkills::Data::Skill::kTotal);
// GetPlayerProgress' layout: xp, threshold, level, then per skill its level,
// xp and threshold, then per skill its legendary count
constexpr size_t kProgressLength = 3 + kSkills * 3 + kSkills;

RE::PlayerCharacter::PlayerSkills::Data* PlayerSkillData()
{
  auto player = RE::PlayerCharacter::GetSingleton();
  if (!player) {
    return nullptr;
  }
  auto skills = player->GetInfoRuntimeData().skills;
  return skills ? skills->data : nullptr;
}
}

std::vector<float> TESModPlatform::GetActorValueBases(IVM* vm, StackID stackId,
                                                      RE::StaticFunctionTag*)
{
  auto player = RE::PlayerCharacter::GetSingleton();
  if (!player) {
    return {};
  }
  auto owner = player->AsActorValueOwner();
  std::vector<float> out(kActorValues);
  for (size_t i = 0; i < kActorValues; ++i) {
    out[i] = owner->GetBaseActorValue(static_cast<RE::ActorValue>(i));
  }
  return out;
}

bool TESModPlatform::SetActorValueBase(IVM* vm, StackID stackId,
                                       RE::StaticFunctionTag*, int32_t av,
                                       float base)
{
  auto player = RE::PlayerCharacter::GetSingleton();
  if (!player || av < 0 || static_cast<size_t>(av) >= kActorValues ||
      !std::isfinite(base)) {
    return false;
  }
  player->AsActorValueOwner()->SetBaseActorValue(
    static_cast<RE::ActorValue>(av), base);
  return true;
}

void TESModPlatform::SetPotionEffectsBlocked(IVM* vm, StackID stackId,
                                             RE::StaticFunctionTag*,
                                             bool blocked)
{
  potionEffectsBlocked = blocked;
}

bool TESModPlatform::ArePotionEffectsBlocked()
{
  return potionEffectsBlocked;
}

bool TESModPlatform::ModPlayerActorValue(IVM* vm, StackID stackId,
                                         RE::StaticFunctionTag*, int32_t av,
                                         float delta)
{
  auto player = RE::PlayerCharacter::GetSingleton();
  if (!player || av < 0 || static_cast<size_t>(av) >= kActorValues ||
      !std::isfinite(delta)) {
    return false;
  }
  player->AsActorValueOwner()->ModActorValue(static_cast<RE::ActorValue>(av),
                                             delta);
  return true;
}

namespace {
// The hit art: the (reference, art) pairs
// ApplyArtObject played that no stop has finished, by form id alone. Nothing
// of the engine's is held: on 1.6.1170, Address Library 22769 answers no
// effect (it tail-jumps 34762, RAX left over; on a
// failed Init the answer is the freed effect; a write to 0x9 was a
// held answer of 1). A pair's
// effects are found again in the engine's own list, which holds its own
// reference (ProcessLists::magicEffects, include/RE/P/ProcessLists.h:77-78),
// by their art and target (include/RE/M/ModelReferenceEffect.h:60,
// include/RE/R/ReferenceEffect.h:44). A pair leaves at its stop and comes
// back at its replay. The natives alone touch it (the update's thread inside
// callNative), under its own mutex; allocated once and never freed
struct PlayedArt
{
  uint32_t refrId = 0;
  uint32_t artId = 0;
};
std::mutex g_playedArtsMutex;

std::vector<PlayedArt>& PlayedArts()
{
  static auto* played = new std::vector<PlayedArt>();
  return *played;
}

// under g_playedArtsMutex: when this native played the art on refr, every
// live ModelReferenceEffect of that art on refr finished, as CommonLib's
// ProcessLists::StopAllMagicEffects finishes a reference's
// (src/RE/P/ProcessLists.cpp:96-106: the target compared with the
// reference's handle, finished set inside ForEachMagicTempEffect's lock,
// :48-58, here through ForEachModelEffect, :60-69), and the pair dropped;
// how many were finished. An engine-drawn copy of the same art on refr is
// finished with them, a known limit
size_t FinishPlayedArts(RE::TESObjectREFR* refr, RE::BGSArtObject* art)
{
  auto& playedArts = PlayedArts();
  const auto played = std::find_if(
    playedArts.begin(), playedArts.end(), [&](const PlayedArt& a_played) {
      return a_played.refrId == refr->formID && a_played.artId == art->formID;
    });
  if (played == playedArts.end()) {
    return 0;
  }
  playedArts.erase(played);
  auto* lists = RE::ProcessLists::GetSingleton();
  if (!lists) {
    return 0;
  }
  const auto handle = refr->CreateRefHandle();
  size_t finished = 0;
  lists->ForEachModelEffect([&](RE::ModelReferenceEffect* a_effect) {
    if (a_effect->artObject == art && a_effect->target == handle) {
      a_effect->finished = true;
      ++finished;
    }
    return RE::BSContainer::ForEachResult::kContinue;
  });
  return finished;
}
}

// The hit art: CommonLibSSE-NG's
// TESObjectREFR::ApplyArtObject (include/RE/T/TESObjectREFR.h:368;
// src/RE/T/TESObjectREFR.cpp:59-64, RELOCATION_ID(22289, 22769), so Address
// Library 22769 on 1.6.1170), the rest of its arguments at their defaults:
// no facing reference, not on the camera, the reference's own root, no
// interface effect. Its answer is never read, as the engine's own callers
// discard it (above; four of its five, VisualEffect.Play 55308 among them),
// and the 3D is checked first, as 55308 checks it before its call
// (TESObjectREFR::Get3D, TESObjectREFR.h:375). A replay finishes this native's
// earlier copies of the pair first (FinishPlayedArts), assuming that off the
// main thread 41386 queues the engine's add (36975), so a replay before that
// add lands may stack a second copy. True when the apply was asked of the
// engine
bool TESModPlatform::ApplyArtObject(IVM* vm, StackID stackId,
                                    RE::StaticFunctionTag*,
                                    RE::TESObjectREFR* refr,
                                    RE::BGSArtObject* art, float duration)
{
  if (!refr || !art || !std::isfinite(duration) || !refr->Get3D()) {
    return false;
  }
  try {
    std::lock_guard<std::mutex> lock(g_playedArtsMutex);
    FinishPlayedArts(refr, art);
    refr->ApplyArtObject(art, duration);
    PlayedArts().push_back({ refr->formID, art->formID });
    return true;
  } catch (std::exception& e) {
    logger::error("[verb:magic-effects] ApplyArtObject {:x} on {:x} threw: {}",
                  art->formID, refr->formID, e.what());
  } catch (...) {
    logger::error("[verb:magic-effects] ApplyArtObject {:x} on {:x} threw",
                  art->formID, refr->formID);
  }
  return false;
}

// The item's sound: CommonLibSSE-NG's Actor::PlayPickUpSound
// (include/RE/A/Actor.h:361, the virtual src/RE/A/Actor.cpp:1313-1316
// relocates), the engine choosing the item's sound, use false. True when the
// play was asked of the engine
bool TESModPlatform::PlayPickUpSound(IVM* vm, StackID stackId,
                                     RE::StaticFunctionTag*, RE::Actor* actor,
                                     RE::TESForm* item, bool pickup)
{
  auto bound = item ? item->As<RE::TESBoundObject>() : nullptr;
  if (!actor || !bound) {
    return false;
  }
  try {
    actor->PlayPickUpSound(bound, pickup, false);
    return true;
  } catch (std::exception& e) {
    logger::error("[verb:containers] PlayPickUpSound {:x} on {:x} threw: {}",
                  bound->formID, actor->formID, e.what());
  } catch (...) {
    logger::error("[verb:containers] PlayPickUpSound {:x} on {:x} threw",
                  bound->formID, actor->formID);
  }
  return false;
}

// The engine's own escape at a press of a door (JailEscape::AtDoor and
// MarkAtDoor): the door's activation block sends a player's press of a door
// to the server, whose teleport (ADR-060) or open the client applies, so
// TESObjectDOOR::Activate (17922) never runs for the player there. Its two
// calls of PlayerCharacter::SetEscaping (40660) are made here on the same
// data: the activator is the player and the sentence
// (PLAYER_RUNTIME_DATA::jailSentence) is not 0; a door carrying
// ExtraTeleport's link (as 17922 reads it) asks the escape (false, true),
// which SetEscaping runs only with a prison faction and its escape bounty (fn
// 40660's body) and the hook on it reports (JailEscape::Reports); an unlocked
// door that teleports nowhere (the lock's flag, as 17922 reads it before
// either call) asks the escaping mark alone (true, false). Queued on the game
// thread, where the door's activation calls it
bool TESModPlatform::EscapeAtDoor(IVM* vm, StackID stackId,
                                  RE::StaticFunctionTag*,
                                  RE::TESObjectREFR* door,
                                  RE::TESObjectREFR* activator)
{
  auto* player = RE::PlayerCharacter::GetSingleton();
  if (!door || !activator || !player) {
    return false;
  }
  auto* teleport = door->extraList.GetByType<RE::ExtraTeleport>();
  const bool teleports = teleport && teleport->teleportData;
  auto* lock = door->GetLock();
  const bool locked = lock && lock->IsLocked();
  const std::int32_t sentence = player->GetPlayerRuntimeData().jailSentence;
  const bool byPlayer = activator == player;
  const bool escape = JailEscape::AtDoor(byPlayer, teleports, sentence);
  if (!escape &&
      !JailEscape::MarkAtDoor(byPlayer, teleports, locked, sentence)) {
    return false;
  }
  if (!g_nativeCallRequirements.gameThrQ) {
    return false;
  }
  const uint32_t doorId = door->formID;
  g_nativeCallRequirements.gameThrQ->AddTask([escape](Viet::Void) {
    auto* pc = RE::PlayerCharacter::GetSingleton();
    if (!pc || pc->GetPlayerRuntimeData().jailSentence == 0) {
      return;
    }
    pc->SetEscaping(!escape, escape);
  });
  if (escape) {
    logger::info("[verb:jail] the player's press of load door {:x} with a "
                 "sentence of {} day(s): the engine's own escape asked "
                 "(SetEscaping, as the door's activation runs it)",
                 doorId, sentence);
  } else {
    logger::info("[verb:jail] the player's press of door {:x}, unlocked and "
                 "teleporting nowhere, with a sentence of {} day(s): the "
                 "engine's escaping mark asked (SetEscaping(true, false), as "
                 "the door's activation sets it)",
                 doorId, sentence);
  }
  return true;
}

bool TESModPlatform::IsPlayerEscaping(IVM* vm, StackID stackId,
                                      RE::StaticFunctionTag*)
{
  auto* player = RE::PlayerCharacter::GetSingleton();
  return player && player->GetPlayerRuntimeData().playerFlags.escaping;
}

bool TESModPlatform::ClearPlayerEscaping(IVM* vm, StackID stackId,
                                         RE::StaticFunctionTag*)
{
  if (!RE::PlayerCharacter::GetSingleton() ||
      !g_nativeCallRequirements.gameThrQ) {
    return false;
  }
  g_nativeCallRequirements.gameThrQ->AddTask([](Viet::Void) {
    auto* pc = RE::PlayerCharacter::GetSingleton();
    if (!pc || !pc->GetPlayerRuntimeData().playerFlags.escaping) {
      return;
    }
    pc->SetEscaping(false, false);
    logger::info("[verb:jail] the player's escaping mark cleared "
                 "(SetEscaping(false, false), as the engine's "
                 "StopCombatAndAlarmOnActor clears it)");
  });
  return true;
}

bool TESModPlatform::StopArtObject(IVM* vm, StackID stackId,
                                   RE::StaticFunctionTag*,
                                   RE::TESObjectREFR* refr,
                                   RE::BGSArtObject* art)
{
  if (!refr || !art) {
    return false;
  }
  try {
    std::lock_guard<std::mutex> lock(g_playedArtsMutex);
    return FinishPlayedArts(refr, art) > 0;
  } catch (std::exception& e) {
    logger::error("[verb:magic-effects] StopArtObject {:x} on {:x} threw: {}",
                  art->formID, refr->formID, e.what());
  } catch (...) {
    logger::error("[verb:magic-effects] StopArtObject {:x} on {:x} threw",
                  art->formID, refr->formID);
  }
  return false;
}

// The engine's start of a stagger, Address Library ID 37710 on 1.6.1170
// (read under the ID 1.7.104 shares:
// void(Actor* target, float magnitude, Actor* source), as assumed):
// refused while the target is staggered, restrained or in ragdoll, the
// stagger perk entry points applied, the magnitude clamped to 1, the graph's
// staggerMagnitude and staggerDirection set, ActionStaggerStart performed,
// the target marked staggered. CommonLibSSE-NG names no SE id for it, so it
// is called on AE runtimes only (ADR-025's 1.6.1170).
bool TESModPlatform::Stagger(IVM* vm, StackID stackId, RE::StaticFunctionTag*,
                             RE::Actor* target, float magnitude,
                             RE::Actor* source)
{
  if (!target || !std::isfinite(magnitude) || magnitude <= 0.f ||
      !REL::Module::IsAE()) {
    return false;
  }
  using func_t = void(RE::Actor*, float, RE::Actor*);
  REL::Relocation<func_t> func{ REL::ID(37710) };
  func(target, magnitude, source);
  return true;
}

namespace {
// The Story Manager's Change Location event as the engine queues it (the
// static read of
// PlayerCharacter::SetParentCell on 1.6.1170): 0x18 bytes, the actor's
// handle at 0, the location left at 8,
// the location entered at 0x10, registered as Actor R1, Old Location L1 and
// New Location L2 under the event CLOC (SMEN 0x1320e's ENAM). The shape is
// CommonLibSSE-NG's typed story event, BGSAddToPlayerInventoryEvent
// (BGSAddToPlayerInventoryEvent.h:21-37): a struct whose GetIndex reads the
// event's registered index static, which BGSStoryEventManager::AddEvent
// passes to AddEvent_Impl with the struct (BGSStoryEventManager.h:24-42).
// The Change Location index static is Address Library 1.6.1170 380069 (just
// addr); CommonLibSSE-NG names it for no runtime, so the native
// below runs on AE runtimes only (Stagger's precedent, ADR-025's
// 1.6.1170).
struct StoryChangeLocationEvent
{
  [[nodiscard]] static std::uint32_t& GetIndex()
  {
    REL::Relocation<std::uint32_t*> index{ REL::ID(380069) };
    return *index;
  }

  // members
  RE::ObjectRefHandle actor;          // 0x00
  RE::BGSLocation* oldLoc{ nullptr }; // 0x08
  RE::BGSLocation* newLoc{ nullptr }; // 0x10
};
static_assert(sizeof(StoryChangeLocationEvent) == 0x18);
static_assert(offsetof(StoryChangeLocationEvent, actor) == 0x0);
static_assert(offsetof(StoryChangeLocationEvent, oldLoc) == 0x8);
static_assert(offsetof(StoryChangeLocationEvent, newLoc) == 0x10);
}

// A login inside a location:
// the engine's sender of the Change
// Location event is PlayerCharacter::SetParentCell, which raises it only when
// the player's currentLocation differs from the cell's. A seat that logs in
// INSIDE a location attaches
// with the two already equal, so the Story Manager hears nothing and starts
// none of the location's quests (A Lovely Letter 0x74a83 under
// FreeformQuestsNode), while a seat placed in from outside logged
// locationChanged and questStart in the same millisecond. This queues the same
// event once, through the engine's own
// queue: BGSStoryEventManager::GetSingleton()->AddEvent (CommonLibSSE-NG
// BGSStoryEventManager.h:17-42; Address Library 1.6.1170 22790 and 32359),
// which the Story Manager consumes on its update.
// Expected, not yet traced: every Change Location branch node
// evaluates at the raise, as at a fast travel's arrival; a quest
// already run is not restarted (alreadyRun); the
// narrow call raises neither the cell events nor Skyrim Platform's
// locationChanged. oldLocation may be none (a login reports no location
// left); newLocation none reads the actor's current location, and an actor
// in no location queues nothing.
bool TESModPlatform::SendStoryChangeLocation(IVM* vm, StackID stackId,
                                             RE::StaticFunctionTag*,
                                             RE::Actor* actor,
                                             RE::BGSLocation* oldLocation,
                                             RE::BGSLocation* newLocation)
{
  if (!actor || !REL::Module::IsAE()) {
    return false;
  }
  if (!newLocation) {
    newLocation = actor->GetCurrentLocation();
  }
  if (!newLocation) {
    return false;
  }
  auto manager = RE::BGSStoryEventManager::GetSingleton();
  if (!manager) {
    return false;
  }
  StoryChangeLocationEvent e{};
  e.actor = actor->GetHandle();
  e.oldLoc = oldLocation;
  e.newLoc = newLocation;
  manager->AddEvent(e);
  logger::info("[verb:quest-stage] story change-location event queued for "
               "{:x}: old {:x} new {:x}",
               actor->GetFormID(), oldLocation ? oldLocation->GetFormID() : 0u,
               newLocation->GetFormID());
  return true;
}

// One mark on the pair for the
// quest stage sink's replacement (FridaHooks.cpp), which consumes it at the
// pair's first event; Release is the client's safety 10 s after the apply,
// for a mark no event claimed. The stage is the engine's u16 (CommonLibSSE-NG
// TESQuestStageEvent.h:11)
bool TESModPlatform::SuppressQuestStageFragment(IVM* vm, StackID stackId,
                                                RE::StaticFunctionTag*,
                                                RE::TESQuest* quest,
                                                int32_t stage)
{
  if (!quest || stage < 0 || stage > 0xFFFF) {
    return false;
  }
  Frida::SuppressQuestStageFragment(quest->formID,
                                    static_cast<uint16_t>(stage));
  return true;
}

bool TESModPlatform::ReleaseQuestStageFragment(IVM* vm, StackID stackId,
                                               RE::StaticFunctionTag*,
                                               RE::TESQuest* quest,
                                               int32_t stage)
{
  if (!quest || stage < 0 || stage > 0xFFFF) {
    return false;
  }
  Frida::ReleaseQuestStageFragment(quest->formID,
                                   static_cast<uint16_t>(stage));
  return true;
}

std::vector<float> TESModPlatform::GetPlayerProgress(IVM* vm, StackID stackId,
                                                     RE::StaticFunctionTag*)
{
  auto player = RE::PlayerCharacter::GetSingleton();
  auto data = PlayerSkillData();
  if (!player || !data) {
    return {};
  }
  std::vector<float> out;
  out.reserve(kProgressLength);
  out.push_back(data->xp);
  out.push_back(data->levelThreshold);
  out.push_back(static_cast<float>(player->GetLevel()));
  for (size_t i = 0; i < kSkills; ++i) {
    out.push_back(data->skills[i].level);
    out.push_back(data->skills[i].xp);
    out.push_back(data->skills[i].levelThreshold);
  }
  for (size_t i = 0; i < kSkills; ++i) {
    out.push_back(static_cast<float>(data->legendaryLevels[i]));
  }
  return out;
}

// Write what GetPlayerProgress reads, one skill or the player's own
// experience at a time: Skyrim Platform's callNative passes booleans,
// numbers, strings and game objects, and takes an array for a game object
// (Sp3NativeValueCasts.cpp, JsValueToNativeValue), so an array argument
// never arrives. The level goes on
// the player's base (ACTOR_BASE_DATA::level, TESActorBaseData.h:69).
// Expected, not yet checked: the Stats menu and the next skill use
// follow the written experience, and the level is the console's SetLevel's.
bool TESModPlatform::SetPlayerSkill(IVM* vm, StackID stackId,
                                    RE::StaticFunctionTag*, int32_t skill,
                                    float level, float xp, float threshold,
                                    int32_t legendary)
{
  auto data = PlayerSkillData();
  if (!data || skill < 0 || static_cast<size_t>(skill) >= kSkills ||
      legendary < 0 || !std::isfinite(level) || !std::isfinite(xp) ||
      !std::isfinite(threshold) || level < 0.f || xp < 0.f ||
      threshold < 0.f) {
    return false;
  }
  auto& s = data->skills[skill];
  s.level = level;
  s.xp = xp;
  s.levelThreshold = threshold;
  data->legendaryLevels[skill] = static_cast<uint32_t>(legendary);
  return true;
}

bool TESModPlatform::SetPlayerExperience(IVM* vm, StackID stackId,
                                         RE::StaticFunctionTag*, float xp,
                                         float threshold, int32_t level)
{
  auto player = RE::PlayerCharacter::GetSingleton();
  auto data = PlayerSkillData();
  auto base = player ? player->GetActorBase() : nullptr;
  if (!player || !data || !base || !std::isfinite(xp) ||
      !std::isfinite(threshold) || xp < 0.f || threshold < 0.f || level < 1 ||
      level > 65535) {
    return false;
  }
  data->xp = xp;
  data->levelThreshold = threshold;
  base->actorData.level = static_cast<uint16_t>(level);
  return true;
}

// ADR-065: the engine's own change form of
// a loaded actor, on demand (ChangeForm.cpp holds the recipe, the premises
// and the assumptions). A String return since callNative returns no
// object: "" is the null the contract names, the reason logged
RE::BSFixedString TESModPlatform::SerializeChangeForm(IVM* vm, StackID stackId,
                                                      RE::StaticFunctionTag*,
                                                      RE::TESObjectREFR* refr)
{
  return RE::BSFixedString(ChangeForm::Serialize(refr));
}

// the served record applied to this seat's loaded copy through the engine's
// own LoadGame and finish pass, the REMAP step first (ChangeForm.cpp)
RE::BSFixedString TESModPlatform::ApplyChangeForm(
  IVM* vm, StackID stackId, RE::StaticFunctionTag*, RE::TESObjectREFR* refr,
  std::string_view bodyHex, int32_t flags, int32_t version,
  std::string_view remapRows)
{
  return RE::BSFixedString(
    ChangeForm::Apply(refr, bodyHex, static_cast<uint32_t>(flags),
                      static_cast<uint32_t>(version), remapRows));
}

// the queued apply's answer, "" while the main thread's task has not run
// (ChangeForm.cpp)
RE::BSFixedString TESModPlatform::ApplyChangeFormResult(
  IVM* vm, StackID stackId, RE::StaticFunctionTag*, RE::TESObjectREFR* refr)
{
  return RE::BSFixedString(ChangeForm::ApplyResult(refr));
}

// ADR-068 rung 3 (the script record): the reference's script state on
// demand, under the VM's own locks on this thread (ScriptState.cpp holds the
// read, the write, the premises and the assumptions). String returns,
// since callNative returns no object: "" is the refused read's null, the
// reason logged
RE::BSFixedString TESModPlatform::SerializeScriptState(IVM* vm,
                                                       StackID stackId,
                                                       RE::StaticFunctionTag*,
                                                       RE::TESObjectREFR* refr)
{
  return RE::BSFixedString(ScriptState::Serialize(refr));
}

// a served record's scripts written over this seat's copies, its pending
// mark lifted when the record applies (ScriptState.cpp)
RE::BSFixedString TESModPlatform::ApplyScriptState(
  IVM* vm, StackID stackId, RE::StaticFunctionTag*, RE::TESObjectREFR* refr,
  std::string_view scriptsJson)
{
  return RE::BSFixedString(ScriptState::Apply(refr, scriptsJson));
}

// the reference's animation
// graph state on demand, through the engine's own save and restore
// (GraphState.cpp holds the premises and the assumptions). String
// returns, since callNative returns no object
RE::BSFixedString TESModPlatform::SerializeGraphState(IVM* vm, StackID stackId,
                                                      RE::StaticFunctionTag*,
                                                      RE::TESObjectREFR* refr)
{
  return RE::BSFixedString(GraphState::Serialize(refr));
}

RE::BSFixedString TESModPlatform::ApplyGraphState(IVM* vm, StackID stackId,
                                                  RE::StaticFunctionTag*,
                                                  RE::TESObjectREFR* refr,
                                                  std::string_view graphHex)
{
  return RE::BSFixedString(GraphState::Apply(refr, graphHex));
}

// a lifecycle event sent to the reference's scripts and relayed to its
// aliases, under the platform's mark (ScriptState.cpp)
RE::BSFixedString TESModPlatform::SendScriptEvent(IVM* vm, StackID stackId,
                                                  RE::StaticFunctionTag*,
                                                  RE::TESObjectREFR* refr,
                                                  std::string_view name,
                                                  bool unseenOnly)
{
  return RE::BSFixedString(ScriptState::Send(refr, name, unseenOnly));
}

// ADR-068: a guest's trigger entry the server relayed to this
// seat, the cell's host, played on the trigger's scripts with the guest's
// figure as akActionRef, under the platform's mark (ScriptState.cpp)
RE::BSFixedString TESModPlatform::SendTriggerEvent(
  IVM* vm, StackID stackId, RE::StaticFunctionTag*, RE::TESObjectREFR* trigger,
  std::string_view name, RE::TESObjectREFR* actionRef)
{
  return RE::BSFixedString(ScriptState::SendTrigger(trigger, name, actionRef));
}

// ADR-063's toucher: the server's word on a presser rule trigger, a grant's
// held enters replayed (FridaHooks.cpp Frida::TriggerWord)
RE::BSFixedString TESModPlatform::TriggerWord(IVM* vm, StackID stackId,
                                              RE::StaticFunctionTag*,
                                              RE::TESObjectREFR* trigger,
                                              int32_t word)
{
  return RE::BSFixedString(Frida::TriggerWord(trigger, word));
}

// a guest's press of a scripted reference in a cell this
// seat hosts, its acting scope armed for the guest's figure before the
// client's own activate call (ScriptState.cpp ArmActivationImpl)
RE::BSFixedString TESModPlatform::ArmActivation(IVM* vm, StackID stackId,
                                                RE::StaticFunctionTag*,
                                                RE::TESObjectREFR* refr,
                                                RE::TESObjectREFR* actionRef)
{
  return RE::BSFixedString(ScriptState::ArmActivation(refr, actionRef));
}

// the one script channel's sixth event, OnAnimationEvent (ScriptState.h)
RE::BSFixedString TESModPlatform::SendHeardAnimation(IVM* vm, StackID stackId,
                                                     RE::StaticFunctionTag*,
                                                     RE::TESObjectREFR* refr,
                                                     RE::TESObjectREFR* source,
                                                     std::string_view name)
{
  return RE::BSFixedString(
    ScriptState::SendHeardAnimation(refr, source, name));
}

// the one script channel's events (ScriptState.h)
RE::BSFixedString TESModPlatform::SendObjectEvent(
  IVM* vm, StackID stackId, RE::StaticFunctionTag*, RE::TESObjectREFR* refr,
  std::int32_t event, RE::TESObjectREFR* actionRef, RE::TESForm* source,
  RE::TESForm* projectile, std::int32_t count, std::int32_t flags)
{
  return RE::BSFixedString(ScriptState::SendObjectEvent(
    refr, event, actionRef, source, projectile, count, flags));
}

// ADR-068: the presser rule's held entries whose presser is this
// seat's now, replayed once each through SendTriggerEvent's body under the
// platform's mark, at skymp5-client's update after the one that saw its own
// hosting state change (FridaHooks.cpp; no exception leaves it)
RE::BSFixedString TESModPlatform::ReplayHeldEntries(IVM* vm, StackID stackId,
                                                    RE::StaticFunctionTag*)
{
  return RE::BSFixedString(Frida::ReplayHeldEntries());
}

// ADR-068 rung 5: a quest's or a reference's script
// variables read and written by name, under the VM's attachedScriptsLock on
// this thread (ScriptState.cpp holds the reads, the writes and their
// refusals); inside TESModPlatform.Add's Call on the OnUpdate thread, no C++
// exception leaving either
RE::BSFixedString TESModPlatform::ReadScriptVariables(
  IVM* vm, StackID stackId, RE::StaticFunctionTag*, std::string_view keysJson)
{
  return RE::BSFixedString(ScriptState::ReadVariables(keysJson));
}

RE::BSFixedString TESModPlatform::WriteScriptVariables(
  IVM* vm, StackID stackId, RE::StaticFunctionTag*,
  std::string_view entriesJson)
{
  return RE::BSFixedString(ScriptState::WriteVariables(entriesJson));
}

namespace {
// ADR-068 rung 4 (the state rows): DiffWorldGlobals' baseline, each
// answered global's form id to its value at its last answer or the last
// reset, and one answer's bound, skymp-wire's WORLD_GLOBALS (the
// WorldGlobal message's entries, the rung 4 plan's 1(b)). The native runs on
// the OnUpdate thread alone; the lock is for any other caller
constexpr size_t kWorldGlobalsPerAnswer = 512;
std::mutex g_worldGlobalsMutex;
std::unordered_map<uint32_t, float> g_worldGlobalsBaseline;

// `exclude` read as comma-separated hex form ids, "0x" optional and spaces
// allowed around each; a token that is no hex id is skipped
std::unordered_set<uint32_t> ParseHexIds(std::string_view text)
{
  std::unordered_set<uint32_t> ids;
  size_t start = 0;
  while (start <= text.size()) {
    size_t end = text.find(',', start);
    if (end == std::string_view::npos) {
      end = text.size();
    }
    std::string_view token = text.substr(start, end - start);
    while (!token.empty() && (token.front() == ' ' || token.front() == '\t')) {
      token.remove_prefix(1);
    }
    while (!token.empty() && (token.back() == ' ' || token.back() == '\t')) {
      token.remove_suffix(1);
    }
    if (token.size() > 2 && token[0] == '0' &&
        (token[1] == 'x' || token[1] == 'X')) {
      token.remove_prefix(2);
    }
    if (!token.empty()) {
      uint32_t id = 0;
      const char* last = token.data() + token.size();
      const auto [ptr, ec] = std::from_chars(token.data(), last, id, 16);
      if (ec == std::errc() && ptr == last) {
        ids.insert(id);
      }
    }
    start = end + 1;
  }
  return ids;
}

// the walk itself, under the baseline's lock: every GLOB the data handler
// holds, the skipped ones counted for the reset's line
std::string DiffWorldGlobalsImpl(bool reset, std::string_view exclude)
{
  auto handler = RE::TESDataHandler::GetSingleton();
  if (!handler) {
    return "[]";
  }
  const std::unordered_set<uint32_t> excluded = ParseHexIds(exclude);
  std::lock_guard<std::mutex> lock(g_worldGlobalsMutex);
  if (reset) {
    g_worldGlobalsBaseline.clear();
  }
  std::string answer = "[";
  size_t entries = 0;
  size_t constants = 0;
  size_t skipped = 0;
  for (RE::TESGlobal* global : handler->GetFormArray<RE::TESGlobal>()) {
    if (!global) {
      continue;
    }
    if ((global->GetFormFlags() & RE::TESGlobal::RecordFlags::kConstant) !=
        0) {
      ++constants;
      continue;
    }
    const uint32_t id = global->GetFormID();
    const float value = global->value;
    if (excluded.count(id) != 0 || !std::isfinite(value)) {
      ++skipped;
      continue;
    }
    if (reset) {
      g_worldGlobalsBaseline[id] = value;
      continue;
    }
    const auto it = g_worldGlobalsBaseline.find(id);
    if (it != g_worldGlobalsBaseline.end() && it->second == value) {
      continue;
    }
    if (entries == kWorldGlobalsPerAnswer) {
      // the rest keep their baseline, so a later call answers them
      break;
    }
    answer += fmt::format("{}[{},{}]", entries == 0 ? "" : ",", id, value);
    g_worldGlobalsBaseline[id] = value;
    ++entries;
  }
  answer += "]";
  if (reset) {
    logger::info("[verb:world-globals] DiffWorldGlobals reset: {} global(s) "
                 "baselined; {} constant(s), {} excluded or non-finite "
                 "skipped",
                 g_worldGlobalsBaseline.size(), constants, skipped);
  }
  return answer;
}
}

// ADR-068 rung 4 (the state rows, amendment B): the world globals
// this seat's engine
// changed since its last answer, for the world streamer's WorldGlobal 80
// (skymp5-client's WorldGlobalService calls it with reset at the stream
// word, then once a second without, on the seat the server elected). The
// engine's GLOB array walked whole (TESDataHandler::GetFormArray,
// CommonLibSSE-NG include/RE/T/TESDataHandler.h:68-70 and :222-224, over the
// handler's formArrays, :170): a constant (TESGlobal::RecordFlags::kConstant,
// TESGlobal.h:28, read on TESForm::GetFormFlags, TESForm.h:287), an id in
// `exclude` and a non-finite value skipped, every other value
// (TESGlobal::value, TESGlobal.h:45) held to the baseline. Runs inside
// TESModPlatform.Add's Call on the OnUpdate thread (callNative's direct
// path, ScriptState.h's note), and no C++ exception leaves it: a throw
// answers "[]", the reason logged
RE::BSFixedString TESModPlatform::DiffWorldGlobals(IVM* vm, StackID stackId,
                                                   RE::StaticFunctionTag*,
                                                   bool reset,
                                                   std::string_view exclude)
{
  try {
    return RE::BSFixedString(DiffWorldGlobalsImpl(reset, exclude));
  } catch (const std::exception& e) {
    logger::error("[verb:world-globals] DiffWorldGlobals threw: {}", e.what());
  } catch (...) {
    logger::error("[verb:world-globals] DiffWorldGlobals threw");
  }
  return RE::BSFixedString("[]");
}

bool TESModPlatform::Register(IVM* vm)
{
  TESModPlatform::onPapyrusUpdate = onPapyrusUpdate;

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<
      true, decltype(Add), int32_t, RE::StaticFunctionTag*, int32_t, int32_t,
      int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t,
      int32_t, int32_t>("Add", "TESModPlatform", Add));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<
      true, decltype(MoveRefrToPosition), void, RE::StaticFunctionTag*,
      RE::TESObjectREFR*, RE::TESObjectCELL*, RE::TESWorldSpace*, float, float,
      float, float, float, float>("MoveRefrToPosition", "TESModPlatform",
                                  MoveRefrToPosition));
  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SetWeaponDrawnMode), void,
                                     RE::StaticFunctionTag*, RE::Actor*, int>(
      "SetWeaponDrawnMode", "TESModPlatform", SetWeaponDrawnMode));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(GetNthVtableElement),
                                     int32_t, RE::StaticFunctionTag*,
                                     RE::TESForm*, int, int>(
      "GetNthVtableElement", "TESModPlatform", GetNthVtableElement));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(IsPlayerRunningEnabled),
                                     bool, RE::StaticFunctionTag*>(
      "IsPlayerRunningEnabled", "TESModPlatform", IsPlayerRunningEnabled));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(GetSkinColor),
                                     RE::BGSColorForm*, RE::StaticFunctionTag*,
                                     RE::TESNPC*>(
      "GetSkinColor", "TESModPlatform", GetSkinColor));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(CreateNpc), RE::TESNPC*,
                                     RE::StaticFunctionTag*>(
      "CreateNpc", "TESModPlatform", CreateNpc));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(EvaluateLeveledNpc),
                                     RE::TESNPC*, RE::StaticFunctionTag*,
                                     FixedString>(
      "EvaluateLeveledNpc", "TESModPlatform", EvaluateLeveledNpc));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SetNpcSex), void,
                                     RE::StaticFunctionTag*, RE::TESNPC*,
                                     int32_t>("SetNpcSex", "TESModPlatform",
                                              SetNpcSex));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SetNpcRace), void,
                                     RE::StaticFunctionTag*, RE::TESNPC*,
                                     RE::TESRace*>(
      "SetNpcRace", "TESModPlatform", SetNpcRace));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SetNpcSkinColor), void,
                                     RE::StaticFunctionTag*, RE::TESNPC*,
                                     int32_t>(
      "SetNpcSkinColor", "TESModPlatform", SetNpcSkinColor));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SetNpcHairColor), void,
                                     RE::StaticFunctionTag*, RE::TESNPC*,
                                     int32_t>(
      "SetNpcHairColor", "TESModPlatform", SetNpcHairColor));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(ResizeHeadpartsArray),
                                     void, RE::StaticFunctionTag*, RE::TESNPC*,
                                     int32_t>(
      "ResizeHeadpartsArray", "TESModPlatform", ResizeHeadpartsArray));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(ResizeTintsArray), void,
                                     RE::StaticFunctionTag*, int32_t>(
      "ResizeTintsArray", "TESModPlatform", ResizeTintsArray));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SetFormIdUnsafe), void,
                                     RE::StaticFunctionTag*, RE::TESForm*,
                                     int32_t>(
      "SetFormIdUnsafe", "TESModPlatform", SetFormIdUnsafe));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(ClearTintMasks), void,
                                     RE::StaticFunctionTag*, RE::Actor*>(
      "ClearTintMasks", "TESModPlatform", ClearTintMasks));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(PushTintMask), void,
                                     RE::StaticFunctionTag*, RE::Actor*,
                                     int32_t, uint32_t, FixedString>(
      "PushTintMask", "TESModPlatform", PushTintMask));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<
      true, decltype(AddItemEx), void, RE::StaticFunctionTag*,
      RE::TESObjectREFR*, RE::TESForm*, int32_t, float, RE::EnchantmentItem*,
      int32_t, bool, float, FixedString, int32_t, RE::AlchemyItem*, int32_t>(
      "AddItemEx", "TESModPlatform", AddItemEx));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(UpdateEquipment), void,
                                     RE::StaticFunctionTag*, RE::Actor*,
                                     RE::TESForm*, bool>(
      "UpdateEquipment", "TESModPlatform", UpdateEquipment));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(PushWornState), void,
                                     RE::StaticFunctionTag*, bool, bool>(
      "PushWornState", "TESModPlatform", PushWornState));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(PushOwner), void,
                                     RE::StaticFunctionTag*, RE::TESForm*>(
      "PushOwner", "TESModPlatform", PushOwner));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(ResetContainer), void,
                                     RE::StaticFunctionTag*, RE::TESForm*>(
      "ResetContainer", "TESModPlatform", ResetContainer));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(BlockPapyrusEvents), void,
                                     RE::StaticFunctionTag*, bool>(
      "BlockPapyrusEvents", "TESModPlatform", BlockPapyrusEvents));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<
      true, decltype(CreateReferenceAtLocation), RE::TESObjectREFR*,
      RE::StaticFunctionTag*, RE::TESForm*, RE::TESObjectCELL*,
      RE::TESWorldSpace*, float, float, float, float, float, float, bool>(
      "CreateReferenceAtLocation", "TESModPlatform",
      CreateReferenceAtLocation));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(CloseMenu), void,
                                     RE::StaticFunctionTag*, std::string_view>(
      "CloseMenu", "TESModPlatform", CloseMenu));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SetCellHosted), void,
                                     RE::StaticFunctionTag*, int32_t, bool>(
      "SetCellHosted", "TESModPlatform", SetCellHosted));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SetGameDaysPassed), void,
                                     RE::StaticFunctionTag*, float>(
      "SetGameDaysPassed", "TESModPlatform", SetGameDaysPassed));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<
      true, decltype(LaunchArrow), bool, RE::StaticFunctionTag*, RE::Actor*,
      RE::TESObjectWEAP*, RE::TESAmmo*, float, float, float>(
      "LaunchArrow", "TESModPlatform", LaunchArrow));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(LaunchArrowAt), bool,
                                     RE::StaticFunctionTag*, RE::Actor*,
                                     RE::TESObjectWEAP*, RE::TESAmmo*, float,
                                     float, float, float, float, float>(
      "LaunchArrowAt", "TESModPlatform", LaunchArrowAt));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(GetFavorites),
                                     std::vector<int32_t>,
                                     RE::StaticFunctionTag*>(
      "GetFavorites", "TESModPlatform", GetFavorites));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SetFavorite), bool,
                                     RE::StaticFunctionTag*, RE::TESForm*,
                                     int32_t>("SetFavorite", "TESModPlatform",
                                              SetFavorite));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(GetActorValueBases),
                                     std::vector<float>,
                                     RE::StaticFunctionTag*>(
      "GetActorValueBases", "TESModPlatform", GetActorValueBases));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SetActorValueBase), bool,
                                     RE::StaticFunctionTag*, int32_t, float>(
      "SetActorValueBase", "TESModPlatform", SetActorValueBase));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(GetPlayerProgress),
                                     std::vector<float>,
                                     RE::StaticFunctionTag*>(
      "GetPlayerProgress", "TESModPlatform", GetPlayerProgress));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SetPlayerSkill), bool,
                                     RE::StaticFunctionTag*, int32_t, float,
                                     float, float, int32_t>(
      "SetPlayerSkill", "TESModPlatform", SetPlayerSkill));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SetPlayerExperience), bool,
                                     RE::StaticFunctionTag*, float, float,
                                     int32_t>(
      "SetPlayerExperience", "TESModPlatform", SetPlayerExperience));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SetPotionEffectsBlocked),
                                     void, RE::StaticFunctionTag*, bool>(
      "SetPotionEffectsBlocked", "TESModPlatform", SetPotionEffectsBlocked));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(ModPlayerActorValue), bool,
                                     RE::StaticFunctionTag*, int32_t, float>(
      "ModPlayerActorValue", "TESModPlatform", ModPlayerActorValue));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<
      true, decltype(ApplyArtObject), bool, RE::StaticFunctionTag*,
      RE::TESObjectREFR*, RE::BGSArtObject*, float>(
      "ApplyArtObject", "TESModPlatform", ApplyArtObject));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(StopArtObject), bool,
                                     RE::StaticFunctionTag*,
                                     RE::TESObjectREFR*, RE::BGSArtObject*>(
      "StopArtObject", "TESModPlatform", StopArtObject));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(PlayPickUpSound), bool,
                                     RE::StaticFunctionTag*, RE::Actor*,
                                     RE::TESForm*, bool>(
      "PlayPickUpSound", "TESModPlatform", PlayPickUpSound));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(EscapeAtDoor), bool,
                                     RE::StaticFunctionTag*,
                                     RE::TESObjectREFR*, RE::TESObjectREFR*>(
      "EscapeAtDoor", "TESModPlatform", EscapeAtDoor));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(IsPlayerEscaping), bool,
                                     RE::StaticFunctionTag*>(
      "IsPlayerEscaping", "TESModPlatform", IsPlayerEscaping));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(ClearPlayerEscaping), bool,
                                     RE::StaticFunctionTag*>(
      "ClearPlayerEscaping", "TESModPlatform", ClearPlayerEscaping));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(Stagger), bool,
                                     RE::StaticFunctionTag*, RE::Actor*, float,
                                     RE::Actor*>("Stagger", "TESModPlatform",
                                                 Stagger));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SendStoryChangeLocation),
                                     bool, RE::StaticFunctionTag*, RE::Actor*,
                                     RE::BGSLocation*, RE::BGSLocation*>(
      "SendStoryChangeLocation", "TESModPlatform", SendStoryChangeLocation));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<
      true, decltype(SuppressQuestStageFragment), bool, RE::StaticFunctionTag*,
      RE::TESQuest*, int32_t>("SuppressQuestStageFragment", "TESModPlatform",
                              SuppressQuestStageFragment));

  vm->BindNativeMethod(new RE::BSScript::NativeFunction<
                       true, decltype(ReleaseQuestStageFragment), bool,
                       RE::StaticFunctionTag*, RE::TESQuest*, int32_t>(
    "ReleaseQuestStageFragment", "TESModPlatform", ReleaseQuestStageFragment));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SerializeChangeForm),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     RE::TESObjectREFR*>(
      "SerializeChangeForm", "TESModPlatform", SerializeChangeForm));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(ApplyChangeForm),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     RE::TESObjectREFR*, std::string_view,
                                     int32_t, int32_t, std::string_view>(
      "ApplyChangeForm", "TESModPlatform", ApplyChangeForm));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(ApplyChangeFormResult),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     RE::TESObjectREFR*>(
      "ApplyChangeFormResult", "TESModPlatform", ApplyChangeFormResult));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SerializeScriptState),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     RE::TESObjectREFR*>(
      "SerializeScriptState", "TESModPlatform", SerializeScriptState));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(ApplyScriptState),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     RE::TESObjectREFR*, std::string_view>(
      "ApplyScriptState", "TESModPlatform", ApplyScriptState));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SerializeGraphState),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     RE::TESObjectREFR*>(
      "SerializeGraphState", "TESModPlatform", SerializeGraphState));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(ApplyGraphState),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     RE::TESObjectREFR*, std::string_view>(
      "ApplyGraphState", "TESModPlatform", ApplyGraphState));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<
      true, decltype(SendScriptEvent), RE::BSFixedString,
      RE::StaticFunctionTag*, RE::TESObjectREFR*, std::string_view, bool>(
      "SendScriptEvent", "TESModPlatform", SendScriptEvent));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SendTriggerEvent),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     RE::TESObjectREFR*, std::string_view,
                                     RE::TESObjectREFR*>(
      "SendTriggerEvent", "TESModPlatform", SendTriggerEvent));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(TriggerWord),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     RE::TESObjectREFR*, int32_t>(
      "TriggerWord", "TESModPlatform", TriggerWord));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(ArmActivation),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     RE::TESObjectREFR*, RE::TESObjectREFR*>(
      "ArmActivation", "TESModPlatform", ArmActivation));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SendObjectEvent),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     RE::TESObjectREFR*, std::int32_t,
                                     RE::TESObjectREFR*, RE::TESForm*,
                                     RE::TESForm*, std::int32_t, std::int32_t>(
      "SendObjectEvent", "TESModPlatform", SendObjectEvent));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(SendHeardAnimation),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     RE::TESObjectREFR*, RE::TESObjectREFR*,
                                     std::string_view>(
      "SendHeardAnimation", "TESModPlatform", SendHeardAnimation));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(ReplayHeldEntries),
                                     RE::BSFixedString,
                                     RE::StaticFunctionTag*>(
      "ReplayHeldEntries", "TESModPlatform", ReplayHeldEntries));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(ReadScriptVariables),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     std::string_view>(
      "ReadScriptVariables", "TESModPlatform", ReadScriptVariables));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(WriteScriptVariables),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     std::string_view>(
      "WriteScriptVariables", "TESModPlatform", WriteScriptVariables));

  vm->BindNativeMethod(
    new RE::BSScript::NativeFunction<true, decltype(DiffWorldGlobals),
                                     RE::BSFixedString, RE::StaticFunctionTag*,
                                     bool, std::string_view>(
      "DiffWorldGlobals", "TESModPlatform", DiffWorldGlobals));

  static LoadGameEvent loadGameEvent;

  return true;
}
