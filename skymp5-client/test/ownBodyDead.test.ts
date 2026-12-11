// This seat's own player dead by the server's word, through PropService's own update path
// (src/services/services/propService.ts: trackKnocks, trackOwnBody, kindOf and kindOfBody; DeathService's isPlayerDead).
// The own death is a knock in this seat's engine, the player held in place and pushed, never killed, so the engine
// reads it alive and ragdolled for the whole death; a live body's claim of it ends at a get-up the death blocks. The
// platform module is a stand-in loaded under its name, as in test/handBack.test.ts; the engine reads (the player's
// reference and its body's class) and the death's word are this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { PropService as PropServiceClass } from "../src/services/services/propService";

const PLAYER = 0x14;
const ME = 7;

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
const { PropService } = require("../src/services/services/propService") as { PropService: typeof PropServiceClass };

const service = () => {
  const handlers: Record<string, (e?: unknown) => void> = {};
  const word = { dead: false };
  const death = { isPlayerDead: () => word.dead };
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => { handlers[name] = fn; },
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: (cls: { name: string }) => (cls.name === "DeathService" ? death : anything),
  };
  // this seat's player: an actor's reference (no item), loaded, and alive in its engine
  const player = {
    getFormID: () => PLAYER,
    getBaseObject: () => ({ getType: () => 62, getFormID: () => 0x7 }),
    is3DLoaded: () => true,
    isDead: () => false,
  };
  const sp: any = new Proxy({
    settings: { "skymp5-client": {} },
    Game: { getPlayer: () => null, getFormEx: (id: number) => (id === PLAYER ? player : null) },
    ObjectReference: { from: (f: unknown) => f ?? null },
    Actor: { from: (f: unknown) => f ?? null },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const s: any = new PropService(sp, controller);
  const claims: Array<{ refr: number; touch: number }> = [];
  for (const step of ["applyImpulseRule", "applyWorldBodyContacts", "sweepEngineRefs", "rescan", "readHolds", "feed",
    "readSimulated", "claimIslands", "sendDue", "sayClass"]) {
    s[step] = step === "readSimulated" ? () => new Map() : () => {};
  }
  s.enabled = () => true;
  s.myId = () => ME;
  // its body ragdolled in its engine: one moving part
  s.bodyClass = (localId: number) =>
    localId === PLAYER ? { ragdoll: true, parts: [{ node: "NPC Root [Root]", motion: 1 }], bones: [], cut: false, bsx: 0, dynamic: true, bodies: 1, fixed: 0 } : null;
  s.trackInPlace = (refr: number, localId: number) => {
    const prop = (PropService as any).newProp(refr, localId, -1, 0, 0, 0, true, 18);
    s.props.set(refr, prop);
    s.byLocal.set(localId, refr);
    return prop;
  };
  s.claim = (prop: { refr: number }, touch: number) => { claims.push({ refr: prop.refr, touch }); };
  const knock = () => {
    s.knocks.push(PLAYER);
    handlers.update();
  };
  return { claims, s, word, knock };
};

test("this seat's own player knocked while the server's word holds it dead claims no body of its own; knocked alive, it claims as before", () => {
  const { claims, s, word, knock } = service();
  word.dead = true;
  knock();
  assert.deepEqual(claims, []);
  assert.equal(s.props.has(ME), false);
  // the respawn's live word, and a later knock of its own: its own game's body to stream again
  word.dead = false;
  knock();
  assert.deepEqual(claims, [{ refr: ME, touch: 3 }]);
});
