// An owner's write to its reference's destruction through the service's own path
// (src/services/services/scriptCallService.ts: the scriptCalls handler queues a record row by its family, the
// generated table's "destruction" for ObjectReference.SetDestroyed and ClearDestruction). An ore vein's script marks it
// destroyed when it is mined out and, at its reset, clears its destruction, lifts the flag and switches it off and on.
// The flag set is handed to the trap result's report and never queued; the clear and the lifted flag are queued for the
// server, each under its own piece, beside the ref state's last word. The platform module is a stand-in loaded under its
// name, as answeredTurn.test.ts loads it.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { ScriptCallService as ScriptCallServiceClass } from '../src/services/services/scriptCallService';

const VEIN = 0x10d4c0;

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
  const told: unknown[][] = [];
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  const listeners: Record<string, unknown> = {
    ScriptStateService: {
      noteCall: () => {},
      viewOf: () => undefined,
      afterHosting: () => {},
    },
    // what the trap result service is told: a flag set to report, a write to follow
    TrapResultService: {
      noteSetDestroyed: (self: number, destroyed: boolean) => {
        told.push(['set', self, destroyed]);
      },
      noteWrite: (self: number, fn: string, on: boolean) => {
        told.push(['write', self, fn, on]);
      },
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
  // what is queued for the next send, each call by its native, its self and its arguments
  const queued = () =>
    calls.outgoing
      .filter((o: any) => !o.dropped)
      .map((o: any) => [o.call.fn, o.call.self, ...o.call.args]);
  return { raise, queued, told };
};

const call = (fn: string, args: unknown[], handler: string, latent = false) => ({
  cls: 'ObjectReference',
  fn,
  kind: 'state',
  self: VEIN,
  args,
  caller: 'MineOreScript',
  handler,
  callerSelf: VEIN,
  latent,
  stackId: 1,
});

test("a spent vein's SetDestroyed(True) goes to the trap result's report and is never queued as a write", () => {
  const { raise, queued, told } = seat();
  raise('scriptCalls', { calls: [call('SetDestroyed', [true], 'giveOre')] });
  assert.deepEqual(queued(), []);
  assert.deepEqual(told, [['set', VEIN, true]]);
});

test("a vein's reset queues its clear, its lifted flag and its last ref state word, none dropping another", () => {
  const { raise, queued, told } = seat();
  raise('scriptCalls', {
    calls: [
      call('ClearDestruction', [], 'OnReset'),
      call('SetDestroyed', [false], 'OnReset'),
      call('Disable', [false], 'OnReset', true),
      call('Enable', [false], 'OnReset', true),
    ],
  });
  assert.deepEqual(queued(), [
    ['ClearDestruction', VEIN],
    ['SetDestroyed', VEIN, false],
    ['Enable', VEIN, false],
  ]);
  // what this game knows of the vein follows each write; the lifted flag is no rise to report
  assert.deepEqual(told, [
    ['write', VEIN, 'ClearDestruction', false],
    ['set', VEIN, false],
    ['write', VEIN, 'SetDestroyed', false],
  ]);
});

test('a second clear in one frame stands for the first, and a flag lifted twice is sent once', () => {
  const { raise, queued } = seat();
  raise('scriptCalls', { calls: [call('ClearDestruction', [], 'OnReset'), call('SetDestroyed', [false], 'OnReset')] });
  raise('scriptCalls', { calls: [call('ClearDestruction', [], 'OnReset'), call('SetDestroyed', [false], 'OnReset')] });
  assert.deepEqual(queued(), [
    ['ClearDestruction', VEIN],
    ['SetDestroyed', VEIN, false],
  ]);
});
