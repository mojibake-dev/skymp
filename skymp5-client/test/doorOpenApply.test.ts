// A door's open state as the view writes its record's isOpen (src/view/formView.ts, applyAll). Through ObjectReference
// SetOpen (56233), which opens a shut door by activating it, and a locked door's activation unlocks it. A write of an
// unchanged record once a second fought the engine of the game that changed the door itself: a cell's reset pass shuts
// and relocks a jail's door, the record still says open until that reset's report reaches the server, and the next
// reassert opened the door again, unlocked. The record's open is written when it changes, at the view's first apply and
// at each 3D load of the reference, never on a timer, as the record's lock is (ADR-073 step 3).
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type * as FrameCostModule from "../src/sync/frameCost";
import { LastWritten } from "../src/sync/frameCost";

const frameCost = require("../src/sync/frameCost") as typeof FrameCostModule & {
  openApplyDue?: (write: LastWritten<boolean>, isOpen: boolean, now: number, new3D: boolean) => boolean;
};

// a frame at 60 fps
const FRAME_MS = 16;

const due = (): NonNullable<typeof frameCost.openApplyDue> => {
  assert.equal(typeof frameCost.openApplyDue, "function", "sync/frameCost exports openApplyDue");
  return frameCost.openApplyDue!;
};

// the writes a span of frames makes of one record value, with no new 3D load
const writesOver = (write: LastWritten<boolean>, isOpen: boolean, from: number, to: number): number => {
  const openApplyDue = due();
  let n = 0;
  for (let now = from; now <= to; now += FRAME_MS) {
    if (openApplyDue(write, isOpen, now, false)) {
      n++;
    }
  }
  return n;
};

test("a view's first apply writes the record's open state", () => {
  const openApplyDue = due();
  assert.equal(openApplyDue(new LastWritten<boolean>(), false, 0, false), true);
  assert.equal(openApplyDue(new LastWritten<boolean>(), true, 0, true), true);
});

test("a door this game's engine shut is never opened again by its unchanged record", () => {
  const openApplyDue = due();
  const write = new LastWritten<boolean>();
  // the record says open at the bind
  assert.equal(openApplyDue(write, true, 0, true), true);
  // the reset pass shuts the door; its report takes ten seconds to reach the server, the record unchanged meanwhile
  assert.equal(writesOver(write, true, FRAME_MS, 10_000), 0);
});

test("the record's change is written at once, both ways (another player opens the door, then shuts it)", () => {
  const openApplyDue = due();
  const write = new LastWritten<boolean>();
  assert.equal(openApplyDue(write, false, 0, true), true);
  assert.equal(openApplyDue(write, true, 500, false), true);
  assert.equal(writesOver(write, true, 516, 3_000), 0);
  assert.equal(openApplyDue(write, false, 3_016, false), true);
  assert.equal(writesOver(write, false, 3_032, 6_000), 0);
});

test("a new 3D load of the reference writes the record again, changed or not", () => {
  const openApplyDue = due();
  const write = new LastWritten<boolean>();
  assert.equal(openApplyDue(write, true, 0, true), true);
  assert.equal(writesOver(write, true, FRAME_MS, 5_000), 0);
  assert.equal(openApplyDue(write, true, 5_016, true), true);
});
