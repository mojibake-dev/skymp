import { test } from "node:test";
import * as assert from "node:assert/strict";
import { mountPlacement, riderIndexFromWord } from "../src/sync/mountPose";

// A copy's move to its record against a horse that is being ridden in this
// game (src/sync/mountPose.ts mountPlacement): the pair is one body, and no
// game places a figure or a copy of the horse inside a ridden horse.
type Ctx = Parameters<typeof mountPlacement>[2];

const place = (x: number, y: number, z: number): [number, number, number] => [x, y, z];

// the placement as one kind, or the test fails
const as = <K extends import("../src/sync/mountPose").MountPlacement["kind"]>(
  p: import("../src/sync/mountPose").MountPlacement,
  kind: K,
): Extract<import("../src/sync/mountPose").MountPlacement, { kind: K }> => {
  if (p.kind !== kind) {
    assert.fail(`a ${kind} placement, got ${p.kind}`);
  }
  return p as Extract<import("../src/sync/mountPose").MountPlacement, { kind: K }>;
};

// c1's horse 68d74, c1's figure on c2's game 0xff000b63 (the server's copy of
// c1), a third player's figure 0xff000c07
const HORSE = 0x68d74;
const RIDER = 0xff000b63;
const THIRD = 0xff000c07;
const LOCAL = 0x14;

// the records as a game holds them: the rider's is about 130 above the
// horse's root; the horse's copy in this engine stands a little behind its
// record, as a streamed copy does
const horseRecord = place(18458, -11034, -4600);
const riderRecord = place(18450, -11040, -4470);
const horsePlace = place(18400, -11080, -4610);

const ctx = (over: Partial<Ctx> = {}): Ctx => ({
  radius: 180,
  riderOf: () => undefined,
  horseOf: () => undefined,
  horsePlace: () => null,
  horseRecord: () => null,
  riddenHorses: () => [],
  ...over,
});

const ridden: Ctx = ctx({
  riderOf: (id) => (id === HORSE ? RIDER : undefined),
  horseOf: (id) => (id === RIDER ? HORSE : undefined),
  horsePlace: (id) => (id === HORSE ? horsePlace : null),
  horseRecord: (id) => (id === HORSE ? horseRecord : null),
  riddenHorses: () => [HORSE],
});

test("mount: the rider's figure on another seat rides that game's horse copy, at the copy's place and its own recorded offset", () => {
  const p = as(mountPlacement(RIDER, riderRecord, ridden), "rider");
  assert.equal(p.kind, "rider");
  assert.deepEqual(p.target, [riderRecord[0] - horseRecord[0] + horsePlace[0], riderRecord[1] - horseRecord[1] + horsePlace[1], riderRecord[2] - horseRecord[2] + horsePlace[2]]);
  // its collision is off for the ride: the pair is one body
  assert.equal(p.collisionsDisabled, true);
});

test("mount: with no horse copy in this engine yet, the rider's figure waits where it is", () => {
  const p = mountPlacement(RIDER, riderRecord, ctx({ ...ridden, horsePlace: () => null }));
  assert.equal(p.kind, "held");
});

test("ride: the horse's copy follows its own record, and a figure that is not the rider is kept clear of a ridden horse", () => {
  assert.equal(mountPlacement(HORSE, horseRecord, ridden).kind, "asRecord");
  // inside the radius: out to it, the way it came, its height its own
  const near = place(horsePlace[0] + 30, horsePlace[1] + 40, horsePlace[2] + 130);
  const p = as(mountPlacement(THIRD, near, ridden), "clear");
  assert.equal(p.kind, "clear");
  const d = Math.hypot(p.target[0] - horsePlace[0], p.target[1] - horsePlace[1]);
  assert.ok(Math.abs(d - 180) < 0.001, `horizontal distance ${d}`);
  assert.ok(p.target[0] > horsePlace[0] && p.target[1] > horsePlace[1]);
  assert.equal(p.target[2], near[2]);
  // a target on the horse's own spot goes to the radius in front of it
  const onIt = as(mountPlacement(THIRD, horsePlace, ridden), "clear");
  assert.equal(onIt.kind, "clear");
  assert.ok(Math.abs(Math.hypot(onIt.target[0] - horsePlace[0], onIt.target[1] - horsePlace[1]) - 180) < 0.001);
  // far from it: its record, as before
  assert.equal(mountPlacement(THIRD, place(horsePlace[0] + 900, horsePlace[1], 0), ridden).kind, "asRecord");
  // the rider itself is never pushed out of its own horse
  assert.equal(mountPlacement(RIDER, riderRecord, ridden).kind, "rider");
});

test("dismount: with the word gone, the figure's record places it again and its collision is its record's", () => {
  const p = mountPlacement(RIDER, riderRecord, ctx());
  assert.equal(p.kind, "asRecord");
  assert.equal(p.collisionsDisabled, false);
});

test("the player's own seat: the horse it rides is never moved by a record, and other figures are kept clear of it", () => {
  const own: Ctx = ctx({
    riderOf: (id) => (id === HORSE ? LOCAL : undefined),
    horsePlace: () => horsePlace,
    riddenHorses: () => [HORSE],
  });
  assert.equal(mountPlacement(HORSE, place(1, 2, 3), own).kind, "held");
  assert.equal(mountPlacement(THIRD, horsePlace, own).kind, "clear");
  // its own clone is nobody's to place
  assert.equal(mountPlacement(LOCAL, place(1, 2, 3), own).kind, "held");
});

test("the word: an idx names the rider, 0 and anything else name none", () => {
  assert.equal(riderIndexFromWord(12), 12);
  assert.equal(riderIndexFromWord(0), 0);
  assert.equal(riderIndexFromWord(null), 0);
  assert.equal(riderIndexFromWord(undefined), 0);
  assert.equal(riderIndexFromWord("12"), 0);
  assert.equal(riderIndexFromWord(-1), 0);
});
