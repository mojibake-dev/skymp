// The call sites of src/sync/figurePerks.ts: FigurePerksService gives another player's perk state and actor values,
// named by that player, to its figure on this game through the platform's setFigurePerks and Actor.SetActorValue,
// and PerkService and ActorValuesService leave a named one alone, so this game's own player never takes another
// player's. The platform module is a stand-in loaded under its name; the figures, the player, the perk and the calls
// made on them and through the natives are this file's, and the message handlers and the update passes are the
// services' own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { FigurePerksService as FigurePerksServiceClass } from "../src/services/services/figurePerksService";
import type { PerkService as PerkServiceClass } from "../src/services/services/perkService";
import type { ActorValuesService as ActorValuesServiceClass } from "../src/services/services/actorValuesService";

const OTHER = 0xff000001;
const FIGURE = 0xff000e1a;
const REMADE = 0xff000e2b;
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
// the other player's figure on this seat, by the view
let figureOf = FIGURE;
const storage: Record<string, unknown> = {
  view: { getLocalRefrId: (remote: number) => (remote === OTHER ? figureOf : 0), getRemoteRefrId: () => 0 },
};
// one tree perk, in Sneak's tree, which the player's game holds
const perk = { getFormID: () => PERK };
const platform = new Proxy(
  {
    storage,
    ActorValueInfo: {
      getActorValueInfoByName: (name: string) =>
        name === "Sneak" ? { getPerks: (_player: unknown, unowned: boolean) => (unowned ? [] : [perk]) } : null,
    },
    Perk: { from: (form: unknown) => form },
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
const { FigurePerksService } = require("../src/services/services/figurePerksService") as {
  FigurePerksService: typeof FigurePerksServiceClass;
};
const { PerkService } = require("../src/services/services/perkService") as { PerkService: typeof PerkServiceClass };
const { ActorValuesService } = require("../src/services/services/actorValuesService") as {
  ActorValuesService: typeof ActorValuesServiceClass;
};

const hex = (n: number) => n.toString(16);

// one seat with the three services: the calls made on the figures, on this game's player and through the natives,
// and the applies PerkService queued for the next update. `native` false is a platform without setFigurePerks;
// `failOnce` a setFigurePerks whose first call throws
const seat = (opts: { native?: boolean; failOnce?: boolean } = {}) => {
  figureOf = FIGURE;
  const calls: string[] = [];
  const on: Record<string, ((e: unknown) => void)[]> = {};
  const heard: Record<string, ((e: unknown) => void)[]> = {};
  const queued: (() => void)[] = [];
  const figure = (id: number) => ({
    getFormID: () => id,
    is3DLoaded: () => true,
    setActorValue: (name: string, value: number) => calls.push(`figure ${hex(id)} ${name} ${value}`),
  });
  const figures = new Map([FIGURE, REMADE].map((id) => [id, figure(id)]));
  const player = {
    getFormID: () => 0x14,
    hasPerk: () => false,
    addPerk: (p: typeof perk) => calls.push(`player addPerk ${hex(p.getFormID())}`),
    removePerk: (p: typeof perk) => calls.push(`player removePerk ${hex(p.getFormID())}`),
  };
  let failing = !!opts.failOnce;
  const natives: Record<string, unknown> =
    opts.native === false
      ? // named, so the stand-in's catch-all does not answer it
        { setFigurePerks: undefined }
      : {
          setFigurePerks: (id: number, perks: number[], fresh: boolean) => {
            if (failing) {
              failing = false;
              throw new Error("refused");
            }
            calls.push(`setFigurePerks ${hex(id)} [${perks.map(hex)}] ${fresh}`);
            return true;
          },
        };
  const controller: any = {
    on: (name: string, cb: (e: unknown) => void) => (on[name] = on[name] ?? []).push(cb),
    once: (_name: string, cb: () => void) => queued.push(cb),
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
      Game: {
        getFormEx: (id: number) => (id === PERK ? perk : figures.get(id) ?? null),
        getPlayer: () => player,
        setPerkPoints: (n: number) => calls.push(`setPerkPoints ${n}`),
      },
      Actor: { from: (form: unknown) => form },
      Ui: { isMenuOpen: () => false },
      callNative: (cls: string, fn: string) => {
        calls.push(`${cls}.${fn}`);
        return fn === "GetActorValueBases" ? [] : true;
      },
      ...natives,
    },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  new PerkService(sp, controller);
  new ActorValuesService(sp, controller);
  new FigurePerksService(sp, controller);
  const hear = (name: string, message: unknown) => (heard[name] ?? []).forEach((cb) => cb({ message }));
  // the update at `at` ms
  const update = (at: number) => {
    const realNow = Date.now;
    Date.now = () => at;
    try {
      (on["update"] ?? []).forEach((cb) => cb(undefined));
    } finally {
      Date.now = realNow;
    }
  };
  const runQueued = () => queued.splice(0).forEach((cb) => cb());
  return { calls, hear, update, queued, runQueued };
};

const perksOf = (actor?: number) => ({ t: 68, perks: [PERK], points: actor === undefined ? 1 : 0, actor });
const valuesOf = (actor?: number) => ({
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
  actor,
});

test("another player's perk state and actor values go onto its figure on this game, never onto this game's own player", () => {
  const s = seat();
  s.hear("perkStateMessage", perksOf(OTHER));
  s.hear("actorValuesMessage", valuesOf(OTHER));
  s.update(10_000);
  assert.deepEqual(s.calls, ["setFigurePerks ff000e1a [1e001] true", "figure ff000e1a Sneak 62"]);
  assert.equal(s.queued.length, 0);
});

test("this game's own perk state and actor values still go onto its own player, and no figure takes them", () => {
  const s = seat();
  s.hear("perkStateMessage", perksOf());
  s.hear("actorValuesMessage", valuesOf());
  s.update(10_000);
  // PerkService's apply runs on the update after its message
  assert.equal(s.queued.length, 1);
  s.runQueued();
  assert.ok(s.calls.includes("TESModPlatform.SetActorValueBase"));
  assert.ok(s.calls.includes("player addPerk 1e001"));
  assert.ok(s.calls.includes("setPerkPoints 1"));
  assert.deepEqual(
    s.calls.filter((c) => c.startsWith("setFigurePerks") || c.startsWith("figure ")),
    [],
  );
});

test("a figure made anew hands its old id back to the engine before it takes its player's perks afresh, a pass a second after the last", () => {
  const s = seat();
  s.hear("perkStateMessage", perksOf(OTHER));
  s.update(10_000);
  figureOf = REMADE;
  s.update(10_500);
  assert.deepEqual(s.calls, ["setFigurePerks ff000e1a [1e001] true"]);
  s.update(11_000);
  assert.deepEqual(s.calls, [
    "setFigurePerks ff000e1a [1e001] true",
    "setFigurePerks ff000e1a [] true",
    "setFigurePerks ff000e2b [1e001] true",
  ]);
});

test("on a platform without setFigurePerks a figure still takes its player's skills", () => {
  const s = seat({ native: false });
  s.hear("perkStateMessage", perksOf(OTHER));
  s.hear("actorValuesMessage", valuesOf(OTHER));
  s.update(10_000);
  s.update(11_000);
  assert.deepEqual(s.calls, ["figure ff000e1a Sneak 62"]);
});

test("a give the platform refuses with a throw is tried again on the next pass", () => {
  const s = seat({ failOnce: true });
  s.hear("perkStateMessage", perksOf(OTHER));
  s.update(10_000);
  assert.deepEqual(s.calls, []);
  s.update(11_000);
  assert.deepEqual(s.calls, ["setFigurePerks ff000e1a [1e001] true"]);
});
