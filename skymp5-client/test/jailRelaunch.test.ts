// A jail term that stands at a login on a game whose engine holds no jail, through JailService's own paths
// (src/services/services/jailService.ts): the server's JailTerm kept by the service's handler, this seat's own login
// spawn settled (RemoteServer's ownSpawnSettled), the platform's arrest event at GoToPrison's entry (40655), and the
// update that acts. A relaunched game loads the template save, so its engine holds no prison faction, no sentence and
// no JailQuest: the engine's own arrest without its strip (Faction.SendPlayerToJail(false, true), 40655) gives them
// back, so a walk out of the cell is the engine's escape (PlayerCharacter::SetEscaping, 40660) with its bounty. A game
// that ran its own arrest in this run (a reconnect inside one game) holds them already and is not arrested again. The
// platform module is a stand-in loaded under its name; the hold's crime faction, which records the Papyrus calls made
// on it, is this file's.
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
// whether this game finds the hold's faction yet, and whether its next arrest call fails
const engine = { factionFound: true, rejectOnce: false };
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

// the platform's storage, which lives as long as the game: a hot reload of the client and a reconnect keep it (a new
// JailService on the same game), a relaunch starts with none (a new test)
const sp: any = new Proxy({
  Game: platform.Game,
  Ui: platform.Ui,
  storage: {} as Record<string, unknown>,
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const seat = (sameGame = false) => {
  calls.length = 0;
  if (!sameGame) {
    menus.clear();
    sp.storage = {};
    engine.factionFound = true;
    engine.rejectOnce = false;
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
  return { jail, update, raise, arrested, told, reconnect, sent };
};

const REARREST = ["sendPlayerToJail false true"];
const RELEASE = ["setCrimeGold 0", "setCrimeGoldViolent 0", "clearPrison", "playerPayCrimeGold false true"];

test("a standing term at the login of a game that never ran its arrest gets the engine's own arrest without its strip on the term's faction once the login spawn settles, once", () => {
  const { jail, update, raise, told } = seat();
  told(false);
  update();
  assert.deepEqual(calls, [], "acted before the login spawn settled");
  raise("ownSpawnSettled", { how: "loaded" });
  update();
  update();
  assert.deepEqual(calls, REARREST);
  assert.notEqual(jail.term, undefined, "the term is the server's until its end, kept after the arrest");
});

test("a reconnect inside one game whose engine ran the arrest in this run is not arrested again", () => {
  const first = seat();
  first.arrested();
  first.told(false);
  first.raise("ownSpawnSettled", { how: "moved" });
  first.update();
  assert.deepEqual(calls, []);
  const again = seat(true);
  again.reconnect();
  again.told(false);
  again.raise("ownSpawnSettled", { how: "moved" });
  again.update();
  assert.deepEqual(calls, []);
});

test("the engine's arrest run at a relaunch counts as this game's own: a reconnect after it arrests nothing more", () => {
  const first = seat();
  first.told(false);
  first.raise("ownSpawnSettled", { how: "loaded" });
  first.update();
  // the engine's GoToPrison raises the platform's arrest event, whose Arrest the server answers by keeping the term
  first.arrested();
  assert.deepEqual(calls, REARREST);
  const again = seat(true);
  again.reconnect();
  again.told(false);
  again.raise("ownSpawnSettled", { how: "moved" });
  again.update();
  assert.deepEqual(calls, []);
});

test("a served term at a relaunch is released by the fine path and never arrested first", () => {
  const { update, raise, told } = seat();
  told(true);
  raise("ownSpawnSettled", { how: "loaded" });
  update();
  assert.deepEqual(calls, RELEASE);
});

test("the relaunch's arrest waits while a Dialogue Menu is open, then runs at its close", () => {
  const { update, raise, told } = seat();
  raise("ownSpawnSettled", { how: "loaded" });
  menus.add("Dialogue Menu");
  told(false);
  update();
  assert.deepEqual(calls, []);
  menus.delete("Dialogue Menu");
  update();
  assert.deepEqual(calls, REARREST);
});

test("the relaunch's arrest whose faction this game does not find yet is asked again at a later update", () => {
  const { update, raise, told } = seat();
  raise("ownSpawnSettled", { how: "loaded" });
  engine.factionFound = false;
  told(false);
  update();
  assert.deepEqual(calls, []);
  engine.factionFound = true;
  update();
  assert.deepEqual(calls, REARREST);
});

test("a term this game's release ended leaves no arrest behind: a later standing term in the same run gets the engine's arrest again", () => {
  const first = seat();
  first.arrested();
  first.told(true);
  first.raise("ownSpawnSettled", { how: "moved" });
  first.update();
  assert.deepEqual(calls, RELEASE);
  const again = seat(true);
  again.reconnect();
  again.told(false);
  again.raise("ownSpawnSettled", { how: "moved" });
  again.update();
  assert.deepEqual(calls, REARREST);
});

test("the relaunch's arrest whose call fails is asked again at a later update, and once it runs is not asked again", async () => {
  const { update, raise, told } = seat();
  raise("ownSpawnSettled", { how: "loaded" });
  engine.rejectOnce = true;
  told(false);
  update();
  assert.deepEqual(calls, REARREST);
  // the latent call's failure settles after the update that asked it
  await new Promise((r) => setImmediate(r));
  update();
  assert.deepEqual(calls, [...REARREST, ...REARREST]);
  await new Promise((r) => setImmediate(r));
  update();
  assert.deepEqual(calls, [...REARREST, ...REARREST]);
});
