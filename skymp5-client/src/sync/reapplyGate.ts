// A kept last animation's re-apply at a 3D load (ObjectAnimationService's
// pollOne): whether the kept event plays on the 3D now loaded or waits. A
// seat that hosts the reference's cell never replays a relayed or recorded
// event, since its script drives the graph and a replayed event moves the
// graph off the script's state; a play its own script made that the seam
// answered at once is played there, in the script's order, by the turns owed
// to that graph (ObjectAnimationService's playOwed), never by this re-apply.
// A record of the reference still being applied waits, its own play showing
// the view. JS state alone
export interface ReapplyFacts {
  // this seat hosts the reference's cell (HostService.epochForActor)
  hostedHere: boolean;
  // a script record of the reference is still being applied here
  viewPending: boolean;
}

export const reapplyNow = (f: ReapplyFacts): boolean => !f.hostedHere && !f.viewPending;
