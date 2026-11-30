// A force-greet through TalkService's own paths (src/services/services/talkService.ts): the guest's game claims the
// gate guard when its player walks within the reach of the force-greet package his host reports, and lets the guard's
// own engine greet after the grant; the host's game claims the guard when his force-greet starts on its engine. The
// platform module is a stand-in loaded under its name; the guard, the players, the services TalkService asks and the
// messages it sends are this file's, and the update pass and the message handler are TalkService's own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { TalkService as TalkServiceClass } from "../src/services/services/talkService";

const GUARD = 0xdc9e4;
const OTHER = 0xdc9e5;
const FORCEGREET = 0xd198b;
const IDX = 5;
const IDX_OTHER = 6;

// every property of the stand-in a function that returns the stand-in, so module-level reads load and a call made
// through it does nothing
const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

// the guard, his distance from this game's player, and his running package on this engine
let guardDistance = 450;
const guard = {
  getFormID: () => GUARD,
  getDistance: () => guardDistance,
  isDead: () => false,
  getCurrentPackage: () => ({ getFormID: () => FORCEGREET }),
  getBaseObject: () => ({ getFormID: () => 0xd1985 }),
  isInDialogueWithPlayer: () => false,
};
const other = { ...guard, getFormID: () => OTHER };
const player = { getFormID: () => 0x14 };
const platform = new Proxy(
  {
    storage: {},
    Game: {
      getFormEx: (id: number) => (id === GUARD ? guard : id === OTHER ? other : null),
      getPlayer: () => player,
      getCurrentCrosshairRef: () => null,
    },
    Actor: { from: (form: unknown) => form },
    Ui: { isMenuOpen: () => false },
  },
  { get: (t, k) => (k in t ? (t as any)[k] : anything) },
);

const Module = require("module");
const resolve = Module._resolveFilename;
// the platform under both names the client's modules import it by
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { TalkService } = require("../src/services/services/talkService") as { TalkService: typeof TalkServiceClass };

// one TalkService on a seat: which actors this game simulates, which are puppets here, what the native exports answer,
// and every message it sends
const seat = (mine: Set<number>, puppets: Set<number>, starts: number[], exports = true) => {
  const on: Record<string, (e: unknown) => void> = {};
  const heard: Record<string, (e: unknown) => void> = {};
  const sent: any[] = [];
  const activations: number[] = [];
  const services: Record<string, unknown> = {
    HostService: { isMineLocal: (id: number) => mine.has(id) },
    PuppetService: { isPuppet: (id: number) => puppets.has(id) },
    VoiceService: { lastSpoke: () => 0 },
    RemoteServer: {
      getIdManager: () => ({ getId: (idx: number) => (idx === IDX ? 0 : idx === IDX_OTHER ? 1 : -1) }),
      getWorldModel: () => ({ forms: [{ refrId: GUARD }, { refrId: OTHER }] }),
      getMyRemoteRefrId: () => 0xff000001,
    },
  };
  const controller: any = {
    on: (name: string, cb: (e: unknown) => void) => (on[name] = cb),
    emitter: {
      on: (name: string, cb: (e: unknown) => void) => (heard[name] = cb),
      emit: (name: string, e: any) => (name === "sendMessageWithRefrId" ? sent.push(e.message) : undefined),
    },
    lookupListener: (cls: { name: string }) => services[cls.name],
  };
  const sp: any = {
    settings: { "skymp5-client": {} },
    activatePickRef: () => {
      activations.push(Date.now());
      return true;
    },
  };
  if (exports) {
    sp.takeForceGreetStarts = () => starts.splice(0);
    sp.forceGreetReach = (pkg: number) => (pkg === FORCEGREET ? 500 : 0);
  }
  new TalkService(sp, controller);
  return { on, heard, sent, activations };
};

test("the guest's game claims the gate guard for a force-greet when its player walks within the reach of the package his host reports, and lets his own engine greet after the grant", () => {
  const mine = new Set<number>();
  const puppets = new Set<number>([GUARD]);
  const s = seat(mine, puppets, []);
  // the host's relayed state names the guard's running package
  s.heard["hostedActorStateMessage"]?.({ message: { idx: IDX, package: FORCEGREET } });
  guardDistance = 450;
  s.on["update"](undefined);
  assert.deepEqual(
    s.sent.map((m) => [m.claim, m.purpose, m.package, m._refrId]),
    [[true, 3, FORCEGREET, GUARD]],
  );
  // the grant: the guard is this game's, live; no activation, the force-greet opens the dialogue
  mine.add(GUARD);
  puppets.delete(GUARD);
  s.on["update"](undefined);
  s.on["update"](undefined);
  assert.deepEqual(s.activations, []);
});

test("the host's game claims the gate guard for its own player when his force-greet starts on its engine", () => {
  const mine = new Set<number>([GUARD]);
  const s = seat(mine, new Set<number>(), [GUARD]);
  s.on["update"](undefined);
  assert.deepEqual(
    s.sent.map((m) => [m.claim, m.purpose, m.package, m._refrId]),
    [[true, 3, FORCEGREET, GUARD]],
  );
});

test("a relayed state for an actor this game holds no form of is ignored, one naming no package forgets the last, and a reported actor that is no puppet here is never claimed", () => {
  const s = seat(new Set<number>(), new Set<number>(), []);
  s.heard["hostedActorStateMessage"]?.({ message: { idx: 99, package: FORCEGREET } });
  s.heard["hostedActorStateMessage"]?.({ message: { idx: IDX, package: FORCEGREET } });
  s.heard["hostedActorStateMessage"]?.({ message: { idx: IDX_OTHER, package: FORCEGREET } });
  s.on["update"](undefined);
  s.heard["hostedActorStateMessage"]?.({ message: { idx: IDX, package: 0 } });
  assert.deepEqual(s.sent, []);
});

test("on a game whose platform has no force-greet exports nothing is taken or claimed", () => {
  const s = seat(new Set<number>([GUARD]), new Set<number>(), [GUARD], false);
  s.on["update"](undefined);
  assert.deepEqual(s.sent, []);
});

test("a force-greet start for an actor this game already claimed or does not simulate claims nothing new, and one for another of its actors gives the first claim back", () => {
  const starts = [GUARD];
  const s = seat(new Set<number>([GUARD, OTHER]), new Set<number>(), starts);
  s.on["update"](undefined);
  starts.push(GUARD, 0xabc);
  s.on["update"](undefined);
  starts.push(OTHER);
  s.on["update"](undefined);
  assert.deepEqual(
    s.sent.map((m) => [m.claim, m.purpose, m.package, m._refrId]),
    [
      [true, 3, FORCEGREET, GUARD],
      [false, undefined, undefined, GUARD],
      [true, 3, FORCEGREET, OTHER],
    ],
  );
});
