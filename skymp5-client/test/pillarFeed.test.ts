// The turns a grant feeds a puzzle pillar's script (src/sync/pillarFeed.ts): the game that takes the pillar's cell
// feeds its own script the turns from the side it stands on to the side the record's last event names.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { turnsToFeed } from "../src/sync/pillarFeed";

test("a grant feeds a pillar's script the turns from its side on to the record's", () => {
  assert.equal(turnsToFeed({ scriptSide: 1, recordSide: 2, recordApplied: false }), 1);
  assert.equal(turnsToFeed({ scriptSide: 1, recordSide: 3, recordApplied: false }), 2);
  assert.equal(turnsToFeed({ scriptSide: 3, recordSide: 1, recordApplied: false }), 1);
});

test("a script that stands on the record's side is fed no turn, as at a second grant of the cell, and so is one whose record names no side", () => {
  assert.equal(turnsToFeed({ scriptSide: 2, recordSide: 2, recordApplied: false }), 0);
  assert.equal(turnsToFeed({ scriptSide: 2, recordSide: undefined, recordApplied: false }), 0);
});

test("a pillar whose script record was applied on this game is fed no turn at a grant: the record already put its script where the owner's stood", () => {
  assert.equal(turnsToFeed({ scriptSide: 1, recordSide: 2, recordApplied: true }), 0);
  assert.equal(turnsToFeed({ scriptSide: 3, recordSide: 2, recordApplied: true }), 0);
});
