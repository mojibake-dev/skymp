// An NPC's AI variables through the service's own path (src/services/services/scriptCallService.ts: the scriptCalls
// handler queues a record row by its family, the generated table's "ai" for Actor.SetActorValue). The simulator's
// web script sets Variable03 to 5 on Arvel at its destroyed stage; the call is queued for the server under the
// variable, a later value of the same variable replaces it in the queue, and an actor value that is no AI variable,
// or a call on this seat's own player, is never queued. The platform module is a stand-in loaded under its name, as
// answeredTurn.test.ts loads it.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { ScriptCallService as ScriptCallServiceClass } from '../src/services/services/scriptCallService';

const ARVEL = 0x39655;

// every property of the stand-in a function that returns the stand-in, so module-level reads load and a call made
// through it does nothing
const anything: any = new Proxy(
  function () {
    return anything;
  },
  {
    get: (_t, k) =>
      k === 'then' ? undefined : k === Symbol.toPrimitive ? () => 0 : anything,
    apply: () => anything,
    construct: () => anything,
  },
);

const platform = new Proxy(
  { storage: {} },
  { get: (t, k) => (k in t ? (t as any)[k] : anything) },
);
const Module = require('module');
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ['skyrimPlatform', '@skyrim-platform/skyrim-platform'];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request)
    ? 'skyrimPlatform'
    : resolve.call(this, request, ...rest);
};
require.cache['skyrimPlatform'] = {
  id: 'skyrimPlatform',
  filename: 'skyrimPlatform',
  loaded: true,
  exports: platform,
} as any;
const { ScriptCallService } =
  require('../src/services/services/scriptCallService') as {
    ScriptCallService: typeof ScriptCallServiceClass;
  };

const seat = () => {
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  const listeners: Record<string, unknown> = {
    ScriptStateService: {
      noteCall: () => {},
      viewOf: () => undefined,
      afterHosting: () => {},
    },
  };
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => {
      (handlers[name] ??= []).push(fn);
    },
    once: () => {},
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: (cls: { name: string }) => listeners[cls.name],
  };
  const calls: any = new ScriptCallService(anything, controller);
  const raise = (name: string, e?: unknown) =>
    (handlers[name] ?? []).forEach((fn) => fn(e));
  // what is queued for the next send, each call's value as it was set
  const queued = () =>
    calls.outgoing
      .filter((o: any) => !o.dropped)
      .map((o: any) => [o.call.self, ...o.call.args]);
  return { raise, queued };
};

const setAV = (self: number, name: string, value: number) => ({
  cls: 'Actor',
  fn: 'SetActorValue',
  kind: 'state',
  self,
  args: [name, value],
  caller: 'MS13WebDestructibleSCRIPT',
  handler: 'OnDestructionStageChanged',
  callerSelf: 0x1fc43,
  latent: false,
  stackId: 1,
});

test("a simulator's SetActorValue on an AI variable is queued as its record row, the variable's last value winning", () => {
  const { raise, queued } = seat();
  raise('scriptCalls', { calls: [setAV(ARVEL, 'Variable03', 1)] });
  raise('scriptCalls', { calls: [setAV(ARVEL, 'Variable03', 5)] });
  raise('scriptCalls', { calls: [setAV(ARVEL, 'variable01', 1)] });
  assert.deepEqual(queued(), [
    [ARVEL, 'Variable03', 5],
    [ARVEL, 'variable01', 1],
  ]);
});

test("an actor value that is no AI variable, and a call on the seat's own player, are never queued", () => {
  const { raise, queued } = seat();
  raise('scriptCalls', {
    calls: [
      setAV(ARVEL, 'Aggression', 0),
      setAV(ARVEL, 'Health', 50),
      setAV(0x14, 'Variable03', 5),
    ],
  });
  assert.deepEqual(queued(), []);
});
