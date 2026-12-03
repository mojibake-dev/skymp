// A served corpse record through ChangeFormService's own handlers (src/services/services/changeFormService.ts): the
// corpse pass lays it, but a dead copy with no 3D here waits for its 3D without spending a try the native would
// refuse, and the poll lays it once the 3D loads. The platform module is a stand-in loaded under its name; the
// record, the copy and the platform's answers are this file's, the handlers the service's own.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type { ChangeFormService as ChangeFormServiceClass } from "../src/services/services/changeFormService";

const BODY = 0x383f8;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const platform = new Proxy({ storage: {} }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });

const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
const { ChangeFormService } = require("../src/services/services/changeFormService") as { ChangeFormService: typeof ChangeFormServiceClass };

test("a served record for a dead copy with no 3D here waits for its 3D without a try, and the poll lays it once the 3D loads", () => {
  const onceUpdates: Array<() => void> = [];
  const everyUpdate: Array<() => void> = [];
  const handlers: Record<string, (e: any) => void> = {};
  const controller: any = new Proxy({
    once: (name: string, fn: () => void) => { if (name === "update") onceUpdates.push(fn); },
    on: (name: string, fn: () => void) => { if (name === "update") everyUpdate.push(fn); },
    emitter: { on: (name: string, fn: (e: any) => void) => { handlers[name] = fn; }, emit: () => {} },
    // nothing here simulates or follows the body
    lookupListener: () => new Proxy({ isMineLocal: () => false, followsBody: () => false }, { get: (t, k) => (k in t ? (t as any)[k] : anything) }),
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  let loaded3D = false;
  const copy: any = new Proxy({ isDead: () => true, is3DLoaded: () => loaded3D, getFormID: () => BODY }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const tries: unknown[] = [];
  const sp: any = new Proxy({
    Ui: { isMenuOpen: () => false },
    Game: { getFormEx: (id: number) => (id === BODY ? copy : null) },
    ObjectReference: { from: (f: unknown) => f },
    Actor: { from: (f: unknown) => f },
    callNative: (...args: unknown[]) => { tries.push(args); return ""; },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  new ChangeFormService(sp, controller);
  onceUpdates.length = 0;

  handlers["changeFormApplyMessage"]({ message: { formId: BODY, formType: 1, flags: 0, version: 1, body: "00", remap: [] } });
  while (onceUpdates.length > 0) {
    onceUpdates.shift()!();
  }
  assert.strictEqual(tries.length, 0, "no try on a copy with no 3D");

  loaded3D = true;
  for (const fn of everyUpdate) {
    fn();
  }
  assert.strictEqual(tries.length, 1, "the poll's try once the 3D is here");
});
