// A live destroyed record of a trap family reference and this game's own copy (src/sync/trapGrace.ts): under the
// presser rule a trigger fires only on the game whose player set it off (ADR-068), so another game's copy never fires
// and the record's flag applies at once, spending the trigger on every game together; the wait stands where this
// game's own copy may still fire for what it saw.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import {
  destroyedWaitsForOwnCopy,
  presserRule,
  setPresserRule,
} from '../src/sync/trapGrace';

test('a live destroyed record of a trap trigger is applied at once under the presser rule, and after the grace where every seat fires its own copy', () => {
  // the tripwire under the presser rule: no wait
  assert.equal(
    destroyedWaitsForOwnCopy(true, { trigger: true, exempt: false }),
    false,
  );
  // the presser rule off: every seat fires the family itself, so the wait stands
  assert.equal(
    destroyedWaitsForOwnCopy(false, { trigger: true, exempt: false }),
    true,
  );
  // a class the exempt list names keeps the family rule's per-seat firing
  assert.equal(
    destroyedWaitsForOwnCopy(true, { trigger: true, exempt: true }),
    true,
  );
  // a family reference that is no trigger is a later link each seat fires itself
  assert.equal(
    destroyedWaitsForOwnCopy(true, { trigger: false, exempt: false }),
    true,
  );
  // a reference the platform could not read keeps the wait
  assert.equal(destroyedWaitsForOwnCopy(true, null), true);
  // a platform that does not say trigger keeps the wait
  assert.equal(destroyedWaitsForOwnCopy(true, {}), true);
});

test('the presser rule the client took is the one the grace reads', () => {
  setPresserRule(true);
  assert.equal(presserRule(), true);
  setPresserRule(false);
  assert.equal(presserRule(), false);
});
