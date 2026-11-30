// ADR-093: a weapon hit's damage is the number the hitter's engine computed
// (its HitData.totalDamage, which the platform notes at ProcessHitVictim's call
// of the damage writer, HitNumber.h), carried on the hit report with the share
// of the hit that engine saw blocked and recorded by the server, which takes
// the share back out and applies the victim's own block; a spell's hit
// carries none.
import type { HitSourceKind } from "./hitSource";

// a weapon hit's number as the hook noted it, and the share of the hit its
// engine saw blocked, which the number already holds
export interface HitNumberNote {
    damage: number;
    blockedShare: number;
}

// the report with the engine's number for a weapon's hit, as the hook noted it
// (null: no note, the engine wrote nothing for the hit)
export const withEngineDamage = <T extends { damage?: number; blockedShare?: number }>(report: T, kind: HitSourceKind, noted: HitNumberNote | null): T => {
    const { damage: _drop, blockedShare: _dropShare, ...rest } = report;
    void _drop;
    void _dropShare;
    if (kind !== "weapon" || noted === null || !Number.isFinite(noted.damage) || noted.damage < 0) {
        return rest as T;
    }
    // the share, held to 0 to 1 as the wire takes it; one that is not a
    // number is none
    const share = Number.isFinite(noted.blockedShare) ? Math.min(1, Math.max(0, noted.blockedShare)) : 0;
    return { ...rest, damage: noted.damage, blockedShare: share } as T;
};
