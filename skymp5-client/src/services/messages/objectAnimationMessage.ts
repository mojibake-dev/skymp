import { MsgType } from "../../messages";

// ADR-059 decision 3: a world object's animation
// event as the cell's host's engine played it (a puzzle pillar's Turned01, a
// lever's FullPull, a portcullis's Open). The host sends it; the server
// records it as the reference's lastAnimation and relays it to the cell's
// other games, whose engines run no world script and play it. Reliable.
export interface ObjectAnimationMessage {
    t: MsgType.ObjectAnimation;
    refr: number; // the animated reference's form id, never 0
    event: string; // the behavior graph event name, never empty
    // since SCHEMA_VERSION 79: true on this game's report of an event its own
    // player's graph raised that the reference's script registered for; the
    // server sends it to the script's owner as a script event and no copy
    // plays it. Absent on every other animation
    heard?: boolean;
}
