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
    RemoteServer: standIn({
      getIdManager: () => ({ getId: (idx: number) => (idx === 4 ? 0 : -1) }),
      getWorldModel: () => ({ forms: [{ refrId: BELETHOR }] }),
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
  const relay = (furniture: number, marker: number) =>
    (emitted['hostedActorStateMessage'] ?? []).forEach((fn) =>
      fn({ message: { t: 53, idx: 4, health: 1, magicka: 1, stamina: 1, combatTarget: 0, package: 0, furniture, furnitureMarker: marker } }),
    );
  const update = () => (handlers['update'] ?? []).forEach((fn) => fn());
  return { relay, update, stored };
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
