// A cell's reset pass resets every reference at once (Whiterun's jail: 621 in one 10 ms pass), and each reset goes to
// the server as a record call through the record bucket (32 a second after a burst of 128, the server's own record
// budget), queued in the engine's order. A door's reset late in that order reached the server about 14 s after the
// pass, and until then a guest's game showed the server's stale lock on the door (a re-arrested prisoner's cell door
// stood unlocked that long). A door's reset goes to the head of the queue, after the doors already there, so every
// door rides the first burst and the doors keep the engine's order among themselves (src/sync/resetOrder.ts).
import { test } from "node:test";
import * as assert from "node:assert/strict";

const order = ((): { resetGoesFirst?: (family: string, baseType: number | undefined, doorType: number) => boolean; firstSlot?: (queue: ReadonlyArray<{ first?: boolean }>) => number } => {
  try {
    return require("../src/sync/resetOrder");
  } catch (e) {
    return {};
  }
})();

const DOOR = 29;
const CONTAINER = 28;
const BURST = 128;

const resetGoesFirst = () => {
  assert.equal(typeof order.resetGoesFirst, "function", "sync/resetOrder exports resetGoesFirst");
  return order.resetGoesFirst!;
};
const firstSlot = () => {
  assert.equal(typeof order.firstSlot, "function", "sync/resetOrder exports firstSlot");
  return order.firstSlot!;
};

test("only a door's reset goes first", () => {
  const goes = resetGoesFirst();
  assert.equal(goes("reset", DOOR, DOOR), true);
  assert.equal(goes("reset", CONTAINER, DOOR), false);
  assert.equal(goes("reset", undefined, DOOR), false);
  assert.equal(goes("ref", DOOR, DOOR), false);
});

test("a door's reset is put after the doors ahead and before every other call", () => {
  const slot = firstSlot();
  assert.equal(slot([]), 0);
  assert.equal(slot([{}, {}, {}]), 0);
  assert.equal(slot([{ first: true }, { first: true }, {}, {}]), 2);
  assert.equal(slot([{ first: true }, { first: true }]), 2);
});

test("a door reset late in a 621-reference pass rides the first burst", () => {
  const goes = resetGoesFirst();
  const slot = firstSlot();
  const queue: { id: number; first?: boolean }[] = [];
  for (let i = 0; i < 621; i++) {
    const isDoor = i === 580 || i === 300;
    const entry = { id: i, first: goes("reset", isDoor ? DOOR : 34, DOOR) };
    if (entry.first) {
      queue.splice(slot(queue), 0, entry);
    } else {
      queue.push(entry);
    }
  }
  assert.deepEqual(queue.slice(0, 2).map((e) => e.id), [300, 580]);
  assert.ok(queue.findIndex((e) => e.id === 580) < BURST);
  assert.equal(queue.length, 621);
});
