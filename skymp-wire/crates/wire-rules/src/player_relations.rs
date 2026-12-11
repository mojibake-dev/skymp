//! A faction's relation to a players' faction is each player's own (ADR-063:
//! one owner per piece of state). The engine holds one relation per pair of
//! factions, and every player is in each faction the player's base lists
//! (its SNAM: Skyrim.esm's PlayerFaction among them), so on a game such a
//! faction is that game's own player alone. A write naming one (the Chill's
//! escape trigger's Faction.SetEnemy on the jail's faction, the arrest line's
//! SetAlly) is about the player whose script made it, or for whom another
//! game ran it: kept on that player's record with the shared clock's day, run
//! on that player's game alone, and served to it at its login. A write naming
//! no players' faction stays the world's ([`crate::world_forms`]).
//!
//! The record keeps the writes that still stand, in their order, as the
//! world's record does, with one more rule: while a term stands, a write
//! made after its arrest keeps the writes it replaces that were made at or
//! before the arrest, so the relation the arrest left can come back. A
//! prisoner killed inside its jail's cell stands again there as its arrest
//! left it: [`undo_since`] drops the writes made after the arrest and names
//! what its game runs to return each pair to the relation before them (the
//! pair's writes that remain, or the game files' relation when none does).
//!
//! Refusals as the world's: E_WORLDFORM_FORM, E_WORLDFORM_OTHER,
//! E_WORLDFORM_VALUE, and E_WORLDFORM_FULL past [`MAX_ENTRIES`]. R2,
//! unvalidated: the player's game ran the call; its shape is bounded.

use crate::world_forms::{replaces, same_subject, Call, Code, Facts, Verdict, Write};

/// How many writes one player's record holds: a pair keeps at most its
/// writes from before a term's arrest and one after it.
pub const MAX_ENTRIES: usize = 64;

/// One write kept on a player's record and the shared clock's day it was
/// made at.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Entry {
    /// The write.
    pub write: Write,
    /// The shared clock's day (days passed) at the write.
    pub day: f64,
}

/// Whether a write names one of the players' factions `players` (the
/// factions the player's base lists): a faction's relation whose self or
/// other faction is one. A base's flag names none.
#[must_use]
pub fn names_players(write: &Write, players: &[u32]) -> bool {
    other_of(write).is_some_and(|other| players.iter().any(|&p| p != 0 && (write.form == p || other == p)))
}

/// The other faction of a faction's relation write; none for a base's flag.
fn other_of(write: &Write) -> Option<u32> {
    match write.call {
        Call::Ally { other, .. } | Call::Enemy { other, .. } | Call::Reaction { other, .. } => Some(other),
        Call::Essential { .. } => None,
    }
}

/// One write at `day` against a player's kept entries, over the facts the
/// core gathered. `arrested_at` is the day the player's standing term's
/// arrest was made, none while no term stands: a write after it keeps the
/// entries it replaces that were made at or before it.
#[must_use]
pub fn judge(kept: &[Entry], write: Write, day: f64, arrested_at: Option<f64>, facts: Facts) -> Verdict {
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
        Call::Essential { .. } => {
            return Verdict::Refuse(Code::Form, format!("{:x}'s essential flag names no player's faction", write.form));
        }
        _ => {}
    }
    if kept.iter().rev().find(|k| same_subject(&k.write, &write)).map(|k| k.write) == Some(write) {
        return Verdict::Folded;
    }
    let after_arrest = arrested_at.filter(|at| day > *at);
    let drops: Vec<usize> = kept
        .iter()
        .enumerate()
        .filter(|(_, k)| replaces(&write, &k.write) && after_arrest.is_none_or(|at| k.day > at))
        .map(|(i, _)| i)
        .collect();
    if kept.len().saturating_sub(drops.len()) >= MAX_ENTRIES {
        return Verdict::Refuse(Code::Full, format!("the player's record holds {MAX_ENTRIES} writes"));
    }
    Verdict::Recorded { drops }
}

/// What an undo of the writes made after an arrest does.
#[derive(Debug, Clone, PartialEq, Default)]
pub struct Undo {
    /// The places of the entries to drop, ascending.
    pub drops: Vec<usize>,
    /// The writes the player's game runs, in order, to return the pairs the
    /// dropped entries were about to the entries that remain.
    pub runs: Vec<Write>,
    /// The pairs no remaining entry is about, each as (form, other): the
    /// player's game is given the game files' relation of each, both ways.
    pub files: Vec<(u32, u32)>,
}

/// The undo of every write a player made after its arrest at `arrested_at`
/// (a prisoner killed inside its jail's cell stands again as its arrest
/// left it).
#[must_use]
pub fn undo_since(kept: &[Entry], arrested_at: f64) -> Undo {
    let mut undo = Undo::default();
    let mut touched: Vec<Write> = Vec::new();
    for (i, entry) in kept.iter().enumerate() {
        if entry.day > arrested_at {
            undo.drops.push(i);
            if !touched.iter().any(|t| same_subject(t, &entry.write)) {
                touched.push(entry.write);
            }
        }
    }
    for pair in touched {
        let remaining: Vec<Write> = kept.iter().filter(|k| k.day <= arrested_at && same_subject(&k.write, &pair)).map(|k| k.write).collect();
        if remaining.is_empty() {
            undo.files.extend(other_of(&pair).map(|other| (pair.form, other)));
        } else {
            undo.runs.extend(remaining);
        }
    }
    undo
}

#[cfg(test)]
mod tests {
    use super::*;

    // Winterhold's jail faction and the players'
    const JAIL: u32 = 0xea8;
    const PLAYERS: u32 = 0xdb1;
    const FITS: Facts = Facts { form_fits: true, other_is_fact: true };

    fn ally(form: u32, other: u32) -> Write {
        Write { form, call: Call::Ally { other, to_other: false, to_self: false } }
    }
    fn enemy(form: u32, other: u32) -> Write {
        Write { form, call: Call::Enemy { other, to_other: false, to_self: false } }
    }
    fn at(write: Write, day: f64) -> Entry {
        Entry { write, day }
    }
    fn recorded(drops: &[usize]) -> Verdict {
        Verdict::Recorded { drops: drops.to_vec() }
    }

    #[test]
    fn a_relation_names_a_players_faction_on_either_side() {
        // the player's base's factions as Skyrim.esm's NPC_ 0x7 lists them
        let players = [0x9e0c9, 0xf2073, PLAYERS, 0x8f3e8];
        assert!(names_players(&enemy(JAIL, PLAYERS), &players));
        assert!(names_players(&ally(PLAYERS, JAIL), &players));
        assert!(names_players(&ally(JAIL, 0x8f3e8), &players));
        assert!(!names_players(&enemy(JAIL, 0x1bcc0), &players));
        assert!(!names_players(&Write { form: PLAYERS, call: Call::Essential { on: true } }, &players));
        assert!(!names_players(&enemy(JAIL, PLAYERS), &[]));
        assert!(!names_players(&enemy(JAIL, 0), &[0]));
    }

    #[test]
    fn with_no_term_a_write_replaces_its_pair_as_the_worlds_does() {
        assert_eq!(judge(&[at(ally(JAIL, PLAYERS), 1.0)], enemy(JAIL, PLAYERS), 2.0, None, FITS), recorded(&[0]));
        assert_eq!(judge(&[at(ally(JAIL, PLAYERS), 1.0)], ally(PLAYERS, JAIL), 2.0, None, FITS), recorded(&[0]));
        assert_eq!(judge(&[at(enemy(JAIL, PLAYERS), 1.0)], enemy(JAIL, PLAYERS), 2.0, None, FITS), Verdict::Folded);
    }

    // the arrest's line allied the pair at the arrest; the escape's trigger
    // makes them enemies after it: the ally stays, for an in-jail respawn
    #[test]
    fn a_write_after_the_arrest_keeps_what_the_arrest_left() {
        let kept = [at(ally(JAIL, PLAYERS), 10.0)];
        assert_eq!(judge(&kept, enemy(JAIL, PLAYERS), 10.25, Some(10.0), FITS), recorded(&[]));
        // a later write after the arrest replaces the earlier one after it
        let kept = [at(ally(JAIL, PLAYERS), 10.0), at(enemy(JAIL, PLAYERS), 10.25)];
        assert_eq!(judge(&kept, ally(JAIL, PLAYERS), 10.5, Some(10.0), FITS), recorded(&[1]));
        // a write at the arrest itself is the arrest's: it replaces as before
        let kept = [at(enemy(JAIL, PLAYERS), 4.0)];
        assert_eq!(judge(&kept, ally(JAIL, PLAYERS), 10.0, Some(10.0), FITS), recorded(&[0]));
    }

    #[test]
    fn the_undo_drops_the_writes_after_the_arrest_and_runs_what_remains() {
        let kept = [at(ally(JAIL, PLAYERS), 10.0), at(enemy(JAIL, PLAYERS), 10.25), at(enemy(0x1bcc0, PLAYERS), 3.0)];
        assert_eq!(undo_since(&kept, 10.0), Undo { drops: vec![1], runs: vec![ally(JAIL, PLAYERS)], files: vec![] });
        // a pair with nothing from before the arrest takes the game files'
        let kept = [at(enemy(JAIL, PLAYERS), 10.25)];
        assert_eq!(undo_since(&kept, 10.0), Undo { drops: vec![0], runs: vec![], files: vec![(JAIL, PLAYERS)] });
        // nothing after the arrest: nothing to undo
        assert_eq!(undo_since(&[at(ally(JAIL, PLAYERS), 10.0)], 10.0), Undo::default());
    }

    #[test]
    fn the_refusals_are_the_worlds_and_a_base_flag_is_none_of_a_players() {
        let code = |v: Verdict| match v {
            Verdict::Refuse(code, _) => Some(code),
            _ => None,
        };
        assert_eq!(code(judge(&[], ally(JAIL, PLAYERS), 1.0, None, FITS)), None);
        assert_eq!(code(judge(&[], ally(JAIL, PLAYERS), 1.0, None, Facts { form_fits: false, ..FITS })), Some(Code::Form));
        assert_eq!(code(judge(&[], ally(JAIL, PLAYERS), 1.0, None, Facts { other_is_fact: false, ..FITS })), Some(Code::Other));
        assert_eq!(code(judge(&[], Write { form: JAIL, call: Call::Reaction { other: PLAYERS, value: 4 } }, 1.0, None, FITS)), Some(Code::Value));
        assert_eq!(code(judge(&[], Write { form: 0x133ba, call: Call::Essential { on: true } }, 1.0, None, FITS)), Some(Code::Form));
        let full: Vec<Entry> = (0..MAX_ENTRIES).map(|i| at(enemy(0x1000 + u32::try_from(i).unwrap_or(0), PLAYERS), 1.0)).collect();
        assert_eq!(code(judge(&full, enemy(JAIL, PLAYERS), 2.0, None, FITS)), Some(Code::Full));
        assert_eq!(judge(&full, ally(0x1000, PLAYERS), 2.0, None, FITS), recorded(&[0]));
    }
}
