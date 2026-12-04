// A player's bow shot names where it left from, which event gave that origin and how far from the player
// (src/sync/shotOrigin.ts), and PlayerBowShotService says it for each shot on the update after the shot goes. The
// platform module is a stand-in loaded under its name; the player, the shot's events and the lines said are this
// file's, and the event handlers and the update pass are the service's own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { shotOriginLine } from "../src/sync/shotOrigin";
import type { PlayerBowShotService as PlayerBowShotServiceClass } from "../src/services/services/playerBowShotService";

const ARROW = 0x1397d;

test("a shot's origin is named with the event that gave it and its distance from the player", () => {
  const player = { x: 100, y: 200, z: 50 };
  assert.equal(
    shotOriginLine(ARROW, "launch", { x: 130, y: 240, z: 150 }, player),
    "shot of 1397d from the launch at (130, 240, 150), 112 units from the player at (100, 200, 50)",
  );
  assert.equal(
    shotOriginLine(ARROW, "flight", { x: 700, y: 200, z: 50 }, player),
    "shot of 1397d from the flight at (700, 200, 50), 600 units from the player at (100, 200, 50)",
  );
  assert.equal(shotOriginLine(ARROW, "none", null, player), "shot of 1397d with no launch; the player at (100, 200, 50)");
  assert.equal(
    shotOriginLine(ARROW, "launch", { x: 130, y: 240, z: 150 }, null),
    "shot of 1397d from the launch at (130, 240, 150); the player not read",
  );
});

// every property of the stand-in a function that returns the stand-in, so module-level reads load and a call made
// through it does nothing
const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const said: string[] = [];
const platform = new Proxy(
  { printConsole: (...items: unknown[]) => said.push(items.map(String).join(" ")), writeLogs: () => undefined },
  { get: (t, k) => (k in t ? (t as any)[k] : anything) },
);
const Module = require("module");
const resolve = Module._resolveFilename;
// the platform under both names the client's modules import it by
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { PlayerBowShotService } = require("../src/services/services/playerBowShotService") as {
  PlayerBowShotService: typeof PlayerBowShotServiceClass;
};

test("each bow shot of the player's says its origin, its source and the player's place on the update after it goes", () => {
  const on: Record<string, ((e: any) => void)[]> = {};
  const queued: (() => void)[] = [];
  const sent: any[] = [];
  const controller: any = {
    on: (name: string, cb: (e: any) => void) => (on[name] = on[name] ?? []).push(cb),
    once: (_name: string, cb: () => void) => queued.push(cb),
    emitter: {
      on: () => undefined,
      emit: (name: string, e: any) => (name === "sendMessageWithRefrId" ? sent.push(e.message) : undefined),
    },
    lookupListener: () => anything,
  };
  const player = { getPositionX: () => 100, getPositionY: () => 200, getPositionZ: () => 50 };
  const sp: any = new Proxy(
    { Game: { getPlayer: () => player } },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  new PlayerBowShotService(sp, controller);
  const fire = (name: string, e: unknown) => (on[name] ?? []).forEach((cb) => cb(e));
  const update = () => {
    queued.splice(0).forEach((cb) => cb());
    fire("update", undefined);
  };
  said.length = 0;
  fire("projectileLaunched", { shooter: 0x14, ammo: ARROW, weapon: 0x12eb7, power: 1, originX: 130, originY: 240, originZ: 150, angleX: 0.1, angleZ: 1.2 });
  fire("projectileFlight", { shooter: 0x14, ammo: ARROW, x: 140, y: 250, z: 150, angleX: 0.1, angleZ: 1.2 });
  fire("playerBowShot", { weapon: { getFormID: () => 0x12eb7 }, ammo: { getFormID: () => ARROW }, power: 1, isSunGazing: false });
  assert.equal(sent.length, 1);
  assert.deepEqual(said.filter((l) => l.startsWith("[verb:marksman]")), []);
  update();
  assert.deepEqual(said.filter((l) => l.startsWith("[verb:marksman]")), [
    "[verb:marksman] shot of 1397d from the launch at (130, 240, 150), 112 units from the player at (100, 200, 50)",
  ]);
});

// the frame the shot's origin is in: the worldspace the player stands in outdoors, the interior cell indoors, read on
// the game the shot leaves (the server measures the origin only against a recorded place in that frame)
const shotFrom = (player: object) => {
  const on: Record<string, ((e: any) => void)[]> = {};
  const sent: any[] = [];
  const controller: any = {
    on: (name: string, cb: (e: any) => void) => (on[name] = on[name] ?? []).push(cb),
    once: () => undefined,
    emitter: {
      on: () => undefined,
      emit: (name: string, e: any) => (name === "sendMessageWithRefrId" ? sent.push(e.message) : undefined),
    },
    lookupListener: () => anything,
  };
  const sp: any = new Proxy({ Game: { getPlayer: () => player } }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  new PlayerBowShotService(sp, controller);
  const fire = (name: string, e: unknown) => (on[name] ?? []).forEach((cb) => cb(e));
  fire("projectileLaunched", { shooter: 0x14, ammo: ARROW, weapon: 0x12eb7, power: 1, originX: 130, originY: 240, originZ: 150, angleX: 0.1, angleZ: 1.2 });
  fire("projectileFlight", { shooter: 0x14, ammo: ARROW, x: 140, y: 250, z: 150, angleX: 0.1, angleZ: 1.2 });
  fire("playerBowShot", { weapon: { getFormID: () => 0x12eb7 }, ammo: { getFormID: () => ARROW }, power: 1, isSunGazing: false });
  return sent;
};

test("a bow shot outdoors names the worldspace its game holds the player in, the frame of its origin", () => {
  const sent = shotFrom({
    getPositionX: () => 100, getPositionY: () => 200, getPositionZ: () => 50,
    getWorldSpace: () => ({ getFormID: () => 0x3c }), getParentCell: () => ({ getFormID: () => 0x9732 }),
  });
  assert.equal(sent.length, 1);
  assert.equal(sent[0].worldOrCell, 0x3c);
});

test("a bow shot indoors names the interior cell, and one whose game reads neither names none", () => {
  const inside = shotFrom({
    getPositionX: () => 100, getPositionY: () => 200, getPositionZ: () => 50,
    getWorldSpace: () => null, getParentCell: () => ({ getFormID: () => 0x371dd }),
  });
  assert.equal(inside[0].worldOrCell, 0x371dd);
  const nowhere = shotFrom({
    getPositionX: () => 100, getPositionY: () => 200, getPositionZ: () => 50,
    getWorldSpace: () => null, getParentCell: () => null,
  });
  assert.equal(nowhere[0].worldOrCell, undefined);
});

test("a shot whose game's frame read fails still goes, with no frame", () => {
  const sent = shotFrom({
    getPositionX: () => 100, getPositionY: () => 200, getPositionZ: () => 50,
    getWorldSpace: () => { throw new Error("no 3D"); }, getParentCell: () => null,
  });
  assert.equal(sent.length, 1);
  assert.equal(sent[0].worldOrCell, undefined);
});

test("a hosted archer's shot names the cell its game holds the archer in", () => {
  const on: Record<string, ((e: any) => void)[]> = {};
  const queued: (() => void)[] = [];
  const sent: any[] = [];
  const host = new Proxy({ isReportable: () => true, isHeld: () => false }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const controller: any = {
    on: (name: string, cb: (e: any) => void) => (on[name] = on[name] ?? []).push(cb),
    once: (_name: string, cb: () => void) => queued.push(cb),
    emitter: {
      on: () => undefined,
      emit: (name: string, e: any) => (name === "sendMessageWithRefrId" ? sent.push(e.message) : undefined),
    },
    lookupListener: (cls: { name: string }) => (cls.name === "HostService" ? host : anything),
  };
  const archer = {
    getWorldSpace: () => null, getParentCell: () => ({ getFormID: () => 0x371dd }),
    getAnimationVariableBool: () => false, getAnimationVariableFloat: () => 0, getAngleX: () => 0, getAngleZ: () => 90,
    getEquippedWeapon: () => ({ getFormID: () => 0x302ca }),
  };
  const sp: any = new Proxy(
    { Game: { getPlayer: () => anything, getFormEx: () => archer }, Actor: { from: (f: unknown) => f } },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  new PlayerBowShotService(sp, controller);
  (on["projectileLaunched"] ?? []).forEach((cb) =>
    cb({ shooter: 0x38e5f, ammo: ARROW, weapon: 0x302ca, power: 1, originX: 10, originY: 20, originZ: 30, angleX: 0.1, angleZ: 1.2 }));
  queued.splice(0).forEach((cb) => cb());
  assert.equal(sent.length, 1);
  assert.equal(sent[0].worldOrCell, 0x371dd);
});

test("no actor, no frame", () => {
  assert.equal(PlayerBowShotService.frameOf(null), undefined);
  assert.equal(PlayerBowShotService.frameOf(undefined), undefined);
});
