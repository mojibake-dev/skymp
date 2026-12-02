// This game's own inventory moves against the record's applies (src/services/services/remoteServer.ts's player
// loop, src/services/services/containersService.ts's reports, src/view/containerApplyQueue.ts and
// src/view/modelApplyUtils.ts). An arrest strips the player and dresses it in the jail's outfit inside GoToPrison
// (Address Library 40655, which calls the strip 40746), under the load screen that moves it to the jail, and the container events
// of those moves reach the client after the first update that follows: Skyrim Platform sends `update` before it runs
// the frame's queued tasks (SkyrimPlatform.cpp UpdateImpl, JsTick). An apply in that update lays the record from
// before the strip over it, and one in the round trip before the server's echo does the same. TESModPlatform.addItemEx
// queues its change for the game thread (PapyrusTESModPlatform.cpp AddItemEx), so a pass that reads the container
// back at once reads it before the first pass's changes land. The platform module is a stand-in loaded under its
// name, as in test/containerRecordBurst.test.ts; the engine's inventories, the clock and the update tick are this
// file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { Inventory } from "../src/sync/inventory";

const PLAYER = 0x14;
const CHEST = 0x267e8;
const ARROWS = 0x1397d;
const GOLD = 0xf;
const ROBES = 0x13105;
const BOOTS = 0x13106;
const DAGGER = 0x1397e;
// applyInventory's keep bits (src/sync/inventory.ts): the engine's count above the record kept, and below it
const KEEP_SURPLUS = 1;
const KEEP_DEFICIT = 2;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

// the clock every hold and the loop's five seconds read
let clock = 1_000_000_000_000;
Date.now = () => clock;

// the update event: the player loop the module registers, and the once-callbacks of each tick
let playerLoop: (() => void) | undefined;
let updates: Array<() => void> = [];
const tick = () => {
  if (playerLoop) {
    playerLoop();
  }
  const due = updates;
  updates = [];
  due.forEach((fn) => fn());
};

const ref = (id: number) => ({ getFormID: () => id });
const refs = new Map<number, unknown>([[PLAYER, ref(PLAYER)], [CHEST, ref(CHEST)]]);
const storage: Record<string, unknown> = {};
const platform = new Proxy({
  storage,
  settings: { "skymp5-client": {} },
  on: (name: string, fn: () => void) => {
    if (name === "update" && String(fn).includes("pcInvLastApply")) {
      playerLoop = fn;
    }
    return anything;
  },
  once: (name: string, fn: () => void) => { if (name === "update") { updates.push(fn); } return anything; },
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

// the engine's inventories, by reference, and every apply's engine half: which reference, the record, the keep
type Entry = { baseId: number; count: number };
const engine = new Map<number, Entry[]>();
const applied: Array<{ id: number; entries: Entry[]; keep?: ReadonlyMap<number, number> }> = [];
const inventory = require("../src/sync/inventory");
inventory.getInventory = (refr: { getFormID: () => number }): Inventory => ({
  entries: (engine.get(refr.getFormID()) ?? []).map((e) => ({ ...e })),
});
inventory.applyInventory = (
  refr: { getFormID: () => number }, inv: Inventory, _crash: boolean, _ignoreWorn: boolean, _reset: boolean,
  report?: { changed: Set<number> }, keep?: ReadonlyMap<number, number>,
): boolean => {
  const id = refr.getFormID();
  applied.push({ id, entries: inv.entries.map((e) => ({ baseId: e.baseId, count: e.count })), keep });
  const now = JSON.stringify(engine.get(id) ?? []);
  if (report && now !== JSON.stringify(inv.entries.map((e) => ({ baseId: e.baseId, count: e.count })))) {
    report.changed.add(inv.entries[0]?.baseId ?? 1);
  }
  return true;
};
require("../src/services/services/remoteServer");
const { ContainersService } = require("../src/services/services/containersService");
const { ContainerApplyQueue } = require("../src/view/containerApplyQueue");
const { ModelApplyUtils } = require("../src/view/modelApplyUtils");

// the container events' service, its baseline the record as this game last heard it
const lastInv: { lastInv?: Inventory } = {};
const sent: Array<{ t: number; baseId: number; count: number; target: number }> = [];
const controller: any = new Proxy({
  on: () => {},
  once: () => {},
  emitter: { on: () => {}, emit: (_name: string, e: { message: any }) => { sent.push(e.message); } },
  lookupListener: (cls: { name: string }) => (cls.name === "LastInvService" ? lastInv : { canDropOrPutItem: () => true }),
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const containers: any = new ContainersService(platform as any, controller);
// one container event of the engine's: one stack, its base and count, between the player and a container
// (TESContainerChangedEvent)
const moved = (from: number, to: number, baseId: number, numItems: number) =>
  containers.onContainerChanged({ oldContainer: ref(from), newContainer: ref(to), baseObj: ref(baseId), numItems });
// the arrest's own event, which reports the jail outfit its engine put on the player (jailService.ts)
const { JailService } = require("../src/services/services/jailService");
const jail: any = new JailService(new Proxy({ Game: platform.Game, Ui: platform.Ui, storage: {} }, { get: (t, k) => (k in t ? (t as any)[k] : anything) }), controller);

// a test starts with every hold lapsed and the loop due, the player's record and engine as it says, the loop's last
// read of the player taken in a settled tick
const begin = (record: Entry[], game: Entry[]) => {
  clock += 60_000;
  storage["pcInv"] = { entries: record.map((e) => ({ ...e })) };
  lastInv.lastInv = { entries: record.map((e) => ({ ...e })) };
  engine.set(PLAYER, record.map((e) => ({ ...e })));
  for (let i = 0; i < 3; ++i) {
    tick();
  }
  clock += 6_000;
  engine.set(PLAYER, game.map((e) => ({ ...e })));
  applied.length = 0;
  sent.length = 0;
  updates = [];
};
const ofPlayer = () => applied.filter((a) => a.id === PLAYER);
const keeps = (a: { keep?: ReadonlyMap<number, number> } | undefined, baseId: number, side: number) =>
  ((a?.keep?.get(baseId) ?? 0) & side) !== 0;

test("the player's record apply waits a frame while the engine's inventory moves, so a strip and its outfit made under a load screen are never undone", () => {
  // the record from before the arrest; the engine stripped the player into the chest and dressed it in the rags
  begin([{ baseId: ARROWS, count: 10 }, { baseId: GOLD, count: 500 }], [{ baseId: ROBES, count: 1 }, { baseId: BOOTS, count: 1 }]);
  // the first update after the load screen: the arrest's and the strip's events are still queued behind it
  tick();
  assert.deepEqual(ofPlayer(), []);
  // the frame's tasks: the arrest's event (its outfit), then the strip's events, one per stack moved
  jail.onArrest({ factionId: 0x267ea, days: 1 });
  moved(PLAYER, CHEST, ARROWS, 10);
  moved(PLAYER, CHEST, GOLD, 500);
  assert.ok(sent.length > 0);
  // the next update, the engine still: the record lands, the strip and the rags left as the engine holds them
  tick();
  const apply = ofPlayer()[0];
  assert.ok(apply);
  assert.ok(keeps(apply, ARROWS, KEEP_DEFICIT));
  assert.ok(keeps(apply, GOLD, KEEP_DEFICIT));
  assert.ok(keeps(apply, ROBES, KEEP_SURPLUS));
  assert.ok(keeps(apply, BOOTS, KEEP_SURPLUS));
});

test("a stack this game reported moving stays as the engine holds it until the record has it", () => {
  begin([{ baseId: ARROWS, count: 10 }], [{ baseId: ARROWS, count: 10 }]);
  // the player puts five arrows into the chest; the server's echo has not come
  engine.set(PLAYER, [{ baseId: ARROWS, count: 5 }]);
  moved(PLAYER, CHEST, ARROWS, 5);
  for (let i = 0; i < 3; ++i) {
    tick();
  }
  const held = ofPlayer();
  assert.ok(held.length > 0);
  assert.ok(held.every((a) => keeps(a, ARROWS, KEEP_DEFICIT)));
  // long past the round trip, a record that never took the put lands as it is
  applied.length = 0;
  clock += 60_000;
  for (let i = 0; i < 3; ++i) {
    tick();
  }
  const lapsed = ofPlayer();
  assert.ok(lapsed.length > 0);
  assert.ok(!keeps(lapsed[lapsed.length - 1], ARROWS, KEEP_DEFICIT));
});

test("a container's record lands once the container held still, a stack this game reported putting into it left as the engine holds it", () => {
  begin([{ baseId: ARROWS, count: 10 }], [{ baseId: ARROWS, count: 10 }]);
  // the chest's record from before the strip, queued at the jail cell's load; the engine's strip filled the chest
  engine.set(CHEST, [{ baseId: ARROWS, count: 10 }]);
  ContainerApplyQueue.enqueue(CHEST, { entries: [] });
  tick();
  assert.deepEqual(applied.filter((a) => a.id === CHEST), []);
  // the strip's event, reported, then the next update
  engine.set(PLAYER, []);
  moved(PLAYER, CHEST, ARROWS, 10);
  tick();
  const apply = applied.filter((a) => a.id === CHEST)[0];
  assert.ok(apply);
  assert.ok(keeps(apply, ARROWS, KEEP_SURPLUS));
});

test("a container's record is laid once a landing: its read-back pass waits for the first pass's changes", () => {
  begin([], []);
  engine.set(CHEST, []);
  ModelApplyUtils.applyModelInventory(ref(CHEST), { entries: [{ baseId: ARROWS, count: 20 }] });
  assert.equal(applied.filter((a) => a.id === CHEST).length, 1);
});

test("the server's give-back of stacks the engine lacks lands at the next still update, no hold standing", () => {
  // the release: the record gives back the prisoner's three daggers; nothing of this game's own is in flight
  begin([{ baseId: GOLD, count: 5 }], [{ baseId: GOLD, count: 5 }]);
  storage["pcInv"] = { entries: [{ baseId: GOLD, count: 5 }, { baseId: DAGGER, count: 3 }] };
  tick();
  tick();
  const apply = ofPlayer()[0];
  assert.ok(apply);
  assert.ok(apply.entries.some((e) => e.baseId === DAGGER && e.count === 3));
  assert.ok(!keeps(apply, DAGGER, KEEP_SURPLUS | KEEP_DEFICIT));
});

test("a script's own grant to the player, held through holdPcInventoryBase, stays as the engine holds it", () => {
  begin([{ baseId: GOLD, count: 5 }], [{ baseId: GOLD, count: 5 }]);
  // the fragment's 25 gold landed on the engine; its report's echo has not come
  engine.set(PLAYER, [{ baseId: GOLD, count: 30 }]);
  require("../src/services/services/remoteServer").holdPcInventoryBase(GOLD, KEEP_SURPLUS, clock + 10_000);
  tick();
  tick();
  const apply = ofPlayer()[0];
  assert.ok(apply);
  assert.ok(keeps(apply, GOLD, KEEP_SURPLUS));
});

test("a container's read-back pass gives way to a newer record of it already queued", () => {
  begin([], []);
  engine.set(CHEST, []);
  // the newer record queued first, then the older laid at once: its read-back is not queued over the newer
  ContainerApplyQueue.enqueue(CHEST, { entries: [{ baseId: ARROWS, count: 5 }] });
  ModelApplyUtils.applyModelInventory(ref(CHEST), { entries: [{ baseId: ARROWS, count: 20 }] });
  for (let i = 0; i < 4; ++i) {
    tick();
  }
  // the older laid once, then the newer (and the newer's own read-back); the older never again
  const laid = applied.filter((a) => a.id === CHEST).map((a) => a.entries[0]?.count);
  assert.equal(laid[0], 20);
  assert.ok(laid.length > 1);
  assert.ok(laid.slice(1).every((n) => n === 5));
});

test("a reference's holds are bounded: the oldest goes first", () => {
  const { OwnMoveHolds } = require("../src/sync/ownMoves");
  const holds = new OwnMoveHolds();
  for (let baseId = 1; baseId <= 257; ++baseId) {
    holds.hold(CHEST, baseId, KEEP_SURPLUS, clock + 10_000);
  }
  const kept: Map<number, number> = holds.kept(CHEST, clock);
  assert.equal(kept.size, 256);
  assert.ok(!kept.has(1));
  assert.ok(kept.has(257));
});

test("an apply due on a reference that keeps moving lands after the most updates it waits", () => {
  const { StillReads, stillWaitMax } = require("../src/sync/ownMoves");
  const reads = new StillReads();
  let landed = -1;
  for (let i = 0; i <= stillWaitMax + 1 && landed < 0; ++i) {
    if (reads.ready(CHEST, `read ${i}`)) {
      landed = i;
    }
  }
  assert.equal(landed, stillWaitMax);
});
