import { MsgType } from "../../messages";

// M5: the server's whole perk set and the points
// left for this player: at login, after each pick (accepted or refused),
// after a level change and after the console's AddPerk, RemovePerk or
// SetLevel. Server to client, reliable.
export interface PerkStateMessage {
    t: MsgType.PerkState;
    perks: number[]; // the perks held, none 0, at most 512
    points: number; // the points left to spend
    // the player whose perks these are (its server id), when another player's: its figure on this game holds them
    // (ADR-094); absent for this game's own player
    actor?: number;
}
