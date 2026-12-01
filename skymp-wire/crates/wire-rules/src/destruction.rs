//! Destruction ("traps follow the interaction", ADR-068's
//! DestructionStage row): a single-use result recorded once. Every seat runs
//! the trap family
//! itself (cosmetic copies), so the same oil lamp falls, or the same
//! tripwire snaps, on several engines; what must agree is the result the
//! world keeps: a reference's destruction stage and its destroyed flag. The
//! seat whose engine reached a step first reports it (the stage the engine's
//! destruction raised, or SetDestroyed); the server records it (R2: the
//! seat's engine computed it) and tells the reference's other listeners, and
//! a seat that subscribes later, or after a restart, is served the record.
//!
//! A report only moves the record forward, the engine's own shape: a
//! destruction stage only rises (DamageObject never repairs) and the
//! destroyed flag only goes true for a spent trap. So the first report of
//! each step wins; a report equal to the record, or behind it, changes
//! nothing, which is how the second seat's copy of the same firing is
//! dropped. The core gathers the record (the game files' state when the
//! reference has none: stage 0, not destroyed) and asks here; the reference,
//! its kind and the reporter's loaded cell are the core's checks.
//!
//! The record moves back by its owner's word alone ([`write`]): a script on
//! the game that owns the reference lifts the destroyed flag
//! (SetDestroyed(false)) or clears the destruction (ClearDestruction), as an
//! ore vein's does when it resets. The owner step is the core's and the
//! natives table's; here the write is applied to the record.

/// The highest stage a report may name: wire-validate's bound (a stage past
/// it is refused at the edge, `E_VAL_RANGE`), kept here for a report that
/// reaches the core another way. A destructible's stages are a handful
/// (Skyrim.esm's oil lamp has two, OilTrapDestroyed.nif and
/// FXEmptyObject.nif).
pub const MAX_STAGE: u8 = 127;

/// A reference's destruction as the server records it.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct Destruction {
    /// The destruction stage the engine reached, 0 for none.
    pub stage: u8,
    /// The reference is destroyed (a spent trap: SetDestroyed(true)).
    pub destroyed: bool,
}

/// The answer to one report.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ReportVerdict {
    /// The report moved the record a step (the stage rose, or the reference
    /// went destroyed): the record after, to write and to relay.
    Recorded(Destruction),
    /// The report equals the record or lies behind it: the record stands.
    Stands(Destruction),
    /// A stage past [`MAX_STAGE`]: nothing changes.
    Range,
}

/// A report of `stage` and `destroyed` against `record`: the stage only
/// rises, destroyed only goes true, and a report that moves neither changes
/// nothing (the first report of each step wins).
#[must_use]
pub fn report(record: Destruction, stage: u8, destroyed: bool) -> ReportVerdict {
    if stage > MAX_STAGE {
        return ReportVerdict::Range;
    }
    let after = Destruction { stage: record.stage.max(stage), destroyed: record.destroyed || destroyed };
    if after == record {
        ReportVerdict::Stands(record)
    } else {
        ReportVerdict::Recorded(after)
    }
}

/// A write its owner's script made to a reference's destruction: the calls
/// that move the record back as well as forward.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Write {
    /// `ObjectReference.SetDestroyed(on)`: the destroyed flag set or lifted.
    Destroyed(bool),
    /// `ObjectReference.ClearDestruction()`: the stage back to none.
    Clear,
}

/// The answer to one write.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum WriteVerdict {
    /// The write changed the record: the record after, to keep and to relay.
    Recorded(Destruction),
    /// The record says so already: it stands, and nothing is relayed.
    Folded(Destruction),
}

/// An owner's `write` against `record`: each call changes its own half and
/// leaves the other, as the script made it. SetDestroyed sets or lifts the
/// flag and keeps the stage; ClearDestruction takes the stage to none and
/// keeps the flag (a script that means both calls both, as the ore vein's
/// reset does). A write the record holds already is folded.
#[must_use]
pub fn write(record: Destruction, write: Write) -> WriteVerdict {
    let after = match write {
        Write::Destroyed(on) => Destruction { destroyed: on, ..record },
        Write::Clear => Destruction { stage: 0, ..record },
    };
    if after == record {
        WriteVerdict::Folded(record)
    } else {
        WriteVerdict::Recorded(after)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use proptest::prelude::*;

    const NONE: Destruction = Destruction { stage: 0, destroyed: false };

    #[test]
    fn the_first_report_of_a_stage_rise_is_recorded() {
        // the lamp's first shot: stage 1 over the game files' state
        assert_eq!(report(NONE, 1, false), ReportVerdict::Recorded(Destruction { stage: 1, destroyed: false }));
        // its fall's end, stage 2
        let one = Destruction { stage: 1, destroyed: false };
        assert_eq!(report(one, 2, false), ReportVerdict::Recorded(Destruction { stage: 2, destroyed: false }));
    }

    #[test]
    fn an_equal_report_changes_nothing() {
        // the second seat's copy of the same firing
        let one = Destruction { stage: 1, destroyed: false };
        assert_eq!(report(one, 1, false), ReportVerdict::Stands(one));
        // the game files' state reported as it is
        assert_eq!(report(NONE, 0, false), ReportVerdict::Stands(NONE));
        let spent = Destruction { stage: 0, destroyed: true };
        assert_eq!(report(spent, 0, true), ReportVerdict::Stands(spent));
    }

    #[test]
    fn a_lower_report_changes_nothing() {
        let two = Destruction { stage: 2, destroyed: false };
        assert_eq!(report(two, 1, false), ReportVerdict::Stands(two));
        assert_eq!(report(two, 0, false), ReportVerdict::Stands(two));
    }

    #[test]
    fn destroyed_only_goes_true() {
        // the tripwire's SetDestroyed(true) after its firing
        assert_eq!(report(NONE, 0, true), ReportVerdict::Recorded(Destruction { stage: 0, destroyed: true }));
        // a later report of a whole copy never brings it back
        let spent = Destruction { stage: 0, destroyed: true };
        assert_eq!(report(spent, 0, false), ReportVerdict::Stands(spent));
    }

    #[test]
    fn each_step_counts_on_its_own() {
        // a destroyed report behind the stage keeps the stage and records the
        // flag; a stage report past a destroyed record keeps the flag
        let two = Destruction { stage: 2, destroyed: false };
        assert_eq!(report(two, 1, true), ReportVerdict::Recorded(Destruction { stage: 2, destroyed: true }));
        let spent = Destruction { stage: 0, destroyed: true };
        assert_eq!(report(spent, 3, false), ReportVerdict::Recorded(Destruction { stage: 3, destroyed: true }));
    }

    #[test]
    fn a_stage_past_the_bound_changes_nothing() {
        assert_eq!(report(NONE, MAX_STAGE, false), ReportVerdict::Recorded(Destruction { stage: MAX_STAGE, destroyed: false }));
        assert_eq!(report(NONE, MAX_STAGE.saturating_add(1), false), ReportVerdict::Range);
        assert_eq!(report(NONE, u8::MAX, true), ReportVerdict::Range);
    }

    #[test]
    fn an_owners_set_destroyed_sets_and_lifts_the_flag_and_keeps_the_stage() {
        // a vein mined out: its depleted stage stands, its script marks it
        let depleted = Destruction { stage: 1, destroyed: false };
        let spent = Destruction { stage: 1, destroyed: true };
        assert_eq!(write(depleted, Write::Destroyed(true)), WriteVerdict::Recorded(spent));
        // its reset lifts the mark; the stage is ClearDestruction's
        assert_eq!(write(spent, Write::Destroyed(false)), WriteVerdict::Recorded(depleted));
        // the record says so already
        assert_eq!(write(spent, Write::Destroyed(true)), WriteVerdict::Folded(spent));
        assert_eq!(write(NONE, Write::Destroyed(false)), WriteVerdict::Folded(NONE));
    }

    #[test]
    fn an_owners_clear_takes_the_stage_to_none_and_keeps_the_flag() {
        let spent = Destruction { stage: 1, destroyed: true };
        assert_eq!(write(spent, Write::Clear), WriteVerdict::Recorded(Destruction { stage: 0, destroyed: true }));
        assert_eq!(write(Destruction { stage: MAX_STAGE, destroyed: false }, Write::Clear), WriteVerdict::Recorded(NONE));
        // nothing to clear
        assert_eq!(write(NONE, Write::Clear), WriteVerdict::Folded(NONE));
        assert_eq!(write(Destruction { stage: 0, destroyed: true }, Write::Clear), WriteVerdict::Folded(Destruction { stage: 0, destroyed: true }));
    }

    #[test]
    fn a_reset_vein_is_whole_and_its_next_mining_out_is_recorded_again() {
        // the vein's reset: the destruction cleared, then the mark lifted
        let spent = Destruction { stage: 1, destroyed: true };
        let cleared = Destruction { stage: 0, destroyed: true };
        assert_eq!(write(spent, Write::Clear), WriteVerdict::Recorded(cleared));
        assert_eq!(write(cleared, Write::Destroyed(false)), WriteVerdict::Recorded(NONE));
        // mined out a second time: the same rise as the first, recorded
        assert_eq!(report(NONE, 1, false), ReportVerdict::Recorded(Destruction { stage: 1, destroyed: false }));
        assert_eq!(report(NONE, 1, true), ReportVerdict::Recorded(spent));
    }

    proptest! {
        #[test]
        fn the_record_never_moves_back_and_a_report_lands_once(
            stage in any::<u8>(), destroyed in any::<bool>(),
            record_stage in 0..=MAX_STAGE, record_destroyed in any::<bool>(),
        ) {
            let record = Destruction { stage: record_stage, destroyed: record_destroyed };
            match report(record, stage, destroyed) {
                ReportVerdict::Recorded(after) => {
                    prop_assert!(after.stage >= record.stage);
                    prop_assert!(after.destroyed || !record.destroyed);
                    prop_assert!(after != record);
                    // the same report again: the first one won
                    prop_assert_eq!(report(after, stage, destroyed), ReportVerdict::Stands(after));
                }
                ReportVerdict::Stands(kept) => {
                    prop_assert_eq!(kept, record);
                    prop_assert!(stage <= record.stage && (!destroyed || record.destroyed));
                }
                ReportVerdict::Range => prop_assert!(stage > MAX_STAGE),
            }
        }

        #[test]
        fn a_write_lands_once_and_touches_its_own_half(
            on in any::<bool>(), clear in any::<bool>(),
            record_stage in 0..=MAX_STAGE, record_destroyed in any::<bool>(),
        ) {
            let record = Destruction { stage: record_stage, destroyed: record_destroyed };
            let w = if clear { Write::Clear } else { Write::Destroyed(on) };
            let want = if clear { Destruction { stage: 0, ..record } } else { Destruction { destroyed: on, ..record } };
            match write(record, w) {
                WriteVerdict::Recorded(after) => {
                    prop_assert_eq!(after, want);
                    prop_assert!(after != record);
                    // the same write again: folded
                    prop_assert_eq!(write(after, w), WriteVerdict::Folded(after));
                }
                WriteVerdict::Folded(kept) => {
                    prop_assert_eq!(kept, record);
                    prop_assert_eq!(want, record);
                }
            }
        }
    }
}
