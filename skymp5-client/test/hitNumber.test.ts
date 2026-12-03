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

test("a weapon's hit report carries the share of it its engine saw blocked", () => {
  const sent = withEngineDamage(report, "weapon", { damage: 18.75, blockedShare: 0.25 });
  assert.strictEqual(sent.damage, 18.75);
  assert.strictEqual(sent.blockedShare, 0.25);
  assert.strictEqual(withEngineDamage(report, "weapon", { damage: 25, blockedShare: 0 }).blockedShare, 0);
  assert.strictEqual(withEngineDamage(report, "spell", { damage: 25, blockedShare: 0.25 }).blockedShare, undefined);
});

test("a share outside 0 to 1 is held to it, and one that is not a number is carried as none", () => {
  assert.strictEqual(withEngineDamage(report, "weapon", { damage: 10, blockedShare: 1.5 }).blockedShare, 1);
  assert.strictEqual(withEngineDamage(report, "weapon", { damage: 10, blockedShare: -0.5 }).blockedShare, 0);
  assert.strictEqual(withEngineDamage(report, "weapon", { damage: 10, blockedShare: Number.NaN }).blockedShare, 0);
});
