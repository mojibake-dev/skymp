// The host's run of a forwarded relation to a players' faction (ScriptCallService.applyRelationWrites, beside
// test/relationCombat.test.ts): what it leaves alone. A pair with no players' side, a player with no figure here, a
// hosted cell this game does not find, a member that is dead or of another faction, and an engine call that throws each
// turn nobody, and the update goes on. Skyrim.esm: WinterholdJailFaction 0xea8, its frost atronach 0xea7 in the Chill
// 0x961ff; PlayerFaction 0xdb1; BanditFaction 0x1bcc0. The platform module is a stand-in loaded under its name.
import { test } from "node:test";
import * as assert from "node:assert/strict";

const JAIL = 0xea8;
const PLAYERS = 0xdb1;
const BANDITS = 0x1bcc0;
const ATRONACH = 0xea7;
const CHILL = 0x961ff;
const LOST_CELL = 0x961fe;
const GUEST_SERVER = 0xff000001;
const UNSEEN_SERVER = 0xff000002;
const FIGURE = 0xff000d2f;
const NPC = 43;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const lines: string[] = [];
const storage: Record<string, unknown> = { view: { getLocalRefrId: (id: number) => (id === GUEST_SERVER ? FIGURE : 0) } };
const platform = new Proxy({ storage, printConsole: (...parts: unknown[]) => { lines.push(parts.join(" ")); } }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolveName = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolveName.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;

interface Member { dead: boolean; faction: number; throws: boolean }

const seat = (members: Member[], hosted: number[]) => {
  lines.length = 0;
  const started: number[] = [];
  const faction = (id: number) => ({ getFormID: () => id, faction: true });
  const figure = { getFormID: () => FIGURE };
  const actors = members.map((m) => ({
    getFormID: () => ATRONACH,
    isDead: () => m.dead,
    isInFaction: (f: any) => f && f.getFormID() === m.faction,
    startCombat: (who: any) => {
      if (m.throws) {
        throw new Error("'Actor.startCombat' failed");
      }
      started.push(who.getFormID());
    },
    stopCombat: () => {},
    getCombatTarget: () => null,
  }));
  const forms: Record<number, any> = { [JAIL]: faction(JAIL), [PLAYERS]: faction(PLAYERS), [BANDITS]: faction(BANDITS), [FIGURE]: figure, [CHILL]: { cell: true } };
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
    Actor: { from: (f: any) => (f && (f.isInFaction || f === figure) ? f : null) },
    Faction: { from: (f: any) => (f && f.faction ? f : null) },
    Cell: { from: (f: any) => (f && f.cell ? { getNumRefs: (k: number) => (k === NPC ? actors.length : 0), getNthRef: (i: number) => actors[i] ?? null } : null) },
    ObjectReference: { from: (f: any) => (f && !f.faction && !f.cell ? f : null) },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const handlers: Record<string, (e?: unknown) => void> = {};
  const host = new Proxy({ hostedCells: () => new Map(hosted.map((c) => [c, 1])), epochForActor: () => 1 }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => { handlers[name] = fn; },
    once: () => {},
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: () => host,
  };
  const { ScriptCallService } = require("../src/services/services/scriptCallService");
  new ScriptCallService(sp, controller);
  const enemy = (other: number, acting: number) => handlers.scriptCalls({
    calls: [{
      kind: "forward", cls: "Faction", fn: "SetEnemy", self: JAIL, args: [{ formId: other, type: "Faction" }, false, false],
      caller: "WinterholdJailTriggerScript", handler: "OnTriggerEnter", latent: false, stackId: 0, acting,
    }],
  });
  const update = () => {
    inUpdate = true;
    handlers.update();
    inUpdate = false;
  };
  return { started, enemy, update };
};

const said = (part: string) => lines.filter((l) => l.includes(part)).length;
const atronach = (over: Partial<Member> = {}): Member => ({ dead: false, faction: JAIL, throws: false, ...over });

test("a relation between two factions no player is in turns nobody and is said", () => {
  const s = seat([atronach()], [CHILL]);
  s.enemy(BANDITS, GUEST_SERVER);
  s.update();
  assert.deepEqual(s.started, []);
  assert.equal(said("not one side of the players'"), 1);
});

test("a player with no figure here turns nobody and is said", () => {
  const s = seat([atronach()], [CHILL]);
  s.enemy(PLAYERS, UNSEEN_SERVER);
  s.update();
  assert.deepEqual(s.started, []);
  assert.equal(said("no figure here"), 1);
});

test("a hosted cell this game does not find, a dead member and another faction's member are passed over", () => {
  const s = seat([atronach({ dead: true }), atronach({ faction: BANDITS }), atronach()], [LOST_CELL, CHILL]);
  s.enemy(PLAYERS, GUEST_SERVER);
  s.update();
  assert.deepEqual(s.started, [FIGURE]);
});

test("an engine call that throws is said and the next update runs", () => {
  const s = seat([atronach({ throws: true })], [CHILL]);
  s.enemy(PLAYERS, GUEST_SERVER);
  assert.doesNotThrow(() => s.update());
  assert.equal(said("its members' fight threw"), 1);
  assert.doesNotThrow(() => s.update());
});
