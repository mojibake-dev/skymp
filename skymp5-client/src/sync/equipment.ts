import {
  Actor,
  Ammo,
  DefaultObjectManager,
  EquipSlot,
  Game,
  ObjectReference,
  Shout,
  Spell,
  Ui,
  Utility,
  Weapon,
  setInventory,
} from 'skyrimPlatform';

import { logLab, logTrace } from '../logging';
import { Entry, Inventory, addItemExEntry, getInventory, readWorn } from './inventory';
import { toLocalWornInventory } from './createdForms';
import { toEquipAfterDress } from "./wornDress";
import { HandSlots, isBothHandsSlot } from "./handSlots";

export const enum SpellType {
  Left,
  Right,
  Voice,
  Instant,
}

export const getEquipedSpell = (
  refr: ObjectReference,
  spellType: SpellType,
): number => {
  const actor = Actor.from(refr);

  if (!actor) {
    return 0;
  }

  switch (spellType) {
    case SpellType.Left: {
      const spell = actor.getEquippedSpell(SpellType.Left);
      return spell ? spell.getFormID() : 0;
    }
    case SpellType.Right: {
      const spell = actor.getEquippedSpell(SpellType.Right);
      return spell ? spell.getFormID() : 0;
    }
    case SpellType.Voice: {
      // the voice slot holds a power (a spell)
      // or a shout, which getEquippedSpell does not return
      const spell = actor.getEquippedSpell(SpellType.Voice);
      if (spell) {
        return spell.getFormID();
      }
      const shout = actor.getEquippedShout();
      return shout ? shout.getFormID() : 0;
    }
    case SpellType.Instant: {
      const spell = actor.getEquippedSpell(SpellType.Instant);
      return spell ? spell.getFormID() : 0;
    }
    default: {
      return 0;
    }
  }
};

export interface Equipment {
  inv: Inventory;
  leftSpell?: number;
  rightSpell?: number;
  voiceSpell?: number;
  instantSpell?: number;
  numChanges: number;
}

// the extras a stack keeps between two reads (the ones the inventory's
// match compares, the worn flag and the charge left aside)
const hasLastingExtras = (e: Entry): boolean =>
  e.health !== undefined || e.enchantmentId !== undefined || e.maxCharge !== undefined ||
  e.soul !== undefined || e.poisonId !== undefined;

const filterWorn = (inv: Inventory): Inventory => {
  return { entries: inv.entries.filter((x) => x.worn || x.wornLeft) };
};

const removeUnnecessaryExtra = (inv: Inventory, ignoreAmmo: boolean): Inventory => {
  // a figure wears its quiver, as many arrows
  // as never run out (the shooter showed no arrows on the
  // other screen once the figure's were taken away). Its bow
  // releasing in this game launches an arrow of its own beside the one the
  // server's ArrowShot launches along the shooter's aim and draw
  // (two launches for one shot); Skyrim
  // Platform's launch hook drops that one (FridaHooks.cpp), so only the
  // relayed arrow flies. The player keeps its own, as many as it has.
  return {
    entries: inv.entries.map((x) => {
      const r: Entry = JSON.parse(JSON.stringify(x));
      r.chargePercent = r.maxCharge;
      if (ignoreAmmo) {
        // the engine's container changes
        // count a stack against the base container, so a kit given below
        // the base's default reads negative (iron arrows -23, gold -10 on
        // both lab seats); the wire's count is a u32 and refused the whole
        // equipment report on every send (MpClientPlugin-logs.txt, t5
        // E_JSON_SHAPE), so neither seat's gear reached the server. A worn
        // stack exists: one at least
        r.count = Ammo.from(Game.getFormEx(x.baseId)) ? Math.max(1, r.count) : 1;
      } else {
        r.count = Ammo.from(Game.getFormEx(x.baseId)) ? 1000 : 1;
      }
      delete r.name;
      return r;
    }),
  };
};

export const getEquipment = (ac: Actor, numChanges: number): Equipment => {
  return {
    inv: getInventory(ac),
    leftSpell: getEquipedSpell(ac, SpellType.Left),
    rightSpell: getEquipedSpell(ac, SpellType.Right),
    voiceSpell: getEquipedSpell(ac, SpellType.Voice),
    instantSpell: getEquipedSpell(ac, SpellType.Instant),
    numChanges,
  };
};

export const syncSpellEquipment = (
  ac: Actor,
  spellBaseId: number | undefined,
  spellType: SpellType,
) => {
  // a shout goes to the voice slot by its own call
  const isVoice = spellType === SpellType.Voice;
  if (spellBaseId !== undefined && spellBaseId > 0) {
    const form = Game.getFormEx(spellBaseId);
    const shout = isVoice ? Shout.from(form) : null;
    if (shout) {
      ac.equipShout(shout);
    } else {
      ac.equipSpell(Spell.from(form), spellType);
    }
  } else {
    const equipedSpell = ac.getEquippedSpell(spellType);

    if (equipedSpell) {
      ac.unequipSpell(equipedSpell, spellType);
    }

    const equipedShout = isVoice ? ac.getEquippedShout() : null;
    if (equipedShout) {
      ac.unequipShout(equipedShout);
    }
  }
};

// A reference the engine is letting go has nothing to dress, and the
// equipment natives on it crash the engine: a deleted one (a copy the
// cleaner or a respawn let go: UnequipAll on one crashes with
// EXCEPTION_ACCESS_VIOLATION on a reference flagged
// kDeleted), and a disabled one on its way there (FormView.destroy disables
// a copy, latent until the engine has it out of its process lists, then
// deletes it, SkyrimSE+0x6D88F0 under Actor.UnequipAll reading the
// process's equipped object, by its minidump). A figure the
// server holds disabled is dressed once it is enabled again: FormView
// keeps its apply pending until one lands. FormView also waits for a
// copy's 3D (an actor with loaded 3D is in a process list): a copy just
// enabled at its spawn may not be in one yet, which isDisabled() cannot
// see (a copy right after a teardown). The
// player's own paths take this test alone: its process is permanent and
// its 3D is out during loads.
export const cannotDress = (ac: Actor): boolean => ac.isDeleted() || ac.isDisabled();

// ADR-063: the engine that
// simulates an NPC owns what it wears, the other seats render it: an NPC
// copy this game does not simulate wears what its simulator's engine has
// on, as a change to what its own engine dressed it in (the fate's roll at
// its load, its base's outfit), never a strip: each item the simulator
// wears and the copy does not is equipped (added first when the copy lacks
// it, one count, silent: a look, not a loot), each item the copy wears and
// the simulator does not is taken off, and nothing is removed from its
// inventory. The hands keep slice 3's rule: the right hand the worn weapon
// (a WEAP record, FormType 41, among the worn entries), the left the
// wornLeft entry (a weapon, a shield, a torch), each changed only when it
// differs from what the copy holds, their spells as a figure's. The rest of
// the list (the biped slots: armor, a skin a script equipped, the quiver)
// is the copy's own worn read (readWorn, the engine's worn flags) against
// the list. A two-handed weapon (its record's ETYP the BothHands slot) is the
// right hand's alone: the engine reads it in both hands (getEquippedObject 1
// and 0, the host's report wearing it worn and wornLeft at once), and a
// left-hand row for it would unequip the weapon from both hands whenever a
// record names it in the right hand alone, so the copy's weapon would go off
// and on again and its draw find an empty hand. The caller holds the guards
// (cannotDress, the copy's 3D, the
// update's context: FormView's applyNpcWorn). Returns the base ids it
// equipped and took off, for the view's line.
// The engine's default object record (Skyrim.esm's DOBJ, form 0x31), read
// through SKSE's DefaultObjectManager once: its right-, left- and either-hand
// slots by key
const kDefaultObjects = 0x31;
let defaultHands: HandSlots | null = null;
const readDefaultHands = (): HandSlots | null => {
  if (defaultHands) {
    return defaultHands;
  }
  const objects = DefaultObjectManager.from(Game.getFormEx(kDefaultObjects));
  if (!objects) {
    return null;
  }
  const id = (key: string): number => objects.getForm(key)?.getFormID() ?? 0;
  const read = { right: id("RHEQ"), left: id("LHEQ"), either: id("EHEQ") };
  if (read.right && read.left) {
    defaultHands = read;
  }
  return read;
};

// whether a weapon's own record names the both-hands slot (its ETYP; 0 and a
// non-weapon are not), judged by the slot's parents (handSlots.ts)
const isBothHands = (baseId: number): boolean => {
  if (!baseId) {
    return false;
  }
  const slot: EquipSlot | null | undefined = Weapon.from(Game.getFormEx(baseId))?.getEquipType();
  if (!slot) {
    return false;
  }
  const parents: number[] = [];
  for (let i = 0; i < slot.getNumParents(); ++i) {
    parents.push(slot.getNthParent(i)?.getFormID() ?? 0);
  }
  return isBothHandsSlot({ id: slot.getFormID(), parents }, readDefaultHands());
};

export const applyWorn = (ac: Actor, eq: Equipment): { equipped: number[]; unequipped: number[] } => {
  const done = { equipped: new Array<number>(), unequipped: new Array<number>() };
  if (cannotDress(ac)) {
    return done;
  }
  const typeOf = (baseId: number): number => Game.getFormEx(baseId)?.getType() ?? 0;
  const right = eq.inv.entries.find((e) => e.worn && typeOf(e.baseId) === 41)?.baseId ?? 0;
  const left = eq.inv.entries.find((e) => e.wornLeft)?.baseId ?? 0;
  // equipItemEx's slots: 1 the right hand, 2 the left, 0 the item's own;
  // getEquippedObject's: 1 the right hand, 0 the left
  const heldRight = ac.getEquippedObject(1)?.getFormID() ?? 0;
  const heldLeft = ac.getEquippedObject(0)?.getFormID() ?? 0;
  // the copy's worn read before any change below, the hands set apart
  const hands = new Set<number>([right, left, heldRight, heldLeft].filter((id) => id !== 0));
  const has = readWorn(ac.getFormID()).filter((id) => !hands.has(id));
  // the rest of the list: what it wears beyond the hands; a weapon is a
  // hand's alone (a second worn weapon in a record is no slot's)
  const want = new Set<number>();
  for (const e of eq.inv.entries) {
    if (e.worn && !e.wornLeft && e.baseId !== 0 && !hands.has(e.baseId) && typeOf(e.baseId) !== 41) {
      want.add(e.baseId);
    }
  }
  // a two-hander is one ask, in the right hand, whether the record names it
  // worn (right) or, with no right, wornLeft alone (a host whose engine read
  // it in the left hand only). Its left hand holds nothing else: anything the
  // copy holds there besides it comes off (a left row asking for nothing). A
  // two-hander the copy holds in both hands is the right row's to keep or
  // take off, never the left's too
  const twoHander = isBothHands(right) ? right : right === 0 && isBothHands(left) ? left : 0;
  const heldBoth = heldRight !== 0 && heldRight === heldLeft && isBothHands(heldRight);
  const leftNow = heldBoth ? 0 : heldLeft;
  const handRows: Array<{ slot: number; current: number; baseId: number }> = [
    { slot: 1, current: heldRight, baseId: twoHander || right },
  ];
  if (!twoHander) {
    handRows.push({ slot: 2, current: leftNow, baseId: left });
  } else if (leftNow !== 0 && leftNow !== twoHander) {
    handRows.push({ slot: 2, current: leftNow, baseId: 0 });
  }
  for (const hand of handRows) {
    if (hand.current === hand.baseId) {
      continue;
    }
    if (hand.current !== 0) {
      const held = Game.getFormEx(hand.current);
      if (held) {
        ac.unequipItem(held, false, true);
        done.unequipped.push(hand.current);
      }
    }
    if (hand.baseId !== 0) {
      const form = Game.getFormEx(hand.baseId);
      if (form) {
        if (ac.getItemCount(form) < 1) {
          ac.addItem(form, 1, true);
        }
        ac.equipItemEx(form, hand.slot, false, false);
        done.equipped.push(hand.baseId);
      }
    }
  }
  // taken off first, then put on, so a piece sharing a slot with one going
  // finds the slot free (the engine's own order: SetDefaultOutfit removes,
  // then dresses)
  for (const baseId of has) {
    if (want.has(baseId)) {
      continue;
    }
    const form = Game.getFormEx(baseId);
    if (form) {
      ac.unequipItem(form, false, true);
      done.unequipped.push(baseId);
    }
  }
  const worn = new Set<number>(has);
  want.forEach((baseId) => {
    if (worn.has(baseId)) {
      return;
    }
    const form = Game.getFormEx(baseId);
    if (form) {
      if (ac.getItemCount(form) < 1) {
        ac.addItem(form, 1, true);
      }
      ac.equipItemEx(form, 0, false, false);
      done.equipped.push(baseId);
    }
  });
  syncSpellEquipment(ac, eq.leftSpell, SpellType.Left);
  syncSpellEquipment(ac, eq.rightSpell, SpellType.Right);
  return done;
};

// a player's figure: a copy on the Player base 0x7 or on a base this game
// made for its appearance (an id of 0xff000000 and up); never an actor from
// the game files (npc-puppet's puppets keep their own spells)
export const isFigureBase = (ac: Actor): boolean => {
  const base = ac.getBaseObject();
  if (!base) {
    return false;
  }
  const baseId = base.getFormID();
  return baseId === 0x7 || baseId >= 0xff000000;
};

// ADR-046: a figure carries
// only what the server gives it. A distributor (SPID) hands every non-player
// actor the layer's abilities at its load, and a figure is such an actor to
// it, so a figure would run a resident's cloaks against the real player
// (Stealth Detection Fixes' madDetectionCloak on every NPC, its
// detection probes). The actor's added spells (Actor.getNthSpell
// lists them, not the base's or the race's) are kept to the ones the server
// equips; the rest are removed. Returns how many went. keepAlso: the spells
// the figure's race overlay adds (ADR-068 rung 5;
// sync/raceOverlay.ts), the server's too.
export const keepOnlyServerSpells = (ac: Actor, eq: Equipment, keepAlso: readonly number[] = []): number => {
  const keep = new Set<number>([eq.leftSpell ?? 0, eq.rightSpell ?? 0, eq.voiceSpell ?? 0, eq.instantSpell ?? 0, ...keepAlso]);
  const foreign: Spell[] = [];
  const count = ac.getSpellCount();
  for (let i = 0; i < count; ++i) {
    const spell = ac.getNthSpell(i);
    if (spell && !keep.has(spell.getFormID())) {
      foreign.push(spell);
    }
  }
  for (const spell of foreign) {
    ac.removeSpell(spell);
  }
  return foreign.length;
};

// after a relaunch
// the player's record lost the weapons in its hands. applyEquipment's
// setInventory lists every worn entry with its hand, but the Skyrim Platform
// native equips with forceEquip only for an actor other than 0x14
// (InventoryApi.cpp SetInventory), and on the player armor sticks while
// weapons do not; upstream knew (sendInputsService.ts onLoadGame: "Currently
// only armor is equipped after relogging"). Three seconds after the load that
// service reports the engine's hands, empty, the server replaces the record's
// equipment whole, and the bow is gone: every shot was judged against an
// empty hand. So the player's hands are set the way applyWorn sets an NPC
// copy's: the worn weapon to the right hand, the wornLeft entry to the
// left, the worn ammo by equipItem, each only when the hand does not hold it
// already and the item is in the inventory. Nothing is added here; the
// inventory sync brings the items, and one not landed yet is the second
// apply's, 0.3 s later (remoteServer.ts applyPcInv). The delay: a Papyrus
// native called from here runs on the game thread at once, but setInventory
// queues its adds on gameThrQ, drained after the JS tick (skyrim_platform
// main.cpp OnUpdate), so a count read in applyEquipment's own tick sees the
// inventory removeAllItems just emptied; this runs a tenth of a second
// later, as sync/appearance.ts defers its own.
//
// after a relaunch the player's first draw can end in
// attackStop with no arrow (bowAttackStart
// with no rise of bBowDrawn), and the player's own
// unequip and re-equip of the bow (iRightHandType 7, 0, 7) makes
// the next shot launch. A login's wipe leaves both reads this pass trusts
// unreliable: the platform's SetInventory equips every worn entry, the ammo
// too, into the RightHand slot, unforced for the player (InventoryApi.cpp
// SetInventory), where AddItemEx's ammo takes no slot
// (PapyrusTESModPlatform.cpp AddItemEx), so isEquipped can read true for a
// quiver the bow cannot nock from (assumed); and after a relaunch
// the login's first pass
// equipped the ammo alone, the right hand reading the bow, while the apply
// 5 s later re-added the bow 0x3b562 as a plain item (assumed: the hand
// read a bow the inventory no longer held as worn). So a pass after a
// login's wipe (afterLoginWipe) does what the player's re-equip did: the right
// hand's weapon, read as held, is taken off and equipped again a tenth of a
// second later, and the ammo is equipped after it without asking isEquipped
// (equipPlayerHands below); any other pass keeps both checks, so a pass in
// play never takes a held weapon off, and a weapon already drawn stays in
// the hand (the loop's pass comes about 5 s after the login, and taking a
// drawn bow off would end the draw).
// Assumed: a fresh equip of the bow and the
// ammo through the engine's own paths nocks the first draw after a
// relaunch. LATER: SetInventory's ammo through the ammo path with no slot,
// a platform change that every figure's quiver goes through as well
export const applyPlayerHands = (ac: Actor, eq: Equipment, afterLoginWipe = false): void => {
  if (cannotDress(ac)) {
    return;
  }
  const right = playerHandsOf(eq).right;
  if (afterLoginWipe && right !== 0 && !ac.isWeaponDrawn() && (ac.getEquippedObject(1)?.getFormID() ?? 0) === right) {
    const form = Game.getFormEx(right);
    if (form && ac.getItemCount(form) >= 1) {
      // the equip waits for the unequip to land: the two are separate
      // natives (Papyrus UnequipItem, SKSE's EquipItemEx), and their order
      // inside the engine's equip queue is not read
      ac.unequipItem(form, false, true);
      logTrace('Equipment', `player hands: right ${right.toString(16)} taken off after a login's wipe, equipped again in 0.1 s`);
      Utility.wait(0.1).then(() => {
        const again = Game.getPlayer();
        if (again) {
          equipPlayerHands(again, eq, true);
        }
      });
      return;
    }
  }
  equipPlayerHands(ac, eq, afterLoginWipe);
};

// the hands an equipment names for the player: the right hand the worn
// weapon (FormType.Weapon, 41), the left the wornLeft entry, the quiver the
// worn ammo (inventory.ts flags the equipped ammo worn); 0 for none
export const playerHandsOf = (eq: Equipment): { right: number; left: number; ammo: number } => {
  const typeOf = (baseId: number): number => Game.getFormEx(baseId)?.getType() ?? 0;
  return {
    right: eq.inv.entries.find((e) => e.worn && typeOf(e.baseId) === 41)?.baseId ?? 0,
    left: eq.inv.entries.find((e) => e.wornLeft)?.baseId ?? 0,
    ammo: eq.inv.entries.find((e) => e.worn && Ammo.from(Game.getFormEx(e.baseId)))?.baseId ?? 0,
  };
};

// whether an inventory apply that changed these base ids touched a hand the
// equipment names (remoteServer.ts's test before a hands pass)
export const handsTouchedBy = (eq: Equipment, changed: Set<number>): boolean => {
  const hands = playerHandsOf(eq);
  return [hands.right, hands.left, hands.ammo].some((baseId) => baseId !== 0 && changed.has(baseId));
};

// The player's dress after the inventory loop's first apply that follows a
// login's wipe. That apply lays the record's rows plain (worn flags ignored),
// and when it reads the player before a lay's queued re-dress has landed it
// adds a worn row back as a plain stack, held and unworn, which nothing puts
// on again. Each worn row of the login's equipment the player holds but does
// not wear is put on by the engine's own equip (Actor.EquipItemEx, reaching
// ActorEquipManager::EquipObject, Address Library 38894), whatever order the
// lays and the apply took; the hands stay applyPlayerHands'. Returns the base
// ids it put on
export const wearLoginDress = (ac: Actor, eq: Equipment): number[] => {
  if (cannotDress(ac)) {
    return [];
  }
  const hands = playerHandsOf(eq);
  const handBases = [hands.right, hands.left, hands.ammo];
  const rows = toLocalWornInventory(filterWorn(eq.inv)).inventory.entries
    .filter((e) => !handBases.includes(e.baseId));
  const isEquipped = (baseId: number) => {
    const form = Game.getFormEx(baseId);
    return !!form && ac.isEquipped(form);
  };
  const done: number[] = [];
  for (const baseId of toEquipAfterDress(rows, isEquipped)) {
    const form = Game.getFormEx(baseId);
    if (form && ac.getItemCount(form) > 0) {
      ac.equipItemEx(form, 0, false, false);
      done.push(baseId);
    }
  }
  if (done.length > 0) {
    logLab("verb:the-player", `player's login dress worn again after the record's apply: ${done.map((id) => id.toString(16)).join(", ")}`);
  }
  return done;
};

// its read: an arrow count drift from
// shooting re-adds the ammo and un-equips it: the ammo this player's engine
// has equipped among the base ids an inventory apply changed, as an
// equipment applyPlayerHands takes (the quiver alone, its isEquipped check
// kept), or undefined. Read in the apply's own tick: its adds and removes
// queue on gameThrQ and land after the tick (PapyrusTESModPlatform.cpp
// AddItemEx), so isEquipped reads the quiver as it stood before the apply;
// the first apply of a session resets the base at once (inventory.ts
// resetBase), and that apply is a login's, whose pass takes the login's
// equipment instead
export const equippedAmmoAmong = (ac: Actor, changed: Set<number>): Equipment | undefined => {
  const entries: Entry[] = [];
  changed.forEach((baseId) => {
    const form = Game.getFormEx(baseId);
    if (form && Ammo.from(form) && ac.isEquipped(form)) {
      entries.push({ baseId, count: 1, worn: true });
    }
  });
  return entries.length > 0 ? { inv: { entries }, numChanges: 0 } : undefined;
};

// applyPlayerHands' equips: each hand only when it does not hold its item,
// the ammo only when isEquipped reads false, unless the pass follows a
// login's wipe (afterLoginWipe), whose ammo is equipped whatever isEquipped
// reads (see applyPlayerHands)
const equipPlayerHands = (ac: Actor, eq: Equipment, afterLoginWipe: boolean): void => {
  if (cannotDress(ac)) {
    return;
  }
  const { right, left, ammo } = playerHandsOf(eq);
  const done: string[] = [];
  // equipItemEx's slots: 1 the right hand, 2 the left; getEquippedObject's:
  // 1 the right hand, 0 the left (as applyWorn)
  const hands: Array<{ name: string; slot: number; location: number; baseId: number }> = [
    { name: 'right', slot: 1, location: 1, baseId: right },
    { name: 'left', slot: 2, location: 0, baseId: left },
  ];
  for (const hand of hands) {
    if (hand.baseId === 0) {
      continue;
    }
    const current = ac.getEquippedObject(hand.location)?.getFormID() ?? 0;
    if (current === hand.baseId) {
      continue;
    }
    const form = Game.getFormEx(hand.baseId);
    if (form && ac.getItemCount(form) >= 1) {
      ac.equipItemEx(form, hand.slot, false, false);
      done.push(`${hand.name} ${hand.baseId.toString(16)}`);
    }
  }
  if (ammo !== 0) {
    const form = Game.getFormEx(ammo);
    if (form && (afterLoginWipe || !ac.isEquipped(form)) && ac.getItemCount(form) >= 1) {
      ac.equipItem(form, false, true);
      done.push(`ammo ${ammo.toString(16)}`);
    }
  }
  if (done.length > 0) {
    logTrace('Equipment', `player hands re-equipped after ${afterLoginWipe ? "a login's wipe" : 'an inventory apply'}: ${done.join(', ')}`);
  }
};

// a figure's dress waiting on a made form, by the figure's id: since when (applyEquipment)
const figureFormWaitSince = new Map<number, number>();
const figureFormWaitMs = 5000;
// a figure's dress its spawn laid (dressBeforeEnable), by the figure's id: the
// equipment's numChanges, until the figure's first dress (applyEquipment)
const figureSpawnDress = new Map<number, number>();

// A hand's row, as applyWorn reads the hands: the worn weapon (a WEAP record,
// FormType 41) for the right hand, the wornLeft row (a weapon, a shield, a
// torch) for the left, and the worn ammunition (an AMMO record, FormType 42),
// which a bow nocks from. The spawn's dress leaves these to the figure's first
// dress on the enabled copy: an equip onto the disabled copy, which has no
// process (TESObjectREFR::Disable 19801 frees it), leaves a two-handed weapon
// in the right hand alone once the copy enables (assumed from the figure's
// graph reading iLeftHandType 0 where its player's reads the bow's 7), while
// the same equip on the enabled copy holds it in both; and arrows laid before
// their bow go into the right hand's slot (setInventory equips every worn
// entry there, InventoryApi.cpp), which the bow then takes, so the figure's
// first draw had no arrow until a later dress laid both at once
const isHandRow = (e: Entry): boolean => {
  if (e.wornLeft) {
    return true;
  }
  if (!e.worn) {
    return false;
  }
  const type = Game.getFormEx(e.baseId)?.getType() ?? 0;
  return type === 41 || type === 42;
};

// the hands' rows with the ammunition after the weapons, so a bow is held
// before the arrows it nocks are equipped
const ammoLast = (rows: Entry[]): Entry[] => {
  const isAmmo = (e: Entry) => (Game.getFormEx(e.baseId)?.getType() ?? 0) === 42;
  return [...rows.filter((e) => !isAmmo(e)), ...rows.filter(isAmmo)];
};

// A figure's first dress, laid before its spawn enables it (view/spawnProcess.ts), so the figure is never shown
// bare: the plain worn rows through setInventory alone, onto the copy placeAtMe just made disabled, which holds
// nothing (its base is a clone with no container, TESModPlatform::CreateNpc). It never strips: Actor.UnequipAll reads
// the actor's process unchecked (39195 under 38899), and a disabled actor has none (TESObjectREFR::Disable 19801
// frees it), the fault cannotDress keeps every other dress from. setInventory's equip is the immediate one
// (ActorEquipManager::EquipObject 38894 with queueEquip false), whose process reads are all checked, and it writes
// the worn flag into the inventory at once (AddWornItem 38004), which the biped's init reads at the load
// (24725's InitWornVisitor). The rows with lasting extras and the hands' rows (isHandRow) are left to the view's
// first dress of the figure (applyEquipment, which reads figureSpawnDress). False, laying nothing, for a dead copy, which its spawn
// resurrects (Actor::Resurrect 37321's inventory reset would throw the dress away), and when a worn row waits on a
// made form: the first dress lays it all once the form lands. The engine's part is assumed from static reads of
// SkyrimSE 1.6.1170.
export const dressBeforeEnable = (ac: Actor, eq: Equipment): boolean => {
  if (ac.isDead()) {
    return false;
  }
  const worn = toLocalWornInventory(removeUnnecessaryExtra(filterWorn(eq.inv), false));
  if (worn.pending) {
    return false;
  }
  const plain = worn.inventory.entries.filter((e) => !hasLastingExtras(e));
  const body = plain.filter((e) => !isHandRow(e));
  if (body.length > 0) {
    setInventory(ac.getFormID(), { entries: body });
  }
  figureSpawnDress.set(ac.getFormID(), eq.numChanges);
  logLab("verb:appearance", `figure ${ac.getFormID().toString(16)} dressed before its enable: ${body.length} worn row(s), ${plain.length - body.length} hand row(s) and ${worn.inventory.entries.length - plain.length} with extras left to its first dress`);
  return true;
};

export const applyEquipment = (ac: Actor, eq: Equipment, keepAlso: readonly number[] = []): boolean => {
  if (cannotDress(ac)) {
    return false;
  }
  const isPlayer = ac.getFormID() === 0x14;
  // the record's worn rows in this engine's ids, a made enchantment's form
  // made by its own creator (sync/createdForms.ts)
  const worn = toLocalWornInventory(removeUnnecessaryExtra(filterWorn(eq.inv), isPlayer));
  // A made form's creator answers a frame or more after the ask, and no
  // inventory loop lays a figure's made form, so a figure whose worn row waits
  // on its form keeps its dress and the apply answers false: FormView's next
  // pass (formView.ts, lastNumChanges) dresses it with the form; past
  // figureFormWaitMs it is dressed plain. The player's own dress at a login
  // does not wait: its inventory loop lays the form when it lands
  if (!isPlayer && worn.pending) {
    const since = figureFormWaitSince.get(ac.getFormID());
    if (since === undefined) {
      figureFormWaitSince.set(ac.getFormID(), Date.now());
      logLab("verb:craft", `figure ${ac.getFormID().toString(16)}'s dress waits for a made form`);
      return false;
    }
    if (Date.now() - since < figureFormWaitMs) {
      return false;
    }
  }
  figureFormWaitSince.delete(ac.getFormID());
  // the figure's spawn laid the plain worn rows of this same equipment but
  // the hands' (dressBeforeEnable): nothing is stripped, and only the hands'
  // plain rows and the rows with lasting extras are laid, so the figure never
  // loses what it was first shown in
  const laid = figureSpawnDress.get(ac.getFormID()) === eq.numChanges;
  figureSpawnDress.delete(ac.getFormID());
  const newInventory = worn.inventory;

  if (!laid) {
    ac.removeAllItems(null, false, true);

    ac.unequipAll();

    ac.removeAllItems(null, false, true);
  }

  // setInventory lays a base and its worn flag alone (InventoryApi.cpp), so
  // a worn row with lasting extras (a made enchantment, a temper, a poison)
  // is dressed through addItemEx as the record has it. On the player, the
  // inventory loop's next apply then finds the stack it holds, where a plain
  // one would be taken and the record's laid back unworn. A figure is dressed
  // the same way, so another seat's enchanted weapon is worn with its
  // enchantment (its charge full, as removeUnnecessaryExtra sets it) and a
  // tempered one with its health
  const plain = newInventory.entries.filter((e) => !hasLastingExtras(e));
  const extras = newInventory.entries.filter((e) => hasLastingExtras(e));
  const toLay = laid ? ammoLast(plain.filter((e) => isHandRow(e))) : plain;
  if (toLay.length > 0) {
    setInventory(ac.getFormID(), { entries: toLay });
  }
  extras.forEach((e) => {
    const form = Game.getFormEx(e.baseId);
    if (form) {
      addItemExEntry(ac, form, e, e.count);
    }
  });
  if (extras.length > 0) {
    ac.queueNiNodeUpdate();
  }
  if (!isPlayer && extras.length > 0) {
    logLab("verb:craft", `figure ${ac.getFormID().toString(16)} dressed with ${extras.length} worn row(s) carrying extras`);
  }
  // AddItemEx equips a worn row only for a weapon, a shield-like piece or
  // ammunition, so a worn armor row with extras (a tempered helmet) lands
  // unworn: once the adds have landed, the engine's own equip puts on each
  // worn row the actor holds but does not wear (sync/wornDress.ts)
  if (extras.length > 0) {
    const dressedId = ac.getFormID();
    Utility.wait(0.1).then(() => {
      const again = Actor.from(Game.getFormEx(dressedId));
      if (!again) {
        return;
      }
      const isEquipped = (baseId: number) => {
        const f = Game.getFormEx(baseId);
        return !!f && again.isEquipped(f);
      };
      for (const baseId of toEquipAfterDress(extras, isEquipped)) {
        const f = Game.getFormEx(baseId);
        if (f && again.getItemCount(f) > 0) {
          again.equipItemEx(f, 0, false, false);
          logLab("verb:craft", `${dressedId.toString(16)}: worn ${baseId.toString(16)} with extras equipped after its add`);
        }
      }
    });
  }

  // the player's hands, once setInventory's adds have landed,
  // as a pass after a login's wipe (applyPlayerHands above):
  // this apply is the player's only at a login (remoteServer.ts applyPcInv)
  if (ac.getFormID() === 0x14) {
    Utility.wait(0.1).then(() => {
      const player = Game.getPlayer();
      if (player) {
        applyPlayerHands(player, eq, true);
      }
    });
  }

  syncSpellEquipment(ac, eq.leftSpell, SpellType.Left);
  syncSpellEquipment(ac, eq.rightSpell, SpellType.Right);
  syncSpellEquipment(ac, eq.voiceSpell, SpellType.Voice);
  syncSpellEquipment(ac, eq.instantSpell, SpellType.Instant);

  // ADR-046: a figure's spells are the server's alone (its race overlay's
  // among them)
  if (ac.getFormID() !== 0x14 && isFigureBase(ac)) {
    keepOnlyServerSpells(ac, eq, keepAlso);
  }

  return true;
};

export const isBadMenuShown = (): boolean => {
  return (
    Ui.isMenuOpen('InventoryMenu') ||
    Ui.isMenuOpen('FavoritesMenu') ||
    Ui.isMenuOpen('MagicMenu') ||
    Ui.isMenuOpen('ContainerMenu') ||
    Ui.isMenuOpen('Crafting Menu') // Actually I don't think it causes crashes
  );
};
