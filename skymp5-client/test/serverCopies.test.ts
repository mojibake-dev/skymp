// The copies this game's views place for the server's forms, told to the platform as the server's (setServerMirror), so
// the engine's cell reset pass leaves them to the record (the platform's ResetVisit.h): SpawnProcess tells each copy it
// places (src/view/spawnProcess.ts), and FormView's destroy takes it back (src/view/formView.ts). A view's bound summon
// is the engine's own and is never told. The platform module is a stand-in loaded under its name; the reference the
// spawn places, and the marks told, are this file's.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { SpawnProcess as SpawnProcessClass } from '../src/view/spawnProcess';
import type { FormView as FormViewClass } from '../src/view/formView';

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

// another player's figure as this game's view places it, a runtime id
const FIGURE = 0xff000c01;
// a summon this game's own spell made, which a view binds as its own
const OWN_SUMMON = 0xff000d02;

// the marks told to the platform, in order
const marks: string[] = [];
// the reference the spawn placed: setPosition's promise never settles, so the spawn's chain stops at its first step
const placed = {
  getFormID: () => FIGURE,
  setPosition: () => new Promise<void>(() => {}),
};

const platform = new Proxy(
  {
    storage: {},
    setServerMirror: (refrFormId: number, mirror: boolean) => {
      marks.push(`${refrFormId.toString(16)} ${mirror}`);
    },
    Game: { getFormEx: (id: number) => (id === FIGURE ? placed : null) },
    ObjectReference: { from: (f: unknown) => (f === placed ? placed : null) },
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
const { SpawnProcess } = require('../src/view/spawnProcess') as {
  SpawnProcess: typeof SpawnProcessClass;
};
const { FormView } = require('../src/view/formView') as {
  FormView: typeof FormViewClass;
};

test("a copy a view places is told to the platform as the server's, and its destroy takes it back; a view's bound summon, the engine's own, is never told", () => {
  marks.length = 0;
  // the view's spawn of another player's figure: SpawnProcess is handed the reference placeAtMe made
  new SpawnProcess(
    null,
    [0, 0, 0],
    FIGURE,
    () => {},
    () => true,
  );
  assert.deepEqual(marks, [`${FIGURE.toString(16)} true`]);

  // the view lets the copy go (a respawn, a cell change, the server took the form back)
  const view: any = new FormView(0x1234);
  view.refrId = FIGURE;
  view.destroy(true);
  assert.deepEqual(marks, [
    `${FIGURE.toString(16)} true`,
    `${FIGURE.toString(16)} false`,
  ]);

  // a view bound to this game's own summon never marks it, and its destroy never takes a mark back
  marks.length = 0;
  const summonView: any = new FormView(0x1235);
  summonView.refrId = OWN_SUMMON;
  summonView.ownLocalBound = true;
  summonView.destroy(true);
  assert.deepEqual(marks, []);

  // a game-file reference a view binds is the files', never a copy
  const fileView: any = new FormView(0x1236);
  fileView.refrId = 0x1a6a3;
  fileView.destroy(true);
  assert.deepEqual(marks, []);
});
