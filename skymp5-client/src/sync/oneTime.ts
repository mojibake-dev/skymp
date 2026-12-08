import { ScriptImage, ScriptObjectState } from "../services/messages/scriptStateTypes";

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
// walk-up through. Pure: reads in, plans and marks out; the service makes
// the calls.

// the object as a read holds it: its scripts and its own disabled flag
export type ObjectRead = { scripts: ScriptObjectState[]; disabled: boolean };

// the object's one-time record
export type OneTimeRecord = { pre: ScriptImage; made: ScriptImage; doneFor: number[] };

// one step of the apply before a player's stack
export type Step =
    | { do: "set"; image: ScriptImage }
    | { do: "raise-walk-out" }
    | { do: "wait-quiet" }
    | { do: "release" };

// the event a player's stack starts from: a trigger's walk-up or walk-out,
// or a press
export type StackStart = "walk-up" | "walk-out" | "press";

// this game's own player
const PLAYER_ID = 0x14;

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

// a teaching call's object and player; none marks anything yet
export const teachingCall = (call: BatchCall, own: number): { object: number; player: number } | undefined => {
    void call;
    void own;
    void PLAYER_ID;
    return undefined;
};

// the fields a visit changed: none yet
export const visitImages = (before: ObjectRead, after: ObjectRead): { pre: ScriptImage; made: ScriptImage } => {
    void before;
    void after;
    return { pre: { scripts: [] }, made: { scripts: [] } };
};

// a marked visit taken into the record: nothing taken yet
export const mergeVisit = (record: OneTimeRecord | undefined, pre: ScriptImage, after: ObjectRead, player: number): OneTimeRecord => {
    void pre;
    void after;
    void player;
    return record ?? { pre: { scripts: [] }, made: { scripts: [] }, doneFor: [] };
};

// the image a player gets: none yet
export const imageFor = (record: OneTimeRecord | undefined, player: number): { image: ScriptImage; done: boolean } | undefined => {
    void record;
    void player;
    return undefined;
};

// an image set over a read: the read as it stands
export const setImage = (scripts: ScriptObjectState[], image: ScriptImage): { scripts: ScriptObjectState[]; left: string[] } => {
    void image;
    return { scripts, left: [] };
};

// the apply before a player's stack: the stack let through as it stands
export const applyPlan = (record: OneTimeRecord | undefined, player: number, start: StackStart): Step[] => {
    void record;
    void player;
    void start;
    return [{ do: "release" }];
};

export const WALK_OUT_SETTLE_MS = 250;
export const PRESS_SETTLE_MS = 2000;

export type VisitMark = { madeFor: number; pre: ScriptImage };

// the owner's book of one-time work: nothing kept yet
export class OneTimeBook {
    setRecord(object: number, record: OneTimeRecord): void {
        this.records.set(object, record);
    }

    record(object: number): OneTimeRecord | undefined {
        return this.records.get(object);
    }

    marked(object: number): boolean {
        void object;
        return false;
    }

    plan(object: number, player: number, start: StackStart, read: ObjectRead): Step[] {
        void object;
        void read;
        return applyPlan(undefined, player, start);
    }

    released(object: number, player: number, start: StackStart, read: ObjectRead | undefined, now: number): void {
        void object;
        void player;
        void start;
        void read;
        void now;
    }

    teach(object: number, player: number): boolean {
        void object;
        void player;
        return false;
    }

    close(object: number, read: ObjectRead, now: number): { mark: VisitMark | undefined; again: number | undefined } {
        void object;
        void read;
        void now;
        return { mark: undefined, again: undefined };
    }

    awaitsPre(object: number): boolean {
        void object;
        return false;
    }

    clear(): void {
        this.records.clear();
    }

    private records = new Map<number, OneTimeRecord>();
}
