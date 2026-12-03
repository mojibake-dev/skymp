// ADR-063: an actor leaving its furniture is its simulator's until it stands. The simulator's engine reports the
// actor's sit state on HostedActorState (`sitState`, SIT_SLEEP_STATE, CommonLibSSE-NG include/RE/A/ActorState.h:65,
// Papyrus GetSitState), and the server holds a claim that would move an actor in a furniture exit (4 kWantToStand,
// 8 kWantToWake) until the stand.

// ActionActivate (Skyrim.esm AACT 0x13009): the action the engine's furniture exit performs on a seated actor
// (39865), so one on a hosted actor asks the state's next read at once rather than at the next poll
export const ACTION_ACTIVATE = 0x13009;

// the engine's sit state as the wire takes it: a whole number 0 to 8, or undefined for a read that is none
export function sitStateOf(raw: unknown): number | undefined {
    if (typeof raw !== "number" || !Number.isInteger(raw) || raw < 0 || raw > 8) {
        return undefined;
    }
    return raw;
}

// whether an action an engine performed on an actor it simulates asks that actor's state to be read and sent now
export function actionAsksStateRead(action: number, actorIsPlayer: boolean): boolean {
    return !actorIsPlayer && action === ACTION_ACTIVATE;
}
