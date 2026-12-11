// Another player's figure dies by the server's death word, through the services' own paths
// (src/services/services/remoteServer.ts: the isDead property; deathService.ts: the word's apply and its kill;
// src/sync/animation.ts: the relayed Ragdoll). The dying player's game knocks its own player and never kills it, then
// relays that knock; a figure the word killed lies in its own engine's death ragdoll, which the relayed knock must
// neither push again nor hold upright (Variable10). A live sample its player sent before its game heard its own
// death stands nothing up; the respawn's live word ahead of the next live sample does, by formView's respawn
// (RespawnNeededError). The platform module is a stand-in loaded under its name; the figures, the world model and
// the frames are this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { RemoteServer as RemoteServerClass } from "../src/services/services/remoteServer";
import type { DeathService as DeathServiceClass } from "../src/services/services/deathService";
import { IdManager } from "../src/lib/idManager";
import { RespawnNeededError } from "../src/lib/errors";
import { MsgType } from "../src/messages";

// every property of the stand-in a function that returns the stand-in, so module-level reads load and a call made
// through it does nothing
const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const standIn = <T extends object>(own: T): any => new Proxy(own, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

// a figure's engine: its kill is recorded and, as the engine's Kill does, queued (the actor reads alive at the
// native's return); a push and the actor values the relay writes are recorded
interface Figure {
  ref: any;
  kills: number;
  pushes: number;
  values: Record<string, number>;
  dead: boolean;
}
const figures = new Map<number, Figure>();
const makeFigure = (localId: number, dead = false): Figure => {
  const f: Figure = { ref: undefined, kills: 0, pushes: 0, values: {}, dead };
  f.ref = standIn({
    getFormID: () => localId,
    isDead: () => f.dead,
    kill: () => {
      f.kills++;
    },
    endDeferredKill: () => {},
    pushActorAway: () => {
      f.pushes++;
    },
    setActorValue: (name: string, v: number) => {
      f.values[name] = v;
    },
    getActorValue: (name: string) => f.values[name] ?? 0,
  });
  figures.set(localId, f);
  return f;
};

// the server's ids of the figures' players, and this seat's local ids for them
const localOf = new Map<number, number>();
const remoteOf = new Map<number, number>();
let platformOnces: Array<() => void> = [];
const storage: Record<string, unknown> = {
  view: {
    getLocalRefrId: (remote: number) => localOf.get(remote) ?? 0,
    getRemoteRefrId: (local: number) => remoteOf.get(local) ?? 0,
  },
};
const platform = new Proxy({
  storage,
  once: (name: string, fn: () => void) => {
    if (name === "update") {
      platformOnces.push(fn);
    }
  },
  Game: { getFormEx: (id: number) => figures.get(id)?.ref ?? null, getPlayer: () => null },
  Actor: { from: (f: unknown) => (f ?? null) },
  ObjectReference: { from: (f: unknown) => (f ?? null) },
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { RemoteServer } = require("../src/services/services/remoteServer") as { RemoteServer: typeof RemoteServerClass };
const { DeathService } = require("../src/services/services/deathService") as { DeathService: typeof DeathServiceClass };
const { applyAnimation } = require("../src/sync/animation") as typeof import("../src/sync/animation");

// a seat holding one figure of another player: the server's id `remote` at form index `idx`, this seat's `local`
const seat = (remote: number, idx: number, figure: Figure) => {
  const local = figure.ref.getFormID();
  localOf.set(remote, local);
  remoteOf.set(local, remote);
  platformOnces = [];
  const ids = new IdManager();
  const i = ids.allocateIdFor(idx);
  const forms: any[] = [];
  // a player's figure as the CreateActor leaves it: no base (a player's carries none), not this seat's clone
  forms[i] = {
    idx,
    refrId: remote,
    isMyClone: false,
    movement: { pos: [0, 0, 0], rot: [0, 0, 0], worldOrCell: 0x3c, runMode: "Standing", direction: 0, isInJumpState: false, isSneaking: false, isBlocking: false, isWeapDrawn: false, isDead: false, healthPercentage: 1, speed: 0 },
    numMovementChanges: 0,
    numAppearanceChanges: 0,
  };
  storage.idManager = ids;
  storage.worldModel = { forms, playerCharacterFormIdx: -1, playerCharacterRefrId: 0xff000001 };

  const messages: Record<string, Array<(e?: any) => void>> = {};
  const listeners: Record<string, unknown> = {
    PuppetService: standIn({ isPuppet: () => false, deferredKillEnded: () => {}, blockDeadBody: () => {}, onResurrected: () => {} }),
    ChangeFormService: standIn({ onKilledHere: () => {}, hasRecord: () => false, onStoodUp: () => {} }),
    HostService: standIn({ isMineLocal: () => false, isOthersLocal: () => false, reviveHold: () => {}, holdUntilPlaced: () => {}, releaseHold: () => {} }),
  };
  const controller: any = standIn({
    on: () => {},
    once: () => {},
    emitter: {
      on: (name: string, fn: (e?: any) => void) => {
        (messages[name] ??= []).push(fn);
      },
      emit: (name: string, e: any) => {
        for (const fn of messages[name] ?? []) {
          fn(e);
        }
      },
    },
    lookupListener: (cls: { name: string }) => listeners[cls.name] ?? anything,
  });
  const sp: any = standIn({
    isPuppet: () => false,
    completeDying: () => {},
    Game: platform.Game,
    Actor: platform.Actor,
  });
  const remoteServer: any = new RemoteServer(sp, controller);
  const death: any = new DeathService(sp, controller);
  listeners.RemoteServer = remoteServer;
  listeners.DeathService = death;
  const frame = () => {
    const due = platformOnces;
    platformOnces = [];
    due.forEach((fn) => fn());
  };
  // the server's isDead property for the figure's player
  const word = (isDead: boolean) => {
    controller.emitter.emit("updatePropertyMessage", {
      message: { t: MsgType.UpdateProperty, idx, refrId: remote, baseRecordType: "", propName: "isDead", dataDump: isDead ? "true" : "false" },
    });
    frame();
  };
  // a movement sample's death state for the figure, as movementApply hands every 0xff copy's to the service
  const sample = (isDead: boolean) => controller.emitter.emit("applyDeathStateEvent", { actor: figure.ref, isDead });
  return { word, sample, model: forms[i] };
};

test("the server's death word for another player's figure kills it in this seat's engine", () => {
  const figure = makeFigure(0xff000c01);
  const s = seat(0xff000001, 11, figure);
  s.word(true);
  assert.equal(s.model.isDead, true);
  assert.equal(figure.kills, 1, `kills ${figure.kills}`);
});

test("a figure the word killed takes its player's relayed knock as nothing: no second push and no Variable10 hold", () => {
  // the kill queued, the engine still reading the figure alive when the dying game's knock is relayed
  const figure = makeFigure(0xff000c02);
  const s = seat(0xff000002, 12, figure);
  s.word(true);
  applyAnimation(figure.ref, { animEventName: "Ragdoll", numChanges: 1 }, { lastNumChanges: 0, useAnimOverrides: false });
  assert.equal(figure.pushes, 0, `pushes ${figure.pushes}`);
  assert.notEqual(figure.values["Variable10"], -1000);
  assert.equal(figure.kills, 1, `kills ${figure.kills}`);
});

test("a live sample sent before the dying game heard its death stands the dead figure up for nothing; after the respawn's live word the next live sample respawns it", () => {
  // its kill landed (by its player's dead sample or the word): the engine reads the figure dead
  const figure = makeFigure(0xff000c03, true);
  const s = seat(0xff000003, 13, figure);
  s.word(true);
  assert.equal(s.model.isDead, true);
  assert.doesNotThrow(() => s.sample(false));
  assert.equal(figure.dead, true);
  // the respawn's live word (RespawnEvent's isDead false to every listener), then its player's live sample:
  // formView's respawn, the figure deleted and placed again
  s.word(false);
  assert.equal(s.model.isDead, false);
  assert.throws(() => s.sample(false), (e: unknown) => e instanceof RespawnNeededError);
});
