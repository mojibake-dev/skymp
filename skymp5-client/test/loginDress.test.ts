// A login's dress through RemoteServer's own CreateActor handler and the player's inventory loop
// (src/services/services/remoteServer.ts). The handler lays the login's equipment twice (applyPcInv at the first
// update after the load, then 0.3 s later): each lay wipes the player at once (ObjectReference.RemoveAllItems and
// Actor.UnequipAll are non-latent natives, FunctionsDump.txt) and queues the worn rows' adds and equips for the game
// thread (InventoryApi.cpp SetInventory). The loop lays the record's rows once two updates read the player alike
// (sync/ownMoves.ts), ignoring worn flags, through TESModPlatform.addItemEx, which queues too. Skyrim Platform sends
// `update` before it runs the frame's queued tasks (SkyrimPlatform.cpp UpdateImpl, JsTick), so this file drains its
// game-thread queue after each tick's update. The platform module is a stand-in loaded under its name, as in
// test/containerRecordBurst.test.ts; the lays, the loop's apply and the engine they act on are this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { RemoteServer as RemoteServerClass } from "../src/services/services/remoteServer";
import type { Inventory } from "../src/sync/inventory";

const PLAYER = 0x14;
const CUIRASS = 0xd2843;
const BOOTS = 0xd2844;
const GAUNTLETS = 0xd2845;
const SWORD = 0x200cfb6;
const ARROWS = 0x1397d;
const POTION = 0x39b4a;
const ARMOR = 26;
const WEAPON = 41;
const AMMO = 42;
const kinds = new Map<number, number>([
  [CUIRASS, ARMOR], [BOOTS, ARMOR], [GAUNTLETS, ARMOR], [SWORD, WEAPON], [ARROWS, AMMO], [POTION, 46],
]);

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

let clock = 1_000_000_000_000;
Date.now = () => clock;

// the engine: the player's stacks, each with the worn flag its equip set, and the game thread's queue
type Stack = { count: number; worn: boolean };
const engine = new Map<number, Stack>();
let gameThread: Array<() => void> = [];
const held = (baseId: number) => engine.get(baseId)?.count ?? 0;

const form = (id: number) => ({ getFormID: () => id, getType: () => kinds.get(id) ?? 0 });
const forms = new Map<number, unknown>([...kinds.keys()].map((id) => [id, form(id)]));
const equipped: number[] = [];
// the player as Actor.IsDisabled reads it
let disabled = false;
const player: any = new Proxy({
  getFormID: () => PLAYER,
  isDeleted: () => false,
  isDisabled: () => disabled,
  isEquipped: (f: { getFormID: () => number }) => engine.get(f.getFormID())?.worn === true,
  getItemCount: (f: { getFormID: () => number }) => held(f.getFormID()),
  // Actor.EquipItemEx: the engine's own equip of a held stack
  equipItemEx: (f: { getFormID: () => number }) => {
    const s = engine.get(f.getFormID());
    if (s && s.count > 0) {
      s.worn = true;
      equipped.push(f.getFormID());
    }
  },
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

// the events: the player loop the module registers, once-callbacks of the tick and update events, and Utility.wait's
// timers, each resolved at the first tick past its time
let playerLoop: (() => void) | undefined;
let onceTick: Array<() => void> = [];
let onceUpdate: Array<() => void> = [];
let waits: Array<{ due: number; resolve: () => void }> = [];
const flush = async () => {
  for (let i = 0; i < 10; ++i) {
    await Promise.resolve();
  }
};
// a tick of 100 ms: a login's frames run long
const tick = async () => {
  clock += 100;
  const due = waits.filter((w) => w.due <= clock);
  waits = waits.filter((w) => w.due > clock);
  due.forEach((w) => w.resolve());
  await flush();
  const ticks = onceTick;
  onceTick = [];
  ticks.forEach((fn) => fn());
  if (playerLoop) {
    playerLoop();
  }
  const updates = onceUpdate;
  onceUpdate = [];
  updates.forEach((fn) => fn());
  await flush();
  const tasks = gameThread;
  gameThread = [];
  tasks.forEach((fn) => fn());
};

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
  once: (name: string, fn: () => void) => {
    if (name === "update") {
      onceUpdate.push(fn);
    } else if (name === "tick") {
      onceTick.push(fn);
    }
    return anything;
  },
  Utility: { wait: (s: number) => new Promise<void>((resolve) => { waits.push({ due: clock + s * 1000, resolve }); }) },
  Game: {
    getFormEx: (id: number) => (id === PLAYER ? player : forms.get(id) ?? null),
    getPlayer: () => player,
    getModCount: () => 0,
  },
  ObjectReference: { from: (f: unknown) => f ?? null },
  Actor: { from: (f: unknown) => f ?? null },
  Ammo: { from: (f: { getType?: () => number } | null) => (f && f.getType && f.getType() === AMMO ? f : null) },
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

// a lay: the wipe at once, the worn rows' adds and equips queued; `redressLands` false leaves the queued re-dress out
let redressLands = true;
let lays = 0;
const equipment = require("../src/sync/equipment");
equipment.applyEquipment = (_ac: unknown, eq: { inv: Inventory }) => {
  ++lays;
  engine.clear();
  const rows = eq.inv.entries.filter((e) => e.worn || e.wornLeft);
  if (lays === 1 || redressLands) {
    gameThread.push(() => rows.forEach((e) => engine.set(e.baseId, { count: e.count, worn: true })));
  }
  // the lay's hands pass after a login's wipe (applyPlayerHands): the right hand's weapon taken off 0.1 s after the
  // lay and put on again 0.1 s later, so the player's reads change while it runs
  const hand = (worn: boolean) => () => {
    const s = engine.get(SWORD);
    if (s) {
      s.worn = worn;
    }
  };
  platform.Utility.wait(0.1).then(hand(false)).then(() => platform.Utility.wait(0.1)).then(hand(true));
  return true;
};
equipment.applyPlayerHands = () => {};
// the loop's read and apply: the record's counts laid plain through queued adds, worn flags ignored
const inventory = require("../src/sync/inventory");
inventory.getInventory = (): Inventory => ({
  entries: [...engine.entries()].map(([baseId, s]) => ({ baseId, count: s.count, worn: s.worn })),
});
const appliedReads: number[] = [];
inventory.applyInventory = (
  _refr: unknown, inv: Inventory, _crash: boolean, _ignoreWorn: boolean, _reset: boolean, report?: { changed: Set<number> },
): boolean => {
  appliedReads.push(engine.size);
  inv.entries.forEach((e) => {
    const missing = e.count - held(e.baseId);
    if (missing !== 0) {
      report?.changed.add(e.baseId);
      gameThread.push(() => {
        const s = engine.get(e.baseId) ?? { count: 0, worn: false };
        s.count += missing;
        engine.set(e.baseId, s);
      });
    }
  });
  return true;
};
const { RemoteServer } = require("../src/services/services/remoteServer") as { RemoteServer: typeof RemoteServerClass };
const { IdManager } = require("../src/lib/idManager");

// the login's record: the armor worn, the sword and the arrows in hand, a potion carried
const worn = [
  { baseId: CUIRASS, count: 1, worn: true },
  { baseId: BOOTS, count: 1, worn: true },
  { baseId: GAUNTLETS, count: 1, worn: true },
  { baseId: SWORD, count: 1, worn: true },
  { baseId: ARROWS, count: 3, worn: true },
];
const record = [...worn.map((e) => ({ baseId: e.baseId, count: e.count })), { baseId: POTION, count: 2 }];

const login = async () => {
  engine.clear();
  gameThread = [];
  onceTick = [];
  onceUpdate = [];
  waits = [];
  equipped.length = 0;
  appliedReads.length = 0;
  lays = 0;
  clock += 60_000;
  const controller: any = new Proxy({
    on: () => {},
    once: () => {},
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: () => anything,
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  storage["worldModel"] = { forms: [], playerCharacterFormIdx: -1, playerCharacterRefrId: 0 };
  storage["idManager"] = new IdManager();
  const s: any = new RemoteServer(platform as any, controller);
  s.onCreateActorMessage({
    message: {
      type: "createActor", idx: 0, refrId: 0xff000001, baseId: 7, isMe: true,
      transform: { pos: [0, 0, 0], rot: [0, 0, 0], worldOrCell: 0x3c },
      equipment: { inv: { entries: worn }, numChanges: 1 },
      props: { inventory: { entries: record } },
      customPropsJsonDumps: [],
    },
  });
  for (let i = 0; i < 40; ++i) {
    await tick();
  }
};
const wearing = () => [CUIRASS, BOOTS, GAUNTLETS].filter((id) => engine.get(id)?.worn === true);

test("a login whose second lay's re-dress is missing when the loop's first apply reads the player is dressed in its worn armor", async () => {
  redressLands = false;
  await login();
  assert.equal(lays, 2, "both of the login's lays ran");
  assert.deepEqual(appliedReads.slice(0, 1), [0], "the loop's first apply read the player after the second lay's wipe");
  assert.deepEqual([CUIRASS, BOOTS, GAUNTLETS].map(held), [1, 1, 1], "the apply laid the armor back, one of each");
  assert.deepEqual(wearing(), [CUIRASS, BOOTS, GAUNTLETS]);
  assert.ok(!equipped.includes(SWORD) && !equipped.includes(ARROWS), "the hands stay the hands pass's");
});

test("a login whose second lay's re-dress lands is dressed, and the loop's pass puts on nothing more", async () => {
  redressLands = true;
  await login();
  assert.equal(lays, 2);
  assert.deepEqual(wearing(), [CUIRASS, BOOTS, GAUNTLETS]);
  assert.deepEqual([CUIRASS, BOOTS, GAUNTLETS].map(held), [1, 1, 1]);
  assert.deepEqual(equipped, []);
});

test("a login whose player is disabled when the loop's pass runs has nothing put on", async () => {
  redressLands = false;
  disabled = true;
  try {
    await login();
  } finally {
    disabled = false;
  }
  assert.deepEqual([CUIRASS, BOOTS, GAUNTLETS].map(held), [1, 1, 1]);
  assert.deepEqual(equipped, []);
  assert.deepEqual(wearing(), []);
});
