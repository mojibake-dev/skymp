// The hour a grant carries for its cell's reset (src/sync/cellReset.ts).
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import { leftHourOf } from '../src/sync/cellReset';

test('a grant carries the hour its cell was left as a whole hour the engine can take', () => {
  assert.equal(leftHourOf({ leftHour: 255 }), 255);
  assert.equal(leftHourOf({ leftHour: 1 }), 1);
  assert.equal(leftHourOf({ leftHour: 0xfffffffe }), 0xfffffffe);
});

test('a grant with no hour, or with one the engine would misread, carries none', () => {
  assert.equal(leftHourOf({}), undefined);
  // no detach time to the engine, and its mark for a forced reset
  assert.equal(leftHourOf({ leftHour: 0 }), undefined);
  assert.equal(leftHourOf({ leftHour: 0xffffffff }), undefined);
  assert.equal(leftHourOf({ leftHour: -3 }), undefined);
  assert.equal(leftHourOf({ leftHour: 12.5 }), undefined);
  assert.equal(leftHourOf({ leftHour: Number.NaN }), undefined);
  assert.equal(leftHourOf({ leftHour: '255' as unknown as number }), undefined);
});
