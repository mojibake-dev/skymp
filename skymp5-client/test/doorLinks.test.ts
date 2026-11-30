// A granted cell's load doors are asked for their links at the grant's gate (HostService.openGate and askDoorLinks,
// src/sync/doorLinks.ts), so a resident this game hosts finds its door's link read at its first try. A door asked cold
// answers "no load door" once (ActivationService.isLoadDoor), and the walker's activation mid-swing was dropped: three
// walkers at Whiterun's door 0x1a704 stood 7.8 to 15.3 s at it. The platform module is a stand-in loaded under its
// name, as in test/wordlessRoster.test.ts.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import { doorLinkBatches } from '../src/sync/doorLinks';
import type { HostService as HostServiceClass } from '../src/services/services/hostService';

const WHITERUN_CELL = 0x95fc;
const DOOR_TYPE = 29;
// two of the cell's load doors, a server copy of a door, and an index with no reference
const DOORS = [0x1a6f4, 0x1a704, 0xff000a10, 0];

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
const platform = new Proxy({}, { get: () => anything });
const Module = require('module');
const resolve = Module._resolveFilename;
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
const { HostService } = require('../src/services/services/hostService') as {
  HostService: typeof HostServiceClass;
};

test("a cell's game-file doors are asked in batches the platform's poll takes", () => {
  assert.deepEqual(
    doorLinkBatches(DOORS.length, (i) => DOORS[i]),
    [[0x1a6f4, 0x1a704]],
  );
  assert.deepEqual(
    doorLinkBatches(5, (i) => 0x1a000 + i, 2),
    [[0x1a000, 0x1a001], [0x1a002, 0x1a003], [0x1a004]],
  );
  assert.deepEqual(
    doorLinkBatches(0, () => 0x1a6f4),
    [],
  );
});

const gate = (sp: any) => {
  const controller: any = { on: () => {}, once: () => {}, emit: () => {}, emitter: { on: () => {}, emit: () => {} }, lookupListener: () => anything };
  const host: any = new HostService(sp, controller);
  host.hosted.set(WHITERUN_CELL, 3);
  host.openGate(WHITERUN_CELL, 3);
};

test("an older platform with no link poll, or a cell the engine holds no form for, asks nothing", () => {
  const asked: number[][] = [];
  const base = {
    settings: { "skymp5-client": {} },
    storage: {},
    FormType: { Door: DOOR_TYPE, Activator: 24, MovableStatic: 36 },
    Game: { getFormEx: () => null, getPlayer: () => null },
    Cell: { from: () => null },
  };
  gate(new Proxy({ ...base }, { get: (t, k) => (k in t ? (t as any)[k] : k === "pollLinkedDoors" ? undefined : anything) }));
  gate(new Proxy({ ...base, pollLinkedDoors: (ids: number[]) => { asked.push(ids); } }, { get: (t, k) => (k in t ? (t as any)[k] : anything) }));
  assert.deepEqual(asked, []);
});

test("the grant's gate asks the links of the granted cell's doors", () => {
  const asked: number[][] = [];
  const cell = {
    getNumRefs: (kind: number) => (kind === DOOR_TYPE ? DOORS.length : 0),
    getNthRef: (i: number, kind: number) =>
      kind === DOOR_TYPE && DOORS[i] ? { getFormID: () => DOORS[i] } : null,
  };
  const sp: any = new Proxy(
    {
      settings: { 'skymp5-client': {} },
      storage: {},
      FormType: { Door: DOOR_TYPE, Activator: 24, MovableStatic: 36 },
      Game: {
        getFormEx: (id: number) => (id === WHITERUN_CELL ? cell : null),
        getPlayer: () => null,
      },
      Cell: { from: (f: unknown) => (f === cell ? cell : null) },
      pollLinkedDoors: (ids: number[]) => {
        asked.push(ids);
      },
    },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  const controller: any = {
    on: () => {},
    once: () => {},
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: () => anything,
  };
  const host: any = new HostService(sp, controller);
  host.hosted.set(WHITERUN_CELL, 3);
  host.openGate(WHITERUN_CELL, 3);
  assert.deepEqual(asked, [[0x1a6f4, 0x1a704]]);
});
