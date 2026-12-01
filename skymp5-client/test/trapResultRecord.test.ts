// TrapResultService's two new duties (src/services/services/trapResultService.ts), through its own message handler,
// update and notes. A served record is the record as it stands: a copy this game saw spent, back in range after its
// owner's reset, is cleared and its destroyed flag lifted. And an owner's write, this game's own or a relayed one,
// lowers what the game knows of the reference, so its next rise is reported again and a rise still waiting follows the
// write. The platform module is a stand-in loaded under its name; the reference is this file's.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { TrapResultService as TrapResultServiceClass } from '../src/services/services/trapResultService';

const VEIN = 0x10d4c0;

// this file's clock: the service reads Date.now for its waits
let now = 1_000_000;
Date.now = () => now;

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

// the references this game holds, by form id: each a copy with its stage and its flag, and what was called on it
interface Copy {
  stage: number;
  destroyed: boolean;
  calls: unknown[];
}
const copies = new Map<number, Copy>();
const refOf = (copy: Copy) => ({
  getCurrentDestructionStage: () => copy.stage,
  is3DLoaded: () => true,
  damageObject: async (points: number) => {
    copy.calls.push(['damage', points]);
    copy.stage += 1;
  },
  clearDestruction: () => {
    copy.calls.push('clear');
    copy.stage = 0;
  },
  setDestroyed: (on: boolean) => {
    copy.calls.push(['destroyed', on]);
    copy.destroyed = on;
  },
});

const platform = new Proxy(
  {
    storage: {},
    ObjectReference: { from: (form: unknown) => form ?? null },
    // a scripted reference's role: no trap, its destroyed flag as the engine holds it
    getTrapRole: (formId: number) => {
      const copy = copies.get(formId);
      return copy
        ? {
            family: false,
            playerOnly: false,
            destroyed: copy.destroyed,
            trigger: false,
            exempt: false,
          }
        : null;
    },
  },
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
const { TrapResultService } =
  require('../src/services/services/trapResultService') as {
    TrapResultService: typeof TrapResultServiceClass;
  };

const seat = () => {
  copies.clear();
  const vein: Copy = { stage: 0, destroyed: false, calls: [] };
  copies.set(VEIN, vein);
  const handlers: Record<string, (e: unknown) => void> = {};
  const updates: Array<() => void> = [];
  const once: Array<() => void> = [];
  const hooks: Array<{ enter: (ctx: { selfId: number }) => void }> = [];
  const sent: Array<Record<string, unknown>> = [];
  const blanks: unknown[][] = [];
  const controller: any = {
    on: (name: string, fn: () => void) => {
      if (name === 'update') {
        updates.push(fn);
      }
    },
    once: (name: string, fn: () => void) => {
      if (name === 'update') {
        once.push(fn);
      }
    },
    emitter: {
      on: (name: string, fn: (e: unknown) => void) => {
        handlers[name] = fn;
      },
      emit: (name: string, e: { message: Record<string, unknown> }) => {
        if (name === 'sendMessage') {
          sent.push(e.message);
        }
      },
    },
    lookupListener: () => anything,
  };
  const sp: any = new Proxy(
    {
      hooks: {
        sendPapyrusEvent: {
          add: (handler: { enter: (ctx: { selfId: number }) => void }) => {
            hooks.push(handler);
          },
        },
      },
      Game: {
        getFormEx: (id: number) => {
          const copy = copies.get(id);
          return copy ? refOf(copy) : null;
        },
      },
      setRecordApplying: (id: number, on: boolean) => {
        blanks.push([id, on]);
        return true;
      },
    },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  const service = new TrapResultService(sp, controller);
  const word = (message: Record<string, unknown>) =>
    handlers['destructionStageMessage']({
      message: { t: 78, refr: VEIN, seq: 0, served: false, ...message },
    });
  // one update of the game, then the turns an apply's awaits need
  const update = async () => {
    for (const fn of once.splice(0)) {
      fn();
    }
    for (const fn of updates) {
      fn();
    }
    for (let i = 0; i < 8; i++) {
      await new Promise((r) => setImmediate(r));
    }
  };
  // the engine raises the reference's stage change: the hook hears it
  const stageChanged = () => hooks[0].enter({ selfId: VEIN });
  return { service, vein, word, update, stageChanged, sent, blanks, handlers };
};

test('a served record that lies behind this copy clears its destruction and lifts its destroyed flag', async () => {
  const { vein, word, update, blanks } = seat();
  // the vein is mined out on its owner: the record reaches this game, which climbs its copy and marks it
  word({ stage: 1, destroyed: true });
  await update();
  assert.deepEqual(vein.calls, [
    ['damage', 1],
    ['destroyed', true],
  ]);
  assert.deepEqual([vein.stage, vein.destroyed], [1, true]);
  // this game leaves; the owner resets the vein; this game comes back and is served the record as it stands, with the
  // vein's ref state from the reset's Disable and Enable
  now += 60_000;
  await update();
  vein.calls.length = 0;
  word({
    stage: 0,
    destroyed: false,
    disabled: false,
    deleted: false,
    seq: 4,
    served: true,
  });
  await update();
  assert.deepEqual(vein.calls, ['clear', ['destroyed', false]]);
  assert.deepEqual([vein.stage, vein.destroyed], [0, false]);
  // under the served record's blank, lifted an update later
  await update();
  assert.deepEqual(blanks, [
    [VEIN, true],
    [VEIN, false],
  ]);
  // the same word again finds the copy standing with the record: nothing is called
  vein.calls.length = 0;
  word({
    stage: 0,
    destroyed: false,
    disabled: false,
    deleted: false,
    seq: 4,
    served: true,
  });
  await update();
  assert.deepEqual(vein.calls, []);
});

test('a served record behind this copy in its flag alone lifts the flag and keeps the stage', async () => {
  const { vein, word, update } = seat();
  word({ stage: 1, destroyed: true });
  await update();
  now += 60_000;
  await update();
  vein.calls.length = 0;
  word({ stage: 1, destroyed: false, served: true });
  await update();
  assert.deepEqual(vein.calls, [['destroyed', false]]);
  assert.deepEqual([vein.stage, vein.destroyed], [1, false]);
});

test('a served word with no step, for a reference this game knows nothing of, changes nothing', async () => {
  const { vein, word, update, blanks } = seat();
  word({
    stage: 0,
    destroyed: false,
    disabled: true,
    deleted: false,
    seq: 2,
    served: true,
  });
  await update();
  assert.deepEqual(vein.calls, []);
  assert.deepEqual(blanks, []);
});

test("an owner's write lowers what this game knows, so the reference's next rise is reported again", async () => {
  const { service, vein, update, stageChanged, sent } = seat();
  // this game's engine mines the vein out: the rise is reported once
  vein.stage = 1;
  stageChanged();
  await update();
  stageChanged();
  await update();
  assert.deepEqual(
    sent.map((m) => [m.refr, m.stage, m.destroyed]),
    [[VEIN, 1, false]],
  );
  // its script resets it: the clear is this game's own write
  service.noteWrite(VEIN, 'ClearDestruction', false);
  vein.stage = 0;
  now += 60_000;
  // mined out a second time: the same rise is reported again
  vein.stage = 1;
  stageChanged();
  await update();
  assert.deepEqual(
    sent.map((m) => [m.refr, m.stage, m.destroyed]),
    [
      [VEIN, 1, false],
      [VEIN, 1, false],
    ],
  );
  // a flag set and lifted before the update is no rise to report
  service.noteSetDestroyed(VEIN, true);
  service.noteWrite(VEIN, 'SetDestroyed', false);
  await update();
  assert.equal(sent.length, 2);
  // a write on no reference, or on one that is no game-file reference, is nothing here
  service.noteWrite(0, 'ClearDestruction', false);
  service.noteWrite(0xff000001, 'ClearDestruction', false);
});

test('a rise still waiting here follows a write that came after it', async () => {
  const { service, vein, word, update } = seat();
  // a live record's destroyed flag waits for this copy's own firing; the owner lifts the flag meanwhile
  vein.stage = 1;
  word({ stage: 1, destroyed: true });
  await update();
  assert.deepEqual(vein.calls, []);
  service.noteWrite(VEIN, 'SetDestroyed', false);
  now += 10_000;
  await update();
  assert.deepEqual(vein.calls, []);
  // a record that waits for its reference: the owner's clear and lifted flag leave nothing of it to apply
  copies.delete(VEIN);
  word({ stage: 2, destroyed: true });
  await update();
  service.noteWrite(VEIN, 'ClearDestruction', false);
  service.noteWrite(VEIN, 'SetDestroyed', false);
  copies.set(VEIN, vein);
  vein.stage = 0;
  now += 1_000;
  await update();
  assert.deepEqual(vein.calls, []);
  assert.equal(vein.stage, 0);
  // one the clear leaves a flag of is still applied, at its lowered stage
  copies.delete(VEIN);
  word({ stage: 2, destroyed: true });
  await update();
  service.noteWrite(VEIN, 'ClearDestruction', false);
  copies.set(VEIN, vein);
  now += 1_000;
  await update();
  assert.deepEqual(vein.calls, [['destroyed', true]]);
});

test('the table of what each copy stands at starts over when it is full', async () => {
  const { vein, word, update, handlers } = seat();
  word({ stage: 1, destroyed: true });
  await update();
  now += 60_000;
  await update();
  // 4,096 other references' records fill the table, and one more starts it over
  for (let i = 0; i < 4097; i++) {
    handlers['destructionStageMessage']({
      message: {
        t: 78,
        refr: 0x200000 + i,
        stage: 1,
        destroyed: false,
        served: false,
        seq: 0,
      },
    });
  }
  // the vein's place is gone with the rest: a served word with no step finds nothing to undo
  vein.calls.length = 0;
  word({
    stage: 0,
    destroyed: false,
    disabled: false,
    deleted: false,
    seq: 4,
    served: true,
  });
  await update();
  assert.deepEqual(vein.calls, []);
});
