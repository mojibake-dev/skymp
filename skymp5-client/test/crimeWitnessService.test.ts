// A crime's witnesses through CrimeWitnessService's own paths (src/services/services/crimeWitnessService.ts): the
// guest's game claims the market guard its platform's scan names as a witness of its player's theft, keeps him while
// he reacts, and releases him when his reaction is over. The platform module is a stand-in loaded under its name; the
// guard, the scan's answers and the messages the service sends are this file's, and the update pass is the service's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { CrimeWitnessService as ServiceClass } from "../src/services/services/crimeWitnessService";

const GUARD = 0x1000f7;
const CITIZEN = 0x1a69f;

// every property of the stand-in a function that returns the stand-in, so module-level reads load and a call made
// through it does nothing
const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

// the guard's fight on this engine, and the Dialogue Menu with him under the crosshair
let guardFights = false;
let talking = false;
const guard = { getFormID: () => GUARD, isInCombat: () => guardFights };
const platform = new Proxy(
  {
    storage: {},
    Game: {
      getFormEx: (id: number) => (id === GUARD ? guard : null),
      getCurrentCrosshairRef: () => (talking ? guard : null),
    },
    Actor: { from: (form: unknown) => form },
    Ui: { isMenuOpen: (name: string) => talking && name === "Dialogue Menu" },
  },
  { get: (t, k) => (k in t ? (t as any)[k] : anything) },
);

const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { CrimeWitnessService } = require("../src/services/services/crimeWitnessService") as { CrimeWitnessService: typeof ServiceClass };

// one service on a seat: the high-process actors, the puppets here, the scan's next answer, every candidate list the
// scan was given, and every message sent
const seat = (puppets: Set<number>, withExport = true, high: number[] = [GUARD, CITIZEN, 0x14]) => {
  const on: Record<string, (e: unknown) => void> = {};
  const heard: Record<string, (e: unknown) => void> = {};
  const sent: any[] = [];
  const asked: number[][] = [];
  const answer = { claim: [] as number[], holding: [] as number[] };
  const controller: any = {
    on: (name: string, cb: (e: unknown) => void) => (on[name] = cb),
    emitter: {
      on: (name: string, cb: (e: unknown) => void) => (heard[name] = cb),
      emit: (name: string, e: any) => (name === "sendMessageWithRefrId" ? sent.push(e.message) : undefined),
    },
    lookupListener: () => undefined,
  };
  const sp: any = {
    getHighProcessActors: () => high,
    isPuppet: (id: number) => puppets.has(id),
  };
  if (withExport) {
    sp.takeCrimeWitnesses = (ids: number[]) => {
      asked.push(ids);
      const out = { claim: answer.claim, holding: answer.holding };
      answer.claim = [];
      return out;
    };
  }
  new CrimeWitnessService(sp, controller);
  return { on, heard, sent, asked, answer };
};

const realNow = Date.now;
let clock = 1_000_000;
const tick = (s: { on: Record<string, (e: unknown) => void> }, ms: number) => {
  clock += ms;
  s.on["update"](undefined);
};

test("the guest's game claims the market guard its scan names as a witness of its player's theft, once, scanning only its copies", () => {
  Date.now = () => clock;
  try {
    const s = seat(new Set([GUARD, CITIZEN]));
    tick(s, 1000);
    assert.deepEqual(s.asked[0], [GUARD, CITIZEN]);
    s.answer.claim = [GUARD];
    s.answer.holding = [GUARD];
    tick(s, 250);
    assert.deepEqual(s.sent.map((m) => [m.claim, m.purpose, m._refrId, m.quest, m.package, m.scene]), [[true, 4, GUARD, undefined, undefined, undefined]]);
    // the next scan names him again for the same crime: no second claim
    s.answer.claim = [GUARD];
    tick(s, 250);
    assert.equal(s.sent.length, 1);
  } finally {
    Date.now = realNow;
  }
});

test("a claimed guard is kept while he holds the crime, fights or talks to this player, and released after 10 quiet seconds; a new connection forgets him", () => {
  Date.now = () => clock;
  try {
    const puppets = new Set([GUARD]);
    const s = seat(puppets);
    s.answer.claim = [GUARD];
    s.answer.holding = [GUARD];
    tick(s, 1000);
    assert.equal(s.sent.length, 1);
    // the grant: he is no puppet here any more, and the scan is still asked of him as a held witness
    puppets.delete(GUARD);
    s.answer.holding = [];
    guardFights = true;
    tick(s, 5000);
    assert.deepEqual(s.asked[s.asked.length - 1], [GUARD]);
    guardFights = false;
    talking = true;
    tick(s, 5000);
    talking = false;
    tick(s, 9000);
    assert.equal(s.sent.length, 1);
    tick(s, 1000);
    assert.deepEqual(s.sent.map((m) => [m.claim, m.purpose, m._refrId]), [[true, 4, GUARD], [false, 4, GUARD]]);
    // a later crime: claimed again; then a new connection forgets the claim, and the next scan claims anew
    s.answer.claim = [GUARD];
    tick(s, 250);
    assert.equal(s.sent.length, 3);
    s.heard["connectionAccepted"](undefined);
    s.answer.claim = [GUARD];
    tick(s, 250);
    assert.equal(s.sent.length, 4);
  } finally {
    Date.now = realNow;
  }
});

test("a platform without the scan's export claims nothing", () => {
  Date.now = () => clock;
  try {
    const s = seat(new Set([GUARD]), false);
    tick(s, 1000);
    assert.deepEqual(s.sent, []);
  } finally {
    Date.now = realNow;
  }
});

test("a poll inside a quarter second asks nothing; a witness this game knows no server id of sends no claim and no release; one whose form is gone here counts as quiet", () => {
  Date.now = () => clock;
  try {
    const DYNAMIC = 0xff000123;
    const s = seat(new Set([GUARD, CITIZEN, DYNAMIC]));
    tick(s, 1000);
    const asked = s.asked.length;
    tick(s, 100);
    assert.equal(s.asked.length, asked);
    s.answer.claim = [DYNAMIC, CITIZEN];
    s.answer.holding = [];
    tick(s, 250);
    assert.deepEqual(s.sent.map((m) => [m.claim, m._refrId]), [[true, CITIZEN]]);
    // neither form is found here (no fight, no dialogue): both quiet, and after 10 s the citizen's release alone goes
    tick(s, 10000);
    assert.deepEqual(s.sent.map((m) => [m.claim, m._refrId]), [[true, CITIZEN], [false, CITIZEN]]);
  } finally {
    Date.now = realNow;
  }
});

test("a held witness is still scanned once he leaves high process, so his walk after this player out of its loaded cells keeps his claim", () => {
  Date.now = () => clock;
  try {
    const high = [GUARD, CITIZEN, 0x14];
    const s = seat(new Set([GUARD]), true, high);
    s.answer.claim = [GUARD];
    s.answer.holding = [GUARD];
    tick(s, 1000);
    assert.equal(s.sent.length, 1);
    // this player stepped into a house: the street unloaded here, the guard out of high process, walking his alarm
    // package to the door
    high.splice(0, high.length, CITIZEN, 0x14);
    for (let i = 0; i < 60; i++) {
      tick(s, 250);
      assert.ok(s.asked[s.asked.length - 1].includes(GUARD), `scan ${i} asked ${s.asked[s.asked.length - 1]}`);
    }
    assert.equal(s.sent.length, 1);
  } finally {
    Date.now = realNow;
  }
});
