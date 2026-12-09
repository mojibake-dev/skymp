// The server's SetRaceMenuOpen (`mp racemenu`) through RemoteServer's own handler (src/services/services/remoteServer.ts):
// once RaceMenu's copy of the tints is saved and a tick has come, the race menu opens on the player as worn. Nothing
// is taken off the player first and no form is looked up by an id. The platform module is a stand-in loaded under its
// name, as in test/containerRecordBurst.test.ts; the update tick and the game are this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { RemoteServer as RemoteServerClass } from "../src/services/services/remoteServer";

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
let updates: Array<() => void> = [];
const tick = () => {
  const due = updates;
  updates = [];
  due.forEach((fn) => fn());
};
const unequipped: unknown[][] = [];
const looked: number[] = [];
let menusShown = 0;
const player = { getFormID: () => 0x14, unequipItem: (...a: unknown[]) => { unequipped.push(a); } };
const platform = new Proxy({
  storage: {},
  settings: { "skymp5-client": {} },
  once: (name: string, fn: () => void) => { if (name === "update") { updates.push(fn); } return anything; },
  on: () => anything,
  Game: {
    getPlayer: () => player,
    getFormEx: (id: number) => {
      looked.push(id);
      return { getFormID: () => id };
    },
    showRaceMenu: () => { menusShown += 1; },
  },
  Armor: { from: (f: unknown) => f ?? null },
  Utility: { wait: () => Promise.resolve() },
  printConsole: () => {},
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { RemoteServer } = require("../src/services/services/remoteServer") as { RemoteServer: typeof RemoteServerClass };

test("mp racemenu opens the race menu on the player as worn: nothing is taken off and no form is looked up by an id", async () => {
  // RaceMenu's copy of the tints is already saved: the open goes at once
  const raceMenu = { openRaceMenuWhenTintsSaved: (open: () => void) => open() };
  const controller: any = new Proxy({
    on: () => {},
    once: () => {},
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: (cls: { name: string }) => (cls.name === "RaceMenuService" ? raceMenu : anything),
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const s: any = new RemoteServer(platform as any, controller);
  updates = [];
  s.onSetRaceMenuOpenMessage({ message: { t: 29, open: true } });
  tick();
  await new Promise((r) => setImmediate(r));
  assert.equal(menusShown, 1);
  assert.deepEqual(unequipped, []);
  assert.deepEqual(looked, []);
});
