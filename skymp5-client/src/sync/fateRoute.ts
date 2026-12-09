// The late path of an ActorFate entry on this seat (ActorFateService, ADR-049): the engine's facts about the
// fate's reference decide whether it waits for the reference's load, goes through the actor's late path (the
// engine's re-roll or the redress, after its 3D loads) or through a placed leveled item's (its base set to the
// fate's item, applyLeveledItemFate, at once). The facts are read from the engine by the caller.

export interface LateFateFacts {
    // the engine holds the reference (Game.getFormEx found it)
    inEngine: boolean;
    // the reference is an actor (Actor.from answered it)
    isActor: boolean;
}

export type LateFateRoute =
    | "wait"   // not in the engine yet: held for its load (the cell's attach, a slow poll)
    | "actor"  // an actor's fate: its 3D's load, then rerollActor
    | "item";  // a placed leveled item's fate: applyLeveledItemFate now

export const lateFateRoute = (facts: LateFateFacts): LateFateRoute => {
    if (!facts.inEngine) {
        return "wait";
    }
    return facts.isActor ? "actor" : "item";
};
