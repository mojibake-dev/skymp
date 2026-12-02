// A served jail term's release, through JailService's own paths (src/services/services/jailService.ts): the server's
// JailTerm kept by the service's handler, this seat's own login spawn settled (RemoteServer's ownSpawnSettled), and the update that
// runs the engine's own release on this game. The platform module is a stand-in loaded under its name; the hold's
// crime faction, which records the Papyrus calls made on it, is this file's. The release is the engine's fine path with
// the bounty and the prison state cleared first: Game.ClearPrison zeroes the engine's sentence (its native is a stub over
// 40709), PayFine takes the bounty's gold (none) and sets the jail-move bit, and the player's queued move (40438) then
// runs the move out past the jail's door (40661). With the sentence left set, the same bit runs the arrest's step (40656)
// instead: the move back to the jail's marker and the loaded jail cell's forced reset.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { JailService as JailServiceClass } from "../src/services/services/jailService";
import { MsgType } from "../src/messages";

// Skyrim.esm's CrimeFactionWhiterun
const WHITERUN = 0x267ea;

// every property of the stand-in a function that returns the stand-in, so module-level reads load and a call made
// through it does nothing
const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

// the Papyrus calls made on the hold's faction, in order
const calls: string[] = [];
const faction = {
  getFormID: () => WHITERUN,
  setCrimeGold: (n: number) => {
    if (engine.throwOnce) {
      engine.throwOnce = false;
      throw new Error("'Faction.setCrimeGold' can't be called in this context");
    }
    calls.push(`setCrimeGold ${n}`);
  },
  setCrimeGoldViolent: (n: number) => { calls.push(`setCrimeGoldViolent ${n}`); },
  playerPayCrimeGold: (removeStolen: boolean, goToJail: boolean) => { calls.push(`playerPayCrimeGold ${removeStolen} ${goToJail}`); },
  getCrimeGoldViolent: () => 0,
  getCrimeGoldNonViolent: () => 0,
};

// the menus open on this game
const menus = new Set<string>();
// whether this game finds the hold's faction yet, and whether its next fine call throws
const engine = { factionFound: true, throwOnce: false };

const platform = new Proxy({
  storage: {},
  Ui: { isMenuOpen: (name: string) => menus.has(name) },
  Faction: { from: (f: unknown) => (f === faction ? faction : null) },
  Game: {
    getFormEx: (id: number) => (id === WHITERUN && engine.factionFound ? faction : null),
    getPlayer: () => null,
    clearPrison: () => { calls.push("clearPrison"); },
  },
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
// the platform under both names the client's modules import it by
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { JailService } = require("../src/services/services/jailService") as { JailService: typeof JailServiceClass };

// the platform's storage, which a hot reload of the client keeps (a new JailService on the same game) and a new test
// does not
const sp: any = new Proxy({
  Game: platform.Game,
  Ui: platform.Ui,
  storage: {} as Record<string, unknown>,
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const seat = (reload = false) => {
  calls.length = 0;
  if (!reload) {
    menus.clear();
    sp.storage = {};
    engine.factionFound = true;
    engine.throwOnce = false;
  }
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  const messages: Record<string, Array<(e?: unknown) => void>> = {};
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => { (handlers[name] ??= []).push(fn); },
    once: () => {},
    emitter: {
      on: (name: string, fn: (e?: unknown) => void) => { (messages[name] ??= []).push(fn); },
      emit: () => {},
    },
    lookupListener: () => anything,
  };
  const jail: any = new JailService(sp, controller);
  const update = () => (handlers.update ?? []).forEach((fn) => fn());
  const raise = (name: string, e?: unknown) => (messages[name] ?? []).forEach((fn) => fn(e));
  // the server's JailTerm for this game's player, through the service's own handler
  const served = (isServed: boolean) => raise("jailTermMessage", {
    message: { t: MsgType.JailTerm, faction: WHITERUN, releaseAt: 2.645, served: isServed },
  });
  return { jail, update, raise, served };
};

const RELEASE = ["setCrimeGold 0", "setCrimeGoldViolent 0", "clearPrison", "playerPayCrimeGold false true"];

test("a served term's release clears this game's prison state right before the fine path, so the engine's queued move takes the move out past the jail's door and never the arrest's step back in", () => {
  const { update, raise, served } = seat();
  raise("ownSpawnSettled", { how: "moved" });
  served(true);
  update();
  const clear = calls.indexOf("clearPrison");
  const pay = calls.indexOf("playerPayCrimeGold false true");
  assert.notEqual(clear, -1, `no Game.ClearPrison before the fine path: ${JSON.stringify(calls)}`);
  assert.equal(pay, clear + 1, `the fine path does not follow Game.ClearPrison at once: ${JSON.stringify(calls)}`);
  assert.equal(calls.filter((c) => c === "clearPrison").length, 1);
});

test("a served term once this seat's login spawn has settled is released by the engine's own fine path, once", () => {
  const { jail, update, raise, served } = seat();
  raise("ownSpawnSettled", { how: "moved" });
  served(true);
  update();
  update();
  assert.deepEqual(calls, RELEASE);
  assert.equal(jail.term, undefined);
});

test("a served term that comes before this seat's login spawn settles waits for it, then releases", () => {
  const { update, raise, served } = seat();
  served(true);
  update();
  assert.deepEqual(calls, []);
  raise("ownSpawnSettled", { how: "loaded" });
  update();
  assert.deepEqual(calls, RELEASE);
});

test("a term not yet served releases nothing, its spawn settled or not", () => {
  const { jail, update, raise, served } = seat();
  served(false);
  update();
  raise("ownSpawnSettled", { how: "moved" });
  update();
  assert.deepEqual(calls, []);
  assert.notEqual(jail.term, undefined);
});

test("a served term waits while a Dialogue Menu is open, so the move out never lands under a dialogue, then releases at its close", () => {
  const { update, raise, served } = seat();
  raise("ownSpawnSettled", { how: "moved" });
  menus.add("Dialogue Menu");
  served(true);
  update();
  assert.deepEqual(calls, []);
  menus.delete("Dialogue Menu");
  update();
  assert.deepEqual(calls, RELEASE);
});

test("a served term told before a hot reload of the client is released after it, with no new tell or spawn", () => {
  const before = seat();
  before.raise("ownSpawnSettled", { how: "moved" });
  menus.add("Dialogue Menu");
  before.served(true);
  before.update();
  assert.deepEqual(calls, []);
  // the client reloads mid-term: the connection stays, so no connectionAccepted, no login spawn and no JailTerm again
  const after = seat(true);
  menus.delete("Dialogue Menu");
  after.update();
  assert.deepEqual(calls, RELEASE);
});

test("a term released before a hot reload is not released again after it", () => {
  const before = seat();
  before.raise("ownSpawnSettled", { how: "moved" });
  before.served(true);
  before.update();
  assert.deepEqual(calls, RELEASE);
  const after = seat(true);
  after.update();
  assert.deepEqual(calls, []);
});

test("a served term whose release did not run (its faction not found yet) is kept and released at a later update", () => {
  const { jail, update, raise, served } = seat();
  raise("ownSpawnSettled", { how: "moved" });
  engine.factionFound = false;
  served(true);
  update();
  assert.deepEqual(calls, []);
  assert.notEqual(jail.term, undefined);
  engine.factionFound = true;
  update();
  assert.deepEqual(calls, RELEASE);
  assert.equal(jail.term, undefined);
});

test("a served term whose release threw is kept and released at a later update, once", () => {
  const { jail, update, raise, served } = seat();
  raise("ownSpawnSettled", { how: "moved" });
  engine.throwOnce = true;
  served(true);
  update();
  assert.deepEqual(calls, []);
  assert.notEqual(jail.term, undefined);
  update();
  update();
  assert.deepEqual(calls, RELEASE);
  assert.equal(jail.term, undefined);
});

test("a term told on an earlier connection is dropped at a reconnect: nothing is released until the new connection tells its own", () => {
  const { jail, update, raise, served } = seat();
  raise("ownSpawnSettled", { how: "moved" });
  menus.add("Dialogue Menu");
  served(true);
  update();
  assert.deepEqual(calls, []);
  // the same game connects again (a reconnect, or a second character): the earlier connection's term is not this one's
  raise("connectionAccepted");
  raise("ownSpawnSettled", { how: "moved" });
  menus.delete("Dialogue Menu");
  update();
  assert.deepEqual(calls, []);
  assert.equal(jail.term, undefined);
  // the server tells the new connection's term after its login
  served(true);
  update();
  assert.deepEqual(calls, RELEASE);
});
