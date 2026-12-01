// A relayed write to a reference's destruction through SpSnippetService's own message handler
// (src/services/services/spSnippetService.ts): the owner's ClearDestruction or SetDestroyed, sent to this game as the
// same native, is run on this game's copy, and the trap result service is told, by the generated table's family, so
// what this game knows of the reference follows the write. The platform module is a stand-in loaded under its name.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { SpSnippetService as SpSnippetServiceClass } from "../src/services/services/spSnippetService";

const VEIN = 0x10d4c0;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const platform = new Proxy({ storage: {} }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { SpSnippetService } = require("../src/services/services/spSnippetService") as { SpSnippetService: typeof SpSnippetServiceClass };

const seat = () => {
  const noted: unknown[][] = [];
  const ran: unknown[][] = [];
  const handlers: Record<string, (e: unknown) => void> = {};
  const updates: Array<() => unknown> = [];
  const listeners: Record<string, unknown> = {
    TrapResultService: {
      noteWrite: (...a: unknown[]) => { noted.push(a); },
    },
  };
  const controller: any = {
    on: () => {},
    once: (name: string, fn: () => unknown) => { if (name === "update") { updates.push(fn); } },
    emitter: { on: (name: string, fn: (e: unknown) => void) => { handlers[name] = fn; }, emit: () => {} },
    lookupListener: (cls: { name: string }) => listeners[cls.name] ?? anything,
  };
  // the vein as this game holds it: each native called on it is kept
  const vein = {
    ClearDestruction: (...a: unknown[]) => { ran.push(["ClearDestruction", ...a]); },
    SetDestroyed: (...a: unknown[]) => { ran.push(["SetDestroyed", ...a]); },
    SetScale: (...a: unknown[]) => { ran.push(["SetScale", ...a]); },
  };
  const sp: any = new Proxy({
    settings: { "skymp5-client": {} },
    Game: { getFormEx: (id: number) => (id === VEIN ? vein : null) },
    ObjectReference: { from: (form: unknown) => form },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  new SpSnippetService(sp, controller);
  const receive = (message: Record<string, unknown>) => handlers["spSnippetMessage"]({ message });
  const update = async () => {
    for (const fn of updates.splice(0)) {
      await fn();
    }
  };
  return { receive, update, noted, ran };
};

const relay = { t: 30, class: "ObjectReference", selfId: VEIN, snippetIdx: 0xffffffff };

test("a relayed ClearDestruction and SetDestroyed are run on this copy and noted as the owner's writes", async () => {
  const { receive, update, noted, ran } = seat();
  receive({ ...relay, function: "ClearDestruction", arguments: [], seq: 7 });
  await update();
  receive({ ...relay, function: "SetDestroyed", arguments: [false], seq: 8 });
  await update();
  receive({ ...relay, function: "SetDestroyed", arguments: [true], seq: 9 });
  await update();
  assert.deepEqual(noted, [
    [VEIN, "ClearDestruction", false],
    [VEIN, "SetDestroyed", false],
    [VEIN, "SetDestroyed", true],
  ]);
  assert.deepEqual(ran, [["ClearDestruction"], ["SetDestroyed", false], ["SetDestroyed", true]]);
});

test("a relayed native of another family is run and noted nowhere", async () => {
  const { receive, update, noted, ran } = seat();
  receive({ ...relay, function: "SetScale", arguments: [2], seq: 3 });
  await update();
  assert.deepEqual(noted, []);
  assert.deepEqual(ran, [["SetScale", 2]]);
});
