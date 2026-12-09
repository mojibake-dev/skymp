import { ScriptImage, ScriptImageScript, ScriptObjectState, ScriptVar } from "../services/messages/scriptStateTypes";

// ADR-097 decision 2: a world object's one-time work is the player's whose
// visit taught that player something it keeps. A visit is a player's stay
// at the object: from its walk-up (a trigger's enter) to its walk-out (the
// leave), or, for a press, the press's own stacks. A visit taught when a
// stack of it called Game.TeachWord, Actor.AddSpell or Actor.AddShout on its
// player (the seam's batch names the call, its calling object and its
// player). The object's owner, the game that runs its scripts, keeps here:
// - each open visit's pre-image, the object as it stood when the visit's
//   walk-up was let through (after the apply below), and whether it taught
// - the object's one-time record: the fields the marked visits changed
//   (a script's state, a variable by its place, the object's own disabled
//   flag), their values before the first visit that changed them (`pre`),
//   their values as the latest marked visit left them (`made`), and the
//   players done; the server's copy arrives with the record's serve
// At the visit's end, the owner's first quiet read after its walk-out (or its
// press's stacks), a taught visit's read names its player (madeFor) and
// carries the pre-image's values of the fields it changed. Before a stack
// starts on the object for a player, the owner sets that player's image: the
// made values for a player done, the pre values for any other; for another
// player's walk-up at an object with trigger events it raises that player's
// walk-out on the owner's copy first, then sets the pre values again once
// that stack has ended, so the object's own scripts turn back on what an
// earlier visit's walk-up turned off elsewhere and keep none of the walk-out's
// writes to the record (its count of players inside among them), then lets the
// walk-up through. While the copy holds a player's open visit that has taught
// nothing, another player's walk-out, or the walk-up of a player done, never
// reaches the copy: that player's own walk-up there was taken over by the
// holder's, and its image would end the holder's visit; a dropped walk-out's
// open visit ends with the holder's taught walk-out, or stays open until its
// own next walk-out when the holder's taught nothing. Pure: reads in, plans
// and marks out; the service makes the calls.

// the object as a read holds it: its scripts and its own disabled flag
export type ObjectRead = { scripts: ScriptObjectState[]; disabled: boolean };

// the object's one-time record
export type OneTimeRecord = { pre: ScriptImage; made: ScriptImage; doneFor: number[] };

// one step of the apply before a player's stack
export type Step =
    | { do: "set"; image: ScriptImage }
    | { do: "raise-walk-out" }
    | { do: "wait-quiet" }
    | { do: "release" }
    | { do: "drop" };

// the event a player's stack starts from: a trigger's walk-up or walk-out,
// or a press
export type StackStart = "walk-up" | "walk-out" | "press";

// the natives whose call on a player teaches that player something it keeps
// (ADR-097 decision 2's scope B): a word, a spell, a shout
const TEACHING: ReadonlyArray<[string, string]> = [
    ["game", "teachword"],
    ["actor", "addspell"],
    ["actor", "addshout"],
];

// this game's own player, and where the server's forms begin
const PLAYER_ID = 0x14;
const FIRST_SERVER_ID = 0xff000000;

// a call of the seam's batch as the mark reads it
export type BatchCall = {
    cls: string;
    fn: string;
    kind: string;
    self: number;
    callerSelf?: number;
    cause?: { kind: number; form: number; n: number };
    acting?: number;
};

// whether a native is one of the teaching ones, by its class and name
export const isTeachingNative = (cls: string, fn: string): boolean => {
    const c = String(cls).toLowerCase();
    const f = String(fn).toLowerCase();
    return TEACHING.some(([tc, tf]) => tc === c && tf === f);
};

// a teaching call's object (the calling script's reference, else the
// reference a relayed entry or press named as the call's cause, kind 6) and
// player (the acting player a forward names, else this game's own player
// for a call on it, `own` its server id); undefined for any other call
export const teachingCall = (call: BatchCall, own: number): { object: number; player: number } | undefined => {
    if (!isTeachingNative(call.cls, call.fn)) {
        return undefined;
    }
    let player = 0;
    if (call.kind === "forward" && typeof call.acting === "number" && call.acting >= FIRST_SERVER_ID) {
        player = call.acting;
    } else if (call.kind === "state" && call.self === PLAYER_ID && own > 0) {
        player = own;
    }
    let object = typeof call.callerSelf === "number" ? call.callerSelf : 0;
    if ((object === 0 || object >= FIRST_SERVER_ID) && call.cause && call.cause.kind === 6) {
        object = call.cause.form;
    }
    if (player === 0 || object === 0 || object >= FIRST_SERVER_ID) {
        return undefined;
    }
    return { object, player };
};

// two values the same: their kind and every field a record carries
const sameVar = (a: ScriptVar | undefined, b: ScriptVar | undefined): boolean => JSON.stringify(a ?? null) === JSON.stringify(b ?? null);

// the fields a visit changed, from its pre-image `before` to `after`: each
// script by its exact type, its state where it moved, each variable by its
// place where its value moved, and the object's own disabled flag where it
// moved; `pre` their values before, `made` after
export const visitImages = (before: ObjectRead, after: ObjectRead): { pre: ScriptImage; made: ScriptImage } => {
    const pre: ScriptImage = { scripts: [] };
    const made: ScriptImage = { scripts: [] };
    for (const now of after.scripts) {
        const was = before.scripts.find((s) => s.type === now.type);
        if (!was) {
            continue;
        }
        const p: ScriptImageScript = { type: now.type, vars: [] };
        const m: ScriptImageScript = { type: now.type, vars: [] };
        if (was.state !== now.state) {
            p.state = was.state;
            m.state = now.state;
        }
        const n = Math.min(was.vars.length, now.vars.length);
        for (let at = 0; at < n; at++) {
            if (!sameVar(was.vars[at], now.vars[at])) {
                p.vars.push({ at, v: was.vars[at] });
                m.vars.push({ at, v: now.vars[at] });
            }
        }
        if (p.state !== undefined || p.vars.length > 0) {
            pre.scripts.push(p);
            made.scripts.push(m);
        }
    }
    if (before.disabled !== after.disabled) {
        pre.disabled = before.disabled;
        made.disabled = after.disabled;
    }
    return { pre, made };
};

// a marked visit taken into the record, as the server takes it: the
// visit's pre-image adds each field the record does not hold yet (a held
// field keeps its pre value), `made` is every held field's value in `after`,
// and the player joins the players done once
export const mergeVisit = (record: OneTimeRecord | undefined, pre: ScriptImage, after: ObjectRead, player: number): OneTimeRecord => {
    const kept: ScriptImage = record ? JSON.parse(JSON.stringify(record.pre)) : { scripts: [] };
    for (const s of pre.scripts) {
        const into = kept.scripts.find((k) => k.type === s.type);
        if (!into) {
            kept.scripts.push(JSON.parse(JSON.stringify(s)));
            continue;
        }
        if ((into.state === undefined || into.state === null) && s.state !== undefined && s.state !== null) {
            into.state = s.state;
        }
        for (const v of s.vars) {
            if (!into.vars.some((w) => w.at === v.at)) {
                into.vars.push(JSON.parse(JSON.stringify(v)));
            }
        }
    }
    if ((kept.disabled === undefined || kept.disabled === null) && typeof pre.disabled === "boolean") {
        kept.disabled = pre.disabled;
    }
    const made: ScriptImage = { scripts: [] };
    for (const field of kept.scripts) {
        const read = after.scripts.find((s) => s.type === field.type);
        if (!read) {
            continue;
        }
        const m: ScriptImageScript = { type: field.type, vars: [] };
        if (typeof field.state === "string") {
            m.state = read.state;
        }
        for (const v of field.vars) {
            if (v.at < read.vars.length) {
                m.vars.push({ at: v.at, v: read.vars[v.at] });
            }
        }
        made.scripts.push(m);
    }
    if (typeof kept.disabled === "boolean") {
        made.disabled = after.disabled;
    }
    const doneFor = record ? record.doneFor.slice() : [];
    if (!doneFor.includes(player)) {
        doneFor.push(player);
    }
    return { pre: kept, made, doneFor };
};

// whether a record holds any field
const holdsFields = (record: OneTimeRecord | undefined): record is OneTimeRecord =>
    !!record && (record.pre.scripts.some((s) => typeof s.state === "string" || s.vars.length > 0) || typeof record.pre.disabled === "boolean");

// the image `player` gets: the made values for a player done, the pre values
// for any other; undefined when the record holds no field
export const imageFor = (record: OneTimeRecord | undefined, player: number): { image: ScriptImage; done: boolean } | undefined => {
    if (!holdsFields(record)) {
        return undefined;
    }
    const done = record.doneFor.includes(player);
    return { image: done ? record.made : record.pre, done };
};

// an image set over a read of the object's scripts: each script it names,
// found by its exact type, takes the image's state where it names one and
// each variable at its place; every other script, state and place stays
// the read's own. The read is not written. `left` says what the image named
// that the copy lacks: a script not attached, a place past its variables
export const setImage = (scripts: ScriptObjectState[], image: ScriptImage): { scripts: ScriptObjectState[]; left: string[] } => {
    const out = scripts.map((s) => ({ ...s, vars: s.vars.slice() }));
    const left: string[] = [];
    for (const s of image.scripts) {
        const n = out.findIndex((o) => o.type === s.type);
        if (n === -1) {
            left.push(`${s.type} (not attached)`);
            continue;
        }
        if (typeof s.state === "string") {
            out[n] = { ...out[n], state: s.state };
        }
        for (const v of s.vars) {
            if (v.at >= out[n].vars.length) {
                left.push(`${s.type}'s variable ${v.at} (not declared)`);
                continue;
            }
            out[n].vars[v.at] = v.v;
        }
    }
    return { scripts: out, left };
};

// the apply before `player`'s stack: nothing but the release for an object
// with no field held; the made values for a player done; for any other
// player the pre values, and before a walk-up the object's own walk-out
// raised for that player, then, once that stack has ended, the pre values
// again, so the walk-out keeps only what it did outside the record
export const applyPlan = (record: OneTimeRecord | undefined, player: number, start: StackStart): Step[] => {
    const mine = imageFor(record, player);
    if (!mine) {
        return [{ do: "release" }];
    }
    if (mine.done || start !== "walk-up") {
        return [{ do: "set", image: mine.image }, { do: "release" }];
    }
    return [
        { do: "set", image: mine.image },
        { do: "raise-walk-out" },
        { do: "wait-quiet" },
        { do: "set", image: mine.image },
        { do: "release" },
    ];
};

// a visit's end waits at least this long after its walk-out or press was
// let through, so the read that closes it follows the stack it started
// (UNMEASURED: a press's arm, ActingScope kArmMs, is 2 s; a leave's stack
// runs within frames)
export const WALK_OUT_SETTLE_MS = 250;
export const PRESS_SETTLE_MS = 2000;
// the visits one object keeps open at most
const VISITS_PER_OBJECT = 16;

// `after`: the holder whose open visit a dropped walk-out of this visit's
// player waits on
type Visit = { player: number; pre: ObjectRead | undefined; taught: boolean; endsAt: number; after?: number };

// a visit's end: its player and the pre-image's values of the fields it
// changed, and whether another ended visit waits for a later read
export type VisitMark = { madeFor: number; pre: ScriptImage };

// the owner's book of one-time work, by object: its record, its open
// visits, and the player whose image its copy holds
export class OneTimeBook {
    // the server's record of the object (a serve's images), replacing the
    // one kept
    setRecord(object: number, record: OneTimeRecord): void {
        this.records.set(object, record);
    }

    record(object: number): OneTimeRecord | undefined {
        return this.records.get(object);
    }

    // whether the object's own player's events are held for the apply: it
    // holds a record, or a visit of it has taught
    marked(object: number): boolean {
        return holdsFields(this.records.get(object)) || (this.visits.get(object) ?? []).some((v) => v.taught);
    }

    // the apply before `player`'s stack on `object`, `read` the copy now (a
    // quiet read): the open taught visit of the player whose image the copy
    // holds (any open taught visit when no image was set yet) is taken into
    // the record at this read first, its made values the copy's now, so an
    // apply asked while a visit is open is computed from the owner's own
    // visit record, and that visit's own player, done, gets its image back
    plan(object: number, player: number, start: StackStart, read: ObjectRead): Step[] {
        const holder = this.holders.get(object);
        const open = this.visits.get(object) ?? [];
        for (const v of open) {
            if ((holder === undefined || v.player === holder) && v.taught && v.pre) {
                const changed = visitImages(v.pre, read);
                this.records.set(object, mergeVisit(this.records.get(object), changed.pre, read, v.player));
            }
        }
        // the copy holds another player's open visit that has taught nothing:
        // a walk-out, or a done player's walk-up, is dropped
        const held = holder !== undefined && holder !== player && open.some((v) => v.player === holder && v.endsAt === 0 && !v.taught);
        if (held && (start === "walk-out" || (start === "walk-up" && imageFor(this.records.get(object), player)?.done === true))) {
            if (start === "walk-out") {
                for (const v of open) {
                    if (v.player === player && v.endsAt === 0) {
                        v.after = holder;
                    }
                }
            }
            return [{ do: "drop" }];
        }
        return applyPlan(this.records.get(object), player, start);
    }

    // the apply landed and `player`'s stack is let through: the copy holds
    // its image; a walk-up opens its visit with `read` as its pre-image
    // (undefined: the next quiet read's), a press opens one that ends with
    // the press's own stacks, a walk-out ends its open visit
    released(object: number, player: number, start: StackStart, read: ObjectRead | undefined, now: number): void {
        this.holders.set(object, player);
        const open = this.visits.get(object) ?? [];
        if (start === "walk-out") {
            // the visits whose dropped walk-out waits on this one end with it
            // when it taught, else wait for their own next walk-out
            const taught = open.some((v) => v.player === player && v.endsAt === 0 && v.taught);
            for (const v of open) {
                if (v.player === player && v.endsAt === 0) {
                    v.endsAt = now + WALK_OUT_SETTLE_MS;
                } else if (v.after === player && v.endsAt === 0) {
                    if (taught) {
                        v.endsAt = now + WALK_OUT_SETTLE_MS;
                    }
                    v.after = undefined;
                }
            }
            return;
        }
        const ends = start === "press" ? now + PRESS_SETTLE_MS : 0;
        const again = open.find((v) => v.player === player && v.endsAt === 0);
        if (again) {
            // a walk-up while its visit stands open (a repeated enter): the
            // visit goes on from its first pre-image
            again.endsAt = ends;
            return;
        }
        if (open.length >= VISITS_PER_OBJECT) {
            open.shift();
        }
        open.push({ player, pre: read, taught: false, endsAt: ends });
        this.visits.set(object, open);
    }

    // a teaching call for `player` on `object`: its open visit taught;
    // false when none stands open
    teach(object: number, player: number): boolean {
        const v = (this.visits.get(object) ?? []).find((w) => w.player === player);
        if (!v) {
            return false;
        }
        v.taught = true;
        return true;
    }

    // a quiet read of the object: a visit with no pre-image takes it as its
    // own; each visit whose end is due closes, an untaught one dropped, the
    // first taught one marked and taken into the record (one a read: the
    // read names one player); `again`, the time a later read is due for a
    // visit still ending, undefined for none
    close(object: number, read: ObjectRead, now: number): { mark: VisitMark | undefined; again: number | undefined } {
        const open = this.visits.get(object);
        if (!open) {
            return { mark: undefined, again: undefined };
        }
        let mark: VisitMark | undefined;
        const kept: Visit[] = [];
        for (const v of open) {
            if (!v.pre) {
                v.pre = read;
            }
            if (v.endsAt === 0 || now < v.endsAt || (v.taught && mark)) {
                kept.push(v);
                continue;
            }
            if (!v.taught) {
                continue;
            }
            const changed = visitImages(v.pre, read);
            this.records.set(object, mergeVisit(this.records.get(object), changed.pre, read, v.player));
            mark = { madeFor: v.player, pre: changed.pre };
        }
        if (kept.length > 0) {
            this.visits.set(object, kept);
        } else {
            this.visits.delete(object);
        }
        const ending = kept.filter((v) => v.endsAt !== 0).map((v) => Math.max(v.endsAt, now + 1));
        return { mark, again: ending.length > 0 ? Math.min(...ending) : undefined };
    }

    // a new connection: the server serves its records again
    clear(): void {
        this.records.clear();
        this.visits.clear();
        this.holders.clear();
    }

    private records = new Map<number, OneTimeRecord>();
    private visits = new Map<number, Visit[]>();
    private holders = new Map<number, number>();
}
