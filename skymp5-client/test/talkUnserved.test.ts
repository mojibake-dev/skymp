// A guest's E on a resident's copy through TalkService's own press path (src/services/services/talkService.ts): a
// claim goes out under the copy's form in the world model, and a copy the server no longer serves this game (no form
// of it there) sends nothing and says so, its press left to the engine. A resident 0x10e2b6 whose host walked her two
// squares off. The platform module is a stand-in loaded under its name, as forceGreetTalk.test.ts loads it.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { TalkService as TalkServiceClass } from "../src/services/services/talkService";
import { servedHere } from "../src/services/services/claimRules";

const RESIDENT = 0x10e2b6;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

const resident = {
  getFormID: () => RESIDENT,
  isDead: () => false,
  getBaseObject: () => ({ getFormID: () => 0x13bc0 }),
};
const platform = new Proxy(
  {
    storage: {},
    Game: {
      getFormEx: (id: number) => (id === RESIDENT ? resident : null),
      getPlayer: () => ({ getFormID: () => 0x14 }),
      getCurrentCrosshairRef: () => resident,
    },
    Actor: { from: (form: unknown) => form },
    Ui: { isMenuOpen: () => false },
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
const { TalkService } = require("../src/services/services/talkService") as { TalkService: typeof TalkServiceClass };

// one guest seat whose world model holds `forms`, the resident a puppet here
const seat = (forms: Array<{ refrId?: number }>) => {
  const on: Record<string, (e: unknown) => void> = {};
  const sent: any[] = [];
  const services: Record<string, unknown> = {
    HostService: { isMineLocal: () => false },
    PuppetService: { isPuppet: (id: number) => id === RESIDENT },
    VoiceService: { lastSpoke: () => 0 },
    RemoteServer: {
      getIdManager: () => ({ getId: () => -1 }),
      getWorldModel: () => ({ forms }),
      getMyRemoteRefrId: () => 0xff000001,
    },
  };
  const controller: any = {
    on: (name: string, cb: (e: unknown) => void) => (on[name] = cb),
    emitter: {
      on: () => {},
      emit: (name: string, e: any) => (name === "sendMessageWithRefrId" ? sent.push(e.message) : undefined),
    },
    lookupListener: (cls: { name: string }) => services[cls.name],
  };
  new TalkService({ settings: { "skymp5-client": {} } } as any, controller);
  const pressE = () => on["buttonEvent"]({ code: 18, isPressed: true, heldDuration: 0 });
  return { pressE, sent };
};

test("a guest's E on a copy the server serves this game sends its claim under that copy", () => {
  const s = seat([{ refrId: 0xff000001 }, { refrId: RESIDENT }]);
  s.pressE();
  assert.deepEqual(s.sent.map((m) => [m.claim, m._refrId]), [[true, RESIDENT]]);
});

test("a guest's E on a copy the server no longer serves this game sends nothing", () => {
  const s = seat([{ refrId: 0xff000001 }]);
  s.pressE();
  assert.deepEqual(s.sent, []);
});

test("a record is served here when the world model holds a form of it", () => {
  assert.strictEqual(servedHere([null, { refrId: RESIDENT }], RESIDENT), true);
  assert.strictEqual(servedHere([undefined, { refrId: 0x14 }, {}], RESIDENT), false);
});
