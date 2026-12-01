// How this game shows an enchanted weapon's hit that the server relays as a
// cast of the enchantment from the attacker's instant hand (castingSource 3).
// The engine applies a weapon's enchantment at the hit by contact: the hit's
// magic (38748) calls the caster's contact apply (34409) for the hand, with
// the struck actor as its target and the weapon as its source, which reaches
// MagicCaster::FindTargets (34410); nothing is launched and no reach is
// checked, the hit having decided the contact (1.6.1170). Cast from the
// attacker's copy instead, a touch effect that names a projectile launches
// it from wherever that copy stands here.

// the instant hand, the caster of a weapon's enchantment (CommonLibSSE-NG
// include/RE/M/MagicSystem.h, CastingSource::kInstant)
export const INSTANT = 3;

export type ToldCastRoute = "contact" | "cast";

// the attacker's hand whose weapon carries the enchantment, the right first;
// undefined when neither weapon here names it
export const contactHand = (enchantment: number, right: number | undefined, left: number | undefined): "right" | "left" | undefined =>
    right === enchantment ? "right" : left === enchantment ? "left" : undefined;

// how a relayed cast is shown here: an enchanted hit at this game's own player
// by contact, as the engine applies it; every other cast as a cast
export const toldCastRoute = (t: { castingSource: number; isEnchantment: boolean; atPlayer: boolean }): ToldCastRoute =>
    t.castingSource === INSTANT && t.isEnchantment && t.atPlayer ? "contact" : "cast";
