// A server script's non-silent AddItem or RemoveItem on this game's player comes as a SkympHacks snippet
// (PapyrusObjectReference.cpp's AddItem and RemoveItem), run by SpSnippetService's own run
// (src/services/services/spSnippetService.ts). The sound is the engine's own for the item, its pickup sound for an add
// and its putdown sound for a removal (TESModPlatform.PlayPickUpSound), and no sound is looked up by an id; the
// notification says the change. The platform module is a stand-in loaded under its name, as in
// test/shownFrameSnippet.test.ts; the game is this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { SpSnippetService as SpSnippetServiceClass } from "../src/services/services/spSnippetService";

const PLAYER = 0x14;
const IRON_SWORD = 0x12eb7;
const GOLD = 0xf;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const platform = new Proxy({ storage: {}, printConsole: () => {} }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { SpSnippetService } = require("../src/services/services/spSnippetService") as { SpSnippetService: typeof SpSnippetServiceClass };

const game = (item: { id: number; name: string }, played = true) => {
  const natives: unknown[][] = [];
  const looked: number[] = [];
  const notes: string[] = [];
  let soundsPlayed = 0;
  const player = { getFormID: () => PLAYER };
  const form = { getFormID: () => item.id, getName: () => item.name };
  const sp: any = new Proxy({
    settings: { "skymp5-client": {} },
    Game: {
      getPlayer: () => player,
      getFormEx: (id: number) => {
        looked.push(id);
        return id === item.id ? form : null;
      },
    },
    Form: { from: (f: unknown) => (f === null ? null : form) },
    Sound: { from: (f: unknown) => (f === null ? null : { play: () => { soundsPlayed += 1; } }) },
    Debug: { notification: (text: string) => { notes.push(text); } },
    callNative: (...a: unknown[]) => {
      natives.push(a);
      return played;
    },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const controller: any = { on: () => {}, once: () => {}, emitter: { on: () => {}, emit: () => {} }, lookupListener: () => anything };
  const service = new SpSnippetService(sp, controller);
  const run = (fn: string, type: string, count: number) =>
    (service as any).run({ t: 30, class: "SkympHacks", function: fn, selfId: 0, snippetIdx: 0xffffffff, arguments: [{ formId: item.id, type }, count, false] });
  return { run, natives, looked, notes, sounds: () => soundsPlayed, player, form };
};

test("a script's AddItem of a sword plays the engine's own pickup sound for the sword, and no sound by an id", async () => {
  const g = game({ id: IRON_SWORD, name: "Iron Sword" });
  await g.run("AddItem", "weapon", 3);
  assert.deepEqual(g.natives, [["TESModPlatform", "PlayPickUpSound", undefined, g.player, g.form, true]]);
  assert.deepEqual(g.looked, [IRON_SWORD]);
  assert.equal(g.sounds(), 0);
  assert.deepEqual(g.notes, ["+ Iron Sword (3)"]);
});

test("a script's RemoveItem of gold plays the engine's own putdown sound for gold, and no sound by an id", async () => {
  const g = game({ id: GOLD, name: "Gold" });
  await g.run("RemoveItem", "miscitem", 100);
  assert.deepEqual(g.natives, [["TESModPlatform", "PlayPickUpSound", undefined, g.player, g.form, false]]);
  assert.deepEqual(g.looked, [GOLD]);
  assert.equal(g.sounds(), 0);
  assert.deepEqual(g.notes, ["- Gold (100)"]);
});

test("an item with no name gets no sound and no notification", async () => {
  const g = game({ id: IRON_SWORD, name: " " });
  await g.run("AddItem", "weapon", 1);
  assert.deepEqual(g.natives, []);
  assert.equal(g.sounds(), 0);
  assert.deepEqual(g.notes, []);
});

test("an item the engine plays no sound for still gets its notification", async () => {
  const g = game({ id: IRON_SWORD, name: "Iron Sword" }, false);
  await g.run("AddItem", "weapon", 2);
  assert.equal(g.natives.length, 1);
  assert.equal(g.sounds(), 0);
  assert.deepEqual(g.notes, ["+ Iron Sword (2)"]);
});
