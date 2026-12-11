// An engine reference this game does not run, whose engine holds it in another world space or cell than its record's
// (src/view/formView.ts update, the view's gate): the gate never moves it into the record's world itself. It sends the
// server where its engine holds the reference (HostService.sightCopy, one ActorSightings entry), and the server's
// sighting rules decide (PartOne::OnActorSighting): the copy goes to a record another game runs, the record comes to
// the engine's spot in a cell this game hosts, or the sighting waits for that cell's grant. The server's move is
// TESModPlatform.moveRefrToPosition too, which does nothing while a login's load blocks it (PapyrusTESModPlatform.cpp
// MoveRefrToPosition returns on moveRefrBlocked; LoadGame.cpp sets the block before the load and lifts it 50 Papyrus
// updates after), so the gate sights again while the engine still holds the reference elsewhere, on HostService's
// hold's cadence (an ask every reaskAfterMs, maxAsks asks), then once a minute. A copy this game was just promoted to
// run is the gate's own to move. The platform module is a stand-in loaded under its name; the reference, the engine's
// world for it, the record and the clock are this file's.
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

// whether this game runs the guard (HostService.isMine), false unless a test promotes him; no hold of this game's
// places him; the copies the gate sighted to the server, by id
let mine = false;
const sighted: number[] = [];
const services: Record<string, unknown> = {
  HostService: standIn({
    isMine: () => mine,
    isHeld: () => false,
    isReportable: () => false,
    sightCopy: (refr: { getFormID: () => number }) => {
      sighted.push(refr.getFormID());
      return true;
    },
  }),
};
(SpApiInteractor as any).controller = {
  on: () => {},
  once: () => {},
  emitter: { on: () => {}, emit: () => {} },
  lookupListener: (cls: { name: string }) => services[cls.name] ?? anything,
};

// the guard's record: at the gate outside the walls, his cell's host another game, unless a test places it
const record = (at: { pos: number[]; worldOrCell: number } = { pos: [18360, -7123, -3782], worldOrCell: TAMRIEL }) => ({
  refrId: GUARD,
  baseId: 0xdc9e3,
  isHostedByOther: true,
  movement: { pos: at.pos, rot: [0, 0, 90], worldOrCell: at.worldOrCell, isWeapDrawn: false },
  numMovementChanges: 2,
});

const setup = (at?: { pos: number[]; worldOrCell: number }) => {
  let now = 1_000_000;
  mock.method(Date, 'now', () => now);
  moves.length = 0;
  sighted.length = 0;
  mine = false;
  engineWorld = WHITERUN_CITY;
  const view: any = new FormView(GUARD);
  view.refrId = GUARD;
  // the per-frame applies after the gate are the record's values and poses, each with its own tests
  view.applyFigureMaxima = () => {};
  view.applyAll = () => {};
  view.playArrival = () => {};
  const model = record(at);
  const after = (ms: number) => {
    now += ms;
    view.update(model);
  };
  return { after, model };
};

test("Whiterun's gate guard, whose record the server serves in the city's world while this engine has him at his post outside, is never moved into the city by the gate: where this engine has him goes to the server as one sighting", () => {
  const { after } = setup({ pos: [25882, 1921, -1746], worldOrCell: WHITERUN_CITY });
  engineWorld = TAMRIEL;
  after(0);
  assert.equal(moves.length, 0, 'no move into the city');
  assert.deepEqual(sighted, [GUARD], 'one sighting of the guard');
  after(500);
  assert.equal(sighted.length, 1, 'no second sighting within the hold cadence');
  assert.equal(moves.length, 0);
  mock.restoreAll();
});

test("a guard another game runs, whose engine here holds him in Whiterun's city while his record stands outside, is sighted to the server again on the hold's cadence until the engine has him in the record's world, and never moved by the gate", () => {
  const { after } = setup();
  after(0);
  assert.equal(sighted.length, 1, 'the first sighting, during the load block');
  after(500);
  assert.equal(sighted.length, 1, 'no second sighting within the hold cadence');
  after(1000);
  assert.equal(sighted.length, 2, 'sighted again 1.5 s after the first');
  after(1500);
  assert.equal(sighted.length, 3);
  // the server's move lands: the engine has him in the record's world
  engineWorld = TAMRIEL;
  after(1500);
  assert.equal(sighted.length, 3, 'the engine has him in the record world: no sighting');
  after(5000);
  assert.equal(sighted.length, 3, 'and none later');
  assert.ok(sighted.every((id) => id === GUARD), "every sighting is the guard's");
  assert.equal(moves.length, 0, 'the gate moves nothing');
  mock.restoreAll();
});

test("a guard whose engine never takes the server's move is sighted five times, as HostService's hold asks", () => {
  const { after } = setup();
  after(0);
  for (let i = 0; i < 10; i += 1) {
    after(1500);
  }
  assert.equal(sighted.length, 5);
  assert.equal(moves.length, 0);
  mock.restoreAll();
});

test("a guard his engine still holds in another world after the five sightings is sighted again a minute after the fifth, and each minute after", () => {
  const { after } = setup();
  after(0);
  for (let i = 0; i < 4; i += 1) {
    after(1500);
  }
  assert.equal(sighted.length, 5, 'the five, 1.5 s apart');
  after(59_999);
  assert.equal(sighted.length, 5, 'none within the minute');
  after(1);
  assert.equal(sighted.length, 6, 'a minute after the fifth');
  after(1500);
  assert.equal(sighted.length, 6, 'one a minute after the five');
  after(58_500);
  assert.equal(sighted.length, 7);
  assert.equal(moves.length, 0);
  mock.restoreAll();
});

test("a guard whose engine already has him in the record's world is never moved or sighted by the gate", () => {
  const { after } = setup();
  engineWorld = TAMRIEL;
  after(0);
  after(1500);
  after(1500);
  assert.equal(moves.length, 0);
  assert.equal(sighted.length, 0);
  mock.restoreAll();
});

test("a copy this game was just promoted to run, its engine holding it in another world than the record, is moved into the record's world by the gate itself and never sighted", () => {
  const { after, model } = setup();
  mine = true;
  model.isHostedByOther = false;
  after(0);
  assert.deepEqual(moves, [{ world: TAMRIEL, pos: [18360, -7123, -3782] }], "one move, to the record's place");
  assert.equal(sighted.length, 0);
  // this game's engine leads after the promotion
  after(1500);
  after(1500);
  assert.equal(moves.length, 1);
  assert.equal(sighted.length, 0);
  mock.restoreAll();
});
