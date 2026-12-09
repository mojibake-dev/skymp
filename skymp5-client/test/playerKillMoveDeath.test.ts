// The server's death word for this game's own player beside an engine killmove on it, through DeathService's own
// handler, its update and its sendAnimationEvent hooks (src/services/services/deathService.ts, sync/playerDeath.ts):
// the word waits while the engine plays the killmove, so the killmove's events on the player pass and nothing pushes
// it mid-pose; once the killmove ends the death applies, a push into a ragdoll with every event on the player but
// Ragdoll blocked. The platform module is a stand-in loaded under its name; the player, its killmove state, the hooks'
// replay and the clock are this file's, the handler, update and hooks the service's own.
import { test, mock } from "node:test";
import * as assert from "node:assert/strict";
import type { DeathService as DeathServiceClass } from "../src/services/services/deathService";

const PLAYER = 0x14;

// every property of the stand-in a function that returns the stand-in, so module-level reads load and a call made
// through it does nothing
const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const standIn = (own: Record<string, unknown>): any =>
  new Proxy(own, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const platform = standIn({ storage: {} });

const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { DeathService } = require("../src/services/services/deathService") as { DeathService: typeof DeathServiceClass };

interface Hook { enter: (ctx: { selfId: number; animEventName: string }) => void; min?: number; max?: number; pattern?: string }

// the service over a stand-in player; the server's word, an update, an animation event on the player replayed through
// the service's hooks, and what reached the player
const world = (opts: { withPlayer?: boolean } = {}) => {
  const hooks: Hook[] = [];
  const updates: Array<() => void> = [];
  const handlers: Record<string, (e: any) => void> = {};
  const pushes: number[] = [];
  const dontMove: boolean[] = [];
  const state = { inKillMove: false, havePlayer: opts.withPlayer !== false };
  const player = standIn({
    getFormID: () => PLAYER,
    isDead: () => false,
    isInKillMove: () => state.inKillMove,
    setDontMove: (b: boolean) => { dontMove.push(b); },
    pushActorAway: (_a: unknown, force: number) => { pushes.push(force); },
  });
  const controller = standIn({
    once: () => {},
    on: (name: string, fn: () => void) => { if (name === "update") updates.push(fn); },
    emitter: { on: (name: string, fn: (e: any) => void) => { handlers[name] = fn; }, emit: () => {} },
    lookupListener: () => anything,
  });
  const sp = standIn({
    isPuppet: () => false,
    hooks: { sendAnimationEvent: { add: (h: Hook, min?: number, max?: number, pattern?: string) => {
      hooks.push({ enter: h.enter, min, max, pattern });
    } } },
    Game: { getPlayer: () => (state.havePlayer ? player : null), getFormEx: () => null },
    Utility: { wait: () => new Promise<void>(() => {}) },
  });
  new DeathService(sp, controller);
  return {
    state,
    pushes,
    dontMove,
    word: (isDead: boolean) => handlers["applyDeathStateEvent"]({ actor: player, isDead, silent: false }),
    update: () => updates.forEach((fn) => fn()),
    // the event's name as the hooks leave it: "" when one blanked it
    event: (name: string) => {
      const ctx = { selfId: PLAYER, animEventName: name };
      for (const h of hooks) {
        if (h.min !== undefined && h.max !== undefined && (PLAYER < h.min || PLAYER > h.max)) continue;
        if (h.pattern && !(h.pattern.endsWith("*") ? name.startsWith(h.pattern.slice(0, -1)) : name === h.pattern)) continue;
        h.enter(ctx);
      }
      return ctx.animEventName;
    },
  };
};

test("the death word for this game's player during a killmove on it holds: no push, the player not held in place, its events not blocked", () => {
  let now = 50_000;
  mock.method(Date, "now", () => now);
  const w = world();
  w.state.inKillMove = true;
  w.word(true);
  for (let i = 0; i < 5; ++i) {
    now += 500;
    w.update();
  }
  assert.deepStrictEqual(w.pushes, []);
  assert.deepStrictEqual(w.dontMove, []);
  assert.equal(w.event("moveStart"), "moveStart");
  mock.restoreAll();
});

test("while the held death waits, the killmove's own events on the player pass the hooks, so it plays through once", () => {
  let now = 50_000;
  mock.method(Date, "now", () => now);
  const w = world();
  w.state.inKillMove = true;
  w.word(true);
  now += 1000;
  w.update();
  for (const name of ["KillMoveStart", "KillMoveEnd", "PairEnd"]) {
    assert.equal(w.event(name), name, name);
  }
  mock.restoreAll();
});

test("once the killmove ends the held death applies at the next update: one push into a ragdoll, the player held, every event on it but Ragdoll blocked", () => {
  let now = 50_000;
  mock.method(Date, "now", () => now);
  const w = world();
  w.state.inKillMove = true;
  w.word(true);
  now += 2000;
  w.update();
  assert.deepStrictEqual(w.pushes, []);
  w.state.inKillMove = false;
  now += 100;
  w.update();
  w.update();
  assert.deepStrictEqual(w.pushes, [0]);
  assert.deepStrictEqual(w.dontMove, [true]);
  assert.equal(w.event("Ragdoll"), "Ragdoll");
  assert.equal(w.event("KillMoveStart"), "");
  assert.equal(w.event("moveStart"), "");
  mock.restoreAll();
});

test("a death word with no killmove applies at once, as before; a killmove that outlasts the wait cap is ended by the death", () => {
  let now = 50_000;
  mock.method(Date, "now", () => now);
  const at = world();
  at.word(true);
  assert.deepStrictEqual(at.pushes, [0]);
  assert.deepStrictEqual(at.dontMove, [true]);

  const capped = world();
  capped.state.inKillMove = true;
  capped.word(true);
  now += 9999;
  capped.update();
  assert.deepStrictEqual(capped.pushes, []);
  now += 1;
  capped.update();
  assert.deepStrictEqual(capped.pushes, [0]);
  mock.restoreAll();
});

test("a stand-up drops a held death, and with no player to read the held death waits", () => {
  let now = 50_000;
  mock.method(Date, "now", () => now);
  const up = world();
  up.state.inKillMove = true;
  up.word(true);
  up.word(false);
  up.state.inKillMove = false;
  now += 100;
  up.update();
  assert.deepStrictEqual(up.pushes, []);

  const none = world();
  none.state.inKillMove = true;
  none.word(true);
  none.state.havePlayer = false;
  none.state.inKillMove = false;
  now += 100;
  none.update();
  assert.deepStrictEqual(none.pushes, []);
  none.state.havePlayer = true;
  none.update();
  assert.deepStrictEqual(none.pushes, [0]);
  mock.restoreAll();
});
