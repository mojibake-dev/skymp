//! A reference at its cell's reset (ADR-095 decisions 1 and 4, ADR-068). One
//! clock, the host's engine's: the cell's host's engine resets the cell it
//! hosts and each reference its reset pass reaches, and reports each as its
//! owner's `ObjectReference.Reset` on the reference, the row a script's own
//! Reset is. What the server records of the reference returns to what its
//! cell's reset makes of it: a dead NPC stands again at its placement, a
//! harvested flora or a taken item is back, a placed leveled item is rolled
//! again (ADR-049: the server's roll is the one roll), and its script record
//! is dropped, each once per grant of its cell, the bound that keeps a host's repeated
//! reports from doing it again and again. A container's contents are never
//! rolled by the server: the engine that reset it reports them (ScriptCall's
//! `landed`, R2), and that report is the record (ADR-063), once per grant for
//! an ordinary container and once a day by the shared clock for a merchant's
//! ([`restock`]), whose day is stamped with it; a reset without them leaves
//! the record as it stands. The owner step (the cell's host at the epoch, a
//! held container's holder, or an actor's simulator) is the natives table's;
//! the server applies the effects.

/// What the server records of a reference that its cell's reset returns.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct Held {
    /// A container, and how a report of its contents is bounded.
    pub container: Container,
    /// A dead actor's body.
    pub body: Option<Body>,
    /// A harvested flora or a taken item.
    pub harvested: bool,
    /// A placed leveled item (its placement names a leveled item list) whose
    /// roll the server keeps (ADR-049).
    pub leveled_pick: bool,
    /// A script record.
    pub scripted: bool,
    /// A lock an owner's engine wrote (a pick, a key's use, a script's Lock).
    pub locked: bool,
    /// A door the record holds open.
    pub open: bool,
}

/// What kind of container a reference is, for a report of its contents.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub enum Container {
    /// No container: a report of contents is not read.
    #[default]
    None,
    /// A container no vendor faction names: its reported contents are taken
    /// once per grant of its cell.
    Ordinary,
    /// A merchant's container (a vendor faction's VENC names it): its
    /// reported contents are taken once a day by the shared clock, last on
    /// `restocked_on` (none for never), and the day is stamped with them.
    Merchant {
        /// The day of its last restock, none for never.
        restocked_on: Option<u32>,
    },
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

/// An owner's Reset as reported.
#[derive(Debug, Clone, Copy, Default, PartialEq)]
pub struct Report {
    /// The report carries the reset's contents (`landed`).
    pub landed: bool,
    /// The grant epoch the reference was last reset at, 0 for never.
    pub reset_at: u32,
    /// The grant epoch the report names.
    pub epoch: u32,
    /// The shared clock's days passed at the report.
    pub days_passed: f32,    /// The reporter is an arrested player whose pass ran in a jail's cell
    /// another game runs: no owner of the cell's records, so only what every
    /// game applies from the record alone (a lock, an open state) follows it.
    pub guest: bool,
}

/// What becomes of a report's contents.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub enum Contents {
    /// The reference is no container: nothing of contents is read.
    #[default]
    NoContainer,
    /// A container's reset with no contents reported: the record stands,
    /// since the server never rolls them.
    Unreported,
    /// The reported contents are the container's record.
    Recorded,
    /// An ordinary container's contents reported at this grant already: the
    /// record stands.
    GrantDone,
    /// A merchant's container restocked on this day already: the record
    /// stands.
    DayDone,
}

/// The answer to an owner's Reset of a reference.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct Judged {
    /// What becomes of the reported contents.
    pub contents: Contents,
    /// The dead actor stood at its placement, rolled anew.
    pub stand: bool,
    /// The harvest or the take undone.
    pub regrow: bool,
    /// The placed leveled item rolled again at its recorded level and the
    /// new roll sent to every game.
    pub reroll: bool,
    /// The script record dropped.
    pub forget: bool,
    /// The lock record returned to the game files' lock and sent to every
    /// game that holds the reference: an owner's report, whose engine's pass
    /// relocked it and to which a record served at its grant can come after
    /// the pass, and a guest's, whose cell's owner's game takes the lock from
    /// the record.
    pub relock: bool,
    /// The door's open record shut: the reset shut the door on its owner's
    /// game, and an open record applied to it again would open it (the
    /// engine's SetOpen opens by activating, which unlocks a locked door).
    pub shut: bool,
    /// The grant's own parts (and an ordinary container's contents) were
    /// reset at this grant already: the record stands.
    pub grant_done: bool,
    /// The grant epoch is stamped as the reference's last reset.
    pub stamp_epoch: bool,
    /// The shared clock's day, which a merchant's container's restock stamps
    /// (`stamp_day`).
    pub day: u32,
    /// The day is stamped as a merchant's container's restock.
    pub stamp_day: bool,
}

/// An owner's Reset of a reference that holds `held`, reported as `report`.
#[must_use]
pub fn judge(held: Held, report: Report) -> Judged {
    let stand = held.body.is_some_and(|b| !(b.player || b.unique || b.placed_dead || b.summon));
    let grant_parts = stand || held.harvested || held.leveled_pick || held.scripted || held.locked || held.open;
    let at_grant = report.reset_at != 0 && report.reset_at == report.epoch;
    let day = day_of(report.days_passed);
    let mut judged = Judged { day, ..Judged::default() };
    if report.guest {
        // the record's own two: the open state and the lock every game applies
        // from it. The cell's contents, bodies, harvests, rolls and script
        // records stay its owner's game's, and no grant is stamped
        judged.shut = held.open;
        judged.relock = held.locked;
        return judged;
    }
    let mut ordinary_contents = false;
    judged.contents = match (held.container, report.landed) {
        (Container::None, _) => Contents::NoContainer,
        (_, false) => Contents::Unreported,
        (Container::Ordinary, true) if at_grant => Contents::GrantDone,
        (Container::Ordinary, true) => {
            ordinary_contents = true;
            Contents::Recorded
        }
        (Container::Merchant { restocked_on }, true) => match restock(restocked_on, report.days_passed) {
            Restock::Restocked { .. } => {
                judged.stamp_day = true;
                Contents::Recorded
            }
            Restock::Done { .. } => Contents::DayDone,
        },
    };
    if at_grant {
        judged.grant_done = grant_parts || judged.contents == Contents::GrantDone;
    } else {
        judged.stand = stand;
        judged.regrow = held.harvested;
        judged.reroll = held.leveled_pick;
        judged.forget = held.scripted;
        judged.relock = held.locked;
        judged.shut = held.open;
        judged.stamp_epoch = grant_parts || ordinary_contents;
    }
    judged
}

/// A merchant's container's reset with its contents reported (ADR-063), by
/// its holder's engine at a barter's open or its cell's host's reset pass.
/// One a day, by the shared clock: each engine restocks by its own clock (the
/// vendor's days to respawn), so a second report the same day, another
/// game's restock, is that game's alone, and the record stands.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Restock {
    /// The contents are the record, restocked on `day`.
    Restocked {
        /// The shared clock's day.
        day: u32,
    },
    /// Restocked on `day` already: the record stands.
    Done {
        /// The shared clock's day.
        day: u32,
    },
}

/// The day a count of days passed falls in: its whole days, 0 for a count
/// that is no number or below zero, at most `u32::MAX`.
#[must_use]
#[allow(clippy::as_conversions)] // a float to an integer: `as` saturates, and NaN is 0
pub fn day_of(days_passed: f32) -> u32 {
    days_passed.floor() as u32
}

/// A merchant's container's reported contents, last restocked on `recorded`
/// (none for never), reported at the shared clock's `days_passed`.
#[must_use]
pub fn restock(recorded: Option<u32>, days_passed: f32) -> Restock {
    let day = day_of(days_passed);
    if recorded == Some(day) {
        Restock::Done { day }
    } else {
        Restock::Restocked { day }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const BANDIT: Held = Held { container: Container::None, body: Some(Body { player: false, unique: false, placed_dead: false, summon: false }), harvested: false, leveled_pick: false, scripted: false, locked: false, open: false };
    const CHEST: Held = Held { container: Container::Ordinary, body: None, harvested: false, leveled_pick: false, scripted: false, locked: false, open: false };

    // reported at grant 3 on day 4 of the shared clock
    fn at(landed: bool, reset_at: u32) -> Report {
        Report { landed, reset_at, epoch: 3, days_passed: 4.5, guest: false }
    }

    #[test]
    fn a_containers_contents_are_never_rolled_a_reset_without_them_leaves_the_record() {
        // the bandit chest 0x371e9 and a merchant's chest, each reset with no
        // contents reported: nothing recorded, nothing stamped
        for held in [CHEST, Held { container: Container::Merchant { restocked_on: None }, ..CHEST }] {
            let judged = judge(held, at(false, 0));
            assert_eq!(judged, Judged { contents: Contents::Unreported, day: 4, ..Judged::default() }, "{held:?}");
        }
        // no container: contents are not read, landed or not
        assert_eq!(judge(Held::default(), at(true, 0)).contents, Contents::NoContainer);
        assert_eq!(judge(Held::default(), at(false, 0)), Judged { day: 4, ..Judged::default() });
    }

    #[test]
    fn an_ordinary_containers_reported_contents_are_its_record_once_per_grant() {
        let recorded = judge(CHEST, at(true, 0));
        assert_eq!(recorded, Judged { contents: Contents::Recorded, stamp_epoch: true, day: 4, ..Judged::default() });
        // the same grant: the record stands
        assert_eq!(judge(CHEST, at(true, 3)), Judged { contents: Contents::GrantDone, grant_done: true, day: 4, ..Judged::default() });
        // the next grant takes the report again; no restock day for it
        assert_eq!(judge(CHEST, Report { epoch: 4, ..at(true, 3) }).contents, Contents::Recorded);
        assert!(!judge(CHEST, at(true, 0)).stamp_day);
    }

    #[test]
    fn a_merchants_reported_contents_are_its_record_once_a_day_whatever_the_grant() {
        let belethors = |restocked_on| Held { container: Container::Merchant { restocked_on }, ..CHEST };
        assert_eq!(judge(belethors(None), at(true, 0)), Judged { contents: Contents::Recorded, day: 4, stamp_day: true, ..Judged::default() });
        // the same day, any grant: the record stands
        assert_eq!(judge(belethors(Some(4)), at(true, 0)).contents, Contents::DayDone);
        assert_eq!(judge(belethors(Some(4)), at(true, 3)).contents, Contents::DayDone);
        // the next day at the same grant: restocked, the grant unread
        let next = judge(belethors(Some(4)), Report { days_passed: 5.1, ..at(true, 3) });
        assert_eq!((next.contents, next.day, next.stamp_day, next.stamp_epoch), (Contents::Recorded, 5, true, false));
    }

    #[test]
    fn a_recorded_lock_is_returned_once_per_grant_and_at_no_epoch_every_time() {
        // the jail's cell door a prisoner picked: its lock record goes back to
        // the game files' at the cell's reset
        let door = Held { locked: true, ..Held::default() };
        assert_eq!(judge(door, at(false, 0)), Judged { contents: Contents::NoContainer, relock: true, stamp_epoch: true, day: 4, ..Judged::default() });
        // the same grant: the record stands
        assert_eq!(judge(door, at(false, 3)), Judged { contents: Contents::NoContainer, grant_done: true, day: 4, ..Judged::default() });
        // a prisoner's game, which hosts no cell there, reports at epoch 0:
        // never a grant's second report
        let prisoner = Report { epoch: 0, ..at(false, 0) };
        assert!(judge(door, prisoner).relock);
        assert!(judge(door, Report { reset_at: 3, ..prisoner }).relock);
        // no lock recorded: nothing returned
        assert!(!judge(Held::default(), at(false, 0)).relock);
    }

    #[test]
    fn an_owners_report_returns_a_recorded_lock_to_the_files_and_sends_it() {
        // a jail cell's door or grate a prisoner picked, reset by the cell's
        // own host's engine: the record served at the grant can reach that
        // engine after its pass relocked the door, so the game files' lock
        // goes back to every game, the owner's among them
        let door = Held { locked: true, ..Held::default() };
        assert!(judge(door, at(false, 0)).relock);
        // a pass that ran before the grant reports at epoch 0
        assert!(judge(door, Report { epoch: 0, ..at(false, 0) }).relock);
        // the same grant's second report: the record stands
        assert!(!judge(door, at(false, 3)).relock);
        // no lock recorded: nothing returned
        assert!(!judge(Held::default(), at(false, 0)).relock);
    }

    #[test]
    fn a_door_recorded_open_is_shut_with_its_lock_once_per_grant() {
        // a cell door a prisoner picked and opened: the reset shuts it on its owner's game
        let door = Held { locked: true, open: true, ..Held::default() };
        assert_eq!(judge(door, at(false, 0)), Judged { contents: Contents::NoContainer, relock: true, shut: true, stamp_epoch: true, day: 4, ..Judged::default() });
        assert_eq!(judge(door, at(false, 3)), Judged { contents: Contents::NoContainer, grant_done: true, day: 4, ..Judged::default() });
        // a door a guard opened with his key, its lock never recorded: shut all the same
        let opened = judge(Held { open: true, ..Held::default() }, at(false, 0));
        assert!(opened.shut && !opened.relock && opened.stamp_epoch);
        // nothing open: nothing shut
        assert!(!judge(Held { locked: true, ..Held::default() }, at(false, 0)).shut);
    }

    #[test]
    fn a_guests_report_returns_the_lock_and_the_open_state_alone() {
        // a prisoner's pass in a jail another game runs: the picked, opened
        // cell door is shut and its lock returned to the files', sent
        let guest = Report { epoch: 0, guest: true, ..at(false, 0) };
        let door = Held { locked: true, open: true, ..Held::default() };
        assert_eq!(judge(door, guest), Judged { shut: true, relock: true, day: 4, ..Judged::default() });
        // every time: no grant is stamped
        assert_eq!(judge(door, Report { reset_at: 3, epoch: 3, ..guest }), Judged { shut: true, relock: true, day: 4, ..Judged::default() });
        // a looted chest with a script record and a lock: its lock alone, its
        // contents and its script record its owner's game's
        let chest = Held { scripted: true, locked: true, harvested: true, ..CHEST };
        assert_eq!(judge(chest, Report { landed: true, ..guest }), Judged { relock: true, day: 4, ..Judged::default() });
        // a dead bandit stays down
        assert_eq!(judge(BANDIT, guest), Judged { day: 4, ..Judged::default() });
    }

    #[test]
    fn a_dead_npc_stands_again_and_a_player_unique_placed_dead_or_summoned_body_does_not() {
        assert_eq!(judge(BANDIT, at(false, 0)), Judged { contents: Contents::NoContainer, stand: true, stamp_epoch: true, day: 4, ..Judged::default() });
        assert_eq!(judge(BANDIT, at(false, 3)), Judged { contents: Contents::NoContainer, grant_done: true, day: 4, ..Judged::default() });
        for body in [
            Body { player: true, ..Body::default() },
            Body { unique: true, ..Body::default() },
            Body { placed_dead: true, ..Body::default() },
            Body { summon: true, ..Body::default() },
        ] {
            let judged = judge(Held { body: Some(body), ..Held::default() }, at(false, 0));
            assert!(!judged.stand && !judged.stamp_epoch, "{body:?}");
        }
    }

    #[test]
    fn a_harvest_comes_back_and_a_script_record_is_dropped_once_per_grant() {
        let harvested = judge(Held { harvested: true, ..Held::default() }, at(false, 0));
        assert!(harvested.regrow && harvested.stamp_epoch);
        // a scripted container: its record dropped, its reported contents
        // taken, both under the one grant
        let both = judge(Held { scripted: true, ..CHEST }, at(true, 0));
        assert_eq!((both.forget, both.contents, both.stamp_epoch), (true, Contents::Recorded, true));
        let again = judge(Held { scripted: true, ..CHEST }, at(true, 3));
        assert_eq!((again.forget, again.contents, again.grant_done), (false, Contents::GrantDone, true));
    }

    #[test]
    fn a_placed_leveled_item_is_rolled_again_once_per_grant() {
        // Dustman's Cairn's helmet 0x5b27d (XLIB LItemArmorHelmetAny), its
        // roll on the record, standing or taken
        let helmet = Held { leveled_pick: true, ..Held::default() };
        assert_eq!(judge(helmet, at(false, 0)), Judged { contents: Contents::NoContainer, reroll: true, stamp_epoch: true, day: 4, ..Judged::default() });
        // the same grant: the record stands
        assert_eq!(judge(helmet, at(false, 3)), Judged { contents: Contents::NoContainer, grant_done: true, day: 4, ..Judged::default() });
        // the next grant rolls it again
        assert!(judge(helmet, Report { epoch: 4, ..at(false, 3) }).reroll);
        // taken: back and rolled again, under the one grant
        let taken = judge(Held { harvested: true, ..helmet }, at(false, 0));
        assert_eq!((taken.regrow, taken.reroll, taken.stamp_epoch), (true, true, true));
        // no roll on the record: nothing to roll
        assert!(!judge(Held { harvested: true, ..Held::default() }, at(false, 0)).reroll);
    }

    #[test]
    fn a_merchants_container_is_restocked_once_a_day_by_the_shared_clock() {
        // never restocked: day 4 of the clock at 4.5
        assert_eq!(restock(None, 4.5), Restock::Restocked { day: 4 });
        // the same day: the record stands
        assert_eq!(restock(Some(4), 4.99), Restock::Done { day: 4 });
        // the next day, and a clock set back
        assert_eq!(restock(Some(4), 5.0), Restock::Restocked { day: 5 });
        assert_eq!(restock(Some(9), 4.5), Restock::Restocked { day: 4 });
    }

    #[test]
    fn a_count_of_days_that_is_no_day_falls_on_day_zero_or_the_last() {
        assert_eq!(day_of(0.0), 0);
        assert_eq!(day_of(0.999), 0);
        assert_eq!(day_of(-3.0), 0);
        assert_eq!(day_of(f32::NAN), 0);
        assert_eq!(day_of(f32::INFINITY), u32::MAX);
        assert_eq!(day_of(1.0e12), u32::MAX);
    }
}
