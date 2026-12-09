// A far view's movement clock through FormView's apply (src/view/formView.ts applyAll): a view farther than nearUnits
// from this player applies its record's movement at the far rate, its clock set through appliedClock
// (src/sync/frameCost.ts), so a view's first apply counts from earlier by its id's share of the far rate and a later
// apply from its own time. The platform module is a stand-in loaded under its name; the reference, the record and the
// clock's times are this file's.
import { test, mock } from 'node:test';
import * as assert from 'node:assert/strict';
import type { FormView as FormViewClass } from '../src/view/formView';
import type { SpApiInteractor as SpApiInteractorClass } from '../src/services/spApiInteractor';
import type * as FrameCostModule from '../src/sync/frameCost';

// every property of the stand-in a function that returns the stand-in, so module-level reads load and a call made
// through it does nothing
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
const standIn = (own: Record<string, unknown>): any =>
  new Proxy(own, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

// a prop the server's record moves, two views made in one frame, the world space they stand in
const PROP = 0x1a600;
const OTHER_PROP = 0x1a607;
const WORLD = 0x3c;

const platform = standIn({
  storage: {},
  settings: {},
  Actor: { from: () => null },
  ObjectReference: { from: (f: unknown) => f ?? null },
  Ui: { isMenuOpen: () => false },
  once: () => {},
  on: () => {},
});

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
const { FormView } = require('../src/view/formView') as {
  FormView: typeof FormViewClass;
};
const { SpApiInteractor } = require('../src/services/spApiInteractor') as {
  SpApiInteractor: typeof SpApiInteractorClass;
};
const { farPhaseMs } = require('../src/sync/frameCost') as typeof FrameCostModule;

// the prop service the apply asks: no prop it tracks or holds, so the record moves it
const services: Record<string, unknown> = {
  PropService: standIn({ placesIt: () => false, liveBodyPlaced: () => ({ held: false, streaming: false, followedLive: false }) }),
};
(SpApiInteractor as any).controller = {
  on: () => {},
  once: () => {},
  emitter: { on: () => {}, emit: () => {} },
  lookupListener: (cls: { name: string }) => services[cls.name] ?? anything,
};

// the reference the view applies to, its 3D not loaded
const ref = (id: number) => standIn({ getFormID: () => id, is3DLoaded: () => false, getBaseObject: () => null });
// the record's movement, far from this player, its change count unchanged after the first
const model = { movement: { pos: [90000, 90000, 0], rot: [0, 0, 0], worldOrCell: WORLD }, numMovementChanges: 1 };

test("a far view's first apply sets its clock earlier by its id's share of the far rate, and a later apply sets it to its own time", () => {
  let now = 1_000_000;
  mock.method(Date, 'now', () => now);
  const views = [PROP, OTHER_PROP].map((id) => {
    const view: any = new FormView(id);
    // the reference the view is bound to, as update's bind sets it
    view.refrId = id;
    view.applyAll(ref(id), model, null);
    return view;
  });
  assert.equal(views[0].movState.lastApply, now - farPhaseMs(PROP, 500));
  assert.equal(views[1].movState.lastApply, now - farPhaseMs(OTHER_PROP, 500));
  assert.notEqual(views[0].movState.lastApply, views[1].movState.lastApply);

  // the next apply comes once its clock is the far rate old, and counts from its own time
  const first = views[0].movState.lastApply;
  now = first + 499;
  views[0].applyAll(ref(PROP), model, null);
  assert.equal(views[0].movState.lastApply, first);
  now = first + 500;
  views[0].applyAll(ref(PROP), model, null);
  assert.equal(views[0].movState.lastApply, now);
  mock.restoreAll();
});
