// A world-caused stage is no player's act (ADR-063, ADR-073). This game's report of it names its place, the cell its
// root ran in here (src/sync/questActing.ts reportPlace): the root frame's self's own cell when that self is a placed
// reference (a trigger's OnTriggerEnter), else, for a scene's fragment whose self is the scene, this game's own
// player's cell; a report of the seat's own cause names none. The server relays such a stage with no acting player to
// the games that have that cell loaded, and each of them arms a relayed scope with no swap, so the fragment's rows on
// the acting seat alone (a screen effect, a rumble) run on that game's own player. The platform module is a stand-in
// loaded under its name; the forms, the cells and what was sent are this file's, and the quest event's handler is the
// service's own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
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

test("a world cause names the cell its root's self stands in, else this game's player's cell, and the seat's own cause none", () => {
  assert.equal(reportPlace(true, () => TRIGGER_CELL, () => PLAYER_CELL), TRIGGER_CELL);
  // a scene's fragment: its self is the scene, which stands in no cell
  assert.equal(reportPlace(true, () => 0, () => PLAYER_CELL), PLAYER_CELL);
  // neither read names a cell, or one names a form no load order holds
  assert.equal(reportPlace(true, () => 0, () => 0), undefined);
  assert.equal(reportPlace(true, () => 0xff000001, () => 0), undefined);
  // the seat's own cause, or no cause named: no place, and nothing read
  const unread = () => {
    throw new Error("read");
  };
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
// this game's forms: the trigger placed in its cell, the scene placed nowhere; a form whose read throws
const forms: Record<number, { placedIn?: number }> = { [TRIGGER]: { placedIn: TRIGGER_CELL }, [SCENE]: {} };
const BROKEN = 0xb64a0;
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
      from: (form: { placedIn?: number } | null) =>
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
  const stage = (stage: number, cause: string, rootSelf: number) =>
    fire("questStage", { quest: { getFormID: () => QUEST }, stage, cause, root: ROOT, rootSelf });
  return { sent, stage };
};

test("this game's world-caused stage report names the cell its trigger stands in", () => {
  const { sent, stage } = game();
  stage(5, "world", TRIGGER);
  assert.equal(sent.length, 1);
  assert.equal(sent[0].cause, 1);
  assert.equal(sent[0].cell, TRIGGER_CELL);
});

test("a scene fragment's world-caused stage report names this game's player's cell, and a seat-caused one no cell", () => {
  const { sent, stage } = game();
  stage(5, "world", SCENE);
  stage(10, "seat", TRIGGER);
  assert.equal(sent.length, 2);
  assert.equal(sent[0].cell, PLAYER_CELL);
  assert.equal(sent[1].cause, 2);
  assert.equal("cell" in sent[1], false);
});

test("a world-caused report whose root names no self takes this game's player's cell; one whose reads fail still goes, with no place", () => {
  const { sent, stage } = game();
  stage(5, "world", 0);
  playerCell = () => {
    throw new Error("no 3D");
  };
  stage(10, "world", BROKEN);
  playerCell = () => null;
  stage(20, "world", SCENE);
  playerCell = () => cell(PLAYER_CELL);
  assert.equal(sent.length, 3);
  assert.equal(sent[0].cell, PLAYER_CELL);
  assert.equal(sent[1].cause, 1);
  assert.equal("cell" in sent[1], false);
  assert.equal("cell" in sent[2], false);
});
