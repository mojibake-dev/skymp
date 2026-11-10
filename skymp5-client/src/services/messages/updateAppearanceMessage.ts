import { MsgType } from "../../messages";
import { Appearance } from "../../sync/appearance";
import { RaceOverlay } from "../../sync/raceOverlay";

export interface UpdateAppearanceMessage {
    t: MsgType.UpdateAppearance;
    idx: number;
    data: Appearance | null;
    // ADR-068 rung 5, the race overlay (sync/raceOverlay.ts): from the server, the
    // race overlay that holds with this look; absent for none (it ends with
    // the race's return)
    overlay?: RaceOverlay;
}
