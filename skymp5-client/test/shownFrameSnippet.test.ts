// SpSnippetService's two hand-offs for a shown frame (src/services/services/spSnippetService.ts), through its own
// message handler. On the object's owner a snippet that carries a `graph` is kept for the owed turns and nothing is
// run; on every other game a relayed latent animation is played with the event its wait ends on, the relay's second
// argument. The platform module is a stand-in loaded under its name; ObjectAnimationService is this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { SpSnippetService as SpSnippetServiceClass } from "../src/services/services/spSnippetService";

const PILLAR = 0xaa8cb;
const FRAME = "4e80010100000013005275696e7350757a7a6c6550696c6c617230312a0000000000";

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
  const shown: unknown[][] = [];
  const played: unknown[][] = [];
  const handlers: Record<string, (e: unknown) => void> = {};
  const updates: Array<() => unknown> = [];
  const listeners: Record<string, unknown> = {
    ObjectAnimationService: {
      noteShown: (...a: unknown[]) => { shown.push(a); },
      play: (...a: unknown[]) => { played.push(a); },
    },
  };
  const controller: any = {
    on: () => {},
    once: (name: string, fn: () => unknown) => { if (name === "update") { updates.push(fn); } },
    emitter: { on: (name: string, fn: (e: unknown) => void) => { handlers[name] = fn; }, emit: () => {} },
    lookupListener: (cls: { name: string }) => listeners[cls.name] ?? anything,
  };
  const sp: any = new Proxy({ settings: { "skymp5-client": {} } }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  new SpSnippetService(sp, controller);
  const receive = (message: Record<string, unknown>) => handlers["spSnippetMessage"]({ message });
  const update = async () => {
    for (const fn of updates.splice(0)) {
      await fn();
    }
  };
  return { receive, update, shown, played, updates };
};

const relay = { t: 30, class: "ObjectReference", function: "PlayAnimation", selfId: PILLAR, snippetIdx: 0xffffffff };

test("a snippet that carries a graph state is kept for the pillar's owed turns, by its event and sequence, and nothing is run", async () => {
  const { receive, update, shown, played, updates } = seat();
  receive({ ...relay, arguments: ["Trigger03"], seq: 3, graph: FRAME });
  assert.deepEqual(shown, [[PILLAR, "Trigger03", 3, FRAME]]);
  assert.equal(updates.length, 0);
  await update();
  assert.deepEqual(played, []);
  // a frame with no event, or on a subject that is no game-file reference, is kept nowhere and run nowhere
  receive({ ...relay, arguments: [], seq: 4, graph: FRAME });
  receive({ ...relay, selfId: 0xff000005, arguments: ["Trigger01"], seq: 5, graph: FRAME });
  await update();
  assert.equal(shown.length, 1);
  assert.deepEqual(played, []);
});

test("a relayed latent animation is played with the event its wait ends on, and a plain one with none", async () => {
  const { receive, update, played } = seat();
  receive({ ...relay, arguments: ["Trigger01", "Turned01"], seq: 5 });
  await update();
  assert.deepEqual(played, [[PILLAR, "Trigger01", 5, "Turned01"]]);
  receive({ ...relay, arguments: ["Open"], seq: 6 });
  await update();
  assert.deepEqual(played[1], [PILLAR, "Open", 6, undefined]);
});
