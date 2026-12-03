// A puzzle pillar at a grant of its cell, through the services' own paths (objectAnimationService.ts: a relayed turn
// is the record's last event as this game knows it, and the grant's re-sync feeds the pillar's own script the turns
// to that event's side as activations; scriptStateService.ts: a script record applied to the pillar). The platform
// module is a stand-in loaded under its name; the pillar, which counts the activations it was fed, and the platform
// natives' answers are this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { ObjectAnimationService as ObjectAnimationServiceClass } from "../src/services/services/objectAnimationService";
import type { ScriptStateService as ScriptStateServiceClass } from "../src/services/services/scriptStateService";

// Bleak Falls Temple's third puzzle pillar (base 0xaa8ce) and its cell
const PILLAR = 0xaa8cd;
// the stand-in's base: Bleak Falls' pillar's, or the NoFurn pillar's 0xf13ae (the same graph under another script)
let pillarBase = 0xaa8ce;
const TEMPLE = 0x371de;

// every property of the stand-in a function that returns the stand-in, so module-level reads load and a call made
// through it does nothing
const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

// what the pillar's graph was sent, and the activations its script was fed
const sentToGraph: string[] = [];
let fed = 0;
const pillar = {
  getFormID: () => PILLAR,
  is3DLoaded: () => true,
  playAnimation: (event: string) => {
    sentToGraph.push(event);
    return true;
  },
  activate: () => {
    fed++;
    return true;
  },
  getParentCell: () => ({ getFormID: () => TEMPLE }),
  getBaseObject: () => ({ getFormID: () => pillarBase, getType: () => 0 }),
};

// the pillar's attached script as the game's VM holds it (each class of its chain with its properties and named
// states: Skyrim Platform's getScriptShapes) and the shape table laid beside papyrus-scripts.txt (
// getShapeTable): a pillar by its script's shape, whatever its base
const PILLAR_SCRIPTS = [[{ name: "defaultPuzzlePillarNoFurn", properties: ["initialState", "solveState"], states: ["busy", "position01", "position02", "position03"] }]];
const SHAPE_TABLE = [{ shape: "pillar", properties: ["initialState", "solveState"], states: ["busy", "position01", "position02", "position03"] }];

const platform = new Proxy({
  storage: {},
  ObjectReference: { from: (f: unknown) => (f === pillar ? pillar : null) },
  FormType: { Furniture: -1 },
  getScriptShapes: (formId: number) => (formId === pillar.getFormID() ? PILLAR_SCRIPTS : []),
  getShapeTable: () => SHAPE_TABLE,
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
// the platform under both names the client's modules import it by
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { ObjectAnimationService } = require("../src/services/services/objectAnimationService") as { ObjectAnimationService: typeof ObjectAnimationServiceClass };
const { ScriptStateService } = require("../src/services/services/scriptStateService") as { ScriptStateService: typeof ScriptStateServiceClass };

// the natives the record's apply calls: the record's scripts taken
const sp: any = new Proxy({
  settings: { "skymp5-client": {} },
  storage: {},
  Actor: { from: () => null },
  Game: { getFormEx: (id: number) => (id === PILLAR ? pillar : null), getPlayer: () => ({}) },
  callNative: (cls: string, fn: string) => {
    if (cls === "TESModPlatform" && fn === "ApplyScriptState") {
      return JSON.stringify({ applied: true, scripts: [], blanked: [] });
    }
    return anything;
  },
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

// a game that watches the temple as a guest, then is granted it
const seat = () => {
  sentToGraph.length = 0;
  fed = 0;
  let hosted = false;
  // the newest relay's seq this game took for the pillar
  let lastSeq: number | undefined;
  const onces: Array<() => void> = [];
  const messages: Record<string, Array<(e: unknown) => void>> = {};
  const listeners: Record<string, unknown> = {
    SpSnippetService: { seqOf: () => lastSeq, raiseSeq: () => {} },
    HostService: { epochForActor: () => (hosted ? 3 : 0), ownerFlips: () => 0, hostsCell: () => hosted, isHostedHere: () => hosted },
  };
  const controller: any = {
    on: () => {},
    once: (_name: string, fn: () => void) => { onces.push(fn); },
    emitter: {
      on: (name: string, fn: (e: unknown) => void) => { (messages[name] ??= []).push(fn); },
      emit: () => {},
    },
    lookupListener: (cls: { name: string }) => listeners[cls.name],
  };
  const animation: any = new ObjectAnimationService(sp, controller);
  const state: any = new ScriptStateService(sp, controller);
  listeners.ObjectAnimationService = animation;
  listeners.ScriptStateService = state;
  // the create word subscribed this game to the pillar
  animation.subscribed.add(PILLAR);
  state.persistMarks = () => {};
  state.finish = () => {};
  // the host's script's relay of a turn, seq `seq`, played on this game's copy
  const relay = (event: string, seq: number) => {
    lastSeq = seq;
    animation.play(PILLAR, event, seq);
  };
  // the pillar's script record of seq `seq`, its view `view`, applied as a guest
  const record = (view: string, seq: number) => {
    const h = {
      m: { seq }, scripts: "", view, receivedAt: 0, foundAt: 0, marked: false, carried: [], claim: 0,
      phase: "apply", nextTryAt: 0, appliedAt: 0, reason: "", viewTries: 0, vars: [], graph: "",
    };
    return state.apply(PILLAR, h, pillar, 1000, 0, undefined);
  };
  // the temple granted to this game: the grant's work on the next update, then the re-sync's waits
  const grant = async () => {
    hosted = true;
    for (const fn of messages["cellHostChanged"] ?? []) {
      fn({ cell: TEMPLE, hosted: true });
    }
    for (const fn of onces.splice(0)) {
      fn();
    }
    for (let i = 0; i < 20; i++) {
      await new Promise<void>((done) => setImmediate(done));
    }
  };
  return { relay, record, grant, animation };
};

test("a grant feeds a pillar's script the turn to the record's side when no script record of it was applied here", async () => {
  const { relay, grant } = seat();
  relay("Trigger01", 5);
  await grant();
  assert.equal(fed, 1);
});

test("a script record applied to a pillar puts its script on the side the record's view names", () => {
  const { relay, record, animation } = seat();
  relay("Trigger01", 5);
  record("Trigger01", 5);
  assert.equal(animation.scriptSide.get(PILLAR), 2);
});

test("a grant feeds a pillar's script no turn once a script record of it was applied on this game", async () => {
  const { relay, record, grant } = seat();
  relay("Trigger01", 5);
  record("Trigger01", 5);
  await grant();
  assert.equal(fed, 0);
  // the graph is put on the script's side, the record's, with its jump
  assert.deepEqual(sentToGraph, ["Trigger01", "StartState02"]);
});

test("a grant feeds a pillar of another base than Bleak Falls' the turn to the record's side when no script record of it was applied here", async () => {
  pillarBase = 0xf13ae;
  try {
    const { relay, grant } = seat();
    relay("Trigger01", 5);
    await grant();
    assert.equal(fed, 1);
  } finally {
    pillarBase = 0xaa8ce;
  }
});
