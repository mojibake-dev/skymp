// A scene's line whose speaker is no actor (a marker its alias forces) is voiced by the engine of the speaker's cell's
// host, which raises the line's begin naming the reference (ADR-063). The host's VoiceService sends it as ActorSpeech
// naming the reference by its form id, and every other game with the cell loaded says the same topic on its own copy
// of the reference through Papyrus Say, inside a relayed scope over the line's info, so the info's fragments, which
// run here too at the line's begin and end, are rooted at the relay (src/sync/spokenLine.ts sayRelayedLine). The
// platform module is a stand-in loaded under its name; the forms, the calls made and what was sent are this file's,
// and the event handlers and the update pass are the service's own.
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
// this game's forms: the marker and the topic; the platform's calls made
type Held = { id: number; say?: (topic: unknown, as: unknown, inHead: boolean) => void };
const said: string[] = [];
const platformCalls: string[] = [];
const forms: Record<number, Held> = {
  [MARKER]: {
    id: MARKER,
    say: (topic, as, inHead) => {
      platformCalls.push(`say ${(topic as Held).id.toString(16)} ${as === null ? "none" : "someone"} ${inHead}`);
    },
  },
  [TOPIC]: { id: TOPIC },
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
    Game: { getFormEx: (id: number) => forms[id] ?? null },
    ObjectReference: { from: (form: Held | null) => (form && form.say ? form : null) },
    Topic: { from: (form: Held | null) => (form && !form.say ? form : null) },
    Actor: { from: () => null },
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
    lookupListener: () => anything,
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

test("a line a reference made in play here speaks stays here: such a reference names nothing on another game", () => {
  const { sent, fire } = game();
  said.length = 0;
  fire("topicInfo", { speakerId: 0xff000123, topicInfo: INFO, topic: TOPIC });
  fire("update", {});
  assert.equal(sent.filter((s) => s.message && s.message.t === 54).length, 0);
  assert.equal(said.filter((line) => line.includes("ff000123") && line.includes("not sent")).length, 1);
});
