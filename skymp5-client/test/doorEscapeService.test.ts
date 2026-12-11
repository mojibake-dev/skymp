// A jailed player's escape at a load door, asked at its own press through ActivationService's handler
// (src/services/services/activationService.ts, the activate event; src/sync/doorEscape.ts). The press goes to the server
// behind the door's activation block, so the door's own activation, which runs the escape, never runs on this game: the
// handler asks the platform's TESModPlatform.EscapeAtDoor before the press is sent. The platform module is a stand-in
// loaded under its name, as in test/doorSwing.test.ts; the engine reads around the event are this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { MsgType } from "../src/messages";
import type { ActivationService as ActivationServiceClass } from "../src/services/services/activationService";

// Whiterun jail's way out and a guard who walks through it
const WAY_OUT = 0x9dc81;
// the loose grate in a prisoner's cell there, a door that teleports nowhere
const GRATE = 0xa577d;
const WAY_OUT_FAR = 0x9dc82;
const GUARD = 0x39fe4;
const PLAYER = 0x14;
const DOOR_TYPE = 29;
const CONTAINER_TYPE = 28;
const CLOSED = 3;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
// the console lines the platform's printConsole takes (logLab's)
const lines: string[] = [];
const platform = new Proxy(
  { storage: {}, printConsole: (...a: unknown[]) => lines.push(a.join(" ")) },
  { get: (t, k) => (k in t ? (t as any)[k] : anything) },
);
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { ActivationService } = require("../src/services/services/activationService") as { ActivationService: typeof ActivationServiceClass };
const { SpApiInteractor } = require("../src/services/spApiInteractor");

(SpApiInteractor as any).controller = {
  lookupListener: () => ({ getWorldModel: () => ({ forms: [{ refrId: GUARD }] }) }),
};

// the platform's answer to EscapeAtDoor: true (the escape queued), false (no sentence, no teleport), or a throw
const service = (answer: () => unknown) => {
  const order: string[] = [];
  const asked: Array<[string, string, number, number]> = [];
  const target = (id: number, type: number) => ({
    getFormID: () => id,
    getBaseObject: () => ({ getType: () => type, getFormID: () => 0x31897 }),
    isActivationBlocked: () => true,
    getOpenState: () => CLOSED,
  });
  const sp: any = new Proxy({
    settings: { "skymp5-client": {} },
    FormType: { Door: DOOR_TYPE },
    Actor: { from: () => null },
    Game: { getPlayer: () => anything, getFormEx: () => null },
    isPuppet: () => false,
    setTriggerLook: () => true,
    linkedDoorOf: (id: number) => (id === WAY_OUT ? WAY_OUT_FAR : 0),
    pollLinkedDoors: () => {},
    callNative: (cls: string, fn: string, self: unknown, door: { getFormID: () => number }, by: { getFormID: () => number }) => {
      asked.push([cls, fn, door.getFormID(), by.getFormID()]);
      order.push("escape");
      return answer();
    },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const host = new Proxy(
    { isMineLocal: (id: number) => id === GUARD, isOthersLocal: () => false, isHostedHere: () => true, hostsRef: () => true },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  const listeners: Record<string, Array<(e?: unknown) => void>> = {};
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => { (listeners[name] ??= []).push(fn); },
    once: () => {},
    emitter: {
      on: () => {},
      emit: (name: string, e: { message: { t: number } }) => {
        if (name === "sendMessage" && e.message.t === MsgType.Activate) {
          order.push("activate");
        }
      },
    },
    lookupListener: (cls: { name: string }) => (cls.name === "HostService" ? host : anything),
  };
  new ActivationService(sp, controller);
  const activate = (casterId: number, id: number, type = DOOR_TYPE) => {
    const caster = { getFormID: () => casterId, isDead: () => false };
    (listeners["activate"] ?? []).forEach((fn) => fn({ caster, target: target(id, type) }));
  };
  return { activate, asked, order };
};

test("the player's press of the jail's way out asks the platform's escape at that door before the press is sent", () => {
  const { activate, asked, order } = service(() => true);
  activate(PLAYER, WAY_OUT);
  assert.deepEqual(asked, [["TESModPlatform", "EscapeAtDoor", WAY_OUT, PLAYER]]);
  assert.deepEqual(order, ["escape", "activate"]);
});

test("a press the platform answers with no escape (no sentence held) is sent as before", () => {
  const { activate, order } = service(() => false);
  activate(PLAYER, WAY_OUT);
  assert.deepEqual(order, ["escape", "activate"]);
});

test("a platform whose escape throws still sends the press", () => {
  const { activate, order } = service(() => {
    throw new Error("Native function not found");
  });
  activate(PLAYER, WAY_OUT);
  assert.deepEqual(order, ["escape", "activate"]);
});

test("a guard's press of the way out and the player's press of a chest ask no escape", () => {
  const guard = service(() => true);
  guard.activate(GUARD, WAY_OUT);
  assert.deepEqual(guard.asked, []);
  const chest = service(() => true);
  chest.activate(PLAYER, 0x267e8, CONTAINER_TYPE);
  assert.deepEqual(chest.asked, []);
});

test("the player's press of its cell's grate asks the platform too, and the escaping mark it asked is logged as the mark, never as a load door's escape", () => {
  const { activate, asked, order } = service(() => true);
  lines.length = 0;
  activate(PLAYER, GRATE);
  assert.deepEqual(asked, [["TESModPlatform", "EscapeAtDoor", GRATE, PLAYER]]);
  assert.deepEqual(order, ["escape", "activate"]);
  assert.equal(lines.filter((l) => l.includes("escaping mark asked at door a577d:")).length, 1);
  assert.equal(lines.filter((l) => l.includes("escape asked at load door a577d")).length, 0);
});

test("the player's press of the way out is logged as the escape at a load door", () => {
  const { activate } = service(() => true);
  lines.length = 0;
  activate(PLAYER, WAY_OUT);
  assert.equal(lines.filter((l) => l.includes("escape asked at load door 9dc81:")).length, 1);
  assert.equal(lines.filter((l) => l.includes("escaping mark asked")).length, 0);
});
