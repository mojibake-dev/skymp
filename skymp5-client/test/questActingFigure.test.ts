// Whom a quest's NPC follows (the platform's package target hook, PackageTargetRoute.h): the host's game runs Brother
// Verulus and sets DA11's stage inside the guest's acting scope (QUST DA11 2c358:Skyrim.esm), so its own report names
// the guest as DA11's acting player and QuestStageService crosses the guest's figure here to the platform's table
// (setQuestActingFigure), once. A platform without the export, or one whose export throws, crosses nothing and the
// report still goes; the next note tries again. The platform module is a stand-in loaded under its name; the forms,
// the figure and what was sent are this file's, and the quest event's handler is the service's own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { QuestStageService as QuestStageServiceClass } from "../src/services/services/questStageService";

const DA11 = 0x2c358;
// the guest's server id and its figure on the host's game, illustrative
const GUEST = 0xff000bd1;
const GUEST_FIGURE = 0xff000a12;
const ROOT = "DA11VerulusScript.OnActivate";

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
// the platform's export as this case's platform has it: none, one that throws, or one that stores
let figureExport: ((questId: number, figureLocalId: number) => boolean) | undefined;
const crossed: Array<[number, number]> = [];
const platform = new Proxy(
  {
    printConsole: () => undefined,
    writeLogs: () => undefined,
    settings: {},
    storage: { view: { getLocalRefrId: (id: number) => (id === GUEST ? GUEST_FIGURE : 0) } },
    getActingPlayer: () => GUEST,
    Game: { getFormEx: () => null, getPlayer: () => ({ getParentCell: () => null }) },
    ObjectReference: { from: () => null },
  },
  { get: (t, k) => (k === "setQuestActingFigure" ? figureExport : k in t ? (t as any)[k] : anything) },
);
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
require("../src/services/messages/questStageMessage");
const { QuestStageService } = require("../src/services/services/questStageService") as {
  QuestStageService: typeof QuestStageServiceClass;
};
const { questActing } = require("../src/sync/questActing") as typeof import("../src/sync/questActing");

// the host's game logged in to a server sharing every quest, and the reports its quest events send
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
  questActing.clear();
  new QuestStageService(platform as any, controller);
  const fire = (name: string, e: unknown) => (on[name] ?? []).forEach((cb) => cb(e));
  fire("questStageMessage", { message: { t: 57, quest: 0, stage: 0, mode: 1, shared: [] } });
  const stage = (stage: number) => fire("questStage", { quest: { getFormID: () => DA11 }, stage, cause: "world", root: ROOT, rootSelf: 0 });
  return { sent, stage };
};

// a platform's export that stores
const stores = (quest: number, figure: number) => {
  crossed.push([quest, figure]);
  return true;
};

// each case's game made while the last case's platform still stores, so the last case's figures are cleared there
test("the host's report of DA11's stage set inside the guest's acting scope crosses the guest's figure to the platform once", () => {
  figureExport = stores;
  const { sent, stage } = game();
  crossed.length = 0;
  stage(40);
  stage(50);
  assert.equal(sent.length, 2);
  assert.equal(sent[0].acting, GUEST);
  assert.deepEqual(crossed, [[DA11, GUEST_FIGURE]]);
});

test("a platform without the export, or whose export throws, crosses nothing and the report still goes; the next note crosses it", () => {
  figureExport = stores;
  const { sent, stage } = game();
  crossed.length = 0;
  figureExport = undefined;
  stage(40);
  figureExport = () => {
    throw new Error("no table");
  };
  stage(50);
  figureExport = stores;
  stage(60);
  assert.equal(sent.length, 3);
  assert.deepEqual(crossed, [[DA11, GUEST_FIGURE]]);
});
