// A world-caused stage is a shared step, no one player's act, whoever set it (ADR-063, ADR-073). This game's report
// of it names its place (src/sync/questActing.ts reportPlace): its root frame's self's own cell when that self is a
// placed reference (a trigger's OnTriggerEnter), else the cell of the player whose act set it, read here: another
// player's figure's under that player's acting scope (the report's `acting`), else this game's own player's, for
// every other root (a scene's, a package's, a topic info's, a perk's or a quest's fragment or event, or no self); a
// report of the seat's own cause names none. The server relays such a stage with no acting player to the games that
// have that cell loaded, and each of them arms a relayed scope with no swap, so the fragment's rows on the acting
// seat alone (a screen effect, a rumble, a lock) run on that game's own player. The platform module is a stand-in
// loaded under its name; the forms, the cells and what was sent are this file's, and the quest event's handler is the
// service's own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { FormType } from "skyrimPlatform";
import { relayScope, reportPlace } from "../src/sync/questActing";
import type { QuestStageService as QuestStageServiceClass } from "../src/services/services/questStageService";

// the scene trigger, the scene it starts and that scene's quest (Skyrim.esm)
const TRIGGER = 0xb649d;
const SCENE = 0xb649f;
const QUEST = 0x3d721;
// the cell the trigger stands in and the cell this game's player stands in, illustrative
const TRIGGER_CELL = 0x133c8;
const PLAYER_CELL = 0x9732;
const ROOT = "defaultSetStageTrigScript.OnTriggerEnter";

test("a world cause names its root's placed self's cell, else the cell its player-cell read answers, for a scene, a package, a topic info, a perk, a quest or no self alike; the seat's own cause none", () => {
  // a read the case never makes
  const unread = () => {
    throw new Error("read");
  };
  const placed = (at: number) => () => ({ placed: true, cell: at, formType: FormType.Reference });
  const unplaced = (formType: FormType) => () => ({ placed: false, cell: 0, formType });
  assert.equal(reportPlace(true, placed(TRIGGER_CELL), unread), TRIGGER_CELL);
  for (const kind of [FormType.Scene, FormType.Package, FormType.TopicInfo, FormType.Perk, FormType.Quest]) {
    assert.equal(reportPlace(true, unplaced(kind), () => PLAYER_CELL), PLAYER_CELL, `form type ${kind}`);
  }
  // a topic info the platform names a scene's line or no scene's: the same
  assert.equal(reportPlace(true, () => ({ placed: false, cell: 0, formType: FormType.TopicInfo, sceneLine: true }), () => PLAYER_CELL), PLAYER_CELL);
  assert.equal(reportPlace(true, () => ({ placed: false, cell: 0, formType: FormType.TopicInfo, sceneLine: false }), () => PLAYER_CELL), PLAYER_CELL);
  // no self, or a self this game does not hold or cannot read
  assert.equal(reportPlace(true, () => undefined, () => PLAYER_CELL), PLAYER_CELL);
  // a placed reference in no cell, a player in none, a form no load order holds
  assert.equal(reportPlace(true, placed(0), unread), undefined);
  assert.equal(reportPlace(true, unplaced(FormType.TopicInfo), () => 0), undefined);
  assert.equal(reportPlace(true, () => undefined, () => 0), undefined);
  assert.equal(reportPlace(true, placed(0xff000001), unread), undefined);
  assert.equal(reportPlace(true, unplaced(FormType.Perk), () => 0xff000001), undefined);
  // the seat's own cause, or no cause named: no place, and nothing read
  assert.equal(reportPlace(false, unread, unread), undefined);
});

test("a relayed stage with no acting player arms a relayed scope with no swap, where an act on the player runs here", () => {
  assert.equal(relayScope(undefined, false), "relayed");
});

const anything: any = new Proxy(
  function () {
    return anything;
  },
  {
    get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
    apply: () => anything,
    construct: () => anything,
  },
);
const cell = (id: number) => ({ getFormID: () => id });
// a topic info, a perk and a package whose fragments set a stage, illustrative; a form whose read throws, and one this
// game does not hold. MQ105's line TIF__000C4368 (INFO 0xc4368, Skyrim.esm), a scene's, sets MQ105's stage 280
const INFO = 0xb646a;
const SCENE_LINE = 0xc4368;
const PERK = 0xbe126;
const PACKAGE = 0xb64a1;
const BROKEN = 0xb64a0;
const UNHELD = 0xb64a2;
// another player's figure as this game holds it, that player's server id, and the cell the figure stands in here,
// illustrative; a second player whose figure this game does not hold, and a third whose figure's read fails
const FIGURE = 0xff000a12;
const FIGURE_PLAYER = 0xff000bd1;
const FIGURE_CELL = 0x9733;
const UNSEEN_PLAYER = 0xff000bd2;
const BROKEN_PLAYER = 0xff000bd3;
type Form = { placedIn?: number; getType: () => number };
const form = (type: FormType, placedIn?: number): Form => ({ placedIn, getType: () => type });
// this game's forms: the trigger placed in its cell; the scene, the topic info, the perk, the package and the quest
// placed nowhere; the figure placed in its cell
const forms: Record<number, Form> = {
  [TRIGGER]: form(FormType.Reference, TRIGGER_CELL),
  [SCENE]: form(FormType.Scene),
  [INFO]: form(FormType.TopicInfo),
  [SCENE_LINE]: form(FormType.TopicInfo),
  [PERK]: form(FormType.Perk),
  [PACKAGE]: form(FormType.Package),
  [QUEST]: form(FormType.Quest),
  [FIGURE]: form(FormType.Character, FIGURE_CELL),
};
// this game's player's cell as its read answers
let playerCell: () => { getFormID: () => number } | null = () => cell(PLAYER_CELL);
// the acting player the platform names for a reported stage (0 for none), and this game's view, which maps a player's
// server id to its figure here
let actingPlayer = 0;
const storage: Record<string, unknown> = {
  view: { getLocalRefrId: (id: number) => (id === FIGURE_PLAYER ? FIGURE : id === BROKEN_PLAYER ? BROKEN : 0) },
};
const platform = new Proxy(
  {
    printConsole: () => undefined,
    writeLogs: () => undefined,
    settings: {},
    storage,
    getActingPlayer: () => actingPlayer,
    Game: {
      getFormEx: (id: number) => {
        if (id === BROKEN) {
          throw new Error("no form");
        }
        return forms[id] ?? null;
      },
      getPlayer: () => ({ getParentCell: () => playerCell() }),
    },
    ObjectReference: {
      from: (form: Form | null) =>
        form && form.placedIn !== undefined ? { getParentCell: () => cell(form.placedIn as number) } : null,
    },
  },
  { get: (t, k) => (k in t ? (t as any)[k] : anything) },
);
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
// the message's own module, loaded as the bundle loads it
require("../src/services/messages/questStageMessage");
const { QuestStageService } = require("../src/services/services/questStageService") as {
  QuestStageService: typeof QuestStageServiceClass;
};

// one game logged in to a server sharing every quest; the reports its quest events send
const game = () => {
  const on: Record<string, ((e: any) => void)[]> = {};
  const sent: any[] = [];
  const controller: any = {
    on: (name: string, cb: (e: any) => void) => (on[name] = on[name] ?? []).push(cb),
    once: () => undefined,
    emitter: {
      on: (name: string, cb: (e: any) => void) => (on[name] = on[name] ?? []).push(cb),
      emit: (name: string, e: any) => (name === "sendMessage" ? sent.push(e.message) : undefined),
    },
    lookupListener: () => anything,
  };
  new QuestStageService(platform as any, controller);
  const fire = (name: string, e: unknown) => (on[name] ?? []).forEach((cb) => cb(e));
  fire("questStageMessage", { message: { t: 57, quest: 0, stage: 0, mode: 1, shared: [] } });
  // the platform names a root's self that is a scene's line (rootSceneLine)
  const stage = (stage: number, cause: string, rootSelf: number, rootSceneLine?: boolean) =>
    fire("questStage", { quest: { getFormID: () => QUEST }, stage, cause, root: ROOT, rootSelf, ...(rootSceneLine === undefined ? {} : { rootSceneLine }) });
  return { sent, stage };
};

test("this game's world-caused stage report names the cell its trigger stands in", () => {
  const { sent, stage } = game();
  stage(5, "world", TRIGGER);
  assert.equal(sent.length, 1);
  assert.equal(sent[0].cause, 1);
  assert.equal(sent[0].cell, TRIGGER_CELL);
});

test("a scene's or a package's fragment's world-caused stage report names this game's player's cell, and a seat-caused one no cell", () => {
  const { sent, stage } = game();
  stage(5, "world", SCENE);
  stage(10, "world", PACKAGE);
  stage(20, "seat", TRIGGER);
  assert.equal(sent.length, 3);
  assert.equal(sent[0].cell, PLAYER_CELL);
  assert.equal(sent[1].cell, PLAYER_CELL);
  assert.equal(sent[2].cause, 2);
  assert.equal("cell" in sent[2], false);
});

test("a dialogue fragment's, a perk fragment's and a quest script's world-caused stage reports name this game's player's cell, a step everyone there shares", () => {
  const { sent, stage } = game();
  stage(5, "world", INFO);
  stage(10, "world", PERK);
  stage(20, "world", QUEST);
  assert.equal(sent.length, 3);
  for (const report of sent) {
    assert.equal(report.cause, 1);
    assert.equal(report.cell, PLAYER_CELL);
  }
});

test("MQ105's line's world-caused report of stage 280 names this game's player's cell whether or not the platform names it a scene's line", () => {
  const { sent, stage } = game();
  stage(280, "world", SCENE_LINE, true);
  stage(282, "world", SCENE_LINE, false);
  stage(284, "world", SCENE_LINE);
  assert.equal(sent.length, 3);
  for (const report of sent) {
    assert.equal(report.cause, 1);
    assert.equal(report.cell, PLAYER_CELL);
  }
});

test("a world-caused report whose root names no self, a self this game does not hold or one whose read fails names this game's player's cell; one whose player stands in no cell, or whose player's read fails, still goes, with no place", () => {
  const { sent, stage } = game();
  stage(5, "world", 0);
  stage(10, "world", UNHELD);
  stage(20, "world", BROKEN);
  playerCell = () => {
    throw new Error("no 3D");
  };
  stage(30, "world", SCENE);
  playerCell = () => null;
  stage(40, "world", INFO);
  playerCell = () => cell(PLAYER_CELL);
  assert.equal(sent.length, 5);
  for (const report of sent) {
    assert.equal(report.cause, 1);
  }
  assert.deepEqual(
    sent.map((report) => report.cell),
    [PLAYER_CELL, PLAYER_CELL, PLAYER_CELL, undefined, undefined],
  );
});

test("a world-caused stage set inside another player's acting scope names the cell that player's figure stands in here, not this game's player's; a figure this game does not hold, or whose read fails, names none; a placed self still names its own cell", () => {
  const { sent, stage } = game();
  actingPlayer = FIGURE_PLAYER;
  stage(5, "world", INFO);
  stage(10, "world", 0);
  stage(20, "world", TRIGGER);
  stage(30, "seat", INFO);
  actingPlayer = UNSEEN_PLAYER;
  stage(40, "world", INFO);
  actingPlayer = BROKEN_PLAYER;
  stage(50, "world", INFO);
  actingPlayer = 0;
  assert.equal(sent.length, 6);
  assert.deepEqual(
    sent.map((report) => [report.acting, report.cell]),
    [
      [FIGURE_PLAYER, FIGURE_CELL],
      [FIGURE_PLAYER, FIGURE_CELL],
      [FIGURE_PLAYER, TRIGGER_CELL],
      [FIGURE_PLAYER, undefined],
      [UNSEEN_PLAYER, undefined],
      [BROKEN_PLAYER, undefined],
    ],
  );
});
