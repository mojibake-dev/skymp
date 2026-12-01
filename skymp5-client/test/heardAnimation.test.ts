// An animation event this game's own player's graph raised for a script another game runs (src/sync/heardAnimation.ts,
// src/sync/relayedEvent.ts): the guest who sat down at a mining furniture hears "AddToInventory" from its own player,
// tells the server, and the host's game raises OnAnimationEvent on its furniture for the guest's figure.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { heardReport } from "../src/sync/heardAnimation";
import { eventNative, scriptEventLine, scriptEventOf, eventAnswerOf } from "../src/sync/relayedEvent";

// the pickaxe mining furniture beside Bleak Falls Temple's iron vein
const FURNITURE = 0x10d4bf;
const GUEST = 0xff000001;
const same = (id: number) => id;

test("a heard event on a game file's reference is told to the server with its name and the heard mark", () => {
  assert.deepEqual(heardReport({ refrId: FURNITURE, event: "AddToInventory" }, same), { refr: FURNITURE, event: "AddToInventory", heard: true });
});

test("the reference is named as the server names it", () => {
  assert.strictEqual(heardReport({ refrId: FURNITURE, event: "IdleFurnitureExit" }, () => 0x7d4bf)?.refr, 0x7d4bf);
  // a reference the server has no name for is told to nobody
  assert.strictEqual(heardReport({ refrId: FURNITURE, event: "AddToInventory" }, () => 0), undefined);
});

test("an event with no reference, on the player or on a runtime reference, or with no name, is told to nobody", () => {
  assert.strictEqual(heardReport({ refrId: 0, event: "AddToInventory" }, same), undefined);
  assert.strictEqual(heardReport({ refrId: 0x14, event: "AddToInventory" }, same), undefined);
  assert.strictEqual(heardReport({ refrId: 0xff000a00, event: "AddToInventory" }, same), undefined);
  assert.strictEqual(heardReport({ refrId: 1.5, event: "AddToInventory" }, same), undefined);
  assert.strictEqual(heardReport({ refrId: FURNITURE, event: "" }, same), undefined);
  assert.strictEqual(heardReport({ refrId: FURNITURE }, same), undefined);
  assert.strictEqual(heardReport({ event: "AddToInventory" }, same), undefined);
});

test("a name longer than the wire's animation event name is told to nobody", () => {
  assert.notStrictEqual(heardReport({ refrId: FURNITURE, event: "a".repeat(128) }, same), undefined);
  assert.strictEqual(heardReport({ refrId: FURNITURE, event: "a".repeat(129) }, same), undefined);
});

// fixture 70-RelayedActivation-9: the host is sent the guest's heard event
test("a relayed OnAnimationEvent names its graph event, and one with no name names no event", () => {
  assert.deepEqual(scriptEventOf({ event: 6, name: "AddToInventory" }),
    { code: 6, name: "OnAnimationEvent", source: 0, projectile: 0, count: 0, flags: 0, heard: "AddToInventory" });
  assert.strictEqual(scriptEventOf({ event: 6 }), null);
  assert.strictEqual(scriptEventOf({ event: 6, name: "" }), null);
  assert.strictEqual(scriptEventOf({ event: 6, name: null }), null);
  // another event carries no graph event's name
  assert.strictEqual(scriptEventOf({ event: 1, name: "AddToInventory" })?.heard, undefined);
});

test("an OnAnimationEvent goes by the native that takes its name, every other event by SendObjectEvent", () => {
  assert.strictEqual(eventNative(scriptEventOf({ event: 6, name: "AddToInventory" })!), "SendHeardAnimation");
  assert.strictEqual(eventNative(scriptEventOf({ event: 1 })!), "SendObjectEvent");
  assert.strictEqual(eventNative(scriptEventOf({ event: 3, source: 0xa, count: 1 })!), "SendObjectEvent");
});

test("a sent OnAnimationEvent's line names its graph event", () => {
  const ev = scriptEventOf({ event: 6, name: "AddToInventory" })!;
  const taken = eventAnswerOf(JSON.stringify({ formId: FURNITURE, event: 6, sent: true, scripts: 1, armed: true, reason: "" }));
  assert.strictEqual(scriptEventLine(FURNITURE, GUEST, ev, taken), "relayed OnAnimationEvent on 10d4bf by ff000001 (event AddToInventory): sent to 1 script(s), as the presser's act");
});
