// A guest's talk claim through TalkService's own paths (src/services/services/talkService.ts): the E on a puppet the
// host simulates sends the claim, the grant promotes the actor here, and the player's activation of the crosshair's
// pick opens the dialogue. The activation acts on whatever the crosshair holds (PlayerCharacter::ActivatePickRef), so
// it runs only while the claimed actor is the pick; one that did not run is asked again at one and two seconds, and
// one that ran is never asked again: an actor with no topics for the player answers it with his Hello alone, the
// MenuTopicManager's start refused, and each further activation is another Hello.
// The platform module is a stand-in loaded under its name; the guard, a second guard beside him, the crosshair, the
// clock and the services TalkService asks are this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { TalkService as TalkServiceClass } from "../src/services/services/talkService";

const GUARD = 0x3706a;
const OTHER = 0x3704b;
const E = 18;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

const npc = (id: number) => ({
  getFormID: () => id,
  getDistance: () => 120,
  isDead: () => false,
  getCurrentPackage: () => null,
  getBaseObject: () => ({ getFormID: () => 0xd2acc }),
  isInDialogueWithPlayer: () => false,
});
const guard = npc(GUARD);
const other = npc(OTHER);
const player = { getFormID: () => 0x14 };
// what the crosshair holds
let crosshair: unknown = guard;
const platform = new Proxy(
  {
    storage: {},
    Game: {
      getFormEx: (id: number) => (id === GUARD ? guard : id === OTHER ? other : null),
      getPlayer: () => player,
      getCurrentCrosshairRef: () => crosshair,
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

// the clock TalkService reads
let now = 1_000_000;
const realNow = Date.now;

// the guest's seat: the guard and the other guard are puppets here until a grant makes one this game's
const seat = () => {
  const on: Record<string, (e: unknown) => void> = {};
  const sent: any[] = [];
  const activations: unknown[] = [];
  const mine = new Set<number>();
  const puppets = new Set<number>([GUARD, OTHER]);
  const services: Record<string, unknown> = {
    HostService: { isMineLocal: (id: number) => mine.has(id) },
    PuppetService: { isPuppet: (id: number) => puppets.has(id) },
    VoiceService: { lastSpoke: () => 0 },
    RemoteServer: { getWorldModel: () => ({ forms: [{ refrId: GUARD }, { refrId: OTHER }] }) },
  };
  const controller: any = {
    on: (name: string, cb: (e: unknown) => void) => (on[name] = cb),
    emitter: {
      on: () => undefined,
      emit: (name: string, e: any) => (name === "sendMessageWithRefrId" ? sent.push(e.message) : undefined),
    },
    lookupListener: (cls: { name: string }) => services[cls.name],
  };
  const sp: any = {
    settings: { "skymp5-client": {} },
    // the engine's activation acts on the crosshair's pick
    activatePickRef: () => {
      activations.push(crosshair);
      return true;
    },
  };
  new TalkService(sp, controller);
  const press = () => on["buttonEvent"]({ code: E, isPressed: true, heldDuration: 0 });
  // the server's word names this game: the actor is promoted, and two updates 150 ms apart reach the activation
  const grant = (id: number) => {
    mine.add(id);
    puppets.delete(id);
    on["update"](undefined);
    now += 150;
    on["update"](undefined);
  };
  const at = (ms: number, since: number) => {
    now = since + ms;
    on["update"](undefined);
  };
  return { sent, activations, press, grant, at };
};

test("a retry while another actor is the crosshair's pick activates nothing; one with the claimed actor the pick again activates him", () => {
  Date.now = () => now;
  try {
    crosshair = guard;
    const s = seat();
    s.press();
    assert.deepEqual(s.sent.map((m) => [m.claim, m._refrId]), [[true, GUARD]]);
    // the other guard walks under the crosshair before the grant: the activation would open his dialogue
    crosshair = other;
    s.grant(GUARD);
    const granted = now;
    assert.deepEqual(s.activations, []);
    s.at(1100, granted);
    assert.deepEqual(s.activations, []);
    // the claimed guard is the pick again at the two-second retry
    crosshair = guard;
    s.at(2100, granted);
    assert.deepEqual(s.activations, [guard]);
  } finally {
    Date.now = realNow;
  }
});

test("an activation that ran is never asked again while no Dialogue Menu opens, and the claim is released at ten seconds", () => {
  Date.now = () => now;
  try {
    crosshair = guard;
    const s = seat();
    s.press();
    s.grant(GUARD);
    const granted = now;
    assert.deepEqual(s.activations, [guard]);
    // his start refused, his Hello said: no Dialogue Menu at one or two seconds, and nothing activates him again
    s.at(1100, granted);
    s.at(2100, granted);
    s.at(5000, granted);
    assert.deepEqual(s.activations, [guard]);
    s.at(10100, granted);
    assert.deepEqual(s.sent.map((m) => [m.claim, m._refrId]), [[true, GUARD], [false, GUARD]]);
  } finally {
    Date.now = realNow;
  }
});

test("the grant's activation waits while another actor is the pick, and the one-second retry activates the claimed actor", () => {
  Date.now = () => now;
  try {
    crosshair = guard;
    const s = seat();
    s.press();
    crosshair = other;
    s.grant(GUARD);
    const granted = now;
    assert.deepEqual(s.activations, []);
    crosshair = guard;
    s.at(1100, granted);
    assert.deepEqual(s.activations, [guard]);
  } finally {
    Date.now = realNow;
  }
});
