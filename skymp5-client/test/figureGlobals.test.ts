// Another player's own globals as this game holds them for its figure (src/sync/figureGlobals.ts): one value for each
// global the players keep, the player's recorded value where the server sent one, else the value this game's own
// global had before its own player's values were set (the game files'). A script this game runs for that player reads
// them (the platform's setFigureGlobals).
import { test } from 'node:test';
import * as assert from 'node:assert/strict';
import { figureGlobals } from '../src/sync/figureGlobals';

// two shouts' counts of words found, and a global no pristine value was read for
const FORCE = 0x7096d;
const FIRE = 0x7096f;
const NEED = 0x81a;

test("a figure's table holds its player's recorded value of each global the players keep, else the game files'", () => {
  const pristine = new Map([
    [FORCE, 0],
    [FIRE, 0],
  ]);
  // the other player found one word of Unrelenting Force and none of Fire Breath
  assert.deepEqual(figureGlobals([FORCE, FIRE], pristine, [{ global: FORCE, value: 1 }]), {
    globals: [FORCE, FIRE],
    values: [1, 0],
  });
  // a player with no value recorded keeps the game files' for every one, whatever this game's own player holds now
  assert.deepEqual(figureGlobals([FORCE, FIRE], pristine, []), {
    globals: [FORCE, FIRE],
    values: [0, 0],
  });
});

test('a global with neither a recorded value nor a pristine one is left out, and so is one the players no longer keep', () => {
  const pristine = new Map([[FORCE, 0]]);
  assert.deepEqual(
    figureGlobals([FORCE, NEED], pristine, [
      { global: FIRE, value: 2 },
      { global: FORCE, value: 3 },
    ]),
    { globals: [FORCE], values: [3] },
  );
  assert.deepEqual(figureGlobals([], pristine, [{ global: FORCE, value: 3 }]), { globals: [], values: [] });
});

test('a recorded value given twice counts once, the later standing', () => {
  assert.deepEqual(
    figureGlobals([FORCE], new Map(), [
      { global: FORCE, value: 1 },
      { global: FORCE, value: 2 },
    ]),
    { globals: [FORCE], values: [2] },
  );
});
