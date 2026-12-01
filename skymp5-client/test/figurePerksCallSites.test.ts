// The call sites of src/sync/figurePerks.ts: FigurePerksService gives another player's perk state and actor values,
// named by that player, to its figure on this game through the platform's setFigurePerks and Actor.SetActorValue,
// and PerkService and ActorValuesService leave a named one alone, so this game's own player never takes another
// player's. The platform module is a stand-in loaded under its name; the figure and the calls made on it and on the
// player's natives are this file's, and the message handlers and the update passes are the services' own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { FigurePerksService as FigurePerksServiceClass } from "../src/services/services/figurePerksService";
import type { PerkService as PerkServiceClass } from "../src/services/services/perkService";
import type { ActorValuesService as ActorValuesServiceClass } from "../src/services/services/actorValuesService";

const OTHER = 0xff000001;
const FIGURE = 0xff000e1a;
const PERK = 0x1e001;

// every property of the stand-in a function that returns the stand-in, so module-level reads load and a call made
// through it does nothing
const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const storage: Record<string, unknown> = {
  view: { getLocalRefrId: (remote: number) => (remote === OTHER ? FIGURE : 0), getRemoteRefrId: () => 0 },
};
const platform = new Proxy({ storage }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
// the platform under both names the client's modules import it by
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { FigurePerksService } = require("../src/services/services/figurePerksService") as {
  FigurePerksService: typeof FigurePerksServiceClass;
};
const { PerkService } = require("../src/services/services/perkService") as { PerkService: typeof PerkServiceClass };
const { ActorValuesService } = require("../src/services/services/actorValuesService") as {
  ActorValuesService: typeof ActorValuesServiceClass;
};

// one seat with the three services: the calls made on another player's figure and through the player's natives,
// and the applies PerkService queued for the next update
const seat = () => {
  const calls: string[] = [];
  const on: Record<string, ((e: unknown) => void)[]> = {};
  const heard: Record<string, ((e: unknown) => void)[]> = {};
  let queued = 0;
  const figure = {
    getFormID: () => FIGURE,
    is3DLoaded: () => true,
    setActorValue: (name: string, value: number) => calls.push(`figure ${name} ${value}`),
  };
  const controller: any = {
    on: (name: string, cb: (e: unknown) => void) => (on[name] = on[name] ?? []).push(cb),
    once: () => queued++,
    emitter: {
      on: (name: string, cb: (e: unknown) => void) => (heard[name] = heard[name] ?? []).push(cb),
      emit: () => undefined,
    },
    lookupListener: () => anything,
  };
  const sp: any = new Proxy(
    {
      storage,
      settings: { "skymp5-client": {} },
      Game: { getFormEx: (id: number) => (id === FIGURE ? figure : null), getPlayer: () => anything },
      Actor: { from: (form: unknown) => form },
      Ui: { isMenuOpen: () => false },
      callNative: (cls: string, fn: string) => {
        calls.push(`${cls}.${fn}`);
        return fn === "GetActorValueBases" ? [] : true;
      },
      setFigurePerks: (id: number, perks: number[], fresh: boolean) =>
        calls.push(`setFigurePerks ${id.toString(16)} [${perks.map((p) => p.toString(16))}] ${fresh}`),
    },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  new PerkService(sp, controller);
  new ActorValuesService(sp, controller);
  new FigurePerksService(sp, controller);
  const hear = (name: string, message: unknown) => (heard[name] ?? []).forEach((cb) => cb({ message }));
  const update = () => (on["update"] ?? []).forEach((cb) => cb(undefined));
  return { calls, hear, update, queued: () => queued };
};

test("another player's perk state and actor values go onto its figure on this game, never onto this game's own player", () => {
  const s = seat();
  s.hear("perkStateMessage", { t: 68, perks: [PERK], points: 0, actor: OTHER });
  s.hear("actorValuesMessage", {
    t: 40,
    bases: [
      { av: 15, base: 62 },
      { av: 24, base: 180 },
    ],
    skills: [],
    xp: 0,
    threshold: 0,
    level: 21,
    legendary: [],
    actor: OTHER,
  });
  s.update();
  assert.deepEqual(s.calls, [`setFigurePerks ff000e1a [1e001] true`, "figure Sneak 62"]);
  assert.equal(s.queued(), 0);
});

test("this game's own perk state and actor values still go onto its own player, and no figure takes them", () => {
  const s = seat();
  s.hear("perkStateMessage", { t: 68, perks: [PERK], points: 1 });
  s.hear("actorValuesMessage", {
    t: 40,
    bases: [{ av: 15, base: 62 }],
    skills: [],
    xp: 0,
    threshold: 0,
    level: 21,
    legendary: [],
  });
  s.update();
  // PerkService's apply waits for the next update; ActorValuesService's ran on this one
  assert.equal(s.queued(), 1);
  assert.ok(s.calls.includes("TESModPlatform.SetActorValueBase"));
  assert.deepEqual(
    s.calls.filter((c) => c.startsWith("setFigurePerks") || c.startsWith("figure ")),
    [],
  );
});
