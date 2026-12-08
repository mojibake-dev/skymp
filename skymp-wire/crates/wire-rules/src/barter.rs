//! A barter's hold of its merchant's container (ADR-063: a container's opener
//! owns it). A barter fills its menu from the container the merchant's vendor
//! faction names (FACT's VENC, the merchant container), which the barterer's
//! engine restocks at the barter's open. The barterer's game holds that
//! container for the barter's length, as an open holds a container (one
//! holder at a time), so one engine's restock is the record (wire-rules
//! reset's `restock`). The hold is judged by the merchant: the barterer
//! stands within the activation reach of the merchant it trades with, while
//! the container may stand anywhere (under the shop's floor, or in a cell of
//! its own). The core gathers the facts and takes or refuses the hold.

use crate::activation;

/// What the core knows of a barter's hold.
#[derive(Debug, Clone, Copy, PartialEq, Default)]
pub struct HoldFacts {
    /// The barterer's actor.
    pub barterer: u32,
    /// The target is a container (a CONT reference) the server holds.
    pub container: bool,
    /// The merchant is a game-file actor the server holds, no player's.
    pub merchant: bool,
    /// One of the merchant's factions names the target as its merchant
    /// container (FACT VENC).
    pub names_container: bool,
    /// The barterer stands in the merchant's cell or world.
    pub same_space: bool,
    /// From the barterer to the merchant, units.
    pub distance: f32,
    /// The merchant's size: the farthest point of its bounds.
    pub merchant_size: f32,
    /// The container's holder after the prune, 0 for none and for the
    /// barterer's own hold.
    pub holder: u32,
}

/// Why a barter's hold is refused.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Code {
    /// The target is no container the server holds, the merchant no
    /// game-file actor, or none of its factions names the target.
    NotMerchant,
    /// The barterer stands beyond the merchant's reach, or out of its cell
    /// or world.
    Reach,
    /// Another player holds the container.
    Busy,
}

impl Code {
    /// The stable name the server logs.
    #[must_use]
    pub fn name(self) -> &'static str {
        match self {
            Code::NotMerchant => "E_BARTER_NOT_MERCHANT",
            Code::Reach => "E_BARTER_REACH",
            Code::Busy => "E_CONTAINER_BUSY",
        }
    }
}

/// A barter's hold judged.
#[derive(Debug, Clone, PartialEq)]
pub enum Hold {
    /// The barterer holds the container; `bound` is the merchant's reach it
    /// was measured against.
    Held {
        /// The merchant's reach, units.
        bound: f32,
    },
    /// Refused: the code and why, for the log.
    Refused {
        /// The code.
        code: Code,
        /// Why, in the facts' words.
        why: String,
    },
}

/// Whether the barterer takes the hold: the target the merchant's container,
/// the barterer within the merchant's reach (wire-rules activation's), and
/// no other holder.
#[must_use]
pub fn hold(f: &HoldFacts) -> Hold {
    let refused = |code: Code, why: String| Hold::Refused { code, why };
    if !f.container {
        return refused(Code::NotMerchant, "the target is no container the server holds".to_owned());
    }
    if !f.merchant {
        return refused(Code::NotMerchant, "the merchant is no game-file actor the server holds".to_owned());
    }
    if !f.names_container {
        return refused(Code::NotMerchant, "none of the merchant's factions names the target its merchant container (VENC)".to_owned());
    }
    if !f.same_space {
        return refused(Code::Reach, "the barterer stands in another cell or world than the merchant".to_owned());
    }
    let reach = activation::within_reach(f.distance, f.merchant_size);
    if !reach.allowed {
        return refused(Code::Reach, format!("the barterer stands {:.0} units from the merchant, its reach {:.0}", f.distance, reach.bound));
    }
    if f.holder != 0 && f.holder != f.barterer {
        return refused(Code::Busy, format!("{:x} holds the container", f.holder));
    }
    Hold::Held { bound: reach.bound }
}

#[cfg(test)]
mod tests {
    use super::*;

    // a player at Belethor's counter (Skyrim.esm 0x1a672, his NPC_'s bounds
    // reaching about 130 units), his chest 0x9caf9 named by his factions' VENC
    const BARTERER: u32 = 0xff00_0001;
    const AT_COUNTER: HoldFacts = HoldFacts { barterer: BARTERER, container: true, merchant: true, names_container: true, same_space: true, distance: 97.0, merchant_size: 130.0, holder: 0 };

    // the refusal's code, none for a hold taken
    fn code(h: &Hold) -> Option<Code> {
        match h {
            Hold::Refused { code, .. } => Some(*code),
            Hold::Held { .. } => None,
        }
    }

    #[test]
    fn a_barter_at_the_merchant_holds_its_container_measured_by_the_merchants_reach() {
        assert_eq!(hold(&AT_COUNTER), Hold::Held { bound: 582.0 });
        assert_eq!(code(&hold(&AT_COUNTER)), None);
        // the merchant's reach, the container's distance unread
        assert_eq!(hold(&HoldFacts { distance: 582.0, ..AT_COUNTER }), Hold::Held { bound: 582.0 });
        assert_eq!(code(&hold(&HoldFacts { distance: 583.0, ..AT_COUNTER })), Some(Code::Reach));
        assert_eq!(code(&hold(&HoldFacts { same_space: false, ..AT_COUNTER })), Some(Code::Reach));
        assert_eq!(code(&hold(&HoldFacts { distance: f32::NAN, ..AT_COUNTER })), Some(Code::Reach));
    }

    #[test]
    fn a_barter_takes_only_a_container_its_merchants_faction_names() {
        for f in [HoldFacts { container: false, ..AT_COUNTER }, HoldFacts { merchant: false, ..AT_COUNTER }, HoldFacts { names_container: false, ..AT_COUNTER }] {
            assert_eq!(code(&hold(&f)), Some(Code::NotMerchant), "{f:?}");
        }
        // the container is judged before the reach
        assert_eq!(code(&hold(&HoldFacts { names_container: false, distance: 9000.0, ..AT_COUNTER })), Some(Code::NotMerchant));
    }

    #[test]
    fn one_player_holds_the_container_at_a_time_and_its_own_hold_stands() {
        assert_eq!(code(&hold(&HoldFacts { holder: 0xff00_0000, ..AT_COUNTER })), Some(Code::Busy));
        assert_eq!(hold(&HoldFacts { holder: BARTERER, ..AT_COUNTER }), Hold::Held { bound: 582.0 });
        assert_eq!(Code::Busy.name(), "E_CONTAINER_BUSY");
        assert_eq!(Code::Reach.name(), "E_BARTER_REACH");
        assert_eq!(Code::NotMerchant.name(), "E_BARTER_NOT_MERCHANT");
    }
}
