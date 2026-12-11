// A stack's owner mark laid on a game through applyInventory itself (src/sync/inventory.ts, the player's apply
// loop's call and a container's): the record's word on the mark against the game's. A prisoner's own stack taken
// back from its hold's belongings chest comes into its pack with the mark its engine's take gave it (the chest's
// owner, the hold's crime faction, or the player's own base the chest's view named it by), and the server records it
// with none (PartOne::OnJailChestTake). A container's view names each game's own stacks by the player's base
// (PartOne::BelongingsChestView), and a stack that stops being that game's own loses the name. The game's mark stays
// while a move of its base is held (its report on the way); after, the record's unmarked stack replaces it, the
// marked one removed and the clean one added in the same apply. The platform module is a stand-in loaded under its
// name, as in test/ammoApply.test.ts; the engine's container is this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type * as InventoryModule from "../src/sync/inventory";

const PLAYER = 0x14;
const CHEST = 0xef437;
const OWN_PLAYER = 0x7;
const FALKREATH = 0x28170;
const IRON_DAGGER = 0x1397e;
const WEAPON_TYPE = 41;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
// the engine's container of the reference an apply lays: each stack beyond the base container (none), one extra
// list each, its owner mark when it has one
let held: Array<{ baseId: number; owner?: number }> = [];
// each addItemEx the apply makes: the base, the count and the owner PushOwner gave it
const calls: Array<[number, number, number]> = [];
let pushedOwner = 0;
const forms = new Map<number, unknown>([
  [IRON_DAGGER, { getFormID: () => IRON_DAGGER, getType: () => WEAPON_TYPE, getName: () => "Iron Dagger" }],
  [FALKREATH, { getFormID: () => FALKREATH, getType: () => 11, getName: () => "" }],
  [OWN_PLAYER, { getFormID: () => OWN_PLAYER, getType: () => 43, getName: () => "Prisoner" }],
]);
const platform = new Proxy({
  storage: {},
  printConsole: () => {},
  ObjectReference: class {},
  Form: class {},
  FormType: { Misc: 32, Potion: 46, Ingredient: 30, Ammo: 42, Weapon: WEAPON_TYPE },
  Ammo: { from: () => null },
  Game: { getFormEx: (id: number) => forms.get(id) ?? null },
  getContainer: () => [],
  getExtraContainerChanges: () =>
    held.map(({ baseId, owner }) => ({
      baseId,
      countDelta: 1,
      extendDataList: [owner ? [{ type: "Ownership", owner }] : []],
    })),
  callNative: (cls: string, fn: string, _self: unknown, owner: { getFormID: () => number }) => {
    if (cls === "TESModPlatform" && fn === "PushOwner") {
      pushedOwner = owner.getFormID();
    }
  },
  TESModPlatform: {
    addItemEx: (_refr: unknown, form: { getFormID: () => number }, count: number) => {
      calls.push([form.getFormID(), count, pushedOwner]);
      pushedOwner = 0;
    },
    pushWornState: () => {},
    resetContainer: () => {},
  },
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { applyInventory, keepSurplus } = require("../src/sync/inventory") as typeof InventoryModule;

const ref = (id: number) =>
  new Proxy({ getFormID: () => id, getBaseObject: () => ({ getFormID: () => id }) }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

// one apply of `record` on a reference whose engine holds `game`, as the player's loop (no crash protection, worn
// ignored, the base reset once) or a container's view (ModelApplyUtils: the base left) calls it, with the bases
// `keep` holds
const apply = (
  refrId: number,
  game: Array<{ baseId: number; owner?: number }>,
  record: InventoryModule.Inventory,
  keep?: Map<number, number>
) => {
  held = game;
  calls.length = 0;
  pushedOwner = 0;
  applyInventory(ref(refrId) as any, record, false, true, refrId === PLAYER, undefined, keep);
  return calls.slice();
};

test("a prisoner's own dagger taken back with the hold's mark keeps it while its take is held, then lands as the record's unmarked one", () => {
  const game = [{ baseId: IRON_DAGGER, owner: FALKREATH }];
  const record = { entries: [{ baseId: IRON_DAGGER, count: 1 }] };
  // the take's report is on its way: no swap, so the hold's kept side is never doubled by a clean copy
  assert.deepEqual(apply(PLAYER, game, record, new Map([[IRON_DAGGER, keepSurplus]])), []);
  // the hold lapsed: the marked dagger leaves and the record's clean one comes, in one apply
  assert.deepEqual(apply(PLAYER, game, record), [
    [IRON_DAGGER, -1, FALKREATH],
    [IRON_DAGGER, 1, 0],
  ]);
  // taken back under the name the chest's view gave it, the same
  assert.deepEqual(apply(PLAYER, [{ baseId: IRON_DAGGER, owner: OWN_PLAYER }], record), [
    [IRON_DAGGER, -1, OWN_PLAYER],
    [IRON_DAGGER, 1, 0],
  ]);
});

test("a belongings chest's copy names a stack its own player's as the view does, and drops the name when the view does", () => {
  // the view names the viewer's dagger its own player's and the other prisoner's plain
  const view = { entries: [{ baseId: IRON_DAGGER, count: 1, ownerId: OWN_PLAYER }, { baseId: IRON_DAGGER, count: 1 }] };
  assert.deepEqual(apply(CHEST, [{ baseId: IRON_DAGGER }, { baseId: IRON_DAGGER }], view), [
    [IRON_DAGGER, -1, 0],
    [IRON_DAGGER, 1, OWN_PLAYER],
  ]);
  // a later view names neither: the copy's named dagger goes plain
  const plain = { entries: [{ baseId: IRON_DAGGER, count: 2 }] };
  assert.deepEqual(apply(CHEST, [{ baseId: IRON_DAGGER, owner: OWN_PLAYER }, { baseId: IRON_DAGGER }], plain), [
    [IRON_DAGGER, -1, OWN_PLAYER],
    [IRON_DAGGER, 1, 0],
  ]);
});
