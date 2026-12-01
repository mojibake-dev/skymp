// A script's write to a form nobody owns through the service's own path (src/services/services/scriptCallService.ts:
// the scriptCalls handler queues a record row by its family, the generated table's "world" for Faction.SetAlly,
// SetEnemy and SetReaction and ActorBase.SetEssential). The Chill's trigger makes Winterhold's jail faction the
// player's enemy and the next arrest's line allies them again: each call is queued for the server in the order its
// script made it, and the later of one piece stands for the earlier. The platform module is a stand-in loaded under
// its name, as answeredTurn.test.ts loads it.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { ScriptCallService as ScriptCallServiceClass } from '../src/services/services/scriptCallService';

const JAIL = 0xea8;
const PLAYERS = { formId: 0xdb1, type: 'Faction' };
const THONAR = 0x133ba;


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
  // what is queued for the next send, each call by its native, its self and its arguments
  const queued = () =>
    calls.outgoing
      .filter((o: any) => !o.dropped)
      .map((o: any) => [o.call.fn, o.call.self, ...o.call.args]);
  return { raise, queued };
};

const call = (cls: string, fn: string, self: number, args: unknown[], caller: string, handler: string) => ({
  cls,
  fn,
  kind: 'everyone',
  self,
  args,
  caller,
  handler,
  callerSelf: 0,
  latent: false,
  stackId: 1,
});
const enemy = () => call('Faction', 'SetEnemy', JAIL, [PLAYERS, false, false], 'WinterholdJailTriggerScript', 'OnTriggerEnter');
const ally = () => call('Faction', 'SetAlly', JAIL, [PLAYERS, false, false], 'TIF__00020F99', 'Fragment_0');

test("a faction's relation a script sets is queued for the server, the later of a pair standing for the earlier", () => {
  const { raise, queued } = seat();
  raise('scriptCalls', { calls: [enemy()] });
  raise('scriptCalls', { calls: [call('Faction', 'SetReaction', JAIL, [PLAYERS, 3], 'WinterholdJailTriggerScript', 'OnTriggerEnter')] });
  raise('scriptCalls', { calls: [ally()] });
  // the enemy is moot; the reaction is its own piece and keeps its place ahead of the ally
  assert.deepEqual(queued(), [
    ['SetReaction', JAIL, PLAYERS, 3],
    ['SetAlly', JAIL, PLAYERS, false, false],
  ]);
});

test("an actor base's essential flag is queued, its last value standing", () => {
  const { raise, queued } = seat();
  raise('scriptCalls', { calls: [call('ActorBase', 'SetEssential', THONAR, [true], 'QF_MS02_00040A5E', 'Fragment_47')] });
  raise('scriptCalls', { calls: [call('ActorBase', 'SetEssential', THONAR, [false], 'QF_MS02_00040A5E', 'Fragment_47')] });
  assert.deepEqual(queued(), [['SetEssential', THONAR, false]]);
});

test("a base's protected flag is no row of the record and is never queued", () => {
  const { raise, queued } = seat();
  raise('scriptCalls', { calls: [call('ActorBase', 'SetProtected', THONAR, [true], 'QF_MS02_00040A5E', 'Fragment_47')] });
  assert.deepEqual(queued(), []);
});
