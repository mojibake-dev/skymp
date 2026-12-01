// The presser's side of a shown frame, through the service's own path (src/services/services/objectAnimationService.ts:
// play, sendDueFrames; src/sync/shownFrame.ts). This game is a guest: its player pressed a pillar another game owns,
// the owner's script turned it, and the relayed turn plays on this game's copy. A second and a half later this game
// reads its copy's graph state and sends it on ScriptCall's `graph`. The platform module is a stand-in loaded under
// its name; its natives answer only inside an update, and the pillar's reads are this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { ObjectAnimationService as ObjectAnimationServiceClass } from "../src/services/services/objectAnimationService";

const PILLAR = 0xaa8cb;
const TEMPLE = 0x371de;
const FRAME = "4e80010100000013005275696e7350757a7a6c6550696c6c617230312a0000000000";

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

let inUpdate = false;
const native = <A extends unknown[], R>(fn: (...a: A) => R) => (...a: A): R => {
  if (!inUpdate) {
    throw new Error("can't be called in this context");
  }
  return fn(...a);
};

let loaded = true;
const plays: string[] = [];
const pillar = {
  getFormID: native(() => PILLAR),
  is3DLoaded: native(() => loaded),
  playAnimation: native((event: string) => {
    plays.push(event);
    return true;
  }),
  getParentCell: native(() => ({ getFormID: () => TEMPLE })),
  getBaseObject: native(() => ({ getFormID: () => 0xaa8ce, getType: () => 0 })),
};

const platform = new Proxy({
  storage: {},
  ObjectReference: { from: (f: unknown) => (f === pillar ? pillar : null) },
  FormType: { Furniture: -1 },
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { ObjectAnimationService } = require("../src/services/services/objectAnimationService") as { ObjectAnimationService: typeof ObjectAnimationServiceClass };
const { notePress, forgetPresses } = require("../src/sync/shownFrame") as typeof import("../src/sync/shownFrame");

const sp: any = new Proxy({
  settings: { "skymp5-client": {} },
  Actor: { from: native(() => null) },
  Game: { getFormEx: native((id: number) => (id === PILLAR ? pillar : null)) },
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

// what the engine's save reads off the copy, undefined for none
let frame: string | undefined = FRAME;
const sent: any[] = [];
// the messages sent so far (a copy: an assert on the list itself narrows its type)
const sentNow = (): any[] => [...sent];

const seat = () => {
  loaded = true;
  frame = FRAME;
  plays.length = 0;
  sent.length = 0;
  forgetPresses();
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  const listeners: Record<string, unknown> = {
    // this game hosts nothing: the temple is another game's
    HostService: { epochForActor: () => 0, ownerFlips: () => 0, hostsCell: () => false },
    ScriptStateService: { noteCall: () => {}, viewOf: () => undefined, afterHosting: () => {}, readGraph: native(() => frame) },
    SpSnippetService: { seqOf: () => undefined },
  };
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => { (handlers[name] ??= []).push(fn); },
    once: () => {},
    emitter: { on: () => {}, emit: (name: string, payload: any) => { if (name === "sendMessage") { sent.push(payload.message); } } },
    lookupListener: (cls: { name: string }) => listeners[cls.name],
  };
  const animation: any = new ObjectAnimationService(sp, controller);
  listeners.ObjectAnimationService = animation;
  animation.onUpdate = () => {};
  animation.pollLastAnimations = () => {};
  const update = (run?: () => void) => {
    inUpdate = true;
    try {
      run?.();
      for (const fn of handlers["update"] ?? []) {
        try {
          fn();
        } catch (err) {
          // what the platform's log would hold
        }
      }
    } finally {
      inUpdate = false;
    }
  };
  return { update, animation };
};

const clock = (run: (pass: (ms: number) => void, now: () => number) => void) => {
  const realNow = Date.now;
  let now = realNow();
  Date.now = () => now;
  try {
    run((ms) => { now += ms; }, () => now);
  } finally {
    Date.now = realNow;
  }
};

test("the relayed turn that answers this game's own press is followed, a second and a half on, by its copy's graph state sent for the pillar's owner", () => {
  clock((pass, now) => {
    const { update, animation } = seat();
    notePress(PILLAR, now());
    pass(300);
    // the owner's script turned the pillar; its relay arrives with the pillar's sequence
    update(() => animation.play(PILLAR, "Trigger01", 5));
    assert.deepEqual(plays, ["Trigger01"]);
    pass(1000);
    update();
    assert.deepEqual(sentNow(), []);
    pass(500);
    update();
    assert.deepEqual(sentNow(), [{
      t: 75, epoch: 0, selfId: PILLAR, cls: "ObjectReference", fn: "PlayAnimation", args: ["Trigger01"],
      caller: "", handler: "", latent: false, graph: FRAME,
    }]);
    // once
    pass(3000);
    update();
    assert.equal(sentNow().length, 1);
  });
});

test("a relayed turn this game's player did not press for sends no frame, and neither does a copy with no 3D or no graph state", () => {
  clock((pass, now) => {
    const { update, animation } = seat();
    // another player's press: this game only watches
    update(() => animation.play(PILLAR, "Trigger01", 5));
    pass(2000);
    update();
    assert.deepEqual(sentNow(), []);
    // this game's press, but its copy's 3D is gone when the read comes
    notePress(PILLAR, now());
    update(() => animation.play(PILLAR, "Trigger02", 6));
    loaded = false;
    pass(2000);
    update();
    assert.deepEqual(sentNow(), []);
    // and a copy the engine saves nothing for
    loaded = true;
    frame = undefined;
    notePress(PILLAR, now());
    update(() => animation.play(PILLAR, "Trigger03", 7));
    pass(2000);
    update();
    assert.deepEqual(sentNow(), []);
  });
});

test("a second relay before the read takes its place: one frame, of the later turn", () => {
  clock((pass, now) => {
    const { update, animation } = seat();
    notePress(PILLAR, now());
    update(() => animation.play(PILLAR, "Trigger01", 5));
    pass(1000);
    notePress(PILLAR, now());
    update(() => animation.play(PILLAR, "Trigger02", 6));
    pass(1000);
    update();
    assert.deepEqual(sentNow(), []);
    pass(600);
    update();
    assert.deepEqual(sentNow().map((m) => m.args), [["Trigger02"]]);
  });
});
