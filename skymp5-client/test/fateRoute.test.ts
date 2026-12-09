// The late path of an ActorFate entry (src/sync/fateRoute.ts, ADR-049).
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import { lateFateRoute } from '../src/sync/fateRoute';

test("a fate for a reference the engine does not hold yet waits for its load, actor or item", () => {
  assert.equal(lateFateRoute({ inEngine: false, isActor: false }), 'wait');
  assert.equal(lateFateRoute({ inEngine: false, isActor: true }), 'wait');
});

test("a fate for an actor the engine holds takes the actor's late path", () => {
  assert.equal(lateFateRoute({ inEngine: true, isActor: true }), 'actor');
});

test("a fate for a reference the engine holds that is no actor is a placed leveled item's", () => {
  assert.equal(lateFateRoute({ inEngine: true, isActor: false }), 'item');
});
