// The package a simulator reports for its NPC (ADR-063, R2): the one its engine runs, read from the platform's
// game-thread snapshot (currentPackage), so a package already running when this game took the actor is named at the
// first report, with no packageStart since. Whiterun's gate guard 0xdc9e4 waiting on his force-greet
// (WhiterunGateGuardForcegreet 0xd198b) when the host's game takes him: a guest's force-greet claim waits on that
// report. A platform with no answer for the actor leaves the report to the package events, as before. The platform
// module is a stand-in loaded under its name, as sitStateReport.test.ts loads it.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { HostedStateService as HostedStateServiceClass } from '../src/services/services/hostedStateService';

const GUARD = 0xdc9e4;
const FORCE_GREET = 0xd198b;
const SIT = 0xd198a;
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

// currentPackage: the platform's read for the guard, or absent for a platform without the export
const host = (currentPackage?: (id: number) => number | undefined) => {
  const handlers: Record<string, Array<(e?: unknown) => void>> = {};
  const sent: Array<{ message: any; reliability: string }> = [];
  const listeners: Record<string, unknown> = {
    HostService: standIn({
      isStreamEnabled: () => true,
      hostedActorRemoteIds: () => [GUARD],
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
  const guard = standIn({
    getFormID: () => GUARD,
    isDead: () => false,
    getActorValuePercentage: () => 1,
    getCombatTarget: () => null,
    getSitState: () => 0,
  });
  const own: Record<string, unknown> = {
    Actor: { from: () => guard },
    Game: standIn({ getFormEx: () => guard }),
    hostedGaze: () => undefined,
    hostedEffects: undefined,
    hooks: standIn({}),
  };
  own.currentPackage = currentPackage;
  const sp: any = standIn(own);
  new HostedStateService(sp, controller);
  const raise = (name: string, e?: unknown) => (handlers[name] ?? []).forEach((fn) => fn(e));
  const states = () => sent.filter((s) => s.message.t === HOSTED_ACTOR_STATE);
  const packageEvent = (pkg: number) => ({ actor: guard, package: { getFormID: () => pkg } });
  return { raise, states, packageEvent };
};

test("the gate guard's first report names the force-greet his engine runs, with no package event since this game took him", () => {
  const h = host((id) => (id === GUARD ? FORCE_GREET : undefined));
  h.raise('update');
  assert.strictEqual(h.states().length, 1);
  assert.strictEqual(h.states()[0].message.package, FORCE_GREET);
});

test("a package event does not override the engine's running package as the platform reads it", () => {
  const h = host((id) => (id === GUARD ? FORCE_GREET : undefined));
  h.raise('packageStart', h.packageEvent(SIT));
  h.raise('update');
  assert.strictEqual(h.states()[0].message.package, FORCE_GREET);
});

test('a platform with no answer for the actor leaves the report to the package events', () => {
  const none = host(() => undefined);
  none.raise('packageStart', none.packageEvent(SIT));
  none.raise('update');
  assert.strictEqual(none.states()[0].message.package, SIT);
  const older = host(undefined);
  older.raise('packageStart', older.packageEvent(SIT));
  older.raise('update');
  assert.strictEqual(older.states()[0].message.package, SIT);
});
