import { MsgType } from "../../messages";

export interface PlayerBowShotMessage {
    t: MsgType.PlayerBowShot,
    weaponId: number,
    ammoId: number,
    power: number,
    isSunGazing: boolean,
    // the aim when the arrow left, radians
    aimAngle: number,
    aimHeading: number
};
