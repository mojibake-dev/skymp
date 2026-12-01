// An actor's collisions-disabled flag on its sample and on another game's
// copy of it (src/sync/collisionHold.ts), JS state alone.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { CollisionHolds, collisionStep, sampledCollisionsDisabled } from "../src/sync/collisionHold";

const FIGURE = 0xff000001;
const SEATED = 0xff000002;

test("a sample carries collisionsDisabled while the actor's engine has its collisions off, and nothing while it collides", () => {
  assert.equal(sampledCollisionsDisabled(false), true);
  assert.equal(sampledCollisionsDisabled(true), undefined);
});

test("a record with the flag disables its copy's collisions once, and the record without it enables them again", () => {
  assert.equal(collisionStep(true, false), "disable");
  assert.equal(collisionStep(true, true), "keep");
  assert.equal(collisionStep(false, true), "enable");
  assert.equal(collisionStep(false, false), "keep");

  const holds = new CollisionHolds();
  const calls: Array<[number, boolean]> = [];
  const set = (id: number, collision: boolean) => { calls.push([id, collision]); };
  // the player stops in the air: its copy stops falling
  assert.equal(holds.apply(FIGURE, true, set), "disable");
  assert.equal(holds.apply(FIGURE, true, set), "keep");
  // it walks back down: the copy collides again
  assert.equal(holds.apply(FIGURE, false, set), "enable");
  assert.equal(holds.apply(FIGURE, false, set), "keep");
  assert.deepEqual(calls, [[FIGURE, false], [FIGURE, true]]);
});

test("a copy this rule never disabled keeps its own collisions under a record without the flag (a seated copy's)", () => {
  const holds = new CollisionHolds();
  const calls: Array<[number, boolean]> = [];
  assert.equal(holds.apply(SEATED, false, (id, collision) => { calls.push([id, collision]); }), "keep");
  assert.deepEqual(calls, []);
});
