// ADR-093: a weapon hit's damage is the number the hitter's engine computed
// (its HitData.totalDamage, which the platform notes at ProcessHitVictim's call
// of the damage writer, HitNumber.h), carried on the hit report and recorded by
// the server; a spell's hit carries none.
import type { HitSourceKind } from "./hitSource";

// the report with the engine's number for a weapon's hit, as the hook noted it
// (null: no note, the engine wrote nothing for the hit)
export const withEngineDamage = <T extends { damage?: number }>(report: T, kind: HitSourceKind, noted: number | null): T => {
    const { damage: _drop, ...rest } = report;
    void _drop;
    if (kind !== "weapon" || noted === null || !Number.isFinite(noted) || noted < 0) {
        return rest as T;
    }
    return { ...rest, damage: noted } as T;
};
