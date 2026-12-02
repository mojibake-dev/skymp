import { MsgType } from "../../messages";

// ADR-035: this game hosts the cell from now,
// at this epoch (one counter per cell, up at every grant). From the server,
// reliable; a grant whose epoch is not above the last seen for the cell in
// this connection is ignored (HostService).
export interface HostGrantMessage {
    t: MsgType.HostGrant;
    cell: number;
    epoch: number;
    // the Calendar hour at which the cell's last host left it, with the first grant after the cell stood unhosted:
    // this game hands it to its engine as the cell's detach time, and the engine's own reset pass decides
    leftHour?: number;
}
