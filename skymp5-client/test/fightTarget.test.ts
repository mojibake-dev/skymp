// The fight's target owns the fight (ADR-063), through PuppetService's and CrimeWitnessService's own paths
// (src/services/services/puppetService.ts, crimeWitnessService.ts): a guard another game runs, whose host's state
// names this seat's player his combat target, is asked for as a crime's witness (ActorClaim purpose 4) and never
// fights as a puppet here; once this game runs him, its engine takes up the fight his host's engine had. The platform
// module is a stand-in loaded under its name, as in test/promotePlacement.test.ts; the guard, the host's states and the
// grant are this file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { PuppetService as PuppetServiceClass } from "../src/services/services/puppetService";
import type { CrimeWitnessService as CrimeWitnessServiceClass } from "../src/services/services/crimeWitnessService";

// a Whiterun guard (ACHR 0x3707c), this seat's player by its server id, the other seat's player, and the guard's
// index in this seat's world model
const GUARD = 0x3707c;
const ME = 0xff000001;
const OTHER = 0xff000000;
const IDX = 7;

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
const withRest = (o: object) => new Proxy(o, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

// the guard's engine state here: his combat starts (every target asked), whether he fights, and whether he died
const started: unknown[] = [];
let guardFights = false;
let guardDead = false;
const guard = withRest({
  getFormID: () => GUARD,
  getBaseObject: () => ({ getFormID: () => 0x1a69d }),
  is3DLoaded: () => true,
  isDead: () => guardDead,
  isInCombat: () => guardFights,
  getPositionX: () => 25100,
  getPositionY: () => -4170,
  getPositionZ: () => -2980,
  getSitState: () => 0,
  getSleepState: () => 0,
  getFurnitureReference: () => null,
  getLinkedRef: () => null,
  getCurrentScene: () => null,
  getCombatTarget: () => null,
  getWorldSpace: () => null,
  getParentCell: () => ({ getFormID: () => 0x1a275, isInterior: () => false, isAttached: () => true }),
  startCombat: (target: unknown) => started.push(target),
});
const player = withRest({ getFormID: () => 0x14 });

const platform = withRest({
  Game: { getFormEx: (id: number) => (id === GUARD ? guard : null), getCurrentCrosshairRef: () => null },
  Actor: { from: (f: unknown) => f ?? null },
  Ui: { isMenuOpen: () => false },
  printConsole: () => {},
});
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { PuppetService } = require("../src/services/services/puppetService") as { PuppetService: typeof PuppetServiceClass };
const { CrimeWitnessService } = require("../src/services/services/crimeWitnessService") as {
  CrimeWitnessService: typeof CrimeWitnessServiceClass;
};

const realNow = Date.now;
let clock = 1_000_000;

// one seat: its PuppetService and CrimeWitnessService, the guard a puppet another game hosts; `grant` makes this
// game his host, `state` is his host's relayed state naming `target` (its pass asked at once unless `asked` is
// false), `pass` is the guard's reconcile, `update` one frame of both services, `alone` says no other game hosts him
const seat = () => {
  started.length = 0;
  guardFights = false;
  guardDead = false;
  const puppets = new Set([GUARD]);
  const word = { mine: false, others: true };
  const sent: any[] = [];
  const once: Array<() => void> = [];
  const puppetOn: Record<string, (e: unknown) => void> = {};
  const puppetHeard: Record<string, (e: unknown) => void> = {};
  const witnessOn: Record<string, (e: unknown) => void> = {};
  const sp: any = withRest({
    settings: { "skymp5-client": {} },
    storage: {},
    Game: { getFormEx: (id: number) => (id === GUARD ? guard : null), getPlayer: () => player },
    ObjectReference: { from: (f: unknown) => f ?? null },
    Actor: { from: (f: any) => (f && f.getSitState ? f : null) },
    isPuppet: (id: number) => puppets.has(id),
    setPuppet: (id: number, on: boolean) => {
      if (on) {
        puppets.add(id);
      } else {
        puppets.delete(id);
      }
      return true;
    },
    getHighProcessActors: () => [GUARD],
    getPackageDestinationCells: () => [],
    holdsInterruptPackage: () => false,
    takeCrimeWitnesses: () => ({ claim: [], holding: [] }),
  });
  const host = withRest({
    isMineLocal: () => word.mine,
    isOthersLocal: () => !word.mine && word.others,
    cellAttachedFor: () => true,
    hostsCell: () => word.mine,
    markHosted: () => {},
  });
  const props = withRest({ bodyOwnedElsewhere: () => false });
  const remote = withRest({
    getMyRemoteRefrId: () => ME,
    getIdManager: () => ({ getId: (idx: number) => (idx === IDX ? 0 : -1) }),
    getWorldModel: () => ({ forms: [{ refrId: GUARD, baseId: 0x1a69d }] }),
  });
  const witnessController: any = {
    on: (name: string, cb: (e: unknown) => void) => (witnessOn[name] = cb),
    emitter: {
      on: () => {},
      emit: (name: string, e: any) => (name === "sendMessageWithRefrId" ? sent.push(e.message) : undefined),
    },
    lookupListener: () => anything,
  };
  const witnesses = new CrimeWitnessService(sp, witnessController);
  const listeners: Record<string, unknown> = { HostService: host, PropService: props, RemoteServer: remote, CrimeWitnessService: witnesses };
  const controller: any = {
    on: (name: string, cb: (e: unknown) => void) => (puppetOn[name] = cb),
    once: (_name: string, cb: () => void) => once.push(cb),
    emitter: { on: (name: string, cb: (e: unknown) => void) => (puppetHeard[name] = cb), emit: () => {} },
    lookupListener: (cls: { name: string }) => listeners[cls.name] ?? anything,
  };
  const puppetService = new PuppetService(sp, controller) as any;
  const state = (target: number, asked = true) => {
    puppetHeard["hostedActorStateMessage"]({ message: { idx: IDX, combatTarget: target } });
    const passes = once.splice(0);
    if (asked) {
      passes.forEach((cb) => cb());
    }
  };
  const update = () => {
    clock += 300;
    puppetOn["update"](undefined);
    witnessOn["update"](undefined);
  };
  const grant = () => {
    word.mine = true;
  };
  const alone = (yes: boolean) => {
    word.others = !yes;
  };
  return { state, update, grant, alone, pass: () => puppetService.reconcile(GUARD), sent, puppets, puppetService, puppetOn, puppetHeard };
};

test("a guard another game runs, whose host names this seat's player his target, is asked for as a crime's witness and starts no combat on his puppet here", () => {
  Date.now = () => clock;
  try {
    const s = seat();
    s.update();
    s.state(ME);
    s.pass();
    s.update();
    assert.deepEqual(started, [], "no combat started on the puppet");
    assert.deepEqual(
      s.sent.map((m) => [m.claim, m.purpose, m._refrId]),
      [[true, 4, GUARD]],
    );
    // every later pass while he fights this player asks nothing new
    s.pass();
    s.update();
    assert.equal(s.sent.length, 1);
    assert.deepEqual(started, []);
  } finally {
    Date.now = realNow;
  }
});

test("a guard whose host names another player his target, or nobody, is neither asked for nor fought here", () => {
  Date.now = () => clock;
  try {
    const s = seat();
    s.update();
    s.state(OTHER);
    s.pass();
    s.update();
    s.state(0);
    s.pass();
    s.update();
    assert.equal(s.sent.length, 0);
    assert.equal(started.length, 0);
    // he turns on this seat's player: asked for then
    s.state(ME);
    s.pass();
    s.update();
    assert.deepEqual(
      s.sent.map((m) => [m.claim, m.purpose, m._refrId]),
      [[true, 4, GUARD]],
    );
    assert.deepEqual(started, []);
  } finally {
    Date.now = realNow;
  }
});

test("the guard granted to this game takes up his host's fight on this seat's player under its own engine, once the promote has landed", () => {
  Date.now = () => clock;
  try {
    const s = seat();
    s.update();
    s.state(ME);
    // the grant: this game runs him, and the pass promotes his puppet
    s.grant();
    s.pass();
    assert.equal(s.puppets.has(GUARD), false, "promoted");
    assert.deepEqual(started, [], "no start in the promote's own tick");
    s.update();
    s.pass();
    assert.deepEqual(started, [], "nor in the next");
    s.update();
    s.pass();
    assert.deepEqual(started, [player], "the fight carried two ticks on");
    // once only
    s.update();
    s.pass();
    assert.equal(started.length, 1);
  } finally {
    Date.now = realNow;
  }
});

test("a promote of a guard whose host fought another player, or nobody, starts no combat here", () => {
  Date.now = () => clock;
  try {
    const s = seat();
    s.update();
    s.state(OTHER);
    s.grant();
    s.pass();
    for (let i = 0; i < 4; i++) {
      s.update();
      s.pass();
    }
    assert.deepEqual(started, []);
    // and the claim's quiet rule keeps a claimed guard while his own engine fights here
    const t = seat();
    t.update();
    t.state(ME);
    t.pass();
    t.update();
    t.grant();
    t.pass();
    guardFights = true;
    for (let i = 0; i < 40; i++) {
      t.update();
      t.pass();
    }
    assert.deepEqual(
      t.sent.map((m) => [m.claim, m._refrId]),
      [[true, GUARD]],
    );
    assert.deepEqual(started, [player]);
  } finally {
    Date.now = realNow;
  }
});

test("the server's end of this player's fight with the guard holds a new ask until a fresh state of his host's, or the hold's 1.5 s", () => {
  Date.now = () => clock;
  try {
    const s = seat();
    s.update();
    s.state(ME, false);
    s.puppetHeard["spSnippetMessage"]({ message: { class: "Actor", function: "StopCombatAlarm", selfId: GUARD, arguments: [] } });
    s.pass();
    s.update();
    assert.equal(s.sent.length, 0, "held");
    for (let i = 0; i < 5; i++) {
      s.update();
    }
    s.pass();
    s.update();
    assert.deepEqual(
      s.sent.map((m) => [m.claim, m.purpose, m._refrId]),
      [[true, 4, GUARD]],
    );
    // a fresh state lifts a hold at once
    const t = seat();
    t.update();
    t.state(ME, false);
    t.puppetHeard["spSnippetMessage"]({ message: { class: "Actor", function: "StopCombatAlarm", selfId: GUARD, arguments: [] } });
    t.state(OTHER, false);
    t.state(ME);
    t.update();
    assert.equal(t.sent.length, 1);
    assert.deepEqual(started, []);
  } finally {
    Date.now = realNow;
  }
});

test("a guard no other game's state reaches is not asked for, and his last relayed target is forgotten until his next host names one", () => {
  Date.now = () => clock;
  try {
    const s = seat();
    s.update();
    s.state(ME, false);
    s.alone(true);
    s.pass();
    s.alone(false);
    s.pass();
    s.update();
    assert.equal(s.sent.length, 0);
    // a create word forgets his host's target the same way
    s.state(ME, false);
    s.puppetHeard["createActorMessage"]({ message: { refrId: GUARD } });
    s.pass();
    s.update();
    assert.equal(s.sent.length, 0);
    // a form that is gone here is forgotten whole
    s.puppetService.reconcile(0x1234);
    assert.deepEqual(started, []);
  } finally {
    Date.now = realNow;
  }
});

test("a puppet drafted into combat here is demoted again, and an actor this game runs is left to its fight", () => {
  Date.now = () => clock;
  try {
    const s = seat();
    let demoted = 0;
    const setPuppet = s.puppetService.sp.setPuppet;
    s.puppetService.sp.setPuppet = (id: number, on: boolean) => {
      demoted += id === GUARD && on ? 1 : 0;
      return setPuppet(id, on);
    };
    // this game runs him: his combat is his engine's
    s.puppets.delete(GUARD);
    s.puppetOn["combatState"]({ actor: guard, isCombat: true, isSearching: false });
    assert.equal(demoted, 0);
    // a puppet: a combat's end, or an event naming no actor, changes nothing; a combat's start is undone
    s.puppets.add(GUARD);
    s.puppetOn["combatState"]({ actor: guard, isCombat: false, isSearching: false });
    s.puppetOn["combatState"]({ actor: null, isCombat: true, isSearching: false });
    assert.equal(demoted, 0);
    s.puppetOn["combatState"]({ actor: guard, isCombat: true, isSearching: false });
    assert.equal(demoted, 1);
    assert.deepEqual(started, []);
  } finally {
    Date.now = realNow;
  }
});

test("a guard that dies before the carried fight lands is started on by nobody", () => {
  Date.now = () => clock;
  try {
    const s = seat();
    s.update();
    s.state(ME);
    s.grant();
    s.pass();
    guardDead = true;
    for (let i = 0; i < 3; i++) {
      s.update();
      s.pass();
    }
    assert.deepEqual(started, []);
  } finally {
    Date.now = realNow;
  }
});
