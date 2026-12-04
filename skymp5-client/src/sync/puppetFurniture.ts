// A puppet's furniture (ADR-063): the relay plays the host's lean or seat on
// the copy as graph events, and the engine's graph response gives the copy
// the sit state with no occupied furniture (ChairEnterHandler, 42831, through
// 39912 with the copy's own furniture, none), so when its game takes the
// actor, the engine's furniture exit (39865) finds none and the actor never
// stands. The host reports the furniture its engine has the actor occupy and
// its marker (HostedActorState furniture, furnitureMarker); this game stores
// them on its copy through the platform (setPuppetFurniture). JS state alone.

// the host's report of the furniture an actor occupies: a game file's
// reference (0 for none) and its marker
export interface ReportedFurniture {
    furniture: number;
    marker: number;
}

// whether this game stores the host's furniture on its copy now, and which:
// a puppet seated by the relay (sit state 3) whose engine holds another
// furniture or none, while its host reports one
export const furnitureToStore = (_r: {
    puppet: boolean;
    sitState: number;
    occupied: number;
    reported?: ReportedFurniture;
}): ReportedFurniture | null => null;
