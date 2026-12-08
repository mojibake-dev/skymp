// A copy's hands dressed through applyWorn (src/sync/equipment.ts), the weapon's slot judged against the engine's
// default hand slots read through DefaultObjectManager (src/sync/handSlots.ts). The platform module is a stand-in
// loaded under its name, as in test/ammoApply.test.ts; the default objects, the slots and the copy are this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type * as EquipmentModule from "../src/sync/equipment";

const WEAPON = 41;
const DEFAULT_OBJECTS = 0x31;
// a plugin's weapons on a plugin's own slots, so the rule is judged, not an id
const GREATSWORD = 0x5000d62;
const DAGGER = 0x5000d63;
const TORCH_STAFF = 0x5000d64;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

type Slot = { getFormID: () => number; getNumParents: () => number; getNthParent: (n: number) => Slot | null };
const slot = (id: number, parents: Slot[]): Slot =>
  ({ getFormID: () => id, getNumParents: () => parents.length, getNthParent: (n) => parents[n] ?? null });
const right = slot(0x13f42, []);
const left = slot(0x13f43, []);
const either = slot(0x5000801, [left, right]);
const both = slot(0x5000802, [left, right]);
const defaults = new Map<string, Slot>([["RHEQ", right], ["LHEQ", left], ["EHEQ", either]]);
const dobj = { getForm: (key: string) => defaults.get(key) ?? null };
const weapon = (id: number, s: Slot) => ({ getFormID: () => id, getType: () => WEAPON, getEquipType: () => s });
// a weapon whose record names no equip slot
const unslotted = { getFormID: () => TORCH_STAFF, getType: () => WEAPON, getEquipType: () => null };
const forms = new Map<number, unknown>([
  [GREATSWORD, weapon(GREATSWORD, both)], [DAGGER, weapon(DAGGER, either)], [TORCH_STAFF, unslotted],
]);

const platform = new Proxy({
  storage: {},
  printConsole: () => {},
  Game: { getFormEx: (id: number) => forms.get(id) ?? null },
  DefaultObjectManager: { from: (f: { getForm?: unknown } | null) => (f && f.getForm ? f : null) },
  Weapon: { from: (f: { getEquipType?: unknown } | null) => (f && f.getEquipType ? f : null) },
  getExtraContainerChanges: () => [],
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { applyWorn } = require("../src/sync/equipment") as typeof EquipmentModule;

// a copy holding nothing: each equip in its hand slot (equipItemEx's 1 the right hand, 2 the left)
const dress = (entries: Array<{ baseId: number; worn?: boolean; wornLeft?: boolean }>) => {
  const equips: Array<[number, number]> = [];
  const copy = new Proxy({
    getFormID: () => 0xff000801,
    isDeleted: () => false,
    isDisabled: () => false,
    getEquippedObject: () => null,
    getItemCount: () => 1,
    equipItemEx: (f: { getFormID: () => number }, hand: number) => { equips.push([f.getFormID(), hand]); },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  applyWorn(copy as any, { inv: { entries: entries.map((e) => ({ count: 1, ...e })) }, numChanges: 0 } as any);
  return equips;
};

// first in the file: the hands are read once, when the default object record answers
test("with no default object record read, no slot is both hands: a two-hander the record names in the left hand stays there", () => {
  assert.deepEqual(dress([{ baseId: GREATSWORD, wornLeft: true }]), [[GREATSWORD, 2]]);
  forms.set(DEFAULT_OBJECTS, dobj);
});

test("a weapon whose record names no equip slot is not both hands", () => {
  assert.deepEqual(dress([{ baseId: TORCH_STAFF, wornLeft: true }]), [[TORCH_STAFF, 2]]);
});

test("a two-hander the record names in the left hand alone goes in the right hand, once, by its slot's parents", () => {
  assert.deepEqual(dress([{ baseId: GREATSWORD, wornLeft: true }]), [[GREATSWORD, 1]]);
});

test("a one-hander on the either-hand slot, which has the same parents, stays in the left hand", () => {
  assert.deepEqual(dress([{ baseId: DAGGER, wornLeft: true }]), [[DAGGER, 2]]);
});
