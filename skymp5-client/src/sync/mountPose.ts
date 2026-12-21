// A mount in a game that does not simulate the horse (ADR-073 decision 6):
// the rider's figure rides this game's copy of the horse
// and no game places a figure, or a copy of the horse, inside a horse that
// is being ridden. One body, the pair: the figure is placed from the horse
// copy's place in this engine and its own recorded offset, with its
// collision off for the ride, since a translation into a collidable horse
// shoves it.

export type Place = [number, number, number];

// The server's word on the horse (an UpdateProperty): the idx of the player
// whose game rides it, 0 when nobody does
export const RIDDEN_BY = "riddenBy";

export type MountPlacement =
  // its record, as before
  | { kind: "asRecord"; collisionsDisabled: boolean }
  // a rider posed on a horse copy here: the pair's place
  | { kind: "rider"; target: Place; collisionsDisabled: boolean }
  // kept clear of a ridden horse: the record, out to its radius
  | { kind: "clear"; target: Place; collisionsDisabled: boolean }
  // not moved by a record: a horse this game simulates for its rider, a copy
  // whose horse is not in this engine yet, this seat's own clone
  | { kind: "held"; collisionsDisabled: boolean };

export type MountContext = {
  // the clear radius around a ridden horse's copy, in units
  radius: number;
  // the rider of a horse copy in this game (its local id), none: undefined
  riderOf: (horseId: number) => number | undefined;
  // the horse a figure rides in this game, none: undefined
  horseOf: (riderId: number) => number | undefined;
  // a horse copy's place in this engine, none in it: null
  horsePlace: (horseId: number) => Place | null;
  // a horse's record as this game's model holds it, none: null
  horseRecord: (horseId: number) => Place | null;
  // every horse ridden in this game, by local id
  riddenHorses: () => number[];
};

export function mountPlacement(refrId: number, target: Place, ctx: MountContext): MountPlacement {
  void refrId;
  void target;
  void ctx;
  return { kind: "asRecord", collisionsDisabled: false };
}

// The word's data: the rider's idx, or 0
export function riderIndexFromWord(data: unknown): number {
  void data;
  return 0;
}
