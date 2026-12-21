// Another player's figure stops where its player stopped: applyMovement on a
// figure (src/sync/movementApply.ts) through its player's walk or run, the
// stop, and what follows, with the engine calls the figure takes recorded. The
// platform module is a stand-in loaded under its name; the figures and their
// natives are this file's, the apply is the module's own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type * as MovementModule from "../src/sync/movement";
import type { Movement, RunMode } from "../src/sync/movement";
import { markKnockedDown } from "../src/sync/knockState";
import { figureStops } from "../src/sync/figureStop";

const TAMRIEL = 0x3c;

// every property of the stand-in a function that returns the stand-in, so
// module-level reads load and a call made through it does nothing
const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const standIn = (own: Record<string, unknown>): any =>
  new Proxy(own, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const platform = standIn({
  storage: {},
  settings: {},
  Actor: { from: (f: any) => (f && typeof f.isDead === "function" ? f : null) },
  ObjectReference: { from: (f: unknown) => f ?? null },
  getActorLocomotion: () => null,
});

const Module = require("module");
const resolve = Module._resolveFilename;
// the platform under both names the client's modules import it by
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { applyMovement } = require("../src/sync/movement") as typeof MovementModule;

// the apply's clock: each sample lands this many ms after the one before, as
// a player's game sends them
const SPACING = 130;
let clock = 1_000_000;
Date.now = () => clock;

// each figure's setDontMove calls, in order
const holds: Array<[number, boolean]> = [];

// another player's figure standing in Tamriel, alive, unmounted, not seated;
// `own` overrides a native
const figureAt = (id: number, own: Record<string, unknown> = {}) => standIn({
  getFormID: () => id,
  getPositionX: () => 1000,
  getPositionY: () => 2000,
  getPositionZ: () => 0,
  getAngleX: () => 0,
  getAngleY: () => 0,
  getAngleZ: () => 90,
  getWorldSpace: () => ({ getFormID: () => TAMRIEL }),
  getParentCell: () => null,
  is3DLoaded: () => true,
  isDead: () => false,
  isOnMount: () => false,
  getSitState: () => 0,
  getActorValue: () => 0,
  isSprinting: () => false,
  isSneaking: () => false,
  isWeaponDrawn: () => false,
  getCombatTarget: () => null,
  getFurnitureReference: () => null,
  getActorValuePercentage: () => 1,
  getAnimationVariableBool: () => false,
  getAnimationVariableFloat: () => 0,
  setDontMove: (hold: boolean) => { holds.push([id, hold]); },
  ...own,
});

// the player's sample at x along its way east: moving at its mode's speed, or
// standing
const sample = (runMode: RunMode, x: number, extra: Partial<Movement> = {}): Movement => ({
  worldOrCell: TAMRIEL,
  pos: [x, 2000, 0],
  rot: [0, 0, 90],
  runMode,
  direction: 0,
  isInJumpState: false,
  isSneaking: false,
  isBlocking: false,
  isWeapDrawn: false,
  isDead: false,
  healthPercentage: 1,
  speed: runMode === "Running" ? 300 : runMode === "Walking" ? 90 : 0,
  ...extra,
});

// one sample applied to the figure, SPACING after the last
const apply = (figure: any, m: Movement, after = SPACING): void => {
  clock += after;
  applyMovement(figure, m);
};

const of = (id: number) => holds.filter(([who]) => who === id).map(([, hold]) => hold);

test("a figure whose player runs, then stops, has its own movement held still once, at the stop", () => {
  const ID = 0xff000101;
  const figure = figureAt(ID);
  apply(figure, sample("Running", 1000));
  apply(figure, sample("Running", 1039));
  assert.deepEqual(of(ID), [], "no hold while it runs");
  apply(figure, sample("Standing", 1060));
  assert.deepEqual(of(ID), [true], "held at the standing sample after the run");
  apply(figure, sample("Standing", 1060));
  assert.deepEqual(of(ID), [true], "held once");
});

test("a figure whose player walks, then stops, is held the same way", () => {
  const ID = 0xff000102;
  const figure = figureAt(ID);
  apply(figure, sample("Walking", 1000));
  apply(figure, sample("Walking", 1012));
  apply(figure, sample("Standing", 1018));
  assert.deepEqual(of(ID), [true]);
});

test("a figure whose player stops and at once runs on is released at the next moving sample", () => {
  const ID = 0xff000103;
  const figure = figureAt(ID);
  apply(figure, sample("Running", 1000));
  apply(figure, sample("Standing", 1030));
  assert.deepEqual(of(ID), [true]);
  apply(figure, sample("Running", 1060));
  assert.deepEqual(of(ID), [true, false], "released before it moves on");
  apply(figure, sample("Running", 1100));
  assert.deepEqual(of(ID), [true, false]);
});

test("a figure's hold ends with its window so its own turn on the spot comes back, and a dead, knocked or mounted figure is never held", () => {
  const ID = 0xff000104;
  const figure = figureAt(ID);
  apply(figure, sample("Running", 1000));
  apply(figure, sample("Standing", 1030));
  apply(figure, sample("Standing", 1030, { rot: [0, 0, 110] }), 300);
  assert.deepEqual(of(ID), [true], "still held 300 ms on");
  apply(figure, sample("Standing", 1030, { rot: [0, 0, 120] }), 600);
  assert.deepEqual(of(ID), [true, false], "released once the window ends");
  apply(figure, sample("Standing", 1030, { rot: [0, 0, 130] }));
  assert.deepEqual(of(ID), [true, false], "not held again while it stands");

  // a held figure whose player dies is released before the death applies
  const DYING = 0xff000105;
  const dying = figureAt(DYING);
  apply(dying, sample("Running", 1000));
  apply(dying, sample("Standing", 1030));
  apply(dying, sample("Standing", 1030, { isDead: true }));
  assert.deepEqual(of(DYING), [true, false]);

  // a figure something else moves at its stop: dead, knocked down, on a mount
  const DEAD = 0xff000106;
  const dead = figureAt(DEAD, { isDead: () => true });
  apply(dead, sample("Running", 1000));
  apply(dead, sample("Standing", 1030));
  const KNOCKED = 0xff000107;
  const knocked = figureAt(KNOCKED);
  apply(knocked, sample("Running", 1000));
  markKnockedDown(KNOCKED);
  apply(knocked, sample("Standing", 1030));
  const RIDER = 0xff000108;
  const rider = figureAt(RIDER, { isOnMount: () => true });
  apply(rider, sample("Running", 1000));
  apply(rider, sample("Standing", 1030));
  assert.deepEqual([of(DEAD), of(KNOCKED), of(RIDER)], [[], [], []]);
});

test("a held figure the engine is asked to mount is released at once, outside the apply, and only once", () => {
  const ID = 0xff000109;
  const figure = figureAt(ID);
  apply(figure, sample("Running", 1000));
  apply(figure, sample("Standing", 1030));
  assert.deepEqual(of(ID), [true]);
  const released: boolean[] = [];
  assert.equal(figureStops.release(ID, (hold) => { released.push(hold); }), true);
  assert.equal(figureStops.release(ID, (hold) => { released.push(hold); }), false);
  assert.deepEqual(released, [false]);
  apply(figure, sample("Standing", 1030), 900);
  assert.deepEqual(of(ID), [true], "the apply releases nothing it no longer holds");
});
