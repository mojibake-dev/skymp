// src/sync/scriptShape.ts: a world object known by its attached scripts' shape against the shape table. The class
// shapes are the game's own, as the manifest's `where` answers print them (docs/manifests where-defaultpuzzlepillarscript,
// where-defaultpuzzlepillarnofurn, where-dlc1trapcrossbow, where-trapbase: each class's properties and named states);
// the table's row is the pillar's, as the shape table laid beside papyrus-scripts.txt holds it.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { ShapeReader, shapesOf, ScriptClassShape, ShapeRow } from "../src/sync/scriptShape";

const TABLE: ShapeRow[] = [
  { shape: "pillar", properties: ["initialState", "solveState"], states: ["busy", "position01", "position02", "position03"] },
];
const pillarStates = ["busy", "position01", "position02", "position03"];
const NOFURN_PILLAR: ScriptClassShape[][] = [[{ name: "defaultPuzzlePillarNoFurn", properties: ["initialState", "solveState"], states: pillarStates }]];
const BLEAK_FALLS_PILLAR: ScriptClassShape[][] = [[{ name: "defaultPuzzlePillarScript", properties: ["initialState", "solveState"], states: pillarStates }]];
const CROSSBOW_TRAP: ScriptClassShape[][] = [[
  {
    name: "DLC1TrapCrossbow",
    properties: ["bolt", "crossbow", "DLC1TrapCrossbowNeededMessage", "fireAllShots", "hasLoadedOnce", "initialDelay", "isFiring", "isLoaded",
      "messageReturn", "shotCount", "shotFired", "startDisarmed", "TrapCrossbowAmmo", "TrapCrossbowWeapon", "weaponResolved"],
    states: ["disarmed", "reset"],
  },
  {
    name: "TrapBase",
    properties: ["damage", "fireOnlyOnce", "hitBase", "init", "lastActivateRef", "loop", "overrideLoop", "trapDisarmed", "TrapLevel", "WindupSound"],
    states: ["doonce", "hold", "idle", "on", "reset"],
  },
]];

test("a NoFurn pillar's script and Bleak Falls' pillar's are the pillar's shape", () => {
  assert.deepEqual(shapesOf(NOFURN_PILLAR, TABLE), ["pillar"]);
  assert.deepEqual(shapesOf(BLEAK_FALLS_PILLAR, TABLE), ["pillar"]);
});

test("a crossbow trap's chain and a puzzle-door wheel with no script are no shape the table names", () => {
  assert.deepEqual(shapesOf(CROSSBOW_TRAP, TABLE), []);
  assert.deepEqual(shapesOf([], TABLE), []);
});

test("a shape's names are matched without case, on one script's chain, and a row whose names split across two scripts is no match", () => {
  const lower: ScriptClassShape[][] = [[{ name: "x", properties: ["INITIALSTATE", "solvestate"], states: ["Busy", "POSITION01", "position02", "Position03"] }]];
  assert.deepEqual(shapesOf(lower, TABLE), ["pillar"]);
  const parent: ScriptClassShape[][] = [[
    { name: "child", properties: ["solveState"], states: [] },
    { name: "parent", properties: ["initialState"], states: pillarStates },
  ]];
  assert.deepEqual(shapesOf(parent, TABLE), ["pillar"]);
  const split: ScriptClassShape[][] = [
    [{ name: "a", properties: ["initialState", "solveState"], states: [] }],
    [{ name: "b", properties: [], states: pillarStates }],
  ];
  assert.deepEqual(shapesOf(split, TABLE), []);
});

test("no table, no shape", () => {
  assert.deepEqual(shapesOf(NOFURN_PILLAR, []), []);
});

// the platform's two reads as a stand-in: the scripts each reference has (none yet for one the VM has not attached),
// and each read counted
const reader = (scripts: Map<number, ScriptClassShape[][]>, kept?: number) => {
  const asked: number[] = [];
  const lines: string[] = [];
  let tables = 0;
  const r = new ShapeReader(
    (id) => { asked.push(id); return scripts.get(id) ?? []; },
    () => { ++tables; return TABLE; },
    (line) => lines.push(line),
    kept,
  );
  return { r, asked, lines, tables: () => tables };
};

test("the reader asks the platform once for a reference whose scripts it read, and again for one with none attached yet", () => {
  const scripts = new Map<number, ScriptClassShape[][]>([[1, NOFURN_PILLAR]]);
  const { r, asked, lines, tables } = reader(scripts);
  assert.deepEqual([r.shapes(1), r.shapes(1)], [["pillar"], ["pillar"]]);
  assert.deepEqual([r.shapes(2), r.shapes(2)], [[], []]);
  scripts.set(2, CROSSBOW_TRAP);
  assert.deepEqual(r.shapes(2), []);
  assert.deepEqual(asked, [1, 2, 2, 2]);
  assert.equal(tables(), 1);
  assert.deepEqual(lines, ["script shapes known: pillar"]);
});

test("the reader's cache starts over past the references it keeps", () => {
  const scripts = new Map<number, ScriptClassShape[][]>([[1, NOFURN_PILLAR], [2, CROSSBOW_TRAP], [3, NOFURN_PILLAR]]);
  const { r, asked } = reader(scripts, 2);
  r.shapes(1);
  r.shapes(2);
  r.shapes(3);
  r.shapes(1);
  assert.deepEqual(asked, [1, 2, 3, 1]);
});

test("a platform without the reads knows no shape, and says so once", () => {
  const noScripts = new ShapeReader(() => { throw new Error("getScriptShapes is not a function"); }, () => TABLE, () => {});
  assert.deepEqual(noScripts.shapes(1), []);
  const lines: string[] = [];
  const noTable = new ShapeReader(() => NOFURN_PILLAR, () => { throw new Error("getShapeTable is not a function"); }, (line) => lines.push(line));
  assert.deepEqual([noTable.shapes(1), noTable.shapes(2)], [[], []]);
  assert.deepEqual(lines, [
    "no script shape known: the platform's shape table is unread (Error: getShapeTable is not a function)",
    "script shapes known: none",
  ]);
});
