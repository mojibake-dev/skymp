// A force-greet's approach on this game (src/sync/forceGreet.ts).
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { ForceGreetApproaches } from "../src/sync/forceGreet";

const guard = 0xdc9e4;

test("a guest walking up to the gate guard, whose host reports his force-greet running with a reach of 500, claims him once inside 500", () => {
  const approaches = new ForceGreetApproaches();
  assert.equal(approaches.claim(guard, 500, 900, false), false);
  assert.equal(approaches.claim(guard, 500, 450, false), true);
  assert.equal(approaches.claim(guard, 500, 400, false), false);
});

test("a guest who walked away from the guard and comes back is greeted again, and none is claimed while a claim or a dialogue is under way or with no reach", () => {
  const approaches = new ForceGreetApproaches();
  assert.equal(approaches.claim(guard, 500, 450, false), true);
  assert.equal(approaches.claim(guard, 500, 800, false), false);
  assert.equal(approaches.claim(guard, 500, 450, true), false);
  assert.equal(approaches.claim(guard, 500, 450, false), true);
  assert.equal(approaches.claim(0xdc9e5, 0, 10, false), false);
});
