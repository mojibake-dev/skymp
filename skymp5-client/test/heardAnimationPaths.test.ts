// A heard animation event through the services' own paths. The guest's game (objectAnimationService.ts): the
// platform's heardAnimation is held and, at the update, sent as ObjectAnimation with the heard mark. The host's game
// (relayedActivationService.ts): the server's relayed OnAnimationEvent is raised on the furniture's scripts through
// TESModPlatform.SendHeardAnimation with the guest's figure and the event's name. The platform module is a stand-in
// loaded under its name.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { ObjectAnimationService as ObjectAnimationServiceClass } from "../src/services/services/objectAnimationService";
import type { RelayedActivationService as RelayedActivationServiceClass } from "../src/services/services/relayedActivationService";

// the pickaxe mining furniture beside Bleak Falls Temple's iron vein, and its cell
const FURNITURE = 0x10d4bf;
const TEMPLE = 0x371de;
const GUEST = 0xff000001;
const GUEST_FIGURE = 0xff000801;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

const furniture = {
  getFormID: () => FURNITURE,
  getParentCell: () => ({ getFormID: () => TEMPLE }),
};
const figure = { getFormID: () => GUEST_FIGURE };

class ObjectReference {
  static from(f: unknown) {
    return f === furniture || f === figure ? f : null;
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
const { ObjectAnimationService } = require("../src/services/services/objectAnimationService") as { ObjectAnimationService: typeof ObjectAnimationServiceClass };
const { RelayedActivationService } = require("../src/services/services/relayedActivationService") as { RelayedActivationService: typeof RelayedActivationServiceClass };

// `older`: a platform from before the heard event, with neither its event nor its native
const seat = (older = false) => {
  // the natives called, each with what it was given, and the messages sent
  const natives: unknown[][] = [];
  const sent: any[] = [];
  const sp: any = new Proxy({
    settings: { "skymp5-client": {} },
    storage: {},
    Actor: { from: () => null },
    ObjectReference,
    Game: { getFormEx: (id: number) => (id === FURNITURE ? furniture : id === GUEST_FIGURE ? figure : null), getPlayer: () => null },
    callNative: (cls: string, fn: string, _self: unknown, ...args: unknown[]) => {
      if (cls !== "TESModPlatform") {
        return anything;
      }
      if (older && fn === "SendHeardAnimation") {
        throw new Error("Native function not found 'TESModPlatform.SendHeardAnimation'");
      }
      natives.push([fn, ...args]);
      return JSON.stringify({ formId: FURNITURE, event: 6, sent: true, scripts: 1, armed: true, reason: "" });
    },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  let onces: Array<() => void> = [];
  const messages: Record<string, (e: unknown) => void> = {};
  const listeners: Record<string, unknown> = {
    ScriptStateService: { noteCall: () => {}, viewOf: () => undefined, afterHosting: (_cell: number, fn: () => void) => fn(), beforeStack: (_id: number, _player: number, _start: string, release: () => void) => release() },
    SpSnippetService: { seqOf: () => undefined, raiseSeq: () => {} },
    HostService: { epochForActor: () => 0, ownerFlips: () => 0, hostsCell: () => true, isHostedHere: () => true },
    PuppetService: { figureOf: () => GUEST_FIGURE },
    RemoteServer: { getMyActorRemoteId: () => 0xff000000, getMyRemoteRefrId: () => 0xff000000, localIdToRemoteId: () => 0 },
  };
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => {
      if (older && name === "heardAnimation") {
        throw new Error("'heardAnimation' is not a valid argument for 'eventName'");
      }
      (handlers[name] ??= []).push(fn);
    },
    once: (name: string, fn: () => void) => {
      if (name === "update") {
        onces.push(fn);
      }
    },
    emitter: {
      on: (name: string, fn: (e: unknown) => void) => { messages[name] = fn; },
      emit: (name: string, e: any) => {
        if (name === "sendMessage") {
          sent.push(e);
        }
      },
    },
    lookupListener: (cls: { name: string }) => listeners[cls.name],
  };
  const animation: any = new ObjectAnimationService(sp, controller);
  const relayed: any = new RelayedActivationService(sp, controller);
  listeners.ObjectAnimationService = animation;
  listeners.RelayedActivationService = relayed;
  // the updates' other work, which reads the engine for other objects and sends nothing here
  animation.onUpdate = () => {};
  animation.pollLastAnimations = () => {};
  animation.retryHeldPlays = () => {};
  animation.playOwed = () => {};
  relayed.isOwnPlayer = () => false;
  relayed.namePressActing = () => true;
  const raise = (name: string, e?: unknown) => {
    for (const fn of handlers[name] ?? []) {
      fn(e);
    }
  };
  const update = () => {
    const now = onces;
    onces = [];
    for (const fn of now) {
      fn();
    }
    raise("update");
  };
  return { natives, sent, raise, update, relay: messages["relayedActivationMessage"] };
};

test("the guest's game tells the server the event its own player raised, once, at the update", () => {
  const s = seat();
  s.raise("heardAnimation", { refrId: FURNITURE, event: "AddToInventory" });
  // held until the update: the event's handler makes no call
  assert.strictEqual(s.sent.length, 0);
  s.update();
  assert.deepEqual(s.sent.map((e) => [e.message, e.reliability]), [[{ t: 71, refr: FURNITURE, event: "AddToInventory", heard: true }, "reliable"]]);
  s.update();
  assert.strictEqual(s.sent.length, 1);
});

test("an event on no reference of a game file is told to nobody", () => {
  const s = seat();
  s.raise("heardAnimation", { refrId: 0xff000a00, event: "AddToInventory" });
  s.raise("heardAnimation", { refrId: FURNITURE, event: "" });
  s.update();
  assert.strictEqual(s.sent.length, 0);
});

test("the host's game raises the relayed OnAnimationEvent on the furniture with the guest's figure and the event's name", () => {
  const s = seat();
  s.relay({ message: { t: 70, target: FURNITURE, caster: GUEST, event: 6, name: "AddToInventory" } });
  s.update();
  assert.deepEqual(s.natives, [["SendHeardAnimation", furniture, figure, "AddToInventory"]]);
});

test("every other relayed script event still goes by SendObjectEvent", () => {
  const s = seat();
  s.relay({ message: { t: 70, target: FURNITURE, caster: GUEST, event: 1 } });
  s.update();
  assert.deepEqual(s.natives, [["SendObjectEvent", furniture, 1, figure, null, null, 0, 0]]);
});

test("on a platform from before the heard event the services start, the other five events are still raised, and no heard one is", () => {
  const s = seat(true);
  s.raise("heardAnimation", { refrId: FURNITURE, event: "AddToInventory" });
  s.update();
  assert.strictEqual(s.sent.length, 0);
  s.relay({ message: { t: 70, target: FURNITURE, caster: GUEST, event: 6, name: "AddToInventory" } });
  s.update();
  s.relay({ message: { t: 70, target: FURNITURE, caster: GUEST, event: 6, name: "IdleFurnitureExit" } });
  s.update();
  s.relay({ message: { t: 70, target: FURNITURE, caster: GUEST, event: 1 } });
  s.update();
  assert.deepEqual(s.natives, [["SendObjectEvent", furniture, 1, figure, null, null, 0, 0]]);
});
