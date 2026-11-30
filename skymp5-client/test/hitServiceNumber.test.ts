// A player's weapon hit reported through HitService's own hit handler (src/services/services/hitService.ts) carries
// the damage the platform noted for it (takeHitNumber, ADR-093). The platform module is a stand-in loaded under its
// name, as in test/shoutClaimUpdate.test.ts; the hit event and the noted number are this file's, the handler and the
// report the service's own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { HitService as HitServiceClass } from "../src/services/services/hitService";

const PLAYER = 0x14;
const COPY = 0x39fe4;
const IRON_SWORD = 0x12eb7;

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
// the platform under both names the client's modules import it by
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { HitService } = require("../src/services/services/hitService") as { HitService: typeof HitServiceClass };

const sword = { getFormID: () => IRON_SWORD };

// the service with the platform's note for the player's hit on the copy, and the reports it sends
const reports = (noted: { damage: number; blockedShare: number } | null) => {
  const handlers: Record<string, (e?: unknown) => void> = {};
  const sent: any[] = [];
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => { handlers[name] = fn; },
    emitter: { on: () => {}, emit: (name: string, e: any) => { if (name === "sendMessage") sent.push(e.message); } },
    lookupListener: () => anything,
  };
  const sp: any = new Proxy({
    Weapon: { from: (f: unknown) => (f === sword ? sword : null) },
    Spell: { from: () => null },
    Scroll: { from: () => null },
    Enchantment: { from: () => null },
    takeHitNumber: (aggressor: number, target: number) => (aggressor === PLAYER && target === COPY ? noted : null),
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  new HitService(sp, controller);
  handlers["hit"]({
    aggressor: { getFormID: () => PLAYER },
    target: { getFormID: () => COPY, getBaseObject: () => ({ getType: () => 43 }) },
    source: sword,
    projectile: null,
    isBashAttack: false,
    isHitBlocked: false,
    isPowerAttack: true,
    isSneakAttack: false,
  });
  return sent;
};

test("a player's sword hit on another game's actor reports the damage its engine handed the writer", () => {
  const sent = reports({ damage: 23.5, blockedShare: 0 });
  assert.strictEqual(sent.length, 1);
  assert.strictEqual(sent[0].data.source, IRON_SWORD);
  assert.strictEqual(sent[0].data.damage, 23.5);
});

test("a weapon hit the engine wrote nothing for reports no number", () => {
  const sent = reports(null);
  assert.strictEqual(sent.length, 1);
  assert.strictEqual(sent[0].data.damage, undefined);
});

test("a player's sword hit reports the share of it its engine saw blocked beside the number", () => {
  const sent = reports({ damage: 18.75, blockedShare: 0.25 });
  assert.strictEqual(sent.length, 1);
  assert.strictEqual(sent[0].data.damage, 18.75);
  assert.strictEqual(sent[0].data.blockedShare, 0.25);
});
