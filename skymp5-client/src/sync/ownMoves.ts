// This game's own inventory moves the record has not heard yet, against the
// record's applies (ADR-063: a reference's moves on its owner's engine are the
// owner's; ADR-079: the server records them and never undoes them). Two
// windows lie between an engine's move and the record that holds it:
//
// - the move is made and its container event is still queued: Skyrim Platform
//   sends `update` before it runs the frame's queued tasks (SkyrimPlatform.cpp
//   UpdateImpl, JsTick), so an apply in `update` reads the move before its
//   event is reported. An arrest strips and dresses the player inside
//   GoToPrison (Address Library 40655, which calls the strip 40746) under the
//   load screen that moves it to the jail, and the events of all of it come
//   after the first update that follows. An apply lands only on an update
//   whose read of the reference's inventory equals the read of the update
//   before it (`StillReads`): the moves made before that read have had their
//   events reported in the tasks between the two;
// - the move is reported and the server's echo has not come: each reported
//   stack's base is held (`OwnMoveHolds`), the side the engine moved it to
//   kept by the apply (inventory.ts's keepSurplus and keepDeficit) until the
//   hold lapses, by which time the record holds the move, or the server has
//   refused it and the record lands as it is.
//
// JS state alone, read by the applies.

// how long a reported move is held: the script channel's own hold for its
// calls (scriptCallService.ts ownItemHoldMs)
export const ownMoveHoldMs = 10_000;

// the most updates an apply waits for a reference that keeps moving; past
// them it lands all the same
export const stillWaitMax = 30;

const holdsPerRefMax = 256;

export class OwnMoveHolds {
  hold(refrId: number, baseId: number, sides: number, until: number): void {
    let ofRef = this.holds.get(refrId);
    if (!ofRef) {
      ofRef = new Map();
      this.holds.set(refrId, ofRef);
    }
    const held = ofRef.get(baseId);
    if (held === undefined && ofRef.size >= holdsPerRefMax) {
      // bounded: the oldest hold goes first (the map keeps insertion order)
      const oldest = ofRef.keys().next();
      if (!oldest.done) {
        ofRef.delete(oldest.value);
      }
    }
    ofRef.set(baseId, { sides: (held?.sides ?? 0) | sides, until: Math.max(held?.until ?? 0, until) });
  }

  // the reference's holds still running at `now`, the lapsed ones dropped;
  // undefined when none runs
  kept(refrId: number, now: number): Map<number, number> | undefined {
    const ofRef = this.holds.get(refrId);
    if (!ofRef) {
      return undefined;
    }
    let kept: Map<number, number> | undefined;
    ofRef.forEach((held, baseId) => {
      if (held.until <= now) {
        ofRef.delete(baseId);
        return;
      }
      kept = kept ?? new Map<number, number>();
      kept.set(baseId, held.sides);
    });
    if (ofRef.size === 0) {
      this.holds.delete(refrId);
    }
    return kept;
  }

  private readonly holds = new Map<number, Map<number, { sides: number; until: number }>>();
}

export const ownMoveHolds = new OwnMoveHolds();

export class StillReads {
  // whether an apply due on the reference lands now: true when this update's
  // read equals the one the previous due update took, or when the reference
  // kept moving for stillWaitMax updates. A landing forgets the read, so the
  // next apply reads twice again
  ready(refrId: number, read: string): boolean {
    const prev = this.reads.get(refrId);
    if (prev !== undefined && prev.read === read) {
      this.reads.delete(refrId);
      return true;
    }
    const waited = prev === undefined ? 0 : prev.waited + 1;
    if (waited >= stillWaitMax) {
      this.reads.delete(refrId);
      return true;
    }
    this.reads.set(refrId, { read, waited });
    return false;
  }

  private readonly reads = new Map<number, { read: string; waited: number }>();
}

export const stillReads = new StillReads();
