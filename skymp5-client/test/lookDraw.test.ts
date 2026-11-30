// A figure's drawn state after a look is loaded onto it (src/sync/lookDraw.ts).
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { LOOK_SETTLE_MS, LookDraws } from "../src/sync/lookDraw";

const figure = 0xff000e1a;

test("another player's figure that comes into view with its bow drawn, its look loaded after the draw was asked, is asked drawn again through the graph event once the look's rebuild settles", () => {
  const draws = new LookDraws();
  draws.looked(figure, 1000);
  assert.equal(draws.after(figure, true, 1000 + 100), "wait");
  assert.equal(draws.after(figure, true, 1000 + LOOK_SETTLE_MS), "event");
  assert.equal(draws.after(figure, true, 1000 + LOOK_SETTLE_MS + 100), "none");
});

test("a figure whose look settled with its weapon sheathed takes the usual apply, and an actor no look was loaded onto is left to it", () => {
  const draws = new LookDraws();
  draws.looked(figure, 1000);
  assert.equal(draws.after(figure, false, 1000 + LOOK_SETTLE_MS), "apply");
  assert.equal(draws.after(figure, false, 1000 + LOOK_SETTLE_MS + 100), "none");
  assert.equal(draws.after(0xff000e19, true, 1000), "none");
});
