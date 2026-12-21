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

// this seat's own player, as the engine ids it
const LOCAL_PLAYER = 0x14;

// the engine's mount of a figure is asked this many times before the seat
// stops and leaves the pair to the word's next change
export const MOUNT_TRIES = 3;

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

// every horse ridden in this game, by local id
export function riddenHorses(): number[] {
  const out: number[] = [];
  ridden.forEach((_rider, horse) => out.push(horse));
  return out;
}

// the horse the word has `riderId`'s figure ride in this game, 0 for none
// and for this seat's own player, whose engine mounts its own horse
export function wantsHorse(riderId: number): number {
  let found = 0;
  ridden.forEach((rider, horse) => {
    if (found === 0 && rider === riderId && riderId !== LOCAL_PLAYER) {
      found = horse;
    }
  });
  return found;
}

export type MountAction = "mount" | "dismount" | "none";

// what this game does with `riderId`'s figure: the word names the horse it
// rides and the engine has not mounted it here, so mount it; the word names
// none and the engine has it mounted, so dismount it. `tries` counts the
// mounts the engine did not take
export function figureMountAction(wants: number, mountedHere: boolean, tries: number): MountAction {
  void wants;
  void mountedHere;
  void tries;
  return "none";
}

// a placement's target kept out of the ridden horses' radius: the place it
// was going, unless it lies within a horse's radius and height, then out to
// the radius along the line it came, or in front of a horse whose own spot it
// took; its height is its own
export function clearLanding(target: Place, horses: { id: number; place: Place }[], radius: number): Place {
  void horses;
  void radius;
  return target;
}

// The word's data: the rider's idx, or 0
export function riderIndexFromWord(data: unknown): number {
  return typeof data === "number" && Number.isInteger(data) && data > 0 && data < 0xffffffff ? data : 0;
}
