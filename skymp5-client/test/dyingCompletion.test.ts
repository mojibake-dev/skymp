// The completion of a killed copy's dying death, asked each update (src/sync/dyingCompletion.ts), JS state alone.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { DYING_ASK_MS, asksAgain } from "../src/sync/dyingCompletion";

test("the seat asks again within the engine's dying timer and stops past it", () => {
  assert.strictEqual(asksAgain(0), true);
  assert.strictEqual(asksAgain(DYING_ASK_MS - 1), true);
  assert.strictEqual(asksAgain(DYING_ASK_MS), false);
  assert.strictEqual(asksAgain(Number.NaN), false);
  assert.strictEqual(asksAgain(-5), false);
});
