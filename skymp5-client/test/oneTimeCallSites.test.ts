// ADR-097 decision 2's call sites: ScriptCallService hands a teaching call of the seam's batch to ScriptStateService
// (noteTeach) with this game's own server id, and RelayedActivationService holds a relayed press until its apply,
// then plays it. The platform module is a stand-in loaded under its name. Bleak Falls Sanctum's word wall trigger
// 0x709d2, and a pressed reference 0x371e5.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { ScriptCallService as ScriptCallServiceClass } from "../src/services/services/scriptCallService";
import type { RelayedActivationService as RelayedActivationServiceClass } from "../src/services/services/relayedActivationService";

const TRIGGER = 0x709d2;
const DOOR = 0x371e5;
const OWN = 0xff000f7a;
const GUEST = 0xff000f7b;
const GUEST_FIGURE = 0xff000801;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

const activated: string[] = [];
const door = { getFormID: () => DOOR, activate: (by: { getFormID: () => number }) => activated.push(`${DOOR.toString(16)} by ${by.getFormID().toString(16)}`) };
const figure = { getFormID: () => GUEST_FIGURE };
class ObjectReference {
  static from(f: unknown) {
    return f === door || f === figure ? f : null;
  }
}
const platform = new Proxy({
  storage: { view: { getLocalRefrId: (id: number) => (id === GUEST ? GUEST_FIGURE : 0) } },
  ObjectReference,
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return ["skyrimPlatform", "@skyrim-platform/skyrim-platform"].includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { ScriptCallService } = require("../src/services/services/scriptCallService") as { ScriptCallService: typeof ScriptCallServiceClass };
const { RelayedActivationService } = require("../src/services/services/relayedActivationService") as { RelayedActivationService: typeof RelayedActivationServiceClass };

const controllerWith = (listeners: Record<string, unknown>) => {
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  let onces: Array<() => void> = [];
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => {
      (handlers[name] ??= []).push(fn);
    },
    once: (name: string, fn: () => void) => {
      if (name === "update") {
        onces.push(fn);
      }
    },
    emitter: { on: (name: string, fn: (e?: unknown) => void) => { (handlers[name] ??= []).push(fn); }, emit: () => {} },
    lookupListener: (cls: { name: string }) => listeners[cls.name],
  };
  const raise = (name: string, e?: unknown) => (handlers[name] ?? []).forEach((fn) => fn(e));
  const tick = () => {
    const now = onces;
    onces = [];
    now.forEach((fn) => fn());
  };
  return { controller, raise, tick };
};

const batchCall = (over: Record<string, unknown>) => ({ args: [], caller: "WordWallTriggerScript", handler: "StartFX", latent: false, stackId: 7, callerSelf: TRIGGER, ...over });

test("A teaching call in the seam's batch reaches the script record's book with its object and player, this game's own by its server id; any other call does not", () => {
  const taught: Array<[number, number]> = [];
  const scripts = { noteCall: () => {}, viewOf: () => undefined, afterHosting: () => {}, noteTeach: (o: number, p: number) => taught.push([o, p]) };
  const { controller, raise } = controllerWith({ ScriptStateService: scripts, RemoteServer: { getMyRemoteRefrId: () => OWN } });
  new ScriptCallService(anything, controller);
  raise("scriptCalls", {
    calls: [
      batchCall({ cls: "Game", fn: "TeachWord", kind: "forward", self: 0x14, acting: GUEST, cause: { kind: 6, form: TRIGGER, n: 1 } }),
      batchCall({ cls: "Game", fn: "TeachWord", kind: "state", self: 0x14 }),
      batchCall({ cls: "ObjectReference", fn: "PlayAnimation", kind: "action", self: 0x709d1 }),
    ],
  });
  assert.deepEqual(taught, [[TRIGGER, GUEST], [TRIGGER, OWN]]);
  // with no server connection read there is no own server id: this game's own call marks nothing
  const none: Array<[number, number]> = [];
  const lone = controllerWith({ ScriptStateService: { ...scripts, noteTeach: (o: number, p: number) => none.push([o, p]) } });
  new ScriptCallService(anything, lone.controller);
  lone.raise("scriptCalls", { calls: [batchCall({ cls: "Game", fn: "TeachWord", kind: "state", self: 0x14 })] });
  assert.equal(none.length, 0);
});

test("A relayed press waits for its apply before the pressed reference is activated for the presser", () => {
  const held: Array<{ id: number; player: number; start: string; release: () => void }> = [];
  const scripts = {
    beforeStack: (id: number, player: number, start: string, release: () => void) => held.push({ id, player, start, release }),
    afterHosting: (_cell: number, fn: () => void) => fn(),
  };
  const sp: any = new Proxy({ ObjectReference, Game: { getFormEx: (id: number) => (id === DOOR ? door : id === GUEST_FIGURE ? figure : null) }, storage: {} }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const { controller, raise, tick } = controllerWith({ ScriptStateService: scripts, RemoteServer: { getMyRemoteRefrId: () => OWN } });
  const relayed: any = new RelayedActivationService(sp, controller);
  relayed.armPressActing = () => {};
  raise("relayedActivationMessage", { message: { t: 33, target: DOOR, caster: GUEST } });
  tick();
  assert.deepEqual(held.map((h) => [h.id, h.player, h.start]), [[DOOR, GUEST, "press"]]);
  assert.equal(activated.length, 0);
  held[0].release();
  assert.deepEqual(activated, [`${DOOR.toString(16)} by ${GUEST_FIGURE.toString(16)}`]);
});
