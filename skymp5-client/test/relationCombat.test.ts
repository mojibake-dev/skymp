// A faction's relation to the player's faction is each player's own: one engine holds it toward its own player. A
// script this game runs for another player (a trigger that player walked into, in a cell this game hosts) never writes
// it here; the platform forwards it to that player's own game (ActRoute.h). The members of the faction this game
// simulates then fight that player's figure here as the relation would have them, and an ally stands them down from
// it. Skyrim.esm: WinterholdJailFaction 0xea8, its frost atronach 0xea7 in the Chill 0x961ff; PlayerFaction 0xdb1. The
// platform module is a stand-in loaded under its name, as in test/containerResetReport.test.ts.
import { test } from "node:test";
import * as assert from "node:assert/strict";

const JAIL = 0xea8;
const PLAYERS = 0xdb1;
const ATRONACH = 0xea7;
const CHILL = 0x961ff;
const GUEST_SERVER = 0xff000001;
const FIGURE = 0xff000d2f;
const NPC = 43;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const storage: Record<string, unknown> = { view: { getLocalRefrId: (id: number) => (id === GUEST_SERVER ? FIGURE : 0) } };
const platform = new Proxy({ storage, printConsole: () => {} }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolveName = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolveName.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;

const seat = () => {
  const started: number[] = [];
  let stopped = 0;
  let target: any = null;
  const faction = (id: number) => ({ getFormID: () => id, faction: true });
  const figure = { getFormID: () => FIGURE };
  const atronach = {
    getFormID: () => ATRONACH,
    isDead: () => false,
    isInFaction: (f: any) => f && f.getFormID() === JAIL,
    startCombat: (who: any) => {
      started.push(who.getFormID());
      target = who;
    },
    stopCombat: () => {
      stopped++;
      target = null;
    },
    getCombatTarget: () => target,
  };
  const forms: Record<number, any> = { [JAIL]: faction(JAIL), [PLAYERS]: faction(PLAYERS), [FIGURE]: figure, [ATRONACH]: atronach, [CHILL]: { cell: true } };
  let inUpdate = false;
  const sp: any = new Proxy({
    FormType: { NPC },
    Game: {
      getFormEx: (id: number) => {
        if (!inUpdate) {
          throw new Error("'Game.getFormEx' can't be called in this context");
        }
        return forms[id] ?? null;
      },
      getPlayer: () => ({ getFormID: () => 0x14, isInFaction: (f: any) => f && f.getFormID() === PLAYERS }),
    },
    Actor: { from: (f: any) => (f && f.isInFaction ? f : f === figure ? figure : null) },
    Faction: { from: (f: any) => f ?? null },
    Cell: { from: (f: any) => (f && f.cell ? { getNumRefs: (k: number) => (k === NPC ? 1 : 0), getNthRef: () => atronach } : null) },
    // as the engine's: a faction or a cell is no reference
    ObjectReference: { from: (f: any) => (f && !f.faction && !f.cell ? f : null) },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const handlers: Record<string, (e?: unknown) => void> = {};
  const host = new Proxy({ hostedCells: () => new Map([[CHILL, 1]]), epochForActor: () => 1 }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => { handlers[name] = fn; },
    once: () => {},
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: () => host,
  };
  const { ScriptCallService } = require("../src/services/services/scriptCallService");
  new ScriptCallService(sp, controller);
  const write = (fn: string) => ({
    kind: "forward", cls: "Faction", fn, self: JAIL, args: [{ formId: PLAYERS, type: "Faction" }, false, false],
    caller: "WinterholdJailTriggerScript", handler: "OnTriggerEnter", latent: false, stackId: 0, acting: GUEST_SERVER,
  });
  const batch = (fn: string) => handlers.scriptCalls({ calls: [write(fn)] });
  const update = () => {
    inUpdate = true;
    handlers.update();
    inUpdate = false;
  };
  return { started, stopped: () => stopped, batch, update };
};

test("the host's forward of the guest's enemy write starts its faction's members' fight on the guest's figure here", () => {
  const s = seat();
  assert.doesNotThrow(() => s.batch("SetEnemy"), "the batch event makes no game call");
  assert.deepEqual(s.started, [], "nothing turns in the batch event");
  s.update();
  assert.deepEqual(s.started, [FIGURE]);
});

test("the host's forward of the guest's ally write stands its faction's members down from the guest's figure", () => {
  const s = seat();
  s.batch("SetEnemy");
  s.update();
  s.batch("SetAlly");
  s.update();
  assert.equal(s.stopped(), 1);
});
