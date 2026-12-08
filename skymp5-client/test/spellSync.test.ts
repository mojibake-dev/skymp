// The login's spell sync (src/sync/spell.ts, syncSpells and its two notes) against an actor whose added spells are this
// file's. The sync owns the spells a record put on the player (ADR-063): each login's list in this game process, and
// each add the server made since a login. A spell a quest alias, a perk or a script of the game granted is the
// grant's, whatever its type, and no login removes it; a second login in the same process takes back what an earlier
// one's record gave and the new record lacks. The platform module is a stand-in loaded under its name, as in
// test/ammoApply.test.ts; each case loads the sync anew, its own game process.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import type * as SpellModule from "../src/sync/spell";

// the game's own grants the login read found on a player: ten quest aliases' abilities, two perks' abilities (each
// held twice), one script's
const ALIAS = [0x04027332, 0x0403b563, 0x13000891, 0x13000892, 0x1a003e90, 0xfe014804, 0xfe014816, 0xfe014834,
  0x28347297, 0xfe01f805];
const PERK = [0x0001711d, 0x0001711f];
const SCRIPT = [0x02012ccc];
const GRANTS = [...ALIAS, ...PERK, ...PERK, ...SCRIPT];
const FLAMES = 0x00012fcd;
const OAKFLESH = 0x0005ad5c;
const FURY = 0x0004dee8;

const spellOf = (id: number) => ({ getFormID: () => id });
const platform = {
  printConsole: () => {},
  Game: { getFormEx: (id: number) => (id ? spellOf(id) : null) },
  Spell: { from: (f: unknown) => f },
};
const Module = require("module");
const resolve = Module._resolveFilename;
const PLATFORM_NAMES = ["skyrimPlatform", "@skyrim-platform/skyrim-platform"];
Module._resolveFilename = function (request: string, ...rest: unknown[]) {
  return PLATFORM_NAMES.includes(request) ? "skyrimPlatform" : resolve.call(this, request, ...rest);
};
require.cache["skyrimPlatform"] = { id: "skyrimPlatform", filename: "skyrimPlatform", loaded: true, exports: platform } as any;

// a game process of its own: the sync's module loaded anew
const fresh = (): typeof SpellModule => {
  delete require.cache[require.resolve("../src/sync/spell")];
  return require("../src/sync/spell") as typeof SpellModule;
};

// the player's added spells, in order, a spell held twice listed twice (Actor.getNthSpell's list)
const actorWith = (ids: number[]) => {
  const held = ids.slice();
  return {
    held,
    getSpellCount: () => held.length,
    getNthSpell: (i: number) => spellOf(held[i]),
    hasSpell: (s: { getFormID: () => number }) => held.includes(s.getFormID()),
    addSpell: (s: { getFormID: () => number }) => {
      held.push(s.getFormID());
      return true;
    },
    removeSpell: (s: { getFormID: () => number }) => {
      const at = held.indexOf(s.getFormID());
      if (at < 0) {
        return false;
      }
      held.splice(at, 1);
      return true;
    },
  };
};

const sorted = (ids: number[]) => ids.slice().sort((a, b) => a - b);

// one login: the player's CreateActor, then the sync's first pass against the record's list
const login = (spell: typeof SpellModule, actor: ReturnType<typeof actorWith>, listed: number[]) => {
  spell.resetSpellsAddedSinceLogin();
  return spell.syncSpells(actor as any, listed);
};

test("a first login removes none of the game's own grants and adds the record's spells", () => {
  const spell = fresh();
  const actor = actorWith(GRANTS);
  const got = login(spell, actor, [FLAMES, OAKFLESH]);
  assert.equal(got.removed, 0);
  assert.equal(got.added, 2);
  assert.deepEqual(sorted(actor.held), sorted([...GRANTS, FLAMES, OAKFLESH]));
});

test("a second login in the same process takes back what the first record gave and the new one lacks", () => {
  const spell = fresh();
  const actor = actorWith(GRANTS);
  login(spell, actor, [FLAMES, OAKFLESH]);
  const got = login(spell, actor, [OAKFLESH]);
  assert.equal(got.removed, 1);
  assert.deepEqual(sorted(actor.held), sorted([...GRANTS, OAKFLESH]));
});

test("a spell the server added since a login is the sync's at the next login", () => {
  const spell = fresh();
  const actor = actorWith(GRANTS);
  login(spell, actor, []);
  actor.held.push(FURY);
  spell.noteSpellAddedSinceLogin(FURY);
  const got = login(spell, actor, []);
  assert.equal(got.removed, 1);
  assert.deepEqual(sorted(actor.held), sorted(GRANTS));
});

test("a spell the server added in the login's own window is kept by its first pass", () => {
  const spell = fresh();
  const actor = actorWith(GRANTS);
  login(spell, actor, [FURY]);
  spell.resetSpellsAddedSinceLogin();
  spell.noteSpellAddedSinceLogin(FURY);
  const got = spell.syncSpells(actor as any, []);
  assert.equal(got.removed, 0);
  assert.deepEqual(sorted(actor.held), sorted([...GRANTS, FURY]));
});

test("the second, add-only pass removes nothing and adds what did not stick", () => {
  const spell = fresh();
  const actor = actorWith(GRANTS);
  login(spell, actor, [FLAMES]);
  actor.held.splice(actor.held.indexOf(FLAMES), 1);
  const got = spell.syncSpells(actor as any, [FLAMES], true);
  assert.deepEqual([got.removed, got.added], [0, 1]);
  assert.deepEqual(sorted(actor.held), sorted([...GRANTS, FLAMES]));
});
