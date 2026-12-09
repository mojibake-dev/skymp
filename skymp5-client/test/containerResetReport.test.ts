// A reset of a container, as the owner's game reports it (ADR-063: the server never rolls a container's contents, it
// records what the owner's engine left): ScriptCallService's own send (src/services/services/scriptCallService.ts)
// holds an ObjectReference.Reset row on a container a tick and sends it with the container's contents then, each base
// once (sync/barter.ts foldContents); a Reset on anything else goes at once, as before, and a container gone by the
// tick goes with no contents. The bandit chest 0x371e9 (a CONT reference) and a draugr 0x380b3 (an actor). The
// platform module is a stand-in loaded under its name, as in test/destructionRow.test.ts; the game is this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { ScriptCallService as ScriptCallServiceClass } from "../src/services/services/scriptCallService";
import type * as BarterModule from "../src/sync/barter";

const CHEST = 0x371e9;
const DRAUGR = 0x380b3;
const ARROWS = 0x1397d;
const GOLD = 0xf;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const platform = new Proxy({ storage: {}, printConsole: () => {} }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
// the chest as the engine's reset left it: two stacks of arrows and the gold
require("../src/sync/inventory").getInventory = () => ({ entries: [{ baseId: ARROWS, count: 12 }, { baseId: GOLD, count: 40 }, { baseId: ARROWS, count: 8 }] });
const { ScriptCallService } = require("../src/services/services/scriptCallService") as { ScriptCallService: typeof ScriptCallServiceClass };
const { isContainerReset, foldContents, CONTAINER_FORM_TYPE } = require("../src/sync/barter") as typeof BarterModule;

const seat = (present: Set<number>) => {
  const sent: any[] = [];
  const updates: Array<() => void> = [];
  const refs: Record<number, unknown> = {
    [CHEST]: { getFormID: () => CHEST, getBaseObject: () => ({ getType: () => CONTAINER_FORM_TYPE }) },
    [DRAUGR]: { getFormID: () => DRAUGR, getBaseObject: () => ({ getType: () => 43 }) },
  };
  const sp: any = new Proxy({
    Game: { getFormEx: (id: number) => (present.has(id) ? refs[id] ?? null : null) },
    ObjectReference: { from: (f: unknown) => f ?? null },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const controller: any = {
    on: () => {},
    once: (name: string, fn: () => void) => { if (name === "update") { updates.push(fn); } },
    emitter: { on: () => {}, emit: (name: string, e: { message: unknown }) => { if (name === "sendMessage") { sent.push(e.message); } } },
    lookupListener: () => anything,
  };
  const service: any = new ScriptCallService(sp, controller);
  const host: any = { epochForActor: () => 7 };
  const reset = (self: number) => service.send({ cls: "ObjectReference", fn: "Reset", kind: "state", self, args: [null], caller: "ResetPass", handler: "Reset", latent: false, stackId: 0 }, host);
  const tick = () => updates.splice(0).forEach((fn) => fn());
  return { sent, reset, tick, present };
};

test("a container's reset goes a tick later with what the engine's reset left in it, each base once", () => {
  const s = seat(new Set([CHEST]));
  assert.equal(s.reset(CHEST), true);
  assert.equal(s.sent.length, 0, "nothing goes before the tick");
  s.tick();
  assert.equal(s.sent.length, 1);
  assert.deepEqual([s.sent[0].fn, s.sent[0].selfId, s.sent[0].epoch], ["Reset", CHEST, 7]);
  assert.deepEqual(s.sent[0].landed, [{ item: ARROWS, count: 20 }, { item: GOLD, count: 40 }]);
});

test("a reset of anything but a container goes at once, with no contents", () => {
  const s = seat(new Set([DRAUGR]));
  assert.equal(s.reset(DRAUGR), true);
  assert.equal(s.sent.length, 1);
  assert.equal(s.sent[0].landed, undefined);
});

test("a container gone by the tick is reported with no contents, which records nothing", () => {
  const s = seat(new Set([CHEST]));
  s.reset(CHEST);
  s.present.delete(CHEST);
  s.tick();
  assert.equal(s.sent.length, 1);
  assert.equal(s.sent[0].landed, undefined);
});

test("only an ObjectReference.Reset on a container base is a container's reset, and the fold drops empty stacks", () => {
  assert.equal(isContainerReset({ cls: "objectreference", fn: "RESET" }, CONTAINER_FORM_TYPE), true);
  assert.equal(isContainerReset({ cls: "ObjectReference", fn: "Reset" }, 43), false);
  assert.equal(isContainerReset({ cls: "ObjectReference", fn: "Disable" }, CONTAINER_FORM_TYPE), false);
  assert.equal(isContainerReset({ cls: "ObjectReference", fn: "Reset" }, undefined), false);
  assert.deepEqual(foldContents([{ baseId: GOLD, count: 0 }, { baseId: ARROWS, count: 3 }]), [{ item: ARROWS, count: 3 }]);
});
