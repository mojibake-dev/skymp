import { MsgType } from "../../messages";

// ADR-052: this player asks for an NPC another
// game simulates, for a dialogue (claim true), or gives it back (claim
// false). Client to server, reliable, under the actor's idx
// (sendMessageWithRefrId maps the remote id); the server grants when this
// player stands in the actor's cell within activation reach and the actor is
// an NPC, alive, not in combat and unclaimed, and the word (isHostedByOther)
// then names this game as the simulator for the claim's lease (TalkService).
//
// Since SCHEMA_VERSION 47 (ADR-073 decision 6, step 5a) a claim or a
// release names its purpose: absent or 0 a talk as before, 1 a quest's lead
// (`quest` and `package`: the quest's own package this game runs on the actor,
// which fills one of the quest's aliases), 2 a scene this game
// started (`quest` and `scene`). The server reads the records and
// finds the alias itself. A lead's release may say `why`: 1 this
// game started a package on the actor that is not one of the quest's own, 2
// the actor is no longer loaded in this game; the server records it as the
// lead's end (R2) and the actor returns to her cell's host. Since
// SCHEMA_VERSION 76 a purpose 3 is a force-greet (`package`: the actor's
// ForceGreet package as its host reports it running), which this game's
// engine runs for this player; the server grants it with a talk's gates but
// the reach. Since SCHEMA_VERSION 84 a purpose 4 is a crime's witness (no
// form): a copy this game handed its player's crime to, to react on this
// game; the server grants it when the actor's host last reported seeing this
// player.
export interface ActorClaimMessage {
    t: MsgType.ActorClaim;
    idx: number;
    claim: boolean;
    purpose?: number;
    quest?: number;
    package?: number;
    scene?: number;
    why?: number;
}
