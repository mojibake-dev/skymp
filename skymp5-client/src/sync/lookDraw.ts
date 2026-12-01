// Another player's figure's drawn state after its look is loaded onto it.
// RaceMenu's CharGen.LoadCharacterPresetEx, which raceMenuService.ts loads
// another player's look with, ends with the actor's
// QueueNiNodeUpdate (skee64/PapyrusCharGen.cpp:307), a rebuild of its 3D. A
// figure is made, asked for its drawn state, and given its look in that
// order, so the rebuild lands after the draw was asked. The drawn state's
// apply skips an ask the engine already reports, so a rebuild that leaves the
// weapon on its sheath while the engine reports drawn is never asked again.
// JS state alone.

// how long the drawn state's apply holds off after a look's load, for the
// rebuild it queued
export const LOOK_SETTLE_MS = 1000;

// how long a figure's draw waits for a look that is due
export const LOOK_DUE_MAX_MS = 5000;

// what the drawn state's apply does now for an actor: "none", the usual
// apply; "wait", nothing while a look's rebuild settles; "event", ask drawn
// through the graph event once; "apply", the usual apply once a look settled
export type AfterLook = "none" | "wait" | "event" | "apply";

export class LookDraws {
  private looks = new Map<number, number>();

  // which actors' looks are due (RaceMenuService's word)
  setLookDue(_due: (id: number) => boolean): void {}

  // a look was loaded onto the actor now
  looked(id: number, now: number): void {
    this.looks.set(id, now);
  }

  // what the drawn state's apply does for the actor now, the wanted state
  // being `wanted`: nothing while the last look's rebuild settles, then once
  // the graph event for drawn (the route a puppet's re-ask takes, which the
  // engine plays whatever it reports) or the usual apply for sheathed; the
  // usual apply after that
  after(id: number, wanted: boolean, now: number, _drawnNow?: boolean): AfterLook {
    const at = this.looks.get(id);
    if (at === undefined) {
      return "none";
    }
    if (now - at < LOOK_SETTLE_MS) {
      return "wait";
    }
    this.looks.delete(id);
    return wanted ? "event" : "apply";
  }
}

export const lookDraws = new LookDraws();
