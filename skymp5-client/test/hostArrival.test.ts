// The turns of an owned pillar the seam answered at once, played on the host's own graph through the services' own
// paths (src/services/services/scriptCallService.ts: the scriptCalls handler hands each answered call's event and its
// wait's end event to ObjectAnimationService; objectAnimationService.ts: the turns are kept in the script's order
// and played on this game's graph one at a time, each through the engine's own PlayAnimationAndWait, the next only
// after the one before has ended). The platform module is a stand-in loaded under its name. Its natives answer only
// inside an update, as Skyrim Platform's do; a pillar's PlayAnimationAndWait is this file's: each call is kept with
// the promise the case ends, as the engine ends its wait when the graph raises the end event. The animation hook's
// handlers are kept too, so a case can raise an event the engine sent to a graph.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { ScriptCallService as ScriptCallServiceClass } from "../src/services/services/scriptCallService";
import type { ObjectAnimationService as ObjectAnimationServiceClass } from "../src/services/services/objectAnimationService";

// Bleak Falls Temple's puzzle pillars (base 0xaa8ce) and their cell
const FIRST = 0xaa8cb;
const SECOND = 0xaa8cc;
const TEMPLE = 0x371de;

// every property of the stand-in a function that returns the stand-in, so module-level reads load and a call made
// through it does nothing
const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

// whether the engine runs natives now: inside an update alone
let inUpdate = false;
const native = <A extends unknown[], R>(fn: (...a: A) => R) => (...a: A): R => {
  if (!inUpdate) {
    throw new Error("can't be called in this context");
  }
  return fn(...a);
};

// a pillar on the host's game: the turns its graph was asked to play and wait out, each with the end of its wait,
// and the plain plays (a jump, a turn nobody waits for)
type Pillar = {
  here: boolean;
  loaded: boolean;
  throws: boolean;
  waited: Array<[string, string]>;
  ends: Array<(ok: boolean) => void>;
  fails: Array<(e: Error) => void>;
  plays: string[];
  ref: Record<string, unknown>;
};
const pillars = new Map<number, Pillar>();
const pillarOf = (id: number): Pillar => {
  const p: Pillar = { here: true, loaded: true, throws: false, waited: [], ends: [], fails: [], plays: [], ref: {} };
  p.ref = {
    getFormID: native(() => id),
    is3DLoaded: native(() => p.loaded),
    playAnimation: native((event: string) => {
      p.plays.push(event);
      return true;
    }),
    playAnimationAndWait: native((event: string, until: string) => {
      if (p.throws) {
        throw new Error("the native failed");
      }
      p.waited.push([event, until]);
      return new Promise<boolean>((end, fail) => {
        p.ends.push(end);
        p.fails.push(fail);
      });
    }),
    getParentCell: native(() => ({ getFormID: () => TEMPLE })),
    getBaseObject: native(() => ({ getFormID: () => 0xaa8ce, getType: () => 0 })),
  };
  pillars.set(id, p);
  return p;
};
const refOf = (form: unknown): Record<string, unknown> | null => {
  for (const p of pillars.values()) {
    if (p.ref === form) {
      return p.ref;
    }
  }
  return null;
};

// the pillars' attached script as the game's VM holds it (Skyrim Platform's getScriptShapes) and the platform's
// shape table laid beside papyrus-scripts.txt (getShapeTable): a pillar by its script's shape
const PILLAR_SCRIPTS = [[{ name: "defaultPuzzlePillarScript", properties: ["initialState", "solveState"], states: ["busy", "position01", "position02", "position03"] }]];
const SHAPE_TABLE = [{ shape: "pillar", properties: ["initialState", "solveState"], states: ["busy", "position01", "position02", "position03"] }];

const platform = new Proxy({
  storage: {},
  ObjectReference: { from: refOf },
  FormType: { Furniture: -1 },
  getScriptShapes: (formId: number) => (pillars.has(formId) ? PILLAR_SCRIPTS : []),
  getShapeTable: () => SHAPE_TABLE,
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
// the platform under both names the client's modules import it by
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { ScriptCallService } = require("../src/services/services/scriptCallService") as { ScriptCallService: typeof ScriptCallServiceClass };
const { ObjectAnimationService } = require("../src/services/services/objectAnimationService") as { ObjectAnimationService: typeof ObjectAnimationServiceClass };

// the animation hook's handlers as the service registered them, and what it sent the server
type HookEvent = { selfId: number; animEventName: string; animationSucceeded: boolean };
const hooks: Array<{ leave: (ctx: HookEvent) => void }> = [];
const sent: unknown[] = [];

const sp: any = new Proxy({
  settings: { "skymp5-client": {} },
  hooks: { sendAnimationEvent: { add: (handler: { leave: (ctx: HookEvent) => void }) => { hooks.push(handler); } } },
  Actor: { from: native(() => null) },
  Game: {
    getFormEx: native((id: number) => {
      const p = pillars.get(id);
      return p && p.here ? p.ref : null;
    }),
  },
}, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

// whether this game hosts the temple; no record of a pillar is being applied
let hosted = true;
const others: Record<string, unknown> = {
  ScriptStateService: { noteCall: () => {}, viewOf: () => undefined, afterHosting: () => {} },
  SpSnippetService: { seqOf: () => undefined },
  HostService: { epochForActor: () => (hosted ? 3 : 0), ownerFlips: () => 0, hostsCell: () => hosted, isHostedHere: () => hosted },
};

// a game's services; `hooked` keeps the service's own read of the animation hook's events in its update
const seat = (hooked = false) => {
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  const onces: Record<string, Array<(e?: unknown) => void>> = {};
  const messages: Record<string, Array<(e?: unknown) => void>> = {};
  const listeners: Record<string, unknown> = { ...others };
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => { (handlers[name] ??= []).push(fn); },
    once: (name: string, fn: (e?: unknown) => void) => { (onces[name] ??= []).push(fn); },
    emitter: {
      on: (name: string, fn: (e?: unknown) => void) => { (messages[name] ??= []).push(fn); },
      emit: (_name: string, e: unknown) => { sent.push(e); },
    },
    lookupListener: (cls: { name: string }) => listeners[cls.name],
  };
  const animation: any = new ObjectAnimationService(sp, controller);
  const calls: any = new ScriptCallService(sp, controller);
  listeners.ObjectAnimationService = animation;
  listeners.ScriptCallService = calls;
  // the updates' other work, which reads the engine for other objects and sends nothing here
  if (!hooked) {
    animation.onUpdate = () => {};
  }
  animation.retryHeldPlays = () => {};
  calls.onUpdate = () => {};
  // the platform raises its events in turn; a handler's throw is the platform's to log, and the event goes on
  const raise = (name: string, e?: unknown) => {
    const due = onces[name] ?? [];
    onces[name] = [];
    for (const fn of [...due, ...(handlers[name] ?? [])]) {
      try {
        fn(e);
      } catch (err) {
        // what the platform's log would hold
      }
    }
  };
  const update = () => {
    inUpdate = true;
    try {
      raise("update");
    } finally {
      inUpdate = false;
    }
  };
  // a message of the client's own (a release of the cell, a new connection), outside any update
  const message = (name: string, e?: unknown) => {
    for (const fn of messages[name] ?? []) {
      fn(e);
    }
  };
  return { raise, update, message, animation };
};

// a promise's continuations run before the next update, as they do between two of the platform's ticks
const settle = () => new Promise<void>((done) => setImmediate(done));

// the host's defaultPuzzlePillarScript turning a pillar to its next face: for another player's press, answered at
// once by the seam, or for the host's own, run on the host's graph
const turn = (id: number, event: string, answered = true) => ({
  calls: [{
    cls: "ObjectReference", fn: "PlayAnimationAndWait", kind: "action", self: id,
    args: [event, event.replace(/trigger/i, "Turned")], caller: "defaultPuzzlePillarScript", handler: "OnActivate",
    callerSelf: id, latent: true, stackId: 1, answered,
  }],
});

// a case's clock and world: the temple hosted here, no pillar yet
const world = async (run: (pass: (ms: number) => void) => Promise<void>) => {
  const realNow = Date.now;
  let now = realNow();
  Date.now = () => now;
  hosted = true;
  pillars.clear();
  hooks.length = 0;
  sent.length = 0;
  try {
    await run((ms: number) => { now += ms; });
  } finally {
    Date.now = realNow;
  }
};

test("two turns another player pressed while the host stood far: the first ends at the host's arrival, and the second is a jump to the side it leaves, not a turn played in view", async () => {
  await world(async (pass) => {
    const p = pillarOf(FIRST);
    const { raise, update, animation } = seat();
    raise("scriptCalls", turn(FIRST, "Trigger01"));
    update();
    assert.deepEqual(p.waited, [["Trigger01", "Turned01"]]);
    // the second press, a second and a half on: the first turn is still the graph's
    pass(1500);
    raise("scriptCalls", turn(FIRST, "trigger02"));
    update();
    // the far graph holds the first turn: ten seconds of updates start nothing else
    for (let i = 0; i < 40; i++) {
      pass(250);
      update();
    }
    assert.deepEqual(p.waited, [["Trigger01", "Turned01"]]);
    // the host arrives: the graph plays the turn and its wait ends
    p.ends[0](true);
    await settle();
    update();
    assert.deepEqual(p.waited, [["Trigger01", "Turned01"]]);
    assert.deepEqual(p.plays, ["StartState03"]);
    // the graph stands where the script does, and nothing plays again
    for (let i = 0; i < 60; i++) {
      pass(250);
      update();
    }
    assert.equal(p.waited.length, 1);
    assert.deepEqual(p.plays, ["StartState03"]);
    assert.equal(animation.graphSide.get(FIRST), 3);
    assert.equal(animation.graphSide.get(FIRST), animation.scriptSide.get(FIRST));
  });
});

test("a turn the host's far graph does not end is played again a second on, then every two seconds, until it ends", async () => {
  await world(async (pass) => {
    const p = pillarOf(FIRST);
    const { raise, update, animation } = seat();
    raise("scriptCalls", turn(FIRST, "Trigger01"));
    update();
    assert.equal(p.waited.length, 1);
    p.ends[0](false);
    await settle();
    update();
    pass(999);
    update();
    assert.equal(p.waited.length, 1);
    pass(1);
    update();
    assert.deepEqual(p.waited[1], ["Trigger01", "Turned01"]);
    p.ends[1](false);
    await settle();
    pass(1999);
    update();
    assert.equal(p.waited.length, 2);
    pass(1);
    update();
    assert.equal(p.waited.length, 3);
    // a minute of refusals later the turn is still played
    for (let n = 3; n < 30; n++) {
      p.ends[n - 1](false);
      await settle();
      pass(2000);
      update();
      assert.equal(p.waited.length, n + 1);
    }
    p.ends[29](true);
    await settle();
    pass(10_000);
    update();
    assert.equal(p.waited.length, 30);
    assert.equal(animation.graphSide.get(FIRST), 2);
    assert.equal(animation.graphSide.get(FIRST), animation.scriptSide.get(FIRST));
  });
});

test("a turn whose play throws is played again, and one whose pillar's 3D is away waits for it", async () => {
  await world(async (pass) => {
    const p = pillarOf(FIRST);
    p.loaded = false;
    const { raise, update } = seat();
    raise("scriptCalls", turn(FIRST, "Trigger03"));
    update();
    pass(5000);
    update();
    assert.deepEqual(p.waited, []);
    // its 3D loads, and the native fails once
    p.loaded = true;
    p.throws = true;
    pass(250);
    update();
    assert.deepEqual(p.waited, []);
    p.throws = false;
    pass(1000);
    update();
    assert.deepEqual(p.waited, [["Trigger03", "Turned03"]]);
    assert.deepEqual(p.plays, []);
  });
});

test("the turns of two pillars play side by side, each pillar's in its own order", async () => {
  await world(async () => {
    const first = pillarOf(FIRST);
    const second = pillarOf(SECOND);
    const { raise, update } = seat();
    raise("scriptCalls", { calls: [...turn(FIRST, "Trigger01").calls, ...turn(SECOND, "Trigger03").calls, ...turn(FIRST, "trigger02").calls] });
    update();
    assert.deepEqual(first.waited, [["Trigger01", "Turned01"]]);
    assert.deepEqual(second.waited, [["Trigger03", "Turned03"]]);
    second.ends[0](true);
    await settle();
    update();
    assert.equal(second.waited.length, 1);
    assert.equal(first.waited.length, 1);
    first.ends[0](true);
    await settle();
    update();
    assert.deepEqual(first.waited, [["Trigger01", "Turned01"], ["trigger02", "Turned02"]]);
  });
});

test("the turns stop when the host releases the cell, and when the pillar is gone", async () => {
  await world(async (pass) => {
    const first = pillarOf(FIRST);
    const second = pillarOf(SECOND);
    const { raise, update, message } = seat();
    raise("scriptCalls", { calls: [...turn(FIRST, "Trigger01").calls, ...turn(SECOND, "Trigger01").calls] });
    update();
    assert.equal(first.waited.length, 1);
    assert.equal(second.waited.length, 1);
    // the second pillar's reference goes; its turn, not ended, is not played again
    second.here = false;
    second.ends[0](false);
    await settle();
    pass(5000);
    update();
    second.here = true;
    pass(5000);
    update();
    assert.equal(second.waited.length, 1);
    // the cell is released: the first pillar's turn, not ended, is not played again
    hosted = false;
    message("cellHostChanged", { cell: TEMPLE, hosted: false });
    first.ends[0](false);
    await settle();
    hosted = true;
    for (let i = 0; i < 10; i++) {
      pass(2000);
      update();
    }
    assert.equal(first.waited.length, 1);
  });
});

test("a turn whose wait fails is played again", async () => {
  await world(async (pass) => {
    const p = pillarOf(FIRST);
    const { raise, update } = seat();
    raise("scriptCalls", turn(FIRST, "Trigger01"));
    update();
    assert.equal(p.waited.length, 1);
    p.fails[0](new Error("the stack was lost"));
    await settle();
    pass(1000);
    update();
    assert.deepEqual(p.waited, [["Trigger01", "Turned01"], ["Trigger01", "Turned01"]]);
  });
});

test("a turn owed on a pillar this game hosts no longer is dropped at its first step, and a new connection starts over", async () => {
  await world(async (pass) => {
    const first = pillarOf(FIRST);
    const second = pillarOf(SECOND);
    const { raise, update, message } = seat();
    raise("scriptCalls", turn(SECOND, "Trigger01"));
    update();
    assert.equal(second.waited.length, 1);
    // the first pillar's turn is noted, and the cell's hosting ends before any update
    raise("scriptCalls", turn(FIRST, "Trigger01"));
    hosted = false;
    update();
    hosted = true;
    pass(5000);
    update();
    assert.equal(first.waited.length, 0);
    // a new connection: the second pillar's turn, not ended, is not played again
    message("connectionAccepted");
    second.ends[0](false);
    await settle();
    pass(5000);
    update();
    assert.equal(second.waited.length, 1);
  });
});

test("an answered call that names no end event is not played, and no more than 256 turns are kept", async () => {
  await world(async () => {
    const p = pillarOf(FIRST);
    const { raise, update } = seat();
    const nameless = turn(FIRST, "Trigger01");
    nameless.calls[0].args.pop();
    raise("scriptCalls", nameless);
    update();
    assert.equal(p.waited.length, 0);
    const events = ["Trigger01", "trigger02", "Trigger03"];
    for (let n = 0; n < 257; n++) {
      raise("scriptCalls", turn(FIRST, events[n % 3]));
    }
    update();
    assert.equal(p.waited.length, 1);
    for (let n = 0; n < 256; n++) {
      p.ends[n](true);
      await settle();
      update();
    }
    assert.equal(p.waited.length, 256);
    assert.deepEqual(p.waited[255], ["Trigger01", "Turned01"]);
  });
});

test("the host's own turn, run on its graph, puts the graph and the script on one side and leaves nothing owed", async () => {
  await world(async (pass) => {
    const p = pillarOf(FIRST);
    const { raise, update, animation } = seat();
    raise("scriptCalls", turn(FIRST, "Trigger01", false));
    update();
    pass(5000);
    update();
    assert.equal(p.waited.length, 0);
    assert.equal(animation.graphSide?.get(FIRST), 2);
    assert.equal(animation.scriptSide.get(FIRST), 2);
  });
});

test("an owed turn's own event, were the animation hook to see it, is neither the script's act nor a report; another event the hook sees is reported and drops none of the turns owed", async () => {
  await world(async (pass) => {
    const p = pillarOf(FIRST);
    const { raise, update, animation } = seat(true);
    raise("scriptCalls", turn(FIRST, "Trigger01"));
    update();
    assert.equal(p.waited.length, 1);
    // the engine's event for the play itself
    hooks[0].leave({ selfId: FIRST, animEventName: "Trigger01", animationSucceeded: true });
    update();
    assert.deepEqual(sent, []);
    // the turn is still owed: not ended, it is played again
    p.ends[0](false);
    await settle();
    pass(1000);
    update();
    assert.equal(p.waited.length, 2);
    // an event the engine sent the graph outside any script call, which the hook sees: reported, and the side it
    // names is the graph's and the script's
    pass(5000);
    hooks[0].leave({ selfId: FIRST, animEventName: "StartState03", animationSucceeded: true });
    update();
    assert.equal(sent.length, 1);
    assert.equal(animation.graphSide?.get(FIRST), 3);
    assert.equal(animation.scriptSide.get(FIRST), 3);
    // the turn is owed still: not ended again, it is played a third time
    p.ends[1](false);
    await settle();
    pass(5000);
    update();
    assert.equal(p.waited.length, 3);
  });
});
