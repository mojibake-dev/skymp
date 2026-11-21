import { MsgType } from "../../messages";

// The wire's id contract (wire-schema SCHEMA_VERSION's note): MsgType 84 is
// the crafting branch's CraftReport, a dead
// placeholder here (ReservedCraftReportMessage.h's pair). Never sent.
export interface ReservedCraftReportMessage {
    t: MsgType.ReservedCraftReport;
}
