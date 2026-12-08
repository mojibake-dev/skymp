import { MsgType } from "../../messages";

export interface ActivateMessage {
    t: MsgType.Activate,
    data: ActivateMessageData
}

interface ActivateMessageData {
    caster: number;
    target: number;
    isSecondActivation: boolean;
    // 1 OnTriggerEnter, 2 OnTriggerLeave, the presser's owner's report
    // of an entry into a trigger whose world script runs on the cell's host;
    // caster the presser (0x14 for this seat's own player, or an actor it
    // simulates), target the trigger, isSecondActivation false. Absent on
    // every activation
    entry?: number;
    // a barter's hold of its merchant's container (target), the merchant's
    // form id; absent on every other activation (SCHEMA_VERSION 90, ADR-063)
    merchant?: number;
    // the opener's engine's contents of a container (target) on the player's
    // press of it, each base once with its count summed above zero, the
    // record of a container the server holds none of; absent on a second
    // activation, an entry, a barter's hold and a reference that is no
    // container (SCHEMA_VERSION 90, ADR-063)
    contents?: { item: number; count: number }[];
}
