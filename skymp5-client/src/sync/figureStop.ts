// Another player's figure stops where its player stopped. While its record
// moves, two movers carry the figure: the record's translateTo, a slide along
// a reference path that leaves the AI, the movement controller and the graph
// alone (Papyrus TranslateTo, 56237), and the figure's own movement
// controller, which the keep-offset from itself (movementApply.ts,
// keepOffsetFromActor) drives toward a goal that stays ahead of it so its walk
// or run plays; Actor::Move (37507) moves the actor by that controller's
// output once per movement step. At the stop the slide ends on the stop, while
// the controller only starts braking there, and carries the figure past it
// until its braking ends; the standing record's settle then pulls the figure
// back. So from a moving record's stop, the figure's controller is held for
// the length of that braking: Actor.SetDontMove (37489) writes life state 9,
// under which Actor::Move drives the character controller at zero velocity
// every step, and the slide onto the stop still runs. The hold ends at the
// next moving record, or with its window, so the figure's own turn on the spot
// comes back (a held actor's controller turns it no more); a figure something
// else moves (dead, knocked down, mounted, seated, in a jump) is never held,
// and a held one is released first. Assumed: that the braking past the slide's
// end is what carries the figure past the stop, and that the slide moves a
// held actor.

// the hold's length, ms, unless the settings' movement.stopHoldMs says
// otherwise: the braking carried a running figure on for about 0.7 s
export const STOP_HOLD_MS = 800;

// what one record says about a figure
export interface FigureStopFacts {
  moving: boolean; // the record walks, runs or sprints
  free: boolean; // nothing else moves the figure: alive, not knocked down, not mounted, not seated, not in a jump
  now: number; // the apply's time, ms
}

export type FigureStopStep = "hold" | "release" | "keep";

// the step for one record, given since when the figure is held (undefined: it
// is not) and whether its previous record moved
export const figureStopStep = (
  heldSince: number | undefined,
  wasMoving: boolean,
  f: FigureStopFacts,
  holdMs: number,
): FigureStopStep => {
  if (heldSince !== undefined) {
    return f.moving || !f.free || f.now - heldSince >= holdMs ? "release" : "keep";
  }
  return wasMoving && !f.moving && f.free ? "hold" : "keep";
};

// the figures this rule holds, and whether each one's last record moved
export class FigureStops {
  private readonly held = new Map<number, number>();
  private readonly moved = new Map<number, boolean>();

  apply(figureId: number, f: FigureStopFacts, holdMs: number, setDontMove: (hold: boolean) => void): FigureStopStep {
    const step = figureStopStep(this.held.get(figureId), this.moved.get(figureId) === true, f, holdMs);
    this.moved.set(figureId, f.moving);
    if (step === "hold") {
      setDontMove(true);
      this.held.set(figureId, f.now);
    } else if (step === "release") {
      setDontMove(false);
      this.held.delete(figureId);
    }
    return step;
  }

  // a held figure released at once, for a path that moves it outside the
  // apply (the engine's own mount of it): true when it was held
  release(figureId: number, setDontMove: (hold: boolean) => void): boolean {
    if (!this.held.has(figureId)) {
      return false;
    }
    setDontMove(false);
    this.held.delete(figureId);
    return true;
  }
}

// the client's one table of held figures, which the apply fills
export const figureStops = new FigureStops();
