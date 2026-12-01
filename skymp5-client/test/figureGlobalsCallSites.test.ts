// The call sites of src/sync/figureGlobals.ts: PlayerGlobalsService holds another player's own globals, named by that
// player, for its figure on this game and hands them to the platform's setFigureGlobals, and never sets them on this
// game's own globals or takes them as its own list to watch. The platform module is a stand-in loaded under its name;
// the globals, the figures and the calls made are this file's, and the message handler and the update pass are the
// service's own.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { PlayerGlobalsService as PlayerGlobalsServiceClass } from '../src/services/services/playerGlobalsService';

const OTHER = 0xff000001;
const FIGURE = 0xff000e1a;
const REMADE = 0xff000e2b;
// two shouts' counts of words found
const FORCE = 0x7096d;
const FIRE = 0x7097b;

// this file's clock: the service reads the watched globals once a second
let now = 1_000_000;
Date.now = () => now;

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
// the other player's figure on this seat, by the view; 0 while it is not here
let figureOf = FIGURE;
const platform = new Proxy(
  {
    storage: {
      view: {
        getLocalRefrId: (remote: number) => (remote === OTHER ? figureOf : 0),
        getRemoteRefrId: () => 0,
      },
    },
  },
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
const { PlayerGlobalsService } =
  require('../src/services/services/playerGlobalsService') as {
    PlayerGlobalsService: typeof PlayerGlobalsServiceClass;
  };

// one seat: this game's own globals (both counts 0, as the game files have them), the calls made on them and through
// the platform, and what the service sent. `native` false is a platform without setFigureGlobals
const seat = (opts: { native?: boolean } = {}) => {
  figureOf = FIGURE;
  const own = new Map<number, number>([
    [FORCE, 0],
    [FIRE, 0],
  ]);
  const calls: unknown[][] = [];
  const sent: Array<Record<string, unknown>> = [];
  const handlers: Record<string, (e: unknown) => void> = {};
  const updates: Array<() => void> = [];
  const sp: any = new Proxy(
    {
      storage: {},
      Game: { getFormEx: (id: number) => (own.has(id) ? id : null) },
      GlobalVariable: {
        from: (form: number | null) =>
          form === null
            ? null
            : {
                getValue: () => own.get(form),
                setValue: (value: number) => {
                  own.set(form, value);
                  calls.push(['own', form, value]);
                },
              },
      },
      setPlayerGlobals: (ids: number[]) => {
        calls.push(['watch', ids]);
        return true;
      },
      setFigureGlobals:
        opts.native === false
          ? undefined
          : (figure: number, globals: number[], values: number[]) => {
              calls.push(['figure', figure, globals, values]);
              return true;
            },
    },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  const controller: any = {
    on: (name: string, fn: () => void) => {
      if (name === 'update') {
        updates.push(fn);
      }
    },
    once: () => {},
    emitter: {
      on: (name: string, fn: (e: unknown) => void) => {
        handlers[name] = fn;
      },
      emit: (name: string, e: { message: Record<string, unknown> }) => {
        if (name === 'sendMessage') {
          sent.push(e.message);
        }
      },
    },
    lookupListener: () => anything,
  };
  const service = new PlayerGlobalsService(sp, controller);
  const receive = (message: Record<string, unknown>) =>
    handlers['playerGlobalsMessage']({
      message: { t: 45, watch: [], values: [], ...message },
    });
  // a second of the game: three updates, the clock a second on
  const second = () => {
    now += 1000;
    for (let i = 0; i < 3; i++) {
      updates.forEach((fn) => fn());
    }
  };
  const figureCalls = () => calls.filter((c) => c[0] === 'figure');
  return { service, own, calls, sent, receive, second, figureCalls };
};

// this game's own login: both counts to watch, its own player's one word of Unrelenting Force
const login = { watch: [FORCE, FIRE], values: [{ global: FORCE, value: 1 }] };

test("another player's own globals are handed to the platform for its figure and never set on this game's own", () => {
  const { service, own, calls, receive, second, figureCalls } = seat();
  receive(login);
  second();
  assert.deepEqual(calls, [
    ['own', FORCE, 1],
    ['watch', [FORCE, FIRE]],
  ]);
  // the other player found two words of Unrelenting Force
  receive({ actor: OTHER, values: [{ global: FORCE, value: 2 }] });
  second();
  assert.deepEqual(figureCalls(), [['figure', FIGURE, [FORCE, FIRE], [2, 0]]]);
  // this game's own count and its own list to watch stand as they were
  assert.equal(own.get(FORCE), 1);
  assert.deepEqual(service.watched(), [FORCE, FIRE]);
  assert.equal(calls.filter((c) => c[0] === 'own').length, 1);
  // nothing changed: the table is handed over once
  second();
  second();
  assert.equal(figureCalls().length, 1);
});

test("a player with no value recorded carries the game files' values, not this game's own player's", () => {
  const { own, receive, second, figureCalls } = seat();
  receive(login);
  second();
  assert.equal(own.get(FORCE), 1);
  receive({ actor: OTHER });
  second();
  assert.deepEqual(figureCalls(), [['figure', FIGURE, [FORCE, FIRE], [0, 0]]]);
});

test("another player's word and this game's own login in one frame both land", () => {
  const { own, service, receive, second, figureCalls } = seat();
  receive(login);
  receive({ actor: OTHER, values: [{ global: FIRE, value: 3 }] });
  second();
  second();
  assert.equal(own.get(FORCE), 1);
  assert.deepEqual(service.watched(), [FORCE, FIRE]);
  assert.deepEqual(figureCalls(), [['figure', FIGURE, [FORCE, FIRE], [0, 3]]]);
});

test('a figure not here yet gets its table when it appears, a remade one again, and a changed record again', () => {
  const { receive, second, figureCalls } = seat();
  receive(login);
  second();
  figureOf = 0;
  receive({ actor: OTHER, values: [{ global: FORCE, value: 2 }] });
  second();
  assert.deepEqual(figureCalls(), []);
  figureOf = FIGURE;
  second();
  assert.deepEqual(figureCalls(), [['figure', FIGURE, [FORCE, FIRE], [2, 0]]]);
  figureOf = REMADE;
  second();
  assert.deepEqual(figureCalls()[1], ['figure', REMADE, [FORCE, FIRE], [2, 0]]);
  receive({ actor: OTHER, values: [{ global: FORCE, value: 3 }] });
  second();
  assert.deepEqual(figureCalls()[2], ['figure', REMADE, [FORCE, FIRE], [3, 0]]);
  assert.equal(figureCalls().length, 3);
});

test("this game's own changes are still reported, and a figure's table is not touched by them", () => {
  const { own, sent, receive, second, figureCalls } = seat();
  receive(login);
  second();
  receive({ actor: OTHER });
  second();
  // this game's own player learns a word of Fire Breath
  own.set(FIRE, 1);
  second();
  assert.deepEqual(sent, [
    { t: 45, watch: [], values: [{ global: FIRE, value: 1 }] },
  ]);
  assert.deepEqual(figureCalls(), [['figure', FIGURE, [FORCE, FIRE], [0, 0]]]);
});

test("a platform without setFigureGlobals leaves this game's own globals working", () => {
  const { own, service, receive, second } = seat({ native: false });
  receive(login);
  receive({ actor: OTHER, values: [{ global: FORCE, value: 2 }] });
  second();
  second();
  assert.equal(own.get(FORCE), 1);
  assert.deepEqual(service.watched(), [FORCE, FIRE]);
});
