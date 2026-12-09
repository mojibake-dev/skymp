// A world-caused stage is no player's act (ADR-063, ADR-073). This game's report of it names its place, the cell its
// root ran in here (src/sync/questActing.ts reportPlace), read by the root frame's self's form type: a placed
// reference's own cell (a trigger's OnTriggerEnter), this game's own player's cell for a scene's or a package's
// fragment, and none for a topic info's or a perk's fragment, which is a player's act, the talker's or the perk
// owner's; a report of the seat's own cause names none. The server relays such a stage with no acting player to
// the games that have that cell loaded, and each of them arms a relayed scope with no swap, so the fragment's rows on
// the acting seat alone (a screen effect, a rumble) run on that game's own player. The platform module is a stand-in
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

test("by its root's self's form type, a world cause names a placed reference's cell, this game's player's cell for a scene or a package, and none for a topic info, a perk, a quest or no self; the seat's own cause none", () => {
  // a read the case never makes
  const unread = () => {
    throw new Error("read");
  };
  const placed = (at: number) => () => ({ placed: true, cell: at, formType: FormType.Reference });
  const unplaced = (formType: FormType) => () => ({ placed: false, cell: 0, formType });
  assert.equal(reportPlace(true, placed(TRIGGER_CELL), unread), TRIGGER_CELL);
  assert.equal(reportPlace(true, unplaced(FormType.Scene), () => PLAYER_CELL), PLAYER_CELL);
  assert.equal(reportPlace(true, unplaced(FormType.Package), () => PLAYER_CELL), PLAYER_CELL);
  for (const kind of [FormType.TopicInfo, FormType.Perk, FormType.Quest]) {
    assert.equal(reportPlace(true, unplaced(kind), unread), undefined, `form type ${kind}`);
  }
  // a scene's line: a topic info whose topic is a scene's (the platform's
  // read of its topic's type) names this game's player's cell, as the scene's
  // own fragment does
  assert.equal(reportPlace(true, () => ({ placed: false, cell: 0, formType: FormType.TopicInfo, sceneLine: true }), () => PLAYER_CELL), PLAYER_CELL);
  assert.equal(reportPlace(true, () => ({ placed: false, cell: 0, formType: FormType.TopicInfo, sceneLine: false }), unread), undefined);
  assert.equal(reportPlace(true, () => undefined, unread), undefined);
  // a placed reference in no cell, a player in none, a form no load order holds
  assert.equal(reportPlace(true, placed(0), unread), undefined);
  assert.equal(reportPlace(true, unplaced(FormType.Scene), () => 0), undefined);
  assert.equal(reportPlace(true, placed(0xff000001), unread), undefined);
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
type Form = { placedIn?: number; getType: () => number };
const form = (type: FormType, placedIn?: number): Form => ({ placedIn, getType: () => type });
// this game's forms: the trigger placed in its cell; the scene, the topic info, the perk and the package placed nowhere
const forms: Record<number, Form> = {
  [TRIGGER]: form(FormType.Reference, TRIGGER_CELL),
  [SCENE]: form(FormType.Scene),
  [INFO]: form(FormType.TopicInfo),
  [SCENE_LINE]: form(FormType.TopicInfo),
  [PERK]: form(FormType.Perk),
  [PACKAGE]: form(FormType.Package),
};
// this game's player's cell as its read answers
let playerCell: () => { getFormID: () => number } | null = () => cell(PLAYER_CELL);
const platform = new Proxy(
  {
    printConsole: () => undefined,
    writeLogs: () => undefined,
    settings: {},
    storage: {},
    getActingPlayer: () => 0,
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

test("a dialogue fragment's world-caused report names no place, so its stage keeps the reporter's stamp", () => {
  const { sent, stage } = game();
  stage(5, "world", INFO);
  assert.equal(sent.length, 1);
  assert.equal(sent[0].cause, 1);
  assert.equal("cell" in sent[0], false);
});

test("MQ105's scene line's world-caused report of stage 280 names this game's player's cell, as the scene's own fragment's does; the same topic info named no scene's names none", () => {
  const { sent, stage } = game();
  stage(280, "world", SCENE_LINE, true);
  stage(282, "world", SCENE_LINE, false);
  stage(284, "world", SCENE_LINE);
  assert.equal(sent.length, 3);
  assert.equal(sent[0].cause, 1);
  assert.equal(sent[0].cell, PLAYER_CELL);
  assert.equal("cell" in sent[1], false);
  assert.equal("cell" in sent[2], false);
});

test("a perk fragment's world-caused report names no place", () => {
  const { sent, stage } = game();
  stage(5, "world", PERK);
  assert.equal(sent.length, 1);
  assert.equal(sent[0].cause, 1);
  assert.equal("cell" in sent[0], false);
});

test("a world-caused report whose root names no self, or a self this game does not hold, names no place; one whose reads fail still goes, with no place", () => {
  const { sent, stage } = game();
  stage(5, "world", 0);
  stage(10, "world", UNHELD);
  stage(20, "world", BROKEN);
  playerCell = () => {
    throw new Error("no 3D");
  };
  stage(30, "world", SCENE);
  playerCell = () => null;
  stage(40, "world", PACKAGE);
  playerCell = () => cell(PLAYER_CELL);
  assert.equal(sent.length, 5);
  for (const report of sent) {
    assert.equal(report.cause, 1);
    assert.equal("cell" in report, false);
  }
});
