// Another player's figure is dressed before it is shown. FormView places it with placeAtMe, disabled, and SpawnProcess
// (src/view/spawnProcess.ts) moves it, dresses it, enables it, and resurrects it only when the dress was not laid.
// Papyrus Actor.Resurrect resets the whole inventory (Actor::Resurrect 37321's inventory reset with its flag set),
// which would throw a dress laid before it away. The dress is the platform's setInventory alone (sync/equipment.ts
// dressBeforeEnable), refused for a dead copy: its adds queue for the game thread, which drains after the JS tick
// (skyrim_platform main.cpp OnUpdate), so the enable waits for the next update. The figure's first dress of the same
// equipment then lays what the spawn's left out and strips nothing (applyEquipment). The platform module is a
// stand-in loaded under its name, as in test/serverCopies.test.ts; the figure, the engine's calls on it and the
// update ticks are this file's.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { SpawnProcess as SpawnProcessClass } from '../src/view/spawnProcess';
import type * as EquipmentModule from '../src/sync/equipment';
import type { Equipment } from '../src/sync/equipment';

const anything: any = new Proxy(
  function () {
    return anything;
  },
  {
    get: (_t, k) =>
      k === 'then' ? undefined : k === Symbol.toPrimitive ? () => 0 : anything,
    apply: () => anything,
    construct: () => anything,
  },
);

// another player's figure as this game's view places it, a runtime id
const FIGURE = 0xff000c01;
const CUIRASS = 0x12e46;
const BOOTS = 0x12e4b;
// a tempered helmet: a worn row with lasting extras, laid by addItemEx
const HELMET = 0x12e4d;

// what the engine was asked, in order
const calls: string[] = [];
let dead = false;
const figure: any = new Proxy(
  {
    getFormID: () => FIGURE,
    isDead: () => dead,
    isDeleted: () => false,
    isDisabled: () => false,
    setPosition: () => {
      calls.push('setPosition');
      return Promise.resolve();
    },
    enable: () => {
      calls.push('enable');
      return Promise.resolve();
    },
    resurrect: () => {
      calls.push('resurrect');
      return Promise.resolve();
    },
    removeAllItems: () => {
      calls.push('removeAllItems');
    },
    unequipAll: () => {
      calls.push('unequipAll');
    },
    queueNiNodeUpdate: () => {
      calls.push('queueNiNodeUpdate');
    },
  },
  { get: (t, k) => (k in t ? (t as any)[k] : anything) },
);

// the update ticks: once-callbacks run at the next tick
let onceUpdate: Array<() => void> = [];
const flush = async () => {
  for (let i = 0; i < 10; ++i) {
    await Promise.resolve();
  }
};
const tick = async () => {
  await flush();
  const updates = onceUpdate;
  onceUpdate = [];
  updates.forEach((fn) => fn());
  await flush();
};

// the hands' rows: a bow (a WEAP, FormType 41, its record's ETYP BothHands), its arrows (an AMMO, 42), a sword and
// a shield (an ARMO, 26) in the left hand
const BOW = 0x13985;
const ARROWS = 0x1397d;
const SWORD = 0x12eb7;
const SHIELD = 0x12eb6;
const typeOf = new Map<number, number>([[BOW, 41], [ARROWS, 42], [SWORD, 41]]);
const forms = new Map<number, unknown>(
  [CUIRASS, BOOTS, HELMET, BOW, ARROWS, SWORD, SHIELD].map((id) => [
    id,
    { getFormID: () => id, getType: () => typeOf.get(id) ?? 26, getName: () => '' },
  ]),
);
const platform = new Proxy(
  {
    storage: {},
    settings: { 'skymp5-client': {} },
    setServerMirror: () => {},
    Game: { getFormEx: (id: number) => (id === FIGURE ? figure : forms.get(id) ?? null) },
    // classes, as addItemExEntry's instanceof reads them
    ObjectReference: Object.assign(function ObjectReference() {}, {
      from: (f: unknown) => (f === figure ? figure : null),
    }),
    Form: function Form() {},
    Actor: { from: (f: unknown) => (f === figure ? figure : null) },
    Ammo: { from: () => null },
    // the made-form natives: the creator has not answered yet
    readCreatedForm: () => null,
    createdFormTemplate: () => 0,
    createCreatedForm: () => 0,
    setInventory: (formId: number, inv: { entries: Array<{ baseId: number }> }) => {
      calls.push(`setInventory ${formId.toString(16)} ${inv.entries.map((e) => e.baseId.toString(16)).join(',')}`);
    },
    TESModPlatform: {
      pushWornState: () => {},
      addItemEx: (_refr: unknown, f: { getFormID: () => number }) => {
        calls.push(`addItemEx ${f.getFormID().toString(16)}`);
      },
    },
    Utility: { wait: () => new Promise<void>(() => {}) },
    once: (name: string, fn: () => void) => {
      if (name === 'update') {
        onceUpdate.push(fn);
      }
      return anything;
    },
    on: () => anything,
    printConsole: () => {},
  },
  { get: (t, k) => (k in t ? (t as any)[k] : anything) },
);

const Module = require('module');
const resolve = Module._resolveFilename;
// the platform under both names the client's modules import it by
const PLATFORM_NAMES = ['skyrimPlatform', '@skyrim-platform/skyrim-platform'];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request)
    ? 'skyrimPlatform'
    : resolve.call(this, request, ...rest);
};
require.cache['skyrimPlatform'] = {
  id: 'skyrimPlatform',
  filename: 'skyrimPlatform',
  loaded: true,
  exports: platform,
} as any;
const { SpawnProcess } = require('../src/view/spawnProcess') as {
  SpawnProcess: typeof SpawnProcessClass;
};
const equipment = require('../src/sync/equipment') as typeof EquipmentModule;

// the spawn with a dress, as FormView hands it for a player's figure; the dress is this file's, refusing a dead copy
// as the real one does
const spawn = (isCurrent: () => boolean = () => true) => {
  const done: string[] = [];
  const Spawn = SpawnProcess as any;
  new Spawn(
    null,
    [0, 0, 0],
    FIGURE,
    () => {
      done.push('done');
    },
    isCurrent,
    () => {
      calls.push('dress');
      return !dead;
    },
  );
  return done;
};

test('a live figure is dressed before its enable, which waits an update for the adds, and is never resurrected', async () => {
  calls.length = 0;
  dead = false;
  const done = spawn();
  await tick();
  // the dress is laid, its adds drain after this tick, and the enable comes at the next update
  await tick();
  await tick();
  assert.deepEqual([...calls], ['setPosition', 'dress', 'enable']);
  assert.deepEqual([...done], ['done']);
});

test("a dead copy's dress is refused: it is enabled at once and resurrected, and its view dresses it after", async () => {
  calls.length = 0;
  dead = true;
  const done = spawn();
  await tick();
  assert.deepEqual([...calls], ['setPosition', 'dress', 'enable', 'resurrect']);
  assert.deepEqual([...done], ['done']);
  dead = false;
});

test('a spawn its view let go before the dress never dresses or enables the copy', async () => {
  calls.length = 0;
  let current = true;
  const done = spawn(() => current);
  current = false;
  await tick();
  await tick();
  assert.deepEqual([...calls], ['setPosition']);
  assert.deepEqual([...done], []);
});

test("an NPC copy's spawn, handed no dress, enables and resurrects as before", async () => {
  calls.length = 0;
  const done: string[] = [];
  new SpawnProcess(null, [0, 0, 0], FIGURE, () => done.push('done'), () => true);
  await tick();
  await tick();
  assert.deepEqual([...calls], ['setPosition', 'enable', 'resurrect']);
  assert.deepEqual([...done], ['done']);
});

// the record's worn list: two plain pieces and a tempered helmet, and an unworn potion a figure never carries
const worn: Equipment = {
  inv: {
    entries: [
      { baseId: CUIRASS, count: 1, worn: true },
      { baseId: BOOTS, count: 1, worn: true },
      { baseId: HELMET, count: 1, worn: true, health: 1.2 },
      { baseId: 0x39be5, count: 3 },
    ],
  },
  numChanges: 4,
};
const fullDress = [
  'removeAllItems',
  'unequipAll',
  'removeAllItems',
  `setInventory ${FIGURE.toString(16)} ${CUIRASS.toString(16)},${BOOTS.toString(16)}`,
  `addItemEx ${HELMET.toString(16)}`,
];
const dressBeforeEnable = (ac: unknown, eq: Equipment): boolean => {
  const dress = (equipment as any).dressBeforeEnable;
  assert.equal(typeof dress, 'function');
  return dress(ac, eq);
};
const dressed = () => [...calls].filter((c) => c !== 'queueNiNodeUpdate');

test("the dress before the enable lays the plain worn rows through setInventory alone: no strip, whose UnequipAll reads the disabled figure's absent process", () => {
  calls.length = 0;
  assert.equal(dressBeforeEnable(figure, worn), true);
  assert.deepEqual([...calls], [`setInventory ${FIGURE.toString(16)} ${CUIRASS.toString(16)},${BOOTS.toString(16)}`]);
  // the mark it leaves is the figure's first dress's to take
  equipment.applyEquipment(figure, worn);
});

test("the figure's first dress of the same equipment lays only the rows the spawn's left out and strips nothing; a later one strips and lays all", () => {
  dressBeforeEnable(figure, worn);
  calls.length = 0;
  assert.equal(equipment.applyEquipment(figure, worn), true);
  assert.deepEqual(dressed(), [`addItemEx ${HELMET.toString(16)}`]);

  calls.length = 0;
  assert.equal(equipment.applyEquipment(figure, worn), true);
  assert.deepEqual(dressed(), fullDress);
});

// a figure with its bow out: the bow worn, its arrows in the quiver
const archer: Equipment = {
  inv: {
    entries: [
      { baseId: CUIRASS, count: 1, worn: true },
      { baseId: BOW, count: 1, worn: true },
      { baseId: ARROWS, count: 12, worn: true },
    ],
  },
  numChanges: 7,
};
// a figure with a sword in the right hand and a shield in the left
const guard: Equipment = {
  inv: {
    entries: [
      { baseId: CUIRASS, count: 1, worn: true },
      { baseId: SWORD, count: 1, worn: true },
      { baseId: SHIELD, count: 1, wornLeft: true },
    ],
  },
  numChanges: 9,
};

test("the dress before the enable leaves the hands and the bow's arrows to the figure's first dress, which lays the bow and then its arrows: arrows equipped before their bow fill the right hand's slot it cannot nock from", () => {
  calls.length = 0;
  assert.equal(dressBeforeEnable(figure, archer), true);
  assert.deepEqual([...calls], [`setInventory ${FIGURE.toString(16)} ${CUIRASS.toString(16)}`]);
  calls.length = 0;
  assert.equal(equipment.applyEquipment(figure, archer), true);
  assert.deepEqual(dressed(), [`setInventory ${FIGURE.toString(16)} ${BOW.toString(16)},${ARROWS.toString(16)}`]);
});

test("the figure's first dress lays both hands the spawn's dress left out, the right hand's weapon and the left hand's row", () => {
  calls.length = 0;
  assert.equal(dressBeforeEnable(figure, guard), true);
  assert.deepEqual([...calls], [`setInventory ${FIGURE.toString(16)} ${CUIRASS.toString(16)}`]);
  calls.length = 0;
  assert.equal(equipment.applyEquipment(figure, guard), true);
  assert.deepEqual(dressed(), [`setInventory ${FIGURE.toString(16)} ${SWORD.toString(16)},${SHIELD.toString(16)}`]);
});

test('an equipment changed after the spawn dressed the figure is laid whole by its first dress', () => {
  dressBeforeEnable(figure, worn);
  calls.length = 0;
  assert.equal(equipment.applyEquipment(figure, { ...worn, numChanges: worn.numChanges + 1 }), true);
  assert.deepEqual(dressed(), fullDress);
});

test('a dead copy, and a worn row whose made form is not made yet, are refused the dress before the enable: nothing is laid', () => {
  calls.length = 0;
  dead = true;
  assert.equal(dressBeforeEnable(figure, worn), false);
  dead = false;
  const enchanted: Equipment = {
    inv: { entries: [{ baseId: CUIRASS, count: 1, worn: true, createdEnchantment: { kind: 1, effects: [] } }] },
    numChanges: 7,
  };
  assert.equal(dressBeforeEnable(figure, enchanted), false);
  assert.deepEqual([...calls], []);
});
