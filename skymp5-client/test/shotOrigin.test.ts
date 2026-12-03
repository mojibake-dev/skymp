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
