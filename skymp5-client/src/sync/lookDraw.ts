// Another player's figure's drawn state and its look. RaceMenu's
// CharGen.LoadCharacterPresetEx, which raceMenuService.ts loads another
// player's look with, ends with the actor's QueueNiNodeUpdate
// (skee64/PapyrusCharGen.cpp:307), a rebuild of its 3D. A figure is made
// before its look is loaded, so a draw asked at its making lands before the
// rebuild, which can leave the weapon off the hand while the engine reports
// drawn. The draw is held while the figure's look is due and while its
// rebuild settles, then asked through the native, from sheathed. A figure the
// rebuild found drawn is asked sheathed through the native and then drawn
// again: the graph event WeapEquip, from its drawn state, is taken only for
// the player (0_Master.hkx's Weap_Readied_State, IsNPC == 0), and a figure
// is no player to its graph. JS state alone.

// how long the drawn state's apply holds off after a look's load, for the
// rebuild it queued
export const LOOK_SETTLE_MS = 1000;

// how long a figure's draw waits for a look that is due, so a look that never
// loads holds no draw past it
export const LOOK_DUE_MAX_MS = 5000;

// what the drawn state's apply does now for an actor: "none", the usual
// apply; "wait", nothing while its look is due or its rebuild settles;
// "apply", the usual apply once a look settled; "redraw", ask sheathed
// through the native once, the rebuild having found it drawn, so the usual
// apply draws it again
export type AfterLook = "none" | "wait" | "apply" | "redraw";

export class LookDraws {
  private looks = new Map<number, number>();
  private dueSince = new Map<number, number>();
  private due: (id: number) => boolean = () => false;

  // which actors' looks are due (RaceMenuService's word: a look is wanted for
  // the figure and not yet loaded onto it)
  setLookDue(due: (id: number) => boolean): void {
    this.due = due;
  }

  // a look was loaded onto the actor now
  looked(id: number, now: number): void {
    this.looks.set(id, now);
  }

  // what the drawn state's apply does for the actor now, the wanted state
  // being `wanted` and the engine reporting drawn or not (`drawnNow`): a
  // draw waits while the actor's look is due (up to LOOK_DUE_MAX_MS) and
  // while a loaded look's rebuild settles; then the usual apply, or a redraw
  // when the rebuild found the actor drawn; the usual apply after that
  after(id: number, wanted: boolean, now: number, drawnNow = false): AfterLook {
    const at = this.looks.get(id);
    if (at === undefined) {
      if (wanted && this.due(id)) {
        const since = this.dueSince.get(id) ?? now;
        this.dueSince.set(id, since);
        if (now - since < LOOK_DUE_MAX_MS) {
          return "wait";
        }
      }
      this.dueSince.delete(id);
      return "none";
    }
    if (now - at < LOOK_SETTLE_MS) {
      return "wait";
    }
    this.looks.delete(id);
    this.dueSince.delete(id);
    return wanted && drawnNow ? "redraw" : "apply";
  }
}

export const lookDraws = new LookDraws();
