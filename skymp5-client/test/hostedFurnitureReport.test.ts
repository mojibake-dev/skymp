// The furniture a simulator reports for its NPC (ADR-063, R2): the furniture its engine has the actor occupy and its
// marker, read from the platform's game-thread snapshot (currentFurniture), on every report, a change sent reliable.
// Belethor 0x1a672 leaning at his counter, CounterLeanMarker 0xcab88, marker 0, then standing. The platform module is a
// stand-in loaded under its name, as sitStateReport.test.ts loads it.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { HostedStateService as HostedStateServiceClass } from '../src/services/services/hostedStateService';

const BELETHOR = 0x1a672;
const LEAN = 0xcab88;
const HOSTED_ACTOR_STATE = 53;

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
const standIn = (own: Record<string | symbol, unknown>) =>
  new Proxy(own, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const platform = standIn({ storage: {} });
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
const { HostedStateService } =
  require('../src/services/services/hostedStateService') as { HostedStateService: typeof HostedStateServiceClass };

// currentFurniture: the platform's read of the furniture the actor occupies, [reference, marker]
const host = (currentFurniture: (id: number) => number[] | undefined) => {
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  const sent: Array<{ message: any; reliability: string }> = [];
  const listeners: Record<string, unknown> = {
    HostService: standIn({
      isStreamEnabled: () => true,
      hostedActorRemoteIds: () => [BELETHOR],
      isStreamedHere: () => false,
    }),
    LeadClaimService: standIn({ onPackage: () => {} }),
    RemoteServer: standIn({ getWorldModel: () => ({ playerCharacterFormIdx: -1, forms: [] }) }),
  };
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => {
      (handlers[name] ??= []).push(fn);
    },
    once: () => {},
    emitter: {
      on: () => {},
      emit: (name: string, e: any) => {
        if (name === 'sendMessageWithRefrId') {
          sent.push(e);
        }
      },
    },
    lookupListener: (cls: { name: string }) => listeners[cls.name],
  };
  const belethor = standIn({
    getFormID: () => BELETHOR,
    isDead: () => false,
    getActorValuePercentage: () => 1,
    getCombatTarget: () => null,
    getSitState: () => 3,
  });
  const own: Record<string, unknown> = {
    Actor: { from: () => belethor },
    Game: standIn({ getFormEx: () => belethor }),
    hostedGaze: () => undefined,
    hostedEffects: undefined,
    hooks: standIn({}),
  };
  own.currentFurniture = currentFurniture;
  const sp: any = standIn(own);
  new HostedStateService(sp, controller);
  const raise = (name: string, e?: unknown) => (handlers[name] ?? []).forEach((fn) => fn(e));
  const states = () => sent.filter((s) => s.message.t === HOSTED_ACTOR_STATE);
  return { raise, states };
};


test("a hosted NPC's report names the furniture its engine has it occupy and its marker", () => {
  const h = host((id) => (id === BELETHOR ? [LEAN, 0] : undefined));
  h.raise('update');
  assert.strictEqual(h.states().length, 1);
  assert.strictEqual(h.states()[0].message.furniture, LEAN);
  assert.strictEqual(h.states()[0].message.furnitureMarker, 0);
});

test('a change of the furniture is sent reliable at the next poll, and none names 0 and 0xffffffff', () => {
  let read: number[] = [LEAN, 0];
  const h = host((id) => (id === BELETHOR ? read : undefined));
  const realNow = Date.now;
  let now = realNow();
  Date.now = () => now;
  try {
    h.raise('update');
    read = [0, 0xffffffff];
    now += 1000;
    h.raise('update');
  } finally {
    Date.now = realNow;
  }
  assert.strictEqual(h.states().length, 2);
  assert.strictEqual(h.states()[1].message.furniture, 0);
  assert.strictEqual(h.states()[1].message.furnitureMarker, 0xffffffff);
  assert.strictEqual(h.states()[1].reliability, 'reliable');
});

test('a platform with no answer for the actor leaves the furniture out of the report', () => {
  const h = host(() => undefined);
  h.raise('update');
  assert.strictEqual(h.states()[0].message.furniture, undefined);
  assert.strictEqual(h.states()[0].message.furnitureMarker, undefined);
});
