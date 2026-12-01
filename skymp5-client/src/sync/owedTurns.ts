// The turns a host's own graph is owed on a puzzle pillar (ObjectAnimationService's playOwed), when this game was
// not showing them: the pillar's 3D was not loaded, or its graph slept with this game's player far off. Played one
// after another once the player arrives, they show the pillar turning through every side the other player already
// turned it past. They are settled without a play instead: the graph is put on the side the last turn leaves it
// on, and only a turn no jump can stand for is still played.
//
// The pillar's graph (Behavior00 under RuinsPuzzlePillar01.hkx, a static read): Trigger0N turns it from side N to
// the next and raises Turned0N at the turn's end, StartState02 and StartState03 put it on side 2 or 3 from any
// state, and nothing but the turn from side 3 puts it on side 1. So a last side of 2 or 3 is one jump; a last side
// of 1 is a jump to side 3 and the one turn from there. JS state alone
import { PILLAR_CYCLE } from './pillarFeed';

export interface OwedTurn {
  event: string;
  until: string;
}

export interface Settled {
  // the graph event played now with no wait, undefined for none
  jump: string | undefined;
  // the turns still played and waited out after the jump, in order
  turns: OwedTurn[];
  // how many of the owed turns the jump stands for: they are played no more, and the platform's count of the
  // object's owed turns goes down by this many
  settled: number;
}

// the side a pillar's turn leaves it on: Trigger0N waited out to Turned0N. Nothing for any other play (another
// object's Trigger01 waits for another end)
export const sideAfter = (turn: OwedTurn): number | undefined => {
  const m = /^Trigger0([1-3])$/i.exec(turn.event);
  if (!m || turn.until.toLowerCase() !== `turned0${m[1]}`) {
    return undefined;
  }
  return (Number(m[1]) % PILLAR_CYCLE) + 1;
};

// what to do with the turns owed to a graph that was not showing them. Turns that are not all a pillar's are left
// as they are, each to be played: only a pillar's sides are known
export const settleUnwatched = (turns: OwedTurn[]): Settled => {
  const sides = turns.map(sideAfter);
  const last = sides[sides.length - 1];
  if (last === undefined || sides.some((s) => s === undefined)) {
    return { jump: undefined, turns, settled: 0 };
  }
  if (last !== 1) {
    return { jump: `StartState0${last}`, turns: [], settled: turns.length };
  }
  // side 1: the last turn is the one from side 3. One owed turn alone starts from where the graph stands; behind
  // earlier turns the graph is first put on side 3
  return turns.length === 1
    ? { jump: undefined, turns, settled: 0 }
    : {
        jump: 'StartState03',
        turns: [turns[turns.length - 1]],
        settled: turns.length - 1,
      };
};

// whether a play that took `ms` to end ran on a sleeping graph: a turn's clip is about a second, and a graph far
// from this game's player takes the event and ends its wait only once that player comes near
export const UNWATCHED_MS = 4000;
export const slept = (ms: number): boolean => ms >= UNWATCHED_MS;

// a jump is given this long before the turn played behind it (the wait the grant's own jump to side 3 takes before
// its turn, ObjectAnimationService's placeOnSide)
export const JUMP_SETTLE_MS = 500;
