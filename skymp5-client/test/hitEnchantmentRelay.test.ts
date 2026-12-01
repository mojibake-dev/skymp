// A relayed enchanted hit through RemoteServer's own spellCastMessage handler
// (src/services/services/remoteServer.ts, onSpellCastMessage), as an NPC's
// enchanted sword hits this game's player. The platform module is a stand-in
// loaded under its name; the attacker, its sword, the enchantment and the
// natives the handler calls are this file's, and the handler is the
// service's own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { RemoteServer as RemoteServerClass } from "../src/services/services/remoteServer";

// the player's server id, a draugr from the game files with its frost sword
// (Skyrim.esm ENCH 0x45c36), and an NPC this game shows
const PLAYER_SERVER = 0xff000002;
const DRAUGR = 0x3b547;
const SWORD = 0x7c0bc;
const FROST = 0x45c36;
const NPC = 0x1a67f;

// every property of the stand-in a function that returns the stand-in, so
// module-level reads load and a call made through it does nothing
const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

const frost = {
  getFormID: () => FROST,
  getNumEffects: () => 1,
  // a contact effect (MagicSystem::Delivery kTouch 1)
  getNthEffectMagicEffect: () => ({ getDeliveryType: () => 1 }),
};
const sword = { getFormID: () => SWORD, getEnchantment: () => frost };
const draugr = { getFormID: () => DRAUGR, getEquippedWeapon: (left: boolean) => (left ? null : sword), getAngleZ: () => 0 };
const forms: Record<number, unknown> = { [DRAUGR]: draugr, [FROST]: frost };

// the natives' calls, by name
const calls: Array<{ name: string; args: unknown[] }> = [];
const recorded = (name: string) => (...args: unknown[]) => { calls.push({ name, args }); };
const storage: Record<string, unknown> = {
  worldModel: { forms: [], playerCharacterFormIdx: -1, playerCharacterRefrId: PLAYER_SERVER },
};
const platform = new Proxy({
  storage,
  once: (_event: string, fn: () => void) => fn(),
  Actor: { from: (f: unknown) => (f === draugr ? f : null) },
  Game: { getFormEx: (id: number) => forms[id] ?? null },
  Spell: { from: () => null },
  Enchantment: { from: (f: unknown) => (f === frost ? f : null) },
  getAnimationVariablesFromActor: () => ({ booleans: new Uint8Array(), floats: new Uint8Array(), integers: new Uint8Array() }),
  applyHitEnchantment: recorded("applyHitEnchantment"),
  castSpellImmediate: recorded("castSpellImmediate"),
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
// the platform under both names the client's modules import it by
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { RemoteServer } = require("../src/services/services/remoteServer") as { RemoteServer: typeof RemoteServerClass };

// the service's spellCastMessage handler, the draugr a puppet this game
// shows and hosts not
const relay = () => {
  const messages: Record<string, (e: unknown) => void> = {};
  const controller: any = new Proxy({
    on: () => {},
    emitter: { on: (name: string, fn: (e: unknown) => void) => { messages[name] = fn; }, emit: () => {} },
    lookupListener: () => ({ isMineLocal: () => false }),
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const sp: any = new Proxy({ isPuppet: () => true }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  new RemoteServer(sp, controller);
  return (target: number) => {
    calls.length = 0;
    messages.spellCastMessage({
      message: {
        data: {
          caster: DRAUGR, spell: FROST, target, castingSource: 3, interruptCast: false,
          actorAnimationVariables: { booleans: [], floats: [], integers: [] },
          aimAngle: 0, aimHeading: 0, hasLaunch: false,
          originX: 0, originY: 0, originZ: 0, launchAngleX: 0, launchAngleZ: 0,
        },
      },
    });
    return calls.map((c) => c.name === "applyHitEnchantment" ? { name: c.name, args: c.args } : { name: c.name });
  };
};

test("a draugr's relayed frost hit at this game's player is applied by contact from its sword's hand, nothing cast", () => {
  assert.deepStrictEqual(relay()(PLAYER_SERVER), [
    { name: "applyHitEnchantment", args: [DRAUGR, false, FROST, 0x14, SWORD] },
  ]);
});

test("a draugr's relayed frost hit at another actor is cast as told", () => {
  assert.deepStrictEqual(relay()(NPC), [{ name: "castSpellImmediate" }]);
});
