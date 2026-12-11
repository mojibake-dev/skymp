// An engine reference this game does not run, whose engine holds it in another world space or cell than its record's
// (src/view/formView.ts update, the view's gate): the gate moves it into the record's world through
// TESModPlatform.moveRefrToPosition, which does nothing while a login's load blocks it (PapyrusTESModPlatform.cpp
// MoveRefrToPosition returns on moveRefrBlocked; LoadGame.cpp sets the block before the load and lifts it 50 Papyrus
// updates after). So the gate asks again while the engine still holds the reference elsewhere, on HostService's hold's
// cadence (an ask every reaskAfterMs, maxAsks asks). The platform module is a stand-in loaded under its name; the
// reference, the engine's world for it, the record and the clock are this file's.
import { test, mock } from 'node:test';
import * as assert from 'node:assert/strict';
import type { FormView as FormViewClass } from '../src/view/formView';
import type { SpApiInteractor as SpApiInteractorClass } from '../src/services/spApiInteractor';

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

// Whiterun's gate guard (Skyrim.esm), the world space outside the walls his record stands in, and the city's world
// space a game's engine can still hold him in
const GUARD = 0xdc9e4;
const TAMRIEL = 0x3c;
const WHITERUN_CITY = 0x1a26f;

// the world space this game's engine holds the guard in, and the moves asked of it
let engineWorld = WHITERUN_CITY;
const moves: Array<{ world: number; pos: number[] }> = [];

const guard = standIn({
  getFormID: () => GUARD,
  getWorldSpace: () => ({ getFormID: () => engineWorld }),
  getParentCell: () => null,
  getPositionX: () => 21258,
  getPositionY: () => -6910,
  getPositionZ: () => -3442,
  isDead: () => false,
  is3DLoaded: () => false,
});
const worlds = new Map<number, unknown>([
  [TAMRIEL, { getFormID: () => TAMRIEL }],
  [WHITERUN_CITY, { getFormID: () => WHITERUN_CITY }],
]);

const platform = standIn({
  storage: {},
  settings: {},
  Game: { getFormEx: (id: number) => (id === GUARD ? guard : worlds.get(id) ?? null), getPlayer: () => null },
  ObjectReference: { from: (f: unknown) => f ?? null },
  Actor: { from: (f: unknown) => (f === guard ? guard : null) },
  Cell: { from: () => null },
  WorldSpace: { from: (f: unknown) => f ?? null },
  TESModPlatform: {
    moveRefrToPosition: (_refr: unknown, _cell: unknown, world: { getFormID: () => number } | null, x: number, y: number, z: number) => {
      moves.push({ world: world ? world.getFormID() : 0, pos: [x, y, z] });
    },
  },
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

// another game runs the guard (HostService.isMine false) and no hold of this game's places him
const services: Record<string, unknown> = {
  HostService: standIn({ isMine: () => false, isHeld: () => false, isReportable: () => false }),
};
(SpApiInteractor as any).controller = {
  on: () => {},
  once: () => {},
  emitter: { on: () => {}, emit: () => {} },
  lookupListener: (cls: { name: string }) => services[cls.name] ?? anything,
};

// the guard's record: at the gate outside the walls, his cell's host another game
const record = () => ({
  refrId: GUARD,
  baseId: 0xdc9e3,
  isHostedByOther: true,
  movement: { pos: [18360, -7123, -3782], rot: [0, 0, 90], worldOrCell: TAMRIEL, isWeapDrawn: false },
  numMovementChanges: 2,
});

const setup = () => {
  let now = 1_000_000;
  mock.method(Date, 'now', () => now);
  moves.length = 0;
  engineWorld = WHITERUN_CITY;
  const view: any = new FormView(GUARD);
  view.refrId = GUARD;
  // the per-frame applies after the gate are the record's values and poses, each with its own tests
  view.applyFigureMaxima = () => {};
  view.applyAll = () => {};
  view.playArrival = () => {};
  const model = record();
  const after = (ms: number) => {
    now += ms;
    view.update(model);
  };
  return { after };
};

test("a guard another game runs, whose engine here still holds him in Whiterun's city after the gate's move (a login's load dropped it), is moved again until the engine has him in the record's world", () => {
  const { after } = setup();
  after(0);
  assert.equal(moves.length, 1, 'the first move, during the load block');
  after(500);
  assert.equal(moves.length, 1, 'no second ask within the hold cadence');
  after(1000);
  assert.equal(moves.length, 2, 'asked again 1.5 s after the first');
  after(1500);
  assert.equal(moves.length, 3);
  // the block lifts: this ask lands
  engineWorld = TAMRIEL;
  after(1500);
  assert.equal(moves.length, 3, 'the engine has him in the record world: no move');
  after(5000);
  assert.equal(moves.length, 3, 'and none later');
  assert.deepEqual(moves[2], { world: TAMRIEL, pos: [18360, -7123, -3782] }, "every ask is to the record's place");
  mock.restoreAll();
});

test("a guard whose engine never takes the move is asked five times, as HostService's hold asks, and then left", () => {
  const { after } = setup();
  after(0);
  for (let i = 0; i < 10; i += 1) {
    after(1500);
  }
  assert.equal(moves.length, 5);
  mock.restoreAll();
});

test("a guard whose engine already has him in the record's world is never moved by the gate", () => {
  const { after } = setup();
  engineWorld = TAMRIEL;
  after(0);
  after(1500);
  after(1500);
  assert.equal(moves.length, 0);
  mock.restoreAll();
});
