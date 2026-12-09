// A guest's entry into a world trigger, relayed to this seat as the trigger's cell's host (relayedActivationService.ts
// onRelayed's entry path): the entry waits for the cell's gate (ScriptStateService.afterHosting, the next update when
// no grant's pass waits) and for the presser's stack (beforeStack), then reaches the trigger's scripts through the
// platform's SendTriggerEvent. Skyrim Platform's object handles live for the update they were fetched in: one called
// in a later update throws "Invalid _skyrimPlatform_indexInPool". The stand-in pool here does the same. The trigger is
// Winterhold's Chill escape trigger 0xeaa, its presser a Whiterun guard 0x1a689 (a game-file NPC, no id mapping).
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { RelayedActivationService as RelayedActivationServiceClass } from "../src/services/services/relayedActivationService";

const TRIGGER = 0xeaa;
const CHILL = 0x961ff;
const PRESSER = 0x1a689;
const OWN = 0xff000f7a;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

// the pool: a handle fetched in one update throws when used in another
let frame = 0;
const handle = (id: number, cell: number) => {
  const born = frame;
  const live = () => {
    if (frame !== born) {
      throw new Error(`SP3NativeValueCasts::JsObjectToNativeObject - Invalid _skyrimPlatform_indexInPool: ${born}, expected ${frame}`);
    }
  };
  return {
    getFormID: () => {
      live();
      return id;
    },
    getParentCell: () => {
      live();
      return { getFormID: () => cell };
    },
  };
};

class ObjectReference {
  static from(f: unknown) {
    return f && typeof f === "object" && "getFormID" in (f as object) ? f : null;
  }
}
// the console lines the platform's printConsole takes (logLab's)
const lines: string[] = [];
const platform = new Proxy(
  { ObjectReference, storage: {}, printConsole: (...a: unknown[]) => lines.push(a.join(" ")) },
  { get: (t, k) => (k in t ? (t as any)[k] : anything) },
);
const Module = require("module");
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return ["skyrimPlatform", "@skyrim-platform/skyrim-platform"].includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { RelayedActivationService } = require("../src/services/services/relayedActivationService") as {
  RelayedActivationService: typeof RelayedActivationServiceClass;
};

const host = (gateThrows = false) => {
  const sends: string[] = [];
  const handlers: Record<string, (e: any) => void> = {};
  let queued: Array<() => void> = [];
  const sp: any = new Proxy({
    settings: { "skymp5-client": {} },
    storage: {},
    Game: {
      getFormEx: (id: number) => (id === TRIGGER ? handle(TRIGGER, CHILL) : id === PRESSER ? handle(PRESSER, CHILL) : null),
    },
    callNative: (cls: string, fn: string, _self: unknown, target: any, event: unknown, caster: any) => {
      if (cls === "TESModPlatform" && fn === "SendTriggerEvent") {
        sends.push(`${String(event)} to ${target.getFormID().toString(16)} by ${caster.getFormID().toString(16)}`);
        return JSON.stringify({ sent: true, scripts: 1 });
      }
      return anything;
    },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const controller: any = {
    on: () => {},
    once: (name: string, fn: () => void) => {
      if (name === "update") {
        queued.push(fn);
      }
    },
    emitter: {
      on: (name: string, fn: (e: any) => void) => { handlers[name] = fn; },
      emit: () => {},
    },
    lookupListener: (cls: { name: string }) => {
      if (cls.name === "ScriptStateService") {
        // no grant's pass waits: the run goes on the next update; no record held: the stack is let through
        return {
          afterHosting: (_cell: number, run: () => void) => controller.once("update", run),
          beforeStack: (_id: number, _player: number, _start: string, release: () => void) => {
            if (gateThrows) {
              throw new Error("the gate's own fault");
            }
            release();
          },
        };
      }
      if (cls.name === "RemoteServer") {
        return { getMyRemoteRefrId: () => OWN };
      }
      return anything;
    },
  };
  new RelayedActivationService(sp, controller);
  // one update: a new pool, then what waited for it (what a run queues waits for the next)
  const update = () => {
    frame++;
    const runs = queued;
    queued = [];
    runs.forEach((run) => run());
  };
  return { sends, handlers, update };
};

test("A guest's relayed walk-up reaches the trigger's scripts though its gate runs it an update after the trigger was fetched", () => {
  const h = host();
  h.handlers["relayedActivationMessage"]({ message: { t: 0, target: TRIGGER, caster: PRESSER, entry: 1 } });
  for (let i = 0; i < 4; i++) {
    h.update();
  }
  assert.deepEqual(h.sends, ["OnTriggerEnter to eaa by 1a689"]);
});

test("A guest's relayed walk-out reaches the trigger's scripts the same way", () => {
  const h = host();
  h.handlers["relayedActivationMessage"]({ message: { t: 0, target: TRIGGER, caster: PRESSER, entry: 2 } });
  for (let i = 0; i < 4; i++) {
    h.update();
  }
  assert.deepEqual(h.sends, ["OnTriggerLeave to eaa by 1a689"]);
});

test("A relayed entry whose gate's run throws is said, and nothing is sent", () => {
  const h = host(true);
  lines.length = 0;
  h.handlers["relayedActivationMessage"]({ message: { t: 0, target: TRIGGER, caster: PRESSER, entry: 1 } });
  for (let i = 0; i < 4; i++) {
    h.update();
  }
  assert.deepEqual(h.sends, []);
  assert.ok(lines.some((l) => l.includes("relayed entry eaa by 1a689: not sent, its gate's run threw (Error: the gate's own fault)")), lines.join("\n"));
});
