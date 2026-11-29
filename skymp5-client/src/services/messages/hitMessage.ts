import { MsgType } from "../../messages";

export interface Hit {
    aggressor: number;
    isBashAttack: boolean;
    isHitBlocked: boolean;
    isPowerAttack: boolean;
    isSneakAttack: boolean;
    projectile: number;
    source: number;
    target: number;
    // the damage the engine that registered the hit computed, before
    // difficulty (skymp-wire HitData::damage; ADR-093); absent for a
    // spell's hit
    damage?: number;
}

export interface HitMessage {
    t: MsgType.OnHit,
    data: Hit
}
