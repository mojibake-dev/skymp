// A door its record lets only its activation parents activate (src/sync/parentOnly.ts): the engine's
// TESObjectREFR::ActivateRef admits only a parent's activation of it, so SetOpen, which activates with none, never
// moves it. The rule, then its two call sites: ModelApplyUtils.applyModelIsOpen (the server's isOpen applied with one
// of the door's own parents, default processing only) and ObjectReferenceEx.dealWithRef (no activation block on it).
// The doors are the load order's own, as Skyrim.esm's records hold them (XAPD, XAPR): Bleak Falls Sanctum's secret
// wall 0x45f3c, parent-only, its parent the pull bar 0x460ca; Broken Helm Hollow's 0xc27fe, parent-only, its parents
// 0xc2816 and 0xc2811; Geirmund's Hall's 0xa5ada, of the same base, its parent the lever 0xa5df2 but no parent-only
// flag, so SetOpen moves it. The platform module is a stand-in loaded under its name, as in test/doorSwing.test.ts.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { ActivateParents } from "../src/sync/parentOnly";
import type { ModelApplyUtils as ModelApplyUtilsClass } from "../src/view/modelApplyUtils";
import type { ObjectReferenceEx as ObjectReferenceExClass } from "../src/extensions/objectReferenceEx";

const SANCTUM_WALL = 0x45f3c;
const SANCTUM_PULL_BAR = 0x460ca;
const BROKEN_HELM_WALL = 0xc27fe;
const BROKEN_HELM_PARENTS = [0xc2816, 0xc2811];
const GEIRMUND_WALL = 0xa5ada;
const GEIRMUND_LEVER = 0xa5df2;
const DOOR_TYPE = 29;
const ACTIVATOR_TYPE = 24;
// Skyrim Platform's open states: 0 none, 1 open, 2 opening, 3 closed, 4 closing
const OPEN = 1;
const OPENING = 2;
const CLOSED = 3;
const CLOSING = 4;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

// the engine's parents, by reference, as getActivateParents answers them
const records: Record<number, ActivateParents | null> = {
  [SANCTUM_WALL]: { parentOnly: true, parents: [SANCTUM_PULL_BAR] },
  [BROKEN_HELM_WALL]: { parentOnly: true, parents: BROKEN_HELM_PARENTS },
  [GEIRMUND_WALL]: { parentOnly: false, parents: [GEIRMUND_LEVER] },
};
const parentRef = (id: number) => ({ getFormID: () => id, isParentStandIn: true });
const stand: Record<string, unknown> = {
  storage: {},
  settings: { "skymp5-client": {} },
  FormType: { Door: DOOR_TYPE },
  getActivateParents: (id: number) => (id in records ? records[id] : null),
  getTrapRole: () => null,
  Game: { getFormEx: (id: number) => parentRef(id), getPlayer: () => anything },
  ObjectReference: { from: (f: unknown) => f },
};
const platform = new Proxy(stand, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { parentToOpenWith, isParentOnly, activateParentsOf, firstForState } = require("../src/sync/parentOnly") as typeof import("../src/sync/parentOnly");
const { ModelApplyUtils } = require("../src/view/modelApplyUtils") as { ModelApplyUtils: typeof ModelApplyUtilsClass };
const { ObjectReferenceEx } = require("../src/extensions/objectReferenceEx") as { ObjectReferenceEx: typeof ObjectReferenceExClass };

// a door reference as the engine shows it: its open state, and the calls made on it
const door = (id: number, openState: number) => {
  const calls: Array<[string, ...unknown[]]> = [];
  const refr = new Proxy({
    getFormID: () => id,
    getOpenState: () => openState,
    getBaseObject: () => ({ getType: () => DOOR_TYPE, getFormID: () => 0x6f703 }),
    setOpen: (open: boolean) => { calls.push(["setOpen", open]); },
    activate: (by: { getFormID: () => number }, defaultOnly: boolean) => { calls.push(["activate", by.getFormID(), defaultOnly]); },
    blockActivation: (block: boolean) => { calls.push(["blockActivation", block]); },
    isLocked: () => false,
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  return { refr: refr as any, calls };
};
const activations = (calls: Array<[string, ...unknown[]]>) => calls.filter((c) => c[0] === "activate");

test("a door the engine lets only its parents activate needs one of them when its state is not the server's", () => {
  const sanctum = records[SANCTUM_WALL];
  assert.equal(parentToOpenWith(sanctum, CLOSED, true), SANCTUM_PULL_BAR);
  assert.equal(parentToOpenWith(sanctum, CLOSING, true), SANCTUM_PULL_BAR);
  assert.equal(parentToOpenWith(sanctum, OPEN, false), SANCTUM_PULL_BAR);
  assert.equal(parentToOpenWith(sanctum, OPENING, false), SANCTUM_PULL_BAR);
  assert.equal(parentToOpenWith(records[BROKEN_HELM_WALL], CLOSED, true), BROKEN_HELM_PARENTS[0]);
});

test("a parent-only door already where the server has it needs nothing, nor one whose parents do not resolve", () => {
  const sanctum = records[SANCTUM_WALL];
  assert.equal(parentToOpenWith(sanctum, OPEN, true), null);
  assert.equal(parentToOpenWith(sanctum, OPENING, true), null);
  assert.equal(parentToOpenWith(sanctum, CLOSED, false), null);
  assert.equal(parentToOpenWith(sanctum, CLOSING, false), null);
  assert.equal(parentToOpenWith({ parentOnly: true, parents: [] }, CLOSED, true), null);
});

test("a door with no parent-only flag, or no parent at all, is SetOpen's: no parent is asked", () => {
  assert.equal(parentToOpenWith(records[GEIRMUND_WALL], CLOSED, true), null);
  assert.equal(parentToOpenWith(null, CLOSED, true), null);
  assert.equal(isParentOnly(records[GEIRMUND_WALL]), false);
  assert.equal(isParentOnly(null), false);
  assert.equal(isParentOnly(records[BROKEN_HELM_WALL]), true);
});

test("a platform without getActivateParents answers no parents, said once", () => {
  const said: string[] = [];
  const missing = () => { throw new Error("getActivateParents is not a function"); };
  assert.equal(activateParentsOf(SANCTUM_WALL, missing, (l) => said.push(l)), null);
  assert.equal(activateParentsOf(BROKEN_HELM_WALL, missing, (l) => said.push(l)), null);
  assert.equal(said.length, 1);
  assert.deepEqual(activateParentsOf(SANCTUM_WALL, (id) => records[id], (l) => said.push(l)), records[SANCTUM_WALL]);
});

test("the server opens Broken Helm Hollow's wall: this game activates it with its own first parent, default processing only", () => {
  const { refr, calls } = door(BROKEN_HELM_WALL, CLOSED);
  ModelApplyUtils.applyModelIsOpen(refr, true);
  assert.deepEqual(calls[0], ["setOpen", true]);
  assert.deepEqual(activations(calls), [["activate", BROKEN_HELM_PARENTS[0], true]]);
});

test("the server shuts Bleak Falls Sanctum's open wall: activated with its pull bar; an opening one is left to swing", () => {
  const open = door(SANCTUM_WALL, OPEN);
  ModelApplyUtils.applyModelIsOpen(open.refr, false);
  assert.deepEqual(activations(open.calls), [["activate", SANCTUM_PULL_BAR, true]]);
  const opening = door(SANCTUM_WALL, OPENING);
  ModelApplyUtils.applyModelIsOpen(opening.refr, true);
  assert.deepEqual(activations(opening.calls), []);
});

test("a parent-only activator the server's isOpen reaches is never activated through its parent", () => {
  const { refr, calls } = door(SANCTUM_WALL, 0);
  refr.getBaseObject = () => ({ getType: () => ACTIVATOR_TYPE, getFormID: () => 0x23a32 });
  ModelApplyUtils.applyModelIsOpen(refr, true);
  assert.deepEqual(activations(calls), []);
});

test("Geirmund's Hall's wall has no parent-only flag: SetOpen alone applies the server's isOpen", () => {
  const { refr, calls } = door(GEIRMUND_WALL, CLOSED);
  ModelApplyUtils.applyModelIsOpen(refr, true);
  assert.deepEqual(calls, [["setOpen", true]]);
});

test("a parent-only door keeps the engine's own activation at its creation; a door SetOpen moves is blocked", () => {
  const helm = door(BROKEN_HELM_WALL, CLOSED);
  ObjectReferenceEx.dealWithRef(helm.refr, { getType: () => DOOR_TYPE } as any);
  assert.deepEqual(helm.calls.filter((c) => c[0] === "blockActivation"), [["blockActivation", false]]);
  const geirmund = door(GEIRMUND_WALL, CLOSED);
  ObjectReferenceEx.dealWithRef(geirmund.refr, { getType: () => DOOR_TYPE } as any);
  assert.deepEqual(geirmund.calls.filter((c) => c[0] === "blockActivation"), [["blockActivation", true]]);
});

test("each state the server sets for a door is said once; the map clears whole at its bound", () => {
  const said = new Map<number, boolean>();
  assert.equal(firstForState(said, SANCTUM_WALL, true, 2), true);
  assert.equal(firstForState(said, SANCTUM_WALL, true, 2), false);
  assert.equal(firstForState(said, SANCTUM_WALL, false, 2), true);
  assert.equal(firstForState(said, BROKEN_HELM_WALL, true, 2), true);
  assert.equal(said.size, 2);
  assert.equal(firstForState(said, GEIRMUND_WALL, true, 2), true);
  assert.deepEqual([...said.entries()], [[GEIRMUND_WALL, true]]);
});
