// The sit state a simulator reports for its NPC through the services' own path (ADR-063): HostedStateService reads
// it into each hosted state report and sends a change reliable, and an NPC's ActionActivate, which starts a
// furniture exit, has ActionSyncService ask the next update to read and send at once rather than at the next poll.
// Arvel 0x39655 in his web on the host's engine: seated (3), then his fall (4), then standing (0). The platform
// module is a stand-in loaded under its name, as aiVariablesRow.test.ts loads it.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { HostedStateService as HostedStateServiceClass } from '../src/services/services/hostedStateService';
import type { ActionSyncService as ActionSyncServiceClass } from '../src/services/services/actionSyncService';

const ARVEL = 0x39655;
const HOSTED_ACTOR_STATE = 53;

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
const { ActionSyncService } =
  require('../src/services/services/actionSyncService') as { ActionSyncService: typeof ActionSyncServiceClass };

const host = () => {
  let sit = 3;
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  const sent: Array<{ message: any; reliability: string }> = [];
  const listeners: Record<string, unknown> = {
    HostService: standIn({
      isStreamEnabled: () => true,
      hostedActorRemoteIds: () => [ARVEL],
      isStreamedHere: () => false,
    }),
    LeadClaimService: standIn({ onPackage: () => {} }),
    // the world's players this engine detects: none here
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
  const arvel = standIn({
    getFormID: () => ARVEL,
    isDead: () => false,
    getActorValuePercentage: () => 1,
    getCombatTarget: () => null,
    getSitState: () => sit,
  });
  const sp: any = standIn({
    Actor: { from: () => arvel },
    Game: standIn({ getFormEx: () => arvel }),
    hostedGaze: () => undefined,
    hostedEffects: undefined,
    hooks: standIn({}),
  });
  listeners.HostedStateService = new HostedStateService(sp, controller);
  new ActionSyncService(sp, controller);
  const raise = (name: string, e?: unknown) => (handlers[name] ?? []).forEach((fn) => fn(e));
  const states = () => sent.filter((s) => s.message.t === HOSTED_ACTOR_STATE);
  const act = (action: number) =>
    raise('actionPerformed', {
      actorId: ARVEL,
      action,
      idle: 0x4a592,
      eventName: 'IdleWebExit',
      type: 2,
      variables: { booleans: new ArrayBuffer(0), floats: new ArrayBuffer(0), integers: new ArrayBuffer(0) },
    });
  return { raise, states, act, setSit: (s: number) => (sit = s) };
};

test("a hosted NPC's sit state rides its report, and its fall is sent at the ActionActivate's next update", () => {
  const h = host();
  h.raise('update');
  assert.strictEqual(h.states().length, 1);
  assert.strictEqual(h.states()[0].message.sitState, 3);
  // the fall starts: within the poll's half second nothing is read without the action
  h.setSit(4);
  h.raise('update');
  assert.strictEqual(h.states().length, 1);
  // another action asks nothing
  h.act(0x13005);
  h.raise('update');
  assert.strictEqual(h.states().length, 1);
  // ActionActivate, the furniture exit's: the next update reads and sends the fall, reliable
  h.act(0x13009);
  h.raise('update');
  assert.strictEqual(h.states().length, 2);
  assert.strictEqual(h.states()[1].message.sitState, 4);
  assert.strictEqual(h.states()[1].reliability, 'reliable');
  assert.strictEqual(h.states()[1].message._refrId, ARVEL);
});

test('an unchanged sit state sends no report of its own', () => {
  const h = host();
  h.raise('update');
  h.act(0x13009);
  h.raise('update');
  assert.strictEqual(h.states().length, 1);
});
