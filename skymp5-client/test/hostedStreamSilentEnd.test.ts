// A hosted creature's held stream: a draugr's Frost 0x34c58 in its left hand (castingSource 0). Its cast event reports
// the stream and its launches are the stream's news (noteStreamLaunch), but a creature's graph is not the master
// behaviour's, so no equipped event ever ends it (onHostedAction), and without an end the other games' copies keep
// casting. Once the stream's launches have been silent past streamHoleMs (the server's own
// stream hole, casts::HOLE_MS), the host sends the stream's end under the caster's id, once. A stream whose hand never
// launched (a self stream) has no news after its event, so it is left to its equipped event as before. The platform
// module is a stand-in loaded under its name, as in test/hostedLaunchBeforeHit.test.ts; the service is driven through
// its own handlers.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { MsgType } from "../src/messages";
import type { MagicSyncService as MagicSyncServiceClass } from "../src/services/services/magicSyncService";

const DRAUGR = 0x1bcee;
const FROST = 0x34c58;
const LEFT = 0;
const HOLE_MS = 1000;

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

type Sent = { t: number; data: { caster: number; spell: number; castingSource: number; interruptCast: boolean } };

const service = () => {
  const host = new Proxy({ isReportable: (id: number) => id === DRAUGR, isHeld: () => false }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const sent: Sent[] = [];
  const controller: any = {
    on: () => {},
    once: () => {},
    emitter: {
      on: () => {},
      emit: (name: string, e: { message: Sent }) => {
        if (name === "sendMessage") {
          sent.push(e.message);
        }
      },
    },
    lookupListener: (cls: { name: string }) => (cls.name === "HostService" ? host : anything),
  };
  const magic = new MagicSyncService(platform as any, controller);
  // the stream's cast event on the host, as the platform raises it: an aimed concentration spell (casting type 2,
  // delivery 2) in the left hand, which onSpellCast reports and records for the hand
  const reportStream = () => (magic as any).onSpellCast({
    caster: { getFormID: () => DRAUGR },
    spell: {
      getFormID: () => FROST,
      getNumEffects: () => 1,
      getNthEffectMagicEffect: () => ({ getCastingType: () => 2, getDeliveryType: () => 2 }),
      getNthEffectArea: () => 0,
    },
    target: null, castingSource: LEFT, isDualCasting: false, aimAngle: 0, aimHeading: 0,
  });
  // the engine's relaunch of the stream's beam on the host, as the platform's hook reports it
  const launch = () => (magic as any).onHostedSpellLaunch({
    shooter: DRAUGR, spell: FROST, castingSource: LEFT, originX: 10, originY: 20, originZ: 30, angleX: 0, angleZ: 1,
  });
  // the stream's last news moved back past the hole, as that much time with no launch would leave it
  const silence = (ms: number) => {
    const reported = (magic as any).lastHostedCastByHand.get(DRAUGR)?.get(LEFT);
    if (reported) {
      reported.newsAt -= ms;
    }
  };
  const update = () => (magic as any).onUpdateCasts();
  const ends = () => sent.filter((m) => m.t === MsgType.SpellCast && m.data.interruptCast)
    .map((m) => [m.data.caster, m.data.spell, m.data.castingSource]);
  return { magic, reportStream, launch, silence, update, ends };
};

test("a hosted creature's held stream sends its end once its launches have been silent past the hole, and once", () => {
  const { reportStream, launch, silence, update, ends } = service();
  reportStream();
  launch();
  update();
  assert.deepEqual(ends(), []);
  silence(HOLE_MS + 1);
  update();
  assert.deepEqual(ends(), [[DRAUGR, FROST, LEFT]]);
  update();
  assert.deepEqual(ends(), [[DRAUGR, FROST, LEFT]]);
});

test("a stream still launching within the hole gets no end", () => {
  const { reportStream, launch, silence, update, ends } = service();
  reportStream();
  launch();
  silence(HOLE_MS - 100);
  launch();
  update();
  assert.deepEqual(ends(), []);
});

test("a stream whose hand never launched (a self stream) is left to its equipped event", () => {
  const { reportStream, silence, update, ends } = service();
  reportStream();
  silence(HOLE_MS * 5);
  update();
  assert.deepEqual(ends(), []);
});

test("a stream its equipped event already ended gets no second end from the silence", () => {
  const { magic, reportStream, launch, silence, update, ends } = service();
  reportStream();
  launch();
  (magic as any).onHostedAction({ actorId: DRAUGR, eventName: "MLH_Equipped_Event" });
  assert.deepEqual(ends(), [[DRAUGR, FROST, LEFT]]);
  silence(HOLE_MS + 1);
  update();
  assert.deepEqual(ends(), [[DRAUGR, FROST, LEFT]]);
});
