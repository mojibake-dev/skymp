// Another player's figure holds that player's perks and skills on this game (src/sync/figurePerks.ts). Illustrative
// ids: none is read from the game files.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { FigureHoldings, namedPlayer, skillBases } from "../src/sync/figurePerks";

const PLAYER = 0xff000001;
const OTHER_PLAYER = 0xff000002;
const FIGURE = 0xff000e1a;
const REMADE = 0xff000e2b;
const PERK = 0x1e001;
const SECOND = 0x1e002;

const loaded = (figure: number, player = PLAYER) => ({ player, figure, loaded: true });

test("a message naming a player is that player's, and one naming none is this game's own", () => {
  assert.equal(namedPlayer({ actor: PLAYER }), PLAYER);
  assert.equal(namedPlayer({}), undefined);
  assert.equal(namedPlayer({ actor: null }), undefined);
});

test("a figure takes only its player's eighteen skills, by their names", () => {
  assert.deepEqual(
    skillBases([
      { av: 5, base: 50 },
      { av: 6, base: 20 },
      { av: 15, base: 62 },
      { av: 23, base: 31 },
      { av: 24, base: 180 },
    ]),
    [
      ["OneHanded", 20],
      ["Sneak", 62],
      ["Enchanting", 31],
    ],
  );
});

test("a figure takes its player's perks afresh and its skills at its first load, then only what changes", () => {
  const h = new FigureHoldings();
  h.setPerks(PLAYER, [PERK]);
  h.setSkills(PLAYER, [["Sneak", 62]]);
  // made, its 3D not loaded yet: nothing
  assert.deepEqual(h.pass([{ player: PLAYER, figure: FIGURE, loaded: false }]), []);
  assert.deepEqual(h.pass([loaded(FIGURE)]), [
    { kind: "give", player: PLAYER, figure: FIGURE, perks: [PERK], fresh: true, skills: [["Sneak", 62]] },
  ]);
  h.given(PLAYER, FIGURE);
  assert.deepEqual(h.pass([loaded(FIGURE)]), []);
  h.setPerks(PLAYER, [PERK, SECOND]);
  assert.deepEqual(h.pass([loaded(FIGURE)]), [
    { kind: "give", player: PLAYER, figure: FIGURE, perks: [PERK, SECOND], fresh: false, skills: undefined },
  ]);
});

test("a figure loaded again takes its player's perks afresh, and one made anew first hands its old id back to the engine", () => {
  const h = new FigureHoldings();
  h.setPerks(PLAYER, [PERK]);
  h.pass([loaded(FIGURE)]);
  h.given(PLAYER, FIGURE);
  // unloaded, then loaded again
  assert.deepEqual(h.pass([{ player: PLAYER, figure: FIGURE, loaded: false }]), []);
  assert.deepEqual(h.pass([loaded(FIGURE)]), [
    { kind: "give", player: PLAYER, figure: FIGURE, perks: [PERK], fresh: true, skills: undefined },
  ]);
  h.given(PLAYER, FIGURE);
  // made anew at another id
  assert.deepEqual(h.pass([loaded(REMADE)]), [
    { kind: "drop", figure: FIGURE },
    { kind: "give", player: PLAYER, figure: REMADE, perks: [PERK], fresh: true, skills: undefined },
  ]);
});

test("a figure gone hands its id back to the engine once, but never an id another player's figure has taken", () => {
  const h = new FigureHoldings();
  h.setPerks(PLAYER, [PERK]);
  h.pass([loaded(FIGURE)]);
  h.given(PLAYER, FIGURE);
  assert.deepEqual(h.pass([{ player: PLAYER, figure: 0, loaded: false }]), [{ kind: "drop", figure: FIGURE }]);
  assert.deepEqual(h.pass([{ player: PLAYER, figure: 0, loaded: false }]), []);

  const taken = new FigureHoldings();
  taken.setPerks(PLAYER, [PERK]);
  taken.setPerks(OTHER_PLAYER, [SECOND]);
  taken.pass([loaded(FIGURE)]);
  taken.given(PLAYER, FIGURE);
  // the player's figure gone, the other player's made at the id it freed
  assert.deepEqual(taken.pass([{ player: PLAYER, figure: 0, loaded: false }, loaded(FIGURE, OTHER_PLAYER)]), [
    { kind: "give", player: OTHER_PLAYER, figure: FIGURE, perks: [SECOND], fresh: true, skills: undefined },
  ]);
});

test("a player is held once whether its perks, its values or both came", () => {
  const h = new FigureHoldings();
  h.setSkills(PLAYER, [["Sneak", 62]]);
  assert.deepEqual(h.players(), [PLAYER]);
  h.setPerks(PLAYER, [PERK]);
  h.setPerks(OTHER_PLAYER, [SECOND]);
  assert.deepEqual(h.players(), [PLAYER, OTHER_PLAYER]);
});
