// A weapon hit's report carries the number its engine computed (src/sync/hitNumber.ts; ADR-093), JS state alone.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { withEngineDamage } from "../src/sync/hitNumber";

const report = { aggressor: 0x14, target: 0xff000003, source: 0x12eb7 } as { aggressor: number; target: number; source: number; damage?: number };

test("a weapon's hit report carries the damage its engine computed", () => {
  assert.strictEqual(withEngineDamage(report, "weapon", 23.5).damage, 23.5);
});

test("a spell's hit report carries no number: its damage stays the server's", () => {
  assert.strictEqual(withEngineDamage(report, "spell", 23.5).damage, undefined);
});

test("a weapon hit the engine wrote nothing for, or a number that is not one, carries none", () => {
  assert.strictEqual(withEngineDamage(report, "weapon", null).damage, undefined);
  assert.strictEqual(withEngineDamage(report, "weapon", Number.NaN).damage, undefined);
  assert.strictEqual(withEngineDamage(report, "weapon", -1).damage, undefined);
});
