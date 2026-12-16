
/* eslint-disable @typescript-eslint/adjacent-overload-signatures */
/* eslint-disable @typescript-eslint/no-namespace */
// Generated automatically. Do not edit.

export declare class PapyrusObject {
  static from(papyrusObject: PapyrusObject | null): PapyrusObject | null
}
export type PapyrusValue = PapyrusObject | number | string | boolean | null | PapyrusValue[]
export declare function printConsole(...arguments: unknown[]): void
export declare function writeLogs(pluginName: string, ...arguments: unknown[]): void
export declare function setPrintConsolePrefixesEnabled(enabled: boolean): void
export declare function callNative(className: string, functionName: string, self?: PapyrusObject, ...args: PapyrusValue[]): PapyrusValue
export declare function getJsMemoryUsage(): number
export declare function getPluginSourceCode(pluginName: string, overrideFolder?: string): string // overrideFolder is relative to Data/Platform
export declare function writePlugin(pluginName: string, newSources: string, overrideFolder?: string): string // overrideFolder is relative to Data/Platform
export declare function getPlatformVersion(): string
export declare function disableCtrlPrtScnHotkey(): void
export declare function blockPapyrusEvents(block: boolean): void
export declare function sendIpcMessage(targetSystemName: string, message: ArrayBuffer): void
export declare function encodeUtf8(text: string): ArrayBuffer
export declare function decodeUtf8(buffer: ArrayBuffer): string
export declare let storage: Record<string, unknown>
export declare let settings: Record<string, Record<string, unknown>>

export declare function on(eventName: 'update', callback: () => void): EventHandle
export declare function once(eventName: 'update', callback: () => void): EventHandle

export declare function on(eventName: 'tick', callback: () => void): EventHandle
export declare function once(eventName: 'tick', callback: () => void): EventHandle

export interface IpcMessageEvent {
  sourceSystemName: string
  message: ArrayBuffer
}

export declare function on(eventName: 'ipcMessage', callback: (event: IpcMessageEvent) => void): EventHandle
export declare function once(eventName: 'ipcMessage', callback: (event: IpcMessageEvent) => void): EventHandle

export interface Face {
  hairColor: number
  bodySkinColor: number
  headTextureSetId: number
  headPartIds: number[]
  presets: number[]
  isFemale?: boolean
}

export interface ChangeFormNpc {
  raceId?: number
  name?: string
  face?: Face
}

export declare function loadGame(pos: number[], angle: number[], worldOrCell: number, changeFormNpc?: ChangeFormNpc, loadOrder?: string[], time?: { seconds: number, minutes: number, hours: number }): void

export declare function worldPointToScreenPoint(...args: number[][]): number[][]

export type PacketType = 'message' | 'disconnect' | 'connectionAccepted' | 'connectionFailed' | 'connectionDenied'

// Available only if multiplayer is installed on user's machine
interface MpClientPlugin {
  getVersion(): string
  createClient(host: string, port: number): void
  destroyClient(): void
  isConnected(): boolean
  tick(tickHandler: (packetType: PacketType, rawContent: ArrayBuffer | null, error: string) => void): void
  send(jsonContent: string, reliable: boolean): void
  sendRaw(data: ArrayBuffer, size: number, reliable: boolean): void
  // the quit thunk ends the process after the client's teardown instead of the engine's crashing shutdown; the fork's dist alone
  setQuitFastExit(fastExit: boolean): void
}
export declare let mpClientPlugin: MpClientPlugin

export interface Browser {
  setVisible(visible: boolean): void
  isVisible(): boolean
  setFocused(focused: boolean): void
  isFocused(): boolean
  loadUrl(url: string): void
  executeJavaScript(src: string): void
}
export declare let browser: Browser

export interface Win32 {
  loadUrl(url: string): void
  exitProcess(): void
}
export declare let win32: Win32

export interface ExtraData {
  type: 'Health' | 'Count' | 'Enchantment' | 'Charge' | 'TextDisplayData' | 'Soul' | 'Poison' | 'Worn' | 'WornLeft' | 'Ownership'
}
export interface ExtraHealth extends ExtraData {
  type: 'Health'
  health: number
}
export interface ExtraCount extends ExtraData {
  type: 'Count'
  count: number
}
export interface ExtraEnchantment extends ExtraData {
  type: 'Enchantment'
  enchantmentId: number
  maxCharge: number
  removeOnUnequip: boolean
}
export interface ExtraCharge extends ExtraData {
  type: 'Charge'
  charge: number
}
export interface ExtraTextDisplayData extends ExtraData {
  type: 'TextDisplayData'
  name: string
}
export interface ExtraSoul extends ExtraData {
  type: 'Soul'
  soul: 0 | 1 | 2 | 3 | 4 | 5
}
export interface ExtraPoison extends ExtraData {
  type: 'Poison'
  poisonId: number
  count: number
}
export interface ExtraWorn extends ExtraData {
  type: 'Worn'
}
export interface ExtraWornLeft extends ExtraData {
  type: 'WornLeft'
}
export interface ExtraOwnership extends ExtraData {
  type: 'Ownership'
  owner: number
}
export type BaseExtraList = ExtraData[]
export interface InventoryChangesEntry {
  countDelta: number
  baseId: number
  extendDataList: BaseExtraList[]
}
export declare let getExtraContainerChanges: (objectReferenceId: number) => InventoryChangesEntry[] | null

export interface InventoryEntry {
  count: number
  baseId: number
}
export declare let getContainer: (baseId: number) => InventoryEntry[]

export interface ActivateEvent {
  target: ObjectReference
  caster: ObjectReference
  isCrimeToActivate: boolean
}

export interface MoveAttachDetachEvent {
  movedRef: ObjectReference
  isCellAttached: boolean
}
export interface WaitStopEvent {
  isInterrupted: boolean
}
export interface ObjectLoadedEvent {
  object: Form
  isLoaded: boolean
}
export interface LockChangedEvent {
  lockedObject: ObjectReference
}

export interface CellFullyLoadedEvent {
  cell: Cell
}

export interface GrabReleaseEvent {
  refr: ObjectReference
  isGrabbed: boolean
}

export interface SwitchRaceCompleteEvent {
  subject: ObjectReference
}

export interface UniqueIDChangeEvent {
  oldBaseID: number
  newBaseID: number
  oldUniqueID: number
  newUniqueID: number
}

export interface TrackedStatsEvent {
  statName: string
  newValue: number
}

export interface InitScriptEvent {
  initializedObject: ObjectReference
}

export interface ResetEvent {
  object: ObjectReference
}

export interface CombatEvent {
  target: ObjectReference
  actor: ObjectReference
  isCombat: boolean
  isSearching: boolean
}

export interface DeathEvent {
  actorDying: ObjectReference
  actorKiller: ObjectReference
}

export interface ContainerChangedEvent {
  oldContainer: ObjectReference
  newContainer: ObjectReference
  baseObj: Form
  numItems: number
  uniqueID: number
  reference: ObjectReference
}

export interface HitEvent {
  target: ObjectReference
  aggressor: ObjectReference
  source: Form
  projectile: Projectile
  isPowerAttack: boolean
  isSneakAttack: boolean
  isBashAttack: boolean
  isHitBlocked: boolean
}

export interface EquipEvent {
  actor: ObjectReference
  baseObj: Form
  uniqueId: number
  originalRefr: ObjectReference
}

export interface ActiveEffectApplyRemoveEvent {
  effect: MagicEffect
  // the spell that applied the effect (the active effect's own),
  // null when none is found
  spell: Form | null
  caster: ObjectReference
  target: ObjectReference
}

// a player's conjured atronach as an owned actor: a summon effect (archetype kSummonCreature, 18) whose actor the engine has placed, raised once, on an update task, from the first SummonCreatureEffect::Update after the actor appears (the effect's commandedActor, or the caster's commandedActors entry naming the effect); hooked in native on the effect's own vtable, so it runs for summon effects alone. Every caster's; casterId and summonId the form ids read then, durationS and elapsedS the active effect's own
export interface SummonStartEvent {
  caster: Actor
  summon: Actor
  effect: MagicEffect
  spell: Form | null
  casterId: number
  summonId: number
  durationS: number
  elapsedS: number
}

// the end of a summon effect that raised summonStart, from its SummonCreatureEffect::Finish before the engine's runs; a form the game no longer has is null (the engine's Finish deletes the summon), its id kept
export interface SummonEndEvent {
  caster: Actor | null
  summon: Actor | null
  effect: MagicEffect | null
  casterId: number
  summonId: number
}

// this game's player arrested, raised on an update task from PlayerCharacter::GoToPrison's entry (a real jail only), before the engine strips and moves the player, so it reaches scripts ahead of the strip's containerChanged events; days is the sentence by the engine's own rule (the faction's crime gold over the GMST iCrimeDaysInPrisonMod, at least 1, at most iCrimeMaxNumberofDaysinJail)
export interface ArrestEvent {
  faction: Faction
  factionId: number
  days: number
}

// this game's player escaped a jail: the engine's own PlayerCharacter::SetEscaping ran with its escape set (a load door activated while jailed), raised on an update task after it; the faction is the hold whose sentence it left
export interface EscapeEvent {
  faction: Faction
  factionId: number
}

// the player asked the jail's bed to serve the sentence; the engine's ServePrisonTime does not run (its time skip is one player's, which the shared clock never takes), so the sentence is waited out
export interface ServePrisonTimeEvent {
  factionId: number
  days: number
}

// this game's player's crime gold for a faction changed (PlayerCharacter's SetCrimeGoldValue, ModCrimeGoldValue, RemoveCrimeGoldValue or ClearAllCrimeGold ran), raised on an update task after the engine's change; read the faction's crime gold to know it
export interface CrimeGoldEvent {
  faction: Faction
  factionId: number
  // the gold the engine's PayFine took from the player, on the one event that follows a paid fine
  paidGold?: number
}

// this game's player's engine picked a world reference up (PlayerCharacter's PickUpObject: an activation's default processing, the Book Menu's Take), raised on an update task after the move: the reference, the base and count the player's inventory gained, and the owner the engine marked the stack with, 0 for none
export interface PickUpObjectEvent {
  refId: number
  baseId: number
  count: number
  ownerId: number
}

export interface MenuOpenEvent {
  name: string
}

export interface MenuCloseEvent {
  name: string
}

export interface MagicEffectApplyEvent {
  activeEffect: ActiveMagicEffect
  effect: MagicEffect
  // the spell that applied the effect (the newest of it by the
  // caster on the target), null when none is found
  spell: Form | null
  caster: ObjectReference
  target: ObjectReference
}

export interface BrowserMessageEvent {
  arguments: unknown[]
}

/*
 * Note: The message text can contain any characters, including `'` `"` `\`.
 * Before sending the text to the browser using "browser.executeJavaScript", it should be escaped.
 */
export interface ConsoleMessageEvent {
  message: string
}

export interface SpellCastEvent {
  caster: Actor
  target: ObjectReference | null
  spell: Spell
  isDualCasting: boolean
  castingSource: SpellType
  aimAngle: number
  aimHeading: number
}

// an action the player's actor performed, as the hook on the engine's action entry reports it; ADR-050: an actor this game hosts (setHosted) is reported the same way, actor null (no form lookup on the event's thread) and actorId its form id (0x14 for the player)
export interface ActionPerformedEvent {
  actor: Actor | null
  actorId: number
  action: number
  idle: number
  eventName: string
  type: number
  variables: ActorAnimationVariables
}
// ADR-034: one of SKSE's action events for the player (CommonLibSSE-NG include/SKSE/Events.h: type 0 weapon swing, 1 spell cast, 2 spell fire, 3 voice cast, 4 voice fire, 5 bow draw, 6 bow release, 7 begin draw, 8 end draw, 9 begin sheathe, 10 end sheathe; slot 0 left, 1 right, 2 voice; sourceForm the spell, shout or weapon's form id, 0 for none), raised on the next tick; no game call in its handler
export interface SkseActionEvent {
  actor: Actor;
  type: number;
  slot: number;
  sourceForm: number;
}
// a projectile the engine launched (Projectile::Launch's LaunchData, CommonLibSSE-NG include/RE/P/Projectile.h:78-107), raised on the next tick for every shooter: the arrow's or spell's origin and angles as the engine used them. No game call in its handler
export interface ProjectileLaunchedEvent {
  shooter: number;
  projectile: number;
  weapon: number;
  ammo: number;
  spell: number;
  castingSource: number;
  originX: number;
  originY: number;
  originZ: number;
  angleX: number;
  angleZ: number;
  power: number;
  useOrigin: boolean;
  // LaunchData's contactNormal (the pick's normal a target-location launch carries; (0, 0, 1) for a launch with no pick)
  contactNormalX: number;
  contactNormalY: number;
  contactNormalZ: number;
}
// for the rune's glyph on the observer: the engine's decal placement for the player's own target-location launch (the fork's hook on Address Library 44186): the projectile's base form, the pick's position, its unit normal and the surface's material id. No game call in its handler
export interface RuneDecalEvent {
  projectile: number;
  originX: number;
  originY: number;
  originZ: number;
  normalX: number;
  normalY: number;
  normalZ: number;
  materialId: number;
}
// an arrow's flight as it starts (its first update's angles, after the player's auto-aim), for the player's and the figures' arrows, raised on the next tick. No game call in its handler
export interface ProjectileFlightEvent {
  shooter: number;
  projectile: number;
  weapon: number;
  ammo: number;
  spell: number;
  x: number;
  y: number;
  z: number;
  angleX: number;
  angleZ: number;
  power: number;
}
// ADR-058: the player's character controller met a prop's Havok body (the fork's hook on the proxy controller's contact callback), raised on the next tick, one per reference per 250 ms: the reference's form id, the body's collision layer (CommonLibSSE-NG include/RE/C/CollisionLayers.h: 4 clutter, 10 props) and its motion type (include/RE/H/hkpMotion.h: 1 dynamic, 4 keyframed, 5 fixed). Since ADR-071 rung 4, while setWorldBodyContacts(true) holds, also a body of a dynamic motion type (1, 2, 3 or 6) on any other layer (a world body's part, 29 clutter large, 32 a corpse's dead biped); never the player's own reference. No game call in its handler
export interface PropContactEvent {
  refrId: number;
  layer: number;
  motionType: number;
}
// ADR-071 rung 3: a reference with a Havok body, as propImpulse and readBodies' island name one: refrId its form id on this seat, formType its base's form type in FormType's numbers (an item's are FormTypeEx.isItem's; 34 Static, 36 MovableStatic, 43 an actor (its base, NPC_)), so the client tells its rows with no game call
export interface BodyRef {
  refrId: number;
  formType: number;
}
// ADR-071 decision 4 (rung 3, "caster only"): the bodies an impulse this seat's own cause gave pushed inside one engine frame, raised on the next tick at the frame's leave while setImpulseCauseRule(true) holds (the fork's replacements of TESHavokUtilities::ScaleGameplayImpulseForce and AddExplosionImpulse, Address Library 26004 and 26005, each judged by the innermost frame open on its thread: Explosion::Update, Projectile::ProcessImpacts or ConeProjectile::HandleHits). impact: this seat's impact number, from 1, the native line's "impact <n>". kind: the frame, 'explosion' an explosion's update (every body it pushes, one event), 'impacts' a projectile's impacts (an arrow, a bolt, a missile, a beam, a flame), 'cone' a shout's cone meeting one collidable (one event per collidable it pushes, so a shout raises several, across ticks). cause: the cause's form id on this seat (0x14 its own player, an actor it simulates; 0 for an explosion or projectile no actor owns, in a cell this seat hosts). refrs: each reference the cause pushed, once, in the order pushed, at most 16 (PropClaim v2's limit; a larger set comes as several events with one impact); every physics body: items, statics and ragdolls alike, never the player's own. A frame with no reference pushed raises nothing; so does an impulse another seat's cause gave (zeroed in native code) or one whose cause no seat's word names here (applied, unclaimed). A frame that pushes on every engine frame (a stream on a pile, unread) raises one each frame. No game call in its handler
export interface PropImpulseEvent {
  impact: number;
  kind: 'explosion' | 'impacts' | 'cone';
  cause: number;
  refrs: BodyRef[];
}

// A script's ObjectReference.PushActorAway in this game onto an actor another seat simulates (a puppet here), skipped by the platform's push hook (ScriptNatives.cpp, beside its skip of a player's figure) and raised on the next tick for the client to report (PushActor), so that actor's own simulator throws it. caster: the push's self (the script's caller, 0x14 this seat's own player); target: the pushed puppet; force: PushActorAway's force as the VM held it. No game call in its handler
export interface PushReportedEvent {
  caster: number;
  target: number;
  force: number;
}


// the player's UseSkill (the fork's hook on PlayerCharacter's vtable slot 0xF7, Address Library 40488), raised on the next tick once per landed hit, cast or craft: the skill as its actor value (CommonLibSSE-NG include/RE/A/ActorValues.h, 6 One-handed to 23 Enchanting), the action's base amount (the weapon's base damage for a melee hit) and the source form's id (0 for none). No game call in its handler
export interface SkillUseEvent {
  skill: number;
  points: number;
  source: number;
}
// ADR-068 (rung 2, the one seam): the calls this seat's scripts made in one frame on what this seat owns, raised at most once a frame (the platform's hook on NativeFunctionBase::Call judges every row of its table, wire-rules natives_table.rs read through skymp_wire.h, from the call's typed frame; ScriptNatives.cpp): an action row on a world object in a cell this game hosts (kind "action"); Actor.Kill and KillSilent, and ObjectReference.ProcessTrapHit (a trap's hit, its self the hit actor), on an actor it simulates or the player's own, and a trap family reference's SetDestroyed, SetMotionType and ApplyHavokImpulse (kind "state"); since rung 4 (the state rows, ADR-068 amendment B) the record rows on what this seat owns, with their args (kind "state"): ObjectReference.Enable, EnableNoWait, Disable, DisableNoWait and Delete, and Actor.SetFactionRank, ModFactionRank, RemoveFromFaction, RemoveFromAllFactions, SetCrimeFaction and SetRelationshipRank, on a world object in a cell this game hosts, an actor it simulates or the player's own (a game-file actor the server gave this seat no word on, neither hosted nor a puppet, by its cell's host), and on every seat ReferenceAlias.ForceRefTo and Clear (kind "everyone", self the alias's quest, with alias; a self whose handle names no alias of a quest never appears); and since rung 3 (the script record) any other owned state row's call as kind "touch", its args empty, once a frame per self and caller's self, only when one of the two is a world object (no actor, below 0xff000000) and never while setScriptRecordTouches(false) holds: the owner's mark that their scripts' state may have changed (the census counts the same call, so a touch is no count). cls and fn are the table's spelling; self the subject's form id (a static row's first argument: Debug.SendAnimationEvent's reference); args the call's arguments in order, each a boolean, a number, a string, { formId } (0 for None) or null (unread); caller and handler the calling script's type and function, "" when the native began its stack; callerSelf the calling script's reference's form id (the frame below the native's, its self), 0 for none; latent whether the native is latent; stackId the Papyrus stack. Since ADR-068 (the trigger's own calls from its firing seat) kind "look": while setTriggerLook(true) and setTriggerPresserRule(true) hold, a trap family trigger's own call on itself (callerSelf the trigger) within 10 s of an entry this seat's presser made (the presser rule's), on the action rows, ObjectReference.SetMotionType and ApplyHavokImpulse, and the look-only rows Sound.Play (self the Sound, the trigger its first argument, the source) and ObjectReference.CreateDetectionEvent (self the trigger, its first argument akOwner, the actor whose noise it is, as this seat names it: 0x14 for its own player; then aiSoundLevel), each still run on this seat; a look-only row never appears as any other kind. Kind "forward": a state row's call this seat's engine skipped (the scriptNonOwnerSkip lever's skip) on a subject another seat owns, from a stack only this seat runs (a dialogue, scene or package fragment, another player's relayed entry or press), with its args, for the server to send to that owner alone to run; since the one script channel a forward names its cause ({ kind, form, n }: 1 a quest stage, its quest and the fragment's stage, 2 a conversation line, 3 a scene, 4 a package, 5 a perk's or an interaction's event, each its root's form and 0, 6 another player's relayed entry or press, its subject and the relay's arm) and, inside another player's acting scope, acting, that player's server id. Kind "question": Actor.HasLOS on another player's figure inside that player's acting scope (a read only that player's own game can make), when the pair is due an ask (at most once in 5 s), self 0x14, args [{ formId }] the target, acting that player's server id; the call itself was answered from the look table (setPlayerLook). Kind "place" (ADR-063): a scene's own fragment's call of a row whose look column is the place (a render on this game's player's screen alone: a rumble, an image space, a fade, a message, the player's controls and camera), run here, self 0x14 for a static and the form for a method on one, with its cause the scene ({ kind 3, form, 0 }), for the client to send with its place. The platform's own calls (callNative, SpSnippets) never appear. No game call in its handler
export interface ScriptCallsEvent {
  calls: {
    cls: string;
    fn: string;
    kind: 'action' | 'state' | 'everyone' | 'touch' | 'look' | 'forward' | 'question' | 'place';
    self: number;
    args: (boolean | number | string | { formId: number } | null)[];
    caller: string;
    handler: string;
    callerSelf: number;
    latent: boolean;
    stackId: number;
    // ADR-068 rung 4 (AliasFill's reference half): on ReferenceAlias.ForceRefTo and Clear alone, the alias's id within the quest self names (the middle word of the alias's VM handle); absent from every other call
    alias?: number;
    // on an ObjectReference.AddItem of a leveled list on this seat's own player (self 0x14) alone, while the platform's scriptLeveledLandings holds (on unless false), what the engine's roll put in that player's inventory, read from the container events inside the call's AddItemFunctor: each base once (formId, a load-order form), its count summed, in landing order, at most 255; empty when the roll landed nothing. Such a call crosses at its functor's close, a few milliseconds after the call, not in the call's frame; absent from every other call
    landed?: { formId: number; count: number }[];
    // the one script channel: a forward's cause, and a forward's or a question's acting player by its server id
    cause?: { kind: number; form: number; n: number };
    acting?: number;
    // an owned latent action's call the seam answered at once (the reference's 3D not loaded on this seat, another player's press started its script, or this seat's graph is still owed plays answered before it), its play to be shown on this seat's graph; absent from every other call
    answered?: boolean;
  }[];
}
// ADR-068 (rung 2): the seam's census every 30 s, one row per counted kind of call: "Class.Name (platform)" (the platform's own call), "Class.Name (not hosted)" (a self this seat does not own), "Class.Name (local)" (a row that never crosses, an animation row on an actor), "Class.Name (unrelayable)", "Class.Name (unresolved)" (a subject that names no reference, or an alias row's self that names no alias of a quest), "Class.Name (frame mismatch)", "Class.Name (skipped)" (a non-owned state row's body skipped by the platform's scriptNonOwnerSkip lever, off by default: nonLatent skips a non-latent body, recorded a latent record row's too), "Class.Name (look)" (a trap family trigger's own call on itself queued as kind "look" in scriptCalls and run here, ADR-068), "Class.Name (effect)" (a PlaceAtMe of an activator, a static or a light on a self this seat does not own, run inside this seat's own player's effect, its result this seat's local helper; scriptEffectHelpers on unless false; and an actor's look row on a game-file actor this seat does not simulate, run inside an effect this seat's own player casts, queued in scriptCalls for the server to judge, ADR-068 decision 6), "Class.Name (effect ended)" (an actor's look row on a dead game-file actor this seat does not simulate, run by an ActiveMagicEffect script whose effect has ended, its handle the VM's empty one, queued in scriptCalls for the server to judge: vanilla ReanimateAshPile's TurnToAsh after its Waits; scriptEffectHelpers on unless false) and "Class.Name (helper)" (a call on such a helper, run here and crossing nowhere), "Class.Name (created)" (ADR-073 decision 13, the spell channel: a PlaceAtMe on this seat's own player inside an effect this seat runs for its own player, or a call on what such a placement returned, run here and queued in scriptCalls as kind "created" with its result as placed and its created arguments as localArgs, which the server maps to its copies; scriptCreatedChannel on unless false), the bare "Class.Name" (an owned self's state row, run here) and "Class.Name on <hex id>" or "Class.Name on others" for an everyone row's selves (a quest, a global; an alias row's calls cross in scriptCalls instead). Apart from the three look kinds, " (look)", the look case of " (effect)" and " (effect ended)", a call in scriptCalls is never counted here. No game call in its handler
export interface ScriptCensusEvent {
  rows: { row: string; count: number }[];
}
// ADR-068 (the presser rule): an OnTriggerEnter (enter true) or OnTriggerLeave (enter false) the engine raised to a world object's trigger with a presser this seat owns (its own player, 0x14; a live NPC it simulates that is no puppet; a body in a cell it hosts; a non-actor that is no trap body another seat streams), on a trap family trigger (family true) or on a scripted trigger in a cell this seat does not host, read by the Papyrus event gate from the engine's own argument while setTriggerPresserRule(true) holds, raised on the next tick: refrId the trigger's form id, presserId the presser's. The event itself goes on through the gate (a family trigger's runs here, a guest's world script stays blanked); an entry by a presser this seat does not own is blanked at the gate and raises nothing. No game call in its handler
export interface TriggerEntryEvent {
  refrId: number;
  presserId: number;
  enter: boolean;
  family: boolean;
  // ADR-063's toucher (setTriggerToucher(true)): this game's player entered a family trigger it does not hold, its enter held for the claim to send (PropClaim touch 4)
  claim?: boolean;
  // ADR-063's toucher: the last body left a family trigger this game holds, the release to send (PropClaim touch 5)
  emptied?: boolean;
}
// an OnAnimationEvent the Papyrus event gate blanked on a world object whose cell this game does not host, raised by this game's own player's graph for a registration that object's script made on the player: the object and the event's name. The game that runs the object's script hears it through the server. No game call in its handler
export interface HeardAnimationEvent {
  refrId: number;
  event: string;
}
// an event the engine sent to a furniture's own graph (a plain reference whose base is a FURN; the platform's hook on NotifyAnimationGraph), noted in native while setFurnitureAnimation(true) holds, under the platform's own call or not (Bleak Falls Temple's puzzle lever's 'Lever_PlayerPush' comes from TESFurniture::Activate's NoPlayer branch inside the client's own activate), and raised on the next tick, never through the sendAnimationEvent handlers: refrId the furniture's form id, event the graph event's name as the engine sent it, took the graph's answer. No game call in its handler
export interface FurnitureAnimationEvent {
  refrId: number;
  event: string;
  took: boolean;
}
// ADR-073 step 5a (decision 6: the seat that started a scene owns it, and the stage's cause seat owns a scene a fragment starts): a Scene.Start (forced false) or Scene.ForceStart (forced true) a script called on this seat, read by the seam at the native's dispatch and raised on the next tick: sceneId the scene's form id, acting the server id of the player whose seat's start it is, 0 for this seat's own start. Only a start that runs here is raised, and each is this seat's own (acting 0): one outside an acting scope, or inside a relayed trigger entry's scope, whose stages this seat's engine set; a start inside a scope rooted at a relay is skipped on this seat and never raised (ADR-073). No game call in its handler
export interface SceneStartEvent {
  sceneId: number;
  forced: boolean;
  acting: number;
}

export interface OpenCloseEvent {
  target: ObjectReference
  cause: ObjectReference | undefined
}

export interface QuestInitEvent {
  quest: Quest
}

// ADR-068 rung 5 (QuestCause.h): a quest's start, stop or stage with its cause as the seam read it at the call that made it: cause 'world' when a script's call with a world cause made it (a dialogue, scene, package or perk fragment, an interaction event, or a stage fragment whose stage a world cause or a timer set), 'seat' for the seat's own (lifecycle, cell load, the Story Manager, a direct timer, a magic effect, the UI, an engine start's start-up fragment, a stage set inside such a chain, or no script call at all); root the root frame of the stack that made the call, "<Script>.<Function>", empty for none; rootSelf that frame's self's form id (a scene fragment's scene, a quest fragment's quest), 0 for none; rootSceneLine true when that self is a scene's line, a topic info whose topic is a scene's (ADR-063), absent otherwise; each absent from an older platform
export interface QuestStartStopEvent {
  quest: Quest
  cause?: 'world' | 'seat'
  root?: string
  rootSelf?: number
  rootSceneLine?: boolean
}

export interface QuestStageEvent {
  quest: Quest
  stage: number
  cause?: 'world' | 'seat'
  root?: string
  rootSelf?: number
  rootSceneLine?: boolean
}

export interface TriggerEvent {
  target: ObjectReference
  cause: ObjectReference
}

export interface SleepStartEvent {
  startTime: number
  desiredStopTime: number
}

export interface SleepStopEvent {
  isInterrupted: boolean
}

export interface CellAttachDetachEvent {
  refr: ObjectReference
}

export interface WaitStartEvent {
  startTime: number
  desiredStopTime: number
}

export interface LocationChangedEvent {
  actor: Actor
  oldLoc: Location
  newLoc: Location
}

export interface BookReadEvent {
  book: Book
}

export interface PoisonAppliedEvent {
  weapon: Weapon | null
  poison: Potion | null
  count: number
}

export interface SellEvent {
  target: ObjectReference
  seller: ObjectReference
}

export interface FurnitureEvent {
  target: ObjectReference
  actor: ObjectReference
}

export interface WardHitEvent {
  target: ObjectReference
  caster: ObjectReference
  spell: Spell
  status: WardHitStatus
}

export interface PackageEvent {
  actor: ObjectReference
  package: Package
}

export interface EnterBleedoutEvent {
  actor: ObjectReference
}

export interface DestructionStageChangedEvent {
  target: ObjectReference
  oldStage: number
  newStage: number
}

export interface SceneActionEvent {
  actorAliasId: number
  actionIndex: number
  scene: Scene
  quest: Quest
}

// a spoken line begins on an actor this game hosts (setHosted); the speaker's form id, the topic info's and its parent topic's; filtered in native to the hosted set and the begin. Raised on the next tick, no game call in its handler
export interface TopicInfoEvent {
  speakerId: number
  topicInfo: number
  topic: number
}

export interface PlayerBowShotEvent {
  weapon: Weapon
  ammo: Ammo
  power: number
  isSunGazing: boolean
  aimAngle: number
  aimHeading: number
}

export interface FastTravelEnd {
  travelTimeGameHours: number
}

export interface PerkEntryRunEvent {
  cause: ObjectReference
  target: ObjectReference
  perk: Perk
  flag: number
}

export interface ActionEvent {
  actor: Actor
  source: Form
  slot: SlotType
}

export interface CameraStateChangedEvent {
  oldStateId: number
  newStateId: number
}

export interface CrosshairRefChangedEvent {
  reference: ObjectReference | undefined
}

export interface NiNodeUpdateEvent {
  reference: ObjectReference | undefined
}

export interface ModEvent {
  sender: Form
  eventName: string
  strArg: string
  numArg: number
}

export interface PositionPlayerEvent {
  eventType: PlayerPositionEventType
}

export interface FootstepEvent {
  tag: string
}

export interface TranslationEvent {
  reference: ObjectReference
}

export interface ButtonEvent {
  device: InputDeviceType
  code: DxScanCode
  userEventName: string
  value: number
  heldDuration: number
  isPressed: boolean
  isUp: boolean
  isDown: boolean
  isHeld: boolean
  isRepeating: boolean
}

export interface MouseMoveEvent {
  device: InputDeviceType
  code: DxScanCode
  userEventName: string
  inputX: number
  inputY: number
}

export interface ThumbstickEvent {
  device: InputDeviceType
  code: DxScanCode
  userEventName: string
  inputX: number
  inputY: number
  isLeft: boolean
  isRight: boolean
}

export interface KinectEvent {
  device: InputDeviceType
  code: DxScanCode
  userEventName: string
  heard: string
}

export interface DeviceConnectEvent {
  device: InputDeviceType
  isConnected: boolean
}

export interface EventHandle {
  uid: number
  eventName: string
}

export interface ActorKillEvent {
  killer: Actor
  victim: Actor
}

export interface BooksReadEvent {
  book: Book
}

export interface CriticalHitEvent {
  aggressor: ObjectReference
  weapon: Weapon
  isSneakHit: boolean
}

export interface DisarmedEvent {
  source: Actor
  target: Actor
}

export interface DragonSoulsGainedEvent {
  souls: number
}

export interface ItemHarvestedEvent {
  produceItem: Form
  harvester: Actor
}

export interface LevelIncreaseEvent {
  player: Actor
  newLevel: number
}

export interface LocationDiscoveryEvent {
  worldSpaceId: string
  name: string
  markerType: MarkerType
  isVisible: boolean
  canTravelTo: boolean
  isShowAllHidden: boolean
}

export interface ShoutAttackEvent {
  shout: Shout
}

export interface SkillIncreaseEvent {
  player: Actor
  actorValue: ActorValue
}

export interface SoulsTrappedEvent {
  trapper: Actor
  target: Actor
}

export interface SpellsLearnedEvent {
  spell: Spell
}

export declare function unsubscribe(handle: EventHandle): void

export declare function on(eventName: 'skyrimLoaded', callback: () => void): EventHandle
export declare function once(eventName: 'skyrimLoaded', callback: () => void): EventHandle

export declare function on(eventName: 'newGame', callback: () => void): EventHandle
export declare function once(eventName: 'newGame', callback: () => void): EventHandle

export declare function on(eventName: 'preLoadGame', callback: () => void): EventHandle
export declare function once(eventName: 'preLoadGame', callback: () => void): EventHandle

export declare function on(eventName: 'postLoadGame', callback: () => void): EventHandle
export declare function once(eventName: 'postLoadGame', callback: () => void): EventHandle

export declare function on(eventName: 'saveGame', callback: () => void): EventHandle
export declare function once(eventName: 'saveGame', callback: () => void): EventHandle

export declare function on(eventName: 'deleteGame', callback: () => void): EventHandle
export declare function once(eventName: 'deleteGame', callback: () => void): EventHandle

export declare function on(eventName: 'activate', callback: (event: ActivateEvent) => void): EventHandle
export declare function once(eventName: 'activate', callback: (event: ActivateEvent) => void): EventHandle

export declare function on(eventName: 'waitStop', callback: (event: WaitStopEvent) => void): EventHandle
export declare function once(eventName: 'waitStop', callback: (event: WaitStopEvent) => void): EventHandle

export declare function on(eventName: 'objectLoaded', callback: (event: ObjectLoadedEvent) => void): EventHandle
export declare function once(eventName: 'objectLoaded', callback: (event: ObjectLoadedEvent) => void): EventHandle

export declare function on(eventName: 'moveAttachDetach', callback: (event: MoveAttachDetachEvent) => void): EventHandle
export declare function once(eventName: 'moveAttachDetach', callback: (event: MoveAttachDetachEvent) => void): EventHandle

export declare function on(eventName: 'lockChanged', callback: (event: LockChangedEvent) => void): EventHandle
export declare function once(eventName: 'lockChanged', callback: (event: LockChangedEvent) => void): EventHandle

export declare function on(eventName: 'grabRelease', callback: (event: GrabReleaseEvent) => void): EventHandle
export declare function once(eventName: 'grabRelease', callback: (event: GrabReleaseEvent) => void): EventHandle

export declare function on(eventName: 'cellFullyLoaded', callback: (event: CellFullyLoadedEvent) => void): EventHandle
export declare function once(eventName: 'cellFullyLoaded', callback: (event: CellFullyLoadedEvent) => void): EventHandle

export declare function on(eventName: 'switchRaceComplete', callback: (event: SwitchRaceCompleteEvent) => void): EventHandle
export declare function once(eventName: 'switchRaceComplete', callback: (event: SwitchRaceCompleteEvent) => void): EventHandle

export declare function on(eventName: 'uniqueIdChange', callback: (event: UniqueIDChangeEvent) => void): EventHandle
export declare function once(eventName: 'uniqueIdChange', callback: (event: UniqueIDChangeEvent) => void): EventHandle

export declare function on(eventName: 'trackedStats', callback: (event: TrackedStatsEvent) => void): EventHandle
export declare function once(eventName: 'trackedStats', callback: (event: TrackedStatsEvent) => void): EventHandle

export declare function on(eventName: 'scriptInit', callback: (event: InitScriptEvent) => void): EventHandle
export declare function once(eventName: 'scriptInit', callback: (event: InitScriptEvent) => void): EventHandle

export declare function on(eventName: 'reset', callback: (event: ResetEvent) => void): EventHandle
export declare function once(eventName: 'reset', callback: (event: ResetEvent) => void): EventHandle

export declare function on(eventName: 'combatState', callback: (event: CombatEvent) => void): EventHandle
export declare function once(eventName: 'combatState', callback: (event: CombatEvent) => void): EventHandle

export declare function on(eventName: 'loadGame', callback: () => void): EventHandle
export declare function once(eventName: 'loadGame', callback: () => void): EventHandle

export declare function on(eventName: 'deathEnd', callback: (event: DeathEvent) => void): EventHandle
export declare function once(eventName: 'deathEnd', callback: (event: DeathEvent) => void): EventHandle

export declare function on(eventName: 'deathStart', callback: (event: DeathEvent) => void): EventHandle
export declare function once(eventName: 'deathStart', callback: (event: DeathEvent) => void): EventHandle

export declare function on(eventName: 'containerChanged', callback: (event: ContainerChangedEvent) => void): EventHandle
export declare function once(eventName: 'containerChanged', callback: (event: ContainerChangedEvent) => void): EventHandle

export declare function on(eventName: 'hit', callback: (event: HitEvent) => void): EventHandle
export declare function once(eventName: 'hit', callback: (event: HitEvent) => void): EventHandle

export declare function on(eventName: 'unequip', callback: (event: EquipEvent) => void): EventHandle
export declare function once(eventName: 'unequip', callback: (event: EquipEvent) => void): EventHandle

export declare function on(eventName: 'equip', callback: (event: EquipEvent) => void): EventHandle
export declare function once(eventName: 'equip', callback: (event: EquipEvent) => void): EventHandle

export declare function on(eventName: 'magicEffectApply', callback: (event: MagicEffectApplyEvent) => void): EventHandle
export declare function once(eventName: 'magicEffectApply', callback: (event: MagicEffectApplyEvent) => void): EventHandle

export declare function on(eventName: 'effectFinish', callback: (event: ActiveEffectApplyRemoveEvent) => void): EventHandle
export declare function once(eventName: 'effectFinish', callback: (event: ActiveEffectApplyRemoveEvent) => void): EventHandle

export declare function on(eventName: 'effectStart', callback: (event: ActiveEffectApplyRemoveEvent) => void): EventHandle
export declare function once(eventName: 'effectStart', callback: (event: ActiveEffectApplyRemoveEvent) => void): EventHandle

export declare function on(eventName: 'summonStart', callback: (event: SummonStartEvent) => void): EventHandle
export declare function once(eventName: 'summonStart', callback: (event: SummonStartEvent) => void): EventHandle

export declare function on(eventName: 'summonEnd', callback: (event: SummonEndEvent) => void): EventHandle
export declare function once(eventName: 'summonEnd', callback: (event: SummonEndEvent) => void): EventHandle

export declare function on(eventName: 'arrest', callback: (event: ArrestEvent) => void): EventHandle
export declare function once(eventName: 'arrest', callback: (event: ArrestEvent) => void): EventHandle
export declare function on(eventName: 'escape', callback: (event: EscapeEvent) => void): EventHandle
export declare function once(eventName: 'escape', callback: (event: EscapeEvent) => void): EventHandle

export declare function on(eventName: 'servePrisonTime', callback: (event: ServePrisonTimeEvent) => void): EventHandle
export declare function once(eventName: 'servePrisonTime', callback: (event: ServePrisonTimeEvent) => void): EventHandle

export declare function on(eventName: 'crimeGold', callback: (event: CrimeGoldEvent) => void): EventHandle
export declare function once(eventName: 'crimeGold', callback: (event: CrimeGoldEvent) => void): EventHandle

export declare function on(eventName: 'pickUpObject', callback: (event: PickUpObjectEvent) => void): EventHandle
export declare function once(eventName: 'pickUpObject', callback: (event: PickUpObjectEvent) => void): EventHandle

export declare function on(eventName: 'menuOpen', callback: (event: MenuOpenEvent) => void): EventHandle
export declare function once(eventName: 'menuOpen', callback: (event: MenuOpenEvent) => void): EventHandle

export declare function on(eventName: 'menuClose', callback: (event: MenuCloseEvent) => void): EventHandle
export declare function once(eventName: 'menuClose', callback: (event: MenuCloseEvent) => void): EventHandle

export declare function on(eventName: 'browserMessage', callback: (event: BrowserMessageEvent) => void): EventHandle
export declare function once(eventName: 'browserMessage', callback: (event: BrowserMessageEvent) => void): EventHandle

export declare function on(eventName: 'consoleMessage', callback: (event: ConsoleMessageEvent) => void): EventHandle
export declare function once(eventName: 'consoleMessage', callback: (event: ConsoleMessageEvent) => void): EventHandle

export declare function on(eventName: 'spellCast', callback: (event: SpellCastEvent) => void): EventHandle
export declare function once(eventName: 'spellCast', callback: (event: SpellCastEvent) => void): EventHandle

export declare function on(eventName: 'actionPerformed', callback: (event: ActionPerformedEvent) => void): EventHandle
export declare function once(eventName: 'actionPerformed', callback: (event: ActionPerformedEvent) => void): EventHandle

export declare function on(eventName: 'skseAction', callback: (event: SkseActionEvent) => void): EventHandle
export declare function once(eventName: 'skseAction', callback: (event: SkseActionEvent) => void): EventHandle

export declare function on(eventName: 'projectileLaunched', callback: (event: ProjectileLaunchedEvent) => void): EventHandle
export declare function once(eventName: 'projectileLaunched', callback: (event: ProjectileLaunchedEvent) => void): EventHandle
// the point the player's
// target-location cast placed its explosion at. No game call in its handler.
export interface AreaEffectPlacedEvent {
    spell: number;
    effect: number;
    x: number;
    y: number;
    z: number;
    dual: boolean;
}
export declare function on(eventName: 'areaEffectPlaced', callback: (event: AreaEffectPlacedEvent) => void): EventHandle
export declare function once(eventName: 'areaEffectPlaced', callback: (event: AreaEffectPlacedEvent) => void): EventHandle

export declare function on(eventName: 'projectileFlight', callback: (event: ProjectileFlightEvent) => void): EventHandle
export declare function once(eventName: 'projectileFlight', callback: (event: ProjectileFlightEvent) => void): EventHandle
export declare function on(eventName: 'runeDecal', callback: (event: RuneDecalEvent) => void): EventHandle
export declare function once(eventName: 'runeDecal', callback: (event: RuneDecalEvent) => void): EventHandle

export declare function on(eventName: 'propContact', callback: (event: PropContactEvent) => void): EventHandle
export declare function once(eventName: 'propContact', callback: (event: PropContactEvent) => void): EventHandle
export declare function on(eventName: 'propImpulse', callback: (event: PropImpulseEvent) => void): EventHandle
export declare function once(eventName: 'propImpulse', callback: (event: PropImpulseEvent) => void): EventHandle
export declare function on(eventName: 'pushReported', callback: (event: PushReportedEvent) => void): EventHandle
export declare function once(eventName: 'pushReported', callback: (event: PushReportedEvent) => void): EventHandle
export declare function on(eventName: 'skillUse', callback: (event: SkillUseEvent) => void): EventHandle
export declare function once(eventName: 'skillUse', callback: (event: SkillUseEvent) => void): EventHandle
export declare function on(eventName: 'scriptCalls', callback: (event: ScriptCallsEvent) => void): EventHandle
export declare function once(eventName: 'scriptCalls', callback: (event: ScriptCallsEvent) => void): EventHandle
export declare function on(eventName: 'scriptCensus', callback: (event: ScriptCensusEvent) => void): EventHandle
export declare function once(eventName: 'scriptCensus', callback: (event: ScriptCensusEvent) => void): EventHandle
export declare function on(eventName: 'triggerEntry', callback: (event: TriggerEntryEvent) => void): EventHandle
export declare function once(eventName: 'triggerEntry', callback: (event: TriggerEntryEvent) => void): EventHandle
export declare function on(eventName: 'heardAnimation', callback: (event: HeardAnimationEvent) => void): EventHandle
export declare function once(eventName: 'heardAnimation', callback: (event: HeardAnimationEvent) => void): EventHandle
export declare function on(eventName: 'furnitureAnimation', callback: (event: FurnitureAnimationEvent) => void): EventHandle
export declare function once(eventName: 'furnitureAnimation', callback: (event: FurnitureAnimationEvent) => void): EventHandle
export declare function on(eventName: 'sceneStart', callback: (event: SceneStartEvent) => void): EventHandle
export declare function once(eventName: 'sceneStart', callback: (event: SceneStartEvent) => void): EventHandle

export declare function on(eventName: 'open', callback: (event: OpenCloseEvent) => void): EventHandle
export declare function once(eventName: 'open', callback: (event: OpenCloseEvent) => void): EventHandle

export declare function on(eventName: 'close', callback: (event: OpenCloseEvent) => void): EventHandle
export declare function once(eventName: 'close', callback: (event: OpenCloseEvent) => void): EventHandle

export declare function on(eventName: 'questInit', callback: (event: QuestInitEvent) => void): EventHandle
export declare function once(eventName: 'questInit', callback: (event: QuestInitEvent) => void): EventHandle

export declare function on(eventName: 'questStart', callback: (event: QuestStartStopEvent) => void): EventHandle
export declare function once(eventName: 'questStart', callback: (event: QuestStartStopEvent) => void): EventHandle

export declare function on(eventName: 'questStop', callback: (event: QuestStartStopEvent) => void): EventHandle
export declare function once(eventName: 'questStop', callback: (event: QuestStartStopEvent) => void): EventHandle

export declare function on(eventName: 'questStage', callback: (event: QuestStageEvent) => void): EventHandle
export declare function once(eventName: 'questStage', callback: (event: QuestStageEvent) => void): EventHandle

export declare function on(eventName: 'trigger', callback: (event: TriggerEvent) => void): EventHandle
export declare function once(eventName: 'trigger', callback: (event: TriggerEvent) => void): EventHandle

export declare function on(eventName: 'triggerEnter', callback: (event: TriggerEvent) => void): EventHandle
export declare function once(eventName: 'triggerEnter', callback: (event: TriggerEvent) => void): EventHandle

export declare function on(eventName: 'triggerLeave', callback: (event: TriggerEvent) => void): EventHandle
export declare function once(eventName: 'triggerLeave', callback: (event: TriggerEvent) => void): EventHandle

export declare function on(eventName: 'sleepStart', callback: (event: SleepStartEvent) => void): EventHandle
export declare function once(eventName: 'sleepStart', callback: (event: SleepStartEvent) => void): EventHandle

export declare function on(eventName: 'sleepStop', callback: (event: SleepStopEvent) => void): EventHandle
export declare function once(eventName: 'sleepStop', callback: (event: SleepStopEvent) => void): EventHandle

export declare function on(eventName: 'cellAttach', callback: (event: CellAttachDetachEvent) => void): EventHandle
export declare function once(eventName: 'cellAttach', callback: (event: CellAttachDetachEvent) => void): EventHandle

export declare function on(eventName: 'cellDetach', callback: (event: CellAttachDetachEvent) => void): EventHandle
export declare function once(eventName: 'cellDetach', callback: (event: CellAttachDetachEvent) => void): EventHandle

export declare function on(eventName: 'waitStart', callback: (event: WaitStartEvent) => void): EventHandle
export declare function once(eventName: 'waitStart', callback: (event: WaitStartEvent) => void): EventHandle

export declare function on(eventName: 'locationChanged', callback: (event: LocationChangedEvent) => void): EventHandle
export declare function once(eventName: 'locationChanged', callback: (event: LocationChangedEvent) => void): EventHandle

export declare function on(eventName: 'bookRead', callback: (event: BookReadEvent) => void): EventHandle
export declare function once(eventName: 'bookRead', callback: (event: BookReadEvent) => void): EventHandle
export declare function on(eventName: 'poisonApplied', callback: (event: PoisonAppliedEvent) => void): EventHandle
export declare function once(eventName: 'poisonApplied', callback: (event: PoisonAppliedEvent) => void): EventHandle

export declare function on(eventName: 'sell', callback: (event: SellEvent) => void): EventHandle
export declare function once(eventName: 'sell', callback: (event: SellEvent) => void): EventHandle

export declare function on(eventName: 'furnitureEnter', callback: (event: FurnitureEvent) => void): EventHandle
export declare function once(eventName: 'furnitureEnter', callback: (event: FurnitureEvent) => void): EventHandle

export declare function on(eventName: 'furnitureExit', callback: (event: FurnitureEvent) => void): EventHandle
export declare function once(eventName: 'furnitureExit', callback: (event: FurnitureEvent) => void): EventHandle

export declare function on(eventName: 'wardHit', callback: (event: WardHitEvent) => void): EventHandle
export declare function once(eventName: 'wardHit', callback: (event: WardHitEvent) => void): EventHandle

export declare function on(eventName: 'packageStart', callback: (event: PackageEvent) => void): EventHandle
export declare function once(eventName: 'packageStart', callback: (event: PackageEvent) => void): EventHandle

export declare function on(eventName: 'packageChange', callback: (event: PackageEvent) => void): EventHandle
export declare function once(eventName: 'packageChange', callback: (event: PackageEvent) => void): EventHandle

export declare function on(eventName: 'packageEnd', callback: (event: PackageEvent) => void): EventHandle
export declare function once(eventName: 'packageEnd', callback: (event: PackageEvent) => void): EventHandle

export declare function on(eventName: 'enterBleedout', callback: (event: EnterBleedoutEvent) => void): EventHandle
export declare function once(eventName: 'enterBleedout', callback: (event: EnterBleedoutEvent) => void): EventHandle

export declare function on(eventName: 'destructionStageChanged', callback: (event: DestructionStageChangedEvent) => void): EventHandle
export declare function once(eventName: 'destructionStageChanged', callback: (event: DestructionStageChangedEvent) => void): EventHandle

export declare function on(eventName: 'sceneAction', callback: (event: SceneActionEvent) => void): EventHandle
export declare function once(eventName: 'sceneAction', callback: (event: SceneActionEvent) => void): EventHandle
export declare function on(eventName: 'topicInfo', callback: (event: TopicInfoEvent) => void): EventHandle
export declare function once(eventName: 'topicInfo', callback: (event: TopicInfoEvent) => void): EventHandle

export declare function on(eventName: 'playerBowShot', callback: (event: PlayerBowShotEvent) => void): EventHandle
export declare function once(eventName: 'playerBowShot', callback: (event: PlayerBowShotEvent) => void): EventHandle

export declare function on(eventName: 'fastTravelEnd', callback: (event: FastTravelEnd) => void): EventHandle
export declare function once(eventName: 'fastTravelEnd', callback: (event: FastTravelEnd) => void): EventHandle

export declare function on(eventName: 'perkEntryRun', callback: (event: PerkEntryRunEvent) => void): EventHandle
export declare function once(eventName: 'perkEntryRun', callback: (event: PerkEntryRunEvent) => void): EventHandle

export declare function on(eventName: 'actionWeaponSwing', callback: (event: ActionEvent) => void): EventHandle
export declare function once(eventName: 'actionWeaponSwing', callback: (event: ActionEvent) => void): EventHandle

export declare function on(eventName: 'actionBeginDraw', callback: (event: ActionEvent) => void): EventHandle
export declare function once(eventName: 'actionBeginDraw', callback: (event: ActionEvent) => void): EventHandle

export declare function on(eventName: 'actionEndDraw', callback: (event: ActionEvent) => void): EventHandle
export declare function once(eventName: 'actionEndDraw', callback: (event: ActionEvent) => void): EventHandle

export declare function on(eventName: 'actionBowDraw', callback: (event: ActionEvent) => void): EventHandle
export declare function once(eventName: 'actionBowDraw', callback: (event: ActionEvent) => void): EventHandle

export declare function on(eventName: 'actionBowRelease', callback: (event: ActionEvent) => void): EventHandle
export declare function once(eventName: 'actionBowRelease', callback: (event: ActionEvent) => void): EventHandle

export declare function on(eventName: 'actionBeginSheathe', callback: (event: ActionEvent) => void): EventHandle
export declare function once(eventName: 'actionBeginSheathe', callback: (event: ActionEvent) => void): EventHandle

export declare function on(eventName: 'actionEndSheathe', callback: (event: ActionEvent) => void): EventHandle
export declare function once(eventName: 'actionEndSheathe', callback: (event: ActionEvent) => void): EventHandle

export declare function on(eventName: 'actionSpellCast', callback: (event: ActionEvent) => void): EventHandle
export declare function once(eventName: 'actionSpellCast', callback: (event: ActionEvent) => void): EventHandle

export declare function on(eventName: 'actionSpellFire', callback: (event: ActionEvent) => void): EventHandle
export declare function once(eventName: 'actionSpellFire', callback: (event: ActionEvent) => void): EventHandle

export declare function on(eventName: 'actionVoiceCast', callback: (event: ActionEvent) => void): EventHandle
export declare function once(eventName: 'actionVoiceCast', callback: (event: ActionEvent) => void): EventHandle

export declare function on(eventName: 'actionVoiceFire', callback: (event: ActionEvent) => void): EventHandle
export declare function once(eventName: 'actionVoiceFire', callback: (event: ActionEvent) => void): EventHandle

export declare function on(eventName: 'cameraStateChanged', callback: (event: CameraStateChangedEvent) => void): EventHandle
export declare function once(eventName: 'cameraStateChanged', callback: (event: CameraStateChangedEvent) => void): EventHandle

export declare function on(eventName: 'crosshairRefChanged', callback: (event: CrosshairRefChangedEvent) => void): EventHandle
export declare function once(eventName: 'crosshairRefChanged', callback: (event: CrosshairRefChangedEvent) => void): EventHandle

export declare function on(eventName: 'niNodeUpdate', callback: (event: NiNodeUpdateEvent) => void): EventHandle
export declare function once(eventName: 'niNodeUpdate', callback: (event: NiNodeUpdateEvent) => void): EventHandle

export declare function on(eventName: 'modEvent', callback: (event: ModEvent) => void): EventHandle
export declare function once(eventName: 'modEvent', callback: (event: ModEvent) => void): EventHandle

export declare function on(eventName: 'positionPlayer', callback: (event: PositionPlayerEvent) => void): EventHandle
export declare function once(eventName: 'positionPlayer', callback: (event: PositionPlayerEvent) => void): EventHandle

export declare function on(eventName: 'footstep', callback: (event: FootstepEvent) => void): EventHandle
export declare function once(eventName: 'footstep', callback: (event: FootstepEvent) => void): EventHandle

export declare function on(eventName: 'translationFailed', callback: (event: TranslationEvent) => void): EventHandle
export declare function once(eventName: 'translationFailed', callback: (event: TranslationEvent) => void): EventHandle

export declare function on(eventName: 'translationAlmostCompleted', callback: (event: TranslationEvent) => void): EventHandle
export declare function once(eventName: 'translationAlmostCompleted', callback: (event: TranslationEvent) => void): EventHandle

export declare function on(eventName: 'translationCompleted', callback: (event: TranslationEvent) => void): EventHandle
export declare function once(eventName: 'translationCompleted', callback: (event: TranslationEvent) => void): EventHandle

export declare function on(eventName: 'buttonEvent', callback: (event: ButtonEvent) => void): EventHandle
export declare function once(eventName: 'buttonEvent', callback: (event: ButtonEvent) => void): EventHandle

export declare function on(eventName: 'mouseMove', callback: (event: MouseMoveEvent) => void): EventHandle
export declare function once(eventName: 'mouseMove', callback: (event: MouseMoveEvent) => void): EventHandle

export declare function on(eventName: 'thumbstickEvent', callback: (event: ThumbstickEvent) => void): EventHandle
export declare function once(eventName: 'thumbstickEvent', callback: (event: ThumbstickEvent) => void): EventHandle

export declare function on(eventName: 'kinectEvent', callback: (event: KinectEvent) => void): EventHandle
export declare function once(eventName: 'kinectEvent', callback: (event: KinectEvent) => void): EventHandle

export declare function on(eventName: 'deviceConnect', callback: (event: DeviceConnectEvent) => void): EventHandle
export declare function once(eventName: 'deviceConnect', callback: (event: DeviceConnectEvent) => void): EventHandle

export declare function on(eventName: 'actorKill', callback: (event: ActorKillEvent) => void): EventHandle
export declare function once(eventName: 'actorKill', callback: (event: ActorKillEvent) => void): EventHandle

export declare function on(eventName: 'criticalHit', callback: (event: CriticalHitEvent) => void): EventHandle
export declare function once(eventName: 'criticalHit', callback: (event: CriticalHitEvent) => void): EventHandle

export declare function on(eventName: 'disarmedEvent', callback: (event: DisarmedEvent) => void): EventHandle
export declare function once(eventName: 'disarmedEvent', callback: (event: DisarmedEvent) => void): EventHandle

export declare function on(eventName: 'dragonSoulsGained', callback: (event: DragonSoulsGainedEvent) => void): EventHandle
export declare function once(eventName: 'dragonSoulsGained', callback: (event: DragonSoulsGainedEvent) => void): EventHandle

export declare function on(eventName: 'itemHarvested', callback: (event: ItemHarvestedEvent) => void): EventHandle
export declare function once(eventName: 'itemHarvested', callback: (event: ItemHarvestedEvent) => void): EventHandle

export declare function on(eventName: 'levelIncrease', callback: (event: LevelIncreaseEvent) => void): EventHandle
export declare function once(eventName: 'levelIncrease', callback: (event: LevelIncreaseEvent) => void): EventHandle

export declare function on(eventName: 'locationDiscovery', callback: (event: LocationDiscoveryEvent) => void): EventHandle
export declare function once(eventName: 'locationDiscovery', callback: (event: LocationDiscoveryEvent) => void): EventHandle

export declare function on(eventName: 'shoutAttack', callback: (event: ShoutAttackEvent) => void): EventHandle
export declare function once(eventName: 'shoutAttack', callback: (event: ShoutAttackEvent) => void): EventHandle

export declare function on(eventName: 'skillIncrease', callback: (event: SkillIncreaseEvent) => void): EventHandle
export declare function once(eventName: 'skillIncrease', callback: (event: SkillIncreaseEvent) => void): EventHandle

export declare function on(eventName: 'soulsTrapped', callback: (event: SoulsTrappedEvent) => void): EventHandle
export declare function once(eventName: 'soulsTrapped', callback: (event: SoulsTrappedEvent) => void): EventHandle

export declare function on(eventName: 'spellsLearned', callback: (event: SpellsLearnedEvent) => void): EventHandle
export declare function once(eventName: 'spellsLearned', callback: (event: SpellsLearnedEvent) => void): EventHandle

export interface ConsoleCommand {
  longName: string
  shortName: string
  numArgs: number
  execute: (...args: unknown[]) => boolean
}
export declare function findConsoleCommand(cmdName: string): ConsoleCommand | null

export const enum SpellType {
  Left,
  Right,
  Voise,
  Instant,
}

export const enum MarkerType {
  None = 0,
  City = 1,
  Town = 2,
  Settlement = 3,
  Cave = 4,
  Camp = 5,
  Fort = 6,
  NordicRuins = 7,
  DwemerRuin = 8,
  Shipwreck = 9,
  Grove = 10,
  Landmark = 11,
  DragonLair = 12,
  Farm = 13,
  WoodMill = 14,
  Mine = 15,
  ImperialCamp = 16,
  StormcloakCamp = 17,
  Doomstone = 18,
  WheatMill = 19,
  Smelter = 20,
  Stable = 21,
  ImperialTower = 22,
  Clearing = 23,
  Pass = 24,
  Alter = 25,
  Rock = 26,
  Lighthouse = 27,
  OrcStronghold = 28,
  GiantCamp = 29,
  Shack = 30,
  NordicTower = 31,
  NordicDwelling = 32,
  Docks = 33,
  Shrine = 34,
  RiftenCastle = 35,
  RiftenCapitol = 36,
  WindhelmCastle = 37,
  WindhelmCapitol = 38,
  WhiterunCastle = 39,
  WhiterunCapitol = 40,
  SolitudeCastle = 41,
  SolitudeCapitol = 42,
  MarkarthCastle = 43,
  MarkarthCapitol = 44,
  WinterholdCastle = 45,
  WinterholdCapitol = 46,
  MorthalCastle = 47,
  MorthalCapitol = 48,
  FalkreathCastle = 49,
  FalkreathCapitol = 50,
  DawnstarCastle = 51,
  DawnstarCapitol = 52,
  DLC02_TempleOfMiraak = 53,
  DLC02_RavenRock = 54,
  DLC02_BeastStone = 55,
  DLC02_TelMithryn = 56,
  DLC02_ToSkyrim = 57,
  DLC02_ToSolstheim = 58,
}

export const enum ActorValue {
  Aggresion = 0,
  Confidence = 1,
  Energy = 2,
  Morality = 3,
  Mood = 4,
  Assistance = 5,
  OneHanded = 6,
  TwoHanded = 7,
  Archery = 8,
  Block = 9,
  Smithing = 10,
  HeavyArmor = 11,
  LightArmor = 12,
  Pickpocket = 13,
  Lockpicking = 14,
  Sneak = 15,
  Alchemy = 16,
  Speech = 17,
  Alteration = 18,
  Conjuration = 19,
  Destruction = 20,
  Illusion = 21,
  Restoration = 22,
  Enchanting = 23,
  Health = 24,
  Magicka = 25,
  Stamina = 26,
  HealRate = 27,
  MagickaRate = 28,
  StaminaRate = 29,
  SpeedMult = 30,
  InventoryWeight = 31,
  CarryWeight = 32,
  CriticalChance = 33,
  MeleeDamage = 34,
  UnarmedDamage = 35,
  Mass = 36,
  VoicePoints = 37,
  VoiceRate = 38,
  DamageResist = 39,
  PoisonResist = 40,
  ResistFire = 41,
  ResistShock = 42,
  ResistFrost = 43,
  ResistMagic = 44,
  ResistDisease = 45,
  Unknown46 = 46,
  Unknown47 = 47,
  Unknown48 = 48,
  Unknown49 = 49,
  Unknown50 = 50,
  Unknown51 = 51,
  Unknown52 = 52,
  Paralysis = 53,
  Invisibility = 54,
  NightEye = 55,
  DetectLifeRange = 56,
  WaterBreathing = 57,
  WaterWalking = 58,
  Unknown59 = 59,
  Fame = 60,
  Infamy = 61,
  JumpingBonus = 62,
  WardPower = 63,
  RightItemCharge = 64,
  ArmorPerks = 65,
  ShieldPerks = 66,
  WardDeflection = 67,
  Variable01 = 68,
  Variable02 = 69,
  Variable03 = 70,
  Variable04 = 71,
  Variable05 = 72,
  Variable06 = 73,
  Variable07 = 74,
  Variable08 = 75,
  Variable09 = 76,
  Variable10 = 77,
  BowSpeedBonus = 78,
  FavorActive = 79,
  FavorsPerDay = 80,
  FavorsPerDayTimer = 81,
  LeftItemCharge = 82,
  AbsorbChance = 83,
  Blindness = 84,
  WeaponSpeedMult = 85,
  ShoutRecoveryMult = 86,
  BowStaggerBonus = 87,
  Telekinesis = 88,
  FavorPointsBonus = 89,
  LastBribedIntimidated = 90,
  LastFlattered = 91,
  MovementNoiseMult = 92,
  BypassVendorStolenCheck = 93,
  BypassVendorKeywordCheck = 94,
  WaitingForPlayer = 95,
  OneHandedModifier = 96,
  TwoHandedModifier = 97,
  MarksmanModifier = 98,
  BlockModifier = 99,
  SmithingModifier = 100,
  HeavyArmorModifier = 101,
  LightArmorModifier = 102,
  PickpocketModifier = 103,
  LockpickingModifier = 104,
  SneakingModifier = 105,
  AlchemyModifier = 106,
  SpeechcraftModifier = 107,
  AlterationModifier = 108,
  ConjurationModifier = 109,
  DestructionModifier = 110,
  IllusionModifier = 111,
  RestorationModifier = 112,
  EnchantingModifier = 113,
  OneHandedSkillAdvance = 114,
  TwoHandedSkillAdvance = 115,
  MarksmanSkillAdvance = 116,
  BlockSkillAdvance = 117,
  SmithingSkillAdvance = 118,
  HeavyArmorSkillAdvance = 119,
  LightArmorSkillAdvance = 120,
  PickpocketSkillAdvance = 121,
  LockpickingSkillAdvance = 122,
  SneakingSkillAdvance = 123,
  AlchemySkillAdvance = 124,
  SpeechcraftSkillAdvance = 125,
  AlterationSkillAdvance = 126,
  ConjurationSkillAdvance = 127,
  DestructionSkillAdvance = 128,
  IllusionSkillAdvance = 129,
  RestorationSkillAdvance = 130,
  EnchantingSkillAdvance = 131,
  LeftWeaponSpeedMultiply = 132,
  DragonSouls = 133,
  CombatHealthRegenMultiply = 134,
  OneHandedPowerModifier = 135,
  TwoHandedPowerModifier = 136,
  MarksmanPowerModifier = 137,
  BlockPowerModifier = 138,
  SmithingPowerModifier = 139,
  HeavyArmorPowerModifier = 140,
  LightArmorPowerModifier = 141,
  PickpocketPowerModifier = 142,
  LockpickingPowerModifier = 143,
  SneakingPowerModifier = 144,
  AlchemyPowerModifier = 145,
  SpeechcraftPowerModifier = 146,
  AlterationPowerModifier = 147,
  ConjurationPowerModifier = 148,
  DestructionPowerModifier = 149,
  IllusionPowerModifier = 150,
  RestorationPowerModifier = 151,
  EnchantingPowerModifier = 152,
  DragonRend = 153,
  AttackDamageMult = 154,
  HealRateMult = 155,
  MagickaRateMult = 156,
  StaminaRateMult = 157,
  WerewolfPerks = 158,
  VampirePerks = 159,
  GrabActorOffset = 160,
  Grabbed = 161,
  Unknown162 = 162,
  ReflectDamage = 163,
}

export const enum SlotType {
  Left = 1,
  Right = 2,
  Voice = 3,
}

export const enum WardHitStatus {
  Friendly = 0,
  Absorbed = 1,
  Broken = 2,
}

export const enum PlayerPositionEventType {
  PreCellTransition = 0,
  PreUpdatePackages = 1,
  PostUpdatePackages = 2,
  PostCellTransition = 3,
  CellTransitionFinish = 4,
}

export const enum InputDeviceType {
  Keyboard = 0,
  Mouse = 1,
  Gamepad = 2,
  VirtualKeyboard = 3,
}

export const enum MotionType {
  Dynamic = 1,
  SphereInertia = 2,
  BoxInertia = 3,
  Keyframed = 4,
  Fixed = 5,
  ThinBoxInertia = 6,
  Character = 7,
}

export const enum Menu {
  Barter = 'BarterMenu',
  Book = 'Book Menu',
  Console = 'Console',
  ConsoleNativeUI = 'Console Native UI Menu',
  Container = 'ContainerMenu',
  Crafting = 'Crafting Menu',
  Credits = 'Credits Menu',
  Cursor = 'Cursor Menu',
  Debug = 'Debug Text Menu',
  Dialogue = 'Dialogue Menu',
  Fader = 'Fader Menu',
  Favorites = 'FavoritesMenu',
  Gift = 'GiftMenu',
  HUD = 'HUD Menu',
  Inventory = 'InventoryMenu',
  Journal = 'Journal Menu',
  Kinect = 'Kinect Menu',
  LevelUp = 'LevelUp Menu',
  Loading = 'Loading Menu',
  Main = 'Main Menu',
  Lockpicking = 'Lockpicking Menu',
  Magic = 'MagicMenu',
  Map = 'MapMenu',
  MessageBox = 'MessageBoxMenu',
  Mist = 'Mist Menu',
  OverlayInteraction = 'Overlay Interaction Menu',
  Overlay = 'Overlay Menu',
  Quantity = 'Quantity Menu',
  RaceSex = 'RaceSex Menu',
  Sleep = 'Sleep/Wait Menu',
  Stats = 'StatsMenu',
  TitleSequence = 'TitleSequence Menu',
  Top = 'Top Menu',
  Training = 'Training Menu',
  Tutorial = 'Tutorial Menu',
  Tween = 'TweenMenu',
}

export const enum DxScanCode {
  None,
  Escape,
  N1,
  N2,
  N3,
  N4,
  N5,
  N6,
  N7,
  N8,
  N9,
  N0,
  Minus,
  Equals,
  Backspace,
  Tab,
  Q,
  W,
  E,
  R,
  T,
  Y,
  U,
  I,
  O,
  P,
  LeftBracket,
  RightBracket,
  Enter,
  LeftControl,
  A,
  S,
  D,
  F,
  G,
  H,
  J,
  K,
  L,
  Semicolon,
  Apostrophe,
  Console,
  LeftShift,
  BackSlash,
  Z,
  X,
  C,
  V,
  B,
  N,
  M,
  Comma,
  Period,
  ForwardSlash,
  RightShift,
  NumMult,
  LeftAlt,
  Spacebar,
  CapsLock,
  F1,
  F2,
  F3,
  F4,
  F5,
  F6,
  F7,
  F8,
  F9,
  F10,
  NumLock,
  ScrollLock,
  Num7,
  Num8,
  Num9,
  NumMinus,
  Num4,
  Num5,
  Num6,
  NumPlus,
  Num1,
  Num2,
  Num3,
  Num0,
  NumDot,
  F11 = 87,
  F12,
  NumEnter = 156,
  RightControl,
  NumSlash = 181,
  SysRqPtrScr = 183,
  RightAlt,
  Pause = 197,
  Home = 199,
  UpArrow,
  PgUp,
  LeftArrow = 203,
  RightArrow = 205,
  End = 207,
  DownArrow,
  PgDown,
  Insert,
  Delete,
  LeftMouseButton = 256,
  RightMouseButton,
  MiddleMouseButton,
  MouseButton3,
  MouseButton4,
  MouseButton5,
  MouseButton6,
  MouseButton7,
  MouseWheelUp,
  MouseWheelDown,
}

export const enum FormType {
  ANIO = 83,
  ARMA = 102,
  AcousticSpace = 16,
  Action = 6,
  Activator = 24,
  ActorValueInfo = 95,
  AddonNode = 94,
  Ammo = 42,
  Apparatus = 33,
  Armor = 26,
  ArrowProjectile = 64,
  Art = 125,
  AssociationType = 123,
  BarrierProjectile = 69,
  BeamProjectile = 66,
  BodyPartData = 93,
  Book = 27,
  CameraPath = 97,
  CameraShot = 96,
  Cell = 60,
  Character = 62,
  Class = 10,
  Climate = 55,
  CollisionLayer = 132,
  ColorForm = 133,
  CombatStyle = 80,
  ConeProjectile = 68,
  ConstructibleObject = 49,
  Container = 28,
  DLVW = 117,
  Debris = 88,
  DefaultObject = 107,
  DialogueBranch = 115,
  Door = 29,
  DualCastData = 129,
  EffectSetting = 18,
  EffectShader = 85,
  Enchantment = 21,
  EncounterZone = 103,
  EquipSlot = 120,
  Explosion = 87,
  Eyes = 13,
  Faction = 11,
  FlameProjectile = 67,
  Flora = 39,
  Footstep = 110,
  FootstepSet = 111,
  Furniture = 40,
  GMST = 3,
  Global = 9,
  Grass = 37,
  GrenadeProjectile = 65,
  Group = 2,
  Hazard = 51,
  HeadPart = 12,
  Idle = 78,
  IdleMarker = 47,
  ImageSpace = 89,
  ImageSpaceModifier = 90,
  ImpactData = 100,
  ImpactDataSet = 101,
  Ingredient = 30,
  Key = 45,
  Keyword = 4,
  Land = 72,
  LandTexture = 20,
  LeveledCharacter = 44,
  LeveledItem = 53,
  LeveledSpell = 82,
  Light = 31,
  LightingTemplate = 108,
  List = 91,
  LoadScreen = 81,
  Location = 104,
  LocationRef = 5,
  Material = 126,
  MaterialType = 99,
  MenuIcon = 8,
  Message = 105,
  Misc = 32,
  MissileProjectile = 63,
  MovableStatic = 36,
  MovementType = 127,
  MusicTrack = 116,
  MusicType = 109,
  NAVI = 59,
  NPC = 43,
  NavMesh = 73,
  None = 0,
  Note = 48,
  Outfit = 124,
  PHZD = 70,
  Package = 79,
  Perk = 92,
  Potion = 46,
  Projectile = 50,
  Quest = 77,
  Race = 14,
  Ragdoll = 106,
  Reference = 61,
  ReferenceEffect = 57,
  Region = 58,
  Relationship = 121,
  ReverbParam = 134,
  Scene = 122,
  Script = 19,
  ScrollItem = 23,
  ShaderParticleGeometryData = 56,
  Shout = 119,
  Skill = 17,
  SoulGem = 52,
  Sound = 15,
  SoundCategory = 130,
  SoundDescriptor = 128,
  SoundOutput = 131,
  Spell = 22,
  Static = 34,
  StaticCollection = 35,
  StoryBranchNode = 112,
  StoryEventNode = 114,
  StoryQuestNode = 113,
  TES4 = 1,
  TLOD = 74,
  TOFT = 86,
  TalkingActivator = 25,
  TextureSet = 7,
  Topic = 75,
  TopicInfo = 76,
  Tree = 38,
  VoiceType = 98,
  Water = 84,
  Weapon = 41,
  Weather = 54,
  WordOfPower = 118,
  WorldSpace = 71,
}

export const enum WeaponType {
  Fist = 0,
  Sword,
  Dagger,
  WarAxe,
  Mace,
  Greatsword,
  Battleaxe = 6,
  Warhammer = 6,
  Bow,
  Staff,
  Crossbow,
}

export const enum EquippedItemType {
  Fist = 0,
  Sword,
  Dagger,
  WarAxe,
  Mace,
  Greatsword,
  Battleaxe = 6,
  Warhammer = 6,
  Bow,
  Staff,
  SpellOrScroll = 9,
  Shield,
  Torch,
  Crossbow,
}

export const enum SlotMask {
  Head = 0x1,
  Hair = 0x2,
  Body = 0x4,
  Hands = 0x8,
  Forearms = 0x10,
  Amulet = 0x20,
  Ring = 0x40,
  Feet = 0x80,
  Calves = 0x100,
  Shield = 0x200,
  Tail = 0x400,
  LongHair = 0x800,
  Circlet = 0x1000,
  Ears = 0x2000,
  Face = 0x4000,
  Mouth = 0x4000,
  Neck = 0x8000,
  ChestOuter = 0x10000,
  ChestPrimary = 0x10000,
  Back = 0x20000,
  Misc01 = 0x40000,
  PelvisOuter = 0x80000,
  PelvisPrimary = 0x80000,
  DecapitateHead = 0x100000,
  Decapitate = 0x200000,
  PelvisUnder = 0x400000,
  PelvisSecondary = 0x400000,
  LegOuter = 0x800000,
  LegPrimary = 0x800000,
  LegUnder = 0x1000000,
  LegSecondary = 0x1000000,
  FaceAlt = 0x2000000,
  Jewelry = 0x2000000,
  ChestUnder = 0x4000000,
  ChestSecondary = 0x4000000,
  Shoulder = 0x8000000,
  ArmUnder = 0x10000000,
  ArmSecondary = 0x10000000,
  ArmLeft = 0x10000000,
  ArmOuter = 0x20000000,
  ArmPrimary = 0x20000000,
  ArmRight = 0x20000000,
  Misc02 = 0x40000000,
  FX01 = 0x80000000,
}

export const enum SpriteEffects {
  None = 0,
  FlipHorizontally = 1,
  FlipVertically = 2
}

export declare namespace SendAnimationEventHook {
  class Context {
    readonly selfId: number
    animEventName: string

    readonly storage: Map<string, unknown>
  }

  class LeaveContext extends Context {
    readonly animationSucceeded: boolean
  }

  class Handler {
    enter(ctx: Context): void
    leave(ctx: LeaveContext): void
  }

  // eslint-disable-next-line @typescript-eslint/no-unused-vars
  class Target {
    add(handler: Handler, minSelfId?: number, maxSelfId?: number, eventPattern?: string): number
    remove(id: number): void
  }
}

export declare namespace SendPapyrusEventHook {
  class Context {
    readonly selfId: number
    readonly papyrusEventName: string

    readonly storage: Map<string, unknown>
  }

  // the native wraps enter AND leave (Handler.cpp); a handler without
  // leave throws "Invalid argument" at the add and kills the plugin's start
  // so both are required
  class Handler {
    enter(ctx: Context): void
    leave(ctx: Context): void
  }

  // eslint-disable-next-line @typescript-eslint/no-unused-vars
  class Target {
    add(handler: Handler, minSelfId?: number, maxSelfId?: number, eventPattern?: string): number
    remove(id: number): void
  }
}

export declare class Hooks {
  sendAnimationEvent: SendAnimationEventHook.Target
  sendPapyrusEvent: SendPapyrusEventHook.Target
}

export declare let hooks: Hooks

export declare class HttpResponse {
    body: string;
    status: number;
    error: string;
}
export type HttpHeaders = Record<string, string>

export declare class HttpClient {
    constructor(url: string);
    get(path: string, options?: { headers?: HttpHeaders }, callback?: (result: HttpResponse) => void): Promise<HttpResponse>;
    post(path: string, options: { body: string, contentType: string, headers?: HttpHeaders }, callback?: (result: HttpResponse) => void): Promise<HttpResponse>;
}

export declare function createText(xPos: number, yPos: number, text: string, color: number[], name?: string): number; //default name is Tavern
export declare function destroyText(textId: number): void;
export declare function destroyAllTexts(): void;

export declare function setTextsVisibility(visibility: 'inheritBrowser' | 'off' | 'on'): void;
export declare function setTextPos(textId: number, xPos: number, yPos: number): void;
export declare function setTextString(textId: number, text: string): void;
export declare function setTextColor(textId: number, color: number[]): void;
export declare function setTextSize(textId: number, size: number): void;
export declare function setTextRotation(textId: number, rotation: number): void;
export declare function setTextFont(textId: number, name: string): void;
export declare function setTextDepth(textId: number, depth: number): void;
export declare function setTextEffect(textId: number, effect: number): void;
export declare function setTextOrigin(textId: number, origin: number[]): void;
export declare function setTextRefr(textId: number, refrFormId: number): void; // pass 0 to detach
export declare function setTextRefrNode(textId: number, nodeName: string): void;
export declare function setTextRefrOffset(textId: number, offset: number[]): void;
export declare function setTextRefrScreenOffset(textId: number, offset: number[]): void;

export declare function getTextsVisibility(): 'inheritBrowser' | 'off' | 'on';
export declare function getTextPos(textId: number): number[];
export declare function getTextString(textId: number): string;
export declare function getTextColor(textId: number): number[];
export declare function getTextSize(textId: number): number;
export declare function getTextRotation(textId: number): number;
export declare function getTextFont(textId: number): string;
export declare function getTextDepth(textId: number): number;
export declare function getTextEffect(textId: number): number;
export declare function getTextOrigin(textId: number): number[];
export declare function getTextRefr(textId: number): number;
export declare function getTextRefrNode(textId: number): string;
export declare function getTextRefrOffset(textId: number): number[];
export declare function getTextRefrScreenOffset(textId: number): number[];

export declare function getNumCreatedTexts(): number;

export declare function getFileInfo(filename: string): { crc32: number, size: number };

export interface Extra {
  health?: number;
  enchantmentId?: number;
  maxCharge?: number;
  removeEnchantmentOnUnequip?: boolean;
  chargePercent?: number;
  name?: string;
  soul?: 0 | 1 | 2 | 3 | 4 | 5;
  poisonId?: number;
  poisonCount?: number;
  worn?: boolean;
  wornLeft?: boolean;
  ownerId?: number;
}

export interface BasicEntry {
  baseId: number;
  count: number;
}

export type Entry = BasicEntry & Extra;

export interface Inventory {
  entries: Entry[];
}

export interface ActorAnimationVariables {
  booleans: ArrayBuffer
  floats: ArrayBuffer
  integers: ArrayBuffer
}

export declare function setInventory(formId: number, inventory: Inventory): void;

// One effect of a form the engine made at runtime, its MGEF by form id and its magnitude, area, duration and cost in the engine's own units
export interface CreatedEffect {
  mgef: number
  magnitude: number
  area: number
  duration: number
  cost: number
}
// A form this engine made at runtime (a brewed potion or poison, a made enchantment; a form id above 0xFEFFFFFF the engine's created-object manager holds): kind 0 a weapon enchantment, 1 an armor enchantment, 2 a potion, 3 a poison, by the manager's table that holds it, and its effects; null for anything else. Read on the calling thread; the form is pinned for the session on the main thread
export declare function readCreatedForm(formId: number): { kind: number; effects: CreatedEffect[] } | null;
// The local form of a created definition: its id when this native made or read one for it before, else 0 with the engine's creator for the kind queued on the main thread (a later call answers its form, pinned for the session); -1 for a definition no creator takes (a kind outside 0 to 3, no effects or more than eight, an MGEF this game does not hold; a creator that made none answers -1 for five seconds, then is asked again). Both this and readCreatedForm zero the magnitude, area or duration the engine's own compare skips for an MGEF flagged kNoMagnitude, kNoArea or kNoDuration
export declare function createCreatedForm(kind: number, effects: CreatedEffect[]): number;
// The game-file form the engine copies a created form of the kind from (the default objects' base weapon enchantment, base armor enchantment, base potion, base poison), 0 for none
export declare function createdFormTemplate(kind: number): number;

// with hasLaunch, a target-location spell is launched at the caster's own launch (the point its game picked, engine units) with its angles (radians), not from the figure
export declare function castSpellImmediate(actorCasterFormId: number, castingSource: SpellType, formIdSpell: number, formIdTarget: number, aimAngle: number, aimHeading: number, animationVariables: ActorAnimationVariables, hasLaunch?: boolean, originX?: number, originY?: number, originZ?: number, launchAngleX?: number, launchAngleZ?: number, hasDecal?: boolean, decalNormalX?: number, decalNormalY?: number, decalNormalZ?: number, decalMaterialId?: number): void;
export declare function interruptCast(actorCasterFormId: number, castingSource: SpellType, animationVariables: ActorAnimationVariables): void;
// performs a BGSAction on an actor through the engine's action entry, with the event and idle the caster's engine chose (an actionPerformed event's fields), the caster's variables applied first by applyAnimationVariablesToActor; the figure's cast animation. Queued to the game thread, which performs it right after this update; returns true when queued
export declare function performAction(actorFormId: number, actionFormId: number, idleFormId: number, eventName: string, type: number): boolean;
// the graph's answer to the actor's last performAction: 1 taken, 0 refused, -1 none or still queued; read it on the update after the call
export declare function performActionResult(actorFormId: number): number;
// whether the actor's graph has answered a cast request for the hand (0 left, 1 right, 2 voice) since the last call, the BeginCast graph event the engine's own caster waits for before it performs a start; taken by the call
export declare function castReady(actorFormId: number, hand: number): boolean;
// an enchanted weapon's hit applied by contact, as the engine's own hit applies it: from the attacker's caster for the hand (leftHand false: the right), at the target, the weapon its source (0: none); queued to the game thread
export declare function applyHitEnchantment(attackerFormId: number, leftHand: boolean, enchantmentFormId: number, targetFormId: number, weaponFormId: number): void;
// hides or shows a reference's activation prompt text (ExtraFlags kBlockActivateText), so an invisible figure is not named by the crosshair
export declare function setActivateTextHidden(refrFormId: number, hidden: boolean): boolean;
// a figure's aim pitch (radians, down positive), its reference angle X and AimPitchCurrent, the two the engine's GetAimAngle reads to aim its stream every frame; call each update
export declare function setActorAimPitch(actorFormId: number, radians: number): boolean;
export declare function setActorAimHeading(actorFormId: number, radians: number): boolean;
export declare function placeAreaEffect(actorFormId: number, spellFormId: number, castingSource: SpellType, x: number, y: number, z: number, dual: boolean): boolean;
// an NPC this game does not host is a puppet: setPuppet(actorFormId, true) stops its combat, clears its keep-offset and switches its AI off, and flags it for the two detours that keep its graph ticking and skip the engine's movement step; setPuppet(actorFormId, false) switches the AI back on and evaluates its package. The engine calls run on the game thread right after this update; false when no such actor exists
export declare function setPuppet(actorFormId: number, puppet: boolean): boolean;
export declare function isPuppet(actorFormId: number): boolean;
// a puppet this engine no longer loads is left to its schedule (the flag off, the AI and activation back on, no package evaluation); false for an invalid id
export declare function releasePuppet(actorFormId: number): boolean;
// the host's latest movement sample for a puppet, which the movement-step detour writes every frame where the graph's Speed, Direction and TurnDelta channels read (speed in units per second, the move direction in degrees clockwise from the facing, the heading rate in degrees per second), and the sample's heading in degrees, which the detour turns the puppet toward at that rate every frame, and how long the sample stays fresh in ms (its window: past it the detour feeds Speed 0 and turns nothing; under 400, or none, keeps 400); call at every relayed sample. Stored on the JS thread; false when the actor is not a puppet
export declare function setPuppetLocomotion(actorFormId: number, speed: number, directionDeg: number, turnRateDeg: number, headingDeg?: number, staleMs?: number): boolean;
// the other end of setPuppetLocomotion's fields, MiddleHighProcessData's currentMovementSpeed, rotation.z and rotationSpeed.z as the actor's last movement step left them: for an actor this game simulates (the hosted set) its engine's own, sampled right after the engine's step; for a puppet the relay's feed as the detour wrote it. In setPuppetLocomotion's units (speed in units per second, the move direction in degrees clockwise from the facing, the turn rate in degrees per second), ageMs since that sample; null when the movement-step detour is not installed or the actor was never sampled. Read with no game call
export declare function getActorLocomotion(actorFormId: number): { speed: number; directionDeg: number; turnRateDeg: number; ageMs: number } | null;
// a puppet's detection of this game's player as its host relayed it (HostedActorState's detects), which the engine's RequestDetectionLevel answers for that puppet and this game's player from then on, so a theft in its view finds a witness in this game's StealAlarm; null forgets it (the engine's own answer again). Registry only, no game call. true when the actor is a puppet here
export declare function setPuppetDetection(actorFormId: number, level: number | null): boolean;
// each detector's detection level of each target as this game's engine holds it (Actor::RequestDetectionLevel), row by detector (detector i's level of target j at i * targetFormIds.length + j), -1000 where either id is no actor here; one call reads a hosted poll's worth
export declare function getDetectionLevels(detectorFormIds: number[], targetFormIds: number[]): number[];
// the form ids of the engine's high-process actors as of the last "Actor animation" stage, read with no game call; the roster's source and the demote poll's, where the cellAttach events name temporary references alone
export declare function getHighProcessActors(): number[];
// ADR-035 point 8, as amended: the cells the actor's running package names as its location (near a reference: that reference's cell; in a cell: the cell), as of the last "Actor animation" stage, read with no game call; empty for an actor out of high process or a package that names none. The destination's host keeps the actor live on its way there
export declare function getPackageDestinationCells(actorFormId: number): number[];
// whether the actor's running package is an interrupt package (the engine's own reaction, which EvaluatePackage keeps: an alarm, a steal warning, a flee), as of the last "Actor animation" stage, read with no game call; false for an actor out of high process
export declare function holdsInterruptPackage(actorFormId: number): boolean;
export declare function currentPackage(actorFormId: number): number | undefined;
export declare function currentFurniture(actorFormId: number): number[] | undefined;
export declare function setPuppetFurniture(actorFormId: number, furnitureFormId: number, marker: number): boolean;
// ADR-050: the server's word that this game simulates the actor, kept in the hosted set the hook on the engine's action entry reads: a hosted actor's actions are reported (actionPerformed, actorId) and travel as UpdateAction under its own id; false for 0 and for the player's own id. Stored on the JS thread, no game call
export declare function setHosted(actorFormId: number, hosted: boolean): boolean;
export declare function isHosted(actorFormId: number): boolean;
// ADR-063: the runtime references this game holds for the server's forms (ServerRefs.h), fed by skymp5-client's views at every change of a view's local reference (serverRefs.ts); a runtime reference outside the set and no puppet is this game's own engine's placement, and the Papyrus gate passes its scripts' events here. False for an id below 0xff000000
export declare function setServerReference(localFormId: number, known: boolean): boolean;
// ADR-094: another player's figure's perks, its player's: the list noted, and on the game thread each perk held for HasPerk and its entries applied to the figure by the engine's own ApplyPerkEntry, or removed by RemovePerkEntry (a quest stage's and the five that apply a spell left out); fresh when the figure is made or loaded anew, so every perk of the last list and of this one is removed and this one's applied again, none twice; [] hands the id back to the engine's own; false for 0 and for the player's own id
export declare function setFigurePerks(actorFormId: number, perks: number[], fresh?: boolean): boolean;
// ADR-094: another player's figure's crouch, its player's: on the game thread the figure's ActorState2 forceSneak bit set or cleared, which the engine's actor update turns into the sneak action and so into the ActorState1 sneaking bit the engine's sneaking test (detection's among its callers) reads, where the graph's SneakStart and SneakStop never reach; the client gives it wherever the figure's graph is told; false, nothing queued, for an id below 0xff000000 (0, the player's own 0x14, a load-order form); a form that is not an Actor is left alone
export declare function setFigureSneaking(actorFormId: number, sneaking: boolean): boolean;
// the turns owed to this game's graph on a world object it owns (a latent animation its script ran that the seam answered at once), lowered by `turns`: the client put the graph on those turns' last side with one jump and plays them no more, so the object's next latent animation waits on the graph again once none is owed; the turns still owed, 0 for an object owed none; stored with no game call
export declare function settleOwedTurns(formId: number, turns: number): number;
// ADR-068 rung 5 (the acting scope): the acting player of a request the server relayed, written before the client applies it: stage 0 to 65535 a stage (the quest stage sink takes it at the pair's event and arms the quest's scope, so the stage's fragment runs for that player: Game.GetPlayer answers figureLocalId's figure, and the player's own actor in a native's frame is that figure), -1 a start and -2 a stop (the quest's scope armed at once), -3 a relayed trigger entry (questId the trigger; TESModPlatform.SendTriggerEvent takes its serverId), -4 a relayed activation (questId the pressed reference; TESModPlatform.ArmActivation takes it; items, its sixth argument and an activation's alone, the presser's recorded inventory as base id and count pairs, which the scope answers GetItemCount on the figure from); figureLocalId 0 when the acting player's figure is absent here (Game.GetPlayer answers None in the scope); ttlMs the request's life, 1 to 60000; false, nothing stored, for a quest 0, a stage outside -4 to 65535, a serverId 0 or the player's own id as the figure; stored with no game call
export declare function setActingPlayer(questId: number, stage: number, figureLocalId: number, serverId: number, ttlMs: number, items?: number[]): boolean;
// ADR-063 (a quest's step is its acting player's): a quest's acting player's figure here, which the package target hook (Address Library 29846's return) gives a package of the quest whose target names the player (a reference target or a quest alias), on an NPC this game runs: that package's resolve to this game's player becomes the figure's handle while the figure is among the high-process actors; figureLocalId 0 lets the quest go; false, nothing stored, for a quest 0, the player's own id as the figure, or a new quest past the table's 512; stored with no game call
export declare function setQuestActingFigure(questId: number, figureLocalId: number): boolean;
// a player's own game's look at a target as the server relayed its answer (an SpSnippet's answer to a question this seat asked on ScriptCall): the player by its server id (0xff000000 and up), the target a load-order form, whether the player sees it, kept in the look table the seam answers Actor.HasLOS on that player's figure from while an ask of the pair is within 10 s; false, nothing stored, for a player below 0xff000000 or a target of 0 or 0xff000000 and up; stored with no game call
export declare function setPlayerLook(player: number, target: number, los: boolean): boolean;
// ADR-073 (the stage's cause seat owns a scene a fragment starts): a stage (0 to 65535), start (-1) or stop (-2) this seat applies from a relay whose cause seat is elsewhere and whose acting player is this seat's own or unnamed (setActingPlayer covers another player): requested as setActingPlayer requests it, a start or a stop armed at once, rooted at the relay with no acting player, so nothing is swapped (Game.GetPlayer and the player's own actor stay this seat's, and a player's own global is written) while a Scene.Start or ForceStart in its fragment, or in the fragment of a stage it chains, is skipped on this seat (the cause seat starts the scene and claims its actors, ADR-073 step 5a's scene claim); -5 a relayed spoken line (ADR-063: questId the line's topic info, armed at once with no acting player, so the info's fragments this seat runs when it says the line on its own copy of the speaking reference are rooted at the relay); ttlMs the request's life, 1 to 60000; false, nothing stored, for a quest 0, a stage outside -2 to 65535 but -5, or a ttl outside 1 to 60000; stored with no game call
export declare function setRelayedScope(questId: number, stage: number, ttlMs: number): boolean;
// ADR-068 rung 5: the server id of the acting player whose scope requested (questId, stage) on this seat (stage -1 a start, -2 a stop), a relayed request or a stage, start or stop a scoped stack set, until the request expires; 0 for none; the C2S QuestStage's acting for a stage this seat set inside a scope; a table read, no game call
export declare function getActingPlayer(questId: number, stage: number): number;
// ADR-068 rung 5 (QuestCause.h): a cause this seat's own act names for the quest's next start (stage -1), stop (-2) or stage (0 to 65535) before the engine makes it, for ttlMs (1 to 60000): the word's event takes it once, the stage's event and the quest stage sink read it (the fragment the stage runs carries it), as they read a script call's; skymp5-client's console service marks a quest command the player typed with cause 'world' and root "console.<command>" (a replaced command's execute runs before the engine's handler). The word stored is the seam's own rule (QuestCause::WordMade) over the engine's flags, read here (TESQuest's IsEnabled and StartsEnabled: a form-table read, no Papyrus call): a stage itself, a start only for a quest not running, a stop only for a running one, a typed reset (-3) the word its handler makes (a running quest's stop unless it is Start Game Enabled, a stopped one's start if it is); the answer says what it did, marked the word stored (a stage, -1 or -2) or null when the request makes none, with the run and the flag it read; null, nothing stored, for a quest 0, a stage outside -3 to 65535, a cause other than 'world' or 'seat', a root past 257 bytes or outside [A-Za-z0-9_.], a ttl outside 1 to 60000, or a quest id no TESQuest has
export declare function markQuestCause(questId: number, stage: number, cause: 'world' | 'seat', root: string, ttlMs: number): { marked: number | null; running: boolean; startsEnabled: boolean } | null;
// ADR-068 rung 5: the globals each player keeps (the PlayerGlobals watch list, the marked quests' globals composed in), replaced whole at each call, [] clears it, empty by default; inside another player's acting scope a script's GlobalVariable.SetValue on one is skipped on this seat; stored with no game call; true when stored
export declare function setPlayerGlobals(globalFormIds: number[]): boolean;
// A player's own global is that player's: another player's own globals for its figure here (one value for each global the players keep), replaced whole at each call; inside that player's acting scope a script's GlobalVariable.GetValue of a player's own global answers from them in place of this game's own value. No game call; false for no figure (0 or 0x14) or two lists of different lengths
export declare function setFigureGlobals(actorFormId: number, globalFormIds: number[], values: number[]): boolean;
// ADR-068 rung 5: the per-player quests (the server's derived playerQuests), replaced whole at each call, [] clears it, empty by default; the Papyrus event gate passes an event to such a quest's own scripts and to its aliases' scripts on this seat, its own player's, whatever their class; stored with no game call; true when stored
export declare function setPlayerQuests(questFormIds: number[]): boolean;
// ADR-068 (traps follow the interaction): a reference's trap role from the platform's own reads: family (every script attached to it is in the trap family's class chain), playerOnly (its trigger's playerOnlyTrigger property), destroyed (its destroyed flag), trigger (a script attached to it reaches TrapTriggerBase in its parent chain: a trap's trigger, never a trap body, so each seat's own copy moves its own), exempt (a script attached to it is of a class setTriggerPresserExempt names, matched through its parent chain without case, so the client skips its root report for a trigger every seat fires itself); null when the reference has no form or no attached script
export declare function getTrapRole(formId: number): { family: boolean; playerOnly: boolean; destroyed: boolean; trigger: boolean; exempt: boolean } | null;
// A world object known by the data its scripts carry (ADR-063): each script attached to the reference as the game's VM holds it, its class chain from its own class up, each class's name, property names and named states; [] for no reference or no attached script. Read on the JS thread with no task queued and no Papyrus native called
export declare function getScriptShapes(formId: number): { name: string; properties: string[]; states: string[] }[][];
// the shape table laid beside papyrus-scripts.txt (Data/Platform/papyrus-shapes.txt, one line a shape: "<shape>: <property> ... | <state> ..."), as the admitted scripts' loader last read it; [] when the file is missing
export declare function getShapeTable(): { shape: string; properties: string[]; states: string[] }[];
// ADR-062 (a door's open state is the server's, applied on every seat): a reference's activation parents from the engine's own record of them (its ExtraActivateRef): parentOnly, the flag under which the engine admits an activator of the reference only when it is one of the parents, and parents, the form id of each parent whose handle resolves; null for an id that names no reference or a reference with no parent; read on the JS thread, no game call
export declare function getActivateParents(formId: number): { parentOnly: boolean; parents: number[] } | null;
// ADR-068 (the presser rule): the Papyrus event gate's rule over a world object's OnTriggerEnter and OnTriggerLeave on or off, off by default (every seat's engine then counts every presser); on, an entry whose presser this seat does not own is blanked, and an owned one on a trap family trigger, or on a scripted trigger in a cell this seat does not host, raises triggerEntry; the client setting triggerPresser's mirror; stored with no game call; true when stored
export declare function setTriggerPresserRule(on: boolean): boolean;
// ADR-063's toucher over the presser rule's triggers: on, a trap family trigger is the game's whose player's body entered it first, until its last body leaves; this game's entry on a trigger it does not hold is blanked and held for its claim (triggerEntry with claim), the server's word (TESModPlatform.TriggerWord) replays it at the grant, every body's entry and leave runs on the holder's game, and its last leave raises triggerEntry with emptied. Off by default; skymp5-client's setting triggerToucher (default true) turns it on. No game call
export declare function setTriggerToucher(on: boolean): boolean;
// the animation hook's rule over a furniture's own graph event on or off, off by default (every graph event goes to the sendAnimationEvent handlers); on, an event the engine sends to a plain reference whose base is a FURN never reaches the handlers and raises furnitureAnimation; the client setting furnitureAnimation's mirror; stored with no game call; true when stored
export declare function setFurnitureAnimation(on: boolean): boolean;
// ADR-068 (the trigger's own calls from its firing seat): the look's switch, off by default, acting only with setTriggerPresserRule(true): on, a trap family trigger's own call on itself within 10 s of an entry this seat's presser made is batched in scriptCalls as kind "look" and still runs here; the client setting triggerLook's mirror; stored with no game call; true when stored
export declare function setTriggerLook(on: boolean): boolean;
// ADR-068, the look's fallback lever: the script classes (names, without case, matched through each attached script's parent chain) whose trap family references keep their per-seat firing under the presser rule: a non-owned press to such a reference passes, an owned one batches no look, and getTrapRole answers exempt for it; replaced whole at each call, [] clears it, empty by default; the client setting triggerPresserExempt's mirror; stored with no game call; true when stored
export declare function setTriggerPresserExempt(classes: string[]): boolean;
// ADR-068: a trap body another seat streams, so this seat's motion calls on it run neutralized (Keyframed, no impulse); stored on the JS thread, no game call
export declare function setPropFollowed(formId: number, followed: boolean): boolean;
// ADR-068: a reference whose server record is being applied, its Papyrus events blanked while the apply runs; stored on the JS thread, no game call
export declare function setRecordApplying(formId: number, applying: boolean): boolean;
// ADR-071 rung 2 (the sample v2; a prop's place is its body's, never its reference's): each loaded reference's Havok body read on the JS thread under no lock: pos the 3D root's world translate in game units, rot its world rotation as Euler XYZ degrees (x and z in -180 to 180, y in -90 to 90), lin in game units a second, ang in radians a second (Havok's own), motion Havok's motion type (1, 2, 3 and 6 dynamic, 4 Keyframed, 5 Fixed), awake the body's island in the world's active list; since ADR-071 rung 4 the bodies are one walk of the whole 3D in the scene graph's order (the node's own body, then its children's in array order, depth first): a whole reference (one body, not Fixed: an item, a trap rock) answers its one body at any depth, one with no part (an all-Fixed static) its first body, motion 5, and one with a part (a body that is not Invalid, Fixed or Character: a sign's boards on their Fixed anchor) answers awake when any part is, motion, lin and ang the fastest part's, and bones, every part's pose in walk order (BodyBone), absent when the walk passed 64 parts, 512 nodes or 32 levels; pos and rot the root's either way; an id with no reference, 3D, cell world or rigid body is left out, as is one whose walk faulted (said in the platform's log); with all false a body is answered while awake and once more at the read where it fell asleep, with all true every body found (that filter left as it was)
export interface BodyRead { formId: number; awake: boolean; motion: number; pos: number[]; rot: number[]; lin: number[]; ang: number[]; bones?: BodyBone[] }
export declare function readBodies(formIds: number[], all: boolean): BodyRead[];
// ADR-071 rung 2 (the take-over's hand-off): the linear velocity (game units a second) and angular velocity (radians a second) of the body readBodies reads, set on the main thread through SKSE's UI task queue, never waited for; true when queued, false for 0, the player's own id or a non-finite component; the task logs "[verb:prop-physics] velocity set on <id>" or "velocity not set on <id>" with the reason (no reference with 3D, no rigid body in its 3D, since ADR-071 rung 4 "a body of several parts (imposeBodies drives it)", a motion type that is not dynamic): a whole body's alone
export declare function setBodyVelocity(formId: number, lin: number[], ang: number[]): boolean;
// ADR-071 rung 3 (the island's claim): readBodies with a third argument, islands: true adds to each body of a dynamic motion type that is awake its island, the island's other members of a dynamic type, each reference once with its base's form type (BodyRef), at most 16 in the island's own order, never the player's own or the body's own reference, none for the world's fixed island; read on the JS thread with no engine lock, island absent when that read faulted (a member changed under it, said in the platform's log) and on every other body; false reads as the two-argument call
export interface BodyIslandRead extends BodyRead { island?: BodyRef[] }
export declare function readBodies(formIds: number[], all: boolean, islands: boolean): BodyIslandRead[];
// ADR-071 rung 4 (each seat reads the class from its loaded 3D): one part of a reference's 3D, a rigid body whose motion type is not Invalid, Fixed or Character (1, 2, 3, 4 or 6): node its node's name ("" for none), motion its motion type
export interface BodyPart { node: string; motion: number }
// ADR-071 rung 4: a reference's class as this seat's loaded 3D has it: bsx the 3D root's BSX flags (0 with no block), dynamic their kDynamic bit (1 << 6), bodies every rigid body under the root, fixed the Fixed ones, parts each part in walk order (the scene graph's order: the node's own body, then its children's in array order, depth first), cut a walk past 64 parts, 512 nodes or 32 levels (its counts partial). The client's verdict: not dynamic, no part or cut is no row; one body and none Fixed is a whole world body (the items' route); otherwise a world body of parts.length parts
export interface BodyClass { bsx: number; dynamic: boolean; bodies: number; fixed: number; parts: BodyPart[]; cut: boolean; bones: number; ragdoll: boolean }
// ADR-071 rung 4: the class read on the JS thread (the root's BSX block, then the walk), no task, no log of its own; null with no reference, no 3D or a faulted walk (never cache a null); bones, an actor's ragdoll bones among parts (its first ones, a dead actor's carried parts after them), 0 for any other root; ragdoll, whether its engine holds an actor ragdolled now (Actor::IsInRagdollState)
export declare function getBodyClass(formId: number): BodyClass | null;
// ADR-071 rung 4: one part's pose, readBodies' bones and imposeBodies' input: pos the body origin's world position in game units, quat its rotation as Havok keeps it, [x, y, z, w], unit within 0.01; a sample's bones within 512 of its pos (the wire's reach)
export interface BodyBone { pos: number[]; quat: number[] }
// ADR-071 rung 4 (the follower's impose): the newest poses for a reference's parts, bone i for this seat's walk's part i, stored on the JS thread and laid on the parts by one drain on the main thread (SKSE's UI task queue, never waited for): with rest, or a part more than 64 units from its pose, every part placed outright ("[verb:prop-physics] impose <id> placed: part <i> <d> units off" for the latter, at most once a second; a rest then drops the form), otherwise every part driven by velocity toward its pose over the world's time since the form's last drain (at least its step, at most 0.25 s; "[verb:prop-physics] impose <id> driven: horizon <s> s, the world's step <s> s, <d> units off" at most once a second), so each part stays a live Havok body; a count other than the walk's parts imposes nothing, but for an actor's: every bone and a prefix of its carried parts ("impose <id> skipped: <n> poses against <m> parts here", once), a form with no 3D is dropped ("impose <id>: no reference with 3D, dropped"); the first drain logs "impose drain on thread <tid>, Main's <tid>". True when stored; false for 0, the player's own id, no pose, more than 64, a value not a number, a quat off unit length by more than 0.01, or 64 forms already held; a bone of another shape throws. With velocities, one a bone (BodyVelocity), each driven part's target moves on by its velocity for the time between the store and the drain, and the drive adds the velocity to its correction (feedforward), so a part keeps pace with a moving stream; none, undefined or null drives as before; another count, a value not a number, or a speed past 6000 game units or 1000 radians a second refuses the store; the horizon line adds the largest gap since the last line and the fastest fed part ("; since the last line at most <d> units off, fed forward at up to <v> units a second")
// one part's velocity through the stream's segment, fed forward by imposeBodies: lin game units a second, ang radians a second about a world axis
export interface BodyVelocity { lin: number[]; ang: number[] }
export declare function imposeBodies(formId: number, bones: BodyBone[], rest: boolean, velocities?: BodyVelocity[] | null): boolean;
// ADR-071 rung 4: the form's stored poses dropped, so the drain lays no more on it (a take-over, a quiet stream, a follow's end); nothing else: the parts' motion types never changed; true when poses were held, false for 0, the player's own id or none held; a table operation on the JS thread, no game call. The form's get-up hold is lifted with it (while imposed, its engine never gets it up); with place, game units [x, y, z], a living ragdolled actor is first set there by Actor::SetPosition with its controller, then its hold lifted, in one task on the main thread ("[verb:prop-physics] get-up of <id>: set from (...) to its stream's last root (...)")
export declare function releaseBodies(formId: number, place?: number[], apex?: number): boolean;
// ADR-071 rung 4 (the native kill switch): the contact hook's world-body switch, off by default (rung 3's filter: layers 4 and 10 at any motion); on, the player's contact with a body of a dynamic motion type on any layer raises propContact too; the client setting propWorldBodies' mirror; logs "[verb:prop-physics] world-body contacts on" or "off"; stored with no game call; true
export declare function setWorldBodyContacts(on: boolean): boolean;
// ADR-071 decision 4 (rung 3, "caster only"): the impulse rule on or off at the replaced ScaleGameplayImpulseForce and AddExplosionImpulse, off by default (every impulse applies as the engine's own, nothing counted); on, an impulse whose cause another seat owns (a figure, a puppet: the innermost Explosion::Update, Projectile::ProcessImpacts or ConeProjectile::HandleHits on its thread names it) is zeroed on every physics body, one this seat's cause gave applies and raises propImpulse, and one outside every such frame applies; the client setting propImpulseCause's mirror; stored with no game call; true when ScaleGameplayImpulseForce's replacement went in at install, false when it did not (no prop's push can then be zeroed)
export declare function setImpulseCauseRule(on: boolean): boolean;
// ADR-068 rung 3 (the script record, amendment A): a reference whose served script record waits for its apply, so this seat's OnLoad and OnCellLoad to it are blanked (their names kept for ApplyScriptState's answer, blanked) until TESModPlatform.ApplyScriptState applies the record or this is called with false; set it only for a record that carries its view; stored on the JS thread, no game call; false for 0 and for the player's own id
export declare function setScriptRecordPending(formId: number, pending: boolean): boolean;
// ADR-097 decision 2: a trigger whose own player's walk-up and walk-out the Papyrus event gate holds, in a cell this game hosts, for skymp5-client's apply of that player's image of the trigger's one-time fields (true) or no longer (false); the client sends a held event again through TESModPlatform.SendTriggerEvent once the apply lands; a table write on the JS thread, no game call; true when stored, false for 0, the player's own id and past the set's bound
export declare function setOneTimeHold(formId: number, marked: boolean): boolean;
// ADR-068 rung 3 (the script record): a reference's pending mark lowered, answering the JSON array of the event names the gate blanked while it was up ("[]" for none, for 0 and for the player's own id), so a client that gives a record up can still send them through TESModPlatform.SendScriptEvent (setScriptRecordPending with false drops them); a table operation on the JS thread, no game call
export declare function releaseScriptRecordPending(formId: number): string;
// ADR-068 rung 3 (the script record): the seam's switch on its touch (an owned state row's call batched in scriptCalls as kind "touch"), on by default; with false no such call is read for its caller or queued; stored on the JS thread, no game call; true when stored
export declare function setScriptRecordTouches(enabled: boolean): boolean;
// whether the engine's action entry is open on the actor right now (the hook's mark from its entry to its leave); read inside a sendAnimationEvent hook handler, where the game thread waits, it says the event being sent is the action's own
export declare function isPerformingAction(actorFormId: number): boolean;
// a puppet says the host's line through the engine's own say with the topic info given (the engine's pick skipped); queued to the game thread; sayTopicInfoResult answers -1 while it waits, 0 for no actor or process, 1 when the line started, 2 when the engine refused it, 3 when a line plays without the state byte (a live sound handle or a running timer), 4 when the engine deferred it for an AI replay a puppet never runs; Voice v4 adds 5: the engine judged the line inaudible on this seat (no 3D, or the speaker outside the dialogue output model's range of the listener) before the lip load; the item is cleared and nothing plays; the third argument is the relayed line's topic, the key when the info does not resolve on this game (its info array, then the engine's pick with a null info): 6 when no line resolves here, 7 when the engine's pick took another info of the topic (stopped and cleared)
export declare function sayTopicInfo(actorFormId: number, topicInfoFormId: number, topicFormId?: number): boolean;
export declare function sayTopicInfoResult(actorFormId: number): number;
// the gaze and the face: the actors' highest set head-track slot and their emotion read on the game thread into a table (one task per poll), then answered per actor as [targetFormId, slot, emotionType, emotionValue, exprOverride (0 or 1), exprIndex, exprValue] from the last poll, or null before one; the last three are the face as FaceGen animates it (the strongest expression keyframe's index and value, and whether an override holds it: Actor::GetFaceGenAnimationData, BSFaceGenAnimationData's expressionKeyFrame and exprOverride), a puppet's and a host's alike, for comparison; own, true for the seat's own poll (whose table its sends read) and absent or false for any other reader, names one of two tables for each of the three, so another reader's read never replaces the seat's
export declare function pollHostedGaze(actorFormIds: number[], own?: boolean): void;
export declare function hostedGaze(actorFormId: number, own?: boolean): number[] | null;
// ADR-073 decision 1 (ownership): the same poll's read of the actor's running effects whose look the engine draws and keeps (active, neither inactive nor dispelled, a hit shader or a hit effect art not turned off by No Hit Effect, a constant effect or one flagged FX Persist), as base effect form ids, ascending, each once; null when the last poll did not read the actor
export declare function hostedEffects(actorFormId: number, own?: boolean): number[] | null;
// the spoken-line read: the speaker's lines as the engine's DialogueItem::SendTopicInfoEvent (Address Library 35225) saw them, recorded before the fork's fragment gate decides, and the lines this game's own sayTopicInfo ended without the engine's END (its pre-clear and its inaudible branch), oldest first, as rows [epochMs, infoId, topicId, type, gated, handleValid, responseIndex, voiceTimerSec]: epochMs the system clock in ms; type 0 BEGIN, 1 END, 2 CUT; gated 1 when the fragment gate dropped the engine event; handleValid 1 when the speaker's voice handle held a sound id at the row; responseIndex the item's current response in its list, -1 when none; voiceTimerSec the Actor runtime voiceTimer; only rows with epochMs >= sinceMs; 64 rows a speaker, 256 speakers, the least recently written dropped first; [] when none; a table read, no game call, safe from any context
export declare function spokenLines(actorFormId: number, sinceMs?: number): number[][];
export declare function pollNodeRotation(refrId: number, nodeNames: string[]): void;
export declare function nodeRotation(refrId: number): Array<{ node: string; has: boolean; world: number[]; local: number[] }> | null;
// the head parts the player's own base draws, read on the game thread (one task per poll): its overlay list (CommonLibSSE-NG TESNPC::GetBaseOverlays and GetNumBaseOverlays) while TESNPC::HasOverlays answers true (through this platform's own HasOverlays replacement) and the list holds parts, else its base list (TESNPC::headParts); ownHeadParts answers the last read, its seq counting reads since launch, race the base's, flagged whether that race carries a head part list flag (kOverlayHeadPartList or kOverrideHeadPartList), overlay whether the parts are the overlay list, each part once in the list's order; null before the first read
export declare function pollOwnHeadParts(): void;
export declare function ownHeadParts(): { seq: number; race: number; flagged: boolean; hasOverlays: boolean; overlayCount: number; overlay: boolean; parts: number[] } | null;
// the actor's FaceGen keyframes copied on the game thread (BSFaceGenAnimationData's expression, modifier and phoneme keyframes and its override flag); faceKeyframes answers the last read as [expression[], modifier[], phoneme[], override, sets[][]], or null; sets are every keyframe set of BSFaceGenAnimationData, 0x20 to 0x180 in header order (the lip sync's set is among the unnamed ones)
export declare function pollFaceKeyframes(actorFormId: number): void;
export declare function faceKeyframes(actorFormId: number): [number[], number[], number[], boolean, number[][]] | null;
// an open ContainerMenu on that reference is told to redraw: mode bit 1 the engine's inventory-update message, bit 2 the item list's re-read, 3 both (the default); true when queued
export declare function refreshContainerMenu(refId: number): boolean;
// the current E press's held action is marked done on the engine's ActivateHandler, so its release activates nothing: one activation per claim (a second TESNPC::Activate on a running dialogue clears the partner's talking-to-player state)
export declare function consumeActivatePress(): boolean;
// the form ids of the actors whose force-greet started on this game since the last take, oldest first (the force-greet hook at Actor::SetDialogueWithPlayer); the take empties them
export declare function takeForceGreetStarts(): number[];
// a crime's witnesses (CrimeClaim.h): from the last scan after the frame's AI update, the copies to claim (each copy this game's alarm handed its own player's crime to, or a guard that would arrest this game's wanted player on sight, once until the guard's test answers no), and the candidates still reacting (a crime held, a steal warning or an alarm package run); queues a new scan of the candidates
export declare function takeCrimeWitnesses(candidateFormIds: number[]): { claim: number[]; holding: number[] };
// ADR-063: a merchant's container's recorded restock day (the shared clock's days passed), kept for the barter fill hook, which lays it as the vendor faction's last reset day before the next barter fills its menu
export declare function setVendorResetDay(containerFormId: number, day: number): void;
// the barter fills this game's engine made since the last take, oldest first: the merchant, its vendor faction's merchant container, whether the fill restocked the container, and the faction's last reset day after the fill; the take empties them
export declare function takeBarterFills(): { merchant: number; container: number; restocked: boolean; day: number }[];
// how near a player must stand to the actor for the package to force-greet that player: the nearest of its places near the player when its procedure tree holds a ForceGreet procedure; 0 for any other package or an unknown id
export declare function forceGreetReach(packageId: number): number;
// ADR-050 decision 2 (deaths by the engine): the server's cause applied to an actor this game simulates on the game thread, through the engine's own damage entry (the delta from the engine's current health to the resulting percentage, downward with the attacker so the engine reacts, records the killer and dies by itself at zero; upward through its restore); false for an invalid id or a health that is not a number
export declare function damageActor(actorFormId: number, health: number, attackerFormId: number, killMove: boolean): boolean;
// the replacement's cut of this game's own engine damage to a puppet and, from a player's or a figure's hand, to an NPC this game simulates (the server's number is the one number); the client setting npcEngineDamage's mirror, default on
export declare function setEngineDamageCut(on: boolean): void;
// ADR-028: whether DamageActor's replacement went in at install, the player's cut of another actor's damage with it; the client keeps its world multiplier at 0 without it
export declare function isDamageActorReplaced(): boolean;
// each named reference's load door link read on the game thread (CommonLibSSE-NG ExtraTeleport's DoorTeleportData::linkedDoor), one task per call, at most 256 ids
export declare function pollLinkedDoors(refrIds: number[]): void;
// the last read of a reference's load door link: the other side's form id, 0 for no load door, null before any read of it
export declare function linkedDoorOf(refrId: number): number | null;
// each named exterior cell's grid square and worldspace read on the game thread (CommonLibSSE-NG TESObjectCELL::GetCoordinates), one task per call, at most 256 ids
export declare function pollCellGrids(cellIds: number[]): void;
// the last read of a cell's grid: {world, x, y} for an exterior cell, {world: 0} for an interior, null before any read of it
export declare function cellGridOf(cellId: number): { world: number; x?: number; y?: number } | null;
// ADR-063: a cell's reset is its host's engine's. The cell this game hosts is given the Calendar hour its last host left it (HostGrant's leftHour) and passed by the engine's own reset pass on the game's main thread: the hour becomes the cell's detach time. The engine is asked first whether the cell is due (its own hours test for a cell with no encounter zone, its zone's two answers for a cell in one) and the pass is run only on its yes, since it resets the cell's actors whether or not the cell is due; a cell not attached here is left alone. True when queued; false for a cell of 0 or an hour of 0 or 0xFFFFFFFF.
export declare function resetCellIfDue(cellFormId: number, leftHour: number): boolean;
// ADR-052: the player's own activation of its crosshair pick (PlayerCharacter::ActivatePickRef) on the game thread, the E a claim's word made meaningful; true when queued
export declare function activatePickRef(): boolean;
// ADR-046 decision 1, ADR-049: the server's one roll for a leveled placement, held by this game ahead of the engine's own roll: baseId is the NPC_ the server named (0: no actor there, the engine deletes the placement), worn the items it rolled, each added as an inventory entry tagged for the actor's default outfit by the outfit detour (an empty list dresses nothing). Stored on the JS thread, no game call; false for an invalid reference id
export declare function setActorFate(refrId: number, baseId: number, worn: number[], inv: number[]): boolean;
// ADR-050 decision 3: a server-made NPC's fate armed by its base before the copy's placeAtMe; the first detour that meets a new 0xff reference of that base binds it to the copy's own id, so the copy's engine rolls the server's roll inside its placement (one copy per call, in spawn order). Stored on the JS thread, no game call; false for a base id of 0
export declare function armActorFate(baseId: number, fateBaseId: number, worn: number[], inv: number[]): boolean;
// the reference rolls as the engine's own again; false when it held no fate
export declare function clearActorFate(refrId: number): boolean;
// the runtime switch over both detours (the leveled roll wrapper and the outfit-array resolver), default off: nothing is imposed until it is on
export declare function setActorFateEnabled(on: boolean): void;
// the engine's own re-roll of a loaded leveled actor through the detours, for a fate that arrived after the roll (one visible pop); the actor is looked up on the game thread; false when the reference has no fate or the switch is off
export declare function rerollActor(refrId: number): boolean;
// ADR-049: a placed leveled item's late fate: on the game thread, the reference's base set to the item its fate names (the engine's SetObjectReference, inside a Disable and an Enable when its 3D is shown), nothing when its base is that item already; false when the id is invalid, the reference holds no fate or a fate of none, or the switch is off (a reference the game cannot find, an actor, or an item this game does not hold is a warn on the game thread)
export declare function applyLeveledItemFate(refrId: number): boolean;
// a game-file actor's respawn, the engine's own Resurrect run with its AI on in one game-thread task; a puppet is demoted again after it, a live actor unblocked; simulatedHere false (another seat simulates it) keeps the stood-up actor a puppet here, the AI off and its activation blocked; absent is true; false for an invalid id
export declare function resurrectActor(refrId: number, simulatedHere?: boolean): boolean;
// for a fate that arrives after an unleveled actor was dressed: on the game thread, the engine's RemoveOutfitItems with the base's default outfit, the server's worn list added tagged exactly as the outfit detour adds it, then AddWornOutfit: one pop; false when the id is invalid, the reference holds no fate or the switch is off (a reference the game cannot find, or a base with no default outfit, is a warn on the game thread)
export declare function redressActor(refrId: number): boolean;
// at a game's load's end, each actor the load left bare (an engine reference, alive, enabled and loaded, its base's default outfit held tagged with none of it worn) wears that outfit through the engine's AddWornOutfit, one game-thread task per actor; true when the pass was queued
export declare function wearOwnOutfits(): boolean;
// the loot strip: after the client laid the record's list into a dead body, the armor of worn (the record's equipment) that the body holds but does not wear is equipped again, the fate reconcile's own dress, queued behind the tick's addItemEx tasks and run on the main thread; false for an invalid id
export declare function dressBody(refrId: number, worn: number[]): boolean;
export declare function actorFateCount(): number;
// ADR-060's return: the command of a living thrall this game's player cast and simulates though its engine holds no effect on it, in one main-thread task that starts (37490, 38798), refreshes (38799) or ends it (38800) by the engine's state; the engine's own command is left alone; false for an invalid id
export declare function commandActor(refrId: number, on: boolean): boolean;
export declare function getAnimationVariablesFromActor(actorFormId: number): ActorAnimationVariables;
export declare function applyAnimationVariablesToActor(actorFormId: number, animationVariables: ActorAnimationVariables): boolean;

export declare function setCollision(refrFormId: number, collision: boolean): void;
// whether the reference collides: its collisions-disabled record flag, the bit setCollision writes, clear
export declare function getCollision(refrFormId: number): boolean;
// a created reference this game's view placed as the server's copy (mirror true) or let go (false): the cell reset pass leaves a marked one unvisited, so a forced pass never deletes it on this game alone
export declare function setServerMirror(refrFormId: number, mirror: boolean): void;

// Based on Form.pex
export declare class Form extends PapyrusObject {
  static from(papyrusObject: PapyrusObject | null): Form | null
  getFormID(): number
  getGoldValue(): number
  getKeywords(): PapyrusObject[] | null
  getName(): string
  getNthKeyword(index: number): Keyword | null
  getNumKeywords(): number
  getType(): number
  getWeight(): number
  getWorldModelNthTextureSet(n: number): TextureSet | null
  getWorldModelNumTextureSets(): number
  getWorldModelPath(): string
  hasKeyword(akKeyword: Keyword | null): boolean
  hasWorldModel(): boolean
  isPlayable(): boolean
  playerKnows(): boolean
  registerForActorAction(actionType: number): void
  registerForAnimationEvent(akSender: ObjectReference | null, asEventName: string): boolean
  registerForCameraState(): void
  registerForControl(control: string): void
  registerForCrosshairRef(): void
  registerForKey(keyCode: number): void
  registerForLOS(akViewer: Actor | null, akTarget: ObjectReference | null): void
  registerForMenu(menuName: string): void
  registerForModEvent(eventName: string, callbackName: string): void
  registerForNiNodeUpdate(): void
  registerForSingleLOSGain(akViewer: Actor | null, akTarget: ObjectReference | null): void
  registerForSingleLOSLost(akViewer: Actor | null, akTarget: ObjectReference | null): void
  registerForSingleUpdate(afInterval: number): void
  registerForSingleUpdateGameTime(afInterval: number): void
  registerForSleep(): void
  registerForTrackedStatsEvent(): void
  registerForUpdate(afInterval: number): void
  registerForUpdateGameTime(afInterval: number): void
  sendModEvent(eventName: string, strArg: string, numArg: number): void
  setGoldValue(value: number): void
  setName(name: string): void
  setPlayerKnows(knows: boolean): void
  setWeight(weight: number): void
  setWorldModelNthTextureSet(nSet: TextureSet | null, n: number): void
  setWorldModelPath(path: string): void
  startObjectProfiling(): void
  stopObjectProfiling(): void
  tempClone(): Form | null
  unregisterForActorAction(actionType: number): void
  unregisterForAllControls(): void
  unregisterForAllKeys(): void
  unregisterForAllMenus(): void
  unregisterForAllModEvents(): void
  unregisterForAnimationEvent(akSender: ObjectReference | null, asEventName: string): void
  unregisterForCameraState(): void
  unregisterForControl(control: string): void
  unregisterForCrosshairRef(): void
  unregisterForKey(keyCode: number): void
  unregisterForLOS(akViewer: Actor | null, akTarget: ObjectReference | null): void
  unregisterForMenu(menuName: string): void
  unregisterForModEvent(eventName: string): void
  unregisterForNiNodeUpdate(): void
  unregisterForSleep(): void
  unregisterForTrackedStatsEvent(): void
  unregisterForUpdate(): void
  unregisterForUpdateGameTime(): void
}

// Based on Action.pex
export declare class Action extends Form {
  static from(papyrusObject: PapyrusObject | null): Action | null
}

// Based on Activator.pex
export declare class Activator extends Form {
  static from(papyrusObject: PapyrusObject | null): Activator | null
}

// Based on ActiveMagicEffect.pex
export declare class ActiveMagicEffect extends PapyrusObject {
  static from(papyrusObject: PapyrusObject | null): ActiveMagicEffect | null
  addInventoryEventFilter(akFilter: Form | null): void
  dispel(): void
  getBaseObject(): MagicEffect | null
  getCasterActor(): Actor | null
  getDuration(): number
  getMagnitude(): number
  getTargetActor(): Actor | null
  getTimeElapsed(): number
  registerForActorAction(actionType: number): void
  registerForAnimationEvent(akSender: ObjectReference | null, asEventName: string): boolean
  registerForCameraState(): void
  registerForControl(control: string): void
  registerForCrosshairRef(): void
  registerForKey(keyCode: number): void
  registerForLOS(akViewer: Actor | null, akTarget: ObjectReference | null): void
  registerForMenu(menuName: string): void
  registerForModEvent(eventName: string, callbackName: string): void
  registerForNiNodeUpdate(): void
  registerForSingleLOSGain(akViewer: Actor | null, akTarget: ObjectReference | null): void
  registerForSingleLOSLost(akViewer: Actor | null, akTarget: ObjectReference | null): void
  registerForSingleUpdate(afInterval: number): void
  registerForSingleUpdateGameTime(afInterval: number): void
  registerForSleep(): void
  registerForTrackedStatsEvent(): void
  registerForUpdate(afInterval: number): void
  registerForUpdateGameTime(afInterval: number): void
  removeAllInventoryEventFilters(): void
  removeInventoryEventFilter(akFilter: Form | null): void
  sendModEvent(eventName: string, strArg: string, numArg: number): void
  startObjectProfiling(): void
  stopObjectProfiling(): void
  unregisterForActorAction(actionType: number): void
  unregisterForAllControls(): void
  unregisterForAllKeys(): void
  unregisterForAllMenus(): void
  unregisterForAllModEvents(): void
  unregisterForAnimationEvent(akSender: ObjectReference | null, asEventName: string): void
  unregisterForCameraState(): void
  unregisterForControl(control: string): void
  unregisterForCrosshairRef(): void
  unregisterForKey(keyCode: number): void
  unregisterForLOS(akViewer: Actor | null, akTarget: ObjectReference | null): void
  unregisterForMenu(menuName: string): void
  unregisterForModEvent(eventName: string): void
  unregisterForNiNodeUpdate(): void
  unregisterForSleep(): void
  unregisterForTrackedStatsEvent(): void
  unregisterForUpdate(): void
  unregisterForUpdateGameTime(): void
}

// Based on ObjectReference.pex
export declare class ObjectReference extends Form {
  static from(papyrusObject: PapyrusObject | null): ObjectReference | null
  activate(akActivator: ObjectReference | null, abDefaultProcessingOnly: boolean): boolean
  addDependentAnimatedObjectReference(akDependent: ObjectReference | null): boolean
  addInventoryEventFilter(akFilter: Form | null): void
  addItem(akItemToAdd: Form | null, aiCount: number, abSilent: boolean): void
  addToMap(abAllowFastTravel: boolean): void
  applyHavokImpulse(afX: number, afY: number, afZ: number, afMagnitude: number): Promise<void>
  blockActivation(abBlocked: boolean): void
  calculateEncounterLevel(aiDifficulty: number): number
  canFastTravelToMarker(): boolean
  clearDestruction(): void
  createDetectionEvent(akOwner: Actor | null, aiSoundLevel: number): void
  createEnchantment(maxCharge: number, effects: PapyrusObject[] | null, magnitudes: number[] | null, areas: number[] | null, durations: number[] | null): void
  damageObject(afDamage: number): Promise<void>
  delete(): Promise<void>
  disable(abFadeOut: boolean): Promise<void>
  disableNoWait(abFadeOut: boolean): void
  dropObject(akObject: Form | null, aiCount: number): Promise<ObjectReference | null>
  enable(abFadeIn: boolean): Promise<void>
  enableFastTravel(abEnable: boolean): void
  enableNoWait(abFadeIn: boolean): void
  forceAddRagdollToWorld(): Promise<void>
  forceRemoveRagdollFromWorld(): Promise<void>
  getActorOwner(): ActorBase | null
  getAllForms(toFill: FormList | null): void
  getAngleX(): number
  getAngleY(): number
  getAngleZ(): number
  getAnimationVariableBool(arVariableName: string): boolean
  getAnimationVariableFloat(arVariableName: string): number
  getAnimationVariableInt(arVariableName: string): number
  getBaseObject(): Form | null
  getContainerForms(): PapyrusObject[] | null
  getCurrentDestructionStage(): number
  getCurrentLocation(): Location | null
  getCurrentScene(): Scene | null
  getDisplayName(): string
  getEditorLocation(): Location | null
  getEnableParent(): ObjectReference | null
  getEnchantment(): Enchantment | null
  getFactionOwner(): Faction | null
  getHeadingAngle(akOther: ObjectReference | null): number
  getHeight(): number
  getItemCharge(): number
  getItemCount(akItem: Form | null): number
  getItemHealthPercent(): number
  getItemMaxCharge(): number
  getKey(): Key | null
  getLength(): number
  getLinkedRef(apKeyword: Keyword | null): ObjectReference | null
  getLockLevel(): number
  getMass(): number
  getNthForm(index: number): Form | null
  getNthLinkedRef(aiLinkedRef: number): ObjectReference | null
  getNthReferenceAlias(n: number): ReferenceAlias | null
  getNumItems(): number
  getNumReferenceAliases(): number
  getOpenState(): number
  getParentCell(): Cell | null
  getPoison(): Potion | null
  getPositionX(): number
  getPositionY(): number
  getPositionZ(): number
  getReferenceAliases(): PapyrusObject[] | null
  getScale(): number
  getTotalArmorWeight(): number
  getTotalItemWeight(): number
  getTriggerObjectCount(): number
  getVoiceType(): VoiceType | null
  getWidth(): number
  getWorldSpace(): WorldSpace | null
  hasEffectKeyword(akKeyword: Keyword | null): boolean
  hasNode(asNodeName: string): boolean
  hasRefType(akRefType: LocationRefType | null): boolean
  ignoreFriendlyHits(abIgnore: boolean): void
  interruptCast(): void
  is3DLoaded(): boolean
  isActivateChild(akChild: ObjectReference | null): boolean
  isActivationBlocked(): boolean
  isDeleted(): boolean
  isDisabled(): boolean
  isFurnitureInUse(abIgnoreReserved: boolean): boolean
  isFurnitureMarkerInUse(aiMarker: number, abIgnoreReserved: boolean): boolean
  isHarvested(): boolean
  isIgnoringFriendlyHits(): boolean
  isInDialogueWithPlayer(): boolean
  isLockBroken(): boolean
  isLocked(): boolean
  isMapMarkerVisible(): boolean
  isOffLimits(): boolean
  knockAreaEffect(afMagnitude: number, afRadius: number): void
  lock(abLock: boolean, abAsOwner: boolean): void
  moveTo(akTarget: ObjectReference | null, afXOffset: number, afYOffset: number, afZOffset: number, abMatchRotation: boolean): Promise<void>
  moveToInteractionLocation(akTarget: ObjectReference | null): Promise<void>
  moveToMyEditorLocation(): Promise<void>
  moveToNode(akTarget: ObjectReference | null, asNodeName: string): Promise<void>
  placeActorAtMe(akActorToPlace: ActorBase | null, aiLevelMod: number, akZone: EncounterZone | null): Actor | null
  placeAtMe(akFormToPlace: Form | null, aiCount: number, abForcePersist: boolean, abInitiallyDisabled: boolean): ObjectReference | null
  playAnimation(asAnimation: string): boolean
  playAnimationAndWait(asAnimation: string, asEventName: string): Promise<boolean>
  playGamebryoAnimation(asAnimation: string, abStartOver: boolean, afEaseInTime: number): boolean
  playImpactEffect(akImpactEffect: ImpactDataSet | null, asNodeName: string, afPickDirX: number, afPickDirY: number, afPickDirZ: number, afPickLength: number, abApplyNodeRotation: boolean, abUseNodeLocalRotation: boolean): boolean
  playSyncedAnimationAndWaitSS(asAnimation1: string, asEvent1: string, akObj2: ObjectReference | null, asAnimation2: string, asEvent2: string): Promise<boolean>
  playSyncedAnimationSS(asAnimation1: string, akObj2: ObjectReference | null, asAnimation2: string): boolean
  playTerrainEffect(asEffectModelName: string, asAttachBoneName: string): void
  processTrapHit(akTrap: ObjectReference | null, afDamage: number, afPushback: number, afXVel: number, afYVel: number, afZVel: number, afXPos: number, afYPos: number, afZPos: number, aeMaterial: number, afStagger: number): void
  pushActorAway(akActorToPush: Actor | null, aiKnockbackForce: number): void
  removeAllInventoryEventFilters(): void
  removeAllItems(akTransferTo: ObjectReference | null, abKeepOwnership: boolean, abRemoveQuestItems: boolean): void
  removeDependentAnimatedObjectReference(akDependent: ObjectReference | null): boolean
  removeInventoryEventFilter(akFilter: Form | null): void
  removeItem(akItemToRemove: Form | null, aiCount: number, abSilent: boolean, akOtherContainer: ObjectReference | null): void
  reset(akTarget: ObjectReference | null): Promise<void>
  resetInventory(): void
  say(akTopicToSay: Topic | null, akActorToSpeakAs: Actor | null, abSpeakInPlayersHead: boolean): void
  sendStealAlarm(akThief: Actor | null): void
  setActorCause(akActor: Actor | null): void
  setActorOwner(akActorBase: ActorBase | null): void
  setAngle(afXAngle: number, afYAngle: number, afZAngle: number): Promise<void>
  setAnimationVariableBool(arVariableName: string, abNewValue: boolean): void
  setAnimationVariableFloat(arVariableName: string, afNewValue: number): void
  setAnimationVariableInt(arVariableName: string, aiNewValue: number): void
  setDestroyed(abDestroyed: boolean): void
  setDisplayName(name: string, force: boolean): boolean
  setEnchantment(source: Enchantment | null, maxCharge: number): void
  setFactionOwner(akFaction: Faction | null): void
  setHarvested(harvested: boolean): void
  setItemCharge(charge: number): void
  setItemHealthPercent(health: number): void
  setItemMaxCharge(maxCharge: number): void
  setLockLevel(aiLockLevel: number): void
  setMotionType(aeMotionType: MotionType, abAllowActivate: boolean): Promise<void>
  setNoFavorAllowed(abNoFavor: boolean): void
  setOpen(abOpen: boolean): void
  setPosition(afX: number, afY: number, afZ: number): Promise<void>
  setScale(afScale: number): Promise<void>
  splineTranslateTo(afX: number, afY: number, afZ: number, afXAngle: number, afYAngle: number, afZAngle: number, afTangentMagnitude: number, afSpeed: number, afMaxRotationSpeed: number): void
  splineTranslateToRefNode(arTarget: ObjectReference | null, arNodeName: string, afTangentMagnitude: number, afSpeed: number, afMaxRotationSpeed: number): void
  stopTranslation(): void
  tetherToHorse(akHorse: ObjectReference | null): void
  translateTo(afX: number, afY: number, afZ: number, afXAngle: number, afYAngle: number, afZAngle: number, afSpeed: number, afMaxRotationSpeed: number): void
  waitForAnimationEvent(asEventName: string): Promise<boolean>
  getDistance(akOther: ObjectReference | null): number
}

// Based on Actor.pex
export declare class Actor extends ObjectReference {
  static from(papyrusObject: PapyrusObject | null): Actor | null
  addPerk(akPerk: Perk | null): void
  addShout(akShout: Shout | null): boolean
  addSpell(akSpell: Spell | null, abVerbose: boolean): boolean
  allowBleedoutDialogue(abCanTalk: boolean): void
  allowPCDialogue(abTalk: boolean): void
  attachAshPile(akAshPileBase: Form | null): void
  canFlyHere(): boolean
  changeHeadPart(hPart: HeadPart | null): void
  clearArrested(): void
  clearExpressionOverride(): void
  clearExtraArrows(): void
  clearForcedMovement(): void
  clearKeepOffsetFromActor(): void
  clearLookAt(): void
  damageActorValue(asValueName: string, afDamage: number): void
  dismount(): boolean
  dispelAllSpells(): void
  dispelSpell(akSpell: Spell | null): boolean
  doCombatSpellApply(akSpell: Spell | null, akTarget: ObjectReference | null): void
  drawWeapon(): void
  enableAI(abEnable: boolean): void
  endDeferredKill(): void
  equipItem(akItem: Form | null, abPreventRemoval: boolean, abSilent: boolean): void
  equipItemById(item: Form | null, itemId: number, equipSlot: number, preventUnequip: boolean, equipSound: boolean): void
  equipItemEx(item: Form | null, equipSlot: number, preventUnequip: boolean, equipSound: boolean): void
  equipShout(akShout: Shout | null): void
  equipSpell(akSpell: Spell | null, aiSource: number): void
  evaluatePackage(): void
  forceActorValue(asValueName: string, afNewValue: number): void
  forceMovementDirection(afXAngle: number, afYAngle: number, afZAngle: number): void
  forceMovementDirectionRamp(afXAngle: number, afYAngle: number, afZAngle: number, afRampTime: number): void
  forceMovementRotationSpeed(afXMult: number, afYMult: number, afZMult: number): void
  forceMovementRotationSpeedRamp(afXMult: number, afYMult: number, afZMult: number, afRampTime: number): void
  forceMovementSpeed(afSpeedMult: number): void
  forceMovementSpeedRamp(afSpeedMult: number, afRampTime: number): void
  forceTargetAngle(afXAngle: number, afYAngle: number, afZAngle: number): void
  forceTargetDirection(afXAngle: number, afYAngle: number, afZAngle: number): void
  forceTargetSpeed(afSpeed: number): void
  getActorValue(asValueName: string): number
  getActorValueMax(asValueName: string): number
  getActorValuePercentage(asValueName: string): number
  getBaseActorValue(asValueName: string): number
  getBribeAmount(): number
  getCombatState(): number
  getCombatTarget(): Actor | null
  getCrimeFaction(): Faction | null
  getCurrentPackage(): Package | null
  getDialogueTarget(): Actor | null
  getEquippedArmorInSlot(aiSlot: number): Armor | null
  getEquippedItemId(Location: number): number
  getEquippedItemType(aiHand: number): number
  getEquippedObject(Location: number): Form | null
  getEquippedShield(): Armor | null
  getEquippedShout(): Shout | null
  getEquippedSpell(aiSource: number): Spell | null
  getEquippedWeapon(abLeftHand: boolean): Weapon | null
  getFactionRank(akFaction: Faction | null): number
  getFactionReaction(akOther: Actor | null): number
  getFactions(minRank: number, maxRank: number): PapyrusObject[] | null
  getFlyingState(): number
  getForcedLandingMarker(): ObjectReference | null
  getFurnitureReference(): ObjectReference | null
  getGoldAmount(): number
  getHighestRelationshipRank(): number
  getKiller(): Actor | null
  getLevel(): number
  getLeveledActorBase(): ActorBase | null
  getLightLevel(): number
  getLowestRelationshipRank(): number
  getNoBleedoutRecovery(): boolean
  getNthSpell(n: number): Spell | null
  getPlayerControls(): boolean
  getRace(): Race | null
  getRelationshipRank(akOther: Actor | null): number
  getSitState(): number
  getSleepState(): number
  getSpellCount(): number
  getVoiceRecoveryTime(): number
  getWarmthRating(): number
  getWornForm(slotMask: number): Form | null
  getWornItemId(slotMask: number): number
  hasAssociation(akAssociation: AssociationType | null, akOther: Actor | null): boolean
  hasFamilyRelationship(akOther: Actor | null): boolean
  hasLOS(akOther: ObjectReference | null): boolean
  hasMagicEffect(akEffect: MagicEffect | null): boolean
  hasMagicEffectWithKeyword(akKeyword: Keyword | null): boolean
  hasParentRelationship(akOther: Actor | null): boolean
  hasPerk(akPerk: Perk | null): boolean
  hasSpell(akForm: Form | null): boolean
  isAIEnabled(): boolean
  isAlarmed(): boolean
  isAlerted(): boolean
  isAllowedToFly(): boolean
  isArrested(): boolean
  isArrestingTarget(): boolean
  isBeingRidden(): boolean
  isBleedingOut(): boolean
  isBribed(): boolean
  isChild(): boolean
  isCommandedActor(): boolean
  isDead(): boolean
  isDetectedBy(akOther: Actor | null): boolean
  isDoingFavor(): boolean
  isEquipped(akItem: Form | null): boolean
  isEssential(): boolean
  isFlying(): boolean
  isGhost(): boolean
  isGuard(): boolean
  isHostileToActor(akActor: Actor | null): boolean
  isInCombat(): boolean
  isInFaction(akFaction: Faction | null): boolean
  isInKillMove(): boolean
  isIntimidated(): boolean
  isOnMount(): boolean
  isOverEncumbered(): boolean
  isPlayerTeammate(): boolean
  isPlayersLastRiddenHorse(): boolean
  isRunning(): boolean
  isSneaking(): boolean
  isSprinting(): boolean
  isSwimming(): boolean
  isTrespassing(): boolean
  isUnconscious(): boolean
  isWeaponDrawn(): boolean
  keepOffsetFromActor(arTarget: Actor | null, afOffsetX: number, afOffsetY: number, afOffsetZ: number, afOffsetAngleX: number, afOffsetAngleY: number, afOffsetAngleZ: number, afCatchUpRadius: number, afFollowRadius: number): void
  kill(akKiller: Actor | null): void
  killSilent(akKiller: Actor | null): void
  modActorValue(asValueName: string, afAmount: number): void
  modFactionRank(akFaction: Faction | null, aiMod: number): void
  moveToPackageLocation(): Promise<void>
  openInventory(abForceOpen: boolean): void
  pathToReference(aTarget: ObjectReference | null, afWalkRunPercent: number): Promise<boolean>
  playIdle(akIdle: Idle | null): boolean
  playIdleWithTarget(akIdle: Idle | null, akTarget: ObjectReference | null): boolean
  playSubGraphAnimation(asEventName: string): void
  queueNiNodeUpdate(): void
  regenerateHead(): void
  removeFromAllFactions(): void
  removeFromFaction(akFaction: Faction | null): void
  removePerk(akPerk: Perk | null): void
  removeShout(akShout: Shout | null): boolean
  removeSpell(akSpell: Spell | null): boolean
  replaceHeadPart(oPart: HeadPart | null, newPart: HeadPart | null): void
  resetAI(): void
  resetExpressionOverrides(): void
  resetHealthAndLimbs(): void
  restoreActorValue(asValueName: string, afAmount: number): void
  resurrect(): Promise<void>
  sendAssaultAlarm(): void
  sendLycanthropyStateChanged(abIsWerewolf: boolean): void
  sendTrespassAlarm(akCriminal: Actor | null): void
  sendVampirismStateChanged(abIsVampire: boolean): void
  setActorValue(asValueName: string, afValue: number): void
  setAlert(abAlerted: boolean): void
  setAllowFlying(abAllowed: boolean): void
  setAllowFlyingEx(abAllowed: boolean, abAllowCrash: boolean, abAllowSearch: boolean): void
  setAlpha(afTargetAlpha: number, abFade: boolean): void
  setAttackActorOnSight(abAttackOnSight: boolean): void
  setBribed(abBribe: boolean): void
  setCrimeFaction(akFaction: Faction | null): void
  setCriticalStage(aiStage: number): void
  setDoingFavor(abDoingFavor: boolean): void
  setDontMove(abDontMove: boolean): void
  setExpressionModifier(index: number, value: number): void
  setExpressionOverride(aiMood: number, aiStrength: number): void
  setExpressionPhoneme(index: number, value: number): void
  setEyeTexture(akNewTexture: TextureSet | null): void
  setFactionRank(akFaction: Faction | null, aiRank: number): void
  setForcedLandingMarker(aMarker: ObjectReference | null): void
  setGhost(abIsGhost: boolean): void
  setHeadTracking(abEnable: boolean): void
  setIntimidated(abIntimidate: boolean): void
  setLookAt(akTarget: ObjectReference | null, abPathingLookAt: boolean): void
  setNoBleedoutRecovery(abAllowed: boolean): void
  setNotShowOnStealthMeter(abNotShow: boolean): void
  setOutfit(akOutfit: Outfit | null, abSleepOutfit: boolean): void
  setPlayerControls(abControls: boolean): void
  setPlayerResistingArrest(): void
  setPlayerTeammate(abTeammate: boolean, abCanDoFavor: boolean): void
  setRace(akRace: Race | null): void
  setRelationshipRank(akOther: Actor | null, aiRank: number): void
  setRestrained(abRestrained: boolean): void
  setSubGraphFloatVariable(asVariableName: string, afValue: number): void
  setUnconscious(abUnconscious: boolean): void
  setVehicle(akVehicle: ObjectReference | null): void
  setVoiceRecoveryTime(afTime: number): void
  sheatheWeapon(): void
  showBarterMenu(): void
  showGiftMenu(abGivingGift: boolean, apFilterList: FormList | null, abShowStolenItems: boolean, abUseFavorPoints: boolean): Promise<number>
  startCannibal(akTarget: Actor | null): void
  startCombat(akTarget: Actor | null): void
  startDeferredKill(): void
  startSneaking(): void
  startVampireFeed(akTarget: Actor | null): void
  stopCombat(): void
  stopCombatAlarm(): void
  trapSoul(akTarget: Actor | null): boolean
  unLockOwnedDoorsInCell(): void
  unequipAll(): void
  unequipItem(akItem: Form | null, abPreventEquip: boolean, abSilent: boolean): void
  unequipItemEx(item: Form | null, equipSlot: number, preventEquip: boolean): void
  unequipItemSlot(aiSlot: number): void
  unequipShout(akShout: Shout | null): void
  unequipSpell(akSpell: Spell | null, aiSource: number): void
  updateWeight(neckDelta: number): void
  willIntimidateSucceed(): boolean
  wornHasKeyword(akKeyword: Keyword | null): boolean
}

// Based on ActorBase.pex
export declare class ActorBase extends Form {
  static from(papyrusObject: PapyrusObject | null): ActorBase | null
  getClass(): Class | null
  getCombatStyle(): CombatStyle | null
  getDeadCount(): number
  getFaceMorph(index: number): number
  getFacePreset(index: number): number
  getFaceTextureSet(): TextureSet | null
  getGiftFilter(): FormList | null
  getHairColor(): ColorForm | null
  getHeight(): number
  getIndexOfHeadPartByType(type: number): number
  getIndexOfOverlayHeadPartByType(type: number): number
  getNthHeadPart(slotPart: number): HeadPart | null
  getNthOverlayHeadPart(slotPart: number): HeadPart | null
  getNthSpell(n: number): Spell | null
  getNumHeadParts(): number
  getNumOverlayHeadParts(): number
  getOutfit(bSleepOutfit: boolean): Outfit | null
  getRace(): Race | null
  getSex(): number
  getSkin(): Armor | null
  getSkinFar(): Armor | null
  getSpellCount(): number
  getTemplate(): ActorBase | null
  getVoiceType(): VoiceType | null
  getWeight(): number
  isEssential(): boolean
  isInvulnerable(): boolean
  isProtected(): boolean
  isUnique(): boolean
  setClass(c: Class | null): void
  setCombatStyle(cs: CombatStyle | null): void
  setEssential(abEssential: boolean): void
  setFaceMorph(value: number, index: number): void
  setFacePreset(value: number, index: number): void
  setFaceTextureSet(textures: TextureSet | null): void
  setHairColor(color: ColorForm | null): void
  setHeight(height: number): void
  setInvulnerable(abInvulnerable: boolean): void
  setNthHeadPart(HeadPart: HeadPart | null, slotPart: number): void
  setOutfit(akOutfit: Outfit | null, abSleepOutfit: boolean): void
  setProtected(abProtected: boolean): void
  setSkin(skin: Armor | null): void
  setSkinFar(skin: Armor | null): void
  setVoiceType(nVoice: VoiceType | null): void
  setWeight(weight: number): void
}

// Based on ActorValueInfo.pex
export declare class ActorValueInfo extends Form {
  static from(papyrusObject: PapyrusObject | null): ActorValueInfo | null
  addSkillExperience(exp: number): void
  getBaseValue(akActor: Actor | null): number
  getCurrentValue(akActor: Actor | null): number
  getExperienceForLevel(currentLevel: number): number
  getMaximumValue(akActor: Actor | null): number
  getPerkTree(list: FormList | null, akActor: Actor | null, unowned: boolean, allRanks: boolean): void
  getPerks(akActor: Actor | null, unowned: boolean, allRanks: boolean): PapyrusObject[] | null
  getSkillExperience(): number
  getSkillImproveMult(): number
  getSkillImproveOffset(): number
  getSkillLegendaryLevel(): number
  getSkillOffsetMult(): number
  getSkillUseMult(): number
  isSkill(): boolean
  setSkillExperience(exp: number): void
  setSkillImproveMult(value: number): void
  setSkillImproveOffset(value: number): void
  setSkillLegendaryLevel(level: number): void
  setSkillOffsetMult(value: number): void
  setSkillUseMult(value: number): void
  static getActorValueInfoByID(id: number): ActorValueInfo | null
  static getActorValueInfoByName(avName: string): ActorValueInfo | null
}

// Based on Alias.pex
export declare class Alias extends PapyrusObject {
  static from(papyrusObject: PapyrusObject | null): Alias | null
  getID(): number
  getName(): string
  getOwningQuest(): Quest | null
  registerForActorAction(actionType: number): void
  registerForAnimationEvent(akSender: ObjectReference | null, asEventName: string): boolean
  registerForCameraState(): void
  registerForControl(control: string): void
  registerForCrosshairRef(): void
  registerForKey(keyCode: number): void
  registerForLOS(akViewer: Actor | null, akTarget: ObjectReference | null): void
  registerForMenu(menuName: string): void
  registerForModEvent(eventName: string, callbackName: string): void
  registerForNiNodeUpdate(): void
  registerForSingleLOSGain(akViewer: Actor | null, akTarget: ObjectReference | null): void
  registerForSingleLOSLost(akViewer: Actor | null, akTarget: ObjectReference | null): void
  registerForSingleUpdate(afInterval: number): void
  registerForSingleUpdateGameTime(afInterval: number): void
  registerForSleep(): void
  registerForTrackedStatsEvent(): void
  registerForUpdate(afInterval: number): void
  registerForUpdateGameTime(afInterval: number): void
  sendModEvent(eventName: string, strArg: string, numArg: number): void
  startObjectProfiling(): void
  stopObjectProfiling(): void
  unregisterForActorAction(actionType: number): void
  unregisterForAllControls(): void
  unregisterForAllKeys(): void
  unregisterForAllMenus(): void
  unregisterForAllModEvents(): void
  unregisterForAnimationEvent(akSender: ObjectReference | null, asEventName: string): void
  unregisterForCameraState(): void
  unregisterForControl(control: string): void
  unregisterForCrosshairRef(): void
  unregisterForKey(keyCode: number): void
  unregisterForLOS(akViewer: Actor | null, akTarget: ObjectReference | null): void
  unregisterForMenu(menuName: string): void
  unregisterForModEvent(eventName: string): void
  unregisterForNiNodeUpdate(): void
  unregisterForSleep(): void
  unregisterForTrackedStatsEvent(): void
  unregisterForUpdate(): void
  unregisterForUpdateGameTime(): void
}

// Based on Ammo.pex
export declare class Ammo extends Form {
  static from(papyrusObject: PapyrusObject | null): Ammo | null
  getDamage(): number
  getProjectile(): Projectile | null
  isBolt(): boolean
}

// Based on MiscObject.pex
export declare class MiscObject extends Form {
  static from(papyrusObject: PapyrusObject | null): MiscObject | null
}

// Based on Apparatus.pex
export declare class Apparatus extends MiscObject {
  static from(papyrusObject: PapyrusObject | null): Apparatus | null
  getQuality(): number
  setQuality(quality: number): void
}

// Based on Armor.pex
export declare class Armor extends Form {
  static from(papyrusObject: PapyrusObject | null): Armor | null
  addSlotToMask(slotMask: number): number
  getArmorRating(): number
  getEnchantment(): Enchantment | null
  getIconPath(bFemalePath: boolean): string
  getMessageIconPath(bFemalePath: boolean): string
  getModelPath(bFemalePath: boolean): string
  getNthArmorAddon(n: number): ArmorAddon | null
  getNumArmorAddons(): number
  getSlotMask(): number
  getWarmthRating(): number
  getWeightClass(): number
  modArmorRating(modBy: number): void
  removeSlotFromMask(slotMask: number): number
  setArmorRating(armorRating: number): void
  setEnchantment(e: Enchantment | null): void
  setIconPath(path: string, bFemalePath: boolean): void
  setMessageIconPath(path: string, bFemalePath: boolean): void
  setModelPath(path: string, bFemalePath: boolean): void
  setSlotMask(slotMask: number): void
  setWeightClass(weightClass: number): void
  static getMaskForSlot(slot: number): number
}

// Based on ArmorAddon.pex
export declare class ArmorAddon extends Form {
  static from(papyrusObject: PapyrusObject | null): ArmorAddon | null
  addSlotToMask(slotMask: number): number
  getModelNthTextureSet(n: number, first: boolean, female: boolean): TextureSet | null
  getModelNumTextureSets(first: boolean, female: boolean): number
  getModelPath(firstPerson: boolean, female: boolean): string
  getNthAdditionalRace(n: number): Race | null
  getNumAdditionalRaces(): number
  getSlotMask(): number
  removeSlotFromMask(slotMask: number): number
  setModelNthTextureSet(texture: TextureSet | null, n: number, first: boolean, female: boolean): void
  setModelPath(path: string, firstPerson: boolean, female: boolean): void
  setSlotMask(slotMask: number): void
}

// Based on Art.pex
export declare class Art extends Form {
  static from(papyrusObject: PapyrusObject | null): Art | null
  getModelPath(): string
  setModelPath(path: string): void
}

// Based on AssociationType.pex
export declare class AssociationType extends Form {
  static from(papyrusObject: PapyrusObject | null): AssociationType | null
}

// Based on Book.pex
export declare class Book extends Form {
  static from(papyrusObject: PapyrusObject | null): Book | null
  getSkill(): number
  getSpell(): Spell | null
  isRead(): boolean
  isTakeable(): boolean
}

// Based on Cell.pex
export declare class Cell extends Form {
  static from(papyrusObject: PapyrusObject | null): Cell | null
  getActorOwner(): ActorBase | null
  getFactionOwner(): Faction | null
  getNthRef(n: number, formTypeFilter: number): ObjectReference | null
  getNumRefs(formTypeFilter: number): number
  getWaterLevel(): number
  isAttached(): boolean
  isInterior(): boolean
  reset(): void
  setActorOwner(akActor: ActorBase | null): void
  setFactionOwner(akFaction: Faction | null): void
  setFogColor(aiNearRed: number, aiNearGreen: number, aiNearBlue: number, aiFarRed: number, aiFarGreen: number, aiFarBlue: number): void
  setFogPlanes(afNear: number, afFar: number): void
  setFogPower(afPower: number): void
  setPublic(abPublic: boolean): void
}

// Based on Class.pex
export declare class Class extends Form {
  static from(papyrusObject: PapyrusObject | null): Class | null
}

// Based on ColorForm.pex
export declare class ColorForm extends Form {
  static from(papyrusObject: PapyrusObject | null): ColorForm | null
  getColor(): number
  setColor(color: number): void
}

// Based on CombatStyle.pex
export declare class CombatStyle extends Form {
  static from(papyrusObject: PapyrusObject | null): CombatStyle | null
  getAllowDualWielding(): boolean
  getAvoidThreatChance(): number
  getCloseRangeDuelingCircleMult(): number
  getCloseRangeDuelingFallbackMult(): number
  getCloseRangeFlankingFlankDistance(): number
  getCloseRangeFlankingStalkTime(): number
  getDefensiveMult(): number
  getFlightDiveBombChance(): number
  getFlightFlyingAttackChance(): number
  getFlightHoverChance(): number
  getGroupOffensiveMult(): number
  getLongRangeStrafeMult(): number
  getMagicMult(): number
  getMeleeAttackStaggeredMult(): number
  getMeleeBashAttackMult(): number
  getMeleeBashMult(): number
  getMeleeBashPowerAttackMult(): number
  getMeleeBashRecoiledMult(): number
  getMeleeMult(): number
  getMeleePowerAttackBlockingMult(): number
  getMeleePowerAttackStaggeredMult(): number
  getMeleeSpecialAttackMult(): number
  getOffensiveMult(): number
  getRangedMult(): number
  getShoutMult(): number
  getStaffMult(): number
  getUnarmedMult(): number
  setAllowDualWielding(allow: boolean): void
  setAvoidThreatChance(chance: number): void
  setCloseRangeDuelingCircleMult(mult: number): void
  setCloseRangeDuelingFallbackMult(mult: number): void
  setCloseRangeFlankingFlankDistance(mult: number): void
  setCloseRangeFlankingStalkTime(mult: number): void
  setDefensiveMult(mult: number): void
  setFlightDiveBombChance(chance: number): void
  setFlightFlyingAttackChance(mult: number): void
  setFlightHoverChance(chance: number): void
  setGroupOffensiveMult(mult: number): void
  setLongRangeStrafeMult(mult: number): void
  setMagicMult(mult: number): void
  setMeleeAttackStaggeredMult(mult: number): void
  setMeleeBashAttackMult(mult: number): void
  setMeleeBashMult(mult: number): void
  setMeleeBashPowerAttackMult(mult: number): void
  setMeleeBashRecoiledMult(mult: number): void
  setMeleeMult(mult: number): void
  setMeleePowerAttackBlockingMult(mult: number): void
  setMeleePowerAttackStaggeredMult(mult: number): void
  setMeleeSpecialAttackMult(mult: number): void
  setOffensiveMult(mult: number): void
  setRangedMult(mult: number): void
  setShoutMult(mult: number): void
  setStaffMult(mult: number): void
  setUnarmedMult(mult: number): void
}

// Based on ConstructibleObject.pex
export declare class ConstructibleObject extends MiscObject {
  static from(papyrusObject: PapyrusObject | null): ConstructibleObject | null
  getNthIngredient(n: number): Form | null
  getNthIngredientQuantity(n: number): number
  getNumIngredients(): number
  getResult(): Form | null
  getResultQuantity(): number
  getWorkbenchKeyword(): Keyword | null
  setNthIngredient(required: Form | null, n: number): void
  setNthIngredientQuantity(value: number, n: number): void
  setResult(result: Form | null): void
  setResultQuantity(quantity: number): void
  setWorkbenchKeyword(aKeyword: Keyword | null): void
}

// Based on Container.pex
export declare class Container extends Form {
  static from(papyrusObject: PapyrusObject | null): Container | null
}

// Based on Debug.pex
export declare class Debug extends PapyrusObject {
  static from(papyrusObject: PapyrusObject | null): Debug | null
  static centerOnCell(param1: string): void
  static centerOnCellAndWait(param1: string): Promise<number>
  static closeUserLog(param1: string): void
  static dBSendPlayerPosition(): void
  static debugChannelNotify(param1: string, param2: string): void
  static dumpAliasData(param1: Quest | null): void
  static getConfigName(): Promise<string>
  static getPlatformName(): Promise<string>
  static getVersionNumber(): Promise<string>
  static messageBox(param1: string): void
  static notification(param1: string): void
  static openUserLog(param1: string): boolean
  static playerMoveToAndWait(param1: string): Promise<number>
  static quitGame(): void
  static sendAnimationEvent(param1: ObjectReference | null, param2: string): void
  static setFootIK(param1: boolean): void
  static setGodMode(param1: boolean): void
  static showRefPosition(arRef: ObjectReference | null): void
  static startScriptProfiling(param1: string): void
  static startStackProfiling(): void
  static stopScriptProfiling(param1: string): void
  static stopStackProfiling(): void
  static takeScreenshot(param1: string): void
  static toggleAI(): void
  static toggleCollisions(): void
  static toggleMenus(): void
  static trace(param1: string, param2: number): void
  static traceStack(param1: string, param2: number): void
  static traceUser(param1: string, param2: string, param3: number): boolean
}

// Based on DefaultObjectManager.pex
export declare class DefaultObjectManager extends Form {
  static from(papyrusObject: PapyrusObject | null): DefaultObjectManager | null
  getForm(key: string): Form | null
  setForm(key: string, newForm: Form | null): void
}

// Based on Door.pex
export declare class Door extends Form {
  static from(papyrusObject: PapyrusObject | null): Door | null
}

// Based on EffectShader.pex
export declare class EffectShader extends Form {
  static from(papyrusObject: PapyrusObject | null): EffectShader | null
  play(param1: ObjectReference | null, param2: number): void
  stop(param1: ObjectReference | null): void
}

// Based on Enchantment.pex
export declare class Enchantment extends Form {
  static from(papyrusObject: PapyrusObject | null): Enchantment | null
  getBaseEnchantment(): Enchantment | null
  getCostliestEffectIndex(): number
  getKeywordRestrictions(): FormList | null
  getNthEffectArea(index: number): number
  getNthEffectDuration(index: number): number
  getNthEffectMagicEffect(index: number): MagicEffect | null
  getNthEffectMagnitude(index: number): number
  getNumEffects(): number
  isHostile(): boolean
  setKeywordRestrictions(newKeywordList: FormList | null): void
  setNthEffectArea(index: number, value: number): void
  setNthEffectDuration(index: number, value: number): void
  setNthEffectMagnitude(index: number, value: number): void
}

// Based on EncounterZone.pex
export declare class EncounterZone extends Form {
  static from(papyrusObject: PapyrusObject | null): EncounterZone | null
}

// Based on EquipSlot.pex
export declare class EquipSlot extends Form {
  static from(papyrusObject: PapyrusObject | null): EquipSlot | null
  getNthParent(n: number): EquipSlot | null
  getNumParents(): number
}

// Based on Explosion.pex
export declare class Explosion extends Form {
  static from(papyrusObject: PapyrusObject | null): Explosion | null
}

// Based on Faction.pex
export declare class Faction extends Form {
  static from(papyrusObject: PapyrusObject | null): Faction | null
  canPayCrimeGold(): boolean
  clearFactionFlag(flag: number): void
  getBuySellList(): FormList | null
  getCrimeGold(): number
  getCrimeGoldNonViolent(): number
  getCrimeGoldViolent(): number
  getInfamy(): number
  getInfamyNonViolent(): number
  getInfamyViolent(): number
  getMerchantContainer(): ObjectReference | null
  getReaction(akOther: Faction | null): number
  getStolenItemValueCrime(): number
  getStolenItemValueNoCrime(): number
  getVendorEndHour(): number
  getVendorRadius(): number
  getVendorStartHour(): number
  isFactionFlagSet(flag: number): boolean
  isFactionInCrimeGroup(akOther: Faction | null): boolean
  isNotSellBuy(): boolean
  isPlayerExpelled(): boolean
  modCrimeGold(aiAmount: number, abViolent: boolean): void
  modReaction(akOther: Faction | null, aiAmount: number): void
  onlyBuysStolenItems(): boolean
  playerPayCrimeGold(abRemoveStolenItems: boolean, abGoToJail: boolean): void
  sendAssaultAlarm(): void
  sendPlayerToJail(abRemoveInventory: boolean, abRealJail: boolean): Promise<void>
  setAlly(akOther: Faction | null, abSelfIsFriendToOther: boolean, abOtherIsFriendToSelf: boolean): void
  setBuySellList(akList: FormList | null): void
  setCrimeGold(aiGold: number): void
  setCrimeGoldViolent(aiGold: number): void
  setEnemy(akOther: Faction | null, abSelfIsNeutralToOther: boolean, abOtherIsNeutralToSelf: boolean): void
  setFactionFlag(flag: number): void
  setMerchantContainer(akContainer: ObjectReference | null): void
  setNotSellBuy(notSellBuy: boolean): void
  setOnlyBuysStolenItems(onlyStolen: boolean): void
  setPlayerEnemy(abIsEnemy: boolean): void
  setPlayerExpelled(abIsExpelled: boolean): void
  setReaction(akOther: Faction | null, aiNewValue: number): void
  setVendorEndHour(hour: number): void
  setVendorRadius(radius: number): void
  setVendorStartHour(hour: number): void
}

// Based on Flora.pex
export declare class Flora extends Activator {
  static from(papyrusObject: PapyrusObject | null): Flora | null
  getHarvestSound(): SoundDescriptor | null
  getIngredient(): Form | null
  setHarvestSound(akSoundDescriptor: SoundDescriptor | null): void
  setIngredient(akIngredient: Form | null): void
}

// Based on FormList.pex
export declare class FormList extends Form {
  static from(papyrusObject: PapyrusObject | null): FormList | null
  addForm(apForm: Form | null): void
  addForms(forms: PapyrusObject[] | null): void
  find(apForm: Form | null): number
  getAt(aiIndex: number): Form | null
  getSize(): number
  hasForm(akForm: Form | null): boolean
  removeAddedForm(apForm: Form | null): void
  revert(): void
  toArray(): PapyrusObject[] | null
}

// Based on Furniture.pex
export declare class Furniture extends Activator {
  static from(papyrusObject: PapyrusObject | null): Furniture | null
}

// Based on Game.pex
export declare class Game extends PapyrusObject {
  static from(papyrusObject: PapyrusObject | null): Game | null
  static addAchievement(aiAchievementID: number): void
  static addHavokBallAndSocketConstraint(arRefA: ObjectReference | null, arRefANode: string, arRefB: ObjectReference | null, arRefBNode: string, afRefALocalOffsetX: number, afRefALocalOffsetY: number, afRefALocalOffsetZ: number, afRefBLocalOffsetX: number, afRefBLocalOffsetY: number, afRefBLocalOffsetZ: number): Promise<boolean>
  static addPerkPoints(aiPerkPoints: number): void
  static advanceSkill(asSkillName: string, afMagnitude: number): void
  static calculateFavorCost(aiFavorPrice: number): number
  static clearPrison(): void
  static clearTempEffects(): void
  static disablePlayerControls(abMovement: boolean, abFighting: boolean, abCamSwitch: boolean, abLooking: boolean, abSneaking: boolean, abMenu: boolean, abActivate: boolean, abJournalTabs: boolean, aiDisablePOVType: number): void
  static enableFastTravel(abEnable: boolean): void
  static enablePlayerControls(abMovement: boolean, abFighting: boolean, abCamSwitch: boolean, abLooking: boolean, abSneaking: boolean, abMenu: boolean, abActivate: boolean, abJournalTabs: boolean, aiDisablePOVType: number): void
  static fadeOutGame(abFadingOut: boolean, abBlackFade: boolean, afSecsBeforeFade: number, afFadeDuration: number): void
  static fastTravel(akDestination: ObjectReference | null): void
  static findClosestActor(afX: number, afY: number, afZ: number, afRadius: number): Actor | null
  static findClosestReferenceOfAnyTypeInList(arBaseObjects: FormList | null, afX: number, afY: number, afZ: number, afRadius: number): ObjectReference | null
  static findClosestReferenceOfType(arBaseObject: Form | null, afX: number, afY: number, afZ: number, afRadius: number): ObjectReference | null
  static findRandomActor(afX: number, afY: number, afZ: number, afRadius: number): Actor | null
  static findRandomReferenceOfAnyTypeInList(arBaseObjects: FormList | null, afX: number, afY: number, afZ: number, afRadius: number): ObjectReference | null
  static findRandomReferenceOfType(arBaseObject: Form | null, afX: number, afY: number, afZ: number, afRadius: number): ObjectReference | null
  static forceFirstPerson(): void
  static forceThirdPerson(): void
  static getCameraState(): number
  static getCurrentConsoleRef(): ObjectReference | null
  static getCurrentCrosshairRef(): ObjectReference | null
  static getDialogueTarget(): ObjectReference | null
  static getExperienceForLevel(currentLevel: number): number
  static getForm(aiFormID: number): Form | null
  static getFormEx(formId: number): Form | null
  static getFormFromFile(aiFormID: number, asFilename: string): Form | null
  static getGameSettingFloat(asGameSetting: string): number
  static getGameSettingInt(asGameSetting: string): number
  static getGameSettingString(asGameSetting: string): Promise<string>
  static getHotkeyBoundObject(hotkey: number): Form | null
  static getLightModAuthor(idx: number): string
  static getLightModByName(name: string): number
  static getLightModCount(): number
  static getLightModDependencyCount(idx: number): number
  static getLightModDescription(idx: number): string
  static getLightModName(idx: number): string
  static getModAuthor(modIndex: number): string
  static getModByName(name: string): number
  static getModCount(): number
  static getModDependencyCount(modIndex: number): number
  static getModDescription(modIndex: number): string
  static getModName(modIndex: number): string
  static getNthLightModDependency(modIdx: number, idx: number): number
  static getNthTintMaskColor(n: number): number
  static getNthTintMaskTexturePath(n: number): string
  static getNthTintMaskType(n: number): number
  static getNumTintMasks(): number
  static getNumTintsByType(type: number): number
  static getPerkPoints(): number
  static getPlayerExperience(): number
  static getPlayerGrabbedRef(): ObjectReference | null
  static getPlayerMovementMode(): boolean
  static getPlayersLastRiddenHorse(): Actor | null
  static getRealHoursPassed(): number
  static getSunPositionX(): number
  static getSunPositionY(): number
  static getSunPositionZ(): number
  static getTintMaskColor(type: number, index: number): number
  static getTintMaskTexturePath(type: number, index: number): string
  static hideTitleSequenceMenu(): void
  static incrementSkill(asSkillName: string): void
  static incrementSkillBy(asSkillName: string, aiCount: number): void
  static incrementStat(asStatName: string, aiModAmount: number): void
  static isActivateControlsEnabled(): boolean
  static isCamSwitchControlsEnabled(): boolean
  static isFastTravelControlsEnabled(): boolean
  static isFastTravelEnabled(): boolean
  static isFightingControlsEnabled(): boolean
  static isJournalControlsEnabled(): boolean
  static isLookingControlsEnabled(): boolean
  static isMenuControlsEnabled(): boolean
  static isMovementControlsEnabled(): boolean
  static isObjectFavorited(Form: Form | null): boolean
  static isPlayerSungazing(): boolean
  static isPluginInstalled(name: string): boolean
  static isSneakingControlsEnabled(): boolean
  static isWordUnlocked(akWord: WordOfPower | null): boolean
  static loadGame(name: string): void
  static modPerkPoints(perkPoints: number): void
  static playBink(asFilename: string, abInterruptible: boolean, abMuteAudio: boolean, abMuteMusic: boolean, abLetterbox: boolean): void
  static precacheCharGen(): void
  static precacheCharGenClear(): void
  static queryStat(asStat: string): number
  static quitToMainMenu(): void
  static removeHavokConstraints(arFirstRef: ObjectReference | null, arFirstRefNodeName: string, arSecondRef: ObjectReference | null, arSecondRefNodeName: string): Promise<boolean>
  static requestAutosave(): void
  static requestModel(asModelName: string): void
  static requestSave(): void
  static saveGame(name: string): void
  static sendWereWolfTransformation(): void
  static serveTime(): void
  static setAllowFlyingMountLandingRequests(abAllow: boolean): void
  static setBeastForm(abEntering: boolean): void
  static setCameraTarget(arTarget: Actor | null): void
  static setGameSettingBool(setting: string, value: boolean): void
  static setGameSettingFloat(setting: string, value: number): void
  static setGameSettingInt(setting: string, value: number): void
  static setGameSettingString(setting: string, value: string): void
  static setHudCartMode(abSetCartMode: boolean): void
  static setInChargen(abDisableSaving: boolean, abDisableWaiting: boolean, abShowControlsDisabledMessage: boolean): void
  static setMiscStat(name: string, value: number): void
  static setNthTintMaskColor(n: number, color: number): void
  static setNthTintMaskTexturePath(path: string, n: number): void
  static setPerkPoints(perkPoints: number): void
  static setPlayerAIDriven(abAIDriven: boolean): void
  static setPlayerExperience(exp: number): void
  static setPlayerLevel(level: number): void
  static setPlayerReportCrime(abReportCrime: boolean): void
  static setPlayersLastRiddenHorse(horse: Actor | null): void
  static setSittingRotation(afValue: number): void
  static setSunGazeImageSpaceModifier(apImod: ImageSpaceModifier | null): void
  static setTintMaskColor(color: number, type: number, index: number): void
  static setTintMaskTexturePath(path: string, type: number, index: number): void
  static showFirstPersonGeometry(abShow: boolean): void
  static showLimitedRaceMenu(): void
  static showRaceMenu(): void
  static showTitleSequenceMenu(): void
  static showTrainingMenu(aTrainer: Actor | null): void
  static startTitleSequence(asSequenceName: string): void
  static teachWord(akWord: WordOfPower | null): void
  static triggerScreenBlood(aiValue: number): void
  static unbindObjectHotkey(hotkey: number): void
  static unlockWord(akWord: WordOfPower | null): void
  static updateHairColor(): void
  static updateThirdPerson(): void
  static updateTintMaskColors(): void
  static usingGamepad(): boolean
  static getPlayer(): Actor | null
  static shakeCamera(akSource: ObjectReference | null, afStrength: number, afDuration: number): void
  static shakeController(afSmallMotorStrength: number, afBigMotorStreangth: number, afDuration: number): void
}

// Based on GlobalVariable.pex
export declare class GlobalVariable extends Form {
  static from(papyrusObject: PapyrusObject | null): GlobalVariable | null
  getValue(): number
  setValue(param1: number): void
}

// Based on Hazard.pex
export declare class Hazard extends Form {
  static from(papyrusObject: PapyrusObject | null): Hazard | null
}

// Based on HeadPart.pex
export declare class HeadPart extends Form {
  static from(papyrusObject: PapyrusObject | null): HeadPart | null
  getIndexOfExtraPart(p: HeadPart | null): number
  getNthExtraPart(n: number): HeadPart | null
  getNumExtraParts(): number
  getPartName(): string
  getType(): number
  getValidRaces(): FormList | null
  hasExtraPart(p: HeadPart | null): boolean
  isExtraPart(): boolean
  setValidRaces(vRaces: FormList | null): void
  static getHeadPart(name: string): HeadPart | null
}

// Based on Idle.pex
export declare class Idle extends Form {
  static from(papyrusObject: PapyrusObject | null): Idle | null
}

// Based on ImageSpaceModifier.pex
export declare class ImageSpaceModifier extends Form {
  static from(papyrusObject: PapyrusObject | null): ImageSpaceModifier | null
  apply(param1: number): void
  applyCrossFade(param1: number): void
  popTo(param1: ImageSpaceModifier | null, param2: number): void
  remove(): void
  static removeCrossFade(param1: number): void
}

// Based on ImpactDataSet.pex
export declare class ImpactDataSet extends Form {
  static from(papyrusObject: PapyrusObject | null): ImpactDataSet | null
}

// Based on Ingredient.pex
export declare class Ingredient extends Form {
  static from(papyrusObject: PapyrusObject | null): Ingredient | null
  getCostliestEffectIndex(): number
  getEffectAreas(): number[] | null
  getEffectDurations(): number[] | null
  getEffectMagnitudes(): number[] | null
  getIsNthEffectKnown(index: number): boolean
  getMagicEffects(): PapyrusObject[] | null
  getNthEffectArea(index: number): number
  getNthEffectDuration(index: number): number
  getNthEffectMagicEffect(index: number): MagicEffect | null
  getNthEffectMagnitude(index: number): number
  getNumEffects(): number
  isHostile(): boolean
  learnAllEffects(): void
  learnEffect(aiIndex: number): void
  learnNextEffect(): number
  setNthEffectArea(index: number, value: number): void
  setNthEffectDuration(index: number, value: number): void
  setNthEffectMagnitude(index: number, value: number): void
}

// Based on Input.pex
export declare class Input extends PapyrusObject {
  static from(papyrusObject: PapyrusObject | null): Input | null
  static getMappedControl(keycode: number): string
  static getMappedKey(control: string, deviceType: number): number
  static getNthKeyPressed(n: number): number
  static getNumKeysPressed(): number
  static holdKey(dxKeycode: number): void
  static isKeyPressed(dxKeycode: number): boolean
  static releaseKey(dxKeycode: number): void
  static tapKey(dxKeycode: number): void
}

// Based on Key.pex
export declare class Key extends MiscObject {
  static from(papyrusObject: PapyrusObject | null): Key | null
}

// Based on Keyword.pex
export declare class Keyword extends Form {
  static from(papyrusObject: PapyrusObject | null): Keyword | null
  getString(): string
  sendStoryEvent(akLoc: Location | null, akRef1: ObjectReference | null, akRef2: ObjectReference | null, aiValue1: number, aiValue2: number): void
  sendStoryEventAndWait(akLoc: Location | null, akRef1: ObjectReference | null, akRef2: ObjectReference | null, aiValue1: number, aiValue2: number): Promise<boolean>
  static getKeyword(key: string): Keyword | null
}

// Based on LeveledActor.pex
export declare class LeveledActor extends Form {
  static from(papyrusObject: PapyrusObject | null): LeveledActor | null
  addForm(apForm: Form | null, aiLevel: number): void
  getNthCount(n: number): number
  getNthForm(n: number): Form | null
  getNthLevel(n: number): number
  getNumForms(): number
  revert(): void
  setNthCount(n: number, count: number): void
  setNthLevel(n: number, level: number): void
}

// Based on LeveledItem.pex
export declare class LeveledItem extends Form {
  static from(papyrusObject: PapyrusObject | null): LeveledItem | null
  addForm(apForm: Form | null, aiLevel: number, aiCount: number): void
  getChanceGlobal(): GlobalVariable | null
  getChanceNone(): number
  getNthCount(n: number): number
  getNthForm(n: number): Form | null
  getNthLevel(n: number): number
  getNumForms(): number
  revert(): void
  setChanceGlobal(glob: GlobalVariable | null): void
  setChanceNone(chance: number): void
  setNthCount(n: number, count: number): void
  setNthLevel(n: number, level: number): void
}

// Based on LeveledSpell.pex
export declare class LeveledSpell extends Form {
  static from(papyrusObject: PapyrusObject | null): LeveledSpell | null
  addForm(apForm: Form | null, aiLevel: number): void
  getChanceNone(): number
  getNthForm(n: number): Form | null
  getNthLevel(n: number): number
  getNumForms(): number
  revert(): void
  setChanceNone(chance: number): void
  setNthLevel(n: number, level: number): void
}

// Based on Light.pex
export declare class Light extends Form {
  static from(papyrusObject: PapyrusObject | null): Light | null
  getWarmthRating(): number
}

// Based on Location.pex
export declare class Location extends Form {
  static from(papyrusObject: PapyrusObject | null): Location | null
  getKeywordData(param1: Keyword | null): number
  getRefTypeAliveCount(param1: LocationRefType | null): number
  getRefTypeDeadCount(param1: LocationRefType | null): number
  hasCommonParent(param1: Location | null, param2: Keyword | null): boolean
  hasRefType(param1: LocationRefType | null): boolean
  isChild(param1: Location | null): boolean
  isCleared(): boolean
  isLoaded(): boolean
  setCleared(param1: boolean): void
  setKeywordData(param1: Keyword | null, param2: number): void
}

// Based on LocationAlias.pex
export declare class LocationAlias extends Alias {
  static from(papyrusObject: PapyrusObject | null): LocationAlias | null
  clear(): void
  forceLocationTo(param1: Location | null): void
  getLocation(): Location | null
}

// Based on LocationRefType.pex
export declare class LocationRefType extends Keyword {
  static from(papyrusObject: PapyrusObject | null): LocationRefType | null
}

// Based on MagicEffect.pex
export declare class MagicEffect extends Form {
  static from(papyrusObject: PapyrusObject | null): MagicEffect | null
  clearEffectFlag(flag: number): void
  getArea(): number
  getAssociatedSkill(): Promise<string>
  getBaseCost(): number
  getCastTime(): number
  getCastingArt(): Art | null
  getCastingType(): number
  getDeliveryType(): number
  getEnchantArt(): Art | null
  getEnchantShader(): EffectShader | null
  getEquipAbility(): Spell | null
  getExplosion(): Explosion | null
  getHitEffectArt(): Art | null
  getHitShader(): EffectShader | null
  getImageSpaceMod(): ImageSpaceModifier | null
  getImpactDataSet(): ImpactDataSet | null
  getLight(): Light | null
  getPerk(): Perk | null
  getProjectile(): Projectile | null
  getResistance(): string
  getSkillLevel(): number
  getSkillUsageMult(): number
  getSounds(): PapyrusObject[] | null
  isEffectFlagSet(flag: number): boolean
  setArea(area: number): void
  setAssociatedSkill(skill: string): void
  setBaseCost(cost: number): void
  setCastTime(castTime: number): void
  setCastingArt(obj: Art | null): void
  setEffectFlag(flag: number): void
  setEnchantArt(obj: Art | null): void
  setEnchantShader(obj: EffectShader | null): void
  setEquipAbility(obj: Spell | null): void
  setExplosion(obj: Explosion | null): void
  setHitEffectArt(obj: Art | null): void
  setHitShader(obj: EffectShader | null): void
  setImageSpaceMod(obj: ImageSpaceModifier | null): void
  setImpactDataSet(obj: ImpactDataSet | null): void
  setLight(obj: Light | null): void
  setPerk(obj: Perk | null): void
  setProjectile(obj: Projectile | null): void
  setResistance(skill: string): void
  setSkillLevel(level: number): void
  setSkillUsageMult(usageMult: number): void
}

// Based on Message.pex
export declare class Message extends Form {
  static from(papyrusObject: PapyrusObject | null): Message | null
  show(param1: number, param2: number, param3: number, param4: number, param5: number, param6: number, param7: number, param8: number, param9: number): Promise<number>
  showAsHelpMessage(param1: string, param2: number, param3: number, param4: number): void
  static resetHelpMessage(param1: string): void
}

// Based on MusicType.pex
export declare class MusicType extends Form {
  static from(papyrusObject: PapyrusObject | null): MusicType | null
  add(): void
  remove(): void
}

// Based on NetImmerse.pex
export declare class NetImmerse extends PapyrusObject {
  static from(papyrusObject: PapyrusObject | null): NetImmerse | null
  static getNodeLocalPosition(ref: ObjectReference | null, node: string, _in: number[] | null, firstPerson: boolean): boolean
  static getNodeLocalPositionX(ref: ObjectReference | null, node: string, firstPerson: boolean): number
  static getNodeLocalPositionY(ref: ObjectReference | null, node: string, firstPerson: boolean): number
  static getNodeLocalPositionZ(ref: ObjectReference | null, node: string, firstPerson: boolean): number
  static getNodeLocalRotationEuler(ref: ObjectReference | null, node: string, _in: number[] | null, firstPerson: boolean): boolean
  static getNodeLocalRotationMatrix(ref: ObjectReference | null, node: string, _in: number[] | null, firstPerson: boolean): boolean
  static getNodeScale(ref: ObjectReference | null, node: string, firstPerson: boolean): number
  static getNodeWorldPosition(ref: ObjectReference | null, node: string, _in: number[] | null, firstPerson: boolean): boolean
  static getNodeWorldPositionX(ref: ObjectReference | null, node: string, firstPerson: boolean): number
  static getNodeWorldPositionY(ref: ObjectReference | null, node: string, firstPerson: boolean): number
  static getNodeWorldPositionZ(ref: ObjectReference | null, node: string, firstPerson: boolean): number
  static getNodeWorldRotationEuler(ref: ObjectReference | null, node: string, _in: number[] | null, firstPerson: boolean): boolean
  static getNodeWorldRotationMatrix(ref: ObjectReference | null, node: string, _in: number[] | null, firstPerson: boolean): boolean
  static getRelativeNodePosition(ref: ObjectReference | null, nodeA: string, nodeB: string, _in: number[] | null, firstPerson: boolean): boolean
  static getRelativeNodePositionX(ref: ObjectReference | null, nodeA: string, nodeB: string, firstPerson: boolean): number
  static getRelativeNodePositionY(ref: ObjectReference | null, nodeA: string, nodeB: string, firstPerson: boolean): number
  static getRelativeNodePositionZ(ref: ObjectReference | null, nodeA: string, nodeB: string, firstPerson: boolean): number
  static hasNode(ref: ObjectReference | null, node: string, firstPerson: boolean): boolean
  static setNodeLocalPosition(ref: ObjectReference | null, node: string, _in: number[] | null, firstPerson: boolean): boolean
  static setNodeLocalPositionX(ref: ObjectReference | null, node: string, x: number, firstPerson: boolean): void
  static setNodeLocalPositionY(ref: ObjectReference | null, node: string, y: number, firstPerson: boolean): void
  static setNodeLocalPositionZ(ref: ObjectReference | null, node: string, z: number, firstPerson: boolean): void
  static setNodeLocalRotationEuler(ref: ObjectReference | null, node: string, _in: number[] | null, firstPerson: boolean): boolean
  static setNodeLocalRotationMatrix(ref: ObjectReference | null, node: string, _in: number[] | null, firstPerson: boolean): boolean
  static setNodeScale(ref: ObjectReference | null, node: string, scale: number, firstPerson: boolean): void
  static setNodeTextureSet(ref: ObjectReference | null, node: string, tSet: TextureSet | null, firstPerson: boolean): void
}

// Based on Outfit.pex
export declare class Outfit extends Form {
  static from(papyrusObject: PapyrusObject | null): Outfit | null
  getNthPart(n: number): Form | null
  getNumParts(): number
}

// Based on Projectile.pex
export declare class Projectile extends Form {
  static from(papyrusObject: PapyrusObject | null): Projectile | null
}

// Based on Package.pex
export declare class Package extends Form {
  static from(papyrusObject: PapyrusObject | null): Package | null
  getOwningQuest(): Quest | null
  getTemplate(): Package | null
}

// Based on Perk.pex
export declare class Perk extends Form {
  static from(papyrusObject: PapyrusObject | null): Perk | null
  getNextPerk(): Perk | null
  getNthEntryLeveledList(n: number): LeveledItem | null
  getNthEntryPriority(n: number): number
  getNthEntryQuest(n: number): Quest | null
  getNthEntryRank(n: number): number
  getNthEntrySpell(n: number): Spell | null
  getNthEntryStage(n: number): number
  getNthEntryText(n: number): string
  getNthEntryValue(n: number, i: number): number
  getNumEntries(): number
  setNthEntryLeveledList(n: number, lList: LeveledItem | null): boolean
  setNthEntryPriority(n: number, priority: number): boolean
  setNthEntryQuest(n: number, newQuest: Quest | null): boolean
  setNthEntryRank(n: number, rank: number): boolean
  setNthEntrySpell(n: number, newSpell: Spell | null): boolean
  setNthEntryStage(n: number, stage: number): boolean
  setNthEntryText(n: number, newText: string): boolean
  setNthEntryValue(n: number, i: number, value: number): boolean
}

// Based on Potion.pex
export declare class Potion extends Form {
  static from(papyrusObject: PapyrusObject | null): Potion | null
  getCostliestEffectIndex(): number
  getEffectAreas(): number[] | null
  getEffectDurations(): number[] | null
  getEffectMagnitudes(): number[] | null
  getMagicEffects(): PapyrusObject[] | null
  getNthEffectArea(index: number): number
  getNthEffectDuration(index: number): number
  getNthEffectMagicEffect(index: number): MagicEffect | null
  getNthEffectMagnitude(index: number): number
  getNumEffects(): number
  getUseSound(): SoundDescriptor | null
  isFood(): boolean
  isHostile(): boolean
  isPoison(): boolean
  setNthEffectArea(index: number, value: number): void
  setNthEffectDuration(index: number, value: number): void
  setNthEffectMagnitude(index: number, value: number): void
}

// Based on Quest.pex
export declare class Quest extends Form {
  static from(papyrusObject: PapyrusObject | null): Quest | null
  completeAllObjectives(): void
  completeQuest(): void
  failAllObjectives(): void
  getAlias(aiAliasID: number): Alias | null
  getAliasById(aliasId: number): Alias | null
  getAliasByName(name: string): Alias | null
  getAliases(): PapyrusObject[] | null
  getCurrentStageID(): number
  getID(): string
  getNthAlias(index: number): Alias | null
  getNumAliases(): number
  getPriority(): number
  isActive(): boolean
  isCompleted(): boolean
  isObjectiveCompleted(aiObjective: number): boolean
  isObjectiveDisplayed(aiObjective: number): boolean
  isObjectiveFailed(aiObjective: number): boolean
  isRunning(): boolean
  isStageDone(aiStage: number): boolean
  isStarting(): boolean
  isStopped(): boolean
  isStopping(): boolean
  reset(): void
  setActive(abActive: boolean): void
  setCurrentStageID(aiStageID: number): Promise<boolean>
  setObjectiveCompleted(aiObjective: number, abCompleted: boolean): void
  setObjectiveDisplayed(aiObjective: number, abDisplayed: boolean, abForce: boolean): void
  setObjectiveFailed(aiObjective: number, abFailed: boolean): void
  start(): Promise<boolean>
  stop(): void
  updateCurrentInstanceGlobal(aUpdateGlobal: GlobalVariable | null): boolean
  static getQuest(editorId: string): Quest | null
}

// Based on Race.pex
export declare class Race extends Form {
  static from(papyrusObject: PapyrusObject | null): Race | null
  clearRaceFlag(n: number): void
  getDefaultVoiceType(female: boolean): VoiceType | null
  getNthSpell(n: number): Spell | null
  getSkin(): Armor | null
  getSpellCount(): number
  isRaceFlagSet(n: number): boolean
  setDefaultVoiceType(female: boolean, voice: VoiceType | null): void
  setRaceFlag(n: number): void
  setSkin(skin: Armor | null): void
  static getNthPlayableRace(n: number): Race | null
  static getNumPlayableRaces(): number
  static getRace(editorId: string): Race | null
}

// Based on ReferenceAlias.pex
export declare class ReferenceAlias extends Alias {
  static from(papyrusObject: PapyrusObject | null): ReferenceAlias | null
  addInventoryEventFilter(param1: Form | null): void
  clear(): void
  forceRefTo(param1: ObjectReference | null): void
  getReference(): ObjectReference | null
  removeAllInventoryEventFilters(): void
  removeInventoryEventFilter(param1: Form | null): void
}

// Based on Spell.pex
export declare class Spell extends Form {
  static from(papyrusObject: PapyrusObject | null): Spell | null
  cast(akSource: ObjectReference | null, akTarget: ObjectReference | null): Promise<void>
  getCastTime(): number
  getCostliestEffectIndex(): number
  getEffectAreas(): number[] | null
  getEffectDurations(): number[] | null
  getEffectMagnitudes(): number[] | null
  getEffectiveMagickaCost(caster: Actor | null): number
  getEquipType(): EquipSlot | null
  getMagicEffects(): PapyrusObject[] | null
  getMagickaCost(): number
  getNthEffectArea(index: number): number
  getNthEffectDuration(index: number): number
  getNthEffectMagicEffect(index: number): MagicEffect | null
  getNthEffectMagnitude(index: number): number
  getNumEffects(): number
  getPerk(): Perk | null
  isHostile(): boolean
  preload(): void
  remoteCast(akSource: ObjectReference | null, akBlameActor: Actor | null, akTarget: ObjectReference | null): Promise<void>
  setEquipType(type: EquipSlot | null): void
  setNthEffectArea(index: number, value: number): void
  setNthEffectDuration(index: number, value: number): void
  setNthEffectMagnitude(index: number, value: number): void
  unload(): void
}

// Based on Static.pex
export declare class Static extends Form {
  static from(papyrusObject: PapyrusObject | null): Static | null
}

// Based on Scene.pex
export declare class Scene extends Form {
  static from(papyrusObject: PapyrusObject | null): Scene | null
  forceStart(): void
  getOwningQuest(): Quest | null
  isActionComplete(param1: number): boolean
  isPlaying(): boolean
  start(): void
  stop(): void
}

// Based on Scroll.pex
export declare class Scroll extends Form {
  static from(papyrusObject: PapyrusObject | null): Scroll | null
  cast(akSource: ObjectReference | null, akTarget: ObjectReference | null): Promise<void>
  getCastTime(): number
  getCostliestEffectIndex(): number
  getEffectAreas(): number[] | null
  getEffectDurations(): number[] | null
  getEffectMagnitudes(): number[] | null
  getEquipType(): EquipSlot | null
  getMagicEffects(): PapyrusObject[] | null
  getNthEffectArea(index: number): number
  getNthEffectDuration(index: number): number
  getNthEffectMagicEffect(index: number): MagicEffect | null
  getNthEffectMagnitude(index: number): number
  getNumEffects(): number
  getPerk(): Perk | null
  setEquipType(type: EquipSlot | null): void
  setNthEffectArea(index: number, value: number): void
  setNthEffectDuration(index: number, value: number): void
  setNthEffectMagnitude(index: number, value: number): void
}

// Based on ShaderParticleGeometry.pex
export declare class ShaderParticleGeometry extends Form {
  static from(papyrusObject: PapyrusObject | null): ShaderParticleGeometry | null
  apply(param1: number): void
  remove(param1: number): void
}

// Based on Shout.pex
export declare class Shout extends Form {
  static from(papyrusObject: PapyrusObject | null): Shout | null
  getNthRecoveryTime(n: number): number
  getNthSpell(n: number): Spell | null
  getNthWordOfPower(n: number): WordOfPower | null
  setNthRecoveryTime(n: number, time: number): void
  setNthSpell(n: number, aSpell: Spell | null): void
  setNthWordOfPower(n: number, aWoop: WordOfPower | null): void
}

// Based on SoulGem.pex
export declare class SoulGem extends MiscObject {
  static from(papyrusObject: PapyrusObject | null): SoulGem | null
  getGemSize(): number
  getSoulSize(): number
}

// Based on Sound.pex
export declare class Sound extends Form {
  static from(papyrusObject: PapyrusObject | null): Sound | null
  getDescriptor(): SoundDescriptor | null
  play(akSource: ObjectReference | null): number
  playAndWait(akSource: ObjectReference | null): Promise<boolean>
  static setInstanceVolume(aiPlaybackInstance: number, afVolume: number): void
  static stopInstance(aiPlaybackInstance: number): void
}

// Based on SoundCategory.pex
export declare class SoundCategory extends Form {
  static from(papyrusObject: PapyrusObject | null): SoundCategory | null
  mute(): void
  pause(): void
  setFrequency(param1: number): void
  setVolume(param1: number): void
  unMute(): void
  unPause(): void
}

// Based on SoundDescriptor.pex
export declare class SoundDescriptor extends Form {
  static from(papyrusObject: PapyrusObject | null): SoundDescriptor | null
  getDecibelAttenuation(): number
  getDecibelVariance(): number
  getFrequencyShift(): number
  getFrequencyVariance(): number
  setDecibelAttenuation(dbAttenuation: number): void
  setDecibelVariance(dbVariance: number): void
  setFrequencyShift(frequencyShift: number): void
  setFrequencyVariance(frequencyVariance: number): void
}

// Based on TESModPlatform.pex
export declare class TESModPlatform extends PapyrusObject {
  static from(papyrusObject: PapyrusObject | null): TESModPlatform | null
  static addItemEx(containerRefr: ObjectReference | null, item: Form | null, countDelta: number, health: number, enchantment: Enchantment | null, maxCharge: number, removeEnchantmentOnUnequip: boolean, chargePercent: number, textDisplayData: string, soul: number, poison: Potion | null, poisonCount: number): void
  static applyArtObject(refr: ObjectReference | null, art: Art | null, duration: number): boolean
  static applyChangeForm(refr: ObjectReference | null, bodyHex: string, flags: number, version: number, remapRows: string): string
  static clearTintMasks(targetActor: Actor | null): void
  static createNpc(): ActorBase | null
  static evaluateLeveledNpc(commaSeparatedListOfIds: string): ActorBase | null
  static getNthVtableElement(pointer: Form | null, pointerOffset: number, elementIndex: number): number
  static getSkinColor(base: ActorBase | null): ColorForm | null
  static isPlayerRunningEnabled(): boolean
  static moveRefrToPosition(refr: ObjectReference | null, cell: Cell | null, world: WorldSpace | null, posX: number, posY: number, posZ: number, rotX: number, rotY: number, rotZ: number): void
  static pushOwner(owner: Form | null): void
  static pushTintMask(targetActor: Actor | null, type: number, argb: number, texturePath: string): void
  static pushWornState(worn: boolean, wornLeft: boolean): void
  static resetContainer(container: Form | null): void
  static resizeHeadpartsArray(npc: ActorBase | null, newSize: number): void
  static resizeTintsArray(newSize: number): void
  static applyChangeFormResult(refr: ObjectReference | null): string
  static serializeChangeForm(refr: ObjectReference | null): string
  static setFormIdUnsafe(Form: Form | null, newId: number): void
  static setNpcHairColor(npc: ActorBase | null, hairColor: number): void
  static setNpcRace(npc: ActorBase | null, race: Race | null): void
  static setNpcSex(npc: ActorBase | null, sex: number): void
  static setNpcSkinColor(npc: ActorBase | null, skinColor: number): void
  static setWeaponDrawnMode(actor: Actor | null, mode: number): void
  static stopArtObject(refr: ObjectReference | null, art: Art | null): boolean
  static updateEquipment(actor: Actor | null, item: Form | null, leftHand: boolean): void
}

// Based on TalkingActivator.pex
export declare class TalkingActivator extends Activator {
  static from(papyrusObject: PapyrusObject | null): TalkingActivator | null
}

// Based on TextureSet.pex
export declare class TextureSet extends Form {
  static from(papyrusObject: PapyrusObject | null): TextureSet | null
  getNthTexturePath(n: number): string
  getNumTexturePaths(): number
  setNthTexturePath(n: number, texturePath: string): void
}

// Based on Topic.pex
export declare class Topic extends Form {
  static from(papyrusObject: PapyrusObject | null): Topic | null
  add(): void
}

// Based on TopicInfo.pex
export declare class TopicInfo extends Form {
  static from(papyrusObject: PapyrusObject | null): TopicInfo | null
  getOwningQuest(): Quest | null
}

// Based on TreeObject.pex
export declare class TreeObject extends Form {
  static from(papyrusObject: PapyrusObject | null): TreeObject | null
  getHarvestSound(): SoundDescriptor | null
  getIngredient(): Form | null
  setHarvestSound(akSoundDescriptor: SoundDescriptor | null): void
  setIngredient(akIngredient: Form | null): void
}

// Based on Ui.pex
export declare class Ui extends PapyrusObject {
  static from(papyrusObject: PapyrusObject | null): Ui | null
  static closeCustomMenu(): void
  static getBool(menuName: string, target: string): boolean
  static getFloat(menuName: string, target: string): number
  static getInt(menuName: string, target: string): number
  static getString(menuName: string, target: string): string
  static invokeBool(menuName: string, target: string, arg: boolean): void
  static invokeBoolA(menuName: string, target: string, args: boolean[] | null): void
  static invokeFloat(menuName: string, target: string, arg: number): void
  static invokeFloatA(menuName: string, target: string, args: number[] | null): void
  static invokeForm(menuName: string, target: string, arg: Form | null): void
  static invokeInt(menuName: string, target: string, arg: number): void
  static invokeIntA(menuName: string, target: string, args: number[] | null): void
  static invokeString(menuName: string, target: string, arg: string): void
  static invokeStringA(menuName: string, target: string, args: string[] | null): void
  static isMenuOpen(menuName: string): boolean
  static isTextInputEnabled(): boolean
  static openCustomMenu(swfPath: string, flags: number): void
  static setBool(menuName: string, target: string, value: boolean): void
  static setFloat(menuName: string, target: string, value: number): void
  static setInt(menuName: string, target: string, value: number): void
  static setString(menuName: string, target: string, value: string): void
}

// Based on VisualEffect.pex
export declare class VisualEffect extends Form {
  static from(papyrusObject: PapyrusObject | null): VisualEffect | null
  play(param1: ObjectReference | null, param2: number, param3: ObjectReference | null): void
  stop(param1: ObjectReference | null): void
}

// Based on VoiceType.pex
export declare class VoiceType extends Form {
  static from(papyrusObject: PapyrusObject | null): VoiceType | null
}

// Based on Weapon.pex
export declare class Weapon extends Form {
  static from(papyrusObject: PapyrusObject | null): Weapon | null
  fire(akSource: ObjectReference | null, akAmmo: Ammo | null): void
  getBaseDamage(): number
  getCritDamage(): number
  getCritEffect(): Spell | null
  getCritEffectOnDeath(): boolean
  getCritMultiplier(): number
  getEnchantment(): Enchantment | null
  getEnchantmentValue(): number
  getEquipType(): EquipSlot | null
  getEquippedModel(): Static | null
  getIconPath(): string
  getMaxRange(): number
  getMessageIconPath(): string
  getMinRange(): number
  getModelPath(): string
  getReach(): number
  getResist(): string
  getSkill(): string
  getSpeed(): number
  getStagger(): number
  getTemplate(): Weapon | null
  getWeaponType(): number
  setBaseDamage(damage: number): void
  setCritDamage(damage: number): void
  setCritEffect(ce: Spell | null): void
  setCritEffectOnDeath(ceod: boolean): void
  setCritMultiplier(crit: number): void
  setEnchantment(e: Enchantment | null): void
  setEnchantmentValue(value: number): void
  setEquipType(type: EquipSlot | null): void
  setEquippedModel(model: Static | null): void
  setIconPath(path: string): void
  setMaxRange(maxRange: number): void
  setMessageIconPath(path: string): void
  setMinRange(minRange: number): void
  setModelPath(path: string): void
  setReach(reach: number): void
  setResist(resist: string): void
  setSkill(skill: string): void
  setSpeed(speed: number): void
  setStagger(stagger: number): void
  setWeaponType(type: number): void
}

// Based on Weather.pex
export declare class Weather extends Form {
  static from(papyrusObject: PapyrusObject | null): Weather | null
  forceActive(abOverride: boolean): void
  getClassification(): number
  getFogDistance(day: boolean, type: number): number
  getSunDamage(): number
  getSunGlare(): number
  getWindDirection(): number
  getWindDirectionRange(): number
  setActive(abOverride: boolean, abAccelerate: boolean): void
  static findWeather(auiType: number): Weather | null
  static getCurrentWeather(): Weather | null
  static getCurrentWeatherTransition(): number
  static getOutgoingWeather(): Weather | null
  static getSkyMode(): number
  static releaseOverride(): void
}

// Based on WordOfPower.pex
export declare class WordOfPower extends Form {
  static from(papyrusObject: PapyrusObject | null): WordOfPower | null
}

// Based on WorldSpace.pex
export declare class WorldSpace extends Form {
  static from(papyrusObject: PapyrusObject | null): WorldSpace | null
}

// Based on Utility.pex
export declare class Utility extends PapyrusObject {
  static from(papyrusObject: PapyrusObject | null): Utility | null
  static captureFrameRate(numFrames: number): string
  static createAliasArray(size: number, fill: Alias | null): PapyrusObject[] | null
  static createBoolArray(size: number, fill: boolean): boolean[] | null
  static createFloatArray(size: number, fill: number): number[] | null
  static createFormArray(size: number, fill: Form | null): PapyrusObject[] | null
  static createIntArray(size: number, fill: number): number[] | null
  static createStringArray(size: number, fill: string): string[] | null
  static endFrameRateCapture(): void
  static gameTimeToString(afGameTime: number): Promise<string>
  static getAverageFrameRate(): number
  static getBudgetCount(): number
  static getBudgetName(aiBudgetNumber: number): string
  static getCurrentBudget(aiBudgetNumber: number): number
  static getCurrentGameTime(): number
  static getCurrentMemory(): number
  static getCurrentRealTime(): number
  static getINIBool(ini: string): boolean
  static getINIFloat(ini: string): number
  static getINIInt(ini: string): number
  static getINIString(ini: string): string
  static getMaxFrameRate(): number
  static getMinFrameRate(): number
  static isInMenuMode(): boolean
  static overBudget(aiBudgetNumber: number): boolean
  static randomFloat(afMin: number, afMax: number): number
  static randomInt(aiMin: number, aiMax: number): number
  static resizeAliasArray(source: PapyrusObject[] | null, size: number, fill: Alias | null): PapyrusObject[] | null
  static resizeBoolArray(source: boolean[] | null, size: number, fill: boolean): boolean[] | null
  static resizeFloatArray(source: number[] | null, size: number, fill: number): number[] | null
  static resizeFormArray(source: PapyrusObject[] | null, size: number, fill: Form | null): PapyrusObject[] | null
  static resizeIntArray(source: number[] | null, size: number, fill: number): number[] | null
  static resizeStringArray(source: string[] | null, size: number, fill: string): string[] | null
  static setINIBool(ini: string, value: boolean): void
  static setINIFloat(ini: string, value: number): void
  static setINIInt(ini: string, value: number): void
  static setINIString(ini: string, value: string): void
  static startFrameRateCapture(): void
  static wait(afSeconds: number): Promise<void>
  static waitGameTime(afHours: number): Promise<void>
  static waitMenuMode(afSeconds: number): Promise<void>
}
