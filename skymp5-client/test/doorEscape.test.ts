// A jailed player's escape at a door, asked at this game's own player's press (src/sync/doorEscape.ts), JS state alone.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { asksEscapeAtPress } from "../src/sync/doorEscape";

test("this game's own player pressing a door asks the engine's escape at it", () => {
  assert.equal(asksEscapeAtPress(0x14, true), true);
});

test("another actor's press of a door asks no escape: a guard's, or a figure's of another player", () => {
  assert.equal(asksEscapeAtPress(0x39fe4, true), false);
  assert.equal(asksEscapeAtPress(0xff000cb9, true), false);
});

test("the player's press of anything but a door asks no escape", () => {
  assert.equal(asksEscapeAtPress(0x14, false), false);
});
