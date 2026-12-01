// An actor whose engine disabled its collisions (the reference's
// kCollisionsDisabled record flag, CommonLibSSE-NG include/RE/T/
// TESObjectREFR.h:169) does not fall: the actor's movement step skips its
// character controller while the flag is set, as the player's own update
// sets it every frame of tcl's noclip. The owner's sample carries the flag
// while it is set; the other games' copy of the actor gets the same flag
// through setCollision while its record carries it, and loses it when the
// record drops it, so the copy's own step holds it where its record put it.

// the sample's field: set while the owner's engine has the flag, absent
// otherwise
export const sampledCollisionsDisabled = (collides: boolean): true | undefined => (collides ? undefined : true);

export type CollisionStep = "disable" | "enable" | "keep";

// what a record does to its copy's flag, given whether this rule disabled
// the copy's collisions already
export const collisionStep = (recordDisabled: boolean, heldHere: boolean): CollisionStep =>
    recordDisabled && !heldHere ? "disable" : !recordDisabled && heldHere ? "enable" : "keep";

// the copies whose collisions this rule disabled, so a copy another rule
// disabled (a seated copy, sync/animation.ts) is never enabled by a record
// without the flag
export class CollisionHolds {
    private readonly held = new Set<number>();

    apply(copyId: number, recordDisabled: boolean, setCollision: (refrFormId: number, collision: boolean) => void): CollisionStep {
        const step = collisionStep(recordDisabled, this.held.has(copyId));
        if (step === "disable") {
            setCollision(copyId, false);
            this.held.add(copyId);
        } else if (step === "enable") {
            setCollision(copyId, true);
            this.held.delete(copyId);
        }
        return step;
    }
}
