// A crime's witnesses on this game (src/sync/crimeWitness.ts).
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { CrimeWitnessClaims } from "../src/sync/crimeWitness";

const guard = 0x1000f7;
const owner = 0x1a680;

test("the market guard and the stall's owner the platform's scan names are claimed once each", () => {
  const claims = new CrimeWitnessClaims();
  assert.deepEqual(claims.claim([guard, owner], 1000), [guard, owner]);
  assert.deepEqual(claims.claim([guard], 1250), []);
  assert.deepEqual(claims.held().sort(), [guard, owner].sort());
});

test("a witness still reacting (a crime held, a fight, the crime's dialogue) is kept, and one quiet for 10 s is released", () => {
  const claims = new CrimeWitnessClaims();
  claims.claim([guard], 0);
  let reacting = true;
  assert.deepEqual(claims.release(5000, () => reacting), []);
  reacting = false;
  assert.deepEqual(claims.release(9000, () => reacting), []);
  assert.deepEqual(claims.release(14999, () => reacting), []);
  assert.deepEqual(claims.release(15000, () => reacting), [guard]);
  assert.deepEqual(claims.held(), []);
  // a later crime the scan names claims it again
  assert.deepEqual(claims.claim([guard], 20000), [guard]);
});
