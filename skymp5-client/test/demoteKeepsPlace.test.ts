// An NPC this game hosted, after the hosting moves to another game or ends (src/view/formView.ts applyAll): while this
// game hosted it, its own engine placed it, and the record this game carries is the one from before the hosting (a host
// never hears its own reports). So once the hosting ends, the record is kept off the actor until it changes, as after a
// hold (src/sync/bodyPlace.ts recordAfterHand), and the actor stays where this game's engine last walked it. The
// platform module is a stand-in loaded under its name; the reference, the record and the clock's times are this file's.
import { test, mock } from 'node:test';
import * as assert from 'node:assert/strict';
import type { FormView as FormViewClass } from '../src/view/formView';
import type { SpApiInteractor as SpApiInteractorClass } from '../src/services/spApiInteractor';
import type * as MovementApplyModule from '../src/sync/movementApply';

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

// a caravan leader's placed reference and base, in the world space it walks
const RISAAD = 0x74340;
const RISAAD_BASE = 0x1b1db;
const WORLD = 0x3c;

const platform = standIn({
  storage: {},
  settings: {},
  Actor: { from: (f: unknown) => f ?? null },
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
const movementApply = require('../src/sync/movementApply') as typeof MovementApplyModule;

// whether this game hosts the actor now (HostService.isMine), which each test moves
let hostedHere = true;
const services: Record<string, unknown> = {
  PropService: standIn({ placesIt: () => false, liveBodyPlaced: () => ({ held: false, streaming: false, followedLive: false }) }),
  HostService: standIn({ isMine: () => hostedHere, isHeld: () => false, isReportable: () => hostedHere }),
};
(SpApiInteractor as any).controller = {
  on: () => {},
  once: () => {},
  emitter: { on: () => {}, emit: () => {} },
  lookupListener: (cls: { name: string }) => services[cls.name] ?? anything,
};

// the reference the view applies to, an actor with its 3D not loaded
const actor = standIn({ getFormID: () => RISAAD, is3DLoaded: () => false, getBaseObject: () => null, isDead: () => false });
// the record this game holds: where Ri'saad stood before this game took him, its change count as it was then
const record = () => ({
  baseId: RISAAD_BASE,
  movement: { pos: [16193, -8895, -4616], rot: [0, 0, 0], worldOrCell: WORLD, isWeapDrawn: false },
  numMovementChanges: 5,
});

const setup = () => {
  let now = 1_000_000;
  mock.method(Date, 'now', () => now);
  const moves = mock.method(movementApply, 'applyMovement', () => {});
  const view: any = new FormView(RISAAD);
  view.refrId = RISAAD;
  const model = record();
  const frame = () => {
    now += 2100;
    view.applyAll(actor, model, actor);
  };
  return { model, frame, moves: () => moves.mock.callCount() };
};

test("an NPC this game hosted keeps its place once the hosting ends, while its record is the one from before the hosting", () => {
  hostedHere = true;
  const { frame, moves } = setup();
  frame();
  frame();
  assert.equal(moves(), 0);
  hostedHere = false;
  frame();
  frame();
  assert.equal(moves(), 0);
  mock.restoreAll();
});

test("the next game's report of it moves it by its record again", () => {
  hostedHere = true;
  const { model, frame, moves } = setup();
  frame();
  hostedHere = false;
  frame();
  model.numMovementChanges = 6;
  frame();
  assert.equal(moves(), 1);
  mock.restoreAll();
});

test("an NPC this game never hosted takes its record as before, the unchanged record re-applied", () => {
  hostedHere = false;
  const { frame, moves } = setup();
  frame();
  frame();
  assert.equal(moves(), 2);
  mock.restoreAll();
});
