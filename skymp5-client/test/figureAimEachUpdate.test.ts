// Another player's figure aims its stream at its player's pitch (src/view/formView.ts, setActorAimPitch and
// setActorAimHeading). The engine aims a held stream every frame from the figure's aim (Actor::GetAimAngle 37930,
// CommonLibSSE-NG src/RE/A/Actor.cpp:275-296), and the figure's own AimPitchCurrent goes back to level between two of
// the view's writes (assumed: its own graph or AI update; not read). A write made only when the relayed pitch changes
// or at the once-a-second reassert left a steady upward aim level, flicking up once a second. While one of its hands'
// casts runs (sync/figureAim.ts holds its offset), the figure's aim is written at every update, a steady one too; with
// no cast running, a change or the reassert writes it, as before.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import * as fs from "fs";
import * as path from "path";
import type * as FigureAimModule from "../src/sync/figureAim";
import { LastWritten } from "../src/sync/frameCost";

const aim = require("../src/sync/figureAim") as typeof FigureAimModule & {
  figureAimReassertMs?: (figure: number, idleReassertMs: number) => number;
};

// the view's reassert of an unchanged write, and its test of one angle against another
const REASSERT_MS = 1000;
const sameAngle = (a: number, b: number) => Math.abs(a - b) < 1e-4;
// a frame at 60 fps
const FRAME_MS = 16;
// 52.9 degrees up, as the view writes it (radians, down positive)
const UP = -52.9 * Math.PI / 180;

// the writes a second of updates makes of one steady pitch, through the view's LastWritten and the policy's reassert
const writesInASecond = (figure: number, write: LastWritten<number>, from: number): number => {
  let writes = 0;
  for (let t = 0; t < 1000; t += FRAME_MS) {
    const reassert = aim.figureAimReassertMs!(figure, REASSERT_MS);
    if (write.due(UP, from + t, reassert, sameAngle)) {
      writes += 1;
    }
  }
  return writes;
};

test("a figure whose hand's cast runs has its steady aim written at every update", () => {
  assert.strictEqual(typeof aim.figureAimReassertMs, "function", "sync/figureAim.ts exports figureAimReassertMs");
  const figure = 0xff000c11;
  aim.holdFigureAimOffset(figure, 1, 0.05, 0);
  const write = new LastWritten<number>();
  const updates = Math.ceil(1000 / FRAME_MS);
  assert.strictEqual(writesInASecond(figure, write, 1_000_000), updates);
  // a dual cast's left hand ends: the right hand's still runs, so still every update
  aim.holdFigureAimOffset(figure, 0, 0.02, 0);
  aim.releaseFigureAimOffset(figure, 0);
  assert.strictEqual(writesInASecond(figure, write, 1_001_000), updates);
  aim.releaseFigureAimOffset(figure, 1);
});

test("a figure with no cast running has a steady aim written once, then again only at the reassert", () => {
  assert.strictEqual(typeof aim.figureAimReassertMs, "function", "sync/figureAim.ts exports figureAimReassertMs");
  const figure = 0xff000c12;
  const write = new LastWritten<number>();
  assert.strictEqual(aim.figureAimReassertMs!(figure, REASSERT_MS), REASSERT_MS);
  assert.strictEqual(writesInASecond(figure, write, 2_000_000), 1);
  // the cast ran and ended: back to the reassert
  aim.holdFigureAimOffset(figure, 1, 0.05, 0);
  aim.releaseFigureAimOffset(figure, 1);
  assert.strictEqual(aim.figureAimReassertMs!(figure, REASSERT_MS), REASSERT_MS);
});

// the client's sources, from the compiled test's place (build/test/test)
const SRC = path.join(__dirname, "..", "..", "..", "src");

test("the view's pitch and heading writes of a figure take their reassert from figureAimReassertMs", () => {
  const view = fs.readFileSync(path.join(SRC, "view", "formView.ts"), "utf8");
  const pitch = view.match(/this\.aimPitchWrite\.due\(([^)]*)\)/);
  const heading = view.match(/this\.aimHeadingWrite\.due\(([^;]*?), FormView\.sameAngle\)/);
  assert.ok(pitch && heading, "formView.ts writes a figure's aim pitch and heading through LastWritten");
  const reassert = view.match(/const (\w+) = figureAimReassertMs\(this\.refrId, FormView\.reassertMs\)/);
  assert.ok(reassert, "formView.ts takes the aim's reassert from figureAimReassertMs");
  assert.match(pitch![1], new RegExp(`, ${reassert![1]}, FormView\\.sameAngle$`));
  assert.match(heading![1], new RegExp(`, now, ${reassert![1]}$`));
});
