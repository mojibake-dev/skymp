// Another player's figure's aim through FormView's apply (src/view/formView.ts applyAll): each update of a figure
// another game drives writes its aim pitch from the record's movement (setActorAimPitch) and, while one of its hands'
// casts runs, its aim heading (setActorAimHeading). While a cast runs both are written at every update, a steady aim
// too (sync/figureAim.ts figureAimReassertMs); with no cast running, a steady pitch is written once and then only at
// the view's reassert. The platform module is a stand-in loaded under its name that counts the two writes; the
// reference, the record and the clock's times are this file's.
import { test, mock } from 'node:test';
import * as assert from 'node:assert/strict';
import type { FormView as FormViewClass } from '../src/view/formView';
import type { SpApiInteractor as SpApiInteractorClass } from '../src/services/spApiInteractor';
import type * as FigureAimModule from '../src/sync/figureAim';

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

// another player's figure, the world space it stands in
const FIGURE = 0xff000c21;
const WORLD = 0x3c;
// a frame at 60 fps
const FRAME_MS = 16;

// the platform's two aim writes, counted
const writes = { pitch: 0, heading: 0 };
const platform = standIn({
  storage: {},
  settings: {},
  Actor: { from: (f: unknown) => f ?? null },
  ObjectReference: { from: (f: unknown) => f ?? null },
  Ui: { isMenuOpen: () => false },
  once: () => {},
  on: () => {},
  setActorAimPitch: () => {
    writes.pitch += 1;
    return true;
  },
  setActorAimHeading: () => {
    writes.heading += 1;
    return true;
  },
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
const aim = require('../src/sync/figureAim') as typeof FigureAimModule;

// this game hosts nothing, so the figure is another game's; no prop is tracked
const services: Record<string, unknown> = {
  HostService: standIn({ isMine: () => false }),
  PropService: standIn({ placesIt: () => false, liveBodyPlaced: () => ({ held: false, streaming: false, followedLive: false }) }),
};
(SpApiInteractor as any).controller = {
  on: () => {},
  once: () => {},
  emitter: { on: () => {}, emit: () => {} },
  lookupListener: (cls: { name: string }) => services[cls.name] ?? anything,
};

// the figure, its 3D loaded
const figure = standIn({ getFormID: () => FIGURE, is3DLoaded: () => true, getBaseObject: () => null, isDeleted: () => false });
// its record: 52.9 degrees up (angle X, down positive), steady, another game's, its change count unchanged
const model = {
  movement: { pos: [0, 0, 0], rot: [-52.9, 0, 90], worldOrCell: WORLD, isWeapDrawn: true },
  numMovementChanges: 1,
  isHostedByOther: true,
};

// a view bound to the figure, its record's movement applied just now, so the updates below stay inside the movement
// apply's 2 s reassert and only the aim writes run
const boundView = (now: number): any => {
  const view: any = new FormView(FIGURE);
  view.refrId = FIGURE;
  view.movState.lastNumChanges = model.numMovementChanges;
  view.movState.lastApply = now;
  view.movState.everApplied = true;
  return view;
};

// a second of updates, the writes they made
const aSecondOfUpdates = (view: any, from: number, clock: { now: number }): { pitch: number; heading: number } => {
  writes.pitch = 0;
  writes.heading = 0;
  for (let t = 0; t < 1000; t += FRAME_MS) {
    clock.now = from + t;
    view.applyAll(figure, model, figure);
  }
  return { ...writes };
};

test("a figure whose hand's cast runs has its steady aim written at every update of its view, and at the reassert alone once the cast ends", () => {
  const clock = { now: 5_000_000 };
  mock.method(Date, 'now', () => clock.now);
  const view = boundView(clock.now);
  // the view's first apply, its aim written once
  view.applyAll(figure, model, figure);
  aim.holdFigureAimOffset(FIGURE, 1, 0.05, Math.PI / 2);
  try {
    const updates = Math.ceil(1000 / FRAME_MS);
    assert.deepEqual(aSecondOfUpdates(view, 5_000_100, clock), { pitch: updates, heading: updates });
    assert.equal(view.refrId, FIGURE, 'the view stays bound to the figure');
  } finally {
    aim.releaseFigureAimOffset(FIGURE, 1);
  }
  try {
    // the cast ended: the steady pitch only at the reassert, a second after the cast's last write; no heading.
    // The record's movement applied again just now, as its own reassert does, so only the aim writes run
    view.movState.lastApply = 5_001_200;
    assert.deepEqual(aSecondOfUpdates(view, 5_001_200, clock), { pitch: 1, heading: 0 });
    assert.equal(view.refrId, FIGURE, 'the view stays bound to the figure');
  } finally {
    mock.restoreAll();
  }
});
