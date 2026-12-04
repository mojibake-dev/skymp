// A puppet's furniture (ADR-063, sync/puppetFurniture.ts): Belethor's copy leaning at his counter by the relay's
// IdleCounterStart reads sit state 3 with no occupied furniture; his host reports
// CounterLeanMarker 0xcab88, marker 0, and this game stores them on the copy, once.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import { furnitureToStore } from '../src/sync/puppetFurniture';

const LEAN = { furniture: 0xcab88, marker: 0 };

test("a puppet leaning by the relay with no furniture of its own stores its host's furniture and marker", () => {
  assert.deepEqual(furnitureToStore({ puppet: true, sitState: 3, occupied: 0, reported: LEAN }), LEAN);
});

test('a copy already holding the reported furniture stores nothing', () => {
  assert.equal(furnitureToStore({ puppet: true, sitState: 3, occupied: 0xcab88, reported: LEAN }), null);
});

test('a copy this game runs, a standing copy, or a host reporting none stores nothing', () => {
  assert.equal(furnitureToStore({ puppet: false, sitState: 3, occupied: 0, reported: LEAN }), null);
  assert.equal(furnitureToStore({ puppet: true, sitState: 0, occupied: 0, reported: LEAN }), null);
  assert.equal(furnitureToStore({ puppet: true, sitState: 3, occupied: 0, reported: { furniture: 0, marker: 0xffffffff } }), null);
  assert.equal(furnitureToStore({ puppet: true, sitState: 3, occupied: 0 }), null);
});
