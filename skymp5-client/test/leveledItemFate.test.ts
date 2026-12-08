// The fate service's late path for a placed leveled item (ADR-049): an ActorFate entry for a reference that is no actor
// (Dustman's Cairn's helmet 0x5b27d, XLIB LItemArmorHelmetAny) is held in the platform's table like an actor's, and at
// the next update the platform's applyLeveledItemFate swaps the reference's base to the server's roll; the actor
// re-roll is never asked for it. The platform module is a stand-in loaded under its name.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { ActorFateService as ActorFateServiceClass } from '../src/services/services/actorFateService';

// the helmet and two bases its list rolls: HideHelmet and IronHelmet (Skyrim.esm)
const HELMET = 0x5b27d;
const HIDE_HELMET = 0x13913;
const IRON_HELMET = 0x12e4d;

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
  exports: anything,
} as any;
const { ActorFateService } = require('../src/services/services/actorFateService') as {
  ActorFateService: typeof ActorFateServiceClass;
};

// one seat whose engine holds the references in `actors` as loaded actors and every other id as a placed reference
// that is no actor; what the service asked of the platform, in order
const seat = (actors: number[] = []) => {
  const calls: unknown[][] = [];
  const handlers: Record<string, (e: unknown) => void> = {};
  const onUpdate: Array<() => void> = [];
  let onceUpdate: Array<() => void> = [];
  const onAttach: Array<(e: unknown) => void> = [];
  // whether the engine holds the references (false: getFormEx finds none)
  let held = true;
  const sp: any = new Proxy(
    {
      settings: { 'skymp5-client': {} },
      setActorFateEnabled: () => {},
      setActorFate: (refrId: number, baseId: number, worn: number[], inv: number[]) => {
        calls.push(['setActorFate', refrId, baseId, worn, inv]);
        return true;
      },
      rerollActor: (refrId: number) => {
        calls.push(['rerollActor', refrId]);
        return true;
      },
      applyLeveledItemFate: (refrId: number) => {
        calls.push(['applyLeveledItemFate', refrId]);
        return true;
      },
      Game: { getFormEx: (id: number) => (held ? { getFormID: () => id } : null) },
      Actor: {
        from: (refr: { getFormID(): number } | null) =>
          refr && actors.includes(refr.getFormID()) ? { is3DLoaded: () => true } : null,
      },
    },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  const controller: any = {
    on: (name: string, fn: (e?: unknown) => void) => {
      if (name === 'update') {
        onUpdate.push(fn);
      }
      if (name === 'cellAttach') {
        onAttach.push(fn);
      }
    },
    once: (name: string, fn: () => void) => {
      if (name === 'update') {
        onceUpdate.push(fn);
      }
    },
    emitter: {
      on: (name: string, fn: (e: unknown) => void) => {
        handlers[name] = fn;
      },
      emit: () => {},
    },
    lookupListener: () => anything,
  };
  new ActorFateService(sp, controller);
  const fate = (refrId: number, baseId: number) =>
    handlers['actorFateMessage']({
      message: { t: 51, fates: [{ refrId, baseId, level: 1, worn: [], inv: [] }] },
    });
  const update = () => {
    const once = onceUpdate;
    onceUpdate = [];
    once.forEach((fn) => fn());
    onUpdate.forEach((fn) => fn());
  };
  const named = (name: string) => calls.filter((c) => c[0] === name);
  // the engine attaches `id` (the cell's attach of the reference)
  const attach = (id: number) => onAttach.forEach((fn) => fn({ refr: { getFormID: () => id } }));
  const hold = (on: boolean) => {
    held = on;
  };
  return { calls, fate, update, named, attach, hold };
};

test("a placed leveled item's fate is held in the table and applied at the next update by applyLeveledItemFate, never the actor re-roll", () => {
  const { calls, fate, update, named } = seat();
  fate(HELMET, HIDE_HELMET);
  // the table write is the handler's own, before any update
  assert.deepEqual(calls, [['setActorFate', HELMET, HIDE_HELMET, [], []]]);
  update();
  assert.deepEqual(named('applyLeveledItemFate'), [['applyLeveledItemFate', HELMET]]);
  assert.deepEqual(named('rerollActor'), []);
});

test("the same roll of a placed leveled item applies once; a new roll of it (its reset's) applies again", () => {
  const { fate, update, named } = seat();
  fate(HELMET, HIDE_HELMET);
  update();
  fate(HELMET, HIDE_HELMET);
  update();
  update();
  assert.deepEqual(named('applyLeveledItemFate'), [['applyLeveledItemFate', HELMET]]);
  fate(HELMET, IRON_HELMET);
  update();
  assert.deepEqual(named('applyLeveledItemFate'), [
    ['applyLeveledItemFate', HELMET],
    ['applyLeveledItemFate', HELMET],
  ]);
  assert.deepEqual(named('rerollActor'), []);
});

test("an actor's fate still takes the actor's late path, rerollActor once its 3D is loaded, never applyLeveledItemFate", () => {
  // Bleak Falls Temple's campfire bandit (NpcFateTest's), a loaded actor here
  const BANDIT = 0x39fe2;
  const { fate, update, named } = seat([BANDIT]);
  fate(BANDIT, 0x39fe3);
  update();
  assert.deepEqual(named('rerollActor'), [['rerollActor', BANDIT]]);
  assert.deepEqual(named('applyLeveledItemFate'), []);
});

test("a placed leveled item's fate for a reference the engine does not hold yet waits, and is applied when it attaches", () => {
  const { fate, update, named, attach, hold } = seat();
  hold(false);
  fate(HELMET, HIDE_HELMET);
  update();
  assert.deepEqual(named('applyLeveledItemFate'), []);
  hold(true);
  attach(HELMET);
  assert.deepEqual(named('applyLeveledItemFate'), [['applyLeveledItemFate', HELMET]]);
  assert.deepEqual(named('rerollActor'), []);
});
