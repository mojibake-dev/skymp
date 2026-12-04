// A hosted creature's cast that comes as its projectile's launch alone, with no cast event: a draugr's shout, the
// boss 0x9bcd6's Unrelenting Force (VoiceUnrelentingForce2 0x13f39, cast in the voice hand). Such a launch waits for a
// cast event longer than its hit waits (HitService's two updates), so the hit reached the server ahead of its cast and
// was refused. At the hit's turn (MagicSyncService.flushHeldHostedCastBeforeHit) the waiting launch goes as its cast
// first, and never a second time. The platform module is a stand-in loaded under its name, as in
// test/doorSwing.test.ts; the service is driven through its own handlers.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { MsgType } from "../src/messages";
import type { MagicSyncService as MagicSyncServiceClass } from "../src/services/services/magicSyncService";

const BOSS = 0x9bcd6;
const SHOUT_SPELL = 0x13f39;
const VOICE = 2;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const stand: Record<string, unknown> = {
  storage: {},
  settings: { "skymp5-client": {} },
  getAnimationVariablesFromActor: () => ({ booleans: new ArrayBuffer(0), floats: new ArrayBuffer(0), integers: new ArrayBuffer(0) }),
};
const platform = new Proxy(stand, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { MagicSyncService } = require("../src/services/services/magicSyncService") as { MagicSyncService: typeof MagicSyncServiceClass };

const service = () => {
  const host = new Proxy({ isReportable: (id: number) => id === BOSS, isHeld: () => false }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const sent: Array<{ t: number; data: { caster: number; spell: number; castingSource: number } }> = [];
  const controller: any = {
    on: () => {},
    once: () => {},
    emitter: {
      on: () => {},
      emit: (name: string, e: { message: { t: number; data: { caster: number; spell: number; castingSource: number } } }) => {
        if (name === "sendMessage") {
          sent.push(e.message);
        }
      },
    },
    lookupListener: (cls: { name: string }) => (cls.name === "HostService" ? host : anything),
  };
  const magic = new MagicSyncService(platform as any, controller);
  // the engine's launch of the shout's projectile on the host, as the platform's hook reports it
  const launch = () => (magic as any).onHostedSpellLaunch({
    shooter: BOSS, spell: SHOUT_SPELL, castingSource: VOICE, originX: 10, originY: 20, originZ: 30, angleX: 0, angleZ: 1,
  });
  const casts = () => sent.filter((m) => m.t === MsgType.SpellCast).map((m) => [m.data.caster, m.data.spell]);
  return { magic, launch, casts };
};

test("a hosted shout's hit at its turn sends the shout's waiting launch as its cast first", () => {
  const { magic, launch, casts } = service();
  launch();
  assert.deepEqual(casts(), []);
  magic.flushHeldHostedCastBeforeHit(BOSS, SHOUT_SPELL);
  assert.deepEqual(casts(), [[BOSS, SHOUT_SPELL]]);
});

test("the launch sent ahead of its hit is not sent again when its wait would have ended", () => {
  const { magic, launch, casts } = service();
  launch();
  magic.flushHeldHostedCastBeforeHit(BOSS, SHOUT_SPELL);
  for (let i = 0; i < 8; i++) {
    (magic as any).flushHostedLaunches();
  }
  assert.deepEqual(casts(), [[BOSS, SHOUT_SPELL]]);
});

test("a hit of another spell leaves the waiting launch to its own wait", () => {
  const { magic, launch, casts } = service();
  launch();
  magic.flushHeldHostedCastBeforeHit(BOSS, 0x13e09);
  assert.deepEqual(casts(), []);
  for (let i = 0; i < 8; i++) {
    (magic as any).flushHostedLaunches();
  }
  assert.deepEqual(casts(), [[BOSS, SHOUT_SPELL]]);
});

test("a hosted cast event held for its launch still goes ahead of its hit, from its event", () => {
  const { magic, casts } = service();
  (magic as any).heldHostedCasts.push({
    casterLocal: BOSS, at: Date.now(),
    msg: { caster: BOSS, target: 0, spell: SHOUT_SPELL, castingSource: VOICE, interruptCast: false, isDualCasting: false },
  });
  magic.flushHeldHostedCastBeforeHit(BOSS, SHOUT_SPELL);
  assert.deepEqual(casts(), [[BOSS, SHOUT_SPELL]]);
  assert.equal((magic as any).heldHostedCasts.length, 0);
});

test("a waiting launch whose cast event came after it sends nothing more at its hit's turn", () => {
  const { magic, launch, casts } = service();
  launch();
  // the cast event, sent at once by its own handler, arrives while the launch waits
  const key = (MagicSyncService as any).castKey(BOSS, SHOUT_SPELL);
  (magic as any).hostedEventCasts.set(key, Date.now());
  magic.flushHeldHostedCastBeforeHit(BOSS, SHOUT_SPELL);
  assert.deepEqual(casts(), []);
  assert.equal((magic as any).pendingHostedLaunches.length, 1);
});

test("a waiting launch of a cast that already ended is dropped at its hit's turn, not sent", () => {
  const { magic, launch, casts } = service();
  launch();
  const key = (MagicSyncService as any).castKey(BOSS, SHOUT_SPELL);
  (magic as any).hostedCastEnds.set(key, Date.now() + 10);
  magic.flushHeldHostedCastBeforeHit(BOSS, SHOUT_SPELL);
  assert.deepEqual(casts(), []);
  assert.equal((magic as any).pendingHostedLaunches.length, 0);
});
