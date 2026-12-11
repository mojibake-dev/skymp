// An actor claim's send (src/services/services/networkingService.ts): a claim names its actor by the server's index of
// it. The crime's witness a game claims has often just left its view (its player stepped through the door the witness
// walks to, and the server stopped showing it the street), so a claim or a release for a game-file actor goes out by
// the index the server last gave that actor here; any other message for a form out of view is dropped as before. The
// platform module is a stand-in loaded under its name; the world model, the remembered indices and the sent messages
// are this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { NetworkingService as ServiceClass } from "../src/services/services/networkingService";
import type { RemoteServer as RemoteServerClass } from "../src/services/services/remoteServer";

const GUARD = 0xdc9e5;
const FAR_GUARD = 0x4150a;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const platform: any = new Proxy({ storage: {}, settings: { "skymp5-client": {} }, once: () => anything, on: () => anything, printConsole: () => {} }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { NetworkingService } = require("../src/services/services/networkingService") as { NetworkingService: typeof ServiceClass };
const { RemoteServer } = require("../src/services/services/remoteServer") as { RemoteServer: typeof RemoteServerClass };
const { MsgType } = require("../src/messages");
const { IdManager } = require("../src/lib/idManager");
require("../src/services/messages/createActorMessage");

// one service on a seat whose world model holds no form: the guard left its view; the server last gave him index 57
const seat = () => {
  const heard: Record<string, (e: unknown) => void> = {};
  const sent: any[] = [];
  const remote = {
    getWorldModel: () => ({ forms: [], playerCharacterFormIdx: -1 }),
    lastServerIdx: (refrId: number) => (refrId === GUARD ? 57 : undefined),
  };
  const controller: any = {
    on: () => undefined,
    emitter: { on: (name: string, cb: (e: unknown) => void) => (heard[name] = cb), emit: () => undefined },
    lookupListener: () => remote,
  };
  const sp: any = { mpClientPlugin: { send: (json: string) => sent.push(JSON.parse(json)) } };
  new NetworkingService(sp, controller);
  const send = (message: any) => heard["sendMessageWithRefrId"]({ message, reliability: "reliable" });
  return { sent, send };
};

test("a crime witness's claim and its release go out by the index the server last gave the guard after he left this game's view; one for an actor the server never showed this game goes nowhere, and another message for a form out of view is dropped as before", () => {
  const s = seat();
  s.send({ t: MsgType.ActorClaim, claim: true, purpose: 4, _refrId: GUARD });
  s.send({ t: MsgType.ActorClaim, claim: true, purpose: 4, _refrId: FAR_GUARD });
  s.send({ t: MsgType.Activate, data: { caster: 0x14, target: GUARD }, _refrId: GUARD });
  s.send({ t: MsgType.ActorClaim, claim: false, purpose: 4, _refrId: GUARD });
  assert.deepEqual(s.sent, [
    { t: MsgType.ActorClaim, claim: true, purpose: 4, idx: 57 },
    { t: MsgType.ActorClaim, claim: false, purpose: 4, idx: 57 },
  ]);
});

test("RemoteServer keeps the index the server gave a game-file actor past its view's end, never a server-made one's, and forgets them at a new connection", () => {
  const controller: any = new Proxy({
    on: () => {},
    once: () => {},
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: () => anything,
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  platform.storage["worldModel"] = { forms: [], playerCharacterFormIdx: -1, playerCharacterRefrId: 0 };
  platform.storage["idManager"] = new IdManager();
  const remote: any = new RemoteServer(platform, controller);
  remote.skipFormViewCreation = () => false;
  const create = (refrId: number, idx: number) => remote.onCreateActorMessage({
    message: { t: MsgType.CreateActor, idx, refrId, baseId: 0xd8f09, baseRecordType: "NPC_", isMe: false, transform: { pos: [17752, -10389, -4552], rot: [0, 0, 0], worldOrCell: 0x3c }, customPropsJsonDumps: [] },
  });
  create(GUARD, 57);
  create(0xff000c4f, 58);
  assert.equal(remote.lastServerIdx(GUARD), 57);
  // the street's view ends here: the guard's model goes, his index stays
  remote.onDestroyActorMessage({ message: { t: MsgType.DestroyActor, idx: 57 } });
  assert.equal(remote.getWorldModel().forms.findIndex((f: any) => f && f.refrId === GUARD), -1);
  assert.equal(remote.lastServerIdx(GUARD), 57);
  assert.equal(remote.lastServerIdx(0xff000c4f), undefined);
  remote.handleConnectionAccepted();
  assert.equal(remote.lastServerIdx(GUARD), undefined);
});
