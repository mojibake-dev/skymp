//! A script's write to a form nobody owns (ADR-068's one script system,
//! ADR-063: what nobody owns is the world's). A faction's relation to
//! another faction and an actor base's essential flag belong to no cell and
//! no player, and the engine keeps one value of each per game. A script
//! writes them where it runs: a dialogue line's fragment on the talker's
//! game, a world trigger's script on its cell's host. So the game whose
//! script made the write reports it through the seam (ScriptCall 75,
//! wire-rules natives `Keep::Record`), the server keeps it as the world's
//! and every other game applies it, at once and at a later login.
//!
//! The natives: Faction.SetAlly, SetEnemy and SetReaction, and
//! ActorBase.SetEssential. The record is the writes that still stand, in the
//! order they were made, each the call as its script made it, so a game that
//! applies them in that order ends where the reporting games did. A write
//! replaces the kept writes it makes moot: SetAlly and SetEnemy set both
//! directions of a pair of factions, so either replaces every kept write on
//! that pair, whichever faction it was called on; SetReaction sets one
//! direction and replaces the kept SetReaction of that direction alone;
//! SetEssential replaces the base's kept one. A write the record already
//! ends with for its pair or its base is folded: nothing is written or
//! relayed (a quest stage's fragment runs on every game that applies the
//! stage, and each reports the same write).
//!
//! Refusals, logged by name: E_WORLDFORM_FORM (the self is no record of the
//! native's class: a FACT, an NPC_), E_WORLDFORM_OTHER (the other faction is
//! no FACT), E_WORLDFORM_VALUE (a reaction outside the engine's four, 0
//! neutral to 3 friend), E_WORLDFORM_FULL (the record holds [`MAX_WRITES`]).
//! R2, unvalidated: the script's game ran the call; its shape is bounded,
//! its truth is that game's word.

/// One of the natives, with the arguments its script gave it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Call {
    /// Faction.SetAlly(other, self a friend to other, other a friend to
    /// self): both directions of the pair.
    Ally {
        /// The other faction.
        other: u32,
        /// The first flag.
        to_other: bool,
        /// The second flag.
        to_self: bool,
    },
    /// Faction.SetEnemy(other, self neutral to other, other neutral to
    /// self): both directions of the pair.
    Enemy {
        /// The other faction.
        other: u32,
        /// The first flag.
        to_other: bool,
        /// The second flag.
        to_self: bool,
    },
    /// Faction.SetReaction(other, value): this faction's reaction to the
    /// other, one direction.
    Reaction {
        /// The other faction.
        other: u32,
        /// The reaction, 0 neutral, 1 enemy, 2 ally, 3 friend.
        value: i64,
    },
    /// ActorBase.SetEssential(on).
    Essential {
        /// The flag.
        on: bool,
    },
}

/// A write: the form it was called on and the call.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Write {
    /// The call's self: a FACT or an NPC_ of the load order both ends
    /// share.
    pub form: u32,
    /// The call.
    pub call: Call,
}

/// What the core read of a write's forms from the master files.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Facts {
    /// The self is a record of the native's class: a FACT for a faction's
    /// native, an NPC_ for SetEssential.
    pub form_fits: bool,
    /// The other faction is a FACT record; unread for SetEssential.
    pub other_is_fact: bool,
}

/// How many writes the record holds: a world's scripts set far fewer.
pub const MAX_WRITES: usize = 512;

/// Why a write is refused.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Code {
    /// The self is no record of the native's class.
    Form,
    /// The other faction is no FACT record.
    Other,
    /// A reaction outside 0 to 3.
    Value,
    /// The record is full.
    Full,
}

impl Code {
    /// The stable name the server logs.
    #[must_use]
    pub fn name(self) -> &'static str {
        match self {
            Code::Form => "E_WORLDFORM_FORM",
            Code::Other => "E_WORLDFORM_OTHER",
            Code::Value => "E_WORLDFORM_VALUE",
            Code::Full => "E_WORLDFORM_FULL",
        }
    }
}

/// The rule's word on one write.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Verdict {
    /// The write is kept at the record's end; `drops` are the kept writes it
    /// replaces, by their places in the record, ascending.
    Recorded {
        /// The places of the kept writes to drop.
        drops: Vec<usize>,
    },
    /// The record ends with this write already: nothing is written or
    /// relayed.
    Folded,
    /// Refused, logged by the code's name with why.
    Refuse(Code, String),
}

/// The pair of factions a faction's write is about, the smaller id first;
/// none for a base's flag.
fn pair_of(write: &Write) -> Option<(u32, u32)> {
    match write.call {
        Call::Ally { other, .. } | Call::Enemy { other, .. } | Call::Reaction { other, .. } => Some((write.form.min(other), write.form.max(other))),
        Call::Essential { .. } => None,
    }
}

/// Whether two writes are about one thing: one pair of factions, or one
/// base's essential flag.
pub(crate) fn same_subject(a: &Write, b: &Write) -> bool {
    match (pair_of(a), pair_of(b)) {
        (Some(x), Some(y)) => x == y,
        (None, None) => a.form == b.form,
        _ => false,
    }
}

/// Whether `new` makes the kept write `old` moot.
pub(crate) fn replaces(new: &Write, old: &Write) -> bool {
    if !same_subject(new, old) {
        return false;
    }
    match (new.call, old.call) {
        // one direction: the kept reaction of the same direction alone
        (Call::Reaction { .. }, Call::Reaction { .. }) => new.form == old.form,
        (Call::Reaction { .. }, _) => false,
        // both directions, or the base's flag: every kept write on it
        _ => true,
    }
}

/// One write against the record's kept writes, over the facts the core
/// gathered.
#[must_use]
pub fn judge(kept: &[Write], write: Write, facts: Facts) -> Verdict {
    if !facts.form_fits {
        return Verdict::Refuse(Code::Form, format!("{:x} is no record of the native's class", write.form));
    }
    match write.call {
        Call::Ally { other, .. } | Call::Enemy { other, .. } | Call::Reaction { other, .. } if !facts.other_is_fact => {
            return Verdict::Refuse(Code::Other, format!("{other:x} is no FACT record"));
        }
        Call::Reaction { value, .. } if !(0..=3).contains(&value) => {
            return Verdict::Refuse(Code::Value, format!("a reaction of {value} is outside 0 to 3"));
        }
        _ => {}
    }
    // the record ends with this write for its subject: the last kept write
    // about the same pair or base is this one
    if kept.iter().rev().find(|k| same_subject(k, &write)) == Some(&write) {
        return Verdict::Folded;
    }
    let drops: Vec<usize> = kept.iter().enumerate().filter(|(_, k)| replaces(&write, k)).map(|(i, _)| i).collect();
    if kept.len().saturating_sub(drops.len()) >= MAX_WRITES {
        return Verdict::Refuse(Code::Full, format!("the record holds {MAX_WRITES} writes"));
    }
    Verdict::Recorded { drops }
}

#[cfg(test)]
mod tests {
    use super::*;

    // Winterhold: the jail's faction and the player's, and Thonar's base
    const JAIL: u32 = 0xea8;
    const PLAYERS: u32 = 0xdb1;
    const THONAR: u32 = 0x133ba;
    const FITS: Facts = Facts { form_fits: true, other_is_fact: true };

    fn ally(form: u32, other: u32) -> Write {
        Write { form, call: Call::Ally { other, to_other: false, to_self: false } }
    }
    fn enemy(form: u32, other: u32) -> Write {
        Write { form, call: Call::Enemy { other, to_other: false, to_self: false } }
    }
    fn reaction(form: u32, other: u32, value: i64) -> Write {
        Write { form, call: Call::Reaction { other, value } }
    }
    fn essential(form: u32, on: bool) -> Write {
        Write { form, call: Call::Essential { on } }
    }
    fn recorded(drops: &[usize]) -> Verdict {
        Verdict::Recorded { drops: drops.to_vec() }
    }

    // the Chill's trigger made the two factions enemies on its host when a
    // prisoner walked out; the next arrest's line allies them again on the
    // arrested player's game
    #[test]
    fn an_arrests_ally_replaces_the_escapes_enemy_on_the_pair() {
        assert_eq!(judge(&[], enemy(JAIL, PLAYERS), FITS), recorded(&[]));
        assert_eq!(judge(&[enemy(JAIL, PLAYERS)], ally(JAIL, PLAYERS), FITS), recorded(&[0]));
        // called on the other faction of the pair, it is the same pair
        assert_eq!(judge(&[enemy(JAIL, PLAYERS)], ally(PLAYERS, JAIL), FITS), recorded(&[0]));
        // another pair's write stands
        assert_eq!(judge(&[enemy(JAIL, 0x1bcc0), enemy(JAIL, PLAYERS)], ally(JAIL, PLAYERS), FITS), recorded(&[1]));
    }

    // a stage's fragment runs on every game that applies the stage: the
    // second game's report of the same write changes nothing
    #[test]
    fn a_write_the_record_ends_with_is_folded() {
        assert_eq!(judge(&[essential(THONAR, false)], essential(THONAR, false), FITS), Verdict::Folded);
        assert_eq!(judge(&[ally(JAIL, PLAYERS)], ally(JAIL, PLAYERS), FITS), Verdict::Folded);
        // the flags are the write's own
        let friend = Write { form: JAIL, call: Call::Ally { other: PLAYERS, to_other: true, to_self: false } };
        assert_eq!(judge(&[ally(JAIL, PLAYERS)], friend, FITS), recorded(&[0]));
        // an older identical write under a later one on the pair is no fold
        assert_eq!(judge(&[ally(JAIL, PLAYERS), reaction(JAIL, PLAYERS, 1)], ally(JAIL, PLAYERS), FITS), recorded(&[0, 1]));
    }

    #[test]
    fn a_reaction_replaces_its_own_direction_alone() {
        let kept = [ally(JAIL, PLAYERS), reaction(JAIL, PLAYERS, 1), reaction(PLAYERS, JAIL, 0)];
        // the same direction's kept reaction goes; the pair's ally and the
        // other direction stay, since they still decide what it does not set
        assert_eq!(judge(&kept, reaction(JAIL, PLAYERS, 2), FITS), recorded(&[1]));
        assert_eq!(judge(&kept, reaction(PLAYERS, JAIL, 3), FITS), recorded(&[2]));
        // a pair's ally or enemy sets both directions: all three go
        assert_eq!(judge(&kept, enemy(PLAYERS, JAIL), FITS), recorded(&[0, 1, 2]));
    }

    #[test]
    fn a_bases_essential_flag_is_its_own() {
        assert_eq!(judge(&[ally(JAIL, PLAYERS)], essential(THONAR, false), FITS), recorded(&[]));
        assert_eq!(judge(&[essential(THONAR, false), essential(0x13480, true)], essential(THONAR, true), FITS), recorded(&[0]));
        // a base and a faction of one id are never one subject
        assert_eq!(judge(&[essential(JAIL, false)], ally(JAIL, PLAYERS), FITS), recorded(&[]));
    }

    #[test]
    fn the_refusals_have_their_names() {
        let refused = |v: Verdict| match v {
            Verdict::Refuse(code, _) => Some(code.name()),
            _ => None,
        };
        assert_eq!(refused(judge(&[], ally(JAIL, PLAYERS), Facts { form_fits: false, ..FITS })), Some("E_WORLDFORM_FORM"));
        assert_eq!(refused(judge(&[], ally(JAIL, PLAYERS), Facts { other_is_fact: false, ..FITS })), Some("E_WORLDFORM_OTHER"));
        assert_eq!(refused(judge(&[], reaction(JAIL, PLAYERS, 4), FITS)), Some("E_WORLDFORM_VALUE"));
        assert_eq!(refused(judge(&[], reaction(JAIL, PLAYERS, -1), FITS)), Some("E_WORLDFORM_VALUE"));
        let full: Vec<Write> = (0..MAX_WRITES).map(|i| essential(0x1000 + u32::try_from(i).unwrap_or(0), false)).collect();
        assert_eq!(refused(judge(&full, essential(0x9000, false), FITS)), Some("E_WORLDFORM_FULL"));
        // a fitting write has no refusal to name
        assert_eq!(refused(judge(&[], ally(JAIL, PLAYERS), FITS)), None);
        // a base's flag reads no other faction
        assert_eq!(judge(&[], essential(THONAR, false), Facts { other_is_fact: false, ..FITS }), recorded(&[]));
    }

    #[test]
    fn a_full_record_takes_a_replacement_and_no_new_subject() {
        let kept: Vec<Write> = (0..MAX_WRITES).map(|i| essential(0x1000 + u32::try_from(i).unwrap_or(0), false)).collect();
        assert_eq!(judge(&kept, essential(0x1000, true), FITS), recorded(&[0]));
        assert!(matches!(judge(&kept, essential(0x9000, false), FITS), Verdict::Refuse(Code::Full, _)));
    }
}
