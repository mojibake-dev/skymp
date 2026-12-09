// A prop's motion type is set by PropService (src/services/services/propService.ts: flip and tick's first decision)
// only over a motion the service asked itself (ADR-063). A game-file reference whose motion the service never asked
// holds its own engine's, a script's pin among them (WeaponRackActivateSCRIPT.PlaceItem keeps a racked weapon
// Keyframed on its pivot): the host's take-over leaves it, so the weapon stays on its rack. A body the service set
// Keyframed itself (a follower of another seat's stream, a placement's translate) and a copy this client spawned
// Keyframed (a runtime id) are still set Dynamic. The platform module is a stand-in loaded under its name, as in
// test/knockKept.test.ts; the reference's motion sets are this file's.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { PropService as PropServiceClass } from '../src/services/services/propService';

// a racked weapon, a game-file reference (its local id is its server id), and a copy this client spawned
const RACKED = 0x35514;
const SPAWNED = 0xff000123;
const CELL = 0x9731;
const DYNAMIC = 1;
const KEYFRAMED = 4;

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
const platform = new Proxy(
  { storage: {} },
  { get: (t, k) => (k in t ? (t as any)[k] : anything) },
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
const { PropService } = require('../src/services/services/propService') as {
  PropService: typeof PropServiceClass;
};

const MY_ID = 7;
const NOW = 1_000_000;

// the reference: every motion set it receives, as [type, wake]
const referenceOf = (sets: Array<[number, boolean]>) =>
  new Proxy(
    {
      is3DLoaded: () => true,
      setMotionType: (type: number, wake: boolean) => {
        sets.push([type, wake]);
        return Promise.resolve();
      },
    },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );

const service = (refr: unknown) => {
  const controller: any = {
    on: () => {},
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: () => anything,
  };
  const s: any = new PropService(anything, controller);
  s.myId = () => MY_ID;
  s.enabled = () => true;
  // this seat hosts the cell, so it simulates the prop
  s.ownerOf = () => MY_ID;
  s.refOf = () => refr;
  s.stream = () => {};
  s.follow = () => {};
  return s;
};

// a prop tracked in place long enough to be past its grace, placed and its 3D loaded
const propOf = (localId: number, motionAsked: number | undefined, simulating: boolean) => {
  const prop = (PropService as any).newProp(localId, localId, -1, CELL, 200, NOW - 60_000, false, 0);
  prop.placed = true;
  prop.loaded3D = true;
  prop.motionAsked = motionAsked;
  prop.simulating = simulating;
  return prop;
};

test("a weapon its rack's script pinned stays Keyframed through the host's take-over", () => {
  const sets: Array<[number, boolean]> = [];
  const refr = referenceOf(sets);
  const s = service(refr);
  s.flip(propOf(RACKED, undefined, false), refr, true, false, NOW);
  assert.deepEqual(sets, []);
});

test("a weapon its rack's script pinned stays Keyframed at the host's first motion decision", () => {
  const sets: Array<[number, boolean]> = [];
  const refr = referenceOf(sets);
  const s = service(refr);
  const prop = propOf(RACKED, undefined, true);
  s.tick(prop, NOW, MY_ID, new Map());
  s.tick(prop, NOW + 100, MY_ID, new Map());
  assert.deepEqual(sets, []);
});

test("a follower's Keyframed body is still set Dynamic at the host's take-over", () => {
  const sets: Array<[number, boolean]> = [];
  const refr = referenceOf(sets);
  const s = service(refr);
  s.flip(propOf(RACKED, KEYFRAMED, false), refr, true, false, NOW);
  assert.deepEqual(sets, [[DYNAMIC, true]]);
});

test("a body the service placed Keyframed is still decided again at its landing", () => {
  const sets: Array<[number, boolean]> = [];
  const refr = referenceOf(sets);
  const s = service(refr);
  const prop = propOf(RACKED, KEYFRAMED, true);
  prop.landsAt = NOW - 60_000;
  s.tick(prop, NOW, MY_ID, new Map());
  assert.deepEqual(sets, [[DYNAMIC, true]]);
});

test('a copy this client spawned Keyframed is still set Dynamic at the take-over', () => {
  const sets: Array<[number, boolean]> = [];
  const refr = referenceOf(sets);
  const s = service(refr);
  s.flip(propOf(SPAWNED, undefined, false), refr, true, false, NOW);
  assert.deepEqual(sets, [[DYNAMIC, true]]);
});

// the engine's own grab state as readHolds reads it once an update (Game.getPlayerGrabbedRef): a reference held, or none
const withGrab = (s: any, held: number) => {
  s.sp = new Proxy(
    {
      Game: { getPlayerGrabbedRef: () => (held ? { getFormID: () => held } : null) },
      Actor: { from: () => null },
    },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  s.claim = () => {};
};

// a racked weapon tracked in place, its motion its engine's own
const trackedRacked = (s: any) => {
  const prop = propOf(RACKED, undefined, false);
  prop.engineMotion = true;
  s.props.set(prop.refr, prop);
  s.byLocal.set(prop.localId, prop.refr);
  return prop;
};

test("a grab the engine refuses on a racked weapon (no held reference) never wakes it", () => {
  const sets: Array<[number, boolean]> = [];
  const refr = referenceOf(sets);
  const s = service(refr);
  trackedRacked(s);
  withGrab(s, 0);
  s.readHolds(NOW);
  assert.deepEqual(sets, []);
});

test("a body the engine's own grab holds is woken for the hand", () => {
  const sets: Array<[number, boolean]> = [];
  const refr = referenceOf(sets);
  const s = service(refr);
  const prop = trackedRacked(s);
  withGrab(s, RACKED);
  s.readHolds(NOW);
  assert.equal(prop.held, true);
  assert.deepEqual(sets, [[DYNAMIC, true]]);
});
