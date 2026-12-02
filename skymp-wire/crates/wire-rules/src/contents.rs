//! A container's contents at its cell's reset (ADR-095 decision 4, ADR-068):
//! the cell's host's engine resets the cell it hosts, and with it each
//! container whose base respawns (fn 19804: CONT_DATA's kRespawn,
//! TESObjectCONT.h:22), refilling its own copy; the host reports that reset
//! as its owner's `ObjectReference.Reset` on the container, the row a
//! script's own Reset is. The contents are the server's record (R0), so the
//! server rolls the record again from the base's lists. Here the roll is
//! judged: a container whose base respawns, once per grant of its cell, the
//! bound that keeps a host's repeated reports from rolling the same loot
//! again and again. The owner step (the cell's host at the epoch) and the
//! subject's kind are the core's and the natives table's.

/// The answer to an owner's Reset of a container.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Verdict {
    /// The record is rolled again from the base's lists.
    Roll,
    /// The container was rolled at this grant already: the record stands.
    Rolled,
    /// The base does not respawn, so its cell's reset never resets it: the
    /// record stands.
    Kept,
}

/// An owner's Reset of a container whose base `respawns` or not, last rolled
/// by a reset at the grant epoch `rolled_at` (0 for never), reported at the
/// grant epoch `epoch`.
#[must_use]
pub fn reset(respawns: bool, rolled_at: u32, epoch: u32) -> Verdict {
    if !respawns {
        Verdict::Kept
    } else if rolled_at != 0 && rolled_at == epoch {
        Verdict::Rolled
    } else {
        Verdict::Roll
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_container_whose_base_does_not_respawn_is_not_rolled_again() {
        assert_eq!(reset(false, 0, 3), Verdict::Kept);
        assert_eq!(reset(false, 2, 3), Verdict::Kept);
    }

    #[test]
    fn a_container_is_rolled_again_once_per_grant() {
        assert_eq!(reset(true, 0, 3), Verdict::Roll);
        assert_eq!(reset(true, 3, 3), Verdict::Rolled);
        // the next grant of its cell rolls it again
        assert_eq!(reset(true, 3, 4), Verdict::Roll);
    }
}
