// A shown frame's rules (src/sync/shownFrame.ts): which relayed animation answers this game's own player's press, the
// message its copy's graph state travels in, and which frame the owner's owed turns are settled with.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { PRESS_FRAME_MS, answersOwnPress, forgetPresses, frameMessage, frameSettles, newerFrame, notePress, pressedAt, waitEndOf } from "../src/sync/shownFrame";

const FRAME = "4e80010100000013005275696e7350757a7a6c6550696c6c617230312a0000000000";

test("a relayed animation within ten seconds of this game's own press of the object answers that press; one with no press, or long after it, does not", () => {
  assert.strictEqual(answersOwnPress(1000, 1400), true);
  assert.strictEqual(answersOwnPress(1000, 1000 + PRESS_FRAME_MS), true);
  assert.strictEqual(answersOwnPress(1000, 1001 + PRESS_FRAME_MS), false);
  assert.strictEqual(answersOwnPress(undefined, 1400), false);
  // a press noted after the relay is another press
  assert.strictEqual(answersOwnPress(2000, 1400), false);
});

test("a press is held by its reference", () => {
  forgetPresses();
  assert.strictEqual(pressedAt(0xaa8cb), undefined);
  notePress(0xaa8cb, 5000);
  notePress(0xaa8cc, 6000);
  assert.deepStrictEqual([pressedAt(0xaa8cb), pressedAt(0xaa8cc), pressedAt(0xaa8cd)], [5000, 6000, undefined]);
});

test("the presses held are bounded: past the bound the set starts over with the new press", () => {
  forgetPresses();
  for (let i = 0; i < 64; i++) {
    notePress(0x1000 + i, i);
  }
  assert.strictEqual(pressedAt(0x1000), 0);
  // a press of a reference already held takes no room
  notePress(0x1000, 100);
  assert.strictEqual(pressedAt(0x1001), 1);
  notePress(0x2000, 200);
  assert.deepStrictEqual([pressedAt(0x1000), pressedAt(0x1001), pressedAt(0x2000)], [undefined, undefined, 200]);
});

test("a latent animation's relay names the event its wait ends on behind the animation's own; a relay with none is no latent call", () => {
  assert.strictEqual(waitEndOf(["Trigger01", "Turned01"]), "Turned01");
  assert.strictEqual(waitEndOf(["Open"]), undefined);
  assert.strictEqual(waitEndOf(["Open", ""]), undefined);
  assert.strictEqual(waitEndOf(["Open", 3]), undefined);
});

test("the frame travels as the relay this game's copy played, by its own pair and event, with the copy's graph state and nothing of a script's own call", () => {
  assert.deepStrictEqual(frameMessage(0xaa8cb, "Trigger01", FRAME), {
    t: 75, epoch: 0, selfId: 0xaa8cb, cls: "ObjectReference", fn: "PlayAnimation", args: ["Trigger01"],
    caller: "", handler: "", latent: false, graph: FRAME,
  });
});

test("the owner keeps the newer frame of an object by its sequence", () => {
  const older = { event: "Trigger01", seq: 4, graph: "00" };
  const newer = { event: "Trigger02", seq: 5, graph: FRAME };
  assert.strictEqual(newerFrame(undefined, older), older);
  assert.strictEqual(newerFrame(older, newer), newer);
  assert.strictEqual(newerFrame(newer, older), newer);
});

test("a frame stands for the owed turns when it shows the object after the last of them, whatever the event's case", () => {
  const owed = [{ event: "Trigger02" }, { event: "trigger03" }];
  assert.strictEqual(frameSettles(owed, { event: "Trigger03", seq: 7, graph: FRAME }), true);
  assert.strictEqual(frameSettles(owed, { event: "Trigger02", seq: 6, graph: FRAME }), false);
  assert.strictEqual(frameSettles(owed, undefined), false);
  assert.strictEqual(frameSettles([], { event: "Trigger03", seq: 7, graph: FRAME }), false);
});
