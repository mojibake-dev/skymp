// A scene runs on its owner's game alone (ADR-063), so a call its own fragment makes of a row that renders on that
// game's player's screen (the natives table's look column Place: a rumble, an image space, a fade, a message, the
// player's controls and camera) crosses with its place. The platform batches it as kind "place" with its cause, the
// scene; ScriptCallService's own send (src/services/services/scriptCallService.ts) names the place by the rule a
// world-caused stage report names it by (sync/questActing reportPlace: a scene's fragment, this game's player's
// cell) and the epoch this game holds that cell at, and sends nothing when the player stands in no cell. The server
// serves it to every other game with the cell loaded as the same native, its acting player each game's own (0x14),
// and SpSnippetService runs it there on this game's own player, as the platform's own call, which the seam never
// sends on. MQ204's Greybeards' introduction (SCEN 0xb3a40, Skyrim.esm) rumbles the controller in its Fragment_0;
// the cell and the epoch are illustrative. The platform module is a stand-in loaded under its name.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { FormType } from "skyrimPlatform";
import type { ScriptCallService as ScriptCallServiceClass } from "../src/services/services/scriptCallService";
import type { SpSnippetService as SpSnippetServiceClass } from "../src/services/services/spSnippetService";

const SCENE = 0xb3a40;
const PLAYER_CELL = 0x87764;
const PLACE_EPOCH = 4;
const RUMBLE = [0.5, 0.5, 2];

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const platform = new Proxy({ storage: {}, printConsole: () => {} }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { ScriptCallService } = require("../src/services/services/scriptCallService") as { ScriptCallService: typeof ScriptCallServiceClass };
const { SpSnippetService } = require("../src/services/services/spSnippetService") as { SpSnippetService: typeof SpSnippetServiceClass };

const cell = (id: number) => ({ getFormID: () => id });

// the scene's game: its player stands in `playerCell` (0 for none), and this game hosts that cell at PLACE_EPOCH
const owner = (playerCell: number) => {
  const sent: any[] = [];
  const player = { getFormID: () => 0x14, getParentCell: () => (playerCell === 0 ? null : cell(playerCell)), getBaseObject: () => null };
  const scene = { getFormID: () => SCENE, getType: () => FormType.Scene };
  const sp: any = new Proxy({
    Game: {
      getFormEx: (id: number) => (id === 0x14 ? player : id === SCENE ? scene : null),
      getPlayer: () => player,
    },
    ObjectReference: { from: (f: unknown) => (f === player ? player : null) },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const controller: any = {
    on: () => {},
    once: () => {},
    emitter: { on: () => {}, emit: (name: string, e: { message: unknown }) => { if (name === "sendMessage") { sent.push(e.message); } } },
    lookupListener: () => anything,
  };
  const service: any = new ScriptCallService(sp, controller);
  const host: any = { epochForActor: () => 7, hostedCells: () => new Map([[PLAYER_CELL, PLACE_EPOCH]]) };
  const rumble = () => service.send({
    cls: "Game", fn: "shakeController", kind: "place", self: 0x14, args: RUMBLE,
    caller: "SF_MQ204GreybeardsIntroScene_000B3A40", handler: "Fragment_0", callerSelf: 0, latent: false, stackId: 0,
    cause: { kind: 3, form: SCENE, n: 0 },
  }, host);
  return { sent, rumble };
};

test("the scene's game sends its fragment's rumble with its place, the cell its player stands in, at the epoch it hosts that cell", () => {
  const { sent, rumble } = owner(PLAYER_CELL);
  assert.equal(rumble(), true);
  assert.equal(sent.length, 1);
  assert.deepEqual(
    [sent[0].t, sent[0].cls, sent[0].fn, sent[0].selfId, sent[0].args, sent[0].cell, sent[0].epoch],
    [75, "Game", "shakeController", 0x14, RUMBLE, PLAYER_CELL, PLACE_EPOCH],
  );
  assert.deepEqual(sent[0].cause, { kind: 3, form: SCENE, n: 0 });
  // no forward and no acting player: the call is the scene's, no player's
  assert.equal("forward" in sent[0], false);
  assert.equal("acting" in sent[0], false);
});

test("a place call whose player stands in no cell names no place and is not sent", () => {
  const { sent, rumble } = owner(0);
  assert.equal(rumble(), false);
  assert.equal(sent.length, 0);
});

test("a game with the place loaded runs the served rumble on its own controller, as its own player's act", async () => {
  const ran: unknown[][] = [];
  const handlers: Record<string, (e: unknown) => void> = {};
  const updates: Array<() => unknown> = [];
  const sp: any = new Proxy({
    settings: { "skymp5-client": {} },
    Game: { shakeController: (...a: unknown[]) => { ran.push(a); } },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const controller: any = {
    on: () => {},
    once: (name: string, fn: () => unknown) => { if (name === "update") { updates.push(fn); } },
    emitter: { on: (name: string, fn: (e: unknown) => void) => { handlers[name] = fn; }, emit: () => {} },
    lookupListener: () => anything,
  };
  new SpSnippetService(sp, controller);
  handlers["spSnippetMessage"]({ message: { t: 30, class: "Game", function: "shakeController", arguments: RUMBLE, selfId: 0, snippetIdx: 0xffffffff, acting: 0x14 } });
  for (const fn of updates.splice(0)) {
    await fn();
  }
  assert.deepEqual(ran, [RUMBLE]);
});
