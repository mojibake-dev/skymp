// An animation event this game's own player's graph raised for a script another game runs (the platform's
// heardAnimation: the Papyrus event gate blanks an OnAnimationEvent on a world object whose cell this game does not
// host). JS state alone
export interface Heard {
  refrId: number;
  event: string;
}

// the heard events held for one update
export const HEARD_MAX = 16;

// what this game tells the server of a heard event, by the reference's id as the server names it; undefined for one
// it tells nobody. No event is told
export const heardReport = (heard: { refrId?: unknown; event?: unknown }, remoteId: (localId: number) => number): { refr: number; event: string; heard: true } | undefined => {
  void heard;
  void remoteId;
  return undefined;
};
