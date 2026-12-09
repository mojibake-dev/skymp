// A player's drop from the inventory menu through DropItemService's own handler (src/services/services/dropItemService.ts,
// the containerChanged event): the engine's dropped reference is found near the player and taken back, and the drop
// goes to the server as a DropItem of the stack. Whether an item may be dropped is no plugin keyword's to decide. The
// platform module is a stand-in loaded under its name, as in test/stripBurst.test.ts; the game's inventory is this
// file's.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { MsgType } from "../src/messages";
import type { DropItemService as DropItemServiceClass } from "../src/services/services/dropItemService";

const PLAYER = 0x14;
const IRON_SWORD = 0x12eb7;
const DROPPED = 0xff000a01;

const anything: any = new Proxy(function () {
  return anything;
}, {
  get: (_t, k) => (k === "then" ? undefined : k === Symbol.toPrimitive ? () => 0 : anything),
  apply: () => anything,
  construct: () => anything,
});
const platform = new Proxy({ storage: {}, printConsole: () => {} }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;
// the game's inventory is this file's: the module's reader answers it
const inventoryModule = require("../src/sync/inventory");
inventoryModule.getInventory = () => ({ entries: [] });
const { DropItemService } = require("../src/services/services/dropItemService") as { DropItemService: typeof DropItemServiceClass };

test("a player's drop of a stack from the inventory menu is sent as a DropItem of that stack", () => {
  const sent: Array<{ t: number; baseId: number; count: number }> = [];
  const handlers: Record<string, (e: unknown) => void> = {};
  let disabled = 0;
  const player = { getFormID: () => PLAYER, getPositionX: () => 0, getPositionY: () => 0, getPositionZ: () => 0 };
  // the engine's own dropped reference, found near the player
  const dropped = {
    getFormID: () => DROPPED,
    isDeleted: () => false,
    getItemCharge: () => 0,
    getItemMaxCharge: () => 0,
    disable: () => {
      disabled += 1;
      return Promise.resolve();
    },
    delete: () => Promise.resolve(),
  };
  const sword = { getFormID: () => IRON_SWORD };
  const sp: any = new Proxy({
    Game: {
      getPlayer: () => player,
      getFormEx: (id: number) => (id === IRON_SWORD ? sword : id === DROPPED ? dropped : null),
      findRandomReferenceOfType: () => dropped,
    },
    Ui: { isMenuOpen: (name: string) => name === "InventoryMenu" },
    ObjectReference: { from: (f: unknown) => f ?? null },
  }, { get: (t, k) => (k in t ? (t as any)[k] : anything) });
  const controller: any = {
    on: (name: string, fn: (e: unknown) => void) => {
      handlers[name] = fn;
    },
    emitter: {
      on: () => {},
      emit: (name: string, e: { message: { t: number; baseId: number; count: number } }) => {
        if (name === "sendMessage") {
          sent.push(e.message);
        }
      },
    },
    lookupListener: (cls: { name: string }) => (cls.name === "WorldCleanerService" ? { getWcProtection: () => 0 } : anything),
  };
  new DropItemService(sp, controller);
  handlers.containerChanged({ oldContainer: player, newContainer: null, baseObj: sword, numItems: 3, reference: dropped });
  assert.equal(disabled, 1);
  assert.deepEqual(sent.map((m) => [m.t, m.baseId, m.count]), [[MsgType.DropItem, IRON_SWORD, 3]]);
});
