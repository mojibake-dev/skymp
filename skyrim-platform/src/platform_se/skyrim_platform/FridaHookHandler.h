#pragma once

namespace Frida {
typedef struct _InvocationListener InvocationListener;

struct _InvocationListener
{
  GObject parent;
  guint num_calls;
};

enum HookID
{
  HOOK_SEND_ANIMATION_EVENT,
  DRAW_SHEATHE_WEAPON_ACTOR,
  DRAW_SHEATHE_WEAPON_PC,
  QUEUE_NINODE_UPDATE,
  APPLY_MASKS_TO_RENDER_TARGET,
  RENDER_CURSOR_MENU,
  SEND_EVENT,
  SEND_EVENT_ALL,
  CONSOLE_VPRINT,
  NATIVE_FUNCTION_CTOR,
  // ActorMediator::PerformAction, the engine's action entry
  HOOK_PERFORM_ACTION,
  // every projectile launch
  HOOK_PROJECTILE_LAUNCH,
  // and an arrow's final angles on its first update
  HOOK_PROJECTILE_INIT_VELOCITY,
  // where a
  // target-location cast places its explosion
  HOOK_PLACE_AREA_EFFECT,
  // the engine's reanimation of a body
  // (Address Library 38820)
  HOOK_REANIMATE,
  // the player's character controller's
  // contact with a prop's body (Address Library 79131)
  HOOK_PROP_CONTACT,
  // ADR-059 decision 3: a world object's
  // NiControllerManager sequence as the engine plays it
  // (TESObjectREFR::PlayAnimation_Impl, CommonLibSSE-NG Offsets.h:546)
  HOOK_PLAY_ANIMATION,
  // the rune's glyph: the engine's decal
  // placement after a target-location launch (Address Library 44186)
  HOOK_RUNE_DECAL,
  // reserved: the flip's 24 Papyrus native entry hooks (ADR-062
  // decision 2), retired by ADR-068's one seam (rung 2) on the dispatch
  // below; the value is never reused and the ids after it keep theirs
  HOOK_SCRIPT_NATIVE,
  // reserved: the attach on the VM's one native dispatch,
  // NativeFunctionBase::Call (Address Library 104651), until rung 2's last
  // commit replaced the function through HookHandler::Replace, which takes
  // no id (ScriptNatives.cpp); the value is never reused
  HOOK_NATIVE_CALL,
  // Beside HOOK_PROP_CONTACT (the ids
  // after the reserved two, so every id above keeps its value): ADR-071
  // rung 3's three brackets, the frames on an impulse's own thread that name
  // its cause at the replaced ScaleGameplayImpulseForce and
  // AddExplosionImpulse (FridaHooks.cpp): Explosion::Update, every distinct
  // Projectile::ProcessImpacts (one id, attached at each address), and
  // ConeProjectile::HandleHits
  HOOK_IMPULSE_EXPLOSION,
  HOOK_IMPULSE_IMPACTS,
  HOOK_IMPULSE_CONE,
  // ADR-094: the say call (Address Library 39333) a flee or trespass bark
  // aims at its game's player, aimed at the player nearest the speaker
  // (BarkTarget.h, Hooks.cpp)
  HOOK_BARK_SAY,
  // ADR-094: the second say wrapper (Address Library 39162) a greeting
  // speaks to its game's player through, spoken to the player nearest the
  // speaker (BarkTarget.h, Hooks.cpp)
  HOOK_GREETING_SAY,
  // ADR-063: a crime's reaction claimed at this game's alarm (CrimeClaim.h,
  // Hooks.cpp): Actor::StealAlarm (37422) for its thief, the steal warning
  // (37556), the crime reaction (37554) and the crime handed to a
  // witness's process (39557); the reaction and the hand-out are replaced
  // since no figure takes a crime (CrimeWitness.h), their ids kept unused
  HOOK_CRIME_STEAL_ALARM,
  HOOK_CRIME_WARNING,
  HOOK_CRIME_REACTION,
  HOOK_CRIME_REACT_TO,
  // ADR-063: a barter's fill (the merchant inventory, Address Library 13770):
  // the server's recorded restock day laid as the vendor faction's last
  // reset day before the fill, and the fill's restock reported (Hooks.cpp)
  HOOK_BARTER_FILL,
  // the lockpicking menu's caught roll (51981): its thread marked while it
  // runs, so its one call to the highest detection (41408) leaves another
  // player's figure out (CrimeWitness.h, FridaHooks.cpp)
  HOOK_CAUGHT_ROLL,
  HOOK_TRESPASS_PACKAGE,
  // ADR-063: a package's target resolved to a handle (Address Library
  // 29846): a quest's package that names the player resolves, on an NPC
  // this game runs, to the quest's acting player's figure when that player
  // is another (PackageTargetRoute.h, Hooks.cpp)
  HOOK_PACKAGE_TARGET
};

struct Hook
{
  Hook(std::function<void(GumInvocationContext*)> enter,
       std::function<void(GumInvocationContext*)> leave)
    : onEnter(enter)
    , onLeave(leave)
  {
  }
  std::function<void(GumInvocationContext*)> onEnter;
  std::function<void(GumInvocationContext*)> onLeave;
};

class HookHandler
{
public:
  static HookHandler* GetSingleton()
  {
    static HookHandler singleton;
    return &singleton;
  }

  bool Attach(HookID id, uintptr_t address);
  void Install(HookID id, uintptr_t address, std::shared_ptr<Hook> hook);
  // Register the hook's callbacks without an address, at plugin load, so a
  // later Attach (kDataLoaded, when the entries are known) never inserts
  // into the map the live hooks read (ADR-062 slice 1b's review: the
  // map is unguarded and a Robin Hood insert moves entries)
  void Register(HookID id, std::shared_ptr<Hook> hook);
  // Replace the function at address with replacement (Gum's
  // gum_interceptor_replace, frida-gum 16.0.19 gum/guminterceptor.h:49-51),
  // the original left callable through *original; false when Gum refused
  // (the first replace-style hook)
  bool Replace(uintptr_t address, void* replacement, void** original);
  auto GetHooks() { return &hooks; }
  std::function<void(GumInvocationContext*)> GetHookEnterFunction(HookID id);
  std::function<void(GumInvocationContext*)> GetHookLeaveFunction(HookID id);

private:
  HookHandler();

  // with current impl this detaches all hooks
  void Detach()
  {
    gum_interceptor_begin_transaction(_interceptor);
    gum_interceptor_detach(_interceptor, _listener);
    gum_interceptor_end_transaction(_interceptor);
  }

  robin_hood::unordered_map<HookID, std::shared_ptr<Hook>> hooks;

  GumInterceptor* _interceptor;
  GumInvocationListener* _listener;
};
}
