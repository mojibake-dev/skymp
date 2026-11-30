// An NPC's AI variables as a record row (src/sync/aiVariables.ts, ADR-062's SetAV row as amended), JS state alone.
// The simulator's engine runs Actor.SetActorValue as before; a call on Variable01 to Variable10 is queued for the
// server under one piece of state per variable, so the last value of a variable wins and an equal one sent again
// is folded there. Any other actor value is the simulator's alone and never leaves its seat.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import { aiVariableSlot } from '../src/sync/aiVariables';

test('the ten AI variables are one piece of state each, named without case', () => {
  assert.strictEqual(aiVariableSlot('Variable03'), 'av variable03');
  assert.strictEqual(aiVariableSlot('variable03'), 'av variable03');
  assert.strictEqual(aiVariableSlot('VARIABLE10'), 'av variable10');
  assert.strictEqual(aiVariableSlot('Variable01'), 'av variable01');
});

test('any other actor value, or no name, is no record row', () => {
  for (const other of [
    'Variable00',
    'Variable11',
    'Variable3',
    'Health',
    'Aggression',
    '',
    ' Variable03',
  ]) {
    assert.strictEqual(aiVariableSlot(other), undefined, other);
  }
  for (const notAName of [3, null, undefined, { formId: 0x39655 }]) {
    assert.strictEqual(aiVariableSlot(notAName), undefined);
  }
});
