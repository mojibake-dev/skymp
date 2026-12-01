// The two call sites of src/sync/lookDraw.ts: RaceMenuService says which figure's look is due and marks another
// player's figure when it loads that player's look onto it, and the drawn state's apply (src/sync/movementApply.ts
// applyWeapDrawn) holds a figure's draw until its look's rebuild settles, then asks it through the native; a figure the
// rebuild found drawn is sheathed and drawn again, never sent WeapEquip, which its graph takes when drawn only for the
// player (IsNPC == 0). The platform module is a stand-in loaded under its name; the
// figure, its engine's drawn state and the graph events it is sent are this file's, and the look pass and the apply
// are the client's own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { RaceMenuService as RaceMenuServiceClass } from "../src/services/services/raceMenuService";
import type { applyWeapDrawn as applyWeapDrawnFn } from "../src/sync/movementApply";
import type { lookDraws as lookDrawsValue, LOOK_SETTLE_MS as LookSettleMs } from "../src/sync/lookDraw";

const ME = 0xff000001;
const OTHER = 0xff000000;
const FIGURE = 0xff000e1a;

// every property of the stand-in a function that returns the stand-in, so module-level reads load and a call made
// through it does nothing
const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
// the graph events and native draw asks the figure is sent
const sent: string[] = [];
const storage: Record<string, unknown> = {
  view: { getLocalRefrId: (remote: number) => (remote === OTHER ? FIGURE : 0), getRemoteRefrId: () => 0 },
};
const platform = new Proxy(
  {
    storage,
    Debug: { sendAnimationEvent: (_ac: unknown, event: string) => sent.push(event) },
    TESModPlatform: { setWeaponDrawnMode: (_ac: unknown, mode: number) => sent.push(`setWeaponDrawnMode ${mode}`) },
  },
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
const { RaceMenuService } = require("../src/services/services/raceMenuService") as {
  RaceMenuService: typeof RaceMenuServiceClass;
};
const { applyWeapDrawn } = require("../src/sync/movementApply") as { applyWeapDrawn: typeof applyWeapDrawnFn };
const { lookDraws, LOOK_SETTLE_MS } = require("../src/sync/lookDraw") as {
  lookDraws: typeof lookDrawsValue;
  LOOK_SETTLE_MS: typeof LookSettleMs;
};

// another player's figure on this seat, its engine's drawn state this file's
let engineDrawn = true;
const figureActor = {
  getFormID: () => FIGURE,
  getBaseObject: () => ({ getFormID: () => 0x7 }),
  isWeaponDrawn: () => engineDrawn,
  is3DLoaded: () => true,
};

test("RaceMenuService says a figure's look is due until its look pass loads that player's look onto it, and marks the figure for its drawn state's apply", () => {
  const sp: any = new Proxy(
    {
      storage: {},
      settings: { "skymp5-client": {} },
      Game: { getFormEx: () => figureActor, getPlayer: () => anything },
      Actor: { from: (form: unknown) => form },
      Ui: { isMenuOpen: () => false },
    },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  const controller: any = {
    on: () => undefined,
    emitter: { on: () => undefined },
    lookupListener: () => ({ getMyRemoteRefrId: () => ME }),
  };
  const svc: any = new RaceMenuService(sp, controller);
  svc.raceMenu = true;
  svc.wanted.set(OTHER, "{}");
  svc.wearsOverlayRace = () => false;
  svc.load = () => true;
  svc.persist = () => undefined;
  svc.alignRace = () => true;
  svc.openRaceMenuIfLookOn = () => undefined;
  svc.openRaceMenuIfTintsSaved = () => undefined;
  svc.sendTintSaveIfDue = () => undefined;
  assert.equal(lookDraws.after(FIGURE, true, Date.now(), false), "wait");
  // a figure no look is wanted for is never held
  assert.equal(lookDraws.after(0xff000e19, true, Date.now(), false), "none");
  svc.onUpdate();
  assert.equal(lookDraws.after(FIGURE, true, Date.now() + LOOK_SETTLE_MS, false), "apply");
});

test("the drawn state's apply never sends WeapEquip to a figure", () => {
  sent.length = 0;
  engineDrawn = false;
  lookDraws.looked(FIGURE, Date.now());
  applyWeapDrawn(figureActor as any, true);
  assert.deepEqual(sent, []);
  lookDraws.looked(FIGURE, Date.now() - LOOK_SETTLE_MS);
  applyWeapDrawn(figureActor as any, true);
  assert.deepEqual(sent, ["setWeaponDrawnMode 1"]);
  assert.ok(!(sent as string[]).includes("WeapEquip"));
});

test("a figure its look's rebuild found drawn is sheathed, then drawn, through the native", () => {
  sent.length = 0;
  engineDrawn = true;
  lookDraws.looked(FIGURE, Date.now() - LOOK_SETTLE_MS);
  applyWeapDrawn(figureActor as any, true);
  assert.deepEqual(sent, ["setWeaponDrawnMode 0"]);
  // the sheathe done, the next movement's apply asks the draw
  engineDrawn = false;
  applyWeapDrawn(figureActor as any, true);
  assert.deepEqual(sent, ["setWeaponDrawnMode 0", "setWeaponDrawnMode 1"]);
  assert.ok(!(sent as string[]).includes("WeapEquip"));
});
