// A Dialogue Menu this game's own far move left open, through JailService's own update
// (src/services/services/jailService.ts). The guards' "go to jail" line and their alarmed "pay the fine" lines carry
// no Goodbye flag and call the engine at their end (Faction.SendPlayerToJail, Faction.PlayerPayCrimeGold with its
// go-to-jail argument), so the engine moves the player while the menu is open and the move has to end the dialogue.
// A menu still open after the move gets the engine's plain hide, the platform's CloseMenu, which
// DialogueMenu::ProcessMessage (51506) answers with its real close. The platform module is a stand-in loaded under
// its name; the player's position, the open menus, the clock and the native calls are this file's.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { JailService as JailServiceClass } from '../src/services/services/jailService';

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

// this game's player, the menus open on it, its clock and the natives called through the platform
const player = { at: [0, 0, 0] as [number, number, number], loaded: true };
const menus = new Set<string>();
const clock = { now: 1_000_000 };
const natives: string[] = [];
// what the engine does with the platform's CloseMenu: closes the menu, or leaves it
const engine = { closes: true };

const platform = new Proxy(
  {
    storage: {},
    Ui: { isMenuOpen: (name: string) => menus.has(name) },
    Game: {
      getFormEx: () => null,
    isMovementControlsEnabled: () => true,
    isActivateControlsEnabled: () => true,
      getPlayer: () =>
        player.loaded
          ? {
              getPositionX: () => player.at[0],
              getPositionY: () => player.at[1],
              getPositionZ: () => player.at[2],
            }
          : null,
    },
    callNative: (
      cls: string,
      fn: string,
      _self: unknown,
      ...args: unknown[]
    ) => {
      natives.push([cls, fn, ...args].join(' '));
      if (fn === 'CloseMenu' && engine.closes) {
        menus.delete(String(args[0]));
      }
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
const { JailService } = require('../src/services/services/jailService') as {
  JailService: typeof JailServiceClass;
};

const sp: any = new Proxy(
  {
    Game: platform.Game,
    Ui: platform.Ui,
    callNative: platform.callNative,
    storage: {} as Record<string, unknown>,
  },
  { get: (t, k) => (k in t ? (t as any)[k] : anything) },
);

const realNow = Date.now;

// a seat standing in a street, its service's update run at a time this file sets
const seat = () => {
  natives.length = 0;
  menus.clear();
  sp.storage = {};
  player.at = [24958, -7132, -3395];
  player.loaded = true;
  engine.closes = true;
  clock.now = 1_000_000;
  Date.now = () => clock.now;
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => {
      (handlers[name] ??= []).push(fn);
    },
    once: () => {},
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: () => anything,
  };
  new JailService(sp, controller);
  // one update of the game, `ms` after the one before
  const update = (ms = 16) => {
    clock.now += ms;
    (handlers.update ?? []).forEach((fn) => fn());
  };
  return { update };
};

// a spot about 8000 units from the street, where a fine's move out lands
const moveOut = () => {
  player.at = [27065, 599, -1753];
};
const CLOSE = ['TESModPlatform CloseMenu Dialogue Menu'];

test("a Dialogue Menu still open a second and a half after this player's own far move is closed through the platform, once", () => {
  const { update } = seat();
  menus.add('Dialogue Menu');
  update();
  moveOut();
  update();
  update(1000);
  assert.deepEqual(natives, []);
  update(600);
  assert.deepEqual(natives, CLOSE);
  update(2000);
  update(2000);
  assert.deepEqual(natives, CLOSE);
  Date.now = realNow;
});

test('a Dialogue Menu the far move closes by itself is left alone', () => {
  const { update } = seat();
  menus.add('Dialogue Menu');
  update();
  moveOut();
  update();
  update(400);
  menus.delete('Dialogue Menu');
  update(2000);
  update(2000);
  assert.deepEqual(natives, []);
  Date.now = realNow;
});

test('a far move with no Dialogue Menu open closes nothing, and neither does a menu opened after it', () => {
  const { update } = seat();
  update();
  moveOut();
  update();
  menus.add('Dialogue Menu');
  update(2000);
  update(2000);
  assert.deepEqual(natives, []);
  Date.now = realNow;
});

test('a walk under an open Dialogue Menu closes nothing, however long the menu stays open', () => {
  const { update } = seat();
  menus.add('Dialogue Menu');
  for (let i = 0; i < 200; i++) {
    player.at = [player.at[0] + 8, player.at[1], player.at[2]];
    update(16);
  }
  assert.deepEqual(natives, []);
  Date.now = realNow;
});

test("a menu the platform's close does not close is asked once and never again", () => {
  const { update } = seat();
  engine.closes = false;
  menus.add('Dialogue Menu');
  update();
  moveOut();
  update();
  update(1600);
  assert.deepEqual(natives, CLOSE);
  for (let i = 0; i < 10; i++) {
    update(1000);
  }
  assert.deepEqual(natives, CLOSE);
  Date.now = realNow;
});

test("an update with no player loaded, as during the move's own load, neither counts as a move nor forgets the spot before it", () => {
  const { update } = seat();
  menus.add('Dialogue Menu');
  update();
  player.loaded = false;
  update();
  update();
  moveOut();
  player.loaded = true;
  update();
  update(1600);
  assert.deepEqual(natives, CLOSE);
  Date.now = realNow;
});
