// A game's load can leave an engine actor bare: its inventory first initialized inside the load, its own default
// outfit held tagged and none of it worn, since the load's biped pass did not run the engine's outfit equipper for it;
// a fate's redress dresses it later, and an actor whose record this game is not served gets none. So at each load's
// end (the engine's loadGame event) the fate service asks the platform once to wear every such actor's own outfit
// (wearOwnOutfits), whatever the npcFate switch says, and a platform without the export is said once and never
// thrown on. The platform module is a stand-in loaded under its name.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { ActorFateService as ActorFateServiceClass } from '../src/services/services/actorFateService';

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

// one seat: the settings' npcFate, whether its platform carries wearOwnOutfits; what the service asked of it, and
// the engine's load's end fired at will
const seat = (npcFate: boolean | undefined, withExport: boolean) => {
  const asked: string[] = [];
  const own: Record<string, unknown> = {
    settings: { 'skymp5-client': npcFate === undefined ? {} : { npcFate } },
    setActorFateEnabled: () => {},
  };
  if (withExport) {
    own.wearOwnOutfits = () => {
      asked.push('wearOwnOutfits');
      return true;
    };
  }
  // a platform without the export answers no function for its name (the stand-in answers one for any other)
  const sp: any = new Proxy(own, {
    get: (t, k) => (k in t ? (t as any)[k] : k === 'wearOwnOutfits' ? undefined : anything),
  });
  const loadGame: Array<() => void> = [];
  const controller: any = {
    on: (name: string, fn: () => void) => {
      if (name === 'loadGame') {
        loadGame.push(fn);
      }
    },
    once: () => {},
    emitter: { on: () => {}, emit: () => {} },
    lookupListener: () => anything,
  };
  new ActorFateService(sp, controller);
  const load = () => loadGame.forEach((fn) => fn());
  return { asked, load, heard: () => loadGame.length };
};

test("each game's load's end asks the platform once to wear the own outfit of every actor the load left bare", () => {
  const { asked, load } = seat(undefined, true);
  assert.deepEqual(asked, [], 'nothing is asked before a load ends');
  load();
  assert.deepEqual(asked, ['wearOwnOutfits']);
  // a relaunch's or a second login's load: asked again, once
  load();
  assert.deepEqual(asked, ['wearOwnOutfits', 'wearOwnOutfits']);
});

test("the own outfit's wear is asked with npcFate off too: the outfit is the actor's own, no fate's", () => {
  const { asked, load } = seat(false, true);
  load();
  assert.deepEqual(asked, ['wearOwnOutfits']);
});

test("a platform without wearOwnOutfits (an older dist) is never thrown on at a load's end", () => {
  const { asked, load, heard } = seat(undefined, false);
  assert.equal(heard(), 1, "the fate service hears the engine's load's end");
  assert.doesNotThrow(() => load());
  assert.doesNotThrow(() => load());
  assert.deepEqual(asked, []);
});
