// An escape this game's own engine ran, through JailService's own paths (src/services/services/jailService.ts): the
// platform's escape event, raised after PlayerCharacter::SetEscaping ran its escape (fn 40660, at a jail's load door,
// fn 17922) for a prison faction with an escape bounty, sends the server JailEscape with that faction, which ends the
// hold's term on the record. The engine holds no prison state after it, so this game keeps no term and no arrest of its
// own: nothing it later runs releases or re-arrests the player for that term. The platform module is a stand-in loaded
// under its name; the hold's crime faction, which records the Papyrus calls made on it, is this file's.
//
// The server's clear (its JailTerm with `cleared`, the console's `mp clearcrime`) ends the term this game keeps as the
// escape does, so nothing releases or re-arrests the player after it, and runs the engine's own clear on this game at
// the next update: Game.ClearPrison and the player's StopCombatAlarm.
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

// the Papyrus calls made on the hold's faction and the game, in order
const calls: string[] = [];
// whether this game finds the hold's faction yet, whether its next arrest call fails, and whether its next
// Game.ClearPrison throws
const engine = { factionFound: true, rejectOnce: false, clearThrowsOnce: false };
const faction = {
  getFormID: () => WHITERUN,
  setCrimeGold: (n: number) => { calls.push(`setCrimeGold ${n}`); },
  setCrimeGoldViolent: (n: number) => { calls.push(`setCrimeGoldViolent ${n}`); },
  playerPayCrimeGold: (removeStolen: boolean, goToJail: boolean) => { calls.push(`playerPayCrimeGold ${removeStolen} ${goToJail}`); },
  sendPlayerToJail: (removeInventory: boolean, realJail: boolean) => {
    calls.push(`sendPlayerToJail ${removeInventory} ${realJail}`);
    if (engine.rejectOnce) {
      engine.rejectOnce = false;
      return Promise.reject(new Error("'Faction.sendPlayerToJail' can't be called in this context"));
    }
    return Promise.resolve();
  },
  getCrimeGoldViolent: () => 0,
  getCrimeGoldNonViolent: () => 0,
};

// the menus open on this game
const menus = new Set<string>();

// this game's player, which records the Papyrus calls made on it with the rest
const player = {
  stopCombatAlarm: () => { calls.push("stopCombatAlarm"); },
};

const platform = new Proxy({
  storage: {},
  Ui: { isMenuOpen: (name: string) => menus.has(name) },
  Faction: { from: (f: unknown) => (f === faction ? faction : null) },
  Game: {
    getFormEx: (id: number) => (id === WHITERUN && engine.factionFound ? faction : null),
    getPlayer: () => player,
    clearPrison: () => {
      calls.push("clearPrison");
      if (engine.clearThrowsOnce) {
        engine.clearThrowsOnce = false;
        throw new Error("'Game.clearPrison' can't be called in this context");
      }
    },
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

// the platform's storage, which lives as long as the game: a hot reload of the client and a reconnect keep it (a new
// JailService on the same game), a relaunch starts with none (a new test)
const sp: any = new Proxy({
  Game: platform.Game,
  Ui: platform.Ui,
  storage: {} as Record<string, unknown>,
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

let escaped: () => void = () => {};

const seat = (sameGame = false) => {
  calls.length = 0;
  if (!sameGame) {
    menus.clear();
    sp.storage = {};
    engine.factionFound = true;
    engine.rejectOnce = false;
    engine.clearThrowsOnce = false;
  }
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  const messages: Record<string, Array<(e?: unknown) => void>> = {};
  const sent: unknown[] = [];
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => { (handlers[name] ??= []).push(fn); },
    once: () => {},
    emitter: {
      on: (name: string, fn: (e?: unknown) => void) => { (messages[name] ??= []).push(fn); },
      emit: (name: string, e: any) => { if (name === "sendMessage") sent.push(e.message); },
    },
    lookupListener: () => anything,
  };
  const jail: any = new JailService(sp, controller);
  const update = () => (handlers.update ?? []).forEach((fn) => fn());
  const raise = (name: string, e?: unknown) => (messages[name] ?? []).forEach((fn) => fn(e));
  // the platform's arrest event, raised at the entry of this game's own GoToPrison
  const arrested = () => (handlers.arrest ?? []).forEach((fn) => fn({ factionId: WHITERUN, days: 1 }));
  // the server's JailTerm for this game's player, through the service's own handler
  const told = (served: boolean) => raise("jailTermMessage", {
    message: { t: MsgType.JailTerm, faction: WHITERUN, releaseAt: 2.645, served },
  });
  // a new connection on the same game: the login's term and spawn come again
  const reconnect = () => raise("connectionAccepted");
  // the server's clear of this game's player's crime: its JailTerm with `cleared`, naming the term that stood (0 for
  // none)
  const cleared = (faction: number) => raise("jailTermMessage", {
    message: { t: MsgType.JailTerm, faction, releaseAt: 0, served: false, cleared: true },
  });
  // the platform's escape event, raised after the engine's SetEscaping ran its escape
  escaped = () => (handlers.escape ?? []).forEach((fn) => fn({ faction, factionId: WHITERUN }));
  return { jail, update, raise, arrested, told, reconnect, cleared, sent };
};

const ESCAPES = (sent: any[]) => sent.filter((m) => m && m.t === MsgType.JailEscape);

test("an escape this game's engine ran sends the server JailEscape with its prison faction, once", () => {
  const { arrested, raise, sent } = seat();
  arrested();
  raise("ownSpawnSettled", { how: "moved" });
  escaped();
  assert.deepEqual(ESCAPES(sent), [{ t: MsgType.JailEscape, faction: WHITERUN }]);
});

test("after its escape this game keeps no term and no arrest of its own, so no release and no relaunch arrest follow", () => {
  const { jail, update, raise, arrested, told } = seat();
  arrested();
  told(false);
  raise("ownSpawnSettled", { how: "moved" });
  escaped();
  assert.equal(jail.term, undefined);
  update();
  update();
  assert.deepEqual(calls, []);
  // a reconnect inside the same game, the term ended on the record: nothing told, nothing run
  const again = seat(true);
  again.reconnect();
  again.raise("ownSpawnSettled", { how: "moved" });
  again.update();
  assert.deepEqual(calls, []);
});

test("the server's clear drops the term this game keeps and its engine's arrest, so no release and no relaunch arrest follow", () => {
  // a standing term on a relaunched game: its arrest would be asked once the spawn settles
  const standing = seat();
  standing.told(false);
  standing.cleared(WHITERUN);
  standing.raise("ownSpawnSettled", { how: "moved" });
  assert.equal(standing.jail.term, undefined);
  standing.update();
  standing.update();
  assert.ok(!calls.some((c) => c.startsWith("sendPlayerToJail")), calls.join(", "));
  // a served term on a game whose engine ran the arrest: its release would run
  const served = seat();
  served.arrested();
  served.told(true);
  served.cleared(WHITERUN);
  served.raise("ownSpawnSettled", { how: "moved" });
  served.update();
  served.update();
  assert.equal(served.jail.term, undefined);
  assert.ok(!calls.some((c) => c.startsWith("playerPayCrimeGold")), calls.join(", "));
  // a reconnect inside the same game: nothing of the cleared term is asked
  const again = seat(true);
  again.reconnect();
  again.raise("ownSpawnSettled", { how: "moved" });
  again.update();
  assert.ok(!calls.some((c) => c.startsWith("sendPlayerToJail") || c.startsWith("playerPayCrimeGold")), calls.join(", "));
  assert.deepEqual(ESCAPES(served.sent), []);
});

test("the server's clear runs the engine's own clear on this game at the next update, once: Game.ClearPrison and the player's StopCombatAlarm", () => {
  const { update, cleared } = seat();
  cleared(0);
  // the update's context, not the message's
  assert.deepEqual(calls, []);
  update();
  assert.deepEqual(calls, ["clearPrison", "stopCombatAlarm"]);
  update();
  update();
  assert.deepEqual(calls, ["clearPrison", "stopCombatAlarm"]);
});

test("an engine clear that throws is asked again at the next update, and runs whole once", () => {
  const { update, cleared } = seat();
  engine.clearThrowsOnce = true;
  cleared(WHITERUN);
  update();
  assert.deepEqual(calls, ["clearPrison"]);
  update();
  update();
  assert.deepEqual(calls, ["clearPrison", "clearPrison", "stopCombatAlarm"]);
});
