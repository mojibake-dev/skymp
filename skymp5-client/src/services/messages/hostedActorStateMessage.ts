import { MsgType } from "../../messages";

// ADR-050 decision 1, slice 2: the state of
// an actor this game simulates, as its engine has it: the three percentages
// (0 to 1), its combat target as the server knows it (a remote id, 0 for
// none) and the package its last package event named (0 for none). Client to
// server, under the actor's idx (sendMessageWithRefrId maps the remote id);
// at most once per 500 ms per hosted actor and only on a change; absolute,
// so a lost one is replaced by the next (unreliable), the first for an actor
// reliable (the keyframe after a grant). The server bounds the values by its
// own numbers (wire-rules hosted_state) and records the rest (R2); its output
// is ChangeValues to the actor's other listeners. No epoch: the client cannot
// name a persistent reference's cell, and the server's host table already
// refuses a sender that is not the actor's host (the verb doc's Q1, revised
// at the build).
export interface HostedActorStateMessage {
    t: MsgType.HostedActorState;
    idx: number;
    health: number;
    magicka: number;
    stamina: number;
    combatTarget: number;
    package: number;
    // slice 5 (the gaze and the face): the head-track target (a remote id,
    // 0 none), the engine's slot type (below 6), the emotion type (at most
    // 7) and strength (0 to 100); the server records them and relays the
    // message to the actor's other listeners (PuppetFaceService)
    gazeTarget: number;
    gazeSlot: number;
    emotionType: number;
    emotionValue: number;
    // Ownership, ADR-073 decision 1: the
    // running effects whose look the host's engine draws on the actor and
    // keeps, base effect form ids in the load order (under 0xff000000),
    // ascending, each once, at most 32; present on the first report with the
    // engine's read and on a change (that report goes reliable), absent when
    // unchanged; the server records it (R2) and relays it, and serves the
    // record to a game that subscribes later (PuppetService plays the looks)
    effects?: number[];
    // the actor's detection of each player whose figure the host's engine holds a
    // level of (the player's actor as the server knows it; -1000 for none, seen above 0, at most 1000), ascending by
    // player, at most 16; present when an entry came or went or a level crossed into or out of sight or moved by ten
    // (detectionRelay.ts), absent otherwise (a receiver keeps the last); the server relays it reliable, a guest takes
    // its own player's entry for its puppet's detection (PuppetDetection.h)
    detects?: { player: number; level: number }[];
    // the actor's sit state on this engine (Actor.getSitState, SIT_SLEEP_STATE 0 to 8; 4 and 8 a furniture exit under
    // way), on every report (sync/sitState.ts); a change goes reliable; the server takes the simulator's and holds a
    // claim through an exit (ADR-063), not relayed
    sitState?: number;
    // the furniture the actor occupies on this engine (a game file's reference, 0 for none) and its marker (0 to 23 or
    // 28, 0xffffffff for none), on every report; the server records them and relays a change reliable, and another
    // game's copy whose lean or seat the relay played stores them, so its engine's furniture exit runs (ADR-063)
    furniture?: number;
    furnitureMarker?: number;
}
