// A mount in a game that does not simulate the horse (ADR-073 decision 6):
// the rider's figure rides this game's copy of the horse
// and no game places a figure, or a copy of the horse, inside a horse that
// is being ridden. One body, the pair: the figure is placed from the horse
// copy's place in this engine and its own recorded offset, with its
// collision off for the ride, since a translation into a collidable horse
// shoves it. The server's word (an UpdateProperty `riddenBy` on the horse)
// and this seat's own mount fill one table; the placement reads it.

export type Place = [number, number, number];

// The server's word on the horse (an UpdateProperty): the idx of the player
// whose game rides it, 0 when nobody does
export const RIDDEN_BY = "riddenBy";

// the clear radius around a ridden horse's copy, in units: a horse is about
// that wide and the rider sits above its back, so a body this close is in it
export const MOUNT_CLEAR_RADIUS = 180;

// this seat's own player, as the engine ids it
const LOCAL_PLAYER = 0x14;

export type MountPlacement =
  // its record, as before
  | { kind: "asRecord"; collisionsDisabled: boolean }
  // a rider posed on a horse copy here: the pair's place
  | { kind: "rider"; target: Place; collisionsDisabled: boolean }
  // kept clear of a ridden horse: the record, out to its radius
  | { kind: "clear"; target: Place; collisionsDisabled: boolean }
  // not moved by a record: a horse this seat's player rides, a rider whose
  // horse is not in this engine yet, this seat's own clone
  | { kind: "held"; collisionsDisabled: boolean };

export type MountContext = {
  // the clear radius around a ridden horse's copy, in units
  radius: number;
  // the rider of a horse in this game (its local id), none: undefined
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

// each horse ridden in this game, by its local id: the rider's local id (the
// figure, or this seat's own player)
const ridden = new Map<number, number>();

// the word on a horse, or this seat's own mount: `riderId` 0 ends the ride
export function setRidden(horseId: number, riderId: number): void {
  if (riderId === 0) {
    ridden.delete(horseId);
  } else {
    ridden.set(horseId, riderId);
  }
}

export function riderOf(horseId: number): number | undefined {
  return ridden.get(horseId);
}

export function horseOf(riderId: number): number | undefined {
  let found: number | undefined;
  ridden.forEach((rider, horse) => {
    if (found === undefined && rider === riderId) {
      found = horse;
    }
  });
  return found;
}

export function riddenHorses(): number[] {
  const out: number[] = [];
  ridden.forEach((_rider, horse) => out.push(horse));
  return out;
}

// each ridden horse's record as the samples last gave it, for the rider's
// offset: the figure's record minus the horse's, applied to the horse copy
const records = new Map<number, Place>();

export function noteRecord(horseId: number, pos: Place): void {
  if (ridden.has(horseId)) {
    records.set(horseId, pos);
  }
}

export function recordOf(horseId: number): Place | null {
  return records.get(horseId) ?? null;
}

export function mountPlacement(refrId: number, target: Place, ctx: MountContext): MountPlacement {
  // this seat's own player: its engine mounts it, nothing places it
  if (refrId === LOCAL_PLAYER) {
    return { kind: "held", collisionsDisabled: false };
  }
  const rider = ctx.riderOf(refrId);
  if (rider === LOCAL_PLAYER) {
    // the horse this seat's player rides: its engine has the pair; no record
    // moves it, whoever the server names the simulator
    return { kind: "held", collisionsDisabled: false };
  }
  const horse = ctx.horseOf(refrId);
  if (horse !== undefined) {
    // a rider's figure: the pair, at the horse copy's place and the figure's
    // own recorded offset from the horse's record; it waits until the horse
    // copy is in this engine
    const place = ctx.horsePlace(horse);
    const record = ctx.horseRecord(horse);
    if (place === null || record === null) {
      return { kind: "held", collisionsDisabled: false };
    }
    return {
      kind: "rider",
      target: [target[0] - record[0] + place[0], target[1] - record[1] + place[1], target[2] - record[2] + place[2]],
      collisionsDisabled: true,
    };
  }
  // a horse's copy with a rider: its record, the stream its rider's game
  // sends; never pushed out of another horse's radius
  if (rider !== undefined) {
    return { kind: "asRecord", collisionsDisabled: false };
  }
  // any other body: its record, kept out of every ridden horse
  let out: Place | null = null;
  for (const riddenHorse of ctx.riddenHorses()) {
    const place = ctx.horsePlace(riddenHorse);
    if (place === null) {
      continue;
    }
    const dx = target[0] - place[0];
    const dy = target[1] - place[1];
    if (Math.abs(target[2] - place[2]) > 400) {
      continue;
    }
    const d = Math.hypot(dx, dy);
    if (d >= ctx.radius) {
      continue;
    }
    // out to the radius the way it came, or in front of the horse when the
    // record is the horse's own spot
    const k = d > 0 ? ctx.radius / d : 0;
    out = [place[0] + dx * k, place[1] + (d > 0 ? dy * k : ctx.radius), target[2]];
  }
  if (out === null) {
    return { kind: "asRecord", collisionsDisabled: false };
  }
  return { kind: "clear", target: out, collisionsDisabled: false };
}

// The word's data: the rider's idx, or 0
export function riderIndexFromWord(data: unknown): number {
  return typeof data === "number" && Number.isInteger(data) && data > 0 && data < 0xffffffff ? data : 0;
}
