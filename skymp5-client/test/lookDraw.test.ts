// A figure's drawn state after a look is loaded onto it (src/sync/lookDraw.ts).
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { LOOK_DUE_MAX_MS, LOOK_SETTLE_MS, LookDraws } from "../src/sync/lookDraw";

const figure = 0xff000e1a;

test("a figure whose look is due is asked drawn only once the look's rebuild settles", () => {
  const draws = new LookDraws();
  // RaceMenuService's word: due until its look pass loads the look onto the figure
  let loaded = false;
  draws.setLookDue((id) => id === figure && !loaded);
  // made with its bow drawn, its look not loaded yet: nothing asked
  assert.equal(draws.after(figure, true, 1000, false), "wait");
  assert.equal(draws.after(figure, true, 1500, false), "wait");
  loaded = true;
  draws.looked(figure, 2000);
  // the rebuild settling, then the usual apply, which asks the draw through the native
  assert.equal(draws.after(figure, true, 2000 + 100, false), "wait");
  assert.equal(draws.after(figure, true, 2000 + LOOK_SETTLE_MS, false), "apply");
  assert.equal(draws.after(figure, true, 2000 + LOOK_SETTLE_MS + 100, false), "none");
});

test("a figure whose look never comes is asked drawn once the wait's bound passes, and a sheathed one is never held", () => {
  const draws = new LookDraws();
  draws.setLookDue(() => true);
  assert.equal(draws.after(figure, true, 1000, false), "wait");
  assert.equal(draws.after(figure, true, 1000 + LOOK_DUE_MAX_MS, false), "none");
  assert.equal(draws.after(0xff000e19, false, 1000, false), "none");
});

test("a figure whose look settled with its weapon sheathed takes the usual apply, and an actor no look was loaded onto is left to it", () => {
  const draws = new LookDraws();
  draws.looked(figure, 1000);
  assert.equal(draws.after(figure, false, 1000 + LOOK_SETTLE_MS), "apply");
  assert.equal(draws.after(figure, false, 1000 + LOOK_SETTLE_MS + 100), "none");
  assert.equal(draws.after(0xff000e19, true, 1000), "none");
});
