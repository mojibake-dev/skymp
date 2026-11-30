// A weapon hit's report carries the number its engine computed (src/sync/hitNumber.ts; ADR-093), JS state alone.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { withEngineDamage } from "../src/sync/hitNumber";

const report = { aggressor: 0x14, target: 0xff000003, source: 0x12eb7 } as { aggressor: number; target: number; source: number; damage?: number; blockedShare?: number };

test("a weapon's hit report carries the damage its engine computed", () => {
  assert.strictEqual(withEngineDamage(report, "weapon", { damage: 23.5, blockedShare: 0 }).damage, 23.5);
});

test("a spell's hit report carries no number: its damage stays the server's", () => {
  assert.strictEqual(withEngineDamage(report, "spell", { damage: 23.5, blockedShare: 0 }).damage, undefined);
});

test("a weapon hit the engine wrote nothing for, or a number that is not one, carries none", () => {
  assert.strictEqual(withEngineDamage(report, "weapon", null).damage, undefined);
  assert.strictEqual(withEngineDamage(report, "weapon", { damage: Number.NaN, blockedShare: 0 }).damage, undefined);
  assert.strictEqual(withEngineDamage(report, "weapon", { damage: -1, blockedShare: 0 }).damage, undefined);
});
