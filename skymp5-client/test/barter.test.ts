// A barter with a merchant (ADR-063: the barterer's game holds the merchant's container for the barter): the messages a
// barter's fill sends (src/sync/barter.ts), BarterService's own update and menu close
// (src/services/services/barterService.ts), and RemoteServer handing the server's recorded restock day to the platform
// (src/services/services/remoteServer.ts). Belethor 0x1a672 and his merchant chest 0x9caf9. The platform module is a
// stand-in loaded under its name, as in test/containerRecordBurst.test.ts; the game is this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { MsgType } from "../src/messages";
import type * as BarterModule from "../src/sync/barter";
import type { BarterService as BarterServiceClass } from "../src/services/services/barterService";
import type { RemoteServer as RemoteServerClass } from "../src/services/services/remoteServer";

const BELETHOR = 0x1a672;
const CHEST = 0x9caf9;
const ARROWS = 0x1397d;
const GOLD = 0xf;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const laid: Array<[number, number]> = [];
let fills: unknown[] = [];
let updates: Array<() => void> = [];
const platform: any = new Proxy({
  storage: {},
  settings: { "skymp5-client": {} },
  once: (name: string, fn: () => void) => { if (name === "update") { updates.push(fn); } return anything; },
  on: () => anything,
  printConsole: () => {},
  setVendorResetDay: (container: number, day: number) => { laid.push([container, day]); },
  takeBarterFills: () => { const taken = fills; fills = []; return taken; },
  Game: { getFormEx: (id: number) => (id === CHEST ? { getFormID: () => CHEST } : null) },
  ObjectReference: { from: (f: unknown) => f ?? null },
  Ui: { isMenuOpen: () => false },
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
// the chest as this game's engine holds it after its restock: two stacks of arrows and the gold
require("../src/sync/inventory").getInventory = () => ({ entries: [{ baseId: ARROWS, count: 12 }, { baseId: GOLD, count: 750 }, { baseId: ARROWS, count: 8 }, { baseId: 0x12eb7, count: 0 }] });
const { barterOpenMessages, barterCloseMessage, layRecordedDay } = require("../src/sync/barter") as typeof BarterModule;
const { BarterService } = require("../src/services/services/barterService") as { BarterService: typeof BarterServiceClass };
const { RemoteServer } = require("../src/services/services/remoteServer") as { RemoteServer: typeof RemoteServerClass };
// the two message shapes the barter sends and reads, loaded as the client loads them
require("../src/services/messages/activateMessage");
require("../src/services/messages/createActorMessage");

const fill = (restocked: boolean) => ({ merchant: BELETHOR, container: CHEST, restocked, day: 4 });
const hold = { t: MsgType.Activate, data: { caster: 0x14, target: CHEST, isSecondActivation: false, merchant: BELETHOR } };

test("a barter's fill holds the merchant's container, and a restock reports its whole contents after the hold", () => {
  assert.deepEqual(barterOpenMessages(fill(false), undefined), [hold]);
  const [first, reset]: any[] = barterOpenMessages(fill(true), [{ baseId: ARROWS, count: 12 }, { baseId: GOLD, count: 750 }, { baseId: ARROWS, count: 8 }, { baseId: 0x12eb7, count: 0 }]);
  assert.deepEqual(first, hold);
  assert.deepEqual({ t: reset.t, selfId: reset.selfId, cls: reset.cls, fn: reset.fn, args: reset.args }, { t: MsgType.ScriptCall, selfId: CHEST, cls: "ObjectReference", fn: "Reset", args: [null] });
  // each base once, its count summed, a stack of none no entry
  assert.deepEqual(reset.landed, [{ item: ARROWS, count: 20 }, { item: GOLD, count: 750 }]);
  // a container this game cannot read records nothing: the hold goes alone
  assert.deepEqual(barterOpenMessages(fill(true), undefined), [hold]);
});

test("the barter's close is the container's plain second activation", () => {
  assert.deepEqual(barterCloseMessage(CHEST), { t: MsgType.Activate, data: { caster: 0x14, target: CHEST, isSecondActivation: true } });
});

test("a recorded restock day reaches the platform, and a value that is no day is dropped", () => {
  laid.length = 0;
  assert.equal(layRecordedDay(platform, CHEST, 4), true);
  for (const bad of [-1, 2.5, "4", undefined, 0x1_0000_0000]) {
    assert.equal(layRecordedDay(platform, CHEST, bad), false, String(bad));
  }
  assert.equal(layRecordedDay({}, CHEST, 4), false, "a platform without the export");
  assert.deepEqual(laid, [[CHEST, 4]]);
});

const service = () => {
  const handlers: Record<string, (e: any) => void> = {};
  const sent: unknown[] = [];
  const controller: any = {
    on: (name: string, fn: (e: any) => void) => { handlers[name] = fn; },
    emitter: { on: () => {}, emit: (name: string, e: { message: unknown }) => { if (name === "sendMessage") { sent.push(e.message); } } },
    lookupListener: () => anything,
  };
  new BarterService(platform, controller);
  return { handlers, sent };
};

test("BarterService sends each fill's hold and restock, and frees the hold at the barter menu's close alone", () => {
  const { handlers, sent } = service();
  fills = [fill(true)];
  handlers.update(undefined);
  assert.equal(sent.length, 2);
  assert.deepEqual(sent[0], hold);
  assert.deepEqual((sent[1] as any).landed, [{ item: ARROWS, count: 20 }, { item: GOLD, count: 750 }]);
  handlers.menuClose({ name: "Dialogue Menu" });
  assert.equal(sent.length, 2);
  handlers.menuClose({ name: "BarterMenu" });
  assert.deepEqual(sent[2], barterCloseMessage(CHEST));
  handlers.menuClose({ name: "BarterMenu" });
  assert.equal(sent.length, 3, "a second close frees nothing");
  // a fill the engine did not restock holds alone
  fills = [fill(false)];
  handlers.update(undefined);
  assert.deepEqual(sent.slice(3), [hold]);
});

test("RemoteServer hands a merchant's container's recorded day to the platform, from its create word and its property", () => {
  laid.length = 0;
  const controller: any = new Proxy({
    on: () => {},
    once: () => {},
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: () => anything,
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const s: any = new RemoteServer(platform, controller);
  s.skipFormViewCreation = () => true;
  s.onceLoad = () => {};
  s.onCreateActorMessage({ message: { t: MsgType.CreateActor, refrId: CHEST, baseRecordType: "CONT", props: { vendorResetDay: 3 } } });
  updates = [];
  s.onUpdatePropertyMessage({ message: { t: MsgType.UpdateProperty, idx: 1, refrId: CHEST, propName: "vendorResetDay", data: 4, baseRecordType: "CONT" } });
  assert.deepEqual(laid, [[CHEST, 3], [CHEST, 4]]);
  assert.equal(updates.length, 0, "nothing of the reference waits to be applied");
});

test("a platform without the barter fill export sends nothing", () => {
  const handlers: Record<string, (e: any) => void> = {};
  const sent: unknown[] = [];
  const controller: any = {
    on: (name: string, fn: (e: any) => void) => { handlers[name] = fn; },
    emitter: { on: () => {}, emit: (_name: string, e: { message: unknown }) => { sent.push(e.message); } },
    lookupListener: () => anything,
  };
  new BarterService({} as any, controller);
  handlers.update(undefined);
  handlers.menuClose({ name: "BarterMenu" });
  assert.deepEqual(sent, []);
});
