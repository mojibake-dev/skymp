// How this game shows an enchanted weapon's hit the server relays (src/sync/hitEnchantment.ts), JS state alone.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { contactHand, INSTANT, toldCastRoute } from "../src/sync/hitEnchantment";

// a draugr's frost sword's enchantment (Skyrim.esm ENCH 0x45c36) and another
const FROST = 0x45c36;
const OTHER = 0x45c37;

test("an enchanted hit relayed at this game's own player is applied by contact, not cast from the attacker's copy", () => {
  assert.equal(toldCastRoute({ castingSource: INSTANT, isEnchantment: true, atPlayer: true }), "contact");
});

test("a spell's cast, an enchanted hit at another actor, and a hand's cast stay casts", () => {
  assert.equal(toldCastRoute({ castingSource: INSTANT, isEnchantment: false, atPlayer: true }), "cast");
  assert.equal(toldCastRoute({ castingSource: INSTANT, isEnchantment: true, atPlayer: false }), "cast");
  assert.equal(toldCastRoute({ castingSource: 1, isEnchantment: true, atPlayer: true }), "cast");
});

test("the contact comes from the hand whose weapon carries the enchantment, the right first", () => {
  assert.equal(contactHand(FROST, FROST, OTHER), "right");
  assert.equal(contactHand(FROST, OTHER, FROST), "left");
  assert.equal(contactHand(FROST, FROST, FROST), "right");
  assert.equal(contactHand(FROST, undefined, undefined), undefined);
});
