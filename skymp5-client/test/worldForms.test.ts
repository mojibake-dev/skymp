// A script's write to a form nobody owns, as this game queues it for the server (src/sync/worldForms.ts): the piece of
// state each native sets, so the frame's last call of a piece stands for the earlier ones and every other call goes.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { worldFormSlot } from "../src/sync/worldForms";

// Winterhold's jail faction is the call's self; the player's faction the other
const PLAYERS = { formId: 0xdb1, type: "Faction" };

test("an ally and an enemy toward one faction are one piece: the later stands for the earlier", () => {
  assert.strictEqual(worldFormSlot("SetAlly", PLAYERS), "pair db1");
  assert.strictEqual(worldFormSlot("SetEnemy", PLAYERS), "pair db1");
  assert.strictEqual(worldFormSlot("setally", PLAYERS), "pair db1");
  assert.notStrictEqual(worldFormSlot("SetAlly", { formId: 0x1bcc0 }), worldFormSlot("SetAlly", PLAYERS));
});

test("a reaction is its own piece: it sets one direction and never stands for the pair's ally or enemy", () => {
  assert.strictEqual(worldFormSlot("SetReaction", PLAYERS), "reaction db1");
  assert.notStrictEqual(worldFormSlot("SetReaction", PLAYERS), worldFormSlot("SetAlly", PLAYERS));
});

test("a base's essential flag is one piece", () => {
  assert.strictEqual(worldFormSlot("SetEssential", true), "essential");
  assert.strictEqual(worldFormSlot("SetEssential", false), "essential");
});

test("a call naming no other faction, and any other native, is never folded", () => {
  assert.strictEqual(worldFormSlot("SetAlly", null), undefined);
  assert.strictEqual(worldFormSlot("SetEnemy", { formId: 0 }), undefined);
  assert.strictEqual(worldFormSlot("SetReaction", 3), undefined);
  assert.strictEqual(worldFormSlot("SetCrimeGold", PLAYERS), undefined);
});
