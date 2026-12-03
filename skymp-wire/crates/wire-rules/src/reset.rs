//! A reference at its cell's reset (ADR-095 decisions 1 and 4, ADR-068). One
//! clock, the host's engine's: the cell's host's engine resets the cell it
//! hosts and each reference its reset pass reaches, and reports each as its
//! owner's `ObjectReference.Reset` on the reference, the row a script's own
//! Reset is. What the server records of the reference returns to what its
//! cell's reset makes of it: a container whose base respawns is rolled again
//! from its base's lists (fn 19804: CONT_DATA's kRespawn, TESObjectCONT.h:22),
//! a dead NPC stands again at its placement, a harvested flora or a taken item
//! is back, and its script record is dropped. Each once per grant of its
//! cell, the bound that keeps a host's repeated reports from doing it again
//! and again. The owner step (the cell's host at the epoch, or an actor's
//! simulator) is the natives table's; the server applies the effects.

/// What the server records of a reference that its cell's reset returns.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct Held {
    /// A container whose base respawns: its contents are rolled again.
    pub respawning_container: bool,
    /// A dead actor's body.
    pub body: Option<Body>,
    /// A harvested flora or a taken item.
    pub harvested: bool,
    /// A script record.
    pub scripted: bool,
}

/// A dead actor, as its reset reads it.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct Body {
    /// A player's: a player's death is the players' respawn's, never a cell's.
    pub player: bool,
    /// A unique base, which the engine never respawns.
    pub unique: bool,
    /// Placed dead by the game files: the engine never raises it.
    pub placed_dead: bool,
    /// A summon, whose end is its effect's.
    pub summon: bool,
}

/// What a reset does to the record.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct Effects {
    /// The container's contents rolled again from its base's lists.
    pub roll: bool,
    /// The dead actor stood at its placement, rolled anew.
    pub stand: bool,
    /// The harvest or the take undone.
    pub regrow: bool,
    /// The script record dropped.
    pub forget: bool,
}

/// The answer to an owner's Reset of a reference.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Verdict {
    /// The record is reset by these effects.
    Reset(Effects),
    /// The reference was reset at this grant already: the record stands.
    Done,
    /// Nothing the server records of it is something its cell's reset
    /// returns: the record stands.
    Kept,
}

/// An owner's Reset of a reference that holds `held`, last reset at the grant
/// epoch `reset_at` (0 for never), reported at the grant epoch `epoch`.
#[must_use]
pub fn judge(held: Held, reset_at: u32, epoch: u32) -> Verdict {
    let stand = held.body.is_some_and(|b| !(b.player || b.unique || b.placed_dead || b.summon));
    let effects = Effects { roll: held.respawning_container, stand, regrow: held.harvested, forget: held.scripted };
    if effects == Effects::default() {
        Verdict::Kept
    } else if reset_at != 0 && reset_at == epoch {
        Verdict::Done
    } else {
        Verdict::Reset(effects)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const CHEST: Held = Held { respawning_container: true, body: None, harvested: false, scripted: false };
    const BANDIT: Held = Held { respawning_container: false, body: Some(Body { player: false, unique: false, placed_dead: false, summon: false }), harvested: false, scripted: false };

    #[test]
    fn a_container_whose_base_does_not_respawn_is_not_rolled_again() {
        assert_eq!(judge(Held::default(), 0, 3), Verdict::Kept);
        assert_eq!(judge(Held::default(), 2, 3), Verdict::Kept);
    }

    #[test]
    fn a_reference_is_reset_once_per_grant() {
        assert_eq!(judge(CHEST, 0, 3), Verdict::Reset(Effects { roll: true, ..Effects::default() }));
        assert_eq!(judge(CHEST, 3, 3), Verdict::Done);
        // the next grant of its cell resets it again
        assert_eq!(judge(CHEST, 3, 4), Verdict::Reset(Effects { roll: true, ..Effects::default() }));
    }

    #[test]
    fn a_dead_npc_stands_again_and_a_player_unique_placed_dead_or_summoned_body_does_not() {
        assert_eq!(judge(BANDIT, 0, 3), Verdict::Reset(Effects { stand: true, ..Effects::default() }));
        for body in [
            Body { player: true, ..Body::default() },
            Body { unique: true, ..Body::default() },
            Body { placed_dead: true, ..Body::default() },
            Body { summon: true, ..Body::default() },
        ] {
            assert_eq!(judge(Held { body: Some(body), ..Held::default() }, 0, 3), Verdict::Kept, "{body:?}");
        }
    }

    #[test]
    fn a_harvest_comes_back_and_a_script_record_is_dropped() {
        assert_eq!(judge(Held { harvested: true, ..Held::default() }, 0, 3), Verdict::Reset(Effects { regrow: true, ..Effects::default() }));
        assert_eq!(judge(Held { scripted: true, ..Held::default() }, 0, 3), Verdict::Reset(Effects { forget: true, ..Effects::default() }));
        // a scripted container both
        let both = Held { scripted: true, ..CHEST };
        assert_eq!(judge(both, 0, 3), Verdict::Reset(Effects { roll: true, forget: true, ..Effects::default() }));
    }
}
