// A served term's release waits while this game's engine marks its player escaping (PlayerCharacter.h:278's
// `escaping`, which the engine's SetEscaping sets at the cell door, 40660): a prisoner out of its cell is not serving
// its term, so the shared clock passing the term's end releases nobody until the mark clears. The mark is read through
// the platform's TESModPlatform.IsPlayerEscaping. The platform module is a stand-in loaded under its name, as in
// test/jailRelease.test.ts; the hold's crime faction records the Papyrus calls made on it.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { JailService as JailServiceClass } from "../src/services/services/jailService";
import { MsgType } from "../src/messages";

// Skyrim.esm's CrimeFactionWhiterun
const WHITERUN = 0x267ea;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

// the Papyrus calls made on the hold's faction and the game, in order
const calls: string[] = [];
const faction = {
  getFormID: () => WHITERUN,
  setCrimeGold: (n: number) => { calls.push(`setCrimeGold ${n}`); },
  setCrimeGoldViolent: (n: number) => { calls.push(`setCrimeGoldViolent ${n}`); },
  playerPayCrimeGold: (removeStolen: boolean, goToJail: boolean) => { calls.push(`playerPayCrimeGold ${removeStolen} ${goToJail}`); },
  getCrimeGoldViolent: () => 0,
  getCrimeGoldNonViolent: () => 0,
};

// this game's engine's escaping mark on its player, as the platform's native reads it; "throws" for a platform with
// no such native
const engine: { escaping: boolean | "throws" } = { escaping: false };
// every console line the service said
const lines: string[] = [];

const platform = new Proxy({
  storage: {},
  printConsole: (line: string) => { lines.push(line); },
  Ui: { isMenuOpen: () => false },
  Faction: { from: (f: unknown) => (f === faction ? faction : null) },
  Game: {
    getFormEx: (id: number) => (id === WHITERUN ? faction : null),
    getPlayer: () => null,
    clearPrison: () => { calls.push("clearPrison"); },
  },
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { JailService } = require("../src/services/services/jailService") as { JailService: typeof JailServiceClass };

const seat = () => {
  calls.length = 0;
  lines.length = 0;
  engine.escaping = false;
  const sp: any = new Proxy({
    Game: platform.Game,
    Ui: platform.Ui,
    storage: {} as Record<string, unknown>,
    callNative: (cls: string, fn: string) => {
      if (cls === "TESModPlatform" && fn === "IsPlayerEscaping") {
        if (engine.escaping === "throws") {
          throw new Error("Native function not found");
        }
        return engine.escaping;
      }
      return anything;
    },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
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
  raise("ownSpawnSettled", { how: "moved" });
  raise("jailTermMessage", { message: { t: MsgType.JailTerm, faction: WHITERUN, releaseAt: 3.066, served: true } });
  return { jail, update };
};

const RELEASE = ["setCrimeGold 0", "setCrimeGoldViolent 0", "clearPrison", "playerPayCrimeGold false true"];

test("a served term is not released while this game's engine marks its player escaping, said once; the term is kept", () => {
  const { jail, update } = seat();
  engine.escaping = true;
  update();
  update();
  update();
  assert.deepEqual(calls, [], "the release ran on a player the engine marks escaping");
  assert.notEqual(jail.term, undefined);
  assert.equal(lines.filter((l) => l.includes("escaping")).length, 1, `the hold said other than once: ${JSON.stringify(lines)}`);
});

test("a served term held for the escaping mark is released once the mark clears", () => {
  const { jail, update } = seat();
  engine.escaping = true;
  update();
  assert.deepEqual(calls, [], "the release ran on a player the engine marks escaping");
  engine.escaping = false;
  update();
  assert.deepEqual(calls, RELEASE);
  assert.equal(jail.term, undefined);
});

test("a platform with no escaping read releases a served term as before", () => {
  const { jail, update } = seat();
  engine.escaping = "throws";
  update();
  assert.deepEqual(calls, RELEASE);
  assert.equal(jail.term, undefined);
});
