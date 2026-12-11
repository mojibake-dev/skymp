// A cell's reset pass resets every reference at once (Whiterun's jail: 621 in one 10 ms pass), and each reset goes to
// the server as a record call through the record bucket (32 a second after a burst of 128, the server's own record
// budget), queued in the engine's order. A door's reset late in that order reached the server about 14 s after the
// pass, and until then a guest's game showed the server's stale lock on the door (a re-arrested prisoner's cell door
// stood unlocked that long). A door's reset goes to the head of the queue, after the doors already there, so every
// door rides the first burst and the doors keep the engine's order among themselves (src/sync/resetOrder.ts). Which
// reset is a door's is read at the update: the platform's batch event allows no game call (CallNativeApi.cpp refuses
// "can't be called in this context"), and a throw there loses the whole batch.
import { test } from "node:test";
import * as assert from "node:assert/strict";

const order = ((): { resetGoesFirst?: (family: string, baseType: number | undefined, doorType: number) => boolean; headFirst?: <T extends { first?: boolean }>(queue: T[]) => T[] } => {
  try {
    return require("../src/sync/resetOrder");
  } catch (e) {
    return {};
  }
})();

const DOOR = 29;
const CONTAINER = 28;
const BURST = 128;

const resetGoesFirst = () => {
  assert.equal(typeof order.resetGoesFirst, "function", "sync/resetOrder exports resetGoesFirst");
  return order.resetGoesFirst!;
};
const headFirst = () => {
  assert.equal(typeof order.headFirst, "function", "sync/resetOrder exports headFirst");
  return order.headFirst!;
};

test("only a door's reset goes first", () => {
  const goes = resetGoesFirst();
  assert.equal(goes("reset", DOOR, DOOR), true);
  assert.equal(goes("reset", CONTAINER, DOOR), false);
  assert.equal(goes("reset", undefined, DOOR), false);
  assert.equal(goes("ref", DOOR, DOOR), false);
});

test("the calls that go first are put ahead of every other, each side in its own order", () => {
  type Entry = { id: number; first?: boolean };
  const head = headFirst();
  const ids = (queue: Entry[]) => head<Entry>(queue).map((e) => e.id);
  assert.deepEqual(ids([]), []);
  assert.deepEqual(ids([{ id: 1 }, { id: 2 }, { id: 3 }]), [1, 2, 3]);
  assert.deepEqual(ids([{ id: 1 }, { id: 2, first: true }, { id: 3 }, { id: 4, first: true }]), [2, 4, 1, 3]);
  assert.deepEqual(ids([{ id: 1, first: true }, { id: 2, first: true }, { id: 3 }]), [1, 2, 3]);
});

test("a door reset late in a 621-reference pass rides the first burst", () => {
  const goes = resetGoesFirst();
  const head = headFirst();
  const queue: { id: number; first?: boolean }[] = [];
  for (let i = 0; i < 621; i++) {
    const isDoor = i === 580 || i === 300;
    queue.push({ id: i, first: goes("reset", isDoor ? DOOR : 34, DOOR) });
  }
  const sorted = head(queue);
  assert.deepEqual(sorted.slice(0, 2).map((e) => e.id), [300, 580]);
  assert.ok(sorted.findIndex((e) => e.id === 580) < BURST);
  assert.equal(sorted.length, 621);
});

// the service itself (src/services/services/scriptCallService.ts), driven by its own events: a cell's resets arrive
// in the platform's batch in the engine's order, a door among them late, and the next update sends them. The platform
// module is a stand-in loaded under its name, as in test/containerResetReport.test.ts; its Game.getFormEx refuses
// outside the update, as the platform's batch event does
const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const platform = new Proxy({ storage: {}, printConsole: () => {} }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolveName = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolveName.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;

test("a pass's resets reach the queue from the batch event with no game call, and the update sends the door's first", () => {
  const { ScriptCallService } = require("../src/services/services/scriptCallService");
  const CELL_DOOR = 0xa7618;
  const ref = (id: number) => ({ getFormID: () => id, getBaseObject: () => ({ getType: () => (id === CELL_DOOR ? DOOR : 34) }) });
  let inUpdate = false;
  const sp: any = new Proxy({
    FormType: { Door: DOOR },
    Game: {
      getFormEx: (id: number) => {
        if (!inUpdate) {
          throw new Error("'Game.getFormEx' can't be called in this context");
        }
        return ref(id);
      },
    },
    ObjectReference: { from: (f: unknown) => f ?? null },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const handlers: Record<string, (e?: unknown) => void> = {};
  const sent: any[] = [];
  const host = new Proxy({ epochForActor: () => 7, hostedCells: () => new Map() }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => { handlers[name] = fn; },
    once: () => {},
    emitter: { on: () => {}, emit: (name: string, e: { message: unknown }) => { if (name === "sendMessage") { sent.push(e.message); } } },
    lookupListener: () => host,
  };
  new ScriptCallService(sp, controller);
  const reset = (self: number) => ({ cls: "ObjectReference", fn: "Reset", kind: "state", self, args: [null], caller: "ResetPass", handler: "Reset", latent: false, stackId: 0 });
  const calls: ReturnType<typeof reset>[] = [];
  for (let i = 0; i < 300; i++) {
    calls.push(reset(0xe2000 + i));
  }
  calls.push(reset(CELL_DOOR));
  assert.doesNotThrow(() => handlers.scriptCalls({ calls }), "the batch event makes no game call");
  assert.equal(sent.length, 0, "nothing is sent from the batch event");
  inUpdate = true;
  handlers.update();
  inUpdate = false;
  const resets = sent.filter((m) => m.fn === "Reset");
  assert.equal(resets.length, BURST, "the update sends the record bucket's first burst");
  assert.equal(resets[0].selfId, CELL_DOOR, "the door's reset goes first");
});

test("a script's other call queued with a pass keeps its place among the others, behind the doors", () => {
  const { ScriptCallService } = require("../src/services/services/scriptCallService");
  const CELL_DOOR = 0xa7618;
  const CHAIR = 0xe3000;
  const ref = (id: number) => ({ getFormID: () => id, getBaseObject: () => ({ getType: () => (id === CELL_DOOR ? DOOR : 34) }) });
  let inUpdate = false;
  const sp: any = new Proxy({
    FormType: { Door: DOOR },
    Game: {
      getFormEx: (id: number) => {
        if (!inUpdate) {
          throw new Error("'Game.getFormEx' can't be called in this context");
        }
        return ref(id);
      },
    },
    ObjectReference: { from: (f: unknown) => f ?? null },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const handlers: Record<string, (e?: unknown) => void> = {};
  const sent: any[] = [];
  const host = new Proxy({ epochForActor: () => 7, hostedCells: () => new Map() }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => { handlers[name] = fn; },
    once: () => {},
    emitter: { on: () => {}, emit: (name: string, e: { message: unknown }) => { if (name === "sendMessage") { sent.push(e.message); } } },
    lookupListener: () => host,
  };
  new ScriptCallService(sp, controller);
  const call = (fn: string, self: number) => ({ cls: "ObjectReference", fn, kind: "state", self, args: fn === "Reset" ? [null] : [false], caller: "ResetPass", handler: fn, latent: false, stackId: 0 });
  const calls = [call("Disable", CHAIR), call("Reset", 0xe2000), call("Reset", 0xe2001), call("Reset", CELL_DOOR)];
  assert.doesNotThrow(() => handlers.scriptCalls({ calls }), "the batch event makes no game call");
  inUpdate = true;
  handlers.update();
  inUpdate = false;
  assert.deepEqual(sent.map((m) => [m.fn, m.selfId]), [["Reset", CELL_DOOR], ["Disable", CHAIR], ["Reset", 0xe2000], ["Reset", 0xe2001]]);
});
