// Which local references the native SendEvent gate holds as the server's (src/sync/serverRefs.ts), JS state alone. A
// reference at or above 0xff000000 that no view holds is this game's own engine's placement (ADR-063), and the gate
// passes its scripts' events here.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { serverRefChanges } from "../src/sync/serverRefs";

test("a view's spawned runtime reference is marked the server's", () => {
  assert.deepStrictEqual(serverRefChanges(0, 0xff000a01), [[0xff000a01, true]]);
});

test("a view that lets its reference go, or is destroyed, clears its mark", () => {
  assert.deepStrictEqual(serverRefChanges(0xff000a01, 0), [[0xff000a01, false]]);
});

test("a view that respawns clears the old reference's mark and marks the new one", () => {
  assert.deepStrictEqual(serverRefChanges(0xff000a01, 0xff000b02), [
    [0xff000a01, false],
    [0xff000b02, true],
  ]);
});

test("a game-file reference a view takes is never marked: the gate's rule reads runtime ids alone", () => {
  assert.deepStrictEqual(serverRefChanges(0, 0x0001a2b3), []);
  assert.deepStrictEqual(serverRefChanges(0x0001a2b3, 0), []);
  assert.deepStrictEqual(serverRefChanges(0x0001a2b3, 0xff000c03), [[0xff000c03, true]]);
});

test("an unchanged reference changes nothing", () => {
  assert.deepStrictEqual(serverRefChanges(0xff000a01, 0xff000a01), []);
  assert.deepStrictEqual(serverRefChanges(0, 0), []);
});
