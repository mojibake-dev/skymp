// An arrest's strip and jail outfit as this game reports them, through ContainersService's and JailService's own
// handlers (src/services/services/containersService.ts, jailService.ts). GoToPrison runs the strip (Address Library
// 40746) before the move: each owned stack moved whole into the hold's stolen goods chest (16120), the rest into its
// belongings chest (16121), each move its own container event, which carries its base, its count and both containers
// (CommonLibSSE-NG TESContainerChangedEvent); then the faction's jail outfit added to the inventory (16072, 16155), an
// inventory add that raises no container event. The platform module is a stand-in loaded under its name, as in
// test/containerRecordBurst.test.ts; the engine's inventories and the clock are this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { Inventory } from "../src/sync/inventory";
import { MsgType } from "../src/messages";

const PLAYER = 0x14;
// Whiterun's crime faction, its stolen goods chest (STOL) and its belongings chest (PLCN), Skyrim.esm
const WHITERUN = 0x267ea;
const STOLEN_GOODS = 0x9dc64;
const BELONGINGS = 0x267e8;
// a stolen Iron Sword (its owner the NPC 0x9f25a), Iron Arrows, BeggarOutfit's robes and boots
const SWORD = 0x98623;
const SWORD_OWNER = 0x9f25a;
const ARROWS = 0x1397d;
const ROBES = 0x13105;
const BOOTS = 0x13106;
const KEEP_SURPLUS = 1;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

let clock = 1_000_000_000_000;
Date.now = () => clock;

const ref = (id: number) => ({ getFormID: () => id });
const form = (id: number) => ({ getFormID: () => id, getName: () => "" });
const refs = new Map<number, unknown>([[PLAYER, ref(PLAYER)], [STOLEN_GOODS, ref(STOLEN_GOODS)], [BELONGINGS, ref(BELONGINGS)]]);
const storage: Record<string, unknown> = {};
const platform = new Proxy({
  storage,
  settings: { "skymp5-client": {} },
  on: () => anything,
  once: () => anything,
  Game: { getFormEx: (id: number) => refs.get(id) ?? null, getPlayer: () => refs.get(PLAYER) },
  ObjectReference: { from: (f: unknown) => f ?? null },
  Ui: { isMenuOpen: () => false },
  printConsole: () => {},
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;

// the player's inventory as the engine holds it
type Entry = { baseId: number; count: number; ownerId?: number };
let engine: Entry[] = [];
require("../src/sync/inventory").getInventory = (): Inventory => ({ entries: engine.map((e) => ({ ...e })) });
const { ContainersService } = require("../src/services/services/containersService");
const { JailService } = require("../src/services/services/jailService");
const { ownMoveHolds } = require("../src/sync/ownMoves");

// both services on one game: its baseline (the record as it last heard it) and what it sends
const seat = (record: Entry[]) => {
  const lastInv: { lastInv?: Inventory } = { lastInv: { entries: record.map((e) => ({ ...e })) } };
  const sent: any[] = [];
  const controller: any = new Proxy({
    on: () => {},
    once: () => {},
    emitter: { on: () => {}, emit: (_name: string, e: { message: any }) => { sent.push(e.message); } },
    lookupListener: (cls: { name: string }) => (cls.name === "LastInvService" ? lastInv : { canDropOrPutItem: () => true }),
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const sp: any = new Proxy({ Game: platform.Game, Ui: platform.Ui, storage: {} }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const containers: any = new ContainersService(platform as any, controller);
  const jail: any = new JailService(sp, controller);
  // one container event of the engine's: one stack, its base and count, from one container into another
  const moved = (from: number, to: number, baseId: number, numItems: number) =>
    containers.onContainerChanged({ oldContainer: ref(from), newContainer: ref(to), baseObj: form(baseId), numItems });
  return { sent, moved, jail };
};

test("each container event of an arrest's strip is reported as its own move: its base and count into the chest the event names, its extras from the player's difference for that base", () => {
  clock += 60_000;
  const { sent, moved } = seat([{ baseId: SWORD, count: 1, ownerId: SWORD_OWNER }, { baseId: ARROWS, count: 113 }]);
  // the engine's strip, all of it done before the first event reaches the client
  engine = [{ baseId: ROBES, count: 1 }, { baseId: BOOTS, count: 1 }];
  moved(PLAYER, STOLEN_GOODS, SWORD, 1);
  moved(PLAYER, BELONGINGS, ARROWS, 113);
  const puts = sent.filter((m) => m.t === MsgType.PutItem || m.t === MsgType.TakeItem)
    .map((m) => ({ t: m.t, baseId: m.baseId, count: m.count, target: m.target, ownerId: m.ownerId }));
  assert.deepEqual(puts, [
    { t: MsgType.PutItem, baseId: SWORD, count: 1, target: STOLEN_GOODS, ownerId: SWORD_OWNER },
    { t: MsgType.PutItem, baseId: ARROWS, count: 113, target: BELONGINGS, ownerId: undefined },
  ]);
});

test("the arrest's report carries the jail outfit the engine put on the player, the gains no container event moved, and the outfit stays as the engine holds it until the record has it", () => {
  clock += 60_000;
  const { sent, jail } = seat([{ baseId: SWORD, count: 1, ownerId: SWORD_OWNER }, { baseId: ARROWS, count: 113 }]);
  // the arrest's event reaches the client after GoToPrison's strip and outfit, before the strip's own events
  engine = [{ baseId: ROBES, count: 1 }, { baseId: BOOTS, count: 1 }];
  jail.onArrest({ factionId: WHITERUN, days: 1 });
  const arrest = sent.find((m) => m.t === MsgType.Arrest);
  assert.ok(arrest);
  assert.deepEqual((arrest.outfit ?? []).slice().sort((a: any, b: any) => a.item - b.item), [{ item: ROBES, count: 1 }, { item: BOOTS, count: 1 }]);
  const kept: Map<number, number> | undefined = ownMoveHolds.kept(PLAYER, clock);
  assert.ok(kept && (kept.get(ROBES)! & KEEP_SURPLUS) !== 0 && (kept.get(BOOTS)! & KEEP_SURPLUS) !== 0);
});

test("an arrest that strips nothing and dresses nothing reports no outfit", () => {
  clock += 60_000;
  const record = [{ baseId: ARROWS, count: 5 }];
  const { sent, jail } = seat(record);
  engine = record.map((e) => ({ ...e }));
  jail.onArrest({ factionId: WHITERUN, days: 1 });
  const arrest = sent.find((m) => m.t === MsgType.Arrest);
  assert.ok(arrest);
  assert.equal(arrest.outfit, undefined);
});

test("a container event that names no form this game can report sends nothing", () => {
  clock += 60_000;
  const { sent, moved } = seat([{ baseId: ARROWS, count: 5 }]);
  engine = [];
  // a session form with no definition this game reads (a created form id, 0xff000000 and up)
  moved(PLAYER, BELONGINGS, 0xff000123, 5);
  assert.deepEqual(sent.filter((m) => m.t === MsgType.PutItem || m.t === MsgType.TakeItem), []);
});
