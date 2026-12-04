// PuppetFurnitureService (ADR-063): the host's relayed report names the furniture its engine has Belethor 0x1a672
// occupy, CounterLeanMarker 0xcab88, marker 0; this game's copy of him leans by the relay (sit state 3) with no furniture
// of its own, so the next update asks the platform to store them on the copy, once.
// The platform module is a stand-in loaded under its name, as sitStateReport.test.ts loads it.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { PuppetFurnitureService as PuppetFurnitureServiceClass } from '../src/services/services/puppetFurnitureService';

const BELETHOR = 0x1a672;
const LEAN = 0xcab88;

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
const standIn = (own: Record<string | symbol, unknown>) =>
  new Proxy(own, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const platform = standIn({ storage: {} });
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
const { PuppetFurnitureService } =
  require('../src/services/services/puppetFurnitureService') as { PuppetFurnitureService: typeof PuppetFurnitureServiceClass };

const guest = (copy: { puppet: boolean; sitState: number; furniture: number }) => {
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  const emitted: Record<string, Array<(e?: unknown) => void>> = {};
  const stored: Array<[number, number, number]> = [];
  const listeners: Record<string, unknown> = {
    // the server's idx 4 names Belethor's reference in this game's world model
    // and idx 5 a server-made actor this game has no form for (no view maps 0xff000123 here)
    RemoteServer: standIn({
      getIdManager: () => ({ getId: (idx: number) => (idx === 4 ? 0 : idx === 5 ? 1 : -1) }),
      getWorldModel: () => ({ forms: [{ refrId: BELETHOR }, { refrId: 0xff000123 }] }),
    }),
  };
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => {
      (handlers[name] ??= []).push(fn);
    },
    once: () => {},
    emitter: {
      on: (name: string, fn: (e?: unknown) => void) => {
        (emitted[name] ??= []).push(fn);
      },
      emit: () => {},
    },
    lookupListener: (cls: { name: string }) => listeners[cls.name],
  };
  const belethor = standIn({
    getFormID: () => BELETHOR,
    getSitState: () => copy.sitState,
    getFurnitureReference: () => (copy.furniture ? { getFormID: () => copy.furniture } : null),
    isDead: () => false,
  });
  const sp: any = standIn({
    Actor: { from: (f: unknown) => f ?? null },
    Game: standIn({ getFormEx: (id: number) => (id === BELETHOR ? belethor : null) }),
    isPuppet: (id: number) => id === BELETHOR && copy.puppet,
    setPuppetFurniture: (id: number, furniture: number, marker: number) => {
      stored.push([id, furniture, marker]);
      return true;
    },
  });
  new PuppetFurnitureService(sp, controller);
  const send = (fields: Record<string, number>, idx = 4) =>
    (emitted['hostedActorStateMessage'] ?? []).forEach((fn) =>
      fn({ message: { t: 53, idx, health: 1, magicka: 1, stamina: 1, combatTarget: 0, package: 0, ...fields } }),
    );
  const relay = (furniture: number, marker: number, idx = 4) => send({ furniture, furnitureMarker: marker }, idx);
  // each update a check apart, past the service's few-a-second throttle
  let clock = 1_000_000;
  const update = (later = 1000) => {
    const realNow = Date.now;
    clock += later;
    Date.now = () => clock;
    try {
      (handlers['update'] ?? []).forEach((fn) => fn());
    } finally {
      Date.now = realNow;
    }
  };
  const sit = (sitState: number, furniture: number) => {
    copy.sitState = sitState;
    copy.furniture = furniture;
  };
  return { send, relay, update, stored, sit };
};

test("the host's reported furniture is stored on this game's leaning puppet copy at the next update, once", () => {
  const g = guest({ puppet: true, sitState: 3, furniture: 0 });
  g.relay(LEAN, 0);
  g.update();
  g.update();
  assert.deepEqual(g.stored, [[BELETHOR, LEAN, 0]]);
});

test('a copy already in the furniture, a standing copy, or a copy this game runs is left alone', () => {
  for (const copy of [
    { puppet: true, sitState: 3, furniture: LEAN },
    { puppet: true, sitState: 0, furniture: 0 },
    { puppet: false, sitState: 3, furniture: 0 },
  ]) {
    const g = guest(copy);
    g.relay(LEAN, 0);
    g.update();
    assert.deepEqual(g.stored, [], JSON.stringify(copy));
  }
});

test('the copy is asked once per furniture across checks, and again after it held it and lost it', () => {
  const g = guest({ puppet: true, sitState: 3, furniture: 0 });
  g.relay(LEAN, 0);
  g.update();
  g.update();
  assert.deepEqual(g.stored, [[BELETHOR, LEAN, 0]]);
  // the store landed: nothing asked; then the copy's lean played again with none
  g.sit(3, LEAN);
  g.update();
  g.sit(3, 0);
  g.update();
  assert.deepEqual(g.stored, [[BELETHOR, LEAN, 0], [BELETHOR, LEAN, 0]]);
});

test("an older sender's report keeps the host's last furniture, and a report of none forgets it", () => {
  const g = guest({ puppet: true, sitState: 3, furniture: 0 });
  g.relay(LEAN, 0);
  g.send({});
  g.update();
  assert.deepEqual(g.stored, [[BELETHOR, LEAN, 0]]);
  g.relay(0, 0xffffffff);
  g.sit(3, 0);
  g.update();
  assert.deepEqual(g.stored, [[BELETHOR, LEAN, 0]]);
});

test('a report for an actor this game has no form or no copy of stores nothing', () => {
  const g = guest({ puppet: true, sitState: 3, furniture: 0 });
  g.relay(LEAN, 0, 9);
  g.relay(LEAN, 0, 5);
  g.update();
  assert.deepEqual(g.stored, []);
});

test("an update within the check's interval reads no copy", () => {
  const g = guest({ puppet: true, sitState: 0, furniture: 0 });
  g.relay(LEAN, 0);
  g.update();
  g.sit(3, 0);
  g.update(100);
  assert.deepEqual(g.stored, []);
  g.update();
  assert.deepEqual(g.stored, [[BELETHOR, LEAN, 0]]);
});
