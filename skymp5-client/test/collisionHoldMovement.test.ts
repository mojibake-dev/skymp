// An actor's collisions-disabled flag through the movement module's own
// exports (src/sync/movement.ts): getMovement's sample (movementGet.ts) and
// applyMovement on another game's copy (movementApply.ts), as a player in
// tcl's noclip stops in the air and walks back down. The platform module is
// a stand-in loaded under its name; the references and the two collision
// natives are this file's, and the sample and the apply are the modules' own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type * as MovementModule from "../src/sync/movement";
import type { Movement } from "../src/sync/movement";

const PLAYER = 0x14;
const FIGURE = 0xff000001;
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

// the engine's flag per reference, and the setCollision calls made
const collides = new Map<number, boolean>();
const setCalls: Array<[number, boolean]> = [];
const platform = standIn({
  storage: {},
  settings: {},
  Actor: { from: (f: any) => (f && typeof f.isDead === "function" ? f : null) },
  ObjectReference: { from: (f: unknown) => f ?? null },
  getCollision: (id: number) => collides.get(id) ?? true,
  setCollision: (id: number, collision: boolean) => { setCalls.push([id, collision]); },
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
// the movement module's own exports, which the view calls
const { getMovement, applyMovement } = require("../src/sync/movement") as typeof MovementModule;

// an actor standing in Tamriel at `pos`
const actorAt = (id: number, pos: [number, number, number]) => standIn({
  getFormID: () => id,
  getPositionX: () => pos[0],
  getPositionY: () => pos[1],
  getPositionZ: () => pos[2],
  getAngleX: () => 0,
  getAngleY: () => 0,
  getAngleZ: () => 0,
  getWorldSpace: () => ({ getFormID: () => TAMRIEL }),
  getParentCell: () => null,
  is3DLoaded: () => true,
  isDead: () => false,
  isSprinting: () => false,
  isSneaking: () => false,
  isWeaponDrawn: () => false,
  getCombatTarget: () => null,
  getFurnitureReference: () => null,
  getActorValuePercentage: () => 1,
  getAnimationVariableBool: () => false,
  getAnimationVariableFloat: () => 0,
});

// a sample of the player standing 400 units up, as its game reports it
const record = (collisionsDisabled?: boolean): Movement => ({
  worldOrCell: TAMRIEL,
  pos: [1000, 2000, 400],
  rot: [0, 0, 90],
  runMode: "Standing",
  direction: 0,
  isInJumpState: false,
  isSneaking: false,
  isBlocking: false,
  isWeapDrawn: false,
  isDead: false,
  healthPercentage: 1,
  speed: 0,
  ...(collisionsDisabled ? { collisionsDisabled } : {}),
});

test("the player's sample carries collisionsDisabled while tcl's noclip has its collisions off, and drops it once they are back", () => {
  const player = actorAt(PLAYER, [1000, 2000, 400]);
  collides.set(PLAYER, false);
  assert.equal(getMovement(player).collisionsDisabled, true);
  collides.set(PLAYER, true);
  assert.equal(getMovement(player).collisionsDisabled, undefined);
});

test("another game's figure of that player stops falling while its record carries the flag, and collides again once the record drops it", () => {
  const figure = actorAt(FIGURE, [1000, 2000, 400]);
  setCalls.length = 0;
  applyMovement(figure, record(true));
  applyMovement(figure, record(true));
  assert.deepEqual(setCalls, [[FIGURE, false]]);
  applyMovement(figure, record());
  assert.deepEqual(setCalls, [[FIGURE, false], [FIGURE, true]]);
  // this seat's own clone is its own player's: untouched
  setCalls.length = 0;
  applyMovement(figure, record(true), true);
  assert.deepEqual(setCalls, []);
});
