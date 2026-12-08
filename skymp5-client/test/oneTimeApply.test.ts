// ADR-097 decision 2 through the owner's own paths (scriptStateService.ts: the apply of a player's image on the
// update, over its own read; relayedActivationService.ts: the guest's relayed walk-up held until it lands, its own
// walk-out raised first). The platform module is a stand-in loaded under its name; the natives' answers and the order
// they are called in are this file's. Bleak Falls Sanctum 0x371dd, its trigger 0x709d2; another player learned there first.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { ScriptStateService as ScriptStateServiceClass } from "../src/services/services/scriptStateService";
import type { RelayedActivationService as RelayedActivationServiceClass } from "../src/services/services/relayedActivationService";

const TRIGGER = 0x709d2;
const SANCTUM = 0x371dd;
const GUEST = 0xff000f7b;
const GUEST_FIGURE = 0xff000801;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

const trigger = {
  getFormID: () => TRIGGER,
  getParentCell: () => ({ getFormID: () => SANCTUM }),
  isDisabled: () => false,
};
const figure = { getFormID: () => GUEST_FIGURE };

class ObjectReference {
  static from(f: unknown) {
    return f === trigger || f === figure ? f : null;
  }
}
// the world view the guest's server id maps through to its figure here
const platform = new Proxy({
  storage: { view: { getLocalRefrId: (id: number) => (id === GUEST ? GUEST_FIGURE : 0) } },
  ObjectReference,
  FormType: { Furniture: -1 },
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { ScriptStateService } = require("../src/services/services/scriptStateService") as { ScriptStateService: typeof ScriptStateServiceClass };
const { RelayedActivationService } = require("../src/services/services/relayedActivationService") as { RelayedActivationService: typeof RelayedActivationServiceClass };

// the owner's read of the trigger: the first learner's visit done, the word script and the listener in "done", the
// count of players inside at one
const READ = JSON.stringify({
  formId: TRIGGER,
  quiescent: true,
  fnv1a: 1,
  seatLocal: 0,
  scripts: [
    { type: "WordWallTriggerScript", state: "done", flags: 11, vars: [{ k: 5, b: true }, { k: 3, i: 1 }], names: ["::wordLearned_var", "iInTrigger"] },
    { type: "WordWallTriggerBleakFallsScript", state: "done", flags: 11, vars: [], names: [] },
  ],
});

const seat = (busyReads: number) => {
  // the natives in the order called, each with what it was given
  const calls: string[] = [];
  let busy = busyReads;
  const sp: any = new Proxy({
    settings: { "skymp5-client": {} },
    storage: {},
    Actor: { from: () => null },
    // the services read references through sp as well as through the module
    ObjectReference,
    Game: { getFormEx: (id: number) => (id === TRIGGER ? trigger : id === GUEST_FIGURE ? figure : null), getPlayer: () => null },
    callNative: (cls: string, fn: string, _self: unknown, ...args: unknown[]) => {
      if (cls !== "TESModPlatform") {
        return anything;
      }
      if (fn === "SerializeScriptState" && args[0] === trigger) {
        calls.push("read");
        if (busy > 0) {
          busy--;
          return JSON.stringify({ formId: TRIGGER, quiescent: false, busy: "a stack on WordWallTriggerScript" });
        }
        return READ;
      }
      if (fn === "ApplyScriptState" && args[0] === trigger) {
        calls.push(`apply ${String(args[1])}`);
        return JSON.stringify({ applied: true, scripts: [], blanked: [] });
      }
      if (fn === "SendTriggerEvent") {
        calls.push(`${String(args[1])} by ${(args[2] as { getFormID: () => number }).getFormID().toString(16)}`);
        return JSON.stringify({ sent: true, scripts: 2 });
      }
      return anything;
    },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

  const updates: Array<() => void> = [];
  let onces: Array<() => void> = [];
  const handlers: Record<string, (e: unknown) => void> = {};
  const listeners: Record<string, unknown> = {
    SpSnippetService: { seqOf: () => undefined, raiseSeq: () => {} },
    HostService: { epochForActor: () => 0, ownerFlips: () => 0, hostsCell: () => true, isHostedHere: () => true },
    PuppetService: { figureOf: () => GUEST_FIGURE },
    RemoteServer: { getMyActorRemoteId: () => 0xff000f7a, localIdToRemoteId: () => 0 },
  };
  const controller: any = {
    on: (name: string, fn: () => void) => {
      if (name === "update") {
        updates.push(fn);
      }
    },
    once: (name: string, fn: () => void) => {
      if (name === "update") {
        onces.push(fn);
      }
    },
    emitter: { on: (name: string, fn: (e: unknown) => void) => { handlers[name] = fn; }, emit: () => {} },
    lookupListener: (cls: { name: string }) => listeners[cls.name],
  };
  const state: any = new ScriptStateService(sp, controller);
  const relayed: any = new RelayedActivationService(sp, controller);
  listeners.ScriptStateService = state;
  listeners.RelayedActivationService = relayed;
  state.persistMarks = () => {};
  relayed.isOwnPlayer = () => false;
  relayed.nameEntryActing = () => {};
  const tick = () => {
    const now = onces;
    onces = [];
    for (const fn of updates) {
      fn();
    }
    for (const fn of now) {
      fn();
    }
  };
  const entry = handlers["relayedActivationMessage"];
  const record = handlers["scriptStateApplyMessage"];
  const setBusy = (n: number) => {
    busy = n;
  };
  return { calls, tick, entry, record, state, setBusy };
};

const FIRST = 0xff000f7a;
const ENTRY = { t: 33, target: TRIGGER, caster: GUEST, entry: 1 };
// the server's serve of the trigger: the first learner done, its visit's pre-image the word script empty with its flag
// clear and the count at none, the listener listening
const SERVE = {
  t: 77,
  formId: TRIGGER,
  fnv1a: 1,
  seq: 0,
  scripts: [
    { type: "WordWallTriggerScript", state: "done", flags: 11, vars: [{ k: 5, b: true }, { k: 3, i: 1 }] },
    { type: "WordWallTriggerBleakFallsScript", state: "done", flags: 11, vars: [] },
  ],
  pre: {
    scripts: [
      { type: "WordWallTriggerScript", state: "", vars: [{ at: 0, v: { k: 5, b: false } }, { at: 1, v: { k: 3, i: 0 } }] },
      { type: "WordWallTriggerBleakFallsScript", state: "listening", vars: [] },
    ],
    disabled: false,
  },
  made: {
    scripts: [
      { type: "WordWallTriggerScript", state: "done", vars: [{ at: 0, v: { k: 5, b: true } }, { at: 1, v: { k: 3, i: 1 } }] },
      { type: "WordWallTriggerBleakFallsScript", state: "done", vars: [] },
    ],
    disabled: true,
  },
  doneFor: [FIRST],
};
const PRE_APPLIED =
  "apply " +
  JSON.stringify([
    { type: "WordWallTriggerScript", state: "", flags: 11, vars: [{ k: 5, b: false }, { k: 3, i: 0 }] },
    { type: "WordWallTriggerBleakFallsScript", state: "listening", flags: 11, vars: [] },
  ]);
const figureHex = GUEST_FIGURE.toString(16);

test("A later learner's relayed walk-up at a wall another player learned: the owner sets the pre-image over its own read, raises the learner's walk-out, sets the pre-image again once that stack has ended, then sends the walk-up", () => {
  const { calls, tick, entry, record } = seat(0);
  record({ message: SERVE });
  for (let i = 0; i < 3; i++) {
    tick();
  }
  calls.length = 0;
  entry({ message: ENTRY });
  for (let i = 0; i < 6; i++) {
    tick();
  }
  assert.deepEqual(calls, ["read", PRE_APPLIED, `OnTriggerLeave by ${figureHex}`, "read", PRE_APPLIED, "read", `OnTriggerEnter by ${figureHex}`]);
});

test("A relayed walk-up at an object no visit marked is let through at once, its read the visit's pre-image", () => {
  const { calls, tick, entry } = seat(0);
  entry({ message: ENTRY });
  for (let i = 0; i < 3; i++) {
    tick();
  }
  assert.deepEqual(calls, ["read", `OnTriggerEnter by ${figureHex}`]);
});

test("A busy read holds a later learner's walk-up at a marked wall until the object is quiet", () => {
  const busy = seat(0);
  busy.record({ message: SERVE });
  for (let i = 0; i < 3; i++) {
    busy.tick();
  }
  busy.calls.length = 0;
  busy.setBusy(2);
  busy.entry({ message: ENTRY });
  for (let i = 0; i < 3; i++) {
    busy.tick();
  }
  assert.ok(!busy.calls.some((c) => c.startsWith("OnTrigger")), `nothing sent while the read is busy: ${busy.calls.join(" | ")}`);
});
