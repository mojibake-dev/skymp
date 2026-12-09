// Another player's figure crouches with its player on this game through applyMovement itself
// (src/sync/movementApply.ts, ADR-094). The graph takes SneakStart and SneakStop as before; the engine's own sneaking
// test reads the actor's ActorState1 sneaking bit, never the graph, so the figure is given the report's crouch through
// the platform's setFigureSneaking (its forceSneak, which the engine's actor update turns into that bit; the stand-in
// below writes the bit at once). This seat's clone and an NPC puppet keep the engine's own bit. The platform module
// is a stand-in loaded under its name; the actors, their graphs and their bits are this file's.
import { test, mock } from "node:test";
import * as assert from "node:assert/strict";
import type * as MovementApplyModule from "../src/sync/movementApply";
import type { Movement } from "../src/sync/movement";

const TAMRIEL = 0x3c;
// applySneaking tells a disagreeing graph again at most this often
const RESEND_MS = 1000;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const standIn = (own: Record<string, unknown>): any =>
  new Proxy(own, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

let clock = 1_000_000;
mock.method(Date, "now", () => clock);

// one actor as this game's engine holds it: its graph's IsSneaking follows the SneakStart and SneakStop it takes
// (never, while `refusesSneak`, as a graph with magic readied), and its ActorState1 sneaking bit, which
// Actor.isSneaking reads, is what setFigureSneaking wrote to it, off at its making
interface Engine {
  actor: any;
  graphSneaking: boolean;
  bit: boolean;
  refusesSneak: boolean;
}
// the actor each id names now; a figure made anew under an old id replaces it
const live = new Map<number, Engine>();
const make = (id: number, refusesSneak = false): Engine => {
  const e: Engine = { actor: null, graphSneaking: false, bit: false, refusesSneak };
  e.actor = standIn({
    getFormID: () => id,
    getPositionX: () => 1000,
    getPositionY: () => 2000,
    getPositionZ: () => 400,
    getAngleX: () => 0,
    getAngleY: () => 0,
    getAngleZ: () => 90,
    getWorldSpace: () => ({ getFormID: () => TAMRIEL }),
    getParentCell: () => null,
    is3DLoaded: () => true,
    isDead: () => false,
    isSprinting: () => false,
    isSneaking: () => e.bit,
    isWeaponDrawn: () => false,
    getCombatTarget: () => null,
    getFurnitureReference: () => null,
    getSitState: () => 0,
    getActorValue: () => 0,
    getActorValuePercentage: () => 1,
    getAnimationVariableBool: (name: string) => (name === "IsSneaking" ? e.graphSneaking : false),
    getAnimationVariableFloat: () => 0,
  });
  live.set(id, e);
  return e;
};

// the graph events sent and the setFigureSneaking calls made, in order
const events: Array<[number, string]> = [];
const flags: Array<[number, boolean]> = [];
// the console lines printed
const lines: string[] = [];
const platform = standIn({
  storage: {},
  settings: { "skymp5-client": {} },
  Actor: { from: (f: any) => (f && typeof f.isDead === "function" ? f : null) },
  ObjectReference: { from: (f: unknown) => f ?? null },
  Debug: {
    sendAnimationEvent: (ac: any, name: string) => {
      const id = ac.getFormID();
      events.push([id, name]);
      const e = live.get(id);
      if (e && !e.refusesSneak && (name === "SneakStart" || name === "SneakStop")) {
        e.graphSneaking = name === "SneakStart";
      }
    },
  },
  setFigureSneaking: (id: number, sneaking: boolean) => {
    flags.push([id, sneaking]);
    const e = live.get(id);
    if (e) {
      e.bit = sneaking;
    }
    return true;
  },
  setPuppetLocomotion: () => true,
  getActorLocomotion: () => null,
  getCollision: () => true,
  setCollision: () => {},
  getBodyClass: () => null,
  printConsole: (...args: unknown[]) => { lines.push(args.map(String).join(" ")); },
});

const Module = require("module");
const resolve = Module._resolveFilename;
// the platform under both names the client's modules import it by
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { applyMovement } = require("../src/sync/movementApply") as typeof MovementApplyModule;

// a player's report standing still, crouched or not
const report = (isSneaking: boolean): Movement => ({
  worldOrCell: TAMRIEL,
  pos: [1000, 2000, 400],
  rot: [0, 0, 90],
  runMode: "Standing",
  direction: 0,
  isInJumpState: false,
  isSneaking,
  isBlocking: false,
  isWeapDrawn: false,
  isDead: false,
  healthPercentage: 1,
  speed: 0,
});

const sneakEvents = (id: number) => events.filter(([at, name]) => at === id && name.startsWith("Sneak")).map(([, name]) => name);
const flagsOf = (id: number) => flags.filter(([at]) => at === id).map(([, sneaking]) => sneaking);

test("a figure's crouch sets its sneaking bit on this game and its stand clears it, its graph told as before", () => {
  const FIGURE = 0xff000101;
  const fig = make(FIGURE);
  applyMovement(fig.actor, report(true));
  assert.deepEqual(sneakEvents(FIGURE), ["SneakStart"]);
  assert.deepEqual(flagsOf(FIGURE), [true]);
  assert.equal(fig.bit, true, "the bit the engine's sneaking test reads");
  // an unchanged report with the graph crouched: nothing again
  clock += 100;
  applyMovement(fig.actor, report(true));
  assert.deepEqual(flagsOf(FIGURE), [true]);
  clock += 100;
  applyMovement(fig.actor, report(false));
  assert.deepEqual(sneakEvents(FIGURE), ["SneakStart", "SneakStop"]);
  assert.deepEqual(flagsOf(FIGURE), [true, false]);
  assert.equal(fig.bit, false);
});

test("this seat's clone and an NPC puppet crouch by their graphs alone; only another player's figure takes the bit", () => {
  const CLONE = 0xff000102;
  const PUPPET = 0xff000103;
  const FIGURE = 0xff000104;
  const clone = make(CLONE);
  const puppet = make(PUPPET);
  const fig = make(FIGURE);
  flags.length = 0;
  applyMovement(clone.actor, report(true), true);
  applyMovement(puppet.actor, report(true), false, true);
  applyMovement(fig.actor, report(true));
  assert.deepEqual(sneakEvents(CLONE), ["SneakStart"]);
  assert.deepEqual(sneakEvents(PUPPET), ["SneakStart"]);
  assert.deepEqual(sneakEvents(FIGURE), ["SneakStart"]);
  assert.deepEqual(flags, [[FIGURE, true]]);
  assert.equal(clone.bit, false);
  assert.equal(puppet.bit, false);
});

test("a figure made anew takes its crouch again: under a new id at its first report, under its old id when its fresh graph is told again", () => {
  const OLD = 0xff000105;
  const NEW = 0xff000106;
  const first = make(OLD);
  applyMovement(first.actor, report(true));
  assert.deepEqual(flagsOf(OLD), [true]);
  // made anew under a new id, its bit off
  clock += 100;
  const renewed = make(NEW);
  applyMovement(renewed.actor, report(true));
  assert.deepEqual(flagsOf(NEW), [true]);
  assert.equal(renewed.bit, true);
  // made anew under the old id: a fresh graph and a bit off, the report unchanged
  clock += RESEND_MS;
  const again = make(OLD);
  applyMovement(again.actor, report(true));
  assert.deepEqual(sneakEvents(OLD), ["SneakStart", "SneakStart"]);
  assert.deepEqual(flagsOf(OLD), [true, true]);
  assert.equal(again.bit, true);
});

test("a figure whose graph never takes the crouch (magic readied) is told again once a second though its bit reads sneaking", () => {
  const FIGURE = 0xff000107;
  const fig = make(FIGURE, true);
  applyMovement(fig.actor, report(true));
  assert.equal(fig.bit, true);
  assert.equal(fig.actor.isSneaking(), true);
  clock += RESEND_MS / 2;
  applyMovement(fig.actor, report(true));
  assert.deepEqual(sneakEvents(FIGURE), ["SneakStart"]);
  clock += RESEND_MS / 2;
  applyMovement(fig.actor, report(true));
  assert.deepEqual(sneakEvents(FIGURE), ["SneakStart", "SneakStart"]);
  assert.deepEqual(flagsOf(FIGURE), [true, true]);
});

test("on a platform without setFigureSneaking a figure crouches by its graph alone, said once; a throwing one is said and the graph still told", () => {
  const own = platform.setFigureSneaking;
  const BARE = 0xff000108;
  const THROWN = 0xff000109;
  try {
    platform.setFigureSneaking = undefined;
    const bare = make(BARE);
    applyMovement(bare.actor, report(true));
    clock += 100;
    applyMovement(bare.actor, report(false));
    assert.deepEqual(sneakEvents(BARE), ["SneakStart", "SneakStop"]);
    assert.equal(lines.filter((l) => l.includes("this platform has no setFigureSneaking")).length, 1);
    platform.setFigureSneaking = () => {
      throw new Error("refused");
    };
    const thrown = make(THROWN);
    applyMovement(thrown.actor, report(true));
    assert.deepEqual(sneakEvents(THROWN), ["SneakStart"]);
    assert.equal(lines.filter((l) => l.includes("figure ff000109: setFigureSneaking threw: Error: refused")).length, 1);
  } finally {
    platform.setFigureSneaking = own;
  }
});
