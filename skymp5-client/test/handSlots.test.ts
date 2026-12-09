// A weapon's equip slot read against the engine's default hand slots (src/sync/handSlots.ts), JS state alone.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { isBothHandsSlot } from "../src/sync/handSlots";

// Skyrim.esm's DOBJ keys RHEQ, LHEQ and EHEQ, and the EQUP records' PNAM parents
const HANDS = { right: 0x13f42, left: 0x13f43, either: 0x13f44 };

test("a slot whose parents are the right and left hands, and that is not the either-hand slot, is both hands", () => {
  assert.equal(isBothHandsSlot({ id: 0x13f45, parents: [0x13f43, 0x13f42] }, HANDS), true);
  // the rule, not an id: a plugin's own two-handed slot with the same parents is both hands too
  assert.equal(isBothHandsSlot({ id: 0x5000801, parents: [0x13f42, 0x13f43] }, HANDS), true);
});

test("the either-hand slot has the same two parents and is not both hands", () => {
  assert.equal(isBothHandsSlot({ id: 0x13f44, parents: [0x13f43, 0x13f42] }, HANDS), false);
});

test("a slot of one hand, or of no parent, is not both hands", () => {
  assert.equal(isBothHandsSlot({ id: 0x141e8, parents: [0x13f43] }, HANDS), false);
  assert.equal(isBothHandsSlot({ id: 0x13f42, parents: [] }, HANDS), false);
  assert.equal(isBothHandsSlot({ id: 0x9, parents: [0x13f42, 0x13f42] }, HANDS), false);
});

test("no slot, or no default hand slots read, is not both hands", () => {
  assert.equal(isBothHandsSlot(null, HANDS), false);
  assert.equal(isBothHandsSlot({ id: 0x13f45, parents: [0x13f43, 0x13f42] }, null), false);
  assert.equal(isBothHandsSlot({ id: 0x13f45, parents: [0x13f43, 0x13f42] }, { right: 0, left: 0, either: 0 }), false);
});
