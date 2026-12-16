// A quest's scenes run on the game of its acting player (src/sync/questActing.ts, claimRules.ts's SceneMarks), JS
// state alone. The guest walks alone into Bleak Falls' pillar room while the host's player is elsewhere in the
// Temple: the host's game runs the trigger's script as the guest's act and starts the lever quest, whose lever scene
// begins with the quest and measures its victim's distance to "the player". That scene is the guest's game's to run
// and claim, and the host's game claims nothing for it.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { QuestActing, relayScope, sceneOwnHere } from "../src/sync/questActing";
import { SceneMarks } from "../src/services/services/claimRules";

const LEVER_QUEST = 0x3ac44;
const LEVER_SCENE = 0x3ac45;
const VICTIM = 0x39fe1;
const GUEST = 0xff000001;

test("on the host: its own report of the start the guest's entry made names the guest, so the lever scene is not the host's", () => {
  const acting = new QuestActing();
  acting.noteReport(LEVER_QUEST, GUEST, false);
  assert.strictEqual(acting.seatOf(LEVER_QUEST), "other");
  assert.strictEqual(acting.actingOf(LEVER_QUEST), GUEST);
  assert.strictEqual(sceneOwnHere(acting.seatOf(LEVER_QUEST), "start"), false);
  assert.strictEqual(sceneOwnHere(acting.seatOf(LEVER_QUEST), "action-mine"), false);
});

test("on the guest: the relayed start stamped with its own player arms no relayed scope, and the scene is its own even on a puppet", () => {
  const acting = new QuestActing();
  acting.noteRelay(LEVER_QUEST, GUEST, true);
  assert.strictEqual(acting.seatOf(LEVER_QUEST), "here");
  assert.strictEqual(relayScope(GUEST, true), "none");
  assert.strictEqual(sceneOwnHere(acting.seatOf(LEVER_QUEST), "start"), true);
  assert.strictEqual(sceneOwnHere(acting.seatOf(LEVER_QUEST), "action-puppet"), true);
});

test("this seat's own report with no acting player is this seat's", () => {
  const acting = new QuestActing();
  acting.noteReport(LEVER_QUEST, undefined, false);
  assert.strictEqual(acting.seatOf(LEVER_QUEST), "here");
});

test("a relay stamped with another player arms that player's acting scope; an unstamped one a relayed scope, its seat unknown", () => {
  assert.strictEqual(relayScope(GUEST, false), "acting");
  assert.strictEqual(relayScope(undefined, false), "relayed");
  const acting = new QuestActing();
  acting.noteRelay(LEVER_QUEST, GUEST, true);
  acting.noteRelay(LEVER_QUEST, undefined, false);
  assert.strictEqual(acting.seatOf(LEVER_QUEST), "unknown");
});

test("the latest start or stage decides", () => {
  const acting = new QuestActing();
  acting.noteReport(LEVER_QUEST, undefined, false);
  acting.noteRelay(LEVER_QUEST, GUEST, false);
  assert.strictEqual(acting.seatOf(LEVER_QUEST), "other");
  acting.noteRelay(LEVER_QUEST, GUEST, true);
  assert.strictEqual(acting.seatOf(LEVER_QUEST), "here");
});

test("a quest no start or stage named keeps the rules as they were", () => {
  const seat = new QuestActing().seatOf(LEVER_QUEST);
  assert.strictEqual(seat, "unknown");
  assert.strictEqual(sceneOwnHere(seat, "start"), true);
  assert.strictEqual(sceneOwnHere(seat, "start-acting"), false);
  assert.strictEqual(sceneOwnHere(seat, "action-mine"), true);
  assert.strictEqual(sceneOwnHere(seat, "action-puppet"), undefined);
});

test("the table is bounded: past its cap the quest noted longest ago goes", () => {
  const acting = new QuestActing(2);
  acting.noteReport(1, undefined, false);
  acting.noteReport(2, undefined, false);
  acting.noteReport(3, undefined, false);
  assert.deepEqual([acting.seatOf(1), acting.seatOf(2), acting.seatOf(3)], ["unknown", "here", "here"]);
});

test("on the host: a scene its start marked its own is ceded once its quest's seat reads the guest's, and its claims go back", () => {
  const marks = new SceneMarks();
  marks.mark(LEVER_SCENE, 0, "Scene.Start", true);
  marks.noteClaim({ localId: VICTIM, remoteId: VICTIM, sceneId: LEVER_SCENE, quest: LEVER_QUEST, at: 10, mine: true });
  const released = marks.cede(LEVER_SCENE, "its quest's acting player is ff000001");
  assert.deepEqual(released?.map((c) => c.remoteId), [VICTIM]);
  assert.strictEqual(marks.isOwn(LEVER_SCENE), false);
  assert.strictEqual(marks.claims(LEVER_SCENE), false);
  assert.strictEqual(marks.holdsStop(VICTIM, LEVER_SCENE, 20), false);
  assert.strictEqual(marks.cede(LEVER_SCENE, "again"), null);
});

// Whom a quest's NPC follows (the platform's package target hook, PackageTargetRoute.h): the guest persuades Brother
// Verulus in Markarth, DA11's stage 40 (QUST DA11 2c358:Skyrim.esm), while the host's game runs him. The stage comes
// back to the host stamped with the guest, so the host's table crosses the guest's figure there to the platform once,
// and Verulus's package that follows "the player" follows the guest.
const DA11 = 0x2c358;
const GUEST_FIGURE = 0xff000a12;
const HOST = 0xff000002;

// the crossings a table makes, the guest's figure held here unless `held` says otherwise, each crossing answered by
// `stored`
const crossings = (acting: QuestActing, held: () => boolean = () => true, stored: () => boolean = () => true) => {
  const calls: Array<[number, number]> = [];
  acting.crossTo({
    figureOf: (id) => (id === GUEST && held() ? GUEST_FIGURE : 0),
    cross: (quest, figure) => {
      calls.push([quest, figure]);
      return stored();
    },
  });
  return calls;
};

test("on the host: DA11's stage relayed with the guest's stamp crosses the guest's figure here to the platform once", () => {
  const acting = new QuestActing();
  const calls = crossings(acting);
  acting.noteRelay(DA11, GUEST, false);
  assert.deepEqual(calls, [[DA11, GUEST_FIGURE]]);
});

test("a relay stamped with this game's own player, or an unstamped one, clears the quest's figure on the platform", () => {
  const acting = new QuestActing();
  const calls = crossings(acting);
  acting.noteRelay(DA11, GUEST, false);
  acting.noteRelay(DA11, HOST, true);
  acting.noteRelay(DA11, GUEST, false);
  acting.noteRelay(DA11, undefined, false);
  assert.deepEqual(calls, [
    [DA11, GUEST_FIGURE],
    [DA11, 0],
    [DA11, GUEST_FIGURE],
    [DA11, 0],
  ]);
});

test("an unchanged acting player crosses nothing again, by a relay or by this game's own report, and a quest no other player acted in crosses nothing", () => {
  const acting = new QuestActing();
  const calls = crossings(acting);
  acting.noteReport(DA11, undefined, false);
  acting.noteRelay(DA11, GUEST, false);
  acting.noteRelay(DA11, GUEST, false);
  acting.noteReport(DA11, GUEST, false);
  assert.deepEqual(calls, [[DA11, GUEST_FIGURE]]);
});

test("a figure this game did not hold yet crosses at the quest's next note that finds it, and a crossing the platform refused is tried again then", () => {
  let held = false;
  let stored = false;
  const acting = new QuestActing();
  const calls = crossings(acting, () => held, () => stored);
  acting.noteRelay(DA11, GUEST, false);
  held = true;
  acting.noteRelay(DA11, GUEST, false);
  stored = true;
  acting.noteRelay(DA11, GUEST, false);
  acting.noteRelay(DA11, GUEST, false);
  assert.deepEqual(calls, [
    [DA11, GUEST_FIGURE],
    [DA11, GUEST_FIGURE],
  ]);
});

test("a quest the table's cap lets go, and every quest at a new connection's clear, clears its figure on the platform", () => {
  const acting = new QuestActing(1);
  const calls = crossings(acting);
  acting.noteRelay(DA11, GUEST, false);
  acting.noteReport(LEVER_QUEST, undefined, false);
  assert.deepEqual(calls, [
    [DA11, GUEST_FIGURE],
    [DA11, 0],
  ]);
  acting.noteRelay(DA11, GUEST, false);
  acting.clear();
  assert.deepEqual(calls.slice(2), [
    [DA11, GUEST_FIGURE],
    [DA11, 0],
  ]);
});
