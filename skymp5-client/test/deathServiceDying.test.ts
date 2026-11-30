// A copy another seat runs, killed by the server's word through DeathService's own handler
// (src/services/services/deathService.ts), has its dying death completed on the game thread (completeDying,
// ADR-050 decision 2); an actor this seat runs is left to its own engine. The platform module is a stand-in loaded
// under its name; the death event and the platform's answers are this file's, the handler the service's own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { DeathService as DeathServiceClass } from "../src/services/services/deathService";

const COPY = 0x383f8;
const OWN = 0x383f7;

// every property of the stand-in a function that returns the stand-in, so module-level reads load and a call made
// through it does nothing
const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const platform = new Proxy({ storage: {} }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { DeathService } = require("../src/services/services/deathService") as { DeathService: typeof DeathServiceClass };

// the service, the server's kill of `actorId` through its handler, the updates that follow; the completions asked
const completions = (actorId: number, puppets: number[]) => {
  const asked: number[] = [];
  const updates: Array<() => void> = [];
  const handlers: Record<string, (e: any) => void> = {};
  const controller: any = new Proxy({
    once: (name: string, fn: () => void) => { if (name === "update") updates.push(fn); },
    on: () => {},
    emitter: { on: (name: string, fn: (e: any) => void) => { handlers[name] = fn; }, emit: () => {} },
    lookupListener: () => anything,
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const sp: any = new Proxy({
    isPuppet: (id: number) => puppets.includes(id),
    completeDying: (id: number) => { asked.push(id); },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  new DeathService(sp, controller);
  updates.length = 0;
  const actor: any = new Proxy({
    getFormID: () => actorId,
    isDead: () => false,
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  handlers["applyDeathStateEvent"]({ actor, isDead: true, silent: false });
  for (let i = 0; i < 3 && updates.length > 0; ++i) {
    updates.shift()!();
  }
  return asked;
};

test("a copy another seat runs, killed by the server's word, has its dying death completed on the game thread", () => {
  const asked = completions(COPY, [COPY]);
  assert.ok(asked.length >= 1, `asked ${asked.length}`);
  assert.ok(asked.every((id) => id === COPY));
});

test("an actor this seat runs, killed by the server's word, is left to its own engine's dying", () => {
  assert.deepStrictEqual(completions(OWN, [COPY]), []);
});
