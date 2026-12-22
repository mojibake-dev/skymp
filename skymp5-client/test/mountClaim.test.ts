// A mount's two halves where a server-made horse differs from a placed one
// (ADR-073 decision 6): the seat's ask of the engine (MountClaimService) and
// the server's word on the horse (RemoteServer's UpdateProperty handler),
// both read through the client's remote-to-local map (view/worldViewMisc.ts)
// and the word's table (src/sync/mountPose.ts). A horse the server placed
// has a server id, and its local id differs on every seat. The platform
// module is a stand-in loaded under its name, as figureDeathWord.test.ts
// loads it.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type * as MountPose from "../src/sync/mountPose";
import type { MountClaimService as MountClaimServiceClass } from "../src/services/services/mountClaimService";
import type { RemoteServer as RemoteServerClass } from "../src/services/services/remoteServer";
import { IdManager } from "../src/lib/idManager";
import { MsgType } from "../src/messages";

// c1's figure as the server ids it, c1's player's idx at the server
const RIDER_REMOTE = 0xff000b63;
const LOCAL = 0x14;
// the stables' placed horse, and a horse the server placed: its id at the
// server, and the two copies' ids on this seat
const HORSE = 0x68d74;
const HORSE_REMOTE = 0xff000100;
const HORSE_LOCAL = 0xff000201;
const RIDER_LOCAL = 0xff000200;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const standIn = (own: Record<string, unknown>): any =>
  new Proxy(own, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

// what the seat did, in order: the engine's mount of a figure, a figure's
// stop hold, a dismount, and the claims sent (the horse's id at the server,
// the claim, the purpose)
const calls: string[] = [];
// the calls as a fresh list, so no assertion's narrowing of the array follows the next read
const made = (): string[] => calls.slice();
const sent: Array<[number, boolean, number]> = [];
const asked: number[] = [];
const copies = new Map<number, any>();
let horseRead: number | null = HORSE;
let thisPlayer: any = null;

const platform = standIn({
  storage: {},
  settings: {},
  mountActor: (riderId: number, horseId: number) => calls.push(`mount ${riderId.toString(16)} on ${horseId.toString(16)}`),
  askMountOf: () => asked.push(LOCAL),
  mountOf: () => asked.includes(LOCAL) ? horseRead : null,
  Game: { getFormEx: (id: number) => copies.get(id) ?? null, getPlayer: () => thisPlayer },
  Actor: { from: (f: unknown) => f ?? null },
});
Object.defineProperty(platform, "storage", { get: () => platformStorage, configurable: true });
let platformStorage: Record<string, unknown> = {};

// a player of this seat, on foot or mounted
const player = (mounted: boolean) => standIn({ isOnMount: () => mounted });
// a player's figure on this seat: mounted by the engine here, or not
const figure = (id: number, mounted: boolean) => {
  const ac = standIn({
    isOnMount: () => mounted,
    setDontMove: (hold: boolean) => calls.push(`hold ${id.toString(16)} ${hold}`),
    dismount: () => calls.push(`dismount ${id.toString(16)}`),
  });
  copies.set(id, ac);
  return ac;
};

// a controller whose events reach its listeners, and a listener table
const rig = () => {
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  const listeners: Record<string, unknown> = {};
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => {
      (handlers[name] ??= []).push(fn);
    },
    once: () => {},
    emitter: {
      on: (name: string, fn: (e?: unknown) => void) => {
        (handlers[name] ??= []).push(fn);
      },
      emit: (name: string, e?: unknown) => {
        for (const fn of handlers[name] ?? []) {
          fn(e);
        }
      },
    },
    lookupListener: (cls: { name: string }) => listeners[cls.name],
  };
  return { handlers, listeners, controller };
};

const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { MountClaimService } =
  require("../src/services/services/mountClaimService") as { MountClaimService: typeof MountClaimServiceClass };
const { RemoteServer } =
  require("../src/services/services/remoteServer") as { RemoteServer: typeof RemoteServerClass };
const pose = require("../src/sync/mountPose") as typeof MountPose;
const { figureStops } = require("../src/sync/figureStop") as typeof import("../src/sync/figureStop");
// the claims the services queue, recorded instead of sent
const claimRules = require("../src/services/services/claimRules");
claimRules.claimOutbox.push = (m: { _refrId: number; claim: boolean; purpose: number }) => {
  sent.push([m._refrId, m.claim, m.purpose]);
};

// past the service's poll interval
const pause = () => new Promise((ok) => setTimeout(ok, 150));

test("a figure held at its player's stop is released before the engine is asked to mount it; asked the limit of times without a mount, the record moves it again", async () => {
  pose.setRidden(HORSE, RIDER_LOCAL);
  figure(RIDER_LOCAL, false);
  // the figure walked, and its player stopped: the apply holds it
  figureStops.apply(RIDER_LOCAL, { moving: true, free: true, now: Date.now() }, 800, (hold: boolean) => copies.get(RIDER_LOCAL).setDontMove(hold));
  const held = figureStops.apply(RIDER_LOCAL, { moving: false, free: true, now: Date.now() }, 800, (hold: boolean) => copies.get(RIDER_LOCAL).setDontMove(hold));
  assert.equal(held, "hold");
  const { handlers, listeners, controller } = rig();
  const service: any = new MountClaimService(platform as any, controller as any);
  listeners.MountClaimService = service;
  const tick = () => handlers.update[handlers.update.length - 1]();

  calls.length = 0;
  await pause();
  tick();
  assert.deepEqual(calls, [
    `hold ${RIDER_LOCAL.toString(16)} false`,
    `mount ${RIDER_LOCAL.toString(16)} on ${HORSE.toString(16)}`,
  ]);
  assert.equal(pose.mountHeld(RIDER_LOCAL), true);

  // the engine never takes it: the mount is asked three times in all
  await pause();
  tick();
  await pause();
  tick();
  assert.equal(made().filter((c) => c.startsWith("mount ")).length, 3);
  // the fourth pass gives the ask up: the hold ends
  await pause();
  tick();
  assert.equal(pose.mountHeld(RIDER_LOCAL), false);

  // the word ends with the engine's copy mounted here: it is asked off
  figure(RIDER_LOCAL, true);
  pose.setRidden(HORSE, 0);
  await pause();
  tick();
  assert.ok(made().includes(`dismount ${RIDER_LOCAL.toString(16)}`));
});

test("this seat's own mount claims the horse until the server's word names it, and releases it at the dismount", async () => {
  const { handlers, listeners, controller } = rig();
  const service: any = new MountClaimService(platform as any, controller as any);
  listeners.MountClaimService = service;
  const tick = () => handlers.update[handlers.update.length - 1]();
  sent.length = 0;
  asked.length = 0;
  horseRead = HORSE;

  // mounted, the horse not read yet: the engine is asked for it
  thisPlayer = player(true);
  await pause();
  tick();
  assert.equal(asked.length, 1);
  // the horse is read: this game holds the pair and the claim is sent
  await pause();
  tick();
  assert.equal(pose.riderOf(HORSE), LOCAL);
  // the next pass claims it
  await pause();
  tick();
  assert.deepEqual(sent, [[HORSE, true, 5]]);
  // the server's word has not named this seat: asked again after its interval
  await new Promise((ok) => setTimeout(ok, 2100));
  tick();
  assert.equal(sent.length, 2);
  // the word names this seat's player: no further ask
  service.ack(HORSE);
  await new Promise((ok) => setTimeout(ok, 2100));
  tick();
  assert.equal(sent.length, 2);
  // the dismount: the pair is free, and the release is sent
  thisPlayer = player(false);
  await pause();
  tick();
  assert.equal(pose.riderOf(HORSE), undefined);
  assert.deepEqual(sent[2], [HORSE, false, 5]);
});

test("a server-placed horse: the word on it seats the rider's figure on this seat's own copy of it, and this seat's own ride claims it by the server's id", async () => {
  const horseIdx = 7;
  const riderIdx = 3;
  const ids = new IdManager();
  // the server's idx of c1's player and of the horse, as this seat's id
  // manager holds them
  const riderId = ids.allocateIdFor(riderIdx);
  const i = ids.allocateIdFor(horseIdx);
  const forms: any[] = [];
  // the world model holds the horse by this seat's id for it
  forms[i] = { idx: horseIdx, refrId: HORSE_LOCAL, isMyClone: false, numMovementChanges: 0, numAppearanceChanges: 0 };
  platformStorage = {
    idManager: ids,
    worldModel: { forms, playerCharacterFormIdx: -1, playerCharacterRefrId: 0xff000001 },
    // this seat's map between the server's ids and its own
    view: {
      getFormViews: () => ({ getNthFormView: (n: number) => (n === riderId ? { getLocalRefrId: () => RIDER_LOCAL } : undefined) }),
      getRemoteRefrId: (local: number) => (local === HORSE_LOCAL ? HORSE_REMOTE : 0),
      getLocalRefrId: (remote: number) => (remote === HORSE_REMOTE ? HORSE_LOCAL : 0),
    },
  };
  const { handlers, listeners, controller } = rig();
  const remoteServer: any = new RemoteServer(platform as any, controller as any);
  listeners.RemoteServer = remoteServer;
  const word = (data: number) =>
    controller.emitter.emit("updatePropertyMessage", {
      message: { t: MsgType.UpdateProperty, idx: horseIdx, refrId: HORSE_LOCAL, baseRecordType: "NPC_", propName: "riddenBy", data },
    });

  // the server's word names c1's player (idx 3) as the rider: the figure
  // this seat holds for c1 rides the copy this seat holds for the horse
  assert.equal(pose.wantsHorse(RIDER_LOCAL), 0);
  word(riderIdx);
  assert.equal(pose.riderOf(HORSE_LOCAL), RIDER_LOCAL);
  assert.equal(pose.wantsHorse(RIDER_LOCAL), HORSE_LOCAL);
  assert.equal(pose.isRiddenCopy(HORSE_LOCAL), true);
  // nobody rides it now
  word(0);
  assert.equal(pose.riderOf(HORSE_LOCAL), undefined);
  assert.equal(pose.isRiddenCopy(HORSE_LOCAL), false);

  // this seat's own player mounts its copy of that horse: the claim names
  // the horse's id at the server, never this seat's
  sent.length = 0;
  asked.length = 0;
  horseRead = HORSE_LOCAL;
  thisPlayer = player(true);
  const service: any = new MountClaimService(platform as any, controller as any);
  listeners.MountClaimService = service;
  // the service's own pass (the server registered its update before it)
  const ownTick = () => handlers.update[handlers.update.length - 1]();
  await pause();
  ownTick();
  await pause();
  ownTick();
  await pause();
  ownTick();
  assert.deepEqual(sent, [[HORSE_REMOTE, true, 5]]);

  // the server's word names this seat's own player as the rider: this game
  // keeps its own pair, the mount's seat hears the word, and the copy is no
  // live-ridden copy of another game's
  const acked: number[] = [];
  listeners.MountClaimService = { ack: (id: number) => acked.push(id) };
  (platformStorage.worldModel as { playerCharacterFormIdx: number }).playerCharacterFormIdx = riderId;
  word(riderIdx);
  assert.equal(pose.riderOf(HORSE_LOCAL), LOCAL);
  assert.deepEqual(acked, [HORSE_LOCAL]);
  assert.equal(pose.isRiddenCopy(HORSE_LOCAL), false);
  word(0);
  assert.deepEqual(acked, [HORSE_LOCAL]);
  thisPlayer = player(false);
  platformStorage = {};
});

test("a seat with no mount natives, or no copy of the rider, asks nothing; a ride on a horse this seat cannot name at the server claims nothing", async () => {
  // a platform without the natives this case leaves out: a plain object, so
  // a native it does not hold reads undefined, never a stand-in's anything
  const bare = (own: Record<string, unknown>): any => ({ storage: {}, settings: {}, Game: platform.Game, Actor: platform.Actor, ...own });
  const seat = (sp: any) => {
    const { handlers, listeners, controller } = rig();
    const service: any = new MountClaimService(sp, controller);
    listeners.MountClaimService = service;
    return () => handlers.update[handlers.update.length - 1]();
  };

  // this seat's player is mounted, but the platform has no mount natives:
  // the engine is not asked for the horse
  sent.length = 0;
  asked.length = 0;
  thisPlayer = player(true);
  let tick = seat(bare({}));
  await pause();
  tick();
  // a pass within the poll's interval asks nothing more
  tick();
  assert.deepEqual(asked, []);
  assert.deepEqual(sent, []);
  thisPlayer = player(false);

  // the word names a rider whose copy this seat does not hold
  calls.length = 0;
  tick = seat(bare({ mountActor: platform.mountActor }));
  pose.setRidden(HORSE, RIDER_LOCAL);
  await pause();
  tick();
  assert.deepEqual(made(), []);
  // the copy is here and the engine is asked; the word then ends before the
  // engine took it: nothing is asked of the engine
  figure(RIDER_LOCAL, false);
  await pause();
  tick();
  assert.equal(made().filter((c) => c.startsWith("mount ")).length, 1);
  // the copy is gone from this game while the figure is still posed: the
  // pass asks nothing and throws nothing
  copies.delete(RIDER_LOCAL);
  const posedCalls = calls.length;
  await pause();
  tick();
  assert.equal(calls.length, posedCalls);
  figure(RIDER_LOCAL, false);
  pose.setRidden(HORSE, 0);
  await pause();
  tick();
  assert.equal(made().filter((c) => c.startsWith("mount ")).length, 1);
  assert.ok(!made().some((c) => c.startsWith("dismount")));

  // the seat's own mount reading, with no native to place a figure: the
  // word's rider is not asked of the engine
  sent.length = 0;
  tick = seat(bare({ askMountOf: platform.askMountOf, mountOf: platform.mountOf }));
  pose.setRidden(HORSE, RIDER_LOCAL);
  const before = calls.length;
  await pause();
  tick();
  assert.equal(calls.length, before);

  // a new connection after a claim: the ride this game held is forgotten,
  // and the mounted player's next pass reads and claims the horse again
  sent.length = 0;
  asked.length = 0;
  horseRead = HORSE;
  thisPlayer = player(true);
  const { handlers, listeners, controller } = rig();
  const again: any = new MountClaimService(platform as any, controller as any);
  listeners.MountClaimService = again;
  const reconnect = () => handlers.connectionAccepted[0]();
  await pause();
  handlers.update[handlers.update.length - 1]();
  await pause();
  handlers.update[handlers.update.length - 1]();
  await pause();
  handlers.update[handlers.update.length - 1]();
  assert.deepEqual(sent, [[HORSE, true, 5]]);
  assert.equal(pose.riderOf(HORSE), LOCAL);
  reconnect();
  assert.equal(pose.riderOf(HORSE), undefined);
  asked.length = 0;
  await pause();
  handlers.update[handlers.update.length - 1]();
  assert.equal(asked.length, 1);
  await pause();
  handlers.update[handlers.update.length - 1]();
  await pause();
  handlers.update[handlers.update.length - 1]();
  assert.deepEqual(sent, [[HORSE, true, 5], [HORSE, true, 5]]);
  thisPlayer = player(false);

  // this seat's player rides a horse the server made and this seat's map
  // does not name: the claim cannot name it at the server, and the
  // dismount sends no release
  sent.length = 0;
  asked.length = 0;
  horseRead = HORSE_LOCAL;
  platformStorage = {};
  thisPlayer = player(true);
  tick = seat(platform);
  await pause();
  tick();
  await pause();
  tick();
  await pause();
  tick();
  assert.deepEqual(sent, []);
  thisPlayer = player(false);
  await pause();
  tick();
  assert.deepEqual(sent, []);
  assert.equal(pose.riderOf(HORSE_LOCAL), undefined);
  pose.setRidden(HORSE, 0);
});
