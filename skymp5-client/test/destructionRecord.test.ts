// A reference's destruction record as a game holds it (src/sync/destructionRecord.ts): which of its owner's script
// calls go to the server as the record's writes, the piece of the record each sets, what a game knows of a reference
// after a write, and what a copy does to stand with the record a subscription is served.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import {
  afterWrite,
  destructionSlot,
  queuesWrite,
  servedPlan,
} from '../src/sync/destructionRecord';

test("an owner's ClearDestruction and a lifted destroyed flag are the record's writes; a flag set is a rise's report", () => {
  // the ore vein's reset: the destruction cleared and the flag lifted
  assert.equal(queuesWrite('ClearDestruction', []), true);
  assert.equal(queuesWrite('SetDestroyed', [false]), true);
  // a spent vein's SetDestroyed(True) is reported as the rise it is (DestructionStage), not queued as a write
  assert.equal(queuesWrite('SetDestroyed', [true]), false);
  // natives are spelled as a script spells them, in any case
  assert.equal(queuesWrite('cleardestruction', []), true);
  assert.equal(queuesWrite('setdestroyed', [false]), true);
  // a call with no flag, and another native, are no write
  assert.equal(queuesWrite('SetDestroyed', []), false);
  assert.equal(queuesWrite('DamageObject', [50]), false);
});

test('each write sets its own piece of the record, so a reset keeps both in one frame', () => {
  assert.equal(destructionSlot('ClearDestruction'), 'cleared');
  assert.equal(destructionSlot('SetDestroyed'), 'destroyed');
  assert.equal(destructionSlot('setdestroyed'), 'destroyed');
  assert.notEqual(
    destructionSlot('ClearDestruction'),
    destructionSlot('SetDestroyed'),
  );
  assert.equal(destructionSlot('DamageObject'), undefined);
});

test('what a game knows of a reference follows a write: the stage to none, or the flag as set', () => {
  const spent = { stage: 1, destroyed: true };
  assert.deepEqual(afterWrite(spent, 'ClearDestruction', false), {
    stage: 0,
    destroyed: true,
  });
  assert.deepEqual(afterWrite(spent, 'SetDestroyed', false), {
    stage: 1,
    destroyed: false,
  });
  assert.deepEqual(afterWrite(spent, 'SetDestroyed', true), spent);
  // a reference this game knew nothing of is whole
  assert.deepEqual(afterWrite(undefined, 'ClearDestruction', false), {
    stage: 0,
    destroyed: false,
  });
  assert.deepEqual(afterWrite(undefined, 'SetDestroyed', true), {
    stage: 0,
    destroyed: true,
  });
  // another native changes nothing
  assert.deepEqual(afterWrite(spent, 'DamageObject', true), spent);
});

test('a served record is the record as it stands: a copy ahead of it is cleared, a flag it lacks is lifted', () => {
  // a vein this game saw spent, back in range after its owner reset it
  assert.deepEqual(
    servedPlan({ stage: 1, destroyed: true }, { stage: 0, destroyed: false }),
    { clear: true, lift: true },
  );
  // the copy stands with the record already: nothing to undo (the climb to a higher stage is the apply's own)
  assert.deepEqual(
    servedPlan({ stage: 1, destroyed: true }, { stage: 1, destroyed: true }),
    { clear: false, lift: false },
  );
  assert.deepEqual(
    servedPlan({ stage: 0, destroyed: false }, { stage: 2, destroyed: true }),
    { clear: false, lift: false },
  );
  // a copy two stages on, the record at one: cleared, then the apply climbs to the record's stage
  assert.deepEqual(
    servedPlan({ stage: 2, destroyed: false }, { stage: 1, destroyed: false }),
    { clear: true, lift: false },
  );
  // the flag alone
  assert.deepEqual(
    servedPlan({ stage: 1, destroyed: true }, { stage: 1, destroyed: false }),
    { clear: false, lift: true },
  );
});
