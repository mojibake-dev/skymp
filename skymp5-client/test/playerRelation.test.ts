// A relation to a players' faction forwarded for another player (src/sync/playerRelation.ts): which faction's members
// fight that player's figure here, or stand down. Skyrim.esm: WinterholdJailFaction 0xea8, PlayerFaction 0xdb1,
// BanditFaction 0x1bcc0.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { relationFight, relationWrite } from "../src/sync/playerRelation";

const JAIL = 0xea8;
const PLAYERS = 0xdb1;
const BANDITS = 0x1bcc0;
const GUEST = 0xff000001;

const forward = (fn: string, self: number, args: unknown[]) => ({ kind: "forward", cls: "Faction", fn, self, args, acting: GUEST });
const faction = (formId: number) => ({ formId, type: "Faction" });
// this game's own player is in the players' faction alone
const playersIn = (id: number) => id === PLAYERS;
const fightOf = (fn: string, self: number, args: unknown[]) => {
  const write = relationWrite(forward(fn, self, args));
  assert.notEqual(write, undefined);
  return write && relationFight(write, playersIn);
};

test("an enemy write on the jail's faction toward the players' makes its members fight; a neutral one and an ally stand them down", () => {
  assert.deepEqual(fightOf("SetEnemy", JAIL, [faction(PLAYERS), false, false]), { faction: JAIL, acting: GUEST, fight: true });
  assert.deepEqual(fightOf("SetEnemy", JAIL, [faction(PLAYERS), true, false]), { faction: JAIL, acting: GUEST, fight: false });
  assert.deepEqual(fightOf("SetAlly", JAIL, [faction(PLAYERS), false, false]), { faction: JAIL, acting: GUEST, fight: false });
});

test("a write called on the players' faction reads the other faction's side; a reaction it sets decides nothing of the members'", () => {
  assert.deepEqual(fightOf("SetEnemy", PLAYERS, [faction(JAIL), true, false]), { faction: JAIL, acting: GUEST, fight: true });
  assert.deepEqual(fightOf("SetEnemy", PLAYERS, [faction(JAIL), false, true]), { faction: JAIL, acting: GUEST, fight: false });
  assert.equal(fightOf("SetReaction", PLAYERS, [faction(JAIL), 1]), undefined);
  assert.deepEqual(fightOf("SetReaction", JAIL, [faction(PLAYERS), 1]), { faction: JAIL, acting: GUEST, fight: true });
});

test("a pair with no players' side, a write that is no forward, and a forward with no acting player are none", () => {
  assert.equal(fightOf("SetEnemy", JAIL, [faction(BANDITS), false, false]), undefined);
  // a Faction native that sets no relation decides nothing
  assert.equal(fightOf("SetCrimeGold", JAIL, [faction(PLAYERS)]), undefined);
  assert.equal(relationWrite({ ...forward("SetEnemy", JAIL, [faction(PLAYERS), false, false]), kind: "everyone" }), undefined);
  assert.equal(relationWrite({ ...forward("SetEnemy", JAIL, [faction(PLAYERS), false, false]), acting: 0 }), undefined);
});
