// The presser's side of a shown frame, through the service's own path (src/services/services/objectAnimationService.ts:
// play, sendDueFrames; src/sync/shownFrame.ts). This game is a guest: its player pressed a pillar another game owns,
// the owner's script turned it, and the relayed turn plays on this game's copy. When the copy's own graph raises the
// event the script's wait ends on, this game reads the copy's graph state and sends it on ScriptCall's `graph`. The
// platform module is a stand-in loaded under its name; its natives answer only inside an update, and the pillar's
// reads (its plays, the events its graph is waited on for and when each comes) are this file's.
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
// the graph's events the engine was asked to wait for on the pillar, and the ends of those waits
const waits: string[] = [];
const ends: Array<(ended: boolean) => void> = [];
const fails: Array<(why: unknown) => void> = [];
const pillar = {
  getFormID: native(() => PILLAR),
  is3DLoaded: native(() => loaded),
  playAnimation: native((event: string) => {
    plays.push(event);
    return true;
  }),
  waitForAnimationEvent: native((until: string) => {
    waits.push(until);
    return new Promise<boolean>((resolve, reject) => {
      ends.push(resolve);
      fails.push(reject);
    });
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
  waits.length = 0;
  ends.length = 0;
  fails.length = 0;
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

const clock = async (run: (pass: (ms: number) => void, now: () => number) => Promise<void>) => {
  const realNow = Date.now;
  let now = realNow();
  Date.now = () => now;
  try {
    await run((ms) => { now += ms; }, () => now);
  } finally {
    Date.now = realNow;
  }
};

// a wait's end reaches the service outside any update
const end = async (i: number, ended: boolean) => {
  ends[i](ended);
  await Promise.resolve();
  await Promise.resolve();
};

test("the relayed turn that answers this game's own press is followed, when its copy's graph raises the turn's end, by the copy's graph state sent for the pillar's owner", async () => {
  await clock(async (pass, now) => {
    const { update, animation } = seat();
    notePress(PILLAR, now());
    pass(300);
    // the owner's script turned the pillar; its relay arrives with the pillar's sequence and the wait's end event
    update(() => animation.play(PILLAR, "Trigger01", 5, "Turned01"));
    assert.deepEqual(plays, ["Trigger01"]);
    assert.deepEqual(waits, ["Turned01"]);
    // no clock sends it: the turn is not over until the graph says so
    pass(5000);
    update();
    assert.deepEqual(sentNow(), []);
    await end(0, true);
    update();
    assert.deepEqual(sentNow(), [{
      t: 75, epoch: 0, selfId: PILLAR, cls: "ObjectReference", fn: "PlayAnimation", args: ["Trigger01"],
      caller: "", handler: "", latent: false, graph: FRAME,
    }]);
    // once
    update();
    assert.equal(sentNow().length, 1);
  });
});

test("no frame for a turn this game's player did not press for, a relay that is no latent call, a wait that ends false, a copy with no 3D or no graph state", async () => {
  await clock(async (pass, now) => {
    const { update, animation } = seat();
    // another player's press: this game only watches, and waits for nothing
    update(() => animation.play(PILLAR, "Trigger01", 5, "Turned01"));
    assert.deepEqual(waits, []);
    // this game's press, answered by a plain animation with no wait: its owner's own graph took it
    notePress(PILLAR, now());
    update(() => animation.play(PILLAR, "Open", 6));
    assert.deepEqual(waits, []);
    // the graph never raises the end
    update(() => animation.play(PILLAR, "Trigger02", 7, "Turned02"));
    await end(0, false);
    update();
    assert.deepEqual(sentNow(), []);
    // the copy's 3D is gone when the end comes
    update(() => animation.play(PILLAR, "Trigger03", 8, "Turned03"));
    loaded = false;
    await end(1, true);
    update();
    assert.deepEqual(sentNow(), []);
    // and a copy the engine saves nothing for
    loaded = true;
    frame = undefined;
    update(() => animation.play(PILLAR, "Trigger01", 9, "Turned01"));
    await end(2, true);
    update();
    assert.deepEqual(sentNow(), []);
    // the engine's wait itself fails (the reference went): nothing is read, and nothing is left due
    frame = FRAME;
    update(() => animation.play(PILLAR, "Trigger02", 10, "Turned02"));
    fails[3](new Error("the reference is gone"));
    await Promise.resolve();
    await Promise.resolve();
    update();
    assert.deepEqual(sentNow(), []);
    assert.equal(animation.framesDue.size, 0);
  });
});

test("a second relay before the first one's end takes its place: one frame, of the later turn", async () => {
  await clock(async (pass, now) => {
    const { update, animation } = seat();
    notePress(PILLAR, now());
    update(() => animation.play(PILLAR, "Trigger01", 5, "Turned01"));
    pass(1000);
    notePress(PILLAR, now());
    update(() => animation.play(PILLAR, "Trigger02", 6, "Turned02"));
    // the first turn's end comes: its frame is no longer the pillar's
    await end(0, true);
    update();
    assert.deepEqual(sentNow(), []);
    await end(1, true);
    update();
    assert.deepEqual(sentNow().map((m) => m.args), [["Trigger02"]]);
  });
});
