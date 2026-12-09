// A container's first open (ADR-063: the opener owns the container): the player's press of a container carries its
// engine's contents of it (src/sync/barter.ts pressActivation), which the server records when it holds no record of the
// container, since it never rolls a container's contents; ActivationService sends it for the player's press
// (src/services/services/activationService.ts). Whiterun's BarrelFood01 0x20570. The platform module is a stand-in
// loaded under its name, as in test/barter.test.ts; the game is this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { MsgType } from "../src/messages";
import type * as BarterModule from "../src/sync/barter";
import type * as ActivationModule from "../src/services/services/activationService";
import type * as LastInvModule from "../src/services/services/lastInvService";

const BARREL = 0x20570;
const GOLD = 0xf;
const ARROWS = 0x1397d;
const SESSION_POTION = 0xff000a12;
// FormType::Container and FormType::NPC (CommonLibSSE-NG include/RE/F/FormTypes.h)
const CONTAINER = 28;
const NPC = 43;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const platform: any = new Proxy({
  storage: {},
  settings: { "skymp5-client": {} },
  on: () => anything,
  once: () => anything,
  printConsole: () => {},
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
// the barrel as this game's engine holds it: two stacks of arrows, the gold, an empty stack and a potion brewed this
// session
const barrelEntries = [
  { baseId: ARROWS, count: 3 },
  { baseId: GOLD, count: 10 },
  { baseId: ARROWS, count: 2 },
  { baseId: 0x12eb7, count: 0 },
  { baseId: SESSION_POTION, count: 1 },
];
let inventoryOf: (ref: unknown) => { entries: { baseId: number; count: number }[] } = () => ({ entries: barrelEntries });
require("../src/sync/inventory").getInventory = (ref: unknown) => inventoryOf(ref);
const { pressActivation, OPENED_CONTENTS_MAX } = require("../src/sync/barter") as typeof BarterModule;
const { ActivationService } = require("../src/services/services/activationService") as typeof ActivationModule;
const { LastInvService } = require("../src/services/services/lastInvService") as typeof LastInvModule;
// the message shape the press sends, loaded as the client loads it
require("../src/services/messages/activateMessage");

const read = () => barrelEntries;
const folded = [{ item: ARROWS, count: 5 }, { item: GOLD, count: 10 }];

test("the player's press of a container carries its engine's contents, each base once, the session's bases left out", () => {
  assert.deepEqual(pressActivation(0x14, BARREL, CONTAINER, read), {
    t: MsgType.Activate,
    data: { caster: 0x14, target: BARREL, isSecondActivation: false, contents: folded },
  });
  // an empty container reports none in it
  assert.deepEqual(pressActivation(0x14, BARREL, CONTAINER, () => []).data.contents, []);
});

test("no contents ride a body's open, another reference, another caster's press, an unreadable or an overfull container", () => {
  const plain = (caster: number, baseType: number | undefined) => ({
    t: MsgType.Activate,
    data: { caster, target: BARREL, isSecondActivation: false },
  });
  assert.deepEqual(pressActivation(0x14, BARREL, NPC, read), plain(0x14, NPC));
  assert.deepEqual(pressActivation(0x14, BARREL, undefined, read), plain(0x14, undefined));
  assert.deepEqual(pressActivation(0xff000123, BARREL, CONTAINER, read), plain(0xff000123, CONTAINER));
  assert.deepEqual(pressActivation(0x14, BARREL, CONTAINER, () => undefined), plain(0x14, CONTAINER));
  const overfull = Array.from({ length: OPENED_CONTENTS_MAX + 1 }, (_v, i) => ({ baseId: 0x1000 + i, count: 1 }));
  assert.equal(pressActivation(0x14, BARREL, CONTAINER, () => overfull).data.contents, undefined);
});

test("ActivationService sends the player's press of a container with its contents, and of a body with none", () => {
  const sent: any[] = [];
  const handlers: Record<string, (e: unknown) => void> = {};
  const controller: any = new Proxy({
    on: (name: string, fn: (e: unknown) => void) => { handlers[name] = fn; },
    once: () => undefined,
    emitter: {
      on: () => undefined,
      emit: (name: string, e: { message: unknown }) => { if (name === "sendMessage") sent.push(e.message); },
    },
    lookupListener: (cls: unknown) => (cls === LastInvService ? { lastInv: undefined } : anything),
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const player = { getFormID: () => 0x14, getBaseObject: () => ({ getFormID: () => 0x7, getType: () => NPC }) };
  const sp: any = new Proxy({ Game: { getPlayer: () => player } }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  new ActivationService(sp, controller);
  const reference = (type: number) => ({
    getFormID: () => BARREL,
    getBaseObject: () => ({ getFormID: () => 0x2056f, getType: () => type }),
    getOpenState: () => 0,
  });

  handlers["activate"]({ caster: player, target: reference(CONTAINER) });
  const opens = sent.filter((m) => m.t === MsgType.Activate);
  assert.equal(opens.length, 1, JSON.stringify(sent));
  assert.deepEqual(opens[0].data, { caster: 0x14, target: BARREL, isSecondActivation: false, contents: folded });

  // a container the engine could not read goes with none
  inventoryOf = (ref) => {
    if (ref === player) {
      return { entries: [] };
    }
    throw new Error("no inventory");
  };
  handlers["activate"]({ caster: player, target: reference(CONTAINER) });
  inventoryOf = () => ({ entries: barrelEntries });
  handlers["activate"]({ caster: player, target: reference(NPC) });
  const later = sent.filter((m) => m.t === MsgType.Activate).slice(1);
  assert.deepEqual(later.map((m) => m.data.contents), [undefined, undefined]);
});
