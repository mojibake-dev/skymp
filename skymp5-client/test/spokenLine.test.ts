// A scene's line whose speaker is no actor (a marker its alias forces) is voiced by the engine of the speaker's cell's
// host, which raises the line's begin naming the reference (ADR-063). The host's VoiceService sends it as ActorSpeech
// naming the reference by its form id, and every other game with the cell loaded says the same topic on its own copy
// of the reference through Papyrus Say, inside a relayed scope over the line's info, so the info's fragments, which
// run here too at the line's begin and end, are rooted at the relay (src/sync/spokenLine.ts sayRelayedLine). A
// reference made in play has a form id its own game made, which names nothing on another game, so its line goes out
// named by its place, its parent cell and its position, and every other game says it on an XMarker it places there
// for the scope's length. The platform module is a stand-in loaded under its name; the forms, the calls made and what
// was sent are this file's, and the event handlers and the update pass are the service's own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { sayRelayedLine } from "../src/sync/spokenLine";
import type { VoiceService as VoiceServiceClass } from "../src/services/services/voiceService";

// XMarker 0xb649e speaks INFO 0xb646a of topic 0xb6469 (Skyrim.esm); a reference this game does not hold
const MARKER = 0xb649e;
const TOPIC = 0xb6469;
const INFO = 0xb646a;
const UNHELD = 0xb64a2;
const LINE = { speaker: MARKER, topic: TOPIC, info: INFO };

test("a relayed line a reference speaks is said on this game's copy of the reference inside a relayed scope over its info, and one whose reference this game does not hold is skipped", () => {
  const calls: string[] = [];
  const calling = (held: boolean, topicHeld: boolean, scoped: boolean) => ({
    reference: (id: number) => {
      calls.push(`reference ${id.toString(16)}`);
      return held ? { id } : null;
    },
    topic: (id: number) => {
      calls.push(`topic ${id.toString(16)}`);
      return topicHeld ? { id } : null;
    },
    scope: (info: number) => {
      calls.push(`scope ${info.toString(16)}`);
      return scoped;
    },
    say: (ref: { id: number }, topic: { id: number }) => {
      calls.push(`say ${ref.id.toString(16)} ${topic.id.toString(16)}`);
    },
  });
  assert.equal(sayRelayedLine(LINE, calling(true, true, true)), "said");
  assert.deepEqual(calls, ["reference b649e", "topic b6469", "scope b646a", "say b649e b6469"]);
  calls.length = 0;
  assert.equal(sayRelayedLine(LINE, calling(false, true, true)), "no reference");
  assert.deepEqual(calls, ["reference b649e"]);
  // a topic this game does not hold, and a scope the platform refuses: nothing said
  calls.length = 0;
  assert.equal(sayRelayedLine(LINE, calling(true, false, true)), "no topic");
  assert.equal(sayRelayedLine(LINE, calling(true, true, false)), "no scope");
  assert.equal(calls.filter((c) => c.startsWith("say")).length, 0);
});

const anything: any = new Proxy(
  function () {
    return anything;
  },
  {
    get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
    apply: () => anything,
    construct: () => anything,
  },
);
// A reference made in play here (an XMarker a quest's alias creates, as DA09's xMarkerVoice) stands in cell 0x165a3
// (Dragonsreach, Skyrim.esm) at SPOT; another made reference this game no longer holds; the XMarker base, Skyrim.esm's
// STAT 0x3b; the marker this game places for a line spoken at a place
const MADE = 0xff000123;
const GONE = 0xff000124;
const CELL = 0x165a3;
const SPOT: [number, number, number] = [1024.5, -2048.25, 64];
const XMARKER = 0x3b;
const PLACED = 0xff000abc;
// a made reference whose place this game's read fails on, a cell of the load order this game has not loaded, and a
// topic this game does not hold
const UNREAD = 0xff000125;
const AWAY = 0x165a4;
const UNHELD_TOPIC = 0xb64a3;
// the engine places no marker while this is set
let placeRefused = false;

// this game's forms: the marker, the topic, the made reference and its cell, the XMarker base and the player; the
// platform's calls made
type Held = {
  id: number;
  say?: (topic: unknown, as: unknown, inHead: boolean) => void;
  [read: string]: unknown;
};
const said: string[] = [];
const platformCalls: string[] = [];
const sayer = (topic: unknown, as: unknown, inHead: boolean) => {
  platformCalls.push(`say ${(topic as Held).id.toString(16)} ${as === null ? "none" : "someone"} ${inHead}`);
};
const forms: Record<number, Held> = {
  [MARKER]: { id: MARKER, say: sayer },
  [TOPIC]: { id: TOPIC },
  [CELL]: { id: CELL, getFormID: () => CELL, isAttached: () => true },
  [MADE]: {
    id: MADE,
    say: sayer,
    getFormID: () => MADE,
    getParentCell: () => forms[CELL],
    getPositionX: () => SPOT[0],
    getPositionY: () => SPOT[1],
    getPositionZ: () => SPOT[2],
  },
  [XMARKER]: { id: XMARKER },
  [UNREAD]: {
    id: UNREAD,
    say: sayer,
    getParentCell: () => {
      throw new Error("the read failed");
    },
  },
  [AWAY]: { id: AWAY, getFormID: () => AWAY, isAttached: () => false },
};
const player: Held = {
  id: 0x14,
  placeAtMe: (base: Held | null, count: number, persist: boolean, disabled: boolean) => {
    platformCalls.push(`place ${base ? base.id.toString(16) : "none"} ${count} ${persist} ${disabled}`);
    if (placeRefused) {
      return null;
    }
    const marker: Held = {
      id: PLACED,
      say: sayer,
      getFormID: () => PLACED,
      getParentCell: () => forms[CELL],
      getPositionX: () => SPOT[0],
      getPositionY: () => SPOT[1],
      getPositionZ: () => SPOT[2],
      setPosition: (x: number, y: number, z: number) => {
        platformCalls.push(`position ${x} ${y} ${z}`);
        return Promise.resolve();
      },
      delete: () => {
        platformCalls.push(`delete ${PLACED.toString(16)}`);
        delete forms[PLACED];
        return Promise.resolve();
      },
    };
    forms[PLACED] = marker;
    return marker;
  },
};
const platform = new Proxy(
  {
    printConsole: (...items: unknown[]) => said.push(items.map(String).join(" ")),
    writeLogs: () => undefined,
    settings: { "skymp5-client": {} },
    storage: {},
    setRelayedScope: (subject: number, stage: number, ttlMs: number) => {
      platformCalls.push(`scope ${subject.toString(16)} ${stage} ${ttlMs > 0}`);
      return true;
    },
    Game: { getFormEx: (id: number) => forms[id] ?? null, getPlayer: () => player },
    ObjectReference: { from: (form: Held | null) => (form && form.say ? form : null) },
    Topic: { from: (form: Held | null) => (form && !form.say ? form : null) },
    Cell: { from: (form: Held | null) => (form && form.isAttached ? form : null) },
    Actor: { from: () => null },
  },
  { get: (t, k) => (k in t ? (t as any)[k] : anything) },
);
// the promises the platform's latent calls answer, settled
const settle = () => new Promise((done) => setImmediate(done));
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
// the message's own module, loaded as the bundle loads it
require("../src/services/messages/actorSpeechMessage");
const { VoiceService } = require("../src/services/services/voiceService") as {
  VoiceService: typeof VoiceServiceClass;
};

// one game's VoiceService: its events, its update pass and what it sent
const game = () => {
  const on: Record<string, ((e: any) => void)[]> = {};
  const once: Record<string, ((e: any) => void)[]> = {};
  const sent: { name: string; message: any }[] = [];
  const controller: any = {
    on: (name: string, cb: (e: any) => void) => (on[name] = on[name] ?? []).push(cb),
    once: (name: string, cb: (e: any) => void) => (once[name] = once[name] ?? []).push(cb),
    emitter: {
      on: (name: string, cb: (e: any) => void) => (on[name] = on[name] ?? []).push(cb),
      emit: (name: string, e: any) => sent.push({ name, message: e.message }),
    },
    // the services it asks: a world model holding no actor, every other answer the stand-in's
    lookupListener: () => new Proxy({ getWorldModel: () => ({ forms: [] }) }, { get: (t, k) => (k in t ? (t as any)[k] : anything) }),
  };
  new VoiceService(platform as any, controller);
  const fire = (name: string, e: unknown) => {
    const waiting = once[name] ?? [];
    once[name] = [];
    waiting.forEach((cb) => cb(e));
    (on[name] ?? []).forEach((cb) => cb(e));
  };
  return { sent, fire };
};

test("the host's line a reference in its cell speaks goes out naming the reference, no actor named", () => {
  const { sent, fire } = game();
  fire("topicInfo", { speakerId: MARKER, topicInfo: INFO, topic: TOPIC });
  fire("update", {});
  const lines = sent.filter((s) => s.message && s.message.t === 54);
  assert.equal(lines.length, 1);
  assert.equal(lines[0].name, "sendMessage");
  assert.deepEqual(
    { idx: lines[0].message.idx, speaker: lines[0].message.speaker, topic: lines[0].message.topic, info: lines[0].message.info },
    { idx: 0xffffffff, speaker: MARKER, topic: TOPIC, info: INFO },
  );
});

test("a relayed line a reference speaks is said here on that reference inside a relayed scope over its info; an unheld reference is skipped, said", () => {
  const { fire } = game();
  platformCalls.length = 0;
  said.length = 0;
  fire("actorSpeechMessage", { message: { t: 54, idx: 0xffffffff, topic: TOPIC, info: INFO, speaker: MARKER } });
  fire("update", {});
  assert.deepEqual(platformCalls, ["scope b646a -5 true", "say b6469 none false"]);
  platformCalls.length = 0;
  fire("actorSpeechMessage", { message: { t: 54, idx: 0xffffffff, topic: TOPIC, info: INFO, speaker: UNHELD } });
  fire("update", {});
  assert.deepEqual(platformCalls, []);
  assert.equal(said.filter((line) => line.includes("b64a2") && line.includes("skipped")).length, 1);
});

test("a line a reference made in play here speaks goes out named by its place, its parent cell and its position, no reference named; one whose place this game cannot read stays here, said", () => {
  const { sent, fire } = game();
  said.length = 0;
  fire("topicInfo", { speakerId: MADE, topicInfo: INFO, topic: TOPIC });
  fire("update", {});
  const lines = () => sent.filter((s) => s.message && s.message.t === 54);
  assert.equal(lines().length, 1);
  assert.equal(lines()[0].name, "sendMessage");
  assert.deepEqual(lines()[0].message, { t: 54, idx: 0xffffffff, topic: TOPIC, info: INFO, cell: CELL, pos: SPOT });
  fire("topicInfo", { speakerId: GONE, topicInfo: INFO, topic: TOPIC });
  fire("update", {});
  assert.equal(lines().length, 1);
  assert.equal(said.filter((line) => line.includes("ff000124") && line.includes("not sent")).length, 1);
});

test("a relayed line spoken at a place is said on an XMarker this game places there, inside a relayed scope over its info, and the marker is deleted once the scope ends", async () => {
  const { sent, fire } = game();
  platformCalls.length = 0;
  fire("actorSpeechMessage", { message: { t: 54, idx: 0xffffffff, topic: TOPIC, info: INFO, cell: CELL, pos: SPOT } });
  fire("update", {});
  await settle();
  assert.deepEqual(platformCalls, ["place 3b 1 false false", `position ${SPOT.join(" ")}`, "scope b646a -5 true", "say b6469 none false"]);
  // the line's begin on the placed marker, as this game's engine raises it, goes out nowhere: another game voiced it
  fire("topicInfo", { speakerId: PLACED, topicInfo: INFO, topic: TOPIC });
  fire("update", {});
  assert.equal(sent.filter((s) => s.message && s.message.t === 54).length, 0);
  // inside the scope the marker stands; past it, it is deleted, once
  platformCalls.length = 0;
  fire("update", {});
  assert.deepEqual(platformCalls, []);
  const now = Date.now;
  Date.now = () => now() + 30_001;
  try {
    fire("update", {});
    fire("update", {});
  } finally {
    Date.now = now;
  }
  assert.deepEqual(platformCalls, [`delete ${PLACED.toString(16)}`]);
});

test("a relayed line spoken at a place says nothing where it cannot: a cell not loaded here places no marker, a marker the engine does not place says nothing, and a topic this game does not hold deletes its marker at once; a made reference whose place read fails keeps its line", async () => {
  const { sent, fire } = game();
  said.length = 0;
  platformCalls.length = 0;
  const at = (cell: number, topic: number) => ({ message: { t: 54, idx: 0xffffffff, topic, info: INFO, cell, pos: SPOT } });
  fire("actorSpeechMessage", at(AWAY, TOPIC));
  fire("update", {});
  assert.deepEqual(platformCalls, []);
  assert.equal(said.filter((line) => line.includes(`cell ${AWAY.toString(16)}`) && line.includes("skipped")).length, 1);
  placeRefused = true;
  try {
    fire("actorSpeechMessage", at(CELL, TOPIC));
    fire("update", {});
  } finally {
    placeRefused = false;
  }
  assert.deepEqual(platformCalls, ["place 3b 1 false false"]);
  assert.equal(said.filter((line) => line.includes("no marker placed")).length, 1);
  platformCalls.length = 0;
  fire("actorSpeechMessage", at(CELL, UNHELD_TOPIC));
  fire("update", {});
  await settle();
  assert.deepEqual(platformCalls, ["place 3b 1 false false", `position ${SPOT.join(" ")}`, `delete ${PLACED.toString(16)}`]);
  fire("topicInfo", { speakerId: UNREAD, topicInfo: INFO, topic: TOPIC });
  fire("update", {});
  assert.equal(sent.filter((s) => s.message && s.message.t === 54).length, 0);
  assert.equal(said.filter((line) => line.includes("ff000125") && line.includes("not sent")).length, 1);
});
