// A kept last animation's re-apply at a 3D load (src/sync/reapplyGate.ts): a
// guest's copy of a pillar takes the record's turn when its 3D comes; the
// host's own graph is its script's, and a turn its script made that the seam
// answered at once is played there in the script's order by the turns owed
// to that graph (ObjectAnimationService), never by this re-apply.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { reapplyNow } from "../src/sync/reapplyGate";

test("a guest's kept turn plays when the pillar's 3D loads", () => {
  assert.strictEqual(reapplyNow({ hostedHere: false, viewPending: false }), true);
});

test("a record still being applied waits: its own play shows the view", () => {
  assert.strictEqual(reapplyNow({ hostedHere: false, viewPending: true }), false);
  assert.strictEqual(reapplyNow({ hostedHere: true, viewPending: true }), false);
});

test("the host's own graph is its script's: nothing kept is re-applied there at a 3D load, a relayed turn or one its own script made that the seam answered at once (the turns owed to the host's graph play that one)", () => {
  assert.strictEqual(reapplyNow({ hostedHere: true, viewPending: false }), false);
});
