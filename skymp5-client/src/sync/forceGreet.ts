// An NPC's force-greet on this game. The engine's
// ForceGreet procedure walks the actor up to its own game's player and opens
// the dialogue there, so a force-greet for this player runs on this game:
// when the actor's host reports its ForceGreet package running and this
// player stands within the package's reach of the actor (forceGreetReach),
// this game claims the actor (ActorClaim, purpose 3) and its engine runs the
// package for this player. JS state alone.

export class ForceGreetApproaches {
  // whether this game claims the actor for a force-greet now, given the
  // reach of the package its host reports (0 none), this player's distance
  // from it, and whether a claim or a dialogue is already under way here: as
  // the client has it, never
  claim(actor: number, reach: number, distance: number, busy: boolean): boolean {
    void actor;
    void reach;
    void distance;
    void busy;
    return false;
  }
}
