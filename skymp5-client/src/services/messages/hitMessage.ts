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
    // the share of the hit that engine saw blocked, 0 to 1, already taken
    // out of damage (skymp-wire HitData::blocked_share; ADR-093); absent
    // as 0
    blockedShare?: number;
}

export interface HitMessage {
    t: MsgType.OnHit,
    data: Hit
}
