// ADR-063's toucher over the presser rule's triggers, the client's half (src/sync/triggerToucher.ts): the platform's
// gate tells a claim to send when this game's player enters a family trigger it does not hold, and the release when
// the last body leaves one it holds; the server's word on such a trigger goes to the platform as mine, another's or
// nobody's, and the platform's answer may ask a claim again (the holder released it while this game's own body still
// stands on it) or the release (a grant with nobody left).
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import {
  TOUCH_TRIGGER,
  TOUCH_TRIGGER_EMPTY,
  touchOfTell,
  touchesOfAnswer,
  wordOf,
} from '../src/sync/triggerToucher';

test("a trigger's claim tell sends touch 4, its emptied tell touch 5, and an entry the presser rule tells as before sends nothing", () => {
  assert.equal(touchOfTell({ claim: true }), TOUCH_TRIGGER);
  assert.equal(touchOfTell({ emptied: true }), TOUCH_TRIGGER_EMPTY);
  assert.equal(touchOfTell({}), null);
  assert.equal(touchOfTell({ claim: false, emptied: false }), null);
  assert.equal(TOUCH_TRIGGER, 4);
  assert.equal(TOUCH_TRIGGER_EMPTY, 5);
});

test("the server's word on a trigger is mine when it names this game's player, nobody's for player 0, else another's", () => {
  const me = 0xff000001;
  assert.equal(wordOf(me, me), 0);
  assert.equal(wordOf(0xff000000, me), 1);
  assert.equal(wordOf(0, me), 2);
});

test("the platform's answer to a word asks a claim again for a reclaim, the release for a grant with nobody left, and nothing otherwise", () => {
  assert.deepEqual(touchesOfAnswer(JSON.stringify({ formId: 0x2a2b6, applied: true, replayed: 0, emptied: false, reclaim: true })), [TOUCH_TRIGGER]);
  assert.deepEqual(touchesOfAnswer(JSON.stringify({ formId: 0x2a2b6, applied: true, replayed: 0, emptied: true, reclaim: false })), [TOUCH_TRIGGER_EMPTY]);
  assert.deepEqual(touchesOfAnswer(JSON.stringify({ formId: 0x2a2b6, applied: true, replayed: 1, emptied: false, reclaim: false })), []);
  // a refused or unreadable answer asks nothing
  assert.deepEqual(touchesOfAnswer(JSON.stringify({ formId: 0, applied: false, reason: 'no reference' })), []);
  assert.deepEqual(touchesOfAnswer('not json'), []);
  assert.deepEqual(touchesOfAnswer('3'), []);
  assert.deepEqual(touchesOfAnswer('null'), []);
  assert.deepEqual(touchesOfAnswer(undefined), []);
});
