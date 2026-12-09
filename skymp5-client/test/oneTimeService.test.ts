// ADR-097 decision 2 through ScriptStateService's own one-time paths (scriptStateService.ts): a stack held until its
// apply lands, this game's own player's trigger events, the platform's hold switch, the read of the object, and each
// way the apply waits, gives up or lets the stack through. The platform module is a stand-in loaded under its name;
// each native's answer is the test's. Bleak Falls Sanctum 0x371dd, its word wall trigger 0x709d2.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { ScriptStateService as ScriptStateServiceClass } from "../src/services/services/scriptStateService";
import { setPresserRule } from "../src/sync/trapGrace";

const TRIGGER = 0x709d2;
const SANCTUM = 0x371dd;
const PLAYER = 0x14;
const OWN = 0xff000f7a;
const GUEST = 0xff000f7b;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});

const trigger = {
  getFormID: () => TRIGGER,
  getParentCell: () => ({ getFormID: () => SANCTUM }),
  isDisabled: () => false,
};
const player = { getFormID: () => PLAYER };

class ObjectReference {
  static from(f: unknown) {
    return f === trigger || f === player ? f : null;
  }
}
const platform = new Proxy({ ObjectReference, storage: {} }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolve = Module._resolveFilename;
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return ["skyrimPlatform", "@skyrim-platform/skyrim-platform"].includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { ScriptStateService } = require("../src/services/services/scriptStateService") as { ScriptStateService: typeof ScriptStateServiceClass };

const QUIET = (learned: boolean) =>
  JSON.stringify({
    formId: TRIGGER,
    quiescent: true,
    fnv1a: 1,
    scripts: [
      { type: "WordWallTriggerScript", state: learned ? "done" : "", flags: 11, vars: [{ k: 5, b: learned }, { k: 3, i: 1 }] },
      { type: "WordWallTriggerBleakFallsScript", state: learned ? "done" : "listening", flags: 11, vars: [] },
    ],
  });
const BUSY = JSON.stringify({ formId: TRIGGER, quiescent: false, busy: "a stack on WordWallTriggerScript" });
const SERVE = {
  t: 77,
  formId: TRIGGER,
  fnv1a: 1,
  seq: 0,
  scripts: [{ type: "WordWallTriggerScript", state: "done", flags: 11, vars: [{ k: 5, b: true }, { k: 3, i: 1 }] }],
  pre: { scripts: [{ type: "WordWallTriggerScript", state: "", vars: [{ at: 0, v: { k: 5, b: false } }, { at: 7, v: { k: 3, i: 0 } }] }], disabled: false },
  made: { scripts: [{ type: "WordWallTriggerScript", state: "done", vars: [{ at: 0, v: { k: 5, b: true } }] }], disabled: true },
  doneFor: [OWN],
};

type Answers = {
  read?: () => unknown;
  apply?: () => unknown;
  send?: () => unknown;
  hold?: () => unknown;
};

const seat = (answers: Answers, settings: Record<string, unknown> = {}) => {
  const calls: string[] = [];
  const sent: Array<Record<string, unknown>> = [];
  let reference: unknown = trigger;
  // the trigger is gone from this many lookups on, none for never
  let goneAfter: number | undefined;
  let lookups = 0;
  const sp: any = new Proxy({
    settings: { "skymp5-client": settings },
    storage: {},
    Actor: { from: () => null },
    ObjectReference,
    Game: {
      getFormEx: (id: number) => {
        if (id === TRIGGER) {
          lookups++;
          return goneAfter !== undefined && lookups > goneAfter ? null : reference;
        }
        return id === PLAYER ? player : null;
      },
      getPlayer: () => player,
    },
    setOneTimeHold: (id: number, on: boolean) => {
      calls.push(`hold ${id.toString(16)} ${on}`);
      return answers.hold ? answers.hold() : true;
    },
    callNative: (cls: string, fn: string, _self: unknown, ...args: unknown[]) => {
      if (cls !== "TESModPlatform") {
        return anything;
      }
      if (fn === "SerializeScriptState") {
        calls.push("read");
        return answers.read ? answers.read() : QUIET(true);
      }
      if (fn === "ApplyScriptState") {
        calls.push("apply");
        return answers.apply ? answers.apply() : JSON.stringify({ applied: true, scripts: [], blanked: [] });
      }
      if (fn === "SendTriggerEvent") {
        calls.push(`${String(args[1])} by ${(args[2] as { getFormID: () => number }).getFormID().toString(16)}`);
        return answers.send ? answers.send() : JSON.stringify({ sent: true, scripts: 2 });
      }
      return anything;
    },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const updates: Array<(e?: any) => void> = [];
  const handlers: Record<string, (e: any) => void> = {};
  let epoch = 1;
  let own = OWN;
  const listeners: Record<string, unknown> = {
    SpSnippetService: { seqOf: () => undefined, raiseSeq: () => {} },
    HostService: { epochForActor: () => epoch, ownerFlips: () => 0, hostsCell: () => true, isHostedHere: () => true },
    RemoteServer: { getMyRemoteRefrId: () => own },
  };
  const controller: any = {
    on: (name: string, fn: (e: any) => void) => {
      if (name === "update") {
        updates.push(fn);
      } else {
        handlers[name] = fn;
      }
    },
    once: () => {},
    emitter: {
      on: (name: string, fn: (e: unknown) => void) => { handlers[name] = fn; },
      emit: (name: string, e: { message?: Record<string, unknown> }) => {
        if (name === "sendMessage" && e.message) {
          sent.push(e.message);
        }
      },
    },
    lookupListener: (cls: { name: string }) => listeners[cls.name],
  };
  const state: any = new ScriptStateService(sp, controller);
  state.persistMarks = () => {};
  const tick = () => updates.forEach((fn) => fn());
  return {
    calls,
    sent,
    state,
    tick,
    handlers,
    setReference: (r: unknown) => { reference = r; },
    goneAfter: (n: number) => { goneAfter = n; lookups = 0; },
    setEpoch: (e: number) => { epoch = e; },
    setOwn: (o: number) => { own = o; },
  };
};

test("With the script record off a stack is let through at once, and a teaching call marks nothing", () => {
  const s = seat({}, { scriptRecord: false });
  let released = 0;
  s.state.beforeStack(TRIGGER, GUEST, "walk-up", () => released++);
  assert.equal(released, 1);
  s.state.noteTeach(TRIGGER, GUEST);
  s.state.onOwnTrigger(player, trigger, true);
  assert.equal(s.state.ownTriggers.length, 0);
});

test("A teaching call marks the player's open visit and holds the object's own player's events; one with no visit open marks nothing", () => {
  const s = seat({});
  s.state.noteTeach(TRIGGER, GUEST);
  assert.equal(s.calls.length, 0);
  s.state.oneTime.released(TRIGGER, GUEST, "walk-up", undefined, Date.now());
  s.state.noteTeach(TRIGGER, GUEST);
  assert.deepEqual(s.calls, [`hold ${TRIGGER.toString(16)} true`]);
});

test("This game's own player's walk-up at a trigger no visit marked runs as the engine's own and opens its visit; at a marked one the held event waits for its apply and is sent again", () => {
  const s = seat({});
  // another actor's events, and the player's at a cell this game does not host, are not this game's own walk-ups
  s.state.onOwnTrigger({ getFormID: () => 0x3c63c }, trigger, true);
  s.state.onOwnTrigger(player, null, true);
  assert.equal(s.state.ownTriggers.length, 0);
  s.setEpoch(0);
  s.state.onOwnTrigger(player, trigger, true);
  s.tick();
  assert.equal(s.calls.length, 0);
  // with no server id yet nothing is taken
  s.setEpoch(1);
  s.setOwn(0);
  s.state.onOwnTrigger(player, trigger, true);
  s.tick();
  assert.equal(s.calls.length, 0);
  s.setOwn(OWN);
  s.state.onOwnTrigger(player, trigger, true);
  s.tick();
  assert.ok(!s.calls.some((c) => c.startsWith("OnTrigger")), s.calls.join(" | "));
  // marked, the presser rule on: the walk-out is held, the apply sets the image, the event is sent again
  setPresserRule(true);
  s.handlers["scriptStateApplyMessage"]({ message: SERVE });
  s.calls.length = 0;
  s.state.onOwnTrigger(player, trigger, false);
  for (let i = 0; i < 3; i++) {
    s.tick();
  }
  assert.ok(s.calls.indexOf("apply") >= 0 && s.calls.indexOf("apply") < s.calls.indexOf("OnTriggerLeave by 14"), s.calls.join(" | "));
  setPresserRule(false);
});

test("This game's own player learned at the wall and a guest's relayed walk-up took the copy: the own player's held walk-out while the guest's visit runs is never sent and sets no image", () => {
  const s = seat({ read: () => QUIET(false) });
  setPresserRule(true);
  s.state.onOwnTrigger(player, trigger, true);
  s.tick();
  s.state.noteTeach(TRIGGER, OWN);
  let released = 0;
  s.state.beforeStack(TRIGGER, GUEST, "walk-up", () => released++, () => s.calls.push("walk-out raised"));
  for (let i = 0; i < 8; i++) {
    s.tick();
  }
  assert.equal(released, 1, s.calls.join(" | "));
  s.calls.length = 0;
  s.state.onOwnTrigger(player, trigger, false);
  for (let i = 0; i < 4; i++) {
    s.tick();
  }
  assert.ok(!s.calls.includes("OnTriggerLeave by 14"), s.calls.join(" | "));
  assert.ok(!s.calls.includes("apply"), s.calls.join(" | "));
  setPresserRule(false);
});

test("A held event whose trigger is gone, or whose send throws, is said and dropped", () => {
  const s = seat({ send: () => { throw new Error("SendTriggerEvent failed"); } });
  setPresserRule(true);
  s.handlers["scriptStateApplyMessage"]({ message: SERVE });
  s.state.onOwnTrigger(player, trigger, false);
  for (let i = 0; i < 3; i++) {
    s.tick();
  }
  assert.ok(s.calls.includes("OnTriggerLeave by 14"));
  // the trigger found when the event is taken and when the apply runs, gone when the event is sent again
  const gone = seat({});
  gone.handlers["scriptStateApplyMessage"]({ message: SERVE });
  gone.state.onOwnTrigger(player, trigger, false);
  gone.goneAfter(2);
  gone.tick();
  assert.ok(gone.calls.includes("apply"), gone.calls.join(" | "));
  assert.ok(!gone.calls.some((c) => c.startsWith("OnTrigger")), gone.calls.join(" | "));
  setPresserRule(false);
});

test("The platform's hold switch refused or missing is said, and a missing one is not asked again", () => {
  const refused = seat({ hold: () => false });
  refused.state.markHold(TRIGGER);
  assert.deepEqual(refused.calls, [`hold ${TRIGGER.toString(16)} true`]);
  assert.equal(refused.state.holdMarks.size, 0);
  // a trigger marked once is not marked again
  const marked = seat({});
  marked.state.markHold(TRIGGER);
  marked.state.markHold(TRIGGER);
  assert.equal(marked.calls.length, 1);
  const missing = seat({ hold: () => { throw new Error("not a function"); } });
  missing.state.markHold(TRIGGER);
  missing.state.markHold(TRIGGER);
  assert.equal(missing.calls.length, 1);
  assert.equal(missing.state.holdMissing, true);
});

test("The object's read: a throw, no string, no JSON and a refusal are none, a busy one its text", () => {
  const reads: Array<() => unknown> = [
    () => { throw new Error("no native"); },
    () => 7,
    () => "",
    () => "{not json",
    () => BUSY,
  ];
  const s = seat({ read: () => reads.shift()!() });
  assert.equal(s.state.readObject(trigger), undefined);
  assert.equal(s.state.readObject(trigger), undefined);
  assert.equal(s.state.readObject(trigger), undefined);
  assert.equal(s.state.readObject(trigger), undefined);
  assert.equal(s.state.readObject(trigger), "a stack on WordWallTriggerScript");
});

test("A held stack whose reference is gone, whose read is refused, or at an unmarked busy object is let through; one waiting for its cell's grant waits", () => {
  const s = seat({ read: () => "" });
  const released: string[] = [];
  s.state.beforeStack(TRIGGER, GUEST, "walk-up", () => released.push("refused"));
  s.tick();
  assert.deepEqual(released, ["refused"]);
  const busy = seat({ read: () => BUSY });
  busy.state.beforeStack(TRIGGER, GUEST, "walk-up", () => released.push("busy"));
  busy.tick();
  assert.deepEqual(released, ["refused", "busy"]);
  const gone = seat({});
  gone.setReference(null);
  gone.state.beforeStack(TRIGGER, GUEST, "walk-up", () => released.push("gone"));
  gone.tick();
  assert.deepEqual(released, ["refused", "busy", "gone"]);
  const pass = seat({});
  pass.state.passes.set(SANCTUM, { since: Date.now(), open: () => {}, after: [], applied: 0, taken: new Set(), failed: [] });
  pass.state.beforeStack(TRIGGER, GUEST, "walk-up", () => released.push("pass"));
  pass.state.runApplies(Date.now());
  assert.deepEqual(released, ["refused", "busy", "gone"]);
});

test("A held stack waiting for its cell's grant pass gives up after the hold's bound, letting it through", () => {
  const s = seat({});
  s.state.passes.set(SANCTUM, { since: Date.now(), open: () => {}, after: [], applied: 0, taken: new Set(), failed: [] });
  const released: string[] = [];
  s.state.beforeStack(TRIGGER, GUEST, "walk-up", () => released.push("up"));
  s.state.runApplies(Date.now());
  assert.equal(released.length, 0);
  const held = s.state.applies.get(TRIGGER)[0];
  held.nextTryAt = 0;
  held.receivedAt = Date.now() - 200_000;
  s.state.runApplies(Date.now());
  assert.deepEqual(released, ["up"]);
  assert.equal(s.state.applies.size, 0);
});

test("At a marked object a busy read holds the stack, and the hold gives up after its bound, letting it through", () => {
  const s = seat({ read: () => BUSY });
  s.handlers["scriptStateApplyMessage"]({ message: SERVE });
  const released: string[] = [];
  s.state.beforeStack(TRIGGER, GUEST, "walk-up", () => released.push("up"));
  s.tick();
  assert.equal(released.length, 0);
  const held = s.state.applies.get(TRIGGER)[0];
  held.nextTryAt = 0;
  held.receivedAt = Date.now() - 200_000;
  s.tick();
  assert.deepEqual(released, ["up"]);
  assert.equal(s.state.applies.size, 0);
});

test("An apply the platform refuses for a moment waits, one it refuses for good lets the stack through, a throw ends the switch, and a place the copy lacks is said", () => {
  const answers: Array<() => unknown> = [
    () => JSON.stringify({ applied: false, retry: true, reason: "a stack on it" }),
    () => JSON.stringify({ applied: false, retry: false, reason: "no such script" }),
  ];
  const s = seat({ apply: () => answers.shift()!(), read: () => QUIET(true) });
  s.handlers["scriptStateApplyMessage"]({ message: SERVE });
  const released: string[] = [];
  s.state.beforeStack(TRIGGER, OWN, "walk-up", () => released.push("own"));
  s.tick();
  assert.equal(released.length, 0);
  s.state.applies.get(TRIGGER)[0].nextTryAt = 0;
  s.tick();
  assert.deepEqual(released, ["own"]);
  const thrown = seat({ apply: () => { throw new Error("no native"); } });
  thrown.handlers["scriptStateApplyMessage"]({ message: SERVE });
  thrown.state.beforeStack(TRIGGER, OWN, "walk-up", () => released.push("thrown"));
  thrown.tick();
  assert.deepEqual(released, ["own", "thrown"]);
  assert.equal(thrown.state.applyMissing, true);
  // a later learner: the image's place 7 is past the copy's variables, said; the walk-out raised, then the walk-up
  const left = seat({ read: () => QUIET(true) });
  left.handlers["scriptStateApplyMessage"]({ message: SERVE });
  const order: string[] = [];
  left.state.beforeStack(TRIGGER, GUEST, "walk-up", () => order.push("up"), () => order.push("out"));
  for (let i = 0; i < 4; i++) {
    left.tick();
  }
  assert.deepEqual(order, ["out", "up"]);
});

test("A read busy after the raised walk-out, or as the stack is let through, waits for the object", () => {
  const reads: string[] = [QUIET(true), BUSY, QUIET(false), BUSY, QUIET(false)];
  const s = seat({ read: () => reads.shift() ?? QUIET(false) });
  s.handlers["scriptStateApplyMessage"]({ message: SERVE });
  const order: string[] = [];
  s.state.beforeStack(TRIGGER, GUEST, "walk-up", () => order.push("up"), () => order.push("out"));
  for (let i = 0; i < 3; i++) {
    s.tick();
  }
  assert.deepEqual(order, ["out"]);
  for (let i = 0; i < 4; i++) {
    const held = s.state.applies.get(TRIGGER);
    if (held) {
      held[0].nextTryAt = 0;
    }
    s.tick();
  }
  assert.deepEqual(order, ["out", "up"]);
});

test("A set whose read is refused or busy waits, an empty queue is dropped, and a held stack's own throw lets it through", () => {
  const held = (release: () => void) => ({
    object: TRIGGER, player: GUEST, start: "walk-out", release, raiseWalkOut: undefined, receivedAt: Date.now(), nextTryAt: 0,
    steps: [{ do: "set", image: SERVE.pre }, { do: "release" }], at: 0, read: undefined, raisedUpdates: 0, busy: "",
  });
  const refused = seat({ read: () => "" });
  refused.state.applies.set(TRIGGER, [held(() => {})]);
  refused.tick();
  assert.equal(refused.state.applies.get(TRIGGER)[0].busy, "the read refused");
  const busy = seat({ read: () => BUSY });
  busy.state.applies.set(TRIGGER, [held(() => {})]);
  busy.tick();
  assert.equal(busy.state.applies.get(TRIGGER)[0].busy, "busy: a stack on WordWallTriggerScript");
  busy.state.applies.set(0x1234, []);
  busy.tick();
  assert.equal(busy.state.applies.has(0x1234), false);
  const released: number[] = [];
  const thrower = seat({});
  thrower.state.beforeStack(TRIGGER, GUEST, "walk-up", () => {
    released.push(released.length);
    if (released.length === 1) {
      throw new Error("the play threw");
    }
  });
  thrower.tick();
  assert.deepEqual(released, [0, 1]);
  assert.equal(thrower.state.applies.size, 0);
});

// a due read of the trigger, as the owner's read loop asks it
const due = () => ({ notBefore: 0, hop: false, epoch: 0, grace: false, busySince: 0, busy: "" });
const objectRead = (raw: string) => {
  const o = JSON.parse(raw);
  return { scripts: o.scripts.map((x: any) => ({ type: x.type, state: x.state, flags: x.flags, vars: x.vars })), disabled: false };
};

test("At the first quiet read after a taught visit's walk-out the owner sends the trigger's record naming the visit's player with the pre-image of the fields it changed; a read before the walk-out's stack settled sends the world's and asks again", () => {
  const s = seat({ read: () => QUIET(true) });
  const t0 = Date.now();
  s.state.oneTime.released(TRIGGER, GUEST, "walk-up", objectRead(QUIET(false)), t0);
  s.state.noteTeach(TRIGGER, GUEST);
  s.state.oneTime.released(TRIGGER, GUEST, "walk-out", undefined, t0);
  s.state.read(TRIGGER, due(), t0);
  assert.equal(s.sent.length, 1);
  assert.equal(s.sent[0].madeFor, undefined);
  assert.ok(s.state.due.get(TRIGGER).notBefore > t0, "a later read is due for the visit's end");
  s.state.read(TRIGGER, due(), t0 + 1000);
  assert.equal(s.sent.length, 2, "the marked read goes though its hash was sent");
  assert.equal(s.sent[1].madeFor, GUEST);
  assert.deepEqual(s.sent[1].pre, {
    scripts: [
      { type: "WordWallTriggerScript", state: "", vars: [{ at: 0, v: { k: 5, b: false } }] },
      { type: "WordWallTriggerBleakFallsScript", state: "listening", vars: [] },
    ],
  });
});

test("A visit whose pre-image runs past its budget is sent as the world's, said", () => {
  const strings = (c: string) => Array.from({ length: 60 }, () => ({ k: 2, s: c.repeat(1000) }));
  const big = (c: string) => JSON.stringify({ formId: TRIGGER, quiescent: true, fnv1a: 2, scripts: [{ type: "WordWallTriggerScript", state: "", flags: 11, vars: strings(c) }] });
  const s = seat({ read: () => big("b") });
  const t0 = Date.now();
  s.state.oneTime.released(TRIGGER, GUEST, "walk-up", objectRead(big("a")), t0);
  s.state.oneTime.teach(TRIGGER, GUEST);
  s.state.oneTime.released(TRIGGER, GUEST, "walk-out", undefined, t0);
  s.state.read(TRIGGER, due(), t0 + 1000);
  assert.equal(s.sent.length, 1);
  assert.equal(s.sent[0].madeFor, undefined);
});

test("A new connection empties the book, the held stacks let through, and a trigger event naming a server-made reference is no walk-up", () => {
  const s = seat({ read: () => BUSY });
  s.handlers["scriptStateApplyMessage"]({ message: SERVE });
  let released = 0;
  s.state.beforeStack(TRIGGER, GUEST, "walk-up", () => released++);
  s.state.onOwnTrigger(player, { getFormID: () => 0xff000801 }, true);
  assert.equal(s.state.ownTriggers.length, 0);
  s.state.onOwnTrigger(player, trigger, true);
  s.handlers["connectionAccepted"]({});
  assert.ok(s.calls.includes(`hold ${TRIGGER.toString(16)} false`), "the platform's mark goes with the book");
  assert.equal(s.state.holdMarks.size, 0);
  assert.equal(released, 1);
  assert.equal(s.state.applies.size, 0);
  assert.equal(s.state.ownTriggers.length, 0);
  assert.equal(s.state.oneTime.record(TRIGGER), undefined);
});
