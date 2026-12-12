import { MsgType } from "../../messages";

// the voice slice, ADR-050: a spoken line
// begins on an actor this game simulates: the actor (under its idx), the
// topic's form id and the topic info's (the line). Client to server,
// unreliable (a lost line is a lost line, TES3MP's shape); the server gates
// the host and relays it to the actor's other listeners, whose puppets say
// the same info through the engine's own say (VoiceService). Since
// SCHEMA_VERSION 92 (ADR-063) a line a reference that is no actor speaks
// names that reference (`speaker`, a load-order form id) and no actor (`idx`
// 0xffffffff); the server relays it from the host of the reference's cell to
// every other game that has the cell loaded, which says it on its own copy of
// the reference (sync/spokenLine). Since SCHEMA_VERSION 96 a line a reference
// made in play speaks, whose form id names nothing on another game, names its
// place instead (`cell`, a load-order form, and `pos`, the two together, no
// `speaker`), relayed the same way, and said there on a marker placed at it.
export interface ActorSpeechMessage {
    t: MsgType.ActorSpeech;
    idx: number;
    topic: number;
    info: number;
    speaker?: number;
    cell?: number;
    pos?: [number, number, number];
}
