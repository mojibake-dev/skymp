// ADR-097 decision 2 (sync/oneTime.ts): a world object's one-time work is the player's whose visit taught that
// player something it keeps. The owner keeps each visit's pre-image and whether it taught, closes a taught visit at
// its first quiet read after the walk-out with the player and the pre-image's values of the fields it changed, and
// before a stack starts for a player sets that player's image: the made values for a player done; for any other the
// pre values, its own walk-out raised first at a walk-up and the pre values set again once that stack ended. The
// word walls are modelled from their compiled scripts' lines (docs/manifests/what-709d2-skyrim-esm.txt and
// what-70a02-skyrim-esm.txt): the listener's Listening enter (m:cd3b3908, m:ae48d30e) calls StartWordWall
// (m:e17de62d, the count of players inside up one, m:f52b8aa0) while the learned flag is clear and goes to "done"
// (m:15a7ed66) when it is set; its Listening leave goes to "done" (m:69d58f7a) after a learn, else turns its words
// back on (m:d2969c25; the three-word wall's m:13b89554, m:721aab81, m:f55da118) and calls StopWordWall (m:76bcdc09,
// the count down one, m:5d9c1b91); the three-word wall's enter turns the two words it did not pick off (m:89e88149,
// m:887333ca, m:897c6c2d); "done"'s onBeginState switches the trigger off (m:4394617b); OnUpdate's loop runs while the
// count is above none and the flag clear (m:aed827b9, m:3c943c70), and StartFX sets the word script to "done" and the
// flag (m:81e7cfb1, m:a369e93e) beside Game.TeachWord (m:56c1fb16). The first learner and a later one by their server ids.
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { ObjectRead, OneTimeBook, Step, applyPlan, mergeVisit, setImage, teachingCall, visitImages } from "../src/sync/oneTime";

const FIRST = 0xff000f7a;
const LATER = 0xff000f7b;
const SANCTUM_WALL = 0x709d2;
const DUSTMAN_WALL = 0x70a02;
const LEVER = 0xaa8c3;
// an object whose own script teaches its presser a spell or a shout
const TEACHER = 0xd2b64;

// a word wall's scripts as the record carries them: the word script's state, its learned flag (place 0) and its
// count of players inside (place 1); the listener's state
type Wall = {
    word: "" | "done";
    learned: boolean;
    inside: number;
    listener: "listening" | "done";
    disabled: boolean;
    // the wall's words by their slot, on or off (other references: no record of the trigger holds them)
    words: boolean[];
    // each player's count of the shout's words (the player's own global)
    counts: Map<number, number>;
    taught: number[];
};

const wall = (words: number): Wall => ({ word: "", learned: false, inside: 0, listener: "listening", disabled: false, words: Array(words).fill(true), counts: new Map(), taught: [] });

const readOf = (w: Wall): ObjectRead => ({
    scripts: [
        { type: "WordWallTriggerScript", state: w.word, flags: 11, vars: [{ k: 5, b: w.learned }, { k: 3, i: w.inside }] },
        { type: "WordWallListener", state: w.listener, flags: 11, vars: [] },
    ],
    disabled: w.disabled,
});

const fromRead = (w: Wall, r: ObjectRead): void => {
    const word = r.scripts[0];
    w.word = word.state === "done" ? "done" : "";
    w.learned = word.vars[0].b === true;
    w.inside = word.vars[1].i ?? 0;
    w.listener = r.scripts[1].state === "done" ? "done" : "listening";
};

// the listener's handlers and the word script's functions, on the owner's copy, for `player`
const startWordWall = (w: Wall): void => {
    if (w.word !== "done") {
        w.inside += 1;
    }
};
const enter = (w: Wall, player: number): void => {
    if (w.listener !== "listening") {
        return;
    }
    if (w.learned) {
        w.listener = "done";
        w.disabled = true;
        return;
    }
    if (w.words.length > 1) {
        const pick = w.counts.get(player) ?? 0;
        w.words = w.words.map((on, slot) => (slot === pick ? on : false));
    }
    startWordWall(w);
};
const leave = (w: Wall): void => {
    if (w.listener !== "listening") {
        return;
    }
    if (w.learned) {
        w.listener = "done";
        w.disabled = true;
        return;
    }
    w.words = w.words.map(() => true);
    w.inside -= 1;
};
// the update loop runs and teaches its player while the count is above none and the flag clear
const loopRuns = (w: Wall): boolean => w.inside > 0 && !w.learned;
const learn = (w: Wall, player: number): void => {
    assert.ok(loopRuns(w), "the wall's loop runs");
    w.word = "done";
    w.learned = true;
    w.taught.push(player);
    w.counts.set(player, (w.counts.get(player) ?? 0) + 1);
};

// the owner's apply carried out on the model: each set over the copy's read, the raised walk-out, and the walk-up
// unless `release` is false
const carryOut = (w: Wall, steps: Step[], player: number, release = true): void => {
    for (const s of steps) {
        if (s.do === "set") {
            fromRead(w, { scripts: setImage(readOf(w).scripts, s.image).scripts, disabled: w.disabled });
        } else if (s.do === "raise-walk-out") {
            leave(w);
        } else if (s.do === "release" && release) {
            enter(w, player);
        }
    }
};

// a player's whole teaching visit at a wall the owner runs: the apply, its walk-up let through with the copy then as
// the visit's pre-image, the loop's TeachWord, its walk-out, and the owner's first quiet read after
const visit = (book: OneTimeBook, w: Wall, object: number, player: number, now: number) => {
    carryOut(w, book.plan(object, player, "walk-up", readOf(w)), player, false);
    book.released(object, player, "walk-up", readOf(w), now);
    enter(w, player);
    learn(w, player);
    assert.ok(book.teach(object, player));
    carryOut(w, book.plan(object, player, "walk-out", readOf(w)), player);
    leave(w);
    book.released(object, player, "walk-out", undefined, now);
    return book.close(object, readOf(w), now + 1000);
};

test("At the Sanctum's wall a visit whose stack taught its player closes at the first quiet read after its walk-out with the player and the pre-image of the fields it changed", () => {
    const book = new OneTimeBook();
    const w = wall(1);
    const book0 = book.close(SANCTUM_WALL, readOf(w), 0);
    assert.equal(book0.mark, undefined);
    const closed = visit(book, w, SANCTUM_WALL, FIRST, 0);
    assert.ok(closed.mark);
    assert.equal(closed.mark.madeFor, FIRST);
    // the word script back from "done" with its flag clear and its count at none, the listener listening, the trigger
    // on: the fields the first visit changed, at their values when its walk-up arrived
    assert.deepEqual(closed.mark.pre, {
        scripts: [
            { type: "WordWallTriggerScript", state: "", vars: [{ at: 0, v: { k: 5, b: false } }, { at: 1, v: { k: 3, i: 0 } }] },
            { type: "WordWallListener", state: "listening", vars: [] },
        ],
        disabled: false,
    });
    assert.deepEqual(book.record(SANCTUM_WALL)?.doneFor, [FIRST]);
    // a read before the walk-out's stack settled closes nothing
    const again = new OneTimeBook();
    const v = wall(1);
    again.released(SANCTUM_WALL, FIRST, "walk-up", readOf(v), 0);
    enter(v, FIRST);
    learn(v, FIRST);
    again.teach(SANCTUM_WALL, FIRST);
    again.released(SANCTUM_WALL, FIRST, "walk-out", undefined, 0);
    const early = again.close(SANCTUM_WALL, readOf(v), 100);
    assert.equal(early.mark, undefined);
    assert.ok(early.again !== undefined && early.again > 100);
});

test("At the Sanctum's wall one player learns and a later learner walks up after: its apply sets the pre-image's fields, raises its walk-out, sets the pre-image again once that stack ends, then lets its walk-up through, and the wall teaches it", () => {
    const book = new OneTimeBook();
    const w = wall(1);
    visit(book, w, SANCTUM_WALL, FIRST, 0);
    assert.equal(w.listener, "done");
    const steps = book.plan(SANCTUM_WALL, LATER, "walk-up", readOf(w));
    assert.deepEqual(steps.map((s) => s.do), ["set", "raise-walk-out", "wait-quiet", "set", "release"]);
    carryOut(w, steps, LATER);
    assert.ok(loopRuns(w));
    learn(w, LATER);
    assert.deepEqual(w.taught, [FIRST, LATER]);
});

test("After the apply and a later learner's walk-up the wall's count of players inside is one, from a first learner's pre-image read before or after its own walk-up", () => {
    for (const preBeforeWalkUp of [true, false]) {
        const book = new OneTimeBook();
        const w = wall(1);
        // the first learner's visit, its pre-image the copy before its walk-up's stack (a guest's held entry) or
        // after it (this game's own player at a trigger no visit had marked)
        const pre = readOf(w);
        enter(w, FIRST);
        book.released(SANCTUM_WALL, FIRST, "walk-up", preBeforeWalkUp ? pre : readOf(w), 0);
        learn(w, FIRST);
        book.teach(SANCTUM_WALL, FIRST);
        leave(w);
        book.released(SANCTUM_WALL, FIRST, "walk-out", undefined, 0);
        assert.ok(book.close(SANCTUM_WALL, readOf(w), 1000).mark);
        carryOut(w, book.plan(SANCTUM_WALL, LATER, "walk-up", readOf(w)), LATER);
        assert.equal(w.inside, 1, `pre-image read ${preBeforeWalkUp ? "before" : "after"} the walk-up`);
        assert.ok(loopRuns(w));
    }
});

test("At Dustman's Cairn's three-word wall a later learner whose word is another than the first learner's: the raised walk-out turns back on the words the first learner's walk-up switched off, so the later learner's own word is lit when its walk-up picks it", () => {
    const book = new OneTimeBook();
    const w = wall(3);
    // the first learner's count is none (the first word); the later learner's is two (the third)
    w.counts.set(FIRST, 2);
    visit(book, w, DUSTMAN_WALL, LATER, 0);
    assert.deepEqual(w.words, [true, false, false]);
    carryOut(w, book.plan(DUSTMAN_WALL, FIRST, "walk-up", readOf(w)), FIRST);
    // its word, the third, on; the two it did not pick off by its own walk-up
    assert.deepEqual(w.words, [false, false, true]);
    assert.equal(w.inside, 1);
    learn(w, FIRST);
    assert.deepEqual(w.taught, [LATER, FIRST]);
});

test("A later learner walks up at the Sanctum's wall 5 s after the first learner's learn, before its walk-out switches the trigger off: the apply comes from the owner's own record of the open visit, the later learner learns, and the first learner's walk-out gets its own image back", () => {
    const book = new OneTimeBook();
    const w = wall(1);
    book.released(SANCTUM_WALL, FIRST, "walk-up", readOf(w), 0);
    enter(w, FIRST);
    learn(w, FIRST);
    assert.ok(book.teach(SANCTUM_WALL, FIRST));
    // no read has closed the first visit: the server holds no record yet
    const steps = book.plan(SANCTUM_WALL, LATER, "walk-up", readOf(w));
    assert.deepEqual(steps.map((s) => s.do), ["set", "raise-walk-out", "wait-quiet", "set", "release"]);
    carryOut(w, steps, LATER);
    book.released(SANCTUM_WALL, LATER, "walk-up", readOf(w), 5000);
    assert.ok(loopRuns(w));
    learn(w, LATER);
    assert.ok(book.teach(SANCTUM_WALL, LATER));
    // the first learner walks out: done, it gets the made image, and the listener's own leave after a learn goes to "done"
    const out = book.plan(SANCTUM_WALL, FIRST, "walk-out", readOf(w));
    assert.deepEqual(out.map((s) => s.do), ["set", "release"]);
    carryOut(w, out.slice(0, 1), FIRST);
    leave(w);
    assert.equal(w.listener, "done");
    book.released(SANCTUM_WALL, FIRST, "walk-out", undefined, 6000);
    const closed = book.close(SANCTUM_WALL, readOf(w), 7000);
    assert.equal(closed.mark?.madeFor, FIRST);
    assert.deepEqual(w.taught, [FIRST, LATER]);
});

test("At Dustman's Cairn's three-word wall the owner's own player learns and stays inside, and another player walks up: its walk-up picks its own next word, and the first learner's walk-out before its learn leaves its visit running, so it learns that word", () => {
    const book = new OneTimeBook();
    const w = wall(3);
    // the owner's own player knows the shout's first word (its pick the second slot); the other player two (the third)
    w.counts.set(FIRST, 1);
    w.counts.set(LATER, 2);
    // the owner's own player's walk-up at an unmarked wall runs as the engine's own and opens its visit
    book.released(DUSTMAN_WALL, FIRST, "walk-up", readOf(w), 0);
    enter(w, FIRST);
    assert.deepEqual(w.words, [false, true, false]);
    learn(w, FIRST);
    assert.ok(book.teach(DUSTMAN_WALL, FIRST));
    // the other player's relayed walk-up while the first learner stays inside
    carryOut(w, book.plan(DUSTMAN_WALL, LATER, "walk-up", readOf(w)), LATER);
    book.released(DUSTMAN_WALL, LATER, "walk-up", readOf(w), 2000);
    assert.deepEqual(w.words, [false, false, true]);
    assert.ok(loopRuns(w));
    // the first learner walks out before the other player's look reaches its learn: a released walk-out runs the
    // listener's leave on the owner's copy, any other step leaves the copy as it is
    for (const s of book.plan(DUSTMAN_WALL, FIRST, "walk-out", readOf(w))) {
        if (s.do === "set") {
            fromRead(w, { scripts: setImage(readOf(w).scripts, s.image).scripts, disabled: w.disabled });
        } else if (s.do === "release") {
            leave(w);
        }
    }
    assert.equal(w.listener, "listening");
    assert.ok(!w.disabled);
    assert.deepEqual(w.words, [false, false, true]);
    assert.ok(loopRuns(w), "the other player's visit still runs its loop");
    learn(w, LATER);
    assert.deepEqual(w.taught, [FIRST, LATER]);
});

// a player's walk-out at the owner: the plan's set steps over the copy, and the listener's leave with the book told
// when the plan lets it through; any other step leaves the copy as it is
const walkOut = (book: OneTimeBook, w: Wall, object: number, player: number, now: number): void => {
    for (const s of book.plan(object, player, "walk-out", readOf(w))) {
        if (s.do === "set") {
            fromRead(w, { scripts: setImage(readOf(w).scripts, s.image).scripts, disabled: w.disabled });
        } else if (s.do === "release") {
            leave(w);
            book.released(object, player, "walk-out", undefined, now);
        }
    }
};

test("At Dustman's Cairn's three-word wall the first learner walks out, another player walks up, and the first learner walks back up before that player's learn: the walk-back leaves the other player's word lit and its loop running, so it learns that word", () => {
    const book = new OneTimeBook();
    const w = wall(3);
    w.counts.set(FIRST, 1);
    w.counts.set(LATER, 2);
    visit(book, w, DUSTMAN_WALL, FIRST, 0);
    carryOut(w, book.plan(DUSTMAN_WALL, LATER, "walk-up", readOf(w)), LATER);
    book.released(DUSTMAN_WALL, LATER, "walk-up", readOf(w), 2000);
    assert.deepEqual(w.words, [false, false, true]);
    assert.ok(loopRuns(w));
    // the walk-back leaves the copy as the other player's visit holds it (the model's disabled flag is the first
    // learner's walk-out's: a set image does not carry it here)
    const held = JSON.stringify({ read: readOf(w), words: w.words });
    carryOut(w, book.plan(DUSTMAN_WALL, FIRST, "walk-up", readOf(w)), FIRST);
    assert.equal(w.listener, "listening");
    assert.equal(JSON.stringify({ read: readOf(w), words: w.words }), held);
    assert.deepEqual(w.words, [false, false, true]);
    assert.ok(loopRuns(w), "the other player's visit still runs its loop");
    learn(w, LATER);
    assert.deepEqual(w.taught, [FIRST, LATER]);
});

test("A first learner's walk-out while another player's visit runs on the copy ends with that visit: after its taught walk-out the first learner's visit is marked first with the wall as the learn left it, and after an untaught one it stays open until its own next walk-out", () => {
    const taughtThen = (laterLearns: boolean) => {
        const book = new OneTimeBook();
        const w = wall(3);
        w.counts.set(FIRST, 1);
        w.counts.set(LATER, 2);
        book.released(DUSTMAN_WALL, FIRST, "walk-up", readOf(w), 0);
        enter(w, FIRST);
        learn(w, FIRST);
        assert.ok(book.teach(DUSTMAN_WALL, FIRST));
        carryOut(w, book.plan(DUSTMAN_WALL, LATER, "walk-up", readOf(w)), LATER);
        book.released(DUSTMAN_WALL, LATER, "walk-up", readOf(w), 2000);
        walkOut(book, w, DUSTMAN_WALL, FIRST, 3000);
        assert.ok(loopRuns(w), "the other player's visit still runs its loop");
        if (laterLearns) {
            learn(w, LATER);
            assert.ok(book.teach(DUSTMAN_WALL, LATER));
        }
        walkOut(book, w, DUSTMAN_WALL, LATER, 4000);
        return { book, w };
    };
    const taught = taughtThen(true);
    const first = taught.book.close(DUSTMAN_WALL, readOf(taught.w), 5000);
    assert.equal(first.mark?.madeFor, FIRST);
    assert.notEqual(first.again, undefined);
    assert.equal(taught.w.listener, "done");
    const second = taught.book.close(DUSTMAN_WALL, readOf(taught.w), 6000);
    assert.equal(second.mark?.madeFor, LATER);
    assert.deepEqual(taught.book.record(DUSTMAN_WALL)?.doneFor, [FIRST, LATER]);
    // the other player walks out untaught: the copy holds the pre-image again, and the first learner's visit is not
    // marked from it; its walk-back and walk-out close it with the wall done
    const untaught = taughtThen(false);
    const none = untaught.book.close(DUSTMAN_WALL, readOf(untaught.w), 5000);
    assert.equal(none.mark, undefined);
    carryOut(untaught.w, untaught.book.plan(DUSTMAN_WALL, FIRST, "walk-up", readOf(untaught.w)), FIRST);
    untaught.book.released(DUSTMAN_WALL, FIRST, "walk-up", readOf(untaught.w), 6000);
    walkOut(untaught.book, untaught.w, DUSTMAN_WALL, FIRST, 7000);
    const closed = untaught.book.close(DUSTMAN_WALL, readOf(untaught.w), 8000);
    assert.equal(closed.mark?.madeFor, FIRST);
    assert.equal(untaught.w.listener, "done");
    assert.deepEqual(untaught.w.taught, [FIRST]);
});

test("A player who learned walks back to the wall: it gets the made image and no walk-out, and the wall stays done for it", () => {
    const book = new OneTimeBook();
    const w = wall(1);
    visit(book, w, SANCTUM_WALL, FIRST, 0);
    const steps = book.plan(SANCTUM_WALL, FIRST, "walk-up", readOf(w));
    assert.deepEqual(steps.map((s) => s.do), ["set", "release"]);
    carryOut(w, steps, FIRST);
    assert.equal(w.listener, "done");
    assert.ok(!loopRuns(w));
    assert.deepEqual(applyPlan(book.record(SANCTUM_WALL), FIRST, "walk-up").map((s) => s.do), ["set", "release"]);
});

test("A world object worked by one player stays as that player left it for the next: a visit that taught nothing marks nothing", () => {
    const book = new OneTimeBook();
    const pulled = (state: string): ObjectRead => ({ scripts: [{ type: "defaultPuzzleLever", state, flags: 11, vars: [] }], disabled: false });
    book.released(LEVER, FIRST, "press", pulled("up"), 0);
    const closed = book.close(LEVER, pulled("down"), 5000);
    assert.equal(closed.mark, undefined);
    assert.equal(closed.again, undefined);
    assert.equal(book.record(LEVER), undefined);
    assert.ok(!book.marked(LEVER));
    assert.deepEqual(book.plan(LEVER, LATER, "press", pulled("down")).map((s) => s.do), ["release"]);
});

test("The mark rides Game.TeachWord, Actor.AddSpell and Actor.AddShout on the visit's player, a forward's acting player or this game's own, by the calling object; any other call marks nothing", () => {
    const base = { args: [], caller: "WordWallTriggerScript", handler: "StartFX", latent: false, stackId: 7 };
    // a guest's word the host forwards from its acting scope, the cause the relayed entry's trigger
    assert.deepEqual(
        teachingCall({ ...base, cls: "Game", fn: "TeachWord", kind: "forward", self: 0x14, callerSelf: SANCTUM_WALL, acting: LATER, cause: { kind: 6, form: SANCTUM_WALL, n: 3 } }, FIRST),
        { object: SANCTUM_WALL, player: LATER },
    );
    // the host's own player's word and spell, queued as its own row
    assert.deepEqual(teachingCall({ ...base, cls: "Game", fn: "TeachWord", kind: "state", self: 0x14, callerSelf: SANCTUM_WALL }, FIRST), { object: SANCTUM_WALL, player: FIRST });
    assert.deepEqual(teachingCall({ ...base, cls: "Actor", fn: "AddSpell", kind: "state", self: 0x14, callerSelf: TEACHER }, FIRST), { object: TEACHER, player: FIRST });
    assert.deepEqual(teachingCall({ ...base, cls: "actor", fn: "addshout", kind: "forward", self: 0x14, callerSelf: 0, acting: LATER, cause: { kind: 6, form: TEACHER, n: 1 } }, FIRST), { object: TEACHER, player: LATER });
    // a door, a stage, a global's count, an item: nothing taught
    assert.equal(teachingCall({ ...base, cls: "ObjectReference", fn: "SetOpen", kind: "state", self: LEVER, callerSelf: LEVER }, FIRST), undefined);
    assert.equal(teachingCall({ ...base, cls: "GlobalVariable", fn: "SetValue", kind: "forward", self: 0x7096d, callerSelf: SANCTUM_WALL, acting: LATER }, FIRST), undefined);
    assert.equal(teachingCall({ ...base, cls: "ObjectReference", fn: "AddItem", kind: "state", self: 0x14, callerSelf: LEVER }, FIRST), undefined);
    // no calling object: no visit to mark
    assert.equal(teachingCall({ ...base, cls: "Game", fn: "TeachWord", kind: "state", self: 0x14, callerSelf: 0 }, FIRST), undefined);
});

test("An object is held for the apply once it holds a record or a visit of it has taught", () => {
    const book = new OneTimeBook();
    const w = wall(1);
    assert.ok(!book.marked(SANCTUM_WALL));
    book.released(SANCTUM_WALL, FIRST, "walk-up", readOf(w), 0);
    assert.ok(!book.marked(SANCTUM_WALL));
    book.teach(SANCTUM_WALL, FIRST);
    assert.ok(book.marked(SANCTUM_WALL));
    const served = new OneTimeBook();
    served.setRecord(DUSTMAN_WALL, { pre: { scripts: [{ type: "WordWallTriggerScript", state: "", vars: [] }] }, made: { scripts: [{ type: "WordWallTriggerScript", state: "done", vars: [] }] }, doneFor: [LATER] });
    assert.ok(served.marked(DUSTMAN_WALL));
});

test("The fields a visit changed follow each script by its exact type, a held field keeps its first pre value, and a later visit's new field joins the record", () => {
    const read = (word: string, flag: boolean, count: number, extra: boolean): ObjectRead => ({
        scripts: [
            { type: "WordWallTriggerScript", state: word, flags: 11, vars: [{ k: 5, b: flag }, { k: 3, i: count }] },
            ...(extra ? [{ type: "SomeOtherScript", state: "", flags: 11, vars: [] }] : []),
        ],
        disabled: false,
    });
    // a script the walk-up's read lacked changes nothing of the visit
    const one = visitImages(read("", false, 0, false), read("done", true, 0, true));
    assert.deepEqual(one.pre.scripts, [{ type: "WordWallTriggerScript", state: "", vars: [{ at: 0, v: { k: 5, b: false } }] }]);
    // a first visit changed the flag alone; a later one changed the state and the count: the flag keeps its first pre
    // value, the state and the count join, and a field of a script no longer attached is left out of the made image
    const first = mergeVisit(undefined, { scripts: [{ type: "WordWallTriggerScript", vars: [{ at: 0, v: { k: 5, b: false } }] }] }, read("", true, 0, false), FIRST);
    const later = mergeVisit(first, { scripts: [{ type: "WordWallTriggerScript", state: "", vars: [{ at: 0, v: { k: 5, b: true } }, { at: 1, v: { k: 3, i: 0 } }] }, { type: "GoneScript", state: "a", vars: [] }] }, read("done", true, 1, false), LATER);
    assert.deepEqual(later.pre.scripts[0], { type: "WordWallTriggerScript", state: "", vars: [{ at: 0, v: { k: 5, b: false } }, { at: 1, v: { k: 3, i: 0 } }] });
    assert.deepEqual(later.made.scripts, [{ type: "WordWallTriggerScript", state: "done", vars: [{ at: 0, v: { k: 5, b: true } }, { at: 1, v: { k: 3, i: 1 } }] }]);
    assert.deepEqual(later.doneFor, [FIRST, LATER]);
    // an image naming a script the copy does not carry sets nothing of it, said
    const set = setImage(read("", false, 0, false).scripts, { scripts: [{ type: "GoneScript", state: "a", vars: [] }] });
    assert.deepEqual(set.left, ["GoneScript (not attached)"]);
});

test("A walk-up while its player's visit stands open goes on from the first pre-image, and an object keeps sixteen open visits at most", () => {
    const book = new OneTimeBook();
    const w = wall(1);
    book.released(SANCTUM_WALL, FIRST, "walk-up", readOf(w), 0);
    enter(w, FIRST);
    book.released(SANCTUM_WALL, FIRST, "walk-up", readOf(w), 100);
    learn(w, FIRST);
    book.teach(SANCTUM_WALL, FIRST);
    book.released(SANCTUM_WALL, FIRST, "walk-out", undefined, 200);
    const closed = book.close(SANCTUM_WALL, readOf(w), 1000);
    // the pre-image is the first walk-up's: the count at none
    assert.deepEqual(closed.mark?.pre.scripts[0].vars, [{ at: 0, v: { k: 5, b: false } }, { at: 1, v: { k: 3, i: 0 } }]);
    const crowd = new OneTimeBook();
    for (let p = 0; p < 17; p++) {
        crowd.released(SANCTUM_WALL, FIRST + p, "walk-up", readOf(w), 0);
    }
    // the oldest visit went: its player's teaching call finds none
    assert.ok(!crowd.teach(SANCTUM_WALL, FIRST));
    assert.ok(crowd.teach(SANCTUM_WALL, FIRST + 16));
    crowd.clear();
    assert.ok(!crowd.teach(SANCTUM_WALL, FIRST + 16));
});
