// A mount in a game that does not simulate the horse (ADR-073 decision 6), two
// rules at their seams: the view's apply of a rider's figure (movementApply.ts)
// and the puppet pass on the horse's copy (PuppetService.reconcile), both from
// the word's table (src/sync/mountPose.ts). The platform module is a stand-in
// loaded under its name, as collisionHoldMovement.test.ts loads it.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type * as MovementModule from "../src/sync/movement";
import type { Movement } from "../src/sync/movement";
import { askMount, endMountAsk, mountHeld, setRidden } from "../src/sync/mountPose";
import type { PuppetService as PuppetServiceClass } from "../src/services/services/puppetService";

// c1's horse 68d74 in Tamriel 3c, c1's figure on this game 0xff000b63, this
// seat's own player 0x14
const HORSE = 0x68d74;
const RIDER = 0xff000b63;
const LOCAL = 0x14;
const TAMRIEL = 0x3c;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const standIn = (own: Record<string, unknown>): any =>
  new Proxy(own, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

// the native puppet flag per actor, and the setPuppet calls made
const flagged = new Map<number, boolean>();
const puppetCalls: Array<[number, boolean]> = [];
// the calls as a fresh list, so no assertion's narrowing of the array follows the next read
const setPuppetCalls = (): Array<[number, boolean]> => puppetCalls.slice();
const platform = standIn({
  storage: {},
  settings: { "skymp5-client": {} },
  Actor: { from: (f: any) => (f && typeof f.isDead === "function" ? f : null) },
  ObjectReference: { from: (f: unknown) => f ?? null },
  Game: { getFormEx: (id: number) => actors.get(id) ?? null },
  getCollision: () => true,
  setCollision: () => {},
  getActorLocomotion: () => null,
  isPuppet: (id: number) => flagged.get(id) ?? false,
  setPuppet: (id: number, puppet: boolean) => {
    puppetCalls.push([id, puppet]);
    flagged.set(id, puppet);
    return true;
  },
});

const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { applyMovement } = require("../src/sync/movement") as typeof MovementModule;

// an actor standing in Tamriel at `pos`, with every move of ours recorded
const actors = new Map<number, any>();
const movesOf = (id: number) => moves.get(id) ?? [];
const moves = new Map<number, string[]>();
const actorAt = (id: number, pos: [number, number, number]) => {
  const done: string[] = [];
  moves.set(id, done);
  const ac = standIn({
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
    getSitState: () => 0,
    blockActivation: () => done.push("blockActivation"),
    keepOffsetFromActor: () => done.push("keepOffset"),
    translateTo: () => done.push("translateTo"),
    setPosition: (x: number, y: number) => done.push(`setPosition ${Math.round(x)} ${Math.round(y)}`),
    setAngle: () => done.push("setAngle"),
  });
  actors.set(id, ac);
  return ac;
};

// a standing record of the figure, 400 units from where its copy stands
const record = (cell = TAMRIEL): Movement => ({
  worldOrCell: cell,
  pos: [1400, 2000, 400],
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
});

test("a rider's figure takes no move of ours from the moment this game asks the engine to mount it, until the word names no rider", () => {
  const figure = actorAt(RIDER, [1000, 2000, 400]);
  // before the ask, the record moves the figure as before
  applyMovement(figure, record());
  assert.ok(movesOf(RIDER).includes("translateTo"));
  // the same list: the actor's moves are pushed here
  movesOf(RIDER).splice(0);

  // the word names it the rider, and this game asks the engine to mount it
  setRidden(HORSE, RIDER);
  askMount(RIDER, HORSE);
  assert.equal(mountHeld(RIDER), true);
  // a fresh sample, a settle, a jump's landing and a record from another cell:
  // none of them moves, turns, places, blocks or respawns the figure
  applyMovement(figure, record());
  applyMovement(figure, record(), false, false, true);
  applyMovement(figure, { ...record(), placed: true });
  assert.doesNotThrow(() => applyMovement(figure, record(0x4a)));
  assert.deepEqual(movesOf(RIDER), []);

  // another figure, nobody's rider: moved as before
  const other = actorAt(0xff000c07, [1000, 2000, 400]);
  applyMovement(other, record());
  assert.ok(movesOf(0xff000c07).includes("translateTo"));

  // the word names nobody: the record moves the figure again
  setRidden(HORSE, 0);
  assert.equal(mountHeld(RIDER), false);
  applyMovement(figure, record());
  assert.ok(movesOf(RIDER).includes("translateTo"));
});

test("the hold is the word's with the ask: an ask the word does not back holds nothing, and the word alone holds nothing", () => {
  setRidden(HORSE, 0);
  endMountAsk(RIDER);
  // the word names another rider of this horse: the earlier ask holds nothing
  setRidden(HORSE, 0xff000c07);
  askMount(RIDER, HORSE);
  assert.equal(mountHeld(RIDER), false);
  assert.equal(mountHeld(0xff000c07), false);
  // the seat gives an ask up (the engine refused it): nothing is held
  setRidden(HORSE, RIDER);
  askMount(RIDER, HORSE);
  assert.equal(mountHeld(RIDER), true);
  endMountAsk(RIDER);
  assert.equal(mountHeld(RIDER), false);
  setRidden(HORSE, 0);
});

test("this game's copy of a ridden horse stays live: never demoted by the puppet pass, lifted when it was a puppet, hosted by nobody", () => {
  actorAt(HORSE, [18400, -11080, -4610]);
  flagged.set(HORSE, true);
  puppetCalls.splice(0);
  const hosted: Array<[number, boolean]> = [];
  const listeners: Record<string, unknown> = {
    RemoteServer: standIn({ getWorldModel: () => ({ forms: [] }) }),
    SceneClaimService: standIn({ holdsScene: () => false }),
    CrimeWitnessService: standIn({ claimFight: () => {} }),
    HostService: standIn({
      isMineLocal: () => false,
      markHosted: (id: number, here: boolean) => hosted.push([id, here]),
      cellAttachedFor: () => true,
    }),
  };
  const controller: any = {
    on: () => {},
    once: () => {},
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: (cls: { name: string }) => listeners[cls.name],
  };
  const service = new (require("../src/services/services/puppetService") as { PuppetService: typeof PuppetServiceClass }).PuppetService(platform as any, controller as any);

  // not ridden here: the pass makes a copy nobody hosts a puppet, as before
  service.reconcile(HORSE);
  assert.deepEqual(puppetCalls, []);

  // ridden by a player whose game simulates it: the copy is lifted, once
  setRidden(HORSE, RIDER);
  service.reconcile(HORSE);
  service.reconcile(HORSE);
  assert.deepEqual(puppetCalls, [[HORSE, false]]);
  assert.deepEqual(hosted.filter(([id]) => id === HORSE).map(([, here]) => here), [false, false, false]);

  // nobody rides it: the next pass makes the copy a puppet again
  puppetCalls.splice(0);
  setRidden(HORSE, 0);
  service.reconcile(HORSE);
  assert.deepEqual(puppetCalls, [[HORSE, true]]);

  // this seat's own ride is the host's path, not this rule: a copy that is not
  // hosted here is not lifted for it
  puppetCalls.splice(0);
  flagged.set(HORSE, false);
  setRidden(HORSE, LOCAL);
  service.reconcile(HORSE);
  assert.deepEqual(setPuppetCalls().filter(([, puppet]) => !puppet), []);
  setRidden(HORSE, 0);
});

test("another figure's landing never lands inside a ridden horse: the apply moves the landing out to the horse's radius", () => {
  actorAt(HORSE, [1400, 2000, 400]);
  setRidden(HORSE, RIDER);
  // a third player's figure lands (a placed record) 100 units from the
  // ridden horse's root, on the way to a point inside its radius
  const third = actorAt(0xff000c07, [1000, 2000, 400]);
  applyMovement(third, { ...record(), pos: [1300, 2000, 400], placed: true });
  assert.equal(movesOf(0xff000c07)[0], "setPosition 1220 2000");
  // a rider's own figure is never moved out of its own horse
  setRidden(HORSE, 0);
});
