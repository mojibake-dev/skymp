// The sit state a simulator reports for its actor (src/sync/sitState.ts, ADR-063), JS state alone: the server holds
// a claim on an actor leaving its furniture until the simulator's report of its stand.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import { ACTION_ACTIVATE, actionAsksStateRead, sitStateOf } from '../src/sync/sitState';

test('the engine sit states 0 to 8 go on the wire as read', () => {
  for (const s of [0, 1, 2, 3, 4, 5, 6, 7, 8]) {
    assert.strictEqual(sitStateOf(s), s);
  }
});

test('a read that is no sit state goes as none', () => {
  for (const bad of [9, -1, 3.5, Number.NaN, undefined, null, '4']) {
    assert.strictEqual(sitStateOf(bad), undefined);
  }
});

test("an NPC's ActionActivate, a furniture exit's, asks its state now; any other action or the player's does not", () => {
  assert.strictEqual(actionAsksStateRead(ACTION_ACTIVATE, false), true);
  assert.strictEqual(actionAsksStateRead(ACTION_ACTIVATE, true), false);
  assert.strictEqual(actionAsksStateRead(0x13005, false), false);
});
