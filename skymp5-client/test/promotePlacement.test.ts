// The promote that ends a puppet period places the copy at the record's last sample (placesAtPromote), unless its engine
// runs an interrupt package: the owner's steal warning or the alarm the thief's game put on the copy, which the
// promote's package evaluation keeps and the placement's SetPosition and SetAngle would end (TESObjectREFR::MoveTo_Impl
// calls Actor::EndInterruptPackage). The promote's own path runs here, through PuppetService.reconcile, with the
// platform module a stand-in loaded under its name, as in test/seatedCopy.test.ts.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { PuppetService as PuppetServiceClass } from '../src/services/services/puppetService';

// Belethor (ACHR 0x1a672) in his shop (0x165b3), the record's last sample a few units under his copy
const BELETHOR = 0x1a672;
const SHOP = 0x165b3;
const SAMPLE = { pos: [154, -75, 65], rot: [0, 0, 180], worldOrCell: SHOP };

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
// the console lines the platform's printConsole takes (logLab's, which a probe reads)
const lines: string[] = [];
const platform = new Proxy(
  {},
  { get: (_t, k) => (k === 'printConsole' ? (...a: unknown[]) => lines.push(a.join(' ')) : anything) },
);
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
const { PuppetService } = require('../src/services/services/puppetService') as {
  PuppetService: typeof PuppetServiceClass;
};

const service = (interrupted: boolean) => {
  lines.length = 0;
  const placed: Array<[string, number[]]> = [];
  const withRest = (o: object) => new Proxy(o, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const belethor = withRest({
    getFormID: () => BELETHOR,
    getBaseObject: () => ({ getFormID: () => 0x13ba1 }),
    is3DLoaded: () => true,
    isDead: () => false,
    getPositionX: () => 154,
    getPositionY: () => -75,
    getPositionZ: () => 70,
    getSitState: () => 0,
    getSleepState: () => 0,
    getFurnitureReference: () => null,
    getLinkedRef: () => null,
    getCurrentScene: () => null,
    isInCombat: () => false,
    getCombatTarget: () => null,
    getWorldSpace: () => null,
    getParentCell: () => ({ getFormID: () => SHOP, isInterior: () => true, isAttached: () => true }),
    setPosition: (x: number, y: number, z: number) => placed.push(['position', [x, y, z]]),
    setAngle: (x: number, y: number, z: number) => placed.push(['angle', [x, y, z]]),
  });
  const puppets = new Set([BELETHOR]);
  const puppetCalls: Array<[number, boolean]> = [];
  const sp: any = new Proxy(
    {
      settings: { 'skymp5-client': {} },
      storage: {},
      Game: { getFormEx: (id: number) => (id === BELETHOR ? belethor : null), getPlayer: () => null },
      ObjectReference: { from: (f: unknown) => f ?? null },
      Actor: { from: (f: any) => (f && f.getSitState ? f : null) },
      Furniture: { from: () => null },
      isPuppet: (id: number) => puppets.has(id),
      setPuppet: (id: number, on: boolean) => {
        puppetCalls.push([id, on]);
        if (on) {
          puppets.add(id);
        } else {
          puppets.delete(id);
        }
        return true;
      },
      getPackageDestinationCells: () => [],
      holdsInterruptPackage: (id: number) => id === BELETHOR && interrupted,
    },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  const host = new Proxy(
    {
      isMineLocal: () => true,
      isOthersLocal: () => false,
      cellAttachedFor: () => true,
      hostsCell: () => true,
      markHosted: () => {},
    },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  const props = new Proxy({ bodyOwnedElsewhere: () => false }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const controller: any = {
    on: () => {},
    once: () => {},
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: (cls: { name: string }) => (cls.name === 'PropService' ? props : cls.name === 'HostService' ? host : anything),
  };
  const s = new PuppetService(sp, controller) as any;
  return { s, placed, puppetCalls };
};

test("Belethor's copy, promoted while its engine runs the steal warning the thief's game put on it, is left where its relay put it and promoted", () => {
  const { s, placed, puppetCalls } = service(true);
  s.reconcile(BELETHOR, true, SAMPLE);
  assert.deepEqual(placed, [], 'no SetPosition or SetAngle: either would end the warning');
  assert.deepEqual(puppetCalls, [[BELETHOR, false]], 'promoted');
  assert.ok(
    lines.some((l) => l.includes('promote 1a672: left where its relay put it: its engine runs an interrupt package')),
    'the promote line names the interrupt package as what kept it in place',
  );
});

test("Belethor's copy, promoted while it runs its own schedule's package, is placed at the record's last sample and promoted", () => {
  const { s, placed, puppetCalls } = service(false);
  s.reconcile(BELETHOR, true, SAMPLE);
  assert.deepEqual(placed, [
    ['position', [154, -75, 65]],
    ['angle', [0, 0, 180]],
  ]);
  assert.deepEqual(puppetCalls, [[BELETHOR, false]], 'promoted');
  assert.ok(lines.some((l) => l.includes('promote 1a672: placed from the last sample at (154, -75, 65) in 165b3')));
});
