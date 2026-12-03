// The turns a host's graph is owed on a pillar it was not showing (src/sync/owedTurns.ts): the other player turned
// the pillar while this game's player was far off, and this game's graph is put on the last side at once when the
// player arrives, with no play of the turns in between.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { settleUnwatched, sideAfter, slept } from "../src/sync/owedTurns";

const turn = (n: number) => ({ event: `Trigger0${n}`, until: `Turned0${n}` });

test("a pillar's turn leaves it on the next side, and the third on the first; another object's play names no side", () => {
  assert.deepStrictEqual([sideAfter(turn(1)), sideAfter({ event: "trigger02", until: "turned02" }), sideAfter(turn(3))], [2, 3, 1]);
  assert.strictEqual(sideAfter({ event: "Open", until: "Opened" }), undefined);
  // a trap's Trigger01 waits for another end than a pillar's
  assert.strictEqual(sideAfter({ event: "Trigger01", until: "Done" }), undefined);
});

test("two turns nobody here watched are one jump to the side the second leaves, and both are settled", () => {
  assert.deepStrictEqual(settleUnwatched([turn(3), turn(1)]), { jump: "StartState02", turns: [], settled: 2 });
  assert.deepStrictEqual(settleUnwatched([turn(1), turn(2)]), { jump: "StartState03", turns: [], settled: 2 });
});

test("one unwatched turn onto side 2 or 3 is the jump too, never a turn shown late", () => {
  assert.deepStrictEqual(settleUnwatched([turn(1)]), { jump: "StartState02", turns: [], settled: 1 });
  assert.deepStrictEqual(settleUnwatched([turn(2)]), { jump: "StartState03", turns: [], settled: 1 });
});

test("a last side of 1 has no jump: the graph goes to side 3 and the one turn from there is played", () => {
  assert.deepStrictEqual(settleUnwatched([turn(1), turn(2), turn(3)]), { jump: "StartState03", turns: [turn(3)], settled: 2 });
  // that turn alone starts from where the graph stands
  assert.deepStrictEqual(settleUnwatched([turn(3)]), { jump: undefined, turns: [turn(3)], settled: 0 });
});

test("turns that are not all a pillar's are played as they are, and no turns settle nothing", () => {
  const other = [{ event: "Open", until: "Opened" }, turn(1)];
  assert.deepStrictEqual(settleUnwatched(other), { jump: undefined, turns: other, settled: 0 });
  assert.deepStrictEqual(settleUnwatched([]), { jump: undefined, turns: [], settled: 0 });
});

test("a play that took seconds to end ran on a sleeping graph; a turn's own second did not", () => {
  assert.strictEqual(slept(10_000), true);
  assert.strictEqual(slept(1_000), false);
});
