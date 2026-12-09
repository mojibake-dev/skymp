// An actor's Aggression on the copies a view places and on the game-file actors it binds, through FormView's update
// (src/view/formView.ts): a server-made copy is placed by placeAtMe of its record's base and keeps that base's
// aggression, whatever its race; a game-file actor binds as itself and keeps its engine's value, which its own scripts
// set on the game that simulates it (ADR-045). The platform module is a stand-in loaded under its name; the bases, the
// references placeAtMe and the bind hand the view, and the actor value writes recorded, are this file's.
import { test } from 'node:test';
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

// the platform's FormType.NPC: a const enum of its index.d.ts, inlined where the view compares it
const NPC = 43;
// the world space the records stand in
const WORLD = 0x3c;
// a conjured familiar's base, its race the wolf race
const FAMILIAR = 0x640b5;
const WOLF_RACE = 0x1320a;
// the server's copy of the familiar, a runtime id
const FAMILIAR_COPY = 0xff000991;
// a draugr from the game files and its base, the draugr race
const DRAUGR = 0x380b9;
const DRAUGR_BASE = 0x567cb;
const DRAUGR_RACE = 0xd53;

// the actor value writes made on the actors here, in order
const writes: string[] = [];
// the bases placeAtMe was asked for
const placed: number[] = [];

const actor = (id: number, base: number, race: number) => ({
  getFormID: () => id,
  getBaseObject: () => bases.get(base),
  getRace: () => ({ getFormID: () => race }),
  setActorValue: (name: string, value: number) => {
    writes.push(`${id.toString(16)} ${name} ${value}`);
  },
  // the spawn's chain stops at its first step: the promise never settles
  setPosition: () => new Promise<void>(() => {}),
});
const bases = new Map<number, unknown>([
  [FAMILIAR, { getFormID: () => FAMILIAR, getType: () => NPC }],
  [DRAUGR_BASE, { getFormID: () => DRAUGR_BASE, getType: () => NPC }],
]);
const familiarCopy = actor(FAMILIAR_COPY, FAMILIAR, WOLF_RACE);
const draugr = actor(DRAUGR, DRAUGR_BASE, DRAUGR_RACE);
const refs = new Map<number, unknown>([
  [FAMILIAR_COPY, familiarCopy],
  [DRAUGR, draugr],
]);
const player = {
  getFormID: () => 0x14,
  placeAtMe: (base: { getFormID: () => number }) => {
    placed.push(base.getFormID());
    return base.getFormID() === FAMILIAR ? familiarCopy : null;
  },
};

const platform = new Proxy(
  {
    storage: {},
    FormType: { NPC },
    Game: {
      getFormEx: (id: number) => refs.get(id) ?? bases.get(id) ?? null,
      getPlayer: () => player,
    },
    Actor: { from: (f: unknown) => ([...refs.values()].includes(f) ? f : null) },
    ObjectReference: { from: (f: unknown) => f ?? null },
    setServerMirror: () => {},
    once: () => {},
    on: () => {},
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
const { FormView } = require('../src/view/formView') as {
  FormView: typeof FormViewClass;
};
const { SpApiInteractor } = require('../src/services/spApiInteractor') as {
  SpApiInteractor: typeof SpApiInteractorClass;
};

// the services the view asks: no fate held for a copy (the engine's own roll), the cleaner's protection, the
// neighbor update
const services: Record<string, unknown> = {
  ActorFateService: { fateForCopy: () => undefined },
  WorldCleanerService: { modWcProtection: () => {}, getWcProtection: () => 0 },
  GamemodeUpdateService: { updateNeighbor: () => {} },
};
(SpApiInteractor as any).controller = {
  on: () => {},
  once: () => {},
  emitter: { on: () => {}, emit: () => {} },
  lookupListener: (cls: { name: string }) => services[cls.name] ?? anything,
};

// the record's place, all the view reads of it before a spawn or a bind
const movement = { pos: [100, 200, 300], rot: [0, 0, 90], worldOrCell: WORLD };

test("a server-made copy of a conjured familiar keeps its record's aggression: its spawn writes no Aggression", () => {
  writes.length = 0;
  placed.length = 0;
  const view: any = new FormView(FAMILIAR_COPY);
  view.update({ refrId: FAMILIAR_COPY, baseId: FAMILIAR, movement });
  assert.deepEqual(placed, [FAMILIAR]);
  assert.equal(view.getLocalRefrId(), FAMILIAR_COPY);
  assert.deepEqual(writes, []);
});

test('a draugr from the game files binds as itself: the view places no copy and writes no Aggression', () => {
  writes.length = 0;
  placed.length = 0;
  const view: any = new FormView(DRAUGR);
  // the per-frame applies after the bind are the record's values and poses, each with its own tests
  view.applyFigureMaxima = () => {};
  view.applyAll = () => {};
  view.playArrival = () => {};
  view.update({ refrId: DRAUGR, baseId: DRAUGR_BASE, movement });
  assert.equal(view.getLocalRefrId(), DRAUGR);
  assert.deepEqual(placed, []);
  assert.deepEqual(writes, []);
});
