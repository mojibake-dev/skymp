// A mount in a game that does not simulate the horse (ADR-073 decision 6):
// the rider's figure mounts this game's copy of the
// horse through the engine's own mount, which poses and carries it and
// handles its collision while mounted, and no placement this client makes
// (a settle, a teleport landing, a create) lands a figure inside a horse
// that is being ridden. The server's word (an UpdateProperty `riddenBy` on
// the horse) and this seat's own mount fill one table; the seat reads it.

export type Place = [number, number, number];

// The server's word on the horse (an UpdateProperty): the idx of the player
// whose game rides it, 0 when nobody does
export const RIDDEN_BY = "riddenBy";

// the clear radius around a ridden horse, in units: a horse is about that
// wide and the rider sits above its back, so a body this close is in it
export const MOUNT_CLEAR_RADIUS = 180;

// a placement within this height above or below a ridden horse's root is
// judged against its radius; farther apart in height, the two cannot touch
export const MOUNT_CLEAR_HEIGHT = 400;

// the engine's mount of a figure is asked this many times before the seat
// stops and leaves the pair to the word's next change
export const MOUNT_TRIES = 3;

// each horse ridden in this game, by its local id: the rider's local id (the
// figure, or this seat's own player)
const ridden = new Map<number, number>();

// the word on a horse, or this seat's own mount: `riderId` 0 ends the ride
export function setRidden(horseId: number, riderId: number): void {
  const before = riderOf(horseId);
  if (before !== undefined && before !== riderId && mountAsks.get(before) === horseId) {
    mountAsks.delete(before);
  }
  if (riderId === 0) {
    ridden.delete(horseId);
  } else {
    ridden.set(horseId, riderId);
  }
}

export function riderOf(horseId: number): number | undefined {
  return ridden.get(horseId);
}
// The rider's figure in a game that does not simulate the horse takes no
// move of this client from its mount's ask to the word's end: the engine's
// mount poses and carries it; a move of this client's that reached the figure
// between the engine's submit and its mount body came with the engine backing
// out in a forced dismount. `askMount` is the seat's ask of the engine (the native
// mountActor); the hold stands while the word names that figure the rider of
// that horse, and `endMountAsk` gives an ask up (the engine refused it)
const mountAsks = new Map<number, number>();

export function askMount(figureId: number, horseId: number): void {
  mountAsks.set(figureId, horseId);
}

export function endMountAsk(figureId: number): boolean {
  return mountAsks.delete(figureId);
}

export function mountHeld(figureId: number): boolean {
  const horse = mountAsks.get(figureId);
  return horse !== undefined && riderOf(horse) === figureId;
}

// this game's copy of a horse the word names as ridden by another game's
// player: it stays live here (the engine's mount of the rider's figure is
// asked of a live horse),
// while this seat's own ride is the host's path
export const OWN_PLAYER = 0x14;

export function isRiddenCopy(horseId: number): boolean {
  const rider = riderOf(horseId);
  return rider !== undefined && rider !== OWN_PLAYER;
}


// every horse ridden in this game, by local id
export function riddenHorses(): number[] {
  const out: number[] = [];
  ridden.forEach((_rider, horse) => out.push(horse));
  return out;
}

// a copy's id: a figure of another player, not this seat's own player
export const COPY_BASE = 0xff000000;

// whether this game poses `riderId` itself: a figure of another player,
// never this seat's own player, whose engine mounts its own horse
export function isPoseable(riderId: number): boolean {
  return riderId >= COPY_BASE;
}

// the horse the word has `riderId` ride in this game, 0 for none
export function wantsHorse(riderId: number): number {
  let found = 0;
  ridden.forEach((rider, horse) => {
    if (found === 0 && rider === riderId) {
      found = horse;
    }
  });
  return found;
}

export type MountAction = "mount" | "dismount" | "none";

// what this game does with `riderId`'s figure: the word names the horse it
// rides and the engine has not mounted it here, so mount it; the word names
// none and the engine has it mounted, so dismount it. `tries` counts the
// asks the engine did not take; at MOUNT_TRIES the seat stops asking and
// leaves the pair to the word's next change
export function figureMountAction(wants: number, mountedHere: boolean, tries: number): MountAction {
  if (wants !== 0) {
    return mountedHere || tries >= MOUNT_TRIES ? "none" : "mount";
  }
  if (mountedHere && tries < MOUNT_TRIES) {
    return "dismount";
  }
  return "none";
}

// a placement's target kept out of the ridden horses' radius: the place it
// was going, unless it lies within a horse's radius and height, then out to
// the radius along the line it came, or in front of a horse whose own spot it
// took; its height is its own
export function clearLanding(target: Place, horses: { id: number; place: Place }[], radius: number): Place {
  let out: Place = target;
  for (const horse of horses) {
    const place = horse.place;
    if (Math.abs(target[2] - place[2]) > MOUNT_CLEAR_HEIGHT) {
      continue;
    }
    const dx = out[0] - place[0];
    const dy = out[1] - place[1];
    const d = Math.hypot(dx, dy);
    if (d >= radius) {
      continue;
    }
    const k = d > 0 ? radius / d : 0;
    out = [place[0] + dx * k, place[1] + (d > 0 ? dy * k : radius), out[2]];
  }
  return out;
}

// The word's data: the rider's idx, or 0
export function riderIndexFromWord(data: unknown): number {
  return typeof data === "number" && Number.isInteger(data) && data > 0 && data < 0xffffffff ? data : 0;
}
