import { test } from "node:test";
import * as assert from "node:assert/strict";
import { MOUNT_CLEAR_RADIUS, clearLanding, figureMountAction, isPoseable, riderIndexFromWord, setRidden, wantsHorse } from "../src/sync/mountPose";

// A mount in a game that does not simulate the horse (src/sync/mountPose.ts):
// the server's word names the rider of a horse, so this game mounts that
// rider's figure on its copy of the horse through the engine and dismounts it
// when the word says nobody rides; a placement our client makes (a settle, a
// teleport landing, a create) never lands a figure inside a ridden horse.
type Place = [number, number, number];
const place = (x: number, y: number, z: number): Place => [x, y, z];

// c1's horse 68d74, c1's figure on c2's game 0xff000b63 (the server's copy of
// c1), a third player's figure 0xff000c07, this seat's own player 0x14
const HORSE = 0x68d74;
const RIDER = 0xff000b63;
const THIRD = 0xff000c07;
const LOCAL = 0x14;
const horsePlace = place(18400, -11080, -4610);

test("the word names a figure here: mount it on this game's horse copy, once", () => {
  setRidden(HORSE, RIDER);
  assert.equal(wantsHorse(RIDER), HORSE);
  assert.equal(wantsHorse(THIRD), 0);
  // not mounted here yet: mount; the engine has it mounted: nothing
  assert.equal(figureMountAction(HORSE, false, 0), "mount");
  assert.equal(figureMountAction(HORSE, true, 0), "none");
  // the engine refused it three times: the seat stops asking and says so in
  // its log; the word still names the rider
  assert.equal(figureMountAction(HORSE, false, 3), "none");
  assert.equal(wantsHorse(RIDER), HORSE);
});

test("the word says nobody rides it: dismount the figure the engine mounted here", () => {
  setRidden(HORSE, RIDER);
  setRidden(HORSE, 0);
  assert.equal(wantsHorse(RIDER), 0);
  assert.equal(figureMountAction(0, true, 0), "dismount");
  // never mounted, or already off: nothing
  assert.equal(figureMountAction(0, false, 0), "none");
});

test("the rider's own seat and a horse's copy are nobody's figure to mount", () => {
  setRidden(HORSE, LOCAL);
  assert.equal(wantsHorse(RIDER), 0);
  assert.equal(wantsHorse(LOCAL), HORSE);
  // the seat poses a figure alone: its own player's engine mounts its own horse
  assert.equal(isPoseable(LOCAL), false);
  assert.equal(isPoseable(RIDER), true);
  assert.equal(isPoseable(HORSE), false);
  setRidden(HORSE, 0);
});

test("a placement lands clear of a ridden horse: out to its radius, the way it came, its height its own", () => {
  const horses = [{ id: HORSE, place: horsePlace }];
  // a settle onto the horse's own spot: in front of the horse
  const onIt = clearLanding(horsePlace, horses, MOUNT_CLEAR_RADIUS);
  assert.deepEqual(onIt, [horsePlace[0], horsePlace[1] + MOUNT_CLEAR_RADIUS, horsePlace[2]]);
  // 30 and 40 units from it: out along that line to the radius
  const near = place(horsePlace[0] + 30, horsePlace[1] + 40, horsePlace[2] + 130);
  const out = clearLanding(near, horses, MOUNT_CLEAR_RADIUS);
  assert.ok(Math.abs(Math.hypot(out[0] - horsePlace[0], out[1] - horsePlace[1]) - MOUNT_CLEAR_RADIUS) < 1e-9);
  assert.ok(out[0] > horsePlace[0] && out[1] > horsePlace[1]);
  assert.equal(out[2], near[2]);
  // far from it at its own height, or high above or below it: where it was
  // going
  const far = place(horsePlace[0] + 900, horsePlace[1], horsePlace[2]);
  assert.deepEqual(clearLanding(far, horses, MOUNT_CLEAR_RADIUS), far);
  assert.deepEqual(clearLanding(place(horsePlace[0] + 900, horsePlace[1], 0), horses, MOUNT_CLEAR_RADIUS), place(horsePlace[0] + 900, horsePlace[1], 0));
  assert.deepEqual(clearLanding(place(horsePlace[0], horsePlace[1], horsePlace[2] + 900), horses, MOUNT_CLEAR_RADIUS), place(horsePlace[0], horsePlace[1], horsePlace[2] + 900));
  // no ridden horse in this game: the place itself
  assert.deepEqual(clearLanding(horsePlace, [], MOUNT_CLEAR_RADIUS), horsePlace);
});

test("the word: an idx names the rider, 0 and anything else name none", () => {
  assert.equal(riderIndexFromWord(12), 12);
  assert.equal(riderIndexFromWord(0), 0);
  assert.equal(riderIndexFromWord(null), 0);
  assert.equal(riderIndexFromWord(undefined), 0);
  assert.equal(riderIndexFromWord("12"), 0);
  assert.equal(riderIndexFromWord(-1), 0);
});
