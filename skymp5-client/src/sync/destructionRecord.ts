// A reference's destruction record as a game holds it: its stage and its destroyed flag. A rise (a stage reached, the
// flag set) is reported by any game whose engine reached it (DestructionStage, TrapResultService). The record moves back
// by its owner's script alone: ClearDestruction takes the stage to none and SetDestroyed(false) lifts the flag, as an ore
// vein's reset does. Those two go to the server as the record's writes (ScriptCallService's record rows), and every
// other game runs the same native on its own copy. JS state alone
export interface Destruction {
  stage: number;
  destroyed: boolean;
}

const CLEAR = 'cleardestruction';
const SET_DESTROYED = 'setdestroyed';

// whether a batched call of the destruction family is queued for the server as its owner's write. A flag set is a
// rise: it is reported as the step it is, by this game or any other that reached it, and never queued here
export const queuesWrite = (fn: string, args: readonly unknown[]): boolean => {
  const name = fn.toLowerCase();
  return name === CLEAR || (name === SET_DESTROYED && args[0] === false);
};

// the piece of the record a write sets (the fold's key with its self): a reset's two calls in one frame are two
// pieces, and neither drops the other; undefined for any other native
export const destructionSlot = (fn: string): string | undefined => {
  const name = fn.toLowerCase();
  if (name === CLEAR) {
    return 'cleared';
  }
  return name === SET_DESTROYED ? 'destroyed' : undefined;
};

// what a game knows of a reference after a write, its own script's or one the server relayed: each call changes its
// own half. A reference the game knew nothing of is whole
export const afterWrite = (
  known: Destruction | undefined,
  fn: string,
  on: boolean,
): Destruction => {
  const before = known ?? { stage: 0, destroyed: false };
  const name = fn.toLowerCase();
  if (name === CLEAR) {
    return { stage: 0, destroyed: before.destroyed };
  }
  return name === SET_DESTROYED
    ? { stage: before.stage, destroyed: on }
    : before;
};

export interface ServedPlan {
  // the copy stands past the record's stage: its destruction is cleared first (the apply then climbs to the record's)
  clear: boolean;
  // the copy holds a destroyed flag the record lacks
  lift: boolean;
}

// a served record is the record as it stands, in both directions: what a copy at `here` undoes to stand with it. A
// game keeps its copy of a reference while it runs, so a copy that was spent when the game left can be behind an
// owner's reset when it comes back
export const servedPlan = (
  here: Destruction,
  served: Destruction,
): ServedPlan => {
  return {
    clear: here.stage > served.stage,
    lift: here.destroyed && !served.destroyed,
  };
};
