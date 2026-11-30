// ADR-093: a weapon hit's damage is the number the hitter's engine computed
// (its HitData.totalDamage, which the platform notes at ProcessHitVictim's call
// of the damage writer, HitNumber.h), carried on the hit report and recorded by
// the server; a spell's hit carries none.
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
    return { ...rest, damage: noted.damage } as T;
};
