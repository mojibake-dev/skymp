import { MsgType } from "../../messages";

// This game's player's jail term as the server's record holds it (R0): at
// the arrest's record, at every login while the term stands, and once when
// the shared clock passes its end. The end is a time on the shared clock,
// which runs while the player is away, so the time left is read from this
// rather than from this game's own clock, and a served term starts the
// release here. A cleared term is the server's own end of it (the console's
// `mp clearcrime`): this game keeps no term and clears its engine's prison
// state. Server to client, reliable. The contract is skymp-wire's
// (wire-schema skymp.rs, JailTerm, MsgType 88).
export interface JailTermMessage {
    t: MsgType.JailTerm;
    faction: number; // the crime faction that jailed the player, never 0 for a standing term; a cleared one's the term that stood or 0 for none
    releaseAt: number; // the shared clock's days passed (GameDaysPassed) at the end, at least 0
    served: boolean; // the shared clock has passed the end
    cleared: boolean; // the server cleared the term; never served too
}
