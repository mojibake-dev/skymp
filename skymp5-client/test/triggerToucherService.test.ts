// ADR-063's toucher through ActivationService's own paths (activationService.ts): the gate's claim and emptied tells
// send PropClaim touch 4 and 5 for the trigger, the server's word on a family trigger reaches
// TESModPlatform.TriggerWord at the update as mine, another's or nobody's, and the platform's answer may ask a claim
// again or the release. The platform module is a stand-in loaded under its name.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { ActivationService as ActivationServiceClass } from "../src/services/services/activationService";

// Dustman's Cairn's dart plate, a rock beside it that is no trigger, and this game's player's server id
const PLATE = 0x2a2b6;
const ROCK = 0xb6d45;
// a trigger of another cell, not loaded on this game
const FAR_PLATE = 0x3ee05;
const ME = 0xff000001;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

const plate = { getFormID: () => PLATE };
class ObjectReference {
  static from(f: unknown) {
    return f === plate ? f : null;
  }
}
const platform = new Proxy({
  ObjectReference,
  getTrapRole: (id: number) => ({ family: id === PLATE || id === FAR_PLATE, playerOnly: false, destroyed: false, trigger: id === PLATE || id === FAR_PLATE, exempt: false }),
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { ActivationService } = require("../src/services/services/activationService") as { ActivationService: typeof ActivationServiceClass };

// `settings` the client's; `toucher` what setTriggerToucher answers ("missing" for an older platform); `answer` what
// TriggerWord answers ("missing" for an older platform)
const seat = (opts: { settings?: Record<string, unknown>; toucher?: boolean | "missing"; answer?: string | "missing" } = {}) => {
  const natives: unknown[][] = [];
  const sent: any[] = [];
  const sp: any = new Proxy({
    settings: { "skymp5-client": opts.settings ?? {} },
    setTriggerPresserRule: () => true,
    setTriggerToucher: () => {
      if (opts.toucher === "missing") {
        throw new Error("setTriggerToucher is not a function");
      }
      return opts.toucher ?? true;
    },
    Game: { getFormEx: (id: number) => (id === PLATE ? plate : null) },
    callNative: (cls: string, fn: string, _self: unknown, ...args: unknown[]) => {
      if (cls !== "TESModPlatform") {
        return anything;
      }
      if (fn === "TriggerWord") {
        if (opts.answer === "missing") {
          throw new Error("Native function not found 'TESModPlatform.TriggerWord'");
        }
        natives.push([fn, ...args]);
        return opts.answer ?? JSON.stringify({ formId: PLATE, applied: true, replayed: 1, emptied: false, reclaim: false });
      }
      return JSON.stringify({ replayed: 0, refused: 0, expired: 0, held: 0 });
    },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  const messages: Record<string, (e: unknown) => void> = {};
  const listeners: Record<string, unknown> = {
    RemoteServer: { getMyRemoteRefrId: () => ME },
  };
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => { (handlers[name] ??= []).push(fn); },
    once: () => {},
    emitter: {
      on: (name: string, fn: (e: unknown) => void) => { messages[name] = fn; },
      emit: (name: string, e: any) => {
        if (name === "sendMessage") {
          sent.push(e.message);
        }
      },
    },
    lookupListener: (cls: { name: string }) => listeners[cls.name] ?? anything,
  };
  new ActivationService(sp, controller);
  const raise = (name: string, e?: unknown) => {
    for (const fn of handlers[name] ?? []) {
      fn(e);
    }
  };
  const word = (refr: number, player: number) => messages["propOwnerMessage"]?.({ message: { t: 60, refr, player, epoch: 2 } });
  const claims = () => sent.filter((m) => m.t === 59);
  return { natives, sent, raise, word, claims, hasWordHandler: () => messages["propOwnerMessage"] !== undefined };
};

test("the gate's claim tell sends PropClaim touch 4 for the trigger, and its emptied tell touch 5", () => {
  const s = seat();
  s.raise("triggerEntry", { refrId: PLATE, presserId: 0x14, enter: true, family: true, claim: true });
  s.raise("triggerEntry", { refrId: PLATE, presserId: 0x14, enter: false, family: true, emptied: true });
  assert.deepEqual(s.claims().map((m) => [m.refrs, m.touch]), [[[PLATE], 4], [[PLATE], 5]]);
});

test("the server's word on a family trigger reaches TriggerWord at the update as mine, another's or nobody's, and a word on a reference that is no trigger calls nothing", () => {
  const s = seat();
  // an update with no word waiting asks nothing
  s.raise("update");
  assert.equal(s.natives.length, 0);
  s.word(PLATE, ME);
  s.word(PLATE, 0xff000000);
  s.word(PLATE, 0);
  s.word(ROCK, ME);
  // held until the update: the message's handler makes no call
  assert.equal(s.natives.length, 0);
  s.raise("update");
  assert.deepEqual(s.natives.map((n) => [n[0], n[2]]), [["TriggerWord", 0], ["TriggerWord", 1], ["TriggerWord", 2]]);
  // a word on a server-made reference is no family trigger's, and one on a trigger not loaded here reaches nothing
  s.word(0xff000123, ME);
  s.word(FAR_PLATE, ME);
  s.raise("update");
  assert.equal(s.natives.length, 3);
});

test("the platform's answer to a word asks a claim again for a reclaim and the release for a grant with nobody left", () => {
  const again = seat({ answer: JSON.stringify({ formId: PLATE, applied: true, replayed: 0, emptied: false, reclaim: true }) });
  again.word(PLATE, 0);
  again.raise("update");
  assert.deepEqual(again.claims().map((m) => m.touch), [4]);
  const empty = seat({ answer: JSON.stringify({ formId: PLATE, applied: true, replayed: 0, emptied: true, reclaim: false }) });
  empty.word(PLATE, ME);
  empty.raise("update");
  assert.deepEqual(empty.claims().map((m) => m.touch), [5]);
});

test("words past the waiting bound are dropped until the update, and an older platform's missing TriggerWord sends nothing", () => {
  const s = seat();
  for (let i = 0; i < 70; i++) {
    s.word(PLATE, ME);
  }
  s.raise("update");
  assert.equal(s.natives.length, 64);
  const older = seat({ answer: "missing" });
  older.word(PLATE, 0);
  older.raise("update");
  assert.equal(older.claims().length, 0);
});

test("with triggerToucher false, or a platform without setTriggerToucher or refusing it, the toucher stays off: no claim is sent and no word is heard", () => {
  for (const opts of [{ settings: { triggerToucher: false } }, { toucher: "missing" as const }, { toucher: false }]) {
    const s = seat(opts);
    s.raise("triggerEntry", { refrId: PLATE, presserId: 0x14, enter: true, family: true, claim: true });
    assert.equal(s.claims().length, 0);
    assert.equal(s.hasWordHandler(), false);
  }
});
