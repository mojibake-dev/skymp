// Pillar turns another player made while this game, the cell's host, was not showing the pillar, through the
// services' own paths (src/services/services/scriptCallService.ts hands each answered turn to
// ObjectAnimationService; objectAnimationService.ts: playOwedTurn, settleOwed and owedEnded). When this game's
// player arrives the graph is put on the last side with one jump and the platform's count of the owed turns is
// lowered, with no turn played late. The platform module is a stand-in loaded under its name; its natives answer
// only inside an update, as Skyrim Platform's do, and the pillar's reads (its 3D, its graph's plays, the turns it
// waits out and when each ends) are this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { ScriptCallService as ScriptCallServiceClass } from "../src/services/services/scriptCallService";
import type { ObjectAnimationService as ObjectAnimationServiceClass } from "../src/services/services/objectAnimationService";

// Bleak Falls Temple's first puzzle pillar (base 0xaa8ce) and its cell; a case may stand it on the NoFurn pillar's
// base 0xf13ae (Geirmund's Hall's, Ansilvund's: the same graph under another script)
const PILLAR = 0xaa8cb;
const TEMPLE = 0x371de;
const NOFURN_BASE = 0xf13ae;
let pillarBase = 0xaa8ce;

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

let loaded = false;
// whether the graph takes a jump
let jumpTaken = true;
const plays: string[] = [];
// the turns the graph was asked to play and wait out, each with its wait's end event, and the ends of their waits
const waited: Array<[string, string]> = [];
const ends: Array<(ended: boolean) => void> = [];
const pillar = {
  getFormID: native(() => PILLAR),
  is3DLoaded: native(() => loaded),
  playAnimation: native((event: string) => {
    plays.push(event);
    return jumpTaken;
  }),
  playAnimationAndWait: native((event: string, until: string) => {
    waited.push([event, until]);
    return new Promise<boolean>((resolve) => ends.push(resolve));
  }),
  getParentCell: native(() => ({ getFormID: () => TEMPLE })),
  getBaseObject: native(() => ({ getFormID: () => pillarBase, getType: () => 0 })),
};

// the pillar's attached script as the game's VM holds it (each class of its chain with its properties and named
// states: Skyrim Platform's getScriptShapes) and the shape table laid beside papyrus-scripts.txt (
// getShapeTable): a pillar by its script's shape, whatever its base
const PILLAR_SCRIPTS = [[{ name: "defaultPuzzlePillarNoFurn", properties: ["initialState", "solveState"], states: ["busy", "position01", "position02", "position03"] }]];
const SHAPE_TABLE = [{ shape: "pillar", properties: ["initialState", "solveState"], states: ["busy", "position01", "position02", "position03"] }];

const platform = new Proxy({
  storage: {},
  ObjectReference: { from: (f: unknown) => (f === pillar ? pillar : null) },
  FormType: { Furniture: -1 },
  getScriptShapes: (formId: number) => (formId === pillar.getFormID() ? PILLAR_SCRIPTS : []),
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

// the platform's count of the pillar's owed turns, lowered by each settle the client names
const settles: Array<[number, number]> = [];
// the graph states the engine was asked to restore on the pillar, and whether it restores one
const restores: string[] = [];
let restoring = true;
const exportsOfPlatform: Record<string, unknown> = {
  settings: { "skymp5-client": {} },
  Actor: { from: native(() => null) },
  Game: { getFormEx: native((id: number) => (id === PILLAR ? pillar : null)) },
  settleOwedTurns: (formId: number, turns: number) => {
    settles.push([formId, turns]);
    return 0;
  },
};
const sp: any = new Proxy(exportsOfPlatform, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

// this seat hosts the temple; no record of the pillar is being applied
const others: Record<string, unknown> = {
  ScriptStateService: {
    noteCall: () => {}, viewOf: () => undefined, afterHosting: () => {},
    applyGraph: native((_refr: unknown, hex: string) => {
      restores.push(hex);
      return restoring
        ? { applied: true, retry: false, how: "restored", bytes: hex.length / 2, reason: "" }
        : { applied: false, retry: true, how: "", bytes: 0, reason: "its behavior graph is not built yet" };
    }),
  },
  SpSnippetService: { seqOf: () => undefined },
  HostService: { epochForActor: () => 3, ownerFlips: () => 0, hostsCell: () => true },
};

const seat = () => {
  loaded = false;
  jumpTaken = true;
  plays.length = 0;
  waited.length = 0;
  ends.length = 0;
  settles.length = 0;
  restores.length = 0;
  restoring = true;
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  const onces: Record<string, Array<(e?: unknown) => void>> = {};
  const listeners: Record<string, unknown> = { ...others };
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => { (handlers[name] ??= []).push(fn); },
    once: (name: string, fn: (e?: unknown) => void) => { (onces[name] ??= []).push(fn); },
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: (cls: { name: string }) => listeners[cls.name],
  };
  const animation: any = new ObjectAnimationService(sp, controller);
  const calls: any = new ScriptCallService(sp, controller);
  listeners.ObjectAnimationService = animation;
  listeners.ScriptCallService = calls;
  // the updates' other work, which reads the engine for other objects and sends nothing here
  animation.onUpdate = () => {};
  animation.retryHeldPlays = () => {};
  calls.onUpdate = () => {};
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
  return { raise, update, animation };
};

// the graph state the presser's game read off its own copy of the pillar after a turn, as the server hands it on
const FRAME = "4e80010100000013005275696e7350757a7a6c6550696c6c617230312a0000000000";

// the host's defaultPuzzlePillarScript turning the pillar for another player's press, answered at once by the seam
const turn = (event: string) => ({
  calls: [{
    cls: "ObjectReference", fn: "PlayAnimationAndWait", kind: "action", self: PILLAR,
    args: [event, event.replace("Trigger", "Turned")], caller: "defaultPuzzlePillarScript", handler: "OnActivate",
    callerSelf: PILLAR, latent: true, stackId: 1, answered: true,
  }],
});

// the clock the service reads, moved by hand
const clock = async (run: (pass: (ms: number) => void) => Promise<void>) => {
  const realNow = Date.now;
  let now = realNow();
  Date.now = () => now;
  try {
    await run((ms) => { now += ms; });
  } finally {
    Date.now = realNow;
  }
};

test("two turns another player made with the pillar's 3D away are one jump to the last side when its 3D loads, and the platform's count is lowered by both", async () => {
  await clock(async (pass) => {
    const { raise, update } = seat();
    raise("scriptCalls", turn("Trigger03"));
    raise("scriptCalls", turn("Trigger01"));
    update();
    assert.deepEqual([plays, waited], [[], []]);
    // the host is brought into the room: the pillar's 3D loads
    pass(1000);
    loaded = true;
    update();
    assert.deepEqual(plays, ["StartState02"]);
    assert.deepEqual(waited, []);
    assert.deepEqual(settles, [[PILLAR, 2]]);
    // nothing is left to play
    pass(3000);
    update();
    assert.deepEqual([plays, waited], [["StartState02"], []]);
  });
});

test("a turn that slept on the host's far graph ends when its player arrives, and the turn behind it is a jump, not a turn played in view", async () => {
  await clock(async (pass) => {
    const { raise, update } = seat();
    loaded = true;
    raise("scriptCalls", turn("Trigger01"));
    update();
    assert.deepEqual(waited, [["Trigger01", "Turned01"]]);
    raise("scriptCalls", turn("Trigger02"));
    // the graph takes the event and ends its wait only once the host's player comes near, 15 s on
    pass(15_000);
    update();
    ends[0](true);
    await Promise.resolve();
    update();
    assert.deepEqual(waited, [["Trigger01", "Turned01"]]);
    assert.deepEqual(plays, ["StartState03"]);
    assert.deepEqual(settles, [[PILLAR, 1]]);
  });
});

test("a turn the host watched is followed by the next turn played in full, with no jump", async () => {
  await clock(async (pass) => {
    const { raise, update } = seat();
    loaded = true;
    raise("scriptCalls", turn("Trigger01"));
    update();
    raise("scriptCalls", turn("Trigger02"));
    // the turn's own second
    pass(1000);
    ends[0](true);
    await Promise.resolve();
    update();
    assert.deepEqual(waited, [["Trigger01", "Turned01"], ["Trigger02", "Turned02"]]);
    assert.deepEqual(plays, []);
    assert.deepEqual(settles, []);
  });
});

test("turns that end on side 1, which no jump reaches: the graph jumps to side 3 and the last turn alone is played from there", async () => {
  await clock(async (pass) => {
    const { raise, update } = seat();
    raise("scriptCalls", turn("Trigger01"));
    raise("scriptCalls", turn("Trigger02"));
    raise("scriptCalls", turn("Trigger03"));
    update();
    pass(1000);
    loaded = true;
    update();
    assert.deepEqual(plays, ["StartState03"]);
    assert.deepEqual(waited, []);
    assert.deepEqual(settles, [[PILLAR, 2]]);
    // the jump is given its half second
    pass(600);
    update();
    assert.deepEqual(waited, [["Trigger03", "Turned03"]]);
    assert.deepEqual(plays, ["StartState03"]);
  });
});

test("a jump the graph refuses settles nothing: the turns are each played, and the platform's count stands", async () => {
  await clock(async (pass) => {
    const { raise, update } = seat();
    jumpTaken = false;
    raise("scriptCalls", turn("Trigger03"));
    raise("scriptCalls", turn("Trigger01"));
    update();
    pass(1000);
    loaded = true;
    update();
    assert.deepEqual(plays, ["StartState02"]);
    assert.deepEqual(waited, [["Trigger03", "Turned03"]]);
    assert.deepEqual(settles, []);
  });
});

test("a pillar turned all the way round behind a slept turn already stands on its last side: the jump there is refused, and the turns are settled all the same", async () => {
  await clock(async (pass) => {
    const { raise, update } = seat();
    loaded = true;
    raise("scriptCalls", turn("Trigger01"));
    update();
    // three more presses while the first turn sleeps on the far graph: round to the side the first leaves
    raise("scriptCalls", turn("Trigger02"));
    raise("scriptCalls", turn("Trigger03"));
    raise("scriptCalls", turn("Trigger01"));
    pass(15_000);
    ends[0](true);
    await Promise.resolve();
    // the graph stands on side 2 and takes no jump to the state it is in
    jumpTaken = false;
    update();
    assert.deepEqual(plays, ["StartState02"]);
    assert.deepEqual(waited, [["Trigger01", "Turned01"]]);
    assert.deepEqual(settles, [[PILLAR, 3]]);
    pass(3000);
    update();
    assert.deepEqual(waited, [["Trigger01", "Turned01"]]);
  });
});

test("turns that end on side 1, with the presser's frame of the last one at hand: the engine restores the frame, and no jump and no turn is played", async () => {
  await clock(async (pass) => {
    const { raise, update, animation } = seat();
    raise("scriptCalls", turn("Trigger01"));
    raise("scriptCalls", turn("Trigger02"));
    raise("scriptCalls", turn("Trigger03"));
    update();
    // the presser's game showed each turn and sent its copy's graph state after it; the last is the one kept
    animation.noteShown(PILLAR, "Trigger02", 2, "00");
    animation.noteShown(PILLAR, "trigger03", 3, FRAME);
    animation.noteShown(PILLAR, "Trigger02", 2, "00");
    pass(1000);
    loaded = true;
    update();
    assert.deepEqual(restores, [FRAME]);
    assert.deepEqual([plays, waited], [[], []]);
    assert.deepEqual(settles, [[PILLAR, 3]]);
    assert.equal(animation.graphSide.get(PILLAR), 1);
    // nothing is left to play
    pass(3000);
    update();
    assert.deepEqual([plays, waited, restores.length], [[], [], 1]);
  });
});

test("a frame of an earlier turn stands for nothing: the turns go to the jump", async () => {
  await clock(async (pass) => {
    const { raise, update, animation } = seat();
    raise("scriptCalls", turn("Trigger03"));
    raise("scriptCalls", turn("Trigger01"));
    update();
    animation.noteShown(PILLAR, "Trigger03", 1, FRAME);
    pass(1000);
    loaded = true;
    update();
    assert.deepEqual(restores, []);
    assert.deepEqual(plays, ["StartState02"]);
    assert.deepEqual(settles, [[PILLAR, 2]]);
  });
});

test("a frame the engine does not restore leaves the turns to the jump", async () => {
  await clock(async (pass) => {
    const { raise, update, animation } = seat();
    restoring = false;
    raise("scriptCalls", turn("Trigger03"));
    raise("scriptCalls", turn("Trigger01"));
    update();
    animation.noteShown(PILLAR, "Trigger01", 2, FRAME);
    pass(1000);
    loaded = true;
    update();
    assert.deepEqual(restores, [FRAME]);
    assert.deepEqual(plays, ["StartState02"]);
    assert.deepEqual(settles, [[PILLAR, 2]]);
  });
});

test("a frame for a pillar this game's graph is owed nothing on is not kept: its own graph showed the turn", async () => {
  await clock(async (pass) => {
    const { raise, update, animation } = seat();
    loaded = true;
    raise("scriptCalls", turn("Trigger01"));
    update();
    pass(1000);
    ends[0](true);
    await Promise.resolve();
    // the presser's frame of that turn arrives after this game's graph played it
    animation.noteShown(PILLAR, "Trigger01", 1, FRAME);
    // three more turns round to the same event, not shown here
    loaded = false;
    raise("scriptCalls", turn("Trigger02"));
    raise("scriptCalls", turn("Trigger03"));
    raise("scriptCalls", turn("Trigger01"));
    update();
    pass(1000);
    loaded = true;
    update();
    assert.deepEqual(restores, []);
    assert.deepEqual(plays, ["StartState02"]);
  });
});

test("a platform without the count's export plays each turn as before, with no jump", async () => {
  await clock(async (pass) => {
    const { raise, update } = seat();
    const had = exportsOfPlatform.settleOwedTurns;
    exportsOfPlatform.settleOwedTurns = undefined;
    try {
      raise("scriptCalls", turn("Trigger03"));
      raise("scriptCalls", turn("Trigger01"));
      update();
      pass(1000);
      loaded = true;
      update();
      assert.deepEqual(plays, []);
      assert.deepEqual(waited, [["Trigger03", "Turned03"]]);
    } finally {
      exportsOfPlatform.settleOwedTurns = had;
    }
  });
});

test("a pillar of another base than Bleak Falls' whose two turns another player made with its 3D away is one jump to the last side when its 3D loads", async () => {
  pillarBase = NOFURN_BASE;
  try {
    await clock(async (pass) => {
      const { raise, update } = seat();
      raise("scriptCalls", turn("Trigger03"));
      raise("scriptCalls", turn("Trigger01"));
      update();
      assert.deepEqual([plays, waited], [[], []]);
      pass(1000);
      loaded = true;
      update();
      assert.deepEqual(plays, ["StartState02"]);
      assert.deepEqual(settles, [[PILLAR, 2]]);
    });
  } finally {
    pillarBase = 0xaa8ce;
  }
});
