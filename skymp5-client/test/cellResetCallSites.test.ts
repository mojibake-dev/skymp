// The call site of src/sync/cellReset.ts: HostService keeps the hour a grant carries for its cell and hands it to the
// platform's resetCellIfDue once, when the grant's gate opens (after the platform is told the cell is hosted here, so
// the reset objects' scripts run as the owner's). The platform module is a stand-in loaded under its name; the script
// record's service is this file's, and a case opens the gates it was handed as that service's pass does.
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import type { HostService as HostServiceClass } from '../src/services/services/hostService';
import type { HostGrantMessage } from '../src/services/messages/hostGrantMessage';

// Bleak Falls Temple
const TEMPLE = 0x371de;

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
// the message's own module, loaded as the bundle loads it
require('../src/services/messages/hostGrantMessage');
const { HostService } = require('../src/services/services/hostService') as {
  HostService: typeof HostServiceClass;
};

// one seat: what the service told the platform, in order, and the gates the script record's service was handed.
// `native` false is a platform without resetCellIfDue; `answer` is what its resetCellIfDue does (true by default)
const seat = (opts: { native?: boolean; answer?: boolean | 'throw' } = {}) => {
  const calls: unknown[][] = [];
  const handlers: Record<string, (e: unknown) => void> = {};
  const gates: Array<() => void> = [];
  const sp: any = new Proxy(
    {
      storage: {},
      settings: { 'skymp5-client': {} },
      // no cell form: the activation lift and the door links find nothing to walk
      Game: { getFormEx: () => null },
      callNative: (cls: string, fn: string, _self: unknown, ...args: unknown[]) => {
        if (cls === 'TESModPlatform' && fn === 'SetCellHosted') {
          calls.push(['hosted', ...args]);
        }
      },
      resetCellIfDue:
        opts.native === false
          ? undefined
          : (cell: number, hour: number) => {
              calls.push(['reset', cell, hour]);
              if (opts.answer === 'throw') {
                throw new Error('no task interface');
              }
              return opts.answer ?? true;
            },
    },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  // every other service: the script record's hands the gate back to this file, the rest do nothing
  const other: any = new Proxy(
    {
      beforeHosting: (_cell: number, open: () => void) => {
        gates.push(open);
      },
    },
    { get: (t, k) => (k in t ? (t as any)[k] : anything) },
  );
  const controller: any = {
    on: () => {},
    once: () => {},
    emitter: {
      on: (name: string, fn: (e: unknown) => void) => {
        handlers[name] = fn;
      },
      emit: () => {},
    },
    lookupListener: () => other,
  };
  const service = new HostService(sp, controller);
  const grant = (message: Partial<HostGrantMessage>) =>
    handlers['hostGrantMessage']({
      message: { t: 48, cell: TEMPLE, epoch: 1, ...message },
    });
  const release = (epoch: number) =>
    handlers['hostReleaseMessage']({
      message: { t: 49, cell: TEMPLE, epoch },
    });
  // the script record's pass: every gate handed over since the last one
  const openGates = () => gates.splice(0).forEach((open) => open());
  const resets = () => calls.filter((c) => c[0] === 'reset');
  return { service, calls, grant, release, openGates, resets };
};

test("a grant that carries the hour its cell was left hands it to the platform once, after the gate opens", () => {
  const { service, calls, grant, openGates, resets } = seat();
  grant({ epoch: 2, leftHour: 255 });
  // the gate is shut until the cell's script records are applied: nothing yet
  assert.deepEqual(resets(), []);
  openGates();
  // the platform hears the cell is hosted here first, so the reset objects' scripts run as the owner's
  assert.deepEqual(calls, [
    ['hosted', TEMPLE, true],
    ['reset', TEMPLE, 255],
  ]);
  assert.equal(service.hostsCell(TEMPLE), true);
  // the hour is handed over once: a hand-off's grant later carries none and runs no reset
  grant({ epoch: 3 });
  openGates();
  assert.equal(resets().length, 1);
});

test("a grant with no hour runs no reset: a cell's first grant, or a hand-off between hosts", () => {
  const { calls, grant, openGates } = seat();
  grant({ epoch: 1 });
  openGates();
  assert.deepEqual(calls, [['hosted', TEMPLE, true]]);
});

test('a grant released before its gate opens runs no reset, and its hour is forgotten', () => {
  const { grant, release, openGates, resets } = seat();
  grant({ epoch: 2, leftHour: 255 });
  release(2);
  openGates();
  assert.deepEqual(resets(), []);
  // the next grant is a hand-off's: the released grant's hour does not ride it
  grant({ epoch: 3 });
  openGates();
  assert.deepEqual(resets(), []);
});

test('an older grant that arrives late is ignored with its hour', () => {
  const { grant, openGates, resets } = seat();
  grant({ epoch: 5 });
  openGates();
  grant({ epoch: 4, leftHour: 255 });
  openGates();
  assert.deepEqual(resets(), []);
});

test('an hour the engine would misread is handed to nobody', () => {
  const { grant, openGates, resets } = seat();
  grant({ epoch: 2, leftHour: 0 });
  openGates();
  grant({ epoch: 3, leftHour: 0xffffffff });
  openGates();
  assert.deepEqual(resets(), []);
});

test('a platform without resetCellIfDue leaves hosting working', () => {
  const { service, calls, grant, openGates } = seat({ native: false });
  grant({ epoch: 2, leftHour: 255 });
  openGates();
  assert.deepEqual(calls, [['hosted', TEMPLE, true]]);
  assert.equal(service.hostsCell(TEMPLE), true);
  // and says so once, not at every grant
  grant({ epoch: 3, leftHour: 300 });
  openGates();
  assert.equal(service.hostsCell(TEMPLE), true);
});

test('a platform that takes no hour, or throws, is asked once and hosting stands', () => {
  for (const answer of [false, 'throw'] as const) {
    const { service, grant, openGates, resets } = seat({ answer });
    grant({ epoch: 2, leftHour: 255 });
    openGates();
    assert.deepEqual(resets(), [['reset', TEMPLE, 255]]);
    assert.equal(service.hostsCell(TEMPLE), true);
    // the hour is spent either way: a later gate asks nothing
    grant({ epoch: 3 });
    openGates();
    assert.equal(resets().length, 1);
  }
});
