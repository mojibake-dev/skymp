//! SkyMP's own messages (ADR-019): one struct per MsgType, fields in the
//! order and under the JSON keys of the C++ `Serialize(Archive&)` lists in
//! skymp5-server/cpp/messages and the payload types in server_guest_lib.
//! This file is the contract the C++ core and skymp5-client keep speaking
//! in-process; on the wire the same structs travel as postcard. MsgTypes 1
//! to 33 are SkyMP's; new ones follow them (34, SetGameTime; 35,
//! RestIntent; 36, MapMarkerDiscovered; 37, IngredientEffectsKnown; 38,
//! Favorites; 39, RaceMenuPreset; 40, ActorValues; 41, ConsoleOutput; 42,
//! ArrowShot; 43, MagicEffects; 44, UpdateAction; 45, PlayerGlobals).
//!
//! Directions are SkyMP's: twelve types (fifteen with RestIntent,
//! MapMarkerDiscovered and IngredientEffectsKnown) only travel
//! client to server, thirteen (fourteen with SetGameTime) only server to
//! client (seventeen with ConsoleOutput, ArrowShot and MagicEffects), eight
//! (thirteen with Favorites, RaceMenuPreset, ActorValues, UpdateAction and
//! PlayerGlobals) both ways (the server relays a client's
//! UpdateMovement, UpdateAnimation, UpdateAppearance, UpdateEquipment,
//! SpellCast, UpdateAnimVariables and UpdateAction to its neighbours, and sends its own
//! CustomPacket and ChangeValues). Rungs are the ones SkyMP gives them today;
//! M1's validation work tightens them per verb. Every float a message carries
//! must be finite (`E_VAL_NONFINITE`); that and the capacities below are the
//! structural checks all of them share.

use serde::{Deserialize, Serialize};

use crate::bounded::{String, Vec};
use crate::cap;
use crate::ItemDelta;
pub use crate::shape::{ConsoleArg, MsgT, SnippetArg, SnippetObject, SnippetValue};

/// x, y, z in engine units, or Euler angles in degrees, as SkyMP sends them.
pub type Vec3 = [f32; 3];

macro_rules! wire_struct {
    ($(#[$m:meta])* pub struct $name:ident { $($body:tt)* }) => {
        $(#[$m])*
        #[derive(Clone, Debug, PartialEq, Default, Serialize, Deserialize)]
        #[cfg_attr(feature = "arbitrary", derive(arbitrary::Arbitrary))]
        #[serde(rename_all = "camelCase")]
        pub struct $name { $($body)* }
    };
}

// ---- payload types -------------------------------------------------------

wire_struct! {
    /// Where an actor is: `Transform` in CreateActorMessage.h.
    pub struct Transform {
        /// The worldspace or interior cell form id.
        pub world_or_cell: u32,
        /// Position.
        pub pos: Vec3,
        /// Rotation.
        pub rot: Vec3,
    }
}

wire_struct! {
    /// One tint mask layer (Appearance.h).
    pub struct Tint {
        /// Mask texture path inside the game's archives.
        pub texture_path: String<{ cap::TEXTURE_PATH }>,
        /// Colour, ARGB.
        pub argb: i32,
        /// Tint type index.
        #[serde(rename = "type")]
        pub kind: i32,
    }
}

wire_struct! {
    /// A character's look (Appearance.h). The race menu's output.
    pub struct Appearance {
        /// Sex.
        pub is_female: bool,
        /// Race form id.
        pub race_id: u32,
        /// Body weight, 0 to 100.
        pub weight: f32,
        /// Skin colour, ARGB.
        pub skin_color: i32,
        /// Hair colour, ARGB.
        pub hair_color: i32,
        /// Head part form ids.
        pub headpart_ids: Vec<u32, { cap::HEADPARTS }>,
        /// Face texture set form id.
        pub head_texture_set_id: u32,
        /// Face morph values.
        pub options: Vec<f32, { cap::FACE_OPTIONS }>,
        /// Face preset values.
        pub presets: Vec<f32, { cap::FACE_PRESETS }>,
        /// Tint layers.
        pub tints: Vec<Tint, { cap::TINTS }>,
        /// Character name.
        pub name: String<{ cap::NAME }>,
    }
}

/// A created form's kind: a weapon enchantment, the engine's
/// BGSCreatedObjectManager AddWeaponEnchantment.
pub const CREATED_WEAPON_ENCHANTMENT: u8 = 0;
/// An armor enchantment (AddArmorEnchantment).
pub const CREATED_ARMOR_ENCHANTMENT: u8 = 1;
/// A potion (AddPotion).
pub const CREATED_POTION: u8 = 2;
/// A poison (AddPoison).
pub const CREATED_POISON: u8 = 3;

wire_struct! {
    /// One effect of a form the game made at runtime, as the crafting menu
    /// handed it to the engine's creator: final, its skill and perks applied,
    /// so a receiver's engine builds the same form from it as it stands. The
    /// field units are the engine's Effect (CommonLibSSE-NG
    /// include/RE/E/Effect.h: EffectItem's magnitude, area and duration, and
    /// the effect's cost) with its MGEF by form id; a created form carries no
    /// conditions (assumes the save's created-form chunk carries none).
    pub struct CreatedEffect {
        /// The magic effect, a game-file MGEF form id (never 0, never a
        /// session's 0xff000000 and up).
        pub mgef: u32,
        /// Magnitude, finite.
        pub magnitude: f32,
        /// Area, engine units.
        pub area: u32,
        /// Duration, seconds.
        pub duration: u32,
        /// The effect's cost as the menu computed it, finite. Not part of a
        /// stack's identity: assumes the engine's creators reuse a form whose
        /// effects match without comparing it.
        pub cost: f32,
    }
}

wire_struct! {
    /// A form the game made at runtime: a brewed potion or poison, or an
    /// enchantment made at the arcane enchanter. Its id is the crafting
    /// engine's own (0xff000000 and up) and means nothing on any other game
    /// or after a relaunch, so the wire never names it: an entry carries its
    /// definition, and every game that receives one builds the same form
    /// through its own engine's creator, which hands back an existing form
    /// when one matches.
    pub struct CreatedForm {
        /// [`CREATED_WEAPON_ENCHANTMENT`], [`CREATED_ARMOR_ENCHANTMENT`],
        /// [`CREATED_POTION`] or [`CREATED_POISON`].
        pub kind: u8,
        /// The effects, one at least.
        pub effects: Vec<CreatedEffect, { cap::CREATED_EFFECTS }>,
    }
}

wire_struct! {
    /// One inventory stack with its extra data (Inventory::Entry, whose
    /// ExtraData fields SkyMP writes inline, so they are inline here too).
    /// Since SCHEMA_VERSION 61 a stack of a form the game made at runtime
    /// names it by its definition: `created_base` for a
    /// brewed potion or poison (then `base_id` is the game-file template the
    /// engine copies it from, BGSDefaultObjectManager's kBasePotion or
    /// kBasePoison as the sender's engine holds it), `created_enchantment`
    /// for an enchanted item's own enchantment (then `enchantment_id` is
    /// absent) and `created_poison` for a brewed poison on a weapon (then
    /// `poison_id` is absent). Two stacks are one only when their
    /// definitions match.
    pub struct Entry {
        /// Item base form id.
        pub base_id: u32,
        /// Stack size.
        pub count: u32,
        /// Item health (tempering).
        pub health: Option<f32>,
        /// Enchantment form id.
        pub enchantment_id: Option<u32>,
        /// Enchantment charge maximum.
        pub max_charge: Option<f32>,
        /// Whether the enchantment goes when unequipped.
        pub remove_enchantment_on_unequip: Option<bool>,
        /// Charge left, percent.
        pub charge_percent: Option<f32>,
        /// Custom item name.
        pub name: Option<String<{ cap::NAME }>>,
        /// Soul gem fill level.
        pub soul: Option<u8>,
        /// Applied poison form id.
        pub poison_id: Option<u32>,
        /// Poison doses left.
        pub poison_count: Option<u32>,
        /// Worn in the right hand or on the body.
        pub worn: Option<bool>,
        /// Worn in the left hand.
        pub worn_left: Option<bool>,
        /// The brewed potion or poison this stack is (SCHEMA_VERSION 61).
        pub created_base: Option<CreatedForm>,
        /// The item's own enchantment, made at the enchanter.
        pub created_enchantment: Option<CreatedForm>,
        /// The brewed poison on the weapon.
        pub created_poison: Option<CreatedForm>,
        /// The stack's owner (ExtraOwnership, the engine's stolen mark) as
        /// the player's own game holds it (SCHEMA_VERSION 65): R2, recorded;
        /// never 0.
        pub owner_id: Option<u32>,
    }
}

wire_struct! {
    /// An inventory (Inventory.h).
    pub struct Inventory {
        /// The stacks.
        pub entries: Vec<Entry, { cap::INVENTORY }>,
    }
}

wire_struct! {
    /// What an actor has equipped (Equipment.h).
    pub struct Equipment {
        /// The equipped items.
        pub inv: Inventory,
        /// Spell in the left hand.
        pub left_spell: Option<u32>,
        /// Spell in the right hand.
        pub right_spell: Option<u32>,
        /// Equipped shout or power.
        pub voice_spell: Option<u32>,
        /// Instant spell.
        pub instant_spell: Option<u32>,
        /// Change counter; the newest wins.
        pub num_changes: u32,
    }
}

wire_struct! {
    /// The last animation event an actor played (AnimationData.h).
    pub struct AnimationData {
        /// Behavior graph event name.
        pub anim_event_name: String<{ cap::ANIM_EVENT }>,
        /// Change counter; the newest wins.
        pub num_changes: u32,
    }
}

wire_struct! {
    /// Behavior graph variables, packed by the client (SpellCastMessage.h).
    pub struct ActorAnimationVariables {
        /// Packed bool variables.
        pub booleans: Vec<u8, { cap::ANIM_VARS }>,
        /// Packed float variables.
        pub floats: Vec<u8, { cap::ANIM_VARS }>,
        /// Packed int variables.
        pub integers: Vec<u8, { cap::ANIM_VARS }>,
    }
}

wire_struct! {
    /// A node texture override on a reference.
    pub struct SetNodeTextureSetEntry {
        /// Node name in the model.
        pub node_name: String<{ cap::NODE_NAME }>,
        /// Texture set form id.
        pub texture_set_id: u32,
    }
}

wire_struct! {
    /// A node scale override on a reference.
    pub struct SetNodeScaleEntry {
        /// Node name in the model.
        pub node_name: String<{ cap::NODE_NAME }>,
        /// Scale factor.
        pub scale: f32,
    }
}

wire_struct! {
    /// A gamemode-defined property and its value, as JSON text the client's
    /// gamemode code reads.
    pub struct CustomPropsEntry {
        /// Property name.
        pub prop_name: String<{ cap::PROP_NAME }>,
        /// Property value, JSON text.
        pub prop_value_json_dump: String<{ cap::PROP_JSON }>,
    }
}

wire_struct! {
    /// CreateActorMessageAdditionalProps: everything optional about a
    /// reference or actor the server introduces to a client.
    pub struct CreateActorProps {
        /// Door or container open state.
        pub is_open: Option<bool>,
        /// Flora harvested state.
        pub is_harvested: Option<bool>,
        /// Node texture overrides.
        pub set_node_texture_set: Option<Vec<SetNodeTextureSetEntry, { cap::NODES }>>,
        /// Node scale overrides.
        pub set_node_scale: Option<Vec<SetNodeScaleEntry, { cap::NODES }>>,
        /// Disabled state.
        pub is_disabled: Option<bool>,
        /// Last animation event.
        pub last_animation: Option<String<{ cap::ANIM_EVENT }>>,
        /// Display name override.
        pub display_name: Option<String<{ cap::NAME }>>,
        /// Whether another client hosts this actor.
        pub is_hosted_by_other: Option<bool>,
        /// Race menu state.
        pub is_race_menu_open: Option<bool>,
        /// Learned spell form ids.
        pub learned_spells: Option<Vec<u32, { cap::SPELLS }>>,
        /// Health regeneration rate.
        pub heal_rate: Option<f32>,
        /// Health regeneration multiplier.
        pub heal_rate_mult: Option<f32>,
        /// Base health.
        pub health: Option<f32>,
        /// Magicka regeneration rate.
        pub magicka_rate: Option<f32>,
        /// Magicka regeneration multiplier.
        pub magicka_rate_mult: Option<f32>,
        /// Base magicka.
        pub magicka: Option<f32>,
        /// Stamina regeneration rate.
        pub stamina_rate: Option<f32>,
        /// Stamina regeneration multiplier.
        pub stamina_rate_mult: Option<f32>,
        /// Base stamina.
        pub stamina: Option<f32>,
        /// Current health, 0 to 1.
        pub health_percentage: Option<f32>,
        /// Current stamina, 0 to 1.
        pub stamina_percentage: Option<f32>,
        /// Current magicka, 0 to 1.
        pub magicka_percentage: Option<f32>,
        /// Leveled template chain form ids.
        pub template_chain: Option<Vec<u32, { cap::TEMPLATE_CHAIN }>>,
        /// Inventory.
        pub inventory: Option<Inventory>,
        /// Dead state (also in the main props; SkyMP writes both).
        pub is_dead: Option<bool>,
        /// the reference's lock as the server
        /// holds it (the XLOC's level byte, the key's form id or 0, locked
        /// now); absent for a reference the game files leave unlocked. The
        /// client applies it to its own reference instead of stripping the
        /// lock, so the engine's own lockpicking runs when the server
        /// prompts it (`LockPrompt`).
        pub lock: Option<LockProp>,
        /// ADR-057: the server id
        /// of the caster whose accepted cast of a listed spell placed this
        /// reference (the server's own MSTT or ACTI from its table); absent
        /// for every other form. The caster's game skips a form naming
        /// itself while its cast is open, since its engine runs the script's
        /// own copies. Nonzero, and only with `base_record_type` MSTT or
        /// ACTI (`E_VAL_RANGE`).
        pub placed_by: Option<u32>,
        /// the permit, M5: the
        /// races the server restricts to listed profiles (server setting
        /// `restrictedRaces`), as form ids in the load order both ends
        /// share; on a player's own CreateActor (`is_me`) alone, and only
        /// while the server restricts a race. The client takes the ones its
        /// `permitted_races` does not name off its race menu (courtesy: the
        /// rule is the server's, wire-rules appearance::race_allowed).
        pub restricted_races: Option<Vec<u32, { cap::RACES }>>,
        /// Of `restricted_races`, the ones this player's profile may wear.
        pub permitted_races: Option<Vec<u32, { cap::RACES }>>,
        /// ADR-068 rung 5: the race overlay another player's
        /// figure wears beyond its record (WerewolfBeastRace and what its
        /// scripts added), on that figure's CreateActor alone, never on a
        /// player's own; absent while it wears its record.
        pub overlay: Option<RaceOverlay>,
        /// Since SCHEMA_VERSION 53 (the Undead FX build): the looks the
        /// actor's simulator's script drew on it and has not stopped, as the
        /// server keeps them (wire-rules actor_looks), in the order they
        /// were kept, so a seat whose subscription begins after the calls
        /// draws them on its copy. On an actor's CreateActor alone, never a
        /// player's own and never to the actor's simulator; absent when it
        /// keeps none.
        pub looks: Option<Vec<ServedLook, { cap::LOOKS }>>,
        /// Since SCHEMA_VERSION 57 (ADR-052 decision 3 as amended):
        /// the engine reference
        /// the caster's own game holds for this summon, its runtime id
        /// (0xff000000 and up). On the summon's create word to its caster
        /// alone, so its view binds the engine's own summon instead of
        /// placing a copy (the caster's engine simulates it, the engine's
        /// own Finish deletes it); absent for every other listener, whose
        /// copy is a puppet, and for every other form. Only with
        /// `base_record_type` NPC_ (`E_VAL_RANGE`).
        pub own_local: Option<u32>,
        /// Since SCHEMA_VERSION 59: the summon effect (a load-order MGEF)
        /// whose arrival this server actor is, on the summon's create word
        /// to every listener but its caster, whose engine draws its own
        /// arrival and binds through `own_local`, and only within the
        /// record's arrival window (wire-rules summons `ARRIVAL_WORD_MS`),
        /// so a seat that saw the summon arrive plays the effect's own
        /// hit-effect art on its copy and a later loader's copy stands
        /// plain. Only with `base_record_type` NPC_, never beside
        /// `own_local` and never on a player's own word (`E_VAL_RANGE`).
        pub summon_effect: Option<u32>,
        /// Since SCHEMA_VERSION 90: a merchant's container's restock day as
        /// the server recorded it, the shared clock's days passed at the
        /// last reset its holder's engine made (`ScriptCall`'s Reset with
        /// `landed`), which a game lays as the vendor faction's last reset
        /// day before a barter fills its menu; absent while unrecorded.
        pub vendor_reset_day: Option<u32>,
    }
}

wire_struct! {
    /// One look an actor keeps (wire-rules actor_looks::ServedLook): the
    /// last Play of a shader or a visual effect on it, or its eye texture.
    /// R2: the simulator's engine's word, recorded; the receiver plays it on
    /// its copy at each 3D load while it does not own the actor.
    pub struct ServedLook {
        /// What it is, by its row's keep (wire-rules natives LookKeep::code):
        /// 1 EffectShader.Play, 3 VisualEffect.Play, 5 Actor.SetEyeTexture.
        pub keep: u8,
        /// The shader's, the visual effect's or the texture set's form id, a
        /// form of the load order (below 0xff000000, never 0).
        pub form: u32,
        /// The seconds the Play has left, above 0, or -1 until its Stop (and
        /// for the eyes).
        pub seconds: f32,
        /// VisualEffect.Play's facing object (the receiver's own player as
        /// 0x14), 0 for None and for every other kind.
        pub facing: u32,
        /// The relay's sequence it was kept at (the form's for a shader or a
        /// visual effect, the actor's for the eyes), above 0.
        pub seq: u32,
    }
}

wire_struct! {
    /// A player's race overlay (ADR-068 rung 5; wire-rules
    /// player_own::Overlay, wire-bridge PlayerOverlayRow): a race neither
    /// Playable nor a twin of its recorded one, worn while its scripts run,
    /// and the spells, shouts and items they added meanwhile, none of it on
    /// the player's change form. It ends at the race's return or at the
    /// player's disconnect. The server's word, R1 by player_own's bound.
    pub struct RaceOverlay {
        /// An overlay is open; false names none (every list empty).
        pub open: bool,
        /// The race worn, a RACE of the load order.
        pub race: u32,
        /// The recorded race the overlay's end returns to.
        pub base: u32,
        /// Spells added while open, in order.
        pub spells: Vec<u32, { cap::OVERLAY_FORMS }>,
        /// Shouts added while open, in order.
        pub shouts: Vec<u32, { cap::OVERLAY_FORMS }>,
        /// Items equipped while open, in order.
        pub items: Vec<u32, { cap::OVERLAY_FORMS }>,
    }
}

wire_struct! {
    /// One gamemode function or event source: a name and its JavaScript
    /// source, which the client evaluates (SkyMP's design: the server is
    /// trusted to that extent).
    pub struct GamemodeValuePair {
        /// Property or event name.
        pub name: String<{ cap::PROP_NAME }>,
        /// JavaScript source.
        pub content: String<{ cap::GAMEMODE_SOURCE }>,
    }
}

// ---- messages, by MsgType ------------------------------------------------

wire_struct! {
    /// MsgType 1. Both directions, reliable. Gamemode-defined JSON text
    /// (`contentJsonDump`), for example the login packet; the gamemode reads
    /// it, so its rung is the gamemode's. Not idempotent in general.
    pub struct CustomPacket {
        /// `"t": 1`.
        #[serde(default)]
        pub t: MsgT<1>,
        /// The packet, JSON text.
        pub content_json_dump: String<{ cap::CUSTOM_PACKET_JSON }>,
    }
}

wire_struct! {
    /// UpdateMovementMessage's `data`.
    pub struct MovementData {
        /// The worldspace or interior cell form id.
        pub world_or_cell: u32,
        /// Position.
        pub pos: Vec3,
        /// Rotation.
        pub rot: Vec3,
        /// Movement direction, degrees.
        pub direction: f32,
        /// Health, 0 to 1.
        pub health_percentage: f32,
        /// Speed, engine units per second.
        pub speed: f32,
        /// `"Standing"`, `"Walking"`, `"Running"` or `"Sprinting"`.
        pub run_mode: String<{ cap::RUN_MODE }>,
        /// Jumping.
        pub is_in_jump_state: bool,
        /// Sneaking.
        pub is_sneaking: bool,
        /// Blocking.
        pub is_blocking: bool,
        /// Weapon drawn.
        pub is_weap_drawn: bool,
        /// Dead.
        pub is_dead: bool,
        /// Head look target.
        pub look_at: Option<Vec3>,
        /// The heading's turn rate, degrees per second, as the sender's
        /// engine stepped the actor: minus MiddleHighProcessData's
        /// rotationSpeed.z, the value the actor's graph reads as TurnDelta.
        /// Absent when the sender has no movement-step sample of the actor.
        pub turn_rate: Option<f32>,
        /// Set while the sender's engine has the actor's collisions disabled
        /// (the reference's kCollisionsDisabled record flag, tcl's noclip),
        /// whose movement step then skips the character controller and the
        /// actor does not fall; absent otherwise.
        pub collisions_disabled: Option<bool>,
    }
}

wire_struct! {
    /// MsgType 2. Both directions, unreliable: the client's sample of the
    /// player or of an actor it hosts (R1 input; SkyMP applies it), relayed
    /// by the server to neighbours. A later sample wins, so a duplicate is
    /// harmless. Reasons: `E_VAL_NONFINITE`, `E_VAL_OUT_OF_WORLD`.
    pub struct UpdateMovement {
        /// `"t": 2`.
        #[serde(default)]
        pub t: MsgT<2>,
        /// The actor, as the receiver indexes it.
        pub idx: u32,
        /// The sample.
        pub data: MovementData,
    }
}

wire_struct! {
    /// MsgType 3. Both directions, unreliable: an animation event the client
    /// saw (R2, recorded and relayed). `numChanges` orders them; a duplicate is
    /// harmless.
    pub struct UpdateAnimation {
        /// `"t": 3`.
        #[serde(default)]
        pub t: MsgT<3>,
        /// The actor.
        pub idx: u32,
        /// The event.
        pub data: AnimationData,
    }
}

wire_struct! {
    /// MsgType 4. Both directions, reliable: the race menu's result (the
    /// server accepts it only while the race menu is open) and its relay.
    /// Idempotent: it replaces the look.
    pub struct UpdateAppearance {
        /// `"t": 4`.
        #[serde(default)]
        pub t: MsgT<4>,
        /// The actor.
        pub idx: u32,
        /// The look; absent clears it.
        pub data: Option<Appearance>,
        /// ADR-068 rung 5: the race overlay the figure wears
        /// with this look (server to client, another player's figure
        /// alone); absent while it wears its record, so the overlay's end is
        /// an UpdateAppearance without it.
        pub overlay: Option<RaceOverlay>,
    }
}

wire_struct! {
    /// MsgType 5. Both directions, reliable: what an actor wears (R2 as
    /// SkyMP stands; the inventory itself is R0) and its relay. `numChanges`
    /// orders them; idempotent.
    pub struct UpdateEquipment {
        /// `"t": 5`.
        #[serde(default)]
        pub t: MsgT<5>,
        /// The actor.
        pub idx: u32,
        /// The equipment.
        pub data: Equipment,
    }
}

/// A trigger entry's event (SCHEMA_VERSION 40): the
/// presser entered the trigger, its scripts hear OnTriggerEnter.
pub const ENTRY_ENTER: u8 = 1;
/// A trigger entry's event: the presser left the trigger, its scripts hear
/// OnTriggerLeave.
pub const ENTRY_LEAVE: u8 = 2;

wire_struct! {
    /// ActivateMessage's `data`, which repeats `"t"`.
    pub struct ActivateData {
        /// `"t": 6` again.
        #[serde(default)]
        pub t: MsgT<6>,
        /// Who activates; for an entry, the presser: 0x14 for the sender's
        /// own player, or an actor its game simulates.
        pub caster: u64,
        /// What is activated; for an entry, the trigger, a reference of the
        /// shared load order.
        pub target: u64,
        /// The engine's second activation of the same reference; false on
        /// an entry.
        pub is_second_activation: bool,
        /// Since SCHEMA_VERSION 40: the presser's owner's
        /// report of an entry into a trigger whose world script runs on the
        /// cell's host, [`ENTRY_ENTER`] or [`ENTRY_LEAVE`]; absent on every
        /// activation.
        pub entry: Option<u8>,
        /// Since SCHEMA_VERSION 90: a barter's hold of its merchant's
        /// container (`target`), the merchant by its form id, sent by the
        /// sender's own player (`caster` 0x14) as the barter opens; absent on
        /// every other activation and on the barter's close, which is the
        /// plain second activation of the container.
        pub merchant: Option<u64>,
        /// Since SCHEMA_VERSION 90: the opener's engine's contents of a
        /// container (`target`, a CONT reference of the shared load order),
        /// sent on its first activation, each base once with its count
        /// summed, above zero; absent on a second activation, on an entry, on
        /// a barter's hold, and for a reference that is no container (a
        /// body's included).
        pub contents: Option<Vec<ItemDelta, { cap::SCRIPT_CALL_LANDED }>>,
    }
}

wire_struct! {
    /// MsgType 6. Client to server, reliable: activate a reference (R1
    /// intent, the server decides). Not idempotent.
    ///
    /// Since SCHEMA_VERSION 40 the same message carries a trigger
    /// entry: a trigger volume's entry counts once, on its presser's owner,
    /// and a world trigger's script runs on the cell's host, so a seat that
    /// does not host the cell reports its own presser's entry (`entry` set,
    /// `caster` the presser, `target` the trigger) and the server relays it
    /// to the host alone as [`RelayedActivation`] with the same `entry`: to
    /// the sender itself when its grant of the cell came while the report
    /// was in flight (its gate blanked the entry, so the
    /// presser comes back as the sender's own actor id, not 0x14), and an
    /// enter that arrives while nobody hosts the cell waits for the cell's
    /// grant. R2: the presser's owner's engine saw the entry; the server
    /// checks the shape it can (the trigger, the presser, the cell, the
    /// reach) and records nothing. Not idempotent: each report is one event
    /// on the host. Reason codes for an entry: `E_VAL_RANGE` (an entry other
    /// than 1 or 2, a second activation, a caster of 0, a target of 0 or
    /// 0xff000000 and up), `E_VAL_RATE` (the sender's entry budget); the
    /// server logs `E_ENTRY_NO_REF`, `E_ENTRY_ACTOR`, `E_ENTRY_PRESSER`,
    /// `E_ENTRY_NOT_LOADER`, `E_ENTRY_NO_HOST`, `E_ENTRY_REACH`,
    /// `E_ENTRY_UNPAIRED`, `E_ENTRY_HELD_FULL`, `E_ENTRY_HELD_LEFT` and
    /// `E_ENTRY_HELD_EXPIRED` by name (wire-rules trigger_entry).
    ///
    /// Since SCHEMA_VERSION 90 the same message takes a barter's hold of its
    /// merchant's container (ADR-063: a container's opener owns it): with
    /// `merchant` set, the server judges the reach by the merchant, takes the
    /// container only when one of the merchant's factions names it as its
    /// merchant container (VENC), and holds it for the sender without opening
    /// a container menu, since the barter's own menu is open. The barter's
    /// close releases it as a container's close does. Reason codes:
    /// `E_VAL_RANGE` (a merchant with an entry, on a second activation, from
    /// a caster other than 0x14, or naming 0, or a merchant or target of
    /// 0xff000000 and up); the server logs `E_BARTER_REACH`,
    /// `E_BARTER_NOT_MERCHANT` and `E_CONTAINER_BUSY` by name.
    ///
    /// Since SCHEMA_VERSION 90 a first activation of a container carries the
    /// opener's engine's contents of it (`contents`, R2, ADR-063: the opener
    /// owns the container), which the server takes as the container's record
    /// when it holds none, since it never rolls a container's contents
    /// itself; a container with a record ignores them. Reason codes:
    /// `E_VAL_RANGE` (contents beside an entry, a merchant or a second
    /// activation; a target of 0 or of 0xff000000 and up; an item of 0 or
    /// of 0xff000000 and up; a negative count; a base named twice),
    /// `E_VAL_ZERO_DELTA` (a count of 0).
    pub struct Activate {
        /// `"t": 6`.
        #[serde(default)]
        pub t: MsgT<6>,
        /// The activation.
        pub data: ActivateData,
    }
}

wire_struct! {
    /// MsgType 7. Server to client, reliable: one property of a form changed
    /// (R0 output). Idempotent: it sets the value.
    pub struct UpdateProperty {
        /// `"t": 7`.
        #[serde(default)]
        pub t: MsgT<7>,
        /// The form, as the receiver indexes it.
        pub idx: u32,
        /// Property name.
        pub prop_name: String<{ cap::PROP_NAME }>,
        /// Reference id.
        pub refr_id: u32,
        /// The value, JSON text.
        pub data_dump: String<{ cap::PROP_JSON }>,
        /// Base record type, for references.
        pub base_record_type: Option<String<{ cap::RECORD_TYPE }>>,
    }
}

wire_struct! {
    /// MsgType 8. Client to server, reliable: the player put an item into a
    /// container (R1 intent, the server moves it). Not idempotent.
    pub struct PutItem {
        /// `"t": 8`.
        #[serde(default)]
        pub t: MsgT<8>,
        /// Item base form id.
        pub base_id: u32,
        /// How many.
        pub count: u32,
        /// The container.
        pub target: u32,
        /// Item health.
        pub health: Option<f32>,
        /// Enchantment form id.
        pub enchantment_id: Option<u32>,
        /// Enchantment charge maximum.
        pub max_charge: Option<f32>,
        /// Whether the enchantment goes when unequipped.
        pub remove_enchantment_on_unequip: Option<bool>,
        /// Charge left, percent.
        pub charge_percent: Option<f32>,
        /// Custom item name.
        pub name: Option<String<{ cap::NAME }>>,
        /// Soul gem fill level.
        pub soul: Option<u8>,
        /// Applied poison form id.
        pub poison_id: Option<u32>,
        /// Poison doses left.
        pub poison_count: Option<u32>,
        /// Worn in the right hand or on the body.
        pub worn: Option<bool>,
        /// Worn in the left hand.
        pub worn_left: Option<bool>,
        /// The brewed potion or poison moved (SCHEMA_VERSION 61; [`Entry`]'s
        /// three created fields).
        pub created_base: Option<CreatedForm>,
        /// The item's own enchantment, made at the enchanter.
        pub created_enchantment: Option<CreatedForm>,
        /// The brewed poison on the weapon.
        pub created_poison: Option<CreatedForm>,
        /// The stack's owner (ExtraOwnership, the engine's stolen mark) as
        /// the player's own game holds it (SCHEMA_VERSION 65): R2, recorded;
        /// never 0.
        pub owner_id: Option<u32>,
    }
}

wire_struct! {
    /// MsgType 9. Client to server, reliable: the player took an item from a
    /// container (R1 intent, the server moves it). Not idempotent.
    pub struct TakeItem {
        /// `"t": 9`.
        #[serde(default)]
        pub t: MsgT<9>,
        /// Item base form id.
        pub base_id: u32,
        /// How many.
        pub count: u32,
        /// The container.
        pub target: u32,
        /// Item health.
        pub health: Option<f32>,
        /// Enchantment form id.
        pub enchantment_id: Option<u32>,
        /// Enchantment charge maximum.
        pub max_charge: Option<f32>,
        /// Whether the enchantment goes when unequipped.
        pub remove_enchantment_on_unequip: Option<bool>,
        /// Charge left, percent.
        pub charge_percent: Option<f32>,
        /// Custom item name.
        pub name: Option<String<{ cap::NAME }>>,
        /// Soul gem fill level.
        pub soul: Option<u8>,
        /// Applied poison form id.
        pub poison_id: Option<u32>,
        /// Poison doses left.
        pub poison_count: Option<u32>,
        /// Worn in the right hand or on the body.
        pub worn: Option<bool>,
        /// Worn in the left hand.
        pub worn_left: Option<bool>,
        /// The brewed potion or poison moved (SCHEMA_VERSION 61; [`Entry`]'s
        /// three created fields).
        pub created_base: Option<CreatedForm>,
        /// The item's own enchantment, made at the enchanter.
        pub created_enchantment: Option<CreatedForm>,
        /// The brewed poison on the weapon.
        pub created_poison: Option<CreatedForm>,
        /// The stack's owner (ExtraOwnership, the engine's stolen mark) as
        /// the player's own game holds it (SCHEMA_VERSION 65): R2, recorded;
        /// never 0.
        pub owner_id: Option<u32>,
    }
}

wire_struct! {
    /// MsgType 10. Client to server, reliable: the result of a delegated
    /// Papyrus call (R2, recorded). Answers one SpSnippet by `snippetIdx`.
    pub struct FinishSpSnippet {
        /// `"t": 10`.
        #[serde(default)]
        pub t: MsgT<10>,
        /// The call's result, if it has one.
        pub return_value: Option<SnippetValue>,
        /// Which snippet this answers.
        pub snippet_idx: i64,
    }
}

wire_struct! {
    /// MsgType 11. Client to server, unreliable: the player equipped an item
    /// (R2, the server runs the item's scripts). Not idempotent.
    pub struct OnEquip {
        /// `"t": 11`.
        #[serde(default)]
        pub t: MsgT<11>,
        /// Item base form id; for a brewed potion or poison, the game-file
        /// template its definition names (SCHEMA_VERSION 61).
        pub base_id: u32,
        /// The brewed potion or poison drunk or put on a weapon: its
        /// definition, so the server finds the stack and runs the effects the
        /// crafter's engine made.
        pub created_base: Option<CreatedForm>,
    }
}

wire_struct! {
    /// ConsoleCommandMessage's `data`, which repeats `"t"`.
    pub struct ConsoleCommandData {
        /// `"t": 12` again.
        #[serde(default)]
        pub t: MsgT<12>,
        /// Command name, for example `"AddItem"`.
        pub command_name: String<{ cap::CONSOLE_COMMAND }>,
        /// Arguments.
        pub args: Vec<ConsoleArg, { cap::CONSOLE_ARGS }>,
    }
}

wire_struct! {
    /// MsgType 12. Client to server, reliable: a console command for the
    /// server to run (R0: the server checks the caller's rights). Not
    /// idempotent.
    pub struct ConsoleCommand {
        /// `"t": 12`.
        #[serde(default)]
        pub t: MsgT<12>,
        /// The command.
        pub data: ConsoleCommandData,
    }
}

wire_struct! {
    /// CraftItemMessage's `data`, which repeats `"t"`.
    pub struct CraftItemData {
        /// `"t": 13` again.
        #[serde(default)]
        pub t: MsgT<13>,
        /// The crafting station reference.
        pub workbench: u32,
        /// What the recipe consumed.
        pub craft_input_objects: Inventory,
        /// What it made.
        pub result_object_id: u32,
    }
}

wire_struct! {
    /// MsgType 13. Client to server, reliable: the player crafted (R1
    /// intent; the server checks the recipe and moves the items). Not
    /// idempotent.
    pub struct CraftItem {
        /// `"t": 13`.
        #[serde(default)]
        pub t: MsgT<13>,
        /// The craft.
        pub data: CraftItemData,
    }
}

wire_struct! {
    /// MsgType 14. Client to server, unreliable: the client asks to host an
    /// actor (R0, the server decides). Idempotent.
    pub struct Host {
        /// `"t": 14`.
        #[serde(default)]
        pub t: MsgT<14>,
        /// The actor's remote id.
        pub remote_id: u64,
    }
}

wire_struct! {
    /// MsgType 15. Client to server, reliable: a gamemode event with JSON
    /// arguments (the gamemode's rung). Not idempotent.
    pub struct CustomEvent {
        /// `"t": 15`.
        #[serde(default)]
        pub t: MsgT<15>,
        /// Arguments, JSON text each.
        pub args_json_dumps: Vec<String<{ cap::EVENT_ARG_JSON }>, { cap::EVENT_ARGS }>,
        /// Event name.
        pub event_name: String<{ cap::EVENT_NAME }>,
    }
}

wire_struct! {
    /// ChangeValuesMessage's `data`: attribute percentages, 0 to 1.
    pub struct ChangeValuesData {
        /// Health.
        pub health: Option<f32>,
        /// Magicka.
        pub magicka: Option<f32>,
        /// Stamina.
        pub stamina: Option<f32>,
    }
}

wire_struct! {
    /// MsgType 16. Both directions, unreliable: attribute percentages, the
    /// client's (R2 as SkyMP stands, cropped by the server's regeneration
    /// model) and the server's (R0 output). Idempotent: it sets values.
    pub struct ChangeValues {
        /// `"t": 16`.
        #[serde(default)]
        pub t: MsgT<16>,
        /// The actor; absent means the receiver's own.
        pub idx: Option<u32>,
        /// The values.
        pub data: ChangeValuesData,
    }
}

wire_struct! {
    /// HitMessage's `data`.
    pub struct HitData {
        /// Who hit.
        pub aggressor: u32,
        /// Bash attack.
        pub is_bash_attack: bool,
        /// Blocked.
        pub is_hit_blocked: bool,
        /// Power attack.
        pub is_power_attack: bool,
        /// Sneak attack.
        pub is_sneak_attack: bool,
        /// Projectile form id.
        pub projectile: u32,
        /// Weapon or spell form id.
        pub source: u32,
        /// Who was hit.
        pub target: u32,
        /// The damage the engine that registered the hit computed, before
        /// difficulty (its HitData.totalDamage as ProcessHitVictim hands it to
        /// the damage writer; ADR-093); absent for a spell's hit.
        pub damage: Option<f32>,
        /// The share of the hit that engine saw blocked, 0 to 1 (its
        /// HitData.percentBlocked, CommonLibSSE-NG include/RE/H/HitData.h:66),
        /// already taken out of `damage`; the server takes it back out and
        /// applies the victim's own block (ADR-093). Absent as 0.
        pub blocked_share: Option<f32>,
    }
}

wire_struct! {
    /// MsgType 17. Client to server, reliable: a hit the client's engine
    /// registered and the damage it computed (R1: the server checks and
    /// records it, ADR-093). Not idempotent.
    pub struct OnHit {
        /// `"t": 17`.
        #[serde(default)]
        pub t: MsgT<17>,
        /// The hit.
        pub data: HitData,
    }
}

wire_struct! {
    /// MsgType 18. Server to client, reliable: death or resurrection, as up
    /// to three complete messages applied together (R0 output). Idempotent.
    pub struct DeathStateContainer {
        /// `"t": 18`.
        #[serde(default)]
        pub t: MsgT<18>,
        /// Where to put the actor.
        pub t_teleport: Option<Teleport>,
        /// Its attributes.
        pub t_change_values: Option<ChangeValues>,
        /// The `isDead` property.
        pub t_is_dead: Option<UpdateProperty>,
    }
}

wire_struct! {
    /// MsgType 19. Client to server, reliable: the player dropped an item
    /// (R1 intent). Not idempotent.
    pub struct DropItem {
        /// `"t": 19`.
        #[serde(default)]
        pub t: MsgT<19>,
        /// Item base form id.
        pub base_id: u64,
        /// How many.
        pub count: u32,
        /// The dropped stack's extras, as [`PutItem`] carries them
        /// (SCHEMA_VERSION 63): an enchanted or tempered item dropped as its
        /// plain base matches no row of the record. Item health.
        pub health: Option<f32>,
        /// Enchantment form id.
        pub enchantment_id: Option<u32>,
        /// Enchantment charge maximum.
        pub max_charge: Option<f32>,
        /// Whether the enchantment goes when unequipped.
        pub remove_enchantment_on_unequip: Option<bool>,
        /// Charge left, percent.
        pub charge_percent: Option<f32>,
        /// Custom item name.
        pub name: Option<String<{ cap::NAME }>>,
        /// Soul gem fill level.
        pub soul: Option<u8>,
        /// Applied poison form id.
        pub poison_id: Option<u32>,
        /// Poison doses left.
        pub poison_count: Option<u32>,
        /// The brewed potion or poison dropped ([`Entry`]'s three created
        /// fields): then `base_id` is the engine's template.
        pub created_base: Option<CreatedForm>,
        /// The item's own enchantment, made at the enchanter.
        pub created_enchantment: Option<CreatedForm>,
        /// The brewed poison on the weapon.
        pub created_poison: Option<CreatedForm>,
        /// The dropped stack's owner (ExtraOwnership, the engine's stolen
        /// mark) as the player's own game holds it (SCHEMA_VERSION 66): R2,
        /// recorded; never 0.
        pub owner_id: Option<u32>,
    }
}

wire_struct! {
    /// MsgType 20. Server to client, reliable: move an actor (R0 output).
    /// Idempotent.
    pub struct Teleport {
        /// `"t": 20`.
        #[serde(default)]
        pub t: MsgT<20>,
        /// The actor.
        pub idx: u32,
        /// Position.
        pub pos: Vec3,
        /// Rotation.
        pub rot: Vec3,
        /// The worldspace or interior cell form id.
        pub world_or_cell: u32,
    }
}

wire_struct! {
    /// MsgType 21. Server to client, reliable: open a container's menu (R0
    /// output). Idempotent.
    pub struct OpenContainer {
        /// `"t": 21`.
        #[serde(default)]
        pub t: MsgT<21>,
        /// The container.
        pub target: u32,
    }
}

wire_struct! {
    /// MsgType 22. Client to server, reliable: the player loosed an arrow
    /// (R1 intent), or an actor its game
    /// simulates did (`idx`). Not
    /// idempotent. Reason codes: `E_VAL_NONFINITE`, `E_VAL_RANGE` (an idx of
    /// u32::MAX, a power outside 0 to 1, an
    /// aim or a launch pitched past a quarter turn, a launch's fields set
    /// without `has_launch`), `E_VAL_OUT_OF_WORLD` (a launch's origin),
    /// `E_VAL_RATE`.
    pub struct PlayerBowShot {
        /// `"t": 22`.
        #[serde(default)]
        pub t: MsgT<22>,
        /// The shooter, as CreateActor named it: the sender's own idx for its
        /// own shot, a hosted actor's for one its game simulates. 0 is a real
        /// actor, so the
        /// sender's own idx is the sentinel (slice 3's idiom), never 0.
        pub idx: u32,
        /// Bow form id.
        pub weapon_id: u32,
        /// Arrow form id.
        pub ammo_id: u32,
        /// Draw power, 0 to 1.
        pub power: f32,
        /// Aimed at the sun (the engine's quirk).
        pub is_sun_gazing: bool,
        /// Aim pitch when the arrow left, radians (the engine's
        /// Actor::GetAimAngle), within a quarter turn either way.
        pub aim_angle: f32,
        /// Aim heading when the arrow left, radians (Actor::GetAimHeading).
        pub aim_heading: f32,
        /// The shooter's game saw its own arrow's launch (Projectile::Launch's
        /// LaunchData, Skyrim Platform's projectileLaunched) and the five
        /// fields after this one are it; false, they are all zero.
        pub has_launch: bool,
        /// Where the engine launched the arrow, x, engine units.
        pub origin_x: f32,
        /// Where the engine launched the arrow, y, engine units.
        pub origin_y: f32,
        /// Where the engine launched the arrow, z, engine units.
        pub origin_z: f32,
        /// The launch's pitch, radians (LaunchData angleX), within a quarter
        /// turn either way.
        pub launch_angle_x: f32,
        /// The launch's heading, radians (LaunchData angleZ).
        pub launch_angle_z: f32,
        /// Since SCHEMA_VERSION 89.
        /// The worldspace or interior cell form id the shooter's game held
        /// the shooter in at the shot: the frame `origin_x` to `origin_z`
        /// are in. Absent from an older sender. The server measures the
        /// origin against the shooter's recorded place only when that place
        /// is in the same frame; across frames it records the shot and logs
        /// the disagreement (ADR-079).
        pub world_or_cell: Option<u32>,
    }
}

wire_struct! {
    /// MsgType 42. Server to client,
    /// reliable: a neighbour's shot the server took, for the receiving game
    /// to launch the arrow from that player's figure. The shooter's game made
    /// the shot (R1) and the server checked it; the figure's arrow is drawn,
    /// its damage the server's. Reason codes: `E_VAL_NONFINITE`, and for
    /// its launch, as the shot's, `E_VAL_RANGE` and `E_VAL_OUT_OF_WORLD`.
    pub struct ArrowShot {
        /// `"t": 42`.
        #[serde(default)]
        pub t: MsgT<42>,
        /// The shooter, as CreateActor named it.
        pub idx: u32,
        /// Bow form id.
        pub weapon_id: u32,
        /// Arrow form id.
        pub ammo_id: u32,
        /// Draw power, 0 to 1.
        pub power: f32,
        /// Aim pitch, radians.
        pub aim_angle: f32,
        /// Aim heading, radians.
        pub aim_heading: f32,
        /// The shot carried its launch ([`PlayerBowShot::has_launch`]): the
        /// receiving game launches the figure's arrow at this origin with
        /// these angles, so its path is the shooter's; false, all zero, and
        /// the arrow leaves along the aim.
        pub has_launch: bool,
        /// The launch's origin, x, engine units.
        pub origin_x: f32,
        /// The launch's origin, y, engine units.
        pub origin_y: f32,
        /// The launch's origin, z, engine units.
        pub origin_z: f32,
        /// The launch's pitch, radians.
        pub launch_angle_x: f32,
        /// The launch's heading, radians.
        pub launch_angle_z: f32,
    }
}

wire_struct! {
    /// One effect running on an actor, as MagicEffects carries it.
    pub struct MagicEffect {
        /// The effect's MGEF form id.
        pub effect: u32,
        /// The potion, poison, spell or enchantment that carries it.
        pub source: u32,
        /// Its magnitude, scaled as the server applied it.
        pub magnitude: f32,
        /// Seconds left, at most a day (wire-rules magic::MAX_DURATION_S); 0
        /// for an effect without duration, shown once; -1 for a state with
        /// no clock, a thrall's reanimate, which ends with its actor's death
        /// alone (the client reads a negative as no end). Any finite value
        /// validates.
        pub remaining: f32,
        /// Who applied it, 0 for none: the server's form id of the caster its
        /// record keeps (a player's actor from 0xff000000 up, a game-file
        /// NPC's own id). A thrall's reanimate names its caster here, the
        /// one game whose engine commands the thrall when that game also
        /// simulates it (ADR-060's return).
        /// Any value validates.
        #[serde(default)]
        pub caster: u32,
    }
}

wire_struct! {
    /// What an actor's running buffs add to one actor value: the sum the
    /// actor's own game holds on
    /// that value while they run, which is how the server's buffs reach the
    /// player's own game (its engine applies no drink of its own).
    pub struct EffectModifier {
        /// The actor value (CommonLibSSE-NG include/RE/A/ActorValues.h).
        pub av: u32,
        /// The running buffs' sum on it.
        pub amount: f32,
    }
}

wire_struct! {
    /// MsgType 43. Server to client,
    /// reliable: the effects running on an actor (R0), whenever they change
    /// and in full when a client first sees the actor, for each game to show
    /// them (the effect's hit shader and art on that actor for the seconds
    /// left), and the sums its running buffs put on its actor values, which
    /// the actor's own game holds. Idempotent: each replaces the actor's set.
    /// Sent before the ChangeValues of the same change, on the same ordered
    /// channel, so a game moves its maximum before it takes the percentage.
    pub struct MagicEffects {
        /// `"t": 43`.
        #[serde(default)]
        pub t: MsgT<43>,
        /// The actor, as CreateActor named it.
        pub idx: u32,
        /// Its running effects.
        pub effects: Vec<MagicEffect, { cap::MAGIC_EFFECTS }>,
        /// Its running buffs' sums, one per actor value they touch (none for
        /// a value they leave at 0).
        #[serde(default)]
        pub modifiers: Vec<EffectModifier, { cap::EFFECT_MODIFIERS }>,
    }
}

wire_struct! {
    /// One global's value, as PlayerGlobals carries it.
    pub struct GlobalEntry {
        /// The global's form id in the load order both ends share (the
        /// server keeps it as a FormDesc).
        pub global: u32,
        /// Its value (a TESGlobal holds a float whatever its type).
        pub value: f32,
    }
}

wire_struct! {
    /// MsgType 45 (ADR-029's A2).
    /// Both directions, reliable. Server to client, after a login: the
    /// globals the server keeps per player, to watch, and the player's
    /// recorded values, which the client's game sets. Client to server: the
    /// watched globals whose values changed since its last report (R2:
    /// recorded unvalidated), naming none to watch. Idempotent: the latest
    /// value wins per global. Server to client also, with `actor`: another
    /// player's recorded values, sent to every game that sees that player's
    /// figure, at its first sight and at each change, naming none to watch
    /// and set on no global: the receiving game answers them to a script it
    /// runs for that player. Reason codes: `E_VAL_RANGE` (a global given
    /// twice, a client's report naming globals to watch or an actor, an
    /// actor that is no player's id or one beside globals to watch),
    /// `E_VAL_NONFINITE`, `E_VAL_RATE` (client to server).
    pub struct PlayerGlobals {
        /// `"t": 45`.
        #[serde(default)]
        pub t: MsgT<45>,
        /// The globals to watch (server to client only).
        #[serde(default)]
        pub watch: Vec<u32, { cap::PLAYER_GLOBALS }>,
        /// Values, each global once.
        pub values: Vec<GlobalEntry, { cap::PLAYER_GLOBALS }>,
        /// Since SCHEMA_VERSION 82.
        /// The player whose values these are, by server id (0xff000000 and
        /// up), when the server sends another player's: that player's figure
        /// on the receiving game holds them. Absent from a client and for
        /// the receiver's own player.
        pub actor: Option<u32>,
    }
}

/// A quest's run word (ADR-068 rung 5, QuestStage's `word`): the quest
/// started (Quest.Start, the engine's questStart event).
pub const QUEST_START: u8 = 1;
/// A quest's run word: the quest stopped (Quest.Stop, questStop).
pub const QUEST_STOP: u8 = 2;
/// A report's cause (ADR-068 rung 5, QuestStage's `cause`): a
/// world cause made it (a script's call from a dialogue, scene, package or
/// perk fragment, an interaction event, or a stage fragment whose stage a
/// world cause or a timer set).
pub const QUEST_CAUSE_WORLD: u8 = 1;
/// A report's cause: the seat's own (lifecycle, cell load, the Story
/// Manager's events, a direct timer, a magic effect, the UI, an engine
/// start's start-up fragment, a stage set inside such a chain, or no script
/// call at all).
pub const QUEST_CAUSE_SEAT: u8 = 2;

wire_struct! {
    /// MsgType 57 (ADR-056):
    /// the world's quest stages. Both directions, reliable. Client to
    /// server: one stage its own game set on a shared quest (R1: the server
    /// checks the quest against its sharing mode, and the rate). Server to
    /// client: the relay of another seat's stage, the replay of the world's
    /// stages after a login, and at the login itself the sharing mode and
    /// its list (`mode` and `shared`, with `quest` 0 and `stage` 0): in
    /// mode 0 (list) `shared` names the quests the seat reports; in mode 1
    /// (all) every quest is shared and `shared` names the DENIED quests,
    /// which the seat never reports (it may be empty). Idempotent: a stage
    /// already done is nothing. Reason codes: `E_VAL_RANGE` (a mode above
    /// 1, a quest of 0 without a list in mode 0, a list naming a quest
    /// twice, a client naming a list, a mode or a quest of 0), `E_VAL_RATE`
    /// (client to server); the mode's and the record's refusals are the
    /// server's (wire-rules `quest_stages`).
    ///
    /// Since SCHEMA_VERSION 41 (ADR-068 rung 5) the same message carries a
    /// quest's run and its acting player, each field absent unless set, so
    /// a stage alone renders as before: `word` [`QUEST_START`] or
    /// [`QUEST_STOP`] with stage 0 (a start or a stop the seat's engine
    /// made, recorded once, relayed and served around the stages; wire-rules
    /// `quest_runs`), `acting` the acting player's actor (from the server,
    /// its stamp; from a seat, the scope's player its stage was set under,
    /// absent meaning the sender), and `served` true on the login replay
    /// (the receiver applies it as a load, skipping fragments). Reason
    /// codes besides: `E_VAL_RANGE` (a word other than 1 or 2, a word with a
    /// stage other than 0 or with quest 0, an `acting` below 0xff000000 or
    /// with quest 0; from a client, `served` true); the server logs
    /// `E_QUEST_PLAYER` (a player-class quest), `E_QUEST_CHURN`,
    /// `E_QUEST_RUNS_FULL` and `E_QUEST_ACTING` by name.
    ///
    /// Since SCHEMA_VERSION 43 (ADR-068 rung 5) a seat's
    /// report names what made it: `cause` [`QUEST_CAUSE_WORLD`] or
    /// [`QUEST_CAUSE_SEAT`] and `root`, the root frame of the script stack
    /// that called Quest.Start, Quest.Stop or SetStage (absent when no
    /// script call made it). Both the seat's own word (R2): the server
    /// refuses a run word whose cause is the seat's own (`E_QUEST_CAUSE`,
    /// logged by name with the reported cause and root); keeps a run word or
    /// a stage of a Story Manager instance with an alias its conditions pick
    /// to its seat while `questStoryInstances` is "seat" (ADR-073 decision
    /// 14: neither recorded nor relayed; wire-rules quest_runs'
    /// `Code::Instance`, printed as one plain "kept to its seat" line a
    /// minute per seat and quest, no E_ code); and records no stage report it
    /// judges a start (a start-up stage, which only the record can tell)
    /// whose cause is the seat's own, in one plain line a minute per seat.
    /// Reason codes besides: `E_VAL_RANGE` (a cause other than 1
    /// or 2, a cause or a root with quest 0, a root without a cause, an
    /// empty root, a root outside `[A-Za-z0-9_.]`). A report received twice
    /// is judged twice and folds (the record's rule), so a resend is safe.
    ///
    /// Since SCHEMA_VERSION 91 (ADR-063) a seat's world-caused stage report
    /// names its place, `cell`, the cell its root ran in. A world-caused
    /// stage is a shared step, no one player's act, whoever set it: the
    /// server takes the place when the reporter's game hosts that cell (R1)
    /// or when it is the cell the server's own position record puts the
    /// place's player in (the acting player when `acting` names one, else
    /// the reporter), and relays the stage with no acting player to the
    /// games that have the cell loaded, so its fragment's rows on the acting
    /// seat alone run there as each player's own; the acting player's own
    /// game keeps its stamp, as does every game outside the place. Any other
    /// place is ignored, the stage stamped as before (`E_QUEST_PLACE`,
    /// logged by name). A served stage and a seat cause never read it.
    /// Reason codes besides: `E_VAL_RANGE` (a cell of 0 or of 0xff000000 and
    /// up, a cell beside no world cause, a cell on a run word).
    pub struct QuestStage {
        /// `"t": 57`.
        #[serde(default)]
        pub t: MsgT<57>,
        /// The quest's form id in the load order both ends share (the
        /// server keeps it as a FormDesc); 0 with `shared` at a login.
        pub quest: u32,
        /// The stage index the engine set (Quest.SetStage's).
        pub stage: u16,
        /// The shared quests in mode 0, the denied quests in mode 1 (server
        /// to client only, at a login).
        #[serde(default)]
        pub shared: Vec<u32, { cap::SHARED_QUESTS }>,
        /// The sharing mode (server to client only, at a login): 0 list, 1
        /// all. A client sends 0.
        #[serde(default)]
        pub mode: u8,
        /// Since SCHEMA_VERSION 41: the run word, [`QUEST_START`] or
        /// [`QUEST_STOP`], with stage 0; absent on a stage.
        pub word: Option<u8>,
        /// Since SCHEMA_VERSION 41: the acting player's actor (a server id,
        /// 0xff000000 and up); absent means the sender.
        pub acting: Option<u32>,
        /// Since SCHEMA_VERSION 41: true on the login replay (server to
        /// client only), applied as a load.
        pub served: Option<bool>,
        /// Since SCHEMA_VERSION 41 (ADR-068 rung 5, the ownership
        /// rule): on the login's list alone (quest 0, server to client), the
        /// player-class quests while the server's quest scope acts (the
        /// `playerQuests` list and the alias-derived class, the whole set
        /// it judges each player's own), whose scripts each seat runs for
        /// its own player: the platform admits their events past its gate.
        /// Absent when none is.
        pub player: Option<Vec<u32, { cap::SHARED_QUESTS }>>,
        /// Since SCHEMA_VERSION 42 (ADR-068 rung 5): on a run
        /// word alone (server to client), the stages whose fragments the
        /// engine runs with it, read from the quest's record: stage 0 and
        /// its start-up stages for a start, its shut-down stages for a stop,
        /// each once in the record's order. The receiver of a served word
        /// suppresses their fragments, which its acting seat ran. Absent
        /// when the record flags none.
        pub word_stages: Option<Vec<u16, { cap::WORD_STAGES }>>,
        /// Since SCHEMA_VERSION 43 (ADR-068 rung 5): on a
        /// seat's report alone (client to server), what made it,
        /// [`QUEST_CAUSE_WORLD`] or [`QUEST_CAUSE_SEAT`], as the seat's
        /// platform read the root of the script stack that called
        /// Quest.Start, Quest.Stop or SetStage and carried its verdict onto
        /// the stages and words the call set; a quest command the player
        /// typed in the console is [`QUEST_CAUSE_WORLD`] (the seat's client
        /// marks it before the engine runs it). Absent from an older client
        /// and from the server. Unvalidated (R2). The server may judge a
        /// world cause the seat's own, never the other way: under
        /// `questPlayerAliasCause` "seat" (the default) one
        /// whose `root` is a player alias's OnLocationChange (wire-rules
        /// quest_runs::root_is_seat_own).
        pub cause: Option<u8>,
        /// Since SCHEMA_VERSION 43: beside `cause`, that stack's root frame
        /// as "<Script>.<Function>" (its owningObjectType's name and its
        /// owningFunction's), or "console.<command>" for a quest command the
        /// player typed; absent when neither made the report. Logged, never
        /// judged (R2).
        pub root: Option<String<{ cap::QUEST_ROOT }>>,
        /// Since SCHEMA_VERSION 91 (ADR-063): on a seat's
        /// world-caused stage report alone (client to server, beside `cause`
        /// [`QUEST_CAUSE_WORLD`], never on a run word), its place: the cell
        /// its root ran in on the seat's game, a load-order form (1 to
        /// 0xfeffffff): the root frame's self's own cell when that self is a
        /// placed reference, else the cell of the player whose act set the
        /// stage as the seat's game reads it, the acting player's figure's
        /// beside `acting`, else the seat's own player's, for every other
        /// root (a scene's, a package's, a topic info's, a perk's or a
        /// quest's, or none). Absent from an older client and from the
        /// server. The server takes it when the reporter's game hosts that
        /// cell (R1) or when it is the cell the server's record puts the
        /// acting player in (the reporter when `acting` is absent), with
        /// `acting` or without, and relays the stage with no acting player to
        /// the games that have the cell loaded but the acting player's own,
        /// stamped to the others; any other place is ignored and logged
        /// (`E_QUEST_PLACE`). A served stage never reads it.
        pub cell: Option<u32>,
    }
}

wire_struct! {
    /// SpellCastMessage's `data`.
    pub struct SpellCastData {
        /// Who casts.
        pub caster: u32,
        /// At whom: the caster's game's guess (its crosshair's actor for a
        /// spell delivered to its target, 0 for none), which the receiver
        /// resolves against its own player.
        /// For a spell whose every effect is delivered to its
        /// target (touch, target actor) the server relays the cast only at
        /// its first hit, with that hit's target in this field, and never
        /// when it hits nobody (wire-rules casts::CastFacts::lands_on_target);
        /// a sender's guess is a hint, not trusted alone.
        pub target: u32,
        /// Spell form id.
        pub spell: u32,
        /// Dual casting.
        pub is_dual_casting: bool,
        /// The cast was interrupted.
        pub interrupt_cast: bool,
        /// Left, right, voice or instant.
        pub casting_source: i32,
        /// Aim pitch.
        pub aim_angle: f32,
        /// Aim heading.
        pub aim_heading: f32,
        /// The caster's game saw its own launch of the spell
        /// (Projectile::Launch's LaunchData, Skyrim Platform's
        /// projectileLaunched) and the five fields after this one are it:
        /// for a target-location spell, the point its game picked along the
        /// caster's aim, which each neighbour's game launches the spell at;
        /// false, they are all zero.
        pub has_launch: bool,
        /// Where the engine launched the spell, x, engine units.
        pub origin_x: f32,
        /// Where the engine launched the spell, y, engine units.
        pub origin_y: f32,
        /// Where the engine launched the spell, z, engine units.
        pub origin_z: f32,
        /// The launch's pitch, radians (LaunchData angleX), within a quarter
        /// turn either way.
        pub launch_angle_x: f32,
        /// The launch's heading, radians (LaunchData angleZ).
        pub launch_angle_z: f32,
        /// The caster's behavior graph variables.
        pub actor_animation_variables: ActorAnimationVariables,
        /// the rune's glyph on the observer: the surface the caster's own
        /// target-location launch picked, read in its game from the engine's
        /// decal placement (Skyrim Platform's runeDecal), so each observer's
        /// game places the same glyph after its relayed launch. Only with
        /// `has_launch` (`E_VAL_RANGE` otherwise); absent for every other
        /// cast and for a sender that saw no decal.
        pub decal: Option<SpellDecal>,
        /// A weapon's or an armor's enchantment made at the enchanter, by its
        /// definition, with `spell` 0 (SCHEMA_VERSION 63). Server to client
        /// alone: the server's relay of an enchanted weapon's hit to the
        /// struck actor's own game, which casts the enchantment from the
        /// attacker's figure at its target as the engine's own hit does. A
        /// seat's cast names a file form (`E_VAL_RANGE`).
        pub created_spell: Option<CreatedForm>,
    }
}

wire_struct! {
    /// A target-location launch's surface: the
    /// pick's unit normal and the surface's material.
    pub struct SpellDecal {
        /// The pick's normal, x (unit length within 0.05, `E_VAL_RANGE`).
        pub normal_x: f32,
        /// The pick's normal, y.
        pub normal_y: f32,
        /// The pick's normal, z.
        pub normal_z: f32,
        /// The surface's MATERIAL_ID (CommonLibSSE-NG MaterialIDs.h, a
        /// uint32 hash of the material's name), 0 for none known.
        pub material_id: u32,
    }
}

wire_struct! {
    /// MsgType 23. Both directions, reliable: a spell cast (R1 intent) and
    /// its relay. Not idempotent. Reason codes: `E_VAL_NONFINITE`,
    /// `E_VAL_RANGE` (no spell, a hand SkyMP does not know, an aim or a
    /// launch pitched past a quarter turn, a launch's fields set without
    /// `has_launch`), `E_VAL_OUT_OF_WORLD` (a launch's origin), `E_VAL_RATE`
    /// (a cast past the client's cast budget; an end, `interrupt_cast`, past
    /// its own end budget, which casts never spend: wire-validate's
    /// ClientGuard).
    pub struct SpellCast {
        /// `"t": 23`.
        #[serde(default)]
        pub t: MsgT<23>,
        /// The cast.
        pub data: SpellCastData,
    }
}

wire_struct! {
    /// UpdateAnimVariablesMessage's `data`.
    pub struct UpdateAnimVariablesData {
        /// The actor's remote id.
        pub actor_remote_id: u32,
        /// Its behavior graph variables.
        pub actor_animation_variables: ActorAnimationVariables,
    }
}

wire_struct! {
    /// MsgType 24. Both directions: behavior graph variables (R2, recorded
    /// and relayed). Idempotent: they replace.
    pub struct UpdateAnimVariables {
        /// `"t": 24`.
        #[serde(default)]
        pub t: MsgT<24>,
        /// The variables.
        pub data: UpdateAnimVariablesData,
    }
}

wire_struct! {
    /// MsgType 44. Both directions,
    /// reliable: an action the player's actor performed through the engine's
    /// action entry (a hand's attack, ready, release or interrupt, the voice's
    /// too), with the idle the engine chose, the graph event it sent, the
    /// input type and the actor's behavior graph variables as they were when
    /// the graph was asked. R2: relayed as the client reports it to the
    /// actor's neighbours, never back to the sender; a figure replays it
    /// through the same entry, the variables one update before the action.
    /// Not idempotent: each is one performance. Reason codes: `E_VAL_RANGE`
    /// (no action, an empty event, a type past 255), `E_VAL_RATE`.
    pub struct UpdateAction {
        /// `"t": 44`.
        #[serde(default)]
        pub t: MsgT<44>,
        /// The actor.
        pub idx: u32,
        /// The BGSAction's form id.
        pub action: u32,
        /// The TESIdleForm the engine chose for it, 0 for none.
        pub idle: u32,
        /// The graph event the action sent.
        pub event_name: String<{ cap::ANIM_EVENT }>,
        /// The ActionInput's type (2 for everything the player does).
        #[serde(rename = "type")]
        pub kind: u32,
        /// The actor's behavior graph variables as the graph was asked.
        pub actor_animation_variables: ActorAnimationVariables,
    }
}

wire_struct! {
    /// MsgType 25. Server to client, reliable: forget a form (R0 output).
    /// Idempotent.
    pub struct DestroyActor {
        /// `"t": 25`.
        #[serde(default)]
        pub t: MsgT<25>,
        /// The form.
        pub idx: u32,
    }
}

wire_struct! {
    /// MsgType 26. Server to client, reliable: you now host this actor (R0
    /// output). Idempotent.
    pub struct HostStart {
        /// `"t": 26`.
        #[serde(default)]
        pub t: MsgT<26>,
        /// The actor's remote id.
        pub target: u64,
    }
}

wire_struct! {
    /// MsgType 27. Server to client, reliable: stop hosting this actor (R0
    /// output). Idempotent.
    pub struct HostStop {
        /// `"t": 27`.
        #[serde(default)]
        pub t: MsgT<27>,
        /// The actor's remote id.
        pub target: u64,
    }
}

wire_struct! {
    /// MsgType 28. Server to client, reliable: the player's whole inventory
    /// (R0 output). Idempotent: it replaces.
    pub struct SetInventory {
        /// `"t": 28`.
        #[serde(default)]
        pub t: MsgT<28>,
        /// The inventory.
        pub inventory: Inventory,
        /// The `seq` of the player's CraftReport this inventory answers
        /// (SCHEMA_VERSION 62): the record after the report was taken or
        /// refused, sent at once, so the seat applies the answer and never an
        /// inventory the server sent before it read the report. Absent on
        /// every other inventory.
        pub craft_ack: Option<u32>,
    }
}

wire_struct! {
    /// MsgType 29. Server to client, reliable: open the race menu (R0
    /// output; skymp5-client cannot close it on the server's word, a known
    /// gap). Idempotent.
    pub struct SetRaceMenuOpen {
        /// `"t": 29`.
        #[serde(default)]
        pub t: MsgT<29>,
        /// Open or closed.
        pub open: bool,
    }
}

wire_struct! {
    /// MsgType 30. Server to client, reliable: run a Papyrus call on the
    /// client (R2 delegation); the client
    /// answers with FinishSpSnippet unless `snippetIdx` is 0xFFFFFFFF. Not
    /// idempotent.
    pub struct SpSnippet {
        /// `"t": 30`.
        #[serde(default)]
        pub t: MsgT<30>,
        /// Papyrus script class.
        pub class: String<{ cap::PAPYRUS_NAME }>,
        /// Papyrus function.
        pub function: String<{ cap::PAPYRUS_NAME }>,
        /// Arguments; an absent one is JSON null.
        pub arguments: Vec<Option<SnippetArg>, { cap::SNIPPET_ARGS }>,
        /// The form the call is on.
        pub self_id: u64,
        /// The call's number, echoed by FinishSpSnippet.
        pub snippet_idx: i64,
        /// ADR-068 (the one seam): the server's sequence for the
        /// subject of a relayed script call (ScriptCall, MsgType 75), up by
        /// one at every accepted call on that object; absent for every
        /// other snippet, the server VM's own among them. A receiver applies
        /// the relayed calls for one subject in this order and drops one at
        /// or below the last it applied.
        pub seq: Option<u32>,
        /// Since SCHEMA_VERSION 53 (the client's 3D keep):
        /// on a relayed call the server keeps as its
        /// actor's look, the row's keep (wire-rules natives LookKeep::code:
        /// 1 EffectShader.Play, 2 its Stop, 3 VisualEffect.Play, 4 its
        /// Stop, 5 Actor.SetEyeTexture), so the receiver keeps it for its
        /// copy's 3D loads by the row's own word; absent on every other
        /// snippet, and only with `seq`.
        pub keep: Option<u8>,
        /// Since SCHEMA_VERSION 68 (the one script channel): on a relayed
        /// call, the player who acted, by its actor's id as the receiver
        /// names it (0x14 for its own): the receiver runs the call as that
        /// player's act. Absent otherwise.
        pub acting: Option<u32>,
        /// Since SCHEMA_VERSION 68: true on a question about the receiver's
        /// own player (`self_id` 0x14): the receiver watches that read for
        /// the wire's LOOK_WATCH_MS and answers with ScriptCall's `answer`
        /// at its first read and each change. Absent otherwise.
        pub question: Option<bool>,
        /// Since SCHEMA_VERSION 68: another player's game's answer to a
        /// question this seat asked about that player (`self_id` the
        /// player's figure): kept for the seat's scripts, nothing run.
        /// Absent otherwise.
        pub answer: Option<SnippetArg>,
        /// Since SCHEMA_VERSION 80: on a relayed animation sent to its
        /// object's owner, the animation graph state another game's copy
        /// held after playing it (ScriptCall's `graph`), with `seq` the
        /// object's sequence at the send: the owner, whose own graph did not
        /// play the animation, restores the frame in place of a play.
        /// Absent on every other snippet, and only with `seq`.
        pub graph: Option<String<{ cap::GRAPH_STATE_HEX }>>,
    }
}

wire_struct! {
    /// MsgType 31. Server to client, reliable: move the player (R0 output;
    /// the server's correction). Idempotent.
    pub struct Teleport2 {
        /// `"t": 31`.
        #[serde(default)]
        pub t: MsgT<31>,
        /// Position.
        pub pos: Vec3,
        /// Rotation.
        pub rot: Vec3,
        /// The worldspace or interior cell form id.
        pub world_or_cell: u32,
    }
}

wire_struct! {
    /// MsgType 32. Server to client, reliable: the gamemode's client-side
    /// code (R0 output). Idempotent: it replaces.
    pub struct UpdateGamemodeData {
        /// `"t": 32`.
        #[serde(default)]
        pub t: MsgT<32>,
        /// Event sources.
        pub event_sources: Vec<GamemodeValuePair, { cap::GAMEMODE_ENTRIES }>,
        /// Update functions run for the owner.
        pub update_owner_functions: Vec<GamemodeValuePair, { cap::GAMEMODE_ENTRIES }>,
        /// Update functions run for neighbours.
        pub update_neighbor_functions: Vec<GamemodeValuePair, { cap::GAMEMODE_ENTRIES }>,
    }
}

wire_struct! {
    /// MsgType 33. Server to client, reliable: introduce a form to the
    /// client, with everything it needs to show it (R0 output). Idempotent
    /// per `idx`.
    pub struct CreateActor {
        /// `"t": 33`.
        #[serde(default)]
        pub t: MsgT<33>,
        /// The form, as the receiver will index it.
        pub idx: u32,
        /// Base record type, for references.
        pub base_record_type: Option<String<{ cap::RECORD_TYPE }>>,
        /// Where it is.
        pub transform: Transform,
        /// It is the receiving player.
        pub is_me: bool,
        /// Everything optional.
        pub props: CreateActorProps,
        /// Gamemode properties.
        pub custom_props_json_dumps: Vec<CustomPropsEntry, { cap::CUSTOM_PROPS }>,
        /// Reference id.
        pub refr_id: Option<u64>,
        /// Base form id.
        pub base_id: Option<u32>,
        /// Look.
        pub appearance: Option<Appearance>,
        /// Equipment.
        pub equipment: Option<Equipment>,
        /// Last animation.
        pub animation: Option<AnimationData>,
        /// Dead state.
        pub is_dead: Option<bool>,
    }
}

wire_struct! {
    /// MsgType 34 (ADR-021). Server to client,
    /// reliable: the world's game clock (R0 output) as the engine's six time
    /// globals hold it. Sent at login, ahead of the player's own CreateActor
    /// on the same ordered channel, and every 60 s after. Idempotent: it
    /// replaces. Reason codes: `E_VAL_NONFINITE`, `E_VAL_RANGE` (month 0 to
    /// 11, day 1 to 31, hour at least 0 and below 24, daysPassed and
    /// timeScale at least 0).
    pub struct SetGameTime {
        /// `"t": 34`.
        #[serde(default)]
        pub t: MsgT<34>,
        /// GameYear.
        pub year: u32,
        /// GameMonth, from 0 (Morning Star).
        pub month: u32,
        /// GameDay, from 1.
        pub day: u32,
        /// GameHour.
        pub hour: f32,
        /// GameDaysPassed: whole days plus the hour over 24, as the engine
        /// counts them.
        pub days_passed: f32,
        /// TimeScale: game seconds per real second.
        pub time_scale: f32,
    }
}

wire_struct! {
    /// MsgType 35 (ADR-021 decision 2). Client
    /// to server, reliable: the player waited or slept, for the game hours
    /// the engine counted across the Sleep/Wait menu (R1 intent). The server
    /// checks the hours, that the player is alive and out of a fight, and
    /// computes the recovery itself (R0); the shared clock does not move. Not
    /// idempotent: each one is a rest. Reason codes: `E_VAL_NONFINITE`,
    /// `E_VAL_RANGE` (hours 1 to 24, the menu's range), `E_VAL_RATE`.
    pub struct RestIntent {
        /// `"t": 35`.
        #[serde(default)]
        pub t: MsgT<35>,
        /// Game hours rested.
        pub hours: f32,
        /// A sleep in a bed rather than a wait.
        pub sleep: bool,
    }
}

wire_struct! {
    /// MsgType 36. Client to server,
    /// reliable: the player's engine discovered a location (Skyrim
    /// Platform's `locationDiscovery`), of this marker type, with or without
    /// fast travel (R1 intent). The client does not say which marker: the
    /// server finds the nearest of that type to the player in the master
    /// files, checks the range, and records it on the player (R0).
    /// Idempotent per marker. Reason codes: `E_VAL_RANGE` (a type no
    /// location uses), `E_VAL_RATE`.
    pub struct MapMarkerDiscovered {
        /// `"t": 36`.
        #[serde(default)]
        pub t: MsgT<36>,
        /// The engine's MARKER_TYPE (CommonLibSSE-NG ExtraMapMarker.h).
        pub marker_type: u16,
        /// Fast travel allowed to it (MapMarkerData kCanTravelTo).
        pub can_travel: bool,
    }
}

wire_struct! {
    /// MsgType 37. Client to server,
    /// reliable: after the player ate an ingredient, the effects its engine
    /// now knows of it (R2, bounded): bit i set when effect i is known. The
    /// server keeps the report only when it saw that player eat that
    /// ingredient just before, and only ever adds effects (R0 record).
    /// Idempotent. Reason codes: `E_VAL_RANGE` (a bit past the fourth
    /// effect), `E_VAL_RATE`.
    pub struct IngredientEffectsKnown {
        /// `"t": 37`.
        #[serde(default)]
        pub t: MsgT<37>,
        /// The INGR's form id, as the client knows it.
        pub ingredient: u32,
        /// Known effects, bits 0 to 3.
        pub mask: u8,
    }
}

wire_struct! {
    /// One favorite: an item or a spell or shout,
    /// and the hotkey bound to it.
    pub struct FavoriteEntry {
        /// The form id, as the sender knows it.
        pub form: u32,
        /// -1 for no hotkey, 0 to 7 for the keys 1 to 8 (CommonLibSSE-NG
        /// include/RE/E/ExtraHotkey.h).
        pub hotkey: i8,
    }
}

wire_struct! {
    /// MsgType 38. Both directions,
    /// reliable. Client to server: the player's favorites, the whole list,
    /// after the inventory, magic or favorites menu closed and the list
    /// changed (R2: the server keeps items the player holds, records magic
    /// unvalidated, drops the rest; R0 record). Server to client: the record
    /// after a login, which the client's engine marks. Idempotent. Reason
    /// codes, client to server: `E_VAL_RANGE` (a hotkey outside -1 to 7, a
    /// key or a form twice), `E_VAL_RATE`.
    pub struct Favorites {
        /// `"t": 38`.
        #[serde(default)]
        pub t: MsgT<38>,
        /// The favorites.
        pub entries: Vec<FavoriteEntry, { cap::FAVORITES }>,
    }
}

wire_struct! {
    /// MsgType 39. Both directions,
    /// reliable. Client to server: the player's look as RaceMenu saves it
    /// (its preset file, JSON text), after the race menu closed and it
    /// changed; `actor` is 0 (R2: recorded, bounded, not validated against
    /// the engine). Server to client: the look of the player `actor` names
    /// (a server id), after a login to its own client and to every client
    /// that gets that player's figure, which RaceMenu then applies.
    /// Idempotent: a later preset replaces the earlier one. Reason codes,
    /// client to server: `E_VAL_RANGE` (an actor other than 0, an empty
    /// preset), `E_VAL_RATE`.
    pub struct RaceMenuPreset {
        /// `"t": 39`.
        #[serde(default)]
        pub t: MsgT<39>,
        /// The player whose look this is: 0 from a client (its own), a
        /// server id from the server.
        pub actor: u32,
        /// The preset, RaceMenu's JSON.
        pub preset: String<{ cap::RACEMENU_PRESET }>,
    }
}

wire_struct! {
    /// One actor value's base.
    pub struct ActorValueBase {
        /// The actor value, 0 to 163 (CommonLibSSE-NG
        /// include/RE/A/ActorValues.h).
        pub av: u8,
        /// Its base value.
        pub base: f32,
    }
}

wire_struct! {
    /// One skill's progress (CommonLibSSE-NG include/RE/P/PlayerCharacter.h,
    /// PlayerSkills::Data::SkillData).
    pub struct SkillProgress {
        /// 0 to 17 (PlayerSkills::Skills).
        pub skill: u8,
        /// The skill's level as its progress counts it.
        pub level: f32,
        /// Experience toward the next level.
        pub xp: f32,
        /// Experience the next level needs.
        pub threshold: f32,
    }
}

wire_struct! {
    /// How many times a skill was made legendary.
    pub struct LegendarySkill {
        /// 0 to 17.
        pub skill: u8,
        /// Times made legendary.
        pub count: u16,
    }
}

wire_struct! {
    /// MsgType 40. Both directions,
    /// reliable. Client to server: the player's whole snapshot after a skill
    /// or level increase (R2: recorded within bounds, not validated). Server
    /// to client: the record after a login, and after a value the server set
    /// (R0), which the client's engine applies. Idempotent: a later snapshot
    /// replaces the earlier one. Reason codes: `E_VAL_RANGE` (an actor value
    /// past 163 or listed twice, a skill past 17 or listed twice),
    /// `E_VAL_NONFINITE`, `E_VAL_RATE` (client to server).
    pub struct ActorValues {
        /// `"t": 40`.
        #[serde(default)]
        pub t: MsgT<40>,
        /// Base values, each actor value once.
        pub bases: Vec<ActorValueBase, { cap::ACTOR_VALUES }>,
        /// Skills' progress, each skill once.
        pub skills: Vec<SkillProgress, { cap::SKILLS }>,
        /// The character's experience toward the next level.
        pub xp: f32,
        /// Experience the next level needs.
        pub threshold: f32,
        /// The character level.
        pub level: u16,
        /// Skills made legendary.
        pub legendary: Vec<LegendarySkill, { cap::SKILLS }>,
        /// Since SCHEMA_VERSION 78.
        /// The player whose values these are, by server id (0xff000000 and
        /// up), when the server sends another player's: that player's figure
        /// on the receiving game takes its skills' bases (ADR-094). Absent
        /// from a client and for the receiver's own player.
        pub actor: Option<u32>,
    }
}

wire_struct! {
    /// MsgType 41. Server to client,
    /// reliable: the line a console command the player sent prints in its
    /// console, the game's own wording where it prints one, or why the
    /// server refused it. No validation beyond its capacity: the server
    /// writes it, and the transport refuses it from a client by direction.
    pub struct ConsoleOutput {
        /// `"t": 41`.
        #[serde(default)]
        pub t: MsgT<41>,
        /// The line.
        pub text: String<{ cap::CONSOLE_OUTPUT }>,
        /// The server refused the command.
        pub refused: bool,
    }
}

wire_struct! {
    /// MsgType 46 (the teleport snap).
    /// Server to client, reliable: the actor at `idx` made a jump the server
    /// vouches for (a cast teleport's permitted landing, the arrival after a
    /// move the server made, a permitted console jump), so the game places
    /// its figure at the movement report that follows instead of gliding it
    /// there (the glide covered 0.2 s, and a jump under 1024 units slid on
    /// every other screen). Sent to every other game
    /// that sees the actor, just before that report's relay. Idempotent: a
    /// second one before the report changes nothing. Reason codes:
    /// `E_VAL_RANGE` (the invalid index, `u32::MAX`; 0 is the first actor's).
    pub struct ActorJump {
        /// `"t": 46`.
        #[serde(default)]
        pub t: MsgT<46>,
        /// The actor's index on the wire, as its movement reports carry it;
        /// the server hands indices out from 0.
        pub idx: u32,
    }
}

wire_struct! {
    /// MsgType 47 (ADR-035). Client to
    /// server, reliable (a load then an unload keep their order), R1: the
    /// game reports a cell fully loaded, or gone from its loaded set; the
    /// server's election reads it against its own grid, so a forged report
    /// costs a token and nothing else. Idempotent (it sets a bit). Reason
    /// codes: `E_VAL_RATE` (the burst and the rate of wire-rules
    /// cells::CELL_LOADED_BURST and CELL_LOADED_PER_SECOND), `E_VAL_RANGE`
    /// (a cell of 0).
    pub struct CellLoaded {
        /// `"t": 47`.
        #[serde(default)]
        pub t: MsgT<47>,
        /// The cell's form id in the load order both ends share.
        pub cell: u32,
        /// Loaded (true), or left the loaded set (false).
        pub loaded: bool,
    }
}

wire_struct! {
    /// MsgType 48 (ADR-035): server to one
    /// client, reliable, R0 output: your game hosts `cell` from now, at
    /// `epoch`, one counter per cell that goes up at every grant and is kept
    /// while the cell is unhosted, so a grant or a report from an older
    /// epoch is dropped (a fencing token). Idempotent per (cell, epoch).
    /// With `left_hour`, the first grant after the cell stood unhosted: the
    /// hour its last host left it, which the receiving game hands its engine
    /// as the cell's detach time before the engine's own reset pass; the
    /// engine decides whether the cell is due.
    /// Reason codes: `E_VAL_RANGE` (a cell or an epoch of 0; a left hour of 0,
    /// which the engine reads as no detach time, or of 0xFFFFFFFF, its mark
    /// for a forced reset).
    pub struct HostGrant {
        /// `"t": 48`.
        #[serde(default)]
        pub t: MsgT<48>,
        /// The cell's form id.
        pub cell: u32,
        /// The grant's epoch, 1 at a cell's first grant.
        pub epoch: u32,
        /// Since SCHEMA_VERSION 83.
        /// The Calendar hour (whole game hours of the clock's days passed)
        /// at which the cell's last host left it. Absent at a cell's first
        /// grant, at a hand-off between hosts, and once it has been sent.
        pub left_hour: Option<u32>,
    }
}

wire_struct! {
    /// MsgType 49 (ADR-035): server to one
    /// client, reliable, R0 output: your game stops hosting `cell`; `epoch`
    /// is the grant that ends. Idempotent per (cell, epoch). Reason codes:
    /// `E_VAL_RANGE` (a cell or an epoch of 0).
    pub struct HostRelease {
        /// `"t": 49`.
        #[serde(default)]
        pub t: MsgT<49>,
        /// The cell's form id.
        pub cell: u32,
        /// The epoch of the grant that ends.
        pub epoch: u32,
    }
}

wire_struct! {
    /// One sighted actor: a game-file actor the
    /// host's engine has attached, where the engine has it.
    pub struct ActorSighting {
        /// The actor's own form id, under 0xff000000.
        pub refr_id: u32,
        /// The worldspace, or the interior cell, the engine has it in.
        pub world_or_cell: u32,
        /// Its position there.
        pub pos: Vec3,
        /// Its heading, degrees.
        pub rot: Vec3,
    }
}

wire_struct! {
    /// MsgType 50 (ADR-045; TES3MP's actor list): client to server,
    /// reliable, R1. A
    /// game hosting a cell names the game-file actors its engine has that the
    /// server holds no record of (a village's residents are placed in their
    /// houses and walked outside by their schedules, so their placement is not
    /// where they stand). The server takes an entry only from the host of the
    /// cell of the sighted position, loads the record on demand and places it
    /// there; its CreateActor and hosted word follow. Every 2 s while any
    /// remain. Reason codes: `E_VAL_RANGE` (a form id of 0 or at or above
    /// 0xff000000, a world or cell of 0), `E_VAL_WORLD` (a position outside
    /// the world's bounds), `E_VAL_FINITE`.
    pub struct ActorSightings {
        /// `"t": 50`.
        #[serde(default)]
        pub t: MsgT<50>,
        /// The sightings, at most [`cap::ACTOR_SIGHTINGS`].
        pub sightings: Vec<ActorSighting, { cap::ACTOR_SIGHTINGS }>,
    }
}

wire_struct! {
    /// One inventory row of a fate: an item the server's container roll put in
    /// the actor's record
    /// (worn items travel in `worn`), so every engine's copy carries the
    /// record's loot and not its own roll.
    pub struct FateInvRow {
        /// The item's form id, never 0.
        pub base_id: u32,
        /// How many, never 0.
        pub count: u32,
    }
}

wire_struct! {
    /// One placement's fate (ADR-046 decision 1,
    /// ADR-049): the server's roll for a game-file actor, or for a placed
    /// leveled item (a REFR whose placement names a leveled item list, XLIB,
    /// every roll of which gives one item), for every engine to take instead
    /// of its own. A game tells the two apart by the reference (an Actor or
    /// not) and the base's form type; an item's entry carries no worn items
    /// and no inventory rows.
    pub struct ActorFateEntry {
        /// The placement's form id: a game-file placement under 0xff000000,
        /// or a server-made NPC's id from 0xff000000 up (ADR-050 decision 3,
        /// fated through the same roll before its create word).
        pub refr_id: u32,
        /// The NPC_ the roll chose: the template chain's leaf for a leveled
        /// template, the placed base when nothing is leveled, 0 when the roll
        /// chose none (the placement stays empty). For a placed leveled
        /// item, the item the server's roll of its list chose.
        pub base_id: u32,
        /// The level the roll used (0: rolled before ADR-049's rule); for a
        /// placed leveled item the loader's level, which its encounter zone
        /// turned into the roll's.
        pub level: u16,
        /// The worn items the server's outfit roll chose, by form id; empty
        /// for a placed leveled item.
        pub worn: Vec<u32, { cap::FATE_WORN }>,
        /// The record's inventory rows apart from the worn items (the
        /// server's own container roll), at most
        /// [`cap::FATE_INV`]; empty for a placed leveled item.
        pub inv: Vec<FateInvRow, { cap::FATE_INV }>,
    }
}

wire_struct! {
    /// MsgType 51 (ADR-049): server to
    /// client, reliable, R0. The fates of the game-file actors and the placed
    /// leveled items in the cells a player's engine is about to attach (the
    /// ring around its square, two squares out), sent once per square per
    /// player ahead of the engine's own roll at the reference's load, and
    /// again at a respawn or, for a placed leveled item, at its cell's reset.
    /// The client pins the engine's roll from it; a fate arriving after the
    /// engine rolled goes through the engine's own re-roll, or for an item
    /// the swap of the reference's base to the named item. Reason codes: `E_VAL_RANGE` (a
    /// placement id of 0 or at or above 0xff000000, a worn id of 0, an
    /// inventory row with a base id or count of 0).
    pub struct ActorFate {
        /// `"t": 51`.
        #[serde(default)]
        pub t: MsgT<51>,
        /// The fates, at most [`cap::ACTOR_FATES`].
        pub fates: Vec<ActorFateEntry, { cap::ACTOR_FATES }>,
    }
}

wire_struct! {
    /// MsgType 52 (ADR-048's B): client to
    /// server, reliable, once per death. The host of a game-file actor, or
    /// of a server-made one (0xff000000 up),
    /// reports a death its engine played that the server has no number for:
    /// the actor, the host's reading of the cause, the killer when an actor
    /// (cause 4, or the one a script named for cause 3), the point. Causes
    /// 0, 1, 2 and 4 are R1: the server accepts them only when it can check
    /// the cause by its own evidence (a fall by the record's height history,
    /// a hazard by an activation it saw near the point, an NPC's hit by a
    /// recent hit it numbered) and refuses and logs the rest; cause 3, a
    /// host-run script's kill, is R2 since ADR-062 decision 2: the host's
    /// word, recorded. A host's reports are capped. Reason codes:
    /// `E_VAL_RANGE` (an actor id of 0, a cause above 4),
    /// `E_VAL_OUT_OF_WORLD`, `E_VAL_NONFINITE`, `E_VAL_RATE`.
    pub struct ActorDeath {
        /// `"t": 52`.
        #[serde(default)]
        pub t: MsgT<52>,
        /// The dead actor's own form id, under 0xff000000.
        pub refr_id: u32,
        /// The host's reading of the cause: 0 unknown, 1 fall, 2 hazard,
        /// 3 a script's kill (R2, the host's word), 4 an actor's hit (the
        /// killer named).
        pub cause: u8,
        /// The killer's form id when the cause is an actor's hit, or the
        /// one a script's Kill named, else 0.
        pub killer: u32,
        /// Where the body fell.
        pub pos: Vec3,
    }
}

wire_struct! {
    /// MsgType 53 (ADR-050 decision 1):
    /// client to server, unreliable except three samples sent reliable (the
    /// first for an actor after a grant, the keyframe; a stand-up, finding
    /// 54; the alive-to-dead flip, the host's dead-sample stamp on the
    /// server), at most once per 500 ms per hosted
    /// actor and only on a change, R2 bounded by the server's numbers. The
    /// state of an actor the sender's game simulates (cell-host's host of the
    /// actor's cell) as its engine has it: the three percentages, its combat
    /// target as the server knows it and the package its last package event
    /// named. Absolute: a lost one is replaced by the next, the newest wins.
    /// No epoch: the server's host table already refuses a sender that is
    /// not the actor's host, and a client cannot name a persistent
    /// reference's cell (the verb doc's Q1, revised at the build). A report
    /// that carries `effects` goes reliable, and the server relays it
    /// reliable (Ownership). Reason codes:
    /// `E_VAL_NONFINITE` (a percentage that is not a number), `E_VAL_RANGE`
    /// (a percentage outside 0 to 1, an idx of u32::MAX, an effect id of 0
    /// or of 0xff000000 and up, effect ids out of ascending order or
    /// repeated), `E_VAL_RATE` (the budget).
    pub struct HostedActorState {
        /// `"t": 53`.
        #[serde(default)]
        pub t: MsgT<53>,
        /// The actor as the server indexes it; the sender's own is refused
        /// there (a player's values go as ChangeValues).
        pub idx: u32,
        /// Health, 0 to 1, as the host's engine has it (0 for a dead actor).
        pub health: f32,
        /// Magicka, 0 to 1.
        pub magicka: f32,
        /// Stamina, 0 to 1.
        pub stamina: f32,
        /// The combat target's form id as the server knows it, 0 for none.
        pub combat_target: u32,
        /// The running package's form id, the last package event's, 0 for
        /// none.
        pub package: u32,
        /// Slice 5 (the gaze): the head-track target's form id as the server
        /// knows it, the engine's highest set slot; 0 for none.
        pub gaze_target: u32,
        /// The engine's HEAD_TRACK_TYPE of that slot (0 default, 1 action, 2
        /// script, 3 combat, 4 dialogue, 5 procedure; CommonLibSSE-NG
        /// HighProcessData.h:80-94), 0 when no slot is set; below 6.
        pub gaze_slot: u8,
        /// The engine's EmotionType (0 neutral, 1 anger, 2 disgust, 3 fear, 4
        /// sad, 5 happy, 6 surprise, 7 puzzled; TESTopicInfo.h:75-85); at
        /// most 7.
        pub emotion_type: u8,
        /// The emotion's strength, 0 to 100.
        pub emotion_value: u8,
        /// Since SCHEMA_VERSION 54. The running effects whose
        /// look the host's engine draws on the actor and keeps (ADR-073
        /// decision 1, ADR-063):
        /// the base effect (MGEF) of each active
        /// effect in the actor's MagicTarget list that is neither inactive
        /// (its conditions false) nor dispelled, has a hit shader or a hit
        /// effect art, and is a constant effect or flagged FX Persist; each
        /// a form in the load order both ends share, ascending, once, at
        /// most cap::MAGIC_EFFECTS. Present on the first report after a
        /// grant that has the engine's read and whenever the set changed
        /// since the sender's last report, absent otherwise (the record
        /// keeps the last set). The server
        /// records it on the actor (R2, unvalidated beyond this shape) and
        /// relays it to the actor's other listeners and to a later
        /// subscriber, whose seats play each effect's hit shader and hit
        /// effect art on their puppet of the actor.
        pub effects: Option<Vec<u32, { cap::MAGIC_EFFECTS }>>,
        /// Since SCHEMA_VERSION 71.
        /// The actor's detection of each player whose figure the host's
        /// engine holds a level of (Actor::RequestDetectionLevel,
        /// CommonLibSSE-NG include/RE/A/Actor.h:619; another player's figure
        /// counts as the player in the host's CalculateDetection), ascending
        /// by player, each once, at most cap::PLAYERS_DETECTED. Present when
        /// a player's entry came or went, or a level crossed into or out of
        /// sight (above 0) or moved by ten since the sender's last report,
        /// absent otherwise (the receiver keeps the last). Absolute, so safe
        /// to receive twice. The server relays it to the actor's other
        /// listeners, reliable, and records nothing (R2: the host's engine
        /// computes it, unvalidated beyond this shape); a guest's engine
        /// answers its puppet's detection of its own player with its entry,
        /// so a theft in that actor's view finds a witness in the guest's own
        /// StealAlarm.
        pub detects: Option<Vec<PlayerDetection, { cap::PLAYERS_DETECTED }>>,
        /// Since SCHEMA_VERSION 77.
        /// The actor's sit state on the sender's engine (SIT_SLEEP_STATE,
        /// CommonLibSSE-NG include/RE/A/ActorState.h:65; Papyrus
        /// GetSitState), 0 to 8: 4 (kWantToStand) and 8 (kWantToWake) a
        /// furniture exit under way. Present on every report of a sender
        /// that reads it; a change sends a report, reliable, and an
        /// ActionActivate on a hosted actor (a furniture exit's) has the
        /// next update send one; absent from an older sender. Absolute, so
        /// safe to receive twice. The server
        /// takes the simulator's (R2): a claim that would move an actor
        /// leaving its furniture waits for its stand (ADR-063, wire-rules
        /// cells::EXIT_HOLD_MS). Not relayed.
        pub sit_state: Option<u8>,
        /// Since SCHEMA_VERSION 88.
        /// The furniture the actor occupies on the sender's engine: the
        /// reference's form id (AIProcess::GetOccupiedFurniture,
        /// CommonLibSSE-NG include/RE/A/AIProcess.h:170), a game file's
        /// (below 0xff000000), 0 for none. Present on every report of a
        /// sender that reads it, with `furniture_marker`; absent from an
        /// older sender. Absolute, so safe to receive twice. The server
        /// records the simulator's (R2) and relays a change reliable: a
        /// puppet whose lean or seat the relay played holds no furniture on
        /// its own engine, and its game stores this one, so the engine's
        /// furniture exit runs when that game takes the actor (ADR-063).
        pub furniture: Option<u32>,
        /// Since SCHEMA_VERSION 88.
        /// The furniture marker the actor uses
        /// (MiddleHighProcessData::currentFurnitureMarkerID,
        /// include/RE/M/MiddleHighProcessData.h:213): 0 to 23 or 28
        /// (TESFurniture::ActiveMarker kSit0 to kSit23 and kSit28,
        /// include/RE/T/TESFurniture.h:17-47), u32::MAX with no furniture.
        /// Present with `furniture` alone.
        pub furniture_marker: Option<u32>,
    }
}

wire_struct! {
    /// One player's detection by a hosted actor, as HostedActorState
    /// carries it.
    pub struct PlayerDetection {
        /// The player's actor as the server knows it, 0xff000000 and up.
        pub player: u32,
        /// The level the host's engine holds of that player's figure: -1000
        /// for none (the engine's level for a detector with no state), seen
        /// above 0; -1000 to 1000.
        pub level: i32,
    }
}

wire_struct! {
    /// MsgType 54 (the voice slice, ADR-050):
    /// a spoken line begins on an actor the sender's game simulates. Client
    /// to server, unreliable (a lost line is a lost line, TES3MP's shape),
    /// R2: the server gates the host and relays the bytes to the actor's
    /// other listeners, which make their puppet say the same info through
    /// the engine's own say. Since SCHEMA_VERSION 92 (ADR-063) a line may be
    /// spoken by a reference that is no actor (`speaker`, `idx` then
    /// u32::MAX): a marker a scene's alias forces, which the engine of the
    /// reference's cell's host voices through its say for a non-actor
    /// speaker. Since SCHEMA_VERSION 96 (ADR-063) a reference made in play,
    /// whose form id names nothing on another game, is named by its place
    /// instead (`cell` and `pos`, `idx` then u32::MAX). Reason codes:
    /// `E_VAL_RANGE` (an idx of u32::MAX with neither a speaker nor a
    /// place, a speaker or a place beside an actor's idx, a speaker beside a
    /// place, a cell without a position or a position without a cell, a
    /// speaker or a cell of 0 or of 0xff000000 and up, a topic or info of
    /// 0), `E_VAL_NONFINITE` (a position that is not a number),
    /// `E_VAL_OUT_OF_WORLD` (a position past the world's bounds),
    /// `E_VAL_RATE` (the budget); the server logs `E_SPEECH_SPEAKER` and
    /// `E_SPEECH_HOST` by name.
    pub struct ActorSpeech {
        /// `"t": 54`.
        #[serde(default)]
        pub t: MsgT<54>,
        /// The speaking actor as the server indexes it; the sender's own is
        /// refused there.
        pub idx: u32,
        /// The topic's form id (the info's parent).
        pub topic: u32,
        /// The topic info's form id: the line itself.
        pub info: u32,
        /// Since SCHEMA_VERSION 92 (ADR-063): a line a reference that is no
        /// actor speaks, that reference by its form id, a load-order form (1
        /// to 0xfeffffff), with `idx` u32::MAX; absent on an actor's line. The
        /// server takes it from the host of the reference's cell alone (R1),
        /// placing the reference by the one it holds or by its record (an
        /// actor, or a speaker it cannot place, `E_SPEECH_SPEAKER`; another
        /// sender `E_SPEECH_HOST`), and relays it as its own ActorSpeech, the
        /// same shape, to every other game that has that cell loaded, which
        /// says the topic on its own copy of the reference. Nothing is
        /// recorded; a line received twice is said twice.
        pub speaker: Option<u32>,
        /// Since SCHEMA_VERSION 96 (ADR-063): a line a reference made in
        /// play speaks (an XMarker a quest's alias creates), whose form id is
        /// its own game's and names nothing on another game: the cell the
        /// reference stands in, a load-order form (1 to 0xfeffffff), with
        /// `pos`, `idx` u32::MAX and no `speaker`. The server takes it from
        /// that cell's host alone (R1; another sender `E_SPEECH_HOST`) and
        /// relays it as its own ActorSpeech, the same shape, to every other
        /// game that has the cell loaded, which places a marker at `pos`,
        /// says the topic on it and deletes it when the line's scope ends.
        /// Nothing is recorded; a line received twice is said twice, on two
        /// markers.
        pub cell: Option<u32>,
        /// Since SCHEMA_VERSION 96 (ADR-063): beside `cell` alone, the
        /// position the reference made in play stands at in that cell, its
        /// game's engine units, finite and within the world's bounds.
        pub pos: Option<Vec3>,
    }
}

wire_struct! {
    /// MsgType 55 (ADR-050 decision 2, deaths
    /// by the engine): the server's number for a hit on an NPC some game
    /// hosts, sent to that host as a CAUSE instead of absolute values, so the
    /// host's engine applies it through its own damage entry (a reaction, a
    /// killer, its own death at zero). Server to client, reliable, R0 output:
    /// `health` is the resulting percentage (absolute, never a delta: the
    /// hold rule keeps the record below the engine for 10 s after a hit, and
    /// a delta would double on a hit the host also reports), `attacker` the
    /// aggressor's form id (0 for none), `kill_move` whether the server's
    /// number killed through a headshot or a scripted kill. Reason codes:
    /// `E_VAL_NONFINITE` (a health that is not a number), `E_VAL_RANGE` (a
    /// health outside 0 to 1, an idx of u32::MAX).
    pub struct DamageCause {
        /// `"t": 55`.
        #[serde(default)]
        pub t: MsgT<55>,
        /// The victim as the server indexes it.
        pub idx: u32,
        /// The aggressor's form id, 0 for none.
        pub attacker: u32,
        /// The resulting health, 0 to 1.
        pub health: f32,
        /// Whether the number killed through a headshot or a scripted kill.
        pub kill_move: bool,
    }
}

/// An ActorClaim's purpose (ADR-073 decision 6, SCHEMA_VERSION 47): a
/// dialogue (ADR-052), also when `purpose` is absent.
pub const CLAIM_TALK: u8 = 0;
/// An ActorClaim's purpose: a quest's lead, the quest's own package (its
/// QNAM) running on an actor that fills one of the quest's aliases.
pub const CLAIM_LEAD: u8 = 1;
/// An ActorClaim's purpose: a scene the sender's seat started (the stage's
/// cause seat for a scene a fragment starts).
pub const CLAIM_SCENE: u8 = 2;
/// An ActorClaim's purpose: a force-greet, the engine's own ForceGreet
/// package on the actor walking up to the claimant's player and opening the
/// dialogue there.
pub const CLAIM_FORCE_GREET: u8 = 3;
/// An ActorClaim's purpose: a crime's witness, an actor this game holds a
/// copy of that the crime of this game's player was handed to (its process's
/// crime to react to), to react on the claimant's game against its own
/// player; or an actor whose host's engine fights this game's player (the
/// fight's target owns the fight, ADR-063), to fight on the claimant's game,
/// whose engine alone runs its player's yield.
pub const CLAIM_CRIME: u8 = 4;
/// A lead's release `why` (SCHEMA_VERSION 49): the package
/// the sender's engine started on the actor is not one of the lead's quest's
/// own (its QNAM another quest, or none).
pub const CLAIM_WHY_PACKAGE: u8 = 1;
/// A lead's release `why`: the actor is no longer loaded in the
/// sender's game.
pub const CLAIM_WHY_UNLOADED: u8 = 2;

wire_struct! {
    /// MsgType 56 (ADR-052): a player asks
    /// for an NPC some other player's game simulates, for a dialogue (`claim`
    /// true), or gives it back (`claim` false). Client to server, reliable,
    /// R0: the server grants when the claimant stands in the actor's cell
    /// within activation reach and the actor is an NPC, alive, not in combat
    /// and unclaimed; the word (isHostedByOther) then names the claimant as
    /// the simulator for the claim's lease. Reason codes: `E_VAL_RANGE` (an
    /// idx of u32::MAX), `E_VAL_RATE` (the budget).
    ///
    /// Since SCHEMA_VERSION 47 (ADR-073 decision 6, step 5a) a claim or
    /// a release names its purpose: absent or [`CLAIM_TALK`] the dialogue as
    /// before; [`CLAIM_LEAD`] with `quest` and `package`, the game running
    /// the quest's own package on the actor (the server reads the package's
    /// QNAM and finds the alias the actor fills itself; a lead has no lease
    /// and no reach, and ends at the quest's stop, its alias's refill, the
    /// actor's death or its release); [`CLAIM_SCENE`] with `quest` and
    /// `scene`, a scene the sender's seat started (the server reads the
    /// scene's own PNAM and its actor aliases; it ends at its release or the
    /// quest's stop). A claim of any purpose outlives a grant into its cell,
    /// and another player's claim of any purpose holds the actor. A lead's
    /// release may say `why`: absent or 0 a release,
    /// [`CLAIM_WHY_PACKAGE`] or [`CLAIM_WHY_UNLOADED`] the sender's game no
    /// longer running the actor, its own report (R2), which the server
    /// records as the lead's end. Since SCHEMA_VERSION 76
    /// [`CLAIM_FORCE_GREET`] with `package`: the actor's ForceGreet package,
    /// as its host's engine reports it running (HostedActorState's
    /// `package`), to run on the claimant's game for its own player; the
    /// server grants it with a talk's gates but the reach, the package having
    /// to be the one its host reports. Since SCHEMA_VERSION 84
    /// [`CLAIM_CRIME`] with no form: a crime's witness, a copy on the
    /// claimant's game holding the crime of the claimant's player to react
    /// to, to react on the claimant's game; the server grants it when the
    /// actor's host last reported a level above 0 of the claimant in its
    /// HostedActorState `detects`, in the claimant's cell or world, and
    /// holds it as a talk. The same purpose asks for an actor whose host's
    /// last HostedActorState `combatTarget` is the claimant's player (ADR-063:
    /// the fight's target owns the fight); the server then takes it from
    /// another player's claim that holds it as a crime's witness alone, and
    /// holds it as any other. Reason codes besides: `E_VAL_RANGE` (a
    /// purpose above 4; a lead without its quest or package, or with a
    /// scene; a scene without its quest or scene, or with a package; a
    /// force-greet without its package, or with a quest or a scene; a talk
    /// or a crime's witness with any of the three; any of them 0 or at or
    /// above 0xff000000; a `why` above 2, or on a claim, a talk, a scene, a
    /// force-greet or a crime's witness).
    pub struct ActorClaim {
        /// `"t": 56`.
        #[serde(default)]
        pub t: MsgT<56>,
        /// The actor as the server indexes it.
        pub idx: u32,
        /// True asks for the actor, false releases it.
        pub claim: bool,
        /// Since SCHEMA_VERSION 47: [`CLAIM_TALK`], [`CLAIM_LEAD`] or
        /// [`CLAIM_SCENE`], since 76 [`CLAIM_FORCE_GREET`] and since 84
        /// [`CLAIM_CRIME`]; absent means a talk.
        pub purpose: Option<u8>,
        /// Since SCHEMA_VERSION 47: a lead's or a scene's QUST, its form id in
        /// the load order both ends share.
        pub quest: Option<u32>,
        /// Since SCHEMA_VERSION 47: a lead's PACK, the package the sender's
        /// engine runs on the actor (TESPackage's ownerQuest the quest); since
        /// 76 a force-greet's, the package the actor's host reports.
        pub package: Option<u32>,
        /// Since SCHEMA_VERSION 47: a scene's SCEN.
        pub scene: Option<u32>,
        /// Since SCHEMA_VERSION 49, a lead's release only: why
        /// the sender's game stopped running the actor,
        /// [`CLAIM_WHY_PACKAGE`] or [`CLAIM_WHY_UNLOADED`]; absent or 0 a
        /// release.
        pub why: Option<u8>,
    }
}

wire_struct! {
    /// One rigid body's pose in a prop's sample (ADR-071 decision 6,
    /// physics rung 2's PropTransform v2): a part of a body of several, a
    /// world object's hinged part or a dead actor's bone
    /// (rung 5), absolute in the world's frame.
    pub struct PropBone {
        /// Position, engine units.
        pub pos: Vec3,
        /// Orientation, a unit quaternion as Havok keeps one, [x, y, z, w]
        /// (CommonLibSSE-NG H/hkQuaternion.h:10, one hkVector4, whose four
        /// lanes run x, y, z, w, H/hkVector4.h:20).
        pub quat: [f32; 4],
    }
}

wire_struct! {
    /// MsgType 58 (ADR-058 decision 2;
    /// ADR-071 decision 6, physics rung 2's v2): where a physics prop (a
    /// kicked basket, a dropped sword) is and how it moves, from the one seat
    /// that simulates it, under the owner epoch that seat holds and a
    /// sequence within it. Client to server, unreliable, at most once per prop
    /// per 100 ms while the body moves, at least every 500 ms while it is
    /// awake or held (the heartbeat, ADR-071) and once more
    /// when its island deactivates (`asleep` true, reliable; a held body
    /// never rests on the wire), R2: the simulator's Havok computes, the
    /// server records the transform and the flag on the reference's record.
    /// Server to client, the same bytes relayed to the prop's other listeners
    /// (unreliable while awake, reliable at sleep), which follow it on a
    /// Keyframed body; and the server's record answer, the same message at
    /// `seq` 0, to a seat whose sample it refused (the record's transform at
    /// the prop's epoch, `t_ms` 0, no velocity, `asleep` while no live row
    /// moves the prop, `held` as the row's grab), which a client never sends.
    /// Whose samples are taken is the server's rule (wire-rules `props`: by
    /// the epoch first, then the prop's owner, the cell's host by default;
    /// every rest returns it to the host with a word). Safe to receive twice:
    /// a repeated sample is Late and dropped. Reason codes: `E_VAL_RANGE` (a
    /// refr of 0, `seq` 0 from a client, an angle past a turn, a velocity
    /// past its bound, `asleep` and `held` together, a bone more than 512
    /// units from `pos` or a quaternion more than 1% off unit length),
    /// `E_VAL_NONFINITE`, `E_VAL_OUT_OF_WORLD` (the position or a bone's),
    /// `E_VAL_RATE` (the budget, client to server).
    pub struct PropTransform {
        /// `"t": 58`.
        #[serde(default)]
        pub t: MsgT<58>,
        /// The prop's reference form id (a game-file placement or a server-made
        /// drop above 0xff000000); never 0.
        pub refr: u32,
        /// The owner epoch of the word the sender holds (ADR-066 decision 3):
        /// 0 for the host's sample of a prop that never had a word.
        pub epoch: u32,
        /// The sender's sample number within (refr, epoch), from 1, wrapping
        /// 65535 to 1; 0 is the server's record answer.
        pub seq: u16,
        /// The owner's own clock at the read, ms since its client started (a
        /// session clock, so it never wraps inside 49 days); 0 in the record
        /// answer.
        pub t_ms: u32,
        /// Position, engine units: where the body is drawn.
        pub pos: Vec3,
        /// Rotation, Euler degrees, the reference's convention as the record
        /// keeps it; each within one turn.
        pub rot: Vec3,
        /// Linear velocity, engine units a second, in the world's frame.
        pub lin: Vec3,
        /// Angular velocity, radians a second, in the world's frame (Havok's
        /// own, unscaled).
        pub ang: Vec3,
        /// The body came to rest at this transform (its island left Havok's
        /// active list): the record's final sample, relayed reliable.
        pub asleep: bool,
        /// The sender's engine holds the body (Game.getPlayerGrabbedRef names
        /// it); never with `asleep`.
        pub held: bool,
        /// The poses of a body of several parts; empty for an item, whose
        /// row takes none (E_PROP_KIND). A world body's parts in its seat's
        /// walk order since physics rung 4, relayed and never
        /// recorded; a dead actor's bones at rung 5.
        pub bones: Vec<PropBone, { cap::PROP_BONES }>,
    }
}

wire_struct! {
    /// MsgType 59 (ADR-058 decision 1;
    /// A2 and A3 of ADR-071 decision 2; physics rung 2's v2, ADR-071 decision
    /// 6): a player's game touched props it does not simulate, the engine
    /// that moved them claiming them (its capsule, its hand, its drop, an
    /// impulse whose cause it owns; island contact with a body it moved is a
    /// later rung's), one to sixteen in one message (an impact's bodies, rung
    /// 3), each judged alone with an outcome of its own. Client to server,
    /// reliable, R0: the server arbitrates. A prop at rest or stalled is the
    /// newest toucher's (one epoch per prop) and every listener hears the
    /// word (`PropOwner`); a prop another seat streams awake is refused to a
    /// contact, a drop or an impulse (E_PROP_MOVING), a grab takes it; a held
    /// prop refuses everything (E_PROP_HELD); a claimant the server never
    /// sent the prop, or told it is gone, is refused (E_PROP_UNSEEN), and so
    /// is one whose game unloaded the prop's cell and has not loaded or
    /// reached it since (E_PROP_AWAY); a refused claimant hears the current
    /// word. A grab ends the claimant's hold of any other prop (the engine
    /// holds one grabbed object per player). A trigger the presser rule covers
    /// is claimed the same way when the claimant's own player enters it
    /// (touch 4, ADR-063's toucher): it is the claimant's while any body
    /// stands in it, another player's claim is refused meanwhile
    /// (E_PROP_HELD), and its game's word that it emptied (touch 5) returns
    /// it to the cell's host with the word. The claimant's cell and distance
    /// are no gate. Safe to receive twice: a repeated claim on a row it
    /// granted is Same. Reason codes: `E_VAL_RANGE` (no reference, a refr of
    /// 0, a reference named twice, a touch above 5, a trigger touch naming
    /// other than one reference), `E_VAL_RATE` (the budget, one token a
    /// message).
    pub struct PropClaim {
        /// `"t": 59`.
        #[serde(default)]
        pub t: MsgT<59>,
        /// The props' reference form ids, one to sixteen, none 0, each once.
        pub refrs: Vec<u32, { cap::PROP_CLAIM_REFRS }>,
        /// How they were touched: 0 a contact of the character controller, 1
        /// a grab (sent while the claimant's engine holds the body), 2 a drop
        /// (an item dropped, or a hold let go), 3 a shout's or spell's
        /// impulse, or a trap's world body its seat's own script set moving,
        /// 4 a trigger the claimant's own player entered, 5 that trigger
        /// emptied on the claimant's game (4 and 5 name one reference); at
        /// most 5.
        pub touch: u8,
    }
}

wire_struct! {
    /// MsgType 60 (ADR-058 decision 1;
    /// A1 to A7 of ADR-071 decision 2): who simulates a prop from now, to
    /// every listener of the prop at each owner change: a grant; the return
    /// to the cell's host at any owner's own asleep sample, the host's and a
    /// holder's included; a rest past the step budget, clamped (physics
    /// rung 2); the host's own wake of a resting prop, the word naming the
    /// host by id; a departure; its simulator's unload of the prop's cell.
    /// To one seat alone as the answer to its refused claim or sample (the
    /// current owner and epoch; a sample's answer then the record, a
    /// `PropTransform` at seq 0), and to a late listener after the
    /// prop's create word. Ownership changes by this word alone: no seat
    /// infers it from a timer, and the server runs none. Server to client,
    /// reliable, R0 output: the named seat simulates (its body Dynamic, the
    /// others' on the stream); player 0 names the host of the cell the
    /// prop's record stands in, whoever that is when the word is read; a word
    /// with an epoch below one already applied is dropped and an equal one
    /// replaces (a fencing token, one counter per prop: the answer repeats
    /// the standing word, so a seat that applied it wrongly heals). Reason
    /// codes: `E_VAL_RANGE` (a refr of 0).
    pub struct PropOwner {
        /// `"t": 60`.
        #[serde(default)]
        pub t: MsgT<60>,
        /// The prop's reference form id; never 0.
        pub refr: u32,
        /// The simulating player's actor form id; 0 for the cell's host by
        /// default (a return at rest, a departure, an unload).
        pub player: u32,
        /// The prop's owner epoch, up at every word (a grant, a return, the
        /// host's wake).
        pub epoch: u32,
    }
}

wire_struct! {
    /// MsgType 61 (ADR-057 shape
    /// A): the server asks the caster's game where its engine stands the
    /// objects a listed spell's script placed. Server to client, reliable, to
    /// the caster alone at its accepted cast (wire-rules placements): the
    /// set's id, the bases to find (the server's form ids, the load order
    /// both ends share) and the window in milliseconds within which the
    /// reports are taken. The caster's game answers one `PlacedReport` per
    /// base once the reference has settled. Reason codes: `E_VAL_RANGE` (no
    /// base, a base of 0, a window of 0 or over ten seconds).
    pub struct PlacedRequest {
        /// `"t": 61`.
        #[serde(default)]
        pub t: MsgT<61>,
        /// The set's id, which the reports name.
        pub set: u64,
        /// The bases to find, each a form id; one to eight, none 0.
        pub bases: Vec<u32, { cap::PLACED_BASES }>,
        /// How long from the cast the reports are taken, milliseconds; 1 to
        /// 10,000.
        pub window_ms: u32,
    }
}

wire_struct! {
    /// MsgType 62 (ADR-057 shape
    /// A): where the caster's engine stands one base of a requested
    /// set. Client to server, reliable, once per base per set, R1: the
    /// caster's game computes (the script's placement), the server validates
    /// (the set its own request to this caster and still open, the base one
    /// the set asked for and not yet reported, the pose a number 150 to 260
    /// units from where the caster stood at the cast on the ground plane and
    /// within 256 of its height; wire-rules placements) and places its copy
    /// there for every other seat. Reason codes: `E_VAL_RANGE` (a base of
    /// 0), `E_VAL_NONFINITE`, `E_VAL_OUT_OF_WORLD`, `E_VAL_RATE` (the budget).
    pub struct PlacedReport {
        /// `"t": 62`.
        #[serde(default)]
        pub t: MsgT<62>,
        /// The set named by the request.
        pub set: u64,
        /// The base found, a form id; never 0.
        pub base: u32,
        /// Where it stands, engine units.
        pub pos: Vec3,
        /// Its Z angle, degrees.
        pub yaw: f32,
    }
}

wire_struct! {
    /// A reference's lock, on CreateActor's props and
    /// as the `lock` property's value.
    pub struct LockProp {
        /// The XLOC level byte: 0 or 1 Novice, 25 Apprentice, 50 Adept, 75
        /// Expert, 100 Master, 255 requires its key.
        pub level: u8,
        /// The key's base form id, 0 for none.
        pub key: u32,
        /// Locked now.
        pub locked: bool,
    }
}

/// A LockReport's outcome (ADR-073 decision 12, step 3): the reporting
/// game's engine wrote the reference's lock outside a pick (a script's Lock or
/// SetLockLevel, the owners' door walk at a package's start, an NPC's key or
/// pick at TESObjectDOOR::Activate; every one reaches the engine's lock
/// bookkeeping, which raises TESLockChangedEvent), and `locked` and `level`
/// carry the lock as that engine holds it after the write.
pub const LOCK_ENGINE_WRITE: u8 = 3;

wire_struct! {
    /// MsgType 64: a player's game reports
    /// how its lockpicking attempt on a locked reference ended. Client to
    /// server, reliable, R1: the engine ran the minigame, the server judges
    /// the report (the reference locked and within the activation reach, the
    /// lock's tier open to picks, a Lockpick held, a gap between reports;
    /// wire-rules locks) and writes the unlock or takes the broken picks from
    /// the record. Since ADR-073 step 3 (decision 12) the same message
    /// carries the owner's write, outcome [`LOCK_ENGINE_WRITE`]: the game's
    /// engine changed the lock by itself, and the server records it (R0, the
    /// record of the owner's write) when the reporter owns the reference or
    /// its load door's other side (the cell's host), folds a write equal to
    /// the record, and sends the record back to a reporter that owns neither.
    /// Reason codes: `E_VAL_RANGE` (a refr of 0, an outcome past 3, more than
    /// 8 picks broken; an engine write with picks broken or without its
    /// `locked` and `level`, a pick's outcome with either), `E_VAL_RATE`.
    pub struct LockReport {
        /// `"t": 64`.
        #[serde(default)]
        pub t: MsgT<64>,
        /// The reference's form id; never 0.
        pub refr: u32,
        /// 0 the lock turned, 1 picks broke and the lock stands, 2 the menu
        /// was left with the lock standing, 3 ([`LOCK_ENGINE_WRITE`]) the
        /// engine wrote the lock.
        pub outcome: u8,
        /// Picks broken in this attempt, 0 to 8; 0 for an engine write.
        pub broken: u8,
        /// ADR-073 step 3, an engine write only: the lock stands locked in
        /// the reporting engine after the write.
        pub locked: Option<bool>,
        /// ADR-073 step 3, an engine write only: the lock's level byte in the
        /// reporting engine after the write (the XLOC byte, 255 requires its
        /// key).
        pub level: Option<u8>,
    }
}

wire_struct! {
    /// MsgType 65: the server tells the
    /// player's game that its activation met a lock without the key, so the
    /// game runs the engine's own activation on its locked reference (the
    /// lockpicking menu, or the "requires key" box). Server to client,
    /// reliable, to the activating player alone. Reason codes: `E_VAL_RANGE`
    /// (a refr of 0).
    pub struct LockPrompt {
        /// `"t": 65`.
        #[serde(default)]
        pub t: MsgT<65>,
        /// The reference's form id; never 0.
        pub refr: u32,
    }
}

wire_struct! {
    /// MsgType 66: the server's weather
    /// for the place the player is in. Server to client, reliable, to one
    /// player: at login, when it enters a place and at each change of the
    /// server's pick for its worldspace (wire-rules weather). The game forces
    /// the weather (`transition` false: a cut, as at login) or lets its engine
    /// blend into it (`transition` true, a change the player stood through);
    /// `weather` 0 releases the game's override (an interior, a worldspace
    /// without a pool), so the engine's own sky stands. A game in another
    /// place keeps the word until it gets there. Reason codes: `E_VAL_RANGE`
    /// (a place of 0).
    pub struct SetWeather {
        /// `"t": 66`.
        #[serde(default)]
        pub t: MsgT<66>,
        /// The worldspace, or the interior cell a release is for; never 0.
        pub place: u32,
        /// The WTHR form id; 0 releases the override.
        pub weather: u32,
        /// Blend from the current weather (true) or cut to it (false).
        pub transition: bool,
    }
}

wire_struct! {
    /// MsgType 67: a player's game reports
    /// the perk its Skills menu took. Client to server, reliable, R1: the
    /// server judges the pick by the perk record's own conditions and the
    /// points left (wire-rules perks), writes it to the record and answers
    /// with `PerkState`; a refused pick is undone by that answer. Reason
    /// codes: `E_VAL_RANGE` (a perk of 0), `E_VAL_RATE`.
    pub struct PerkPick {
        /// `"t": 67`.
        #[serde(default)]
        pub t: MsgT<67>,
        /// The perk's form id; never 0.
        pub perk: u32,
    }
}

wire_struct! {
    /// MsgType 68: the server's whole perk
    /// set and the points left for one player: at login, after each pick
    /// (accepted or refused), after a level change and after the console's
    /// AddPerk, RemovePerk or SetLevel. Server to client, reliable. The game
    /// sets its perk points, adds what it lacks and drops a tree perk the set
    /// lacks. Reason codes: `E_VAL_RANGE` (a perk of 0 in the set).
    pub struct PerkState {
        /// `"t": 68`.
        #[serde(default)]
        pub t: MsgT<68>,
        /// The perks held, none 0; at most 512.
        pub perks: Vec<u32, { cap::PERKS }>,
        /// The points left to spend.
        pub points: u16,
        /// Since SCHEMA_VERSION 78.
        /// The player whose perks these are, by server id (0xff000000 and
        /// up), when they are another player's: that player's figure on the
        /// receiving game holds them (ADR-094); `points` is then 0 and not
        /// read. Absent for the receiver's own player. The whole set, so safe
        /// to receive twice.
        pub actor: Option<u32>,
    }
}

wire_struct! {
    /// MsgType 70: a linked activation the
    /// cell's host reported (a pressure plate firing its spike wall, a lever
    /// opening its portcullis: the target's activation parents name the
    /// caster in the game files), told to the cell's other games so each
    /// engine plays it with the caster the host's did. Server to client,
    /// reliable. Reason codes: `E_VAL_RANGE` (a target or caster of 0, an
    /// entry other than 1 or 2).
    ///
    /// Since SCHEMA_VERSION 40: with `entry` it is a trigger
    /// entry ([`Activate`]'s), sent to the cell's host alone, whose engine
    /// sends that event (OnTriggerEnter for [`ENTRY_ENTER`], OnTriggerLeave
    /// for [`ENTRY_LEAVE`]) to the target's scripts with the caster, the
    /// presser, as akActionRef, instead of activating. The host may be
    /// the reporter itself (its gate blanked the
    /// entry before its grant of the cell): `caster` is then the receiver's
    /// own actor id for its own player, which the receiver maps to 0x14; an
    /// enter that came while nobody hosted the cell arrives after the cell's
    /// HostGrant, on the same ordered channel.
    pub struct RelayedActivation {
        /// `"t": 70`.
        #[serde(default)]
        pub t: MsgT<70>,
        /// The activated reference, or the entered trigger; never 0.
        pub target: u32,
        /// The reference that activated it, or the presser; never 0.
        pub caster: u32,
        /// The trigger entry's event, 1 or 2; absent on an activation.
        pub entry: Option<u8>,
        /// Since SCHEMA_VERSION 60: on a player's press of a scripted world
        /// object,
        /// sent to the cell's host alone, the presser's inventory as the
        /// server records it (its one owner's, ADR-063), which the host's
        /// acting scope answers the press's ObjectReference.GetItemCount
        /// on the presser's figure from (the Sanctum keyhole's claw, a
        /// figure carrying no inventory); absent on an entry, on a press by
        /// no player and to every other game.
        pub presser_inventory: Option<Inventory>,
        /// Since SCHEMA_VERSION 69 (the one script channel's events): an
        /// act another seat made on an object the receiver owns, sent to
        /// the object's scripts alone, never the engine's default
        /// processing: [`SCRIPT_EVENT_ACTIVATE`] to
        /// [`SCRIPT_EVENT_ANIMATION`]; absent on an activation and on an
        /// entry.
        pub event: Option<u8>,
        /// The event's form: OnHit's source (a weapon or a spell, absent for
        /// none), OnItemAdded's and OnItemRemoved's base item,
        /// OnMagicEffectApply's effect.
        pub source: Option<u32>,
        /// OnHit's projectile, absent for none.
        pub projectile: Option<u32>,
        /// OnItemAdded's and OnItemRemoved's count, above 0.
        pub count: Option<i32>,
        /// OnHit's flags: [`HIT_POWER`], [`HIT_SNEAK`], [`HIT_BASH`],
        /// [`HIT_BLOCKED`].
        pub flags: Option<u8>,
        /// Since SCHEMA_VERSION 79: OnAnimationEvent's asEventName
        /// ([`SCRIPT_EVENT_ANIMATION`]), the graph event of the caster the
        /// target's script registered for; never empty. Absent on every
        /// other event.
        pub name: Option<String<{ cap::ANIM_EVENT }>>,
    }
}

/// RelayedActivation's `event`: OnActivate alone, the caster as akActionRef.
pub const SCRIPT_EVENT_ACTIVATE: u8 = 1;
/// OnHit: the caster the aggressor.
pub const SCRIPT_EVENT_HIT: u8 = 2;
/// OnItemAdded: the caster the source container.
pub const SCRIPT_EVENT_ITEM_ADDED: u8 = 3;
/// OnItemRemoved: the caster the destination container.
pub const SCRIPT_EVENT_ITEM_REMOVED: u8 = 4;
/// OnMagicEffectApply: the caster the caster.
pub const SCRIPT_EVENT_EFFECT_APPLY: u8 = 5;
/// OnAnimationEvent (SCHEMA_VERSION 79): the caster the akSource whose graph
/// raised the event, a player's figure on the receiver; `name` the event.
pub const SCRIPT_EVENT_ANIMATION: u8 = 6;
/// OnHit's abPowerAttack.
pub const HIT_POWER: u8 = 1;
/// OnHit's abSneakAttack.
pub const HIT_SNEAK: u8 = 2;
/// OnHit's abBashAttack.
pub const HIT_BASH: u8 = 4;
/// OnHit's abHitBlocked.
pub const HIT_BLOCKED: u8 = 8;

wire_struct! {
    /// MsgType 71 (ADR-059 decision 3): a world
    /// object's animation event as the cell's host's engine played it (a
    /// puzzle pillar's Turned01, a lever's FullPull, a portcullis's Open),
    /// reported by the host and told to the cell's other games, whose engines
    /// run no world script; the server records it as the reference's
    /// lastAnimation, so a late joiner replays it from CreateActor. Both
    /// directions, reliable. Reason codes: `E_VAL_RANGE` (a refr of 0, an
    /// empty event), `E_VAL_RATE` (the sender's budget).
    pub struct ObjectAnimation {
        /// `"t": 71`.
        #[serde(default)]
        pub t: MsgT<71>,
        /// The animated reference, a game-file world object; never 0.
        pub refr: u32,
        /// The behavior graph event name; never empty.
        pub event: String<{ cap::ANIM_EVENT }>,
        /// Since SCHEMA_VERSION 79: true on a client's report of an event
        /// its own player's graph raised that `refr`'s script registered
        /// for (Form.RegisterForAnimationEvent on that player, made by the
        /// script's owner for the player and served to its game). The
        /// reporter's game does not run the script: the server sends the
        /// event to the script's owner as RelayedActivation's
        /// [`SCRIPT_EVENT_ANIMATION`], and no copy plays it. Absent on every
        /// other animation, never false, and never sent by the server.
        pub heard: Option<bool>,
    }
}

wire_struct! {
    /// One remap row of a change-form record: the record's body names a form
    /// by a three-byte id of kind 0, an
    /// index into the SENDER's form-id map (a seat-and-session number), so
    /// the row carries where that id sits in the body, the form's full id in
    /// the load order both ends share, and the index the bytes decode to. The
    /// receiver re-encodes the form through its own engine's SetNumericID
    /// (35928) at that offset; the server stores the rows untranslated.
    pub struct ChangeFormRemap {
        /// The byte offset of the three-byte id inside `body`; the three
        /// bytes fit inside it.
        pub offset: u32,
        /// The form the id stands for, as the shared load order numbers it;
        /// never 0, never a load-index-00 or a created (0xff) form, which the
        /// engine encodes as kinds 1 and 2 on every seat and no row remaps.
        pub form_id: u32,
        /// The 22-bit index the three bytes decode to on the sender.
        pub index: u32,
    }
}

wire_struct! {
    /// MsgType 72 (ADR-065 system 1): an
    /// actor's change form as the owner's engine serialized it at the frame's
    /// end (the pack 36081's record: a header byte of type index and size
    /// code, the version 0x4E, two lengths of the code's width, the data).
    /// Client to server, reliable, R2: the cell's host reports the actors it
    /// simulates, the server validates the shape against the decoded body
    /// and records it; ownership and the epoch are the server's handler's
    /// (ActionListener::OnChangeForm, the cells table). Reason codes:
    /// `E_CHANGEFORM_RANGE` (a form id of 0 or a player's, 0xff000000 and
    /// up, or a type past the header's six bits), `E_CHANGEFORM_SIZE` (a hex
    /// body of odd length, past its cap or too short for any header),
    /// `E_CHANGEFORM_HEADER` (a character that is not lowercase hex, the type
    /// byte, the version or the lengths against the decoded body),
    /// `E_CHANGEFORM_HASH` (the FNV-1a 32 of the decoded body against
    /// `fnv1a`), `E_CHANGEFORM_REMAP` (a row outside the decoded body's data,
    /// not decoding to kind 0 and its index, a form no row may remap, an
    /// offset twice), `E_VAL_RATE` (the budget).
    pub struct ChangeForm {
        /// `"t": 72`.
        #[serde(default)]
        pub t: MsgT<72>,
        /// The cell's host epoch the owner holds (HostGrant's); a stale one is
        /// refused by the server (E_CHANGEFORM_EPOCH).
        pub epoch: u32,
        /// The actor's form id in the load order both ends share; never 0,
        /// never a player's.
        pub form_id: u32,
        /// The record's save-type index (0 REFR, 1 ACHR), equal to the header
        /// byte's low six bits.
        pub form_type: u8,
        /// The change flags the owner's engine marked (the header's
        /// changeFlags).
        pub flags: u32,
        /// The form version byte, 0x4E on 1.6.1170.
        pub version: u8,
        /// The whole packed record, header and data, as two lowercase hex
        /// characters a byte (the native's bodyHex, forwarded as is); even
        /// length, at most cap::CHANGE_FORM_BODY_HEX characters; its header's
        /// lengths match its decoded size.
        pub body: String<{ cap::CHANGE_FORM_BODY_HEX }>,
        /// FNV-1a 32 over the decoded record bytes (offset 0x811c9dc5, prime
        /// 0x01000193), the owner's compare baseline once acked.
        pub fnv1a: u32,
        /// The census of kind-0 ids the body names.
        pub remap: Vec<ChangeFormRemap, { cap::CHANGE_FORM_REMAP }>,
    }
}

wire_struct! {
    /// MsgType 73: the server's receipt
    /// of a recorded change form, the hash the owner compares its next
    /// serialization against (equal bytes send nothing, amendment A). Server
    /// to client, reliable, R0. Reason codes: `E_CHANGEFORM_RANGE` (a form
    /// id of 0).
    pub struct ChangeFormAck {
        /// `"t": 73`.
        #[serde(default)]
        pub t: MsgT<73>,
        /// The actor's form id; never 0.
        pub form_id: u32,
        /// The recorded body's FNV-1a 32.
        pub fnv1a: u32,
    }
}

wire_struct! {
    /// MsgType 74: a recorded change
    /// form served to a seat that sees the actor, before the actor's first
    /// frame there: with the CreateActor word, at a cell's load for the
    /// cell's actors with a record, and at once to a seat already listening
    /// when the record arrives. The remap rows are the sender's,
    /// untranslated: the receiver re-encodes them through its own engine.
    /// Server to client, reliable, R0 output. Reason codes: the shape rules
    /// ChangeForm's body and rows obey (`E_CHANGEFORM_RANGE`,
    /// `E_CHANGEFORM_SIZE`, `E_CHANGEFORM_HEADER`, `E_CHANGEFORM_REMAP`); no
    /// hash travels.
    pub struct ChangeFormApply {
        /// `"t": 74`.
        #[serde(default)]
        pub t: MsgT<74>,
        /// The actor's form id; never 0.
        pub form_id: u32,
        /// The record's save-type index.
        pub form_type: u8,
        /// The change flags the record was marked with.
        pub flags: u32,
        /// The form version byte.
        pub version: u8,
        /// The whole packed record as the sender's hex, unchanged; the
        /// receiver computes its hash.
        pub body: String<{ cap::CHANGE_FORM_BODY_HEX }>,
        /// The sender's census rows.
        pub remap: Vec<ChangeFormRemap, { cap::CHANGE_FORM_REMAP }>,
    }
}

wire_struct! {
    /// MsgType 75 (ADR-068, the one seam): a tabled native a script ran
    /// on the engine that owns the call's subject, read at the native
    /// boundary (NativeFunctionBase::Call) from the call's typed frame and
    /// reported as it ran. Client to server, reliable, R2: the server judges
    /// the shape alone (wire-rules natives: the pair an action row of the
    /// table or a state row it keeps as evidence, the arguments the row's
    /// count and kinds, the sender within its budget and the subject's owner
    /// at the epoch) and relays an accepted action to the subject's other
    /// listeners as SpSnippet 30 with the subject's sequence (`seq`), or
    /// keeps an evidence row's call for its subject and relays it to no seat
    /// (ProcessTrapHit's: a trap's hit on an actor the sender simulates, that
    /// actor's death evidence); a
    /// value is never judged (ADR-062's amendment). Reason codes:
    /// `E_VAL_RANGE` (an empty class or function, a subject or an object
    /// argument the server names, 0xff000000 and up, or an object id past 32
    /// bits; since SCHEMA_VERSION 44 `landed` on any call but an
    /// ObjectReference.AddItem on 0x14, a landing's item 0 or 0xff000000 and
    /// up, a negative count or a base twice), `E_VAL_ZERO_DELTA` (a landing's
    /// count of 0), `E_VAL_NONFINITE`; the server's rule logs
    /// `E_SCRIPTCALL_ROW`, `E_SCRIPTCALL_ARGS`, `E_SCRIPTCALL_OWNER` and
    /// `E_SCRIPTCALL_RATE` by name, and on a player's own rows its
    /// player_own codes (`E_SCRIPTCALL_LEVELED` for a leveled AddItem that
    /// carries no `landed`, `E_SCRIPTCALL_ROLL` for a landing its list cannot
    /// roll).
    ///
    /// Since SCHEMA_VERSION 93 (ADR-063) a call a scene's own fragment made
    /// of a row that renders on its game's own player's screen alone (the
    /// table's look column Place: a rumble, an image space, a fade, a
    /// message, the player's controls and camera) names its place, `cell`,
    /// the cell that game's player stands in. A scene runs on its owner's
    /// game alone, so from that cell's host at the epoch the server serves
    /// the call to every other game that has the cell loaded as SpSnippet 30
    /// with that game's own player acting, each running it on its own
    /// player; no sequence, nothing kept. Reason codes besides: `E_VAL_RANGE`
    /// (a cell of 0 or of 0xff000000 and up, a cell beside no cause, on a
    /// reference the sender's game created, or beside a forward, an acting
    /// player, an answer, a frame, a landing or a creation); the server's
    /// rule logs `E_SCRIPTCALL_ROW` (a row that renders on no one player's
    /// screen) and `E_SCRIPTCALL_OWNER` (a place the sender does not host at
    /// the epoch, a cause that is no scene's own fragment). Delivered once on
    /// the reliable channel; a duplicate would play twice.
    pub struct ScriptCall {
        /// `"t": 75`.
        #[serde(default)]
        pub t: MsgT<75>,
        /// The subject's owner epoch the sender holds: the cell's host epoch
        /// of HostGrant for a world object (ADR-066 decision 3); for an
        /// actor its cell's, unread (an actor's owner is its simulator).
        pub epoch: u32,
        /// The call's subject as the sender's engine numbers it: the self of
        /// a method native, the target argument (the first) of a static one;
        /// a form of the load order both ends share, or 0x14 for the
        /// sender's own player. Since SCHEMA_VERSION 55 (ADR-073
        /// decision 13, the spell channel)
        /// an id of 0xff000000 and up is a reference the sender's own game
        /// created, by the sender's local id (a creation's `placed`), which
        /// the server maps to its own copy; the server's own ids are never
        /// sent here.
        pub self_id: u32,
        /// The native's Papyrus class, `ObjectReference`.
        pub cls: String<{ cap::PAPYRUS_NAME }>,
        /// The native's name, `PlayAnimation`.
        #[serde(rename = "fn")]
        pub func: String<{ cap::PAPYRUS_NAME }>,
        /// The call's arguments in the native's order, read by their
        /// declared types (an object as its form id and type name); JSON
        /// null for one the boundary could not read. At most eleven, the
        /// engine's limit for a native (CommonLibSSE-NG
        /// src/RE/N/NativeFunctionBase.cpp:15).
        pub args: Vec<Option<SnippetArg>, { cap::SCRIPT_CALL_ARGS }>,
        /// The calling script's type (the caller frame's owningObjectType),
        /// for the server's log.
        pub caller: String<{ cap::PAPYRUS_NAME }>,
        /// The calling function (the caller frame's owningFunction), for the
        /// server's log.
        pub handler: String<{ cap::PAPYRUS_NAME }>,
        /// The native is latent: a receiver runs its row's non-latent twin.
        pub latent: bool,
        /// Since SCHEMA_VERSION 44: on
        /// an AddItem whose form is a leveled list, on the sender's own
        /// player (`self_id` 0x14) alone, what the engine's roll put in that
        /// player's inventory, read from the container events inside the
        /// call's AddItemFunctor: each base once, its count summed, in
        /// landing order; empty when the roll landed nothing; absent on
        /// every other call. R2, the seat's word: the server records each
        /// landing as a plain grant after checking the base is one the list
        /// can roll. Delivered once on the reliable channel; a duplicate
        /// would grant twice, as a plain own AddItem's would.
        ///
        /// Since SCHEMA_VERSION 90 also on an ObjectReference.Reset of a
        /// container the sender holds (`self_id` the container, a reference of
        /// the shared load order): its whole contents after the engine's own
        /// reset, each base once, its count summed. R2, the holder's engine's
        /// roll: the server records it as the container's contents, stamps
        /// the shared clock's day as its restock day, and takes one such
        /// reset of a container a day.
        pub landed: Option<Vec<ItemDelta, { cap::SCRIPT_CALL_LANDED }>>,
        /// Since SCHEMA_VERSION 55 (ADR-073 decisions 6 and 13, the
        /// spell channel): on an ObjectReference.PlaceAtMe or PlaceActorAtMe
        /// alone, the local id (0xff000000 and up) of the reference the
        /// sender's engine returned, which the sender's later calls name as
        /// their subject or an object argument; absent on every other call
        /// and on a creation whose result the boundary could not read. R2,
        /// the sender's word: the server makes its own copy of a placeable
        /// base for the other seats, naming the sender (placedBy), and maps
        /// the sender's id to it.
        pub placed: Option<u32>,
        /// Since SCHEMA_VERSION 55 (the spell channel): which object
        /// arguments name a reference the sender's own game created, by the
        /// sender's local id, bit `i` for argument `i` (a MoveTo's target, an
        /// EffectShader.Play's object), which the server maps to its own copy
        /// as it maps a created `self_id`; absent for none. An unmarked
        /// object argument of 0xff000000 and up stays what rung 5 made it, a
        /// player's figure by the server's id.
        pub local_args: Option<u16>,
        /// Since SCHEMA_VERSION 68 (the one script channel): true on a call
        /// the sender's engine skipped, for the call's owner to run: a state
        /// row's call on a subject another seat owns (sent to that owner), or
        /// a question, a read only a player's own game can answer, on the
        /// acting player (`self_id` 0x14 with `acting` another player: sent
        /// to that player's game). Absent on every other call, never false.
        /// R2, the sender's word: the server judges the row, the owner and
        /// the cause, never the value.
        pub forward: Option<bool>,
        /// Since SCHEMA_VERSION 68: what started the call (a quest stage, a
        /// conversation line, a scene, a package, an interaction event,
        /// another player's relayed entry or press), so the server delivers
        /// one cause's call once whichever seats report it, and drops a
        /// stage's forward when it relayed that stage to the owner, whose own
        /// run makes the call. Absent when the sender read none.
        pub cause: Option<ScriptCause>,
        /// Since SCHEMA_VERSION 68: the player who acted, by its actor's
        /// server id: the owner runs the call as that player's act, and on a
        /// question 0x14 names that player. Absent for the sender's own
        /// player outside any other player's scope.
        pub acting: Option<u32>,
        /// Since SCHEMA_VERSION 68: a player's game's answer to a question
        /// about its own player (`self_id` 0x14, no `forward`), sent at a
        /// watch's first read, at each change and after each ask; the server
        /// sends it to the seats that asked. Absent on every other call.
        pub answer: Option<SnippetArg>,
        /// Since SCHEMA_VERSION 80: on a call a game reports for a relayed
        /// animation its own copy played, on a world object another seat
        /// owns that the sender's own player pressed (`self_id` the object,
        /// the pair and the arguments the relay's own): the copy's
        /// animation graph state after the play, lowercase hex of the
        /// engine's frame (ScriptState's `graph`). The owner answered that
        /// press at once and its own graph never played it; the server sends
        /// the frame to the owner alone. R2, the sender's word about its own
        /// copy. Absent on every other call, and never beside `forward`,
        /// `cause`, `acting`, `answer`, a landing or a creation's result.
        pub graph: Option<String<{ cap::GRAPH_STATE_HEX }>>,
        /// Since SCHEMA_VERSION 93 (ADR-063): on a call a scene's own
        /// fragment made of a row whose look is the place, beside its
        /// `cause` (a scene's, kind 3), its place: the cell the sender's own
        /// player stands in, a load-order form (1 to 0xfeffffff); the call's
        /// subject the sender's own player (0x14) for a static, a load-order
        /// form for a method on one (an image space modifier, a message).
        /// Never beside `forward`, `acting`, `answer`, `graph`, a landing or
        /// a creation. The server takes it from that cell's host at the epoch
        /// alone (R1) and serves the call to every other game with the cell
        /// loaded.
        pub cell: Option<u32>,
    }
}

/// How long a player's game watches a question about its own player
/// (SpSnippet's `question`), milliseconds: a script polls a look every few
/// seconds (a word wall's every five), and each ask extends the watch.
pub const LOOK_WATCH_MS: u32 = 10_000;

wire_struct! {
    /// What started a script call (ScriptCall's `cause`): its kind, the
    /// form at its root and a number the kind gives, the same on every seat
    /// that runs the same root. Kinds: 1 a quest stage (`form` the quest,
    /// `n` the stage), 2 a conversation line (the topic info), 3 a scene, 4 a
    /// package, 5 an interaction event (the reference whose event it is), 6
    /// another player's relayed entry or press (the trigger or the pressed
    /// reference, `n` the relay's sequence).
    pub struct ScriptCause {
        /// The cause's kind, 1 to 6.
        pub kind: u8,
        /// The form at the cause's root, a load-order form.
        pub form: u32,
        /// The kind's number: a stage, a relay's sequence, else 0.
        pub n: u32,
    }
}

wire_struct! {
    /// An object value's handle in a script record (ADR-068 rung 3):
    /// the VM's 64-bit handle as the owner's read splits it (a (kind, mid,
    /// form id) triple; a plain form's is kind 0, mid 0xFFFF), and the script
    /// type bound at it, which the receiver's FindBoundObject takes.
    pub struct ScriptHandle {
        /// The handle's kind: 0 a form's; 1 and 2 the others the save read
        /// met, which a receiver reads as None.
        pub kind: u8,
        /// The handle's mid.
        pub mid: u16,
        /// The form id: never 0x14 (a seat's own player) nor 0xff000000 and
        /// up (the server's forms), which the owner encodes as None.
        pub form: u32,
        /// The script type bound at the handle; never empty, no NUL (the
        /// receiver's FindBoundObject takes it as a C string).
        #[serde(rename = "type")]
        pub cls: String<{ cap::PAPYRUS_NAME }>,
    }
}

wire_struct! {
    /// One value in a script record (ADR-068 rung 3), an array
    /// variable's element: `k`, the Variable's folded raw type
    /// (CommonLibSSE-NG include/RE/T/TypeInfo.h: 0 None, 1 object, 2 string,
    /// 3 int, 4 float, 5 bool), and the one field that kind carries; an
    /// object with no handle is a typed None.
    pub struct ScriptValue {
        /// The raw type, 0 to 5.
        pub k: u8,
        /// An int's value (k 3).
        pub i: Option<i32>,
        /// A float's value (k 4).
        pub f: Option<f32>,
        /// A bool's value (k 5).
        pub b: Option<bool>,
        /// A string's value (k 2); no NUL (the receiver's BSFixedString reads
        /// a C string).
        pub s: Option<String<{ cap::SCRIPT_STRING }>>,
        /// An object's handle (k 1); none for a typed None.
        pub o: Option<ScriptHandle>,
    }
}

wire_struct! {
    /// One variable of a script in a script record (ADR-068 rung 3),
    /// positional and parent-first (the chain's GetTotalNumVariables):
    /// a value as [`ScriptValue`] carries one, or for `k` 11 to 15 (the typed
    /// array raw types) an array in `a` whose elements are of kind `k - 10`,
    /// `elem` naming an object array's element type (k 11 alone); no `a` is
    /// a None array, and `k` 10, the None array's own kind, carries no `a`
    /// at all. Not recursive: an array holds values, never arrays.
    pub struct ScriptVar {
        /// The raw type, 0 to 5, or 10 to 15 for an array.
        pub k: u8,
        /// An int's value (k 3).
        pub i: Option<i32>,
        /// A float's value (k 4).
        pub f: Option<f32>,
        /// A bool's value (k 5).
        pub b: Option<bool>,
        /// A string's value (k 2); no NUL.
        pub s: Option<String<{ cap::SCRIPT_STRING }>>,
        /// An object's handle (k 1); none for a typed None.
        pub o: Option<ScriptHandle>,
        /// An object array's element type (k 11 alone); no NUL.
        pub elem: Option<String<{ cap::PAPYRUS_NAME }>>,
        /// An array's elements (k 11 to 15), each of kind `k - 10`; none for
        /// a None array, and never on k 10.
        pub a: Option<Vec<ScriptValue, { cap::SCRIPT_ARRAY }>>,
    }
}

wire_struct! {
    /// One script attached to the reference of a script record (ADR-068 rung
    /// 3): its type (the receiver's exact match), its current
    /// state, Object::Save's flags byte (0x01 constructed, 0x02 valid, 0x04
    /// lock held, 0x08 initialized) and every variable its chain declares,
    /// in order.
    pub struct ScriptObjectState {
        /// The script type; never empty, no NUL.
        #[serde(rename = "type")]
        pub cls: String<{ cap::PAPYRUS_NAME }>,
        /// The current state; "" for the empty state; no NUL.
        pub state: String<{ cap::PAPYRUS_NAME }>,
        /// Object::Save's flags byte: constructed and initialized, the lock
        /// not held (a quiescent read).
        pub flags: u8,
        /// The variables, positional and parent-first.
        pub vars: Vec<ScriptVar, { cap::SCRIPT_VARS }>,
    }
}

wire_struct! {
    /// MsgType 76 (ADR-068 rung 3, the script record): the scripts
    /// attached to one reference as its owner's
    /// engine holds them, read at a quiescent point of the object (no running
    /// or waiting stack whose self is it; the platform's
    /// SerializeScriptState). Client to server, reliable, R2: the reference's
    /// owner, the host of its cell, reports a record when its hash moved (at
    /// the end of a stack that touched the object, at its sweep, and at its
    /// release of the cell, at the epoch it released); the server judges the
    /// epoch and the owner (wire-rules script_state) and keeps the last
    /// record beside the reference's change form, stamping the object's
    /// sequence and the reference's last animation event, and serves it as
    /// [`ScriptStateApply`], live only when its `graph` moved (below). Safe
    /// to receive twice: a record replaces the last. Reason codes:
    /// `E_VAL_RANGE` (a form id of 0 or 0xff000000 and up; not 1 to 16
    /// scripts; an empty type; flags
    /// without constructed 0x01 or initialized 0x08, or with the lock 0x04; a
    /// kind outside 0 to 5 and 10 to 15; a payload that does not match its
    /// kind, an element of another kind than its array's `k - 10`, an `elem`
    /// off an object array, elements on the None array, k 10; a handle's kind
    /// past 2, its form 0x14 or 0xff000000 and up, its type empty; a NUL in
    /// any string or name, which the receiver's apply would refuse the whole
    /// record for), `E_VAL_NONFINITE`, `E_VAL_RATE` (the sender's budget);
    /// the server logs `E_SCRIPTSTATE_NO_REF`, `E_SCRIPTSTATE_KIND`,
    /// `E_SCRIPTSTATE_OWNER` and `E_SCRIPTSTATE_EPOCH` by name.
    ///
    /// Graph state (ADR-065
    /// decision 2, ADR-073 decision 10's observe point): `graph`, the
    /// reference's animation graph as the owner's engine saves it for a 3D
    /// unload and a save (cap::GRAPH_STATE's frame, as lowercase hex), read
    /// with the scripts once its last animation settled; absent when the
    /// owner's engine had none to give (no 3D, nothing animated, the
    /// platform without the native). The server keeps the last one given
    /// (a record without it keeps the graph the record it replaces
    /// carried) and, when it moved, serves the record at once to the
    /// reference's other listeners. Reason codes beside the record's:
    /// `E_VAL_RANGE` (hex of odd length or not lowercase, a frame whose size
    /// value is not the engine's width code or does not match the bytes, an
    /// empty data).
    ///
    /// One-time work (ADR-097 decision 2, since SCHEMA_VERSION 94): a
    /// record read at the end of a player's visit, when a stack of that visit
    /// taught that player something it keeps (Game.TeachWord, Actor.AddSpell
    /// or Actor.AddShout on that player), names the player in `made_for` and
    /// carries in `pre` the values the fields the visit changed held when its
    /// walk-up arrived. R2 with a consistency check: the server takes
    /// `made_for` when it names the owner's own player, or a player whose act
    /// on the object it relayed to the owner within the joined scope's
    /// window, and records the record as the world's otherwise. Reason codes
    /// beside the record's: `E_VAL_RANGE` (`made_for` without `pre` or the
    /// other way round, `made_for` below 0xff000000, an image's shape as
    /// [`ScriptImage`] holds it).
    pub struct ScriptState {
        /// `"t": 76`.
        #[serde(default)]
        pub t: MsgT<76>,
        /// The cell's host epoch the owner holds (HostGrant's; at its release
        /// read, the epoch it released).
        pub epoch: u32,
        /// The reference, a game-file placement; never 0, never 0xff000000
        /// and up.
        pub form_id: u32,
        /// The owner's FNV-1a 32 over the record's dump, its compare
        /// baseline; the server keeps it and never recomputes it.
        pub fnv1a: u32,
        /// The scripts attached to the reference, 1 to 16.
        pub scripts: Vec<ScriptObjectState, { cap::SCRIPT_OBJECTS }>,
        /// The reference's animation graph state as the owner's engine saved
        /// it, lowercase hex of the engine's frame; absent when it gave none.
        pub graph: Option<String<{ cap::GRAPH_STATE_HEX }>>,
        /// The player whose visit this record closes, when a stack of that
        /// visit taught that player something it keeps (ADR-097 decision 2):
        /// the player's server id, 0xff000000 and up; absent for a record
        /// that is the world's. Present exactly when `pre` is.
        pub made_for: Option<u32>,
        /// The visit's pre-image: the values the fields the visit changed
        /// held when its walk-up arrived, as the owner's own visit record
        /// read them; present exactly when `made_for` is.
        pub pre: Option<ScriptImage>,
    }
}

wire_struct! {
    /// One behavior graph variable of a world object: the last value
    /// its owner's script set through ObjectReference.SetAnimationVariableInt,
    /// Float or Bool, which the server keeps on the reference with the call's
    /// sequence. `k` takes [`ScriptVar`]'s folded kinds, 3 an int, 4 a float,
    /// 5 a bool, so a typed value has one encoding in the schema, and the one
    /// field that kind names carries the value.
    pub struct GraphVar {
        /// The graph variable's name; never empty, no NUL (the receiver's
        /// BSFixedString reads a C string), each name once per serve.
        pub name: String<{ cap::ANIM_EVENT }>,
        /// The raw type, 3 to 5.
        pub k: u8,
        /// An int's value (k 3).
        pub i: Option<i32>,
        /// A float's value (k 4); finite.
        pub f: Option<f32>,
        /// A bool's value (k 5).
        pub b: Option<bool>,
        /// The object's sequence at the call that set it; never 0.
        pub seq: u32,
    }
}

wire_struct! {
    /// MsgType 77 (ADR-068 rung 3): a reference's script record
    /// served to a seat, to the seat about to host the reference's cell
    /// right ahead of its HostGrant, and to a seat that does not host the
    /// cell right behind the reference's create word (a late joiner, a
    /// restart). Server to client, reliable, R0 output; relayed live only
    /// when an owner's record moved its `graph` (below). `seq` is the object's sequence when the record was taken and `event`
    /// the reference's last animation event then, its view (amendment A),
    /// absent when none had reached it: the receiver applies the scripts and
    /// replays the view where its own sequence for the object differs. Safe
    /// to receive twice. Reason codes: the shape rules ScriptState's scripts
    /// obey (`E_VAL_RANGE`, `E_VAL_NONFINITE`).
    ///
    /// Since SCHEMA_VERSION 40: `graph_vars`, the
    /// reference's behavior graph variables as the server keeps them at the
    /// serve, not stamped at the record's take (a stack whose only act sets
    /// a variable takes no new record), each with its own sequence: the
    /// receiver sets each one whose sequence is above the one it holds for
    /// that name, and again at each 3D load (a variable lives on the 3D's
    /// graph). Absent when none is kept. Reason codes beside the record's:
    /// `E_VAL_RANGE` (a name empty, with a NUL or named twice; a kind
    /// outside 3 to 5 or a payload not its kind's; a seq of 0),
    /// `E_VAL_NONFINITE` (a float that is not finite).
    ///
    /// Graph state: `graph`,
    /// the reference's animation graph state the server keeps from its
    /// owner's records (ScriptState's `graph`, the last one given), served
    /// with the record behind the create word and ahead of a grant, and at
    /// once to the reference's listeners but its owner when an owner's
    /// record moved it (the one serve not behind a create word or ahead of
    /// a grant). The receiver restores it through its engine's own restore
    /// of a 3D load (BGSLoadGameSubBuffer::LoadAnimation, 36012) in place
    /// of the view's replay, or leaves it in the reference's saved
    /// animation for its next 3D load; a seat that hosts the cell restores
    /// it only as the grant's new owner. Absent when none is kept. Reason
    /// codes beside the record's: ScriptState's `graph` shape
    /// (`E_VAL_RANGE`).
    ///
    /// One-time work (ADR-097 decision 2, since SCHEMA_VERSION 94): `pre`,
    /// `made` and `done_for`, the object's one-time record as the server
    /// keeps it from its owners' marked records, so a new owner applies a
    /// player's image before that player's stack runs: the pre-image for a
    /// player outside `done_for`, the made image for one in it. Absent when
    /// none is kept. Reason codes beside the record's: `E_VAL_RANGE` (the
    /// three not all present or all absent, a player in `done_for` below
    /// 0xff000000 or named twice, an image's shape as [`ScriptImage`] holds
    /// it).
    pub struct ScriptStateApply {
        /// `"t": 77`.
        #[serde(default)]
        pub t: MsgT<77>,
        /// The reference; never 0, never 0xff000000 and up.
        pub form_id: u32,
        /// The record's FNV-1a 32, the owner's.
        pub fnv1a: u32,
        /// The object's sequence when the record was taken.
        pub seq: u32,
        /// The reference's last animation event when the record was taken.
        pub event: Option<String<{ cap::ANIM_EVENT }>>,
        /// The scripts, 1 to 16, as the owner read them.
        pub scripts: Vec<ScriptObjectState, { cap::SCRIPT_OBJECTS }>,
        /// The reference's graph variables at the serve, at most 16; absent
        /// when none is kept.
        pub graph_vars: Option<Vec<GraphVar, { cap::GRAPH_VARS }>>,
        /// The reference's animation graph state as the server keeps it
        /// from its owner's records, lowercase hex of the engine's frame;
        /// absent when none is kept.
        pub graph: Option<String<{ cap::GRAPH_STATE_HEX }>>,
        /// The per-player fields' values before the first visit that marked
        /// them (ADR-097 decision 2), the image a player outside `done_for`
        /// gets; present exactly when `made` and `done_for` are.
        pub pre: Option<ScriptImage>,
        /// The same fields' values as the latest marked record left them,
        /// the image a player in `done_for` gets.
        pub made: Option<ScriptImage>,
        /// The players whose visits marked the object, each once, each a
        /// player's server id (0xff000000 and up).
        pub done_for: Option<Vec<u32, { cap::DONE_FOR }>>,
    }
}

wire_struct! {
    /// One variable of a per-player image (ADR-097 decision 2): its place in
    /// its script's record (positional and parent-first, as
    /// [`ScriptObjectState`]'s `vars`) and its value in the image, a record's
    /// variable's shape.
    pub struct ScriptImageVar {
        /// The variable's index in the script's record; below SCRIPT_VARS.
        pub at: u16,
        /// The value.
        pub v: ScriptVar,
    }
}

wire_struct! {
    /// One attached script's fields in a per-player image: its type (the
    /// record's exact name), its state when the image sets one, and the
    /// variables it sets, each index once.
    pub struct ScriptImageScript {
        /// The script type; never empty, no NUL.
        #[serde(rename = "type")]
        pub cls: String<{ cap::PAPYRUS_NAME }>,
        /// The state; "" for the empty state; absent when the image leaves
        /// the state alone; no NUL.
        pub state: Option<String<{ cap::PAPYRUS_NAME }>>,
        /// The variables the image sets.
        pub vars: Vec<ScriptImageVar, { cap::SCRIPT_VARS }>,
    }
}

wire_struct! {
    /// A per-player image of a world object (ADR-097 decision 2): the fields
    /// a teaching visit changed, the scripts' states and variables, and the
    /// object's own on and off when the visit changed it. ScriptState's `pre`
    /// and ScriptStateApply's `pre` and `made` carry it. Each script type
    /// once (the scripts' count holds at decode); the byte caps of the two
    /// messages bound the whole.
    pub struct ScriptImage {
        /// The scripts the image sets fields of.
        pub scripts: Vec<ScriptImageScript, { cap::SCRIPT_OBJECTS }>,
        /// The object's own disabled flag in the image; absent when the
        /// visit left it alone.
        pub disabled: Option<bool>,
    }
}

wire_struct! {
    /// MsgType 78 (traps follow the interaction; ADR-068's
    /// DestructionStage row): a single-use result recorded once. Every seat
    /// runs the trap
    /// family itself, so one oil lamp's fall or one tripwire's snap happens
    /// on several engines; the world keeps one result. Client to server,
    /// reliable, R2: a seat reports a reference's destruction stage rise, or
    /// its destruction (SetDestroyed), that its engine caused or saw first
    /// (`served` false); the server records the first report of each step
    /// (wire-rules destruction: the stage only rises, destroyed only goes
    /// true) for a reference it holds or loads, no actor, in a cell the
    /// reporter's game has loaded. Server to client, reliable: a newly
    /// recorded step relayed to the reference's other listeners (`served`
    /// false), and the record served to a seat right after the reference's
    /// create word, a late joiner's or after a restart (`served` true), which
    /// the receiver applies without replaying the firing. Reason codes:
    /// `E_VAL_RANGE` (a refr of 0 or 0xff000000 and up, a stage past 127),
    /// `E_VAL_RATE` (the sender's budget); the server logs
    /// `E_DESTRUCTION_NO_REF`, `E_DESTRUCTION_ACTOR` and
    /// `E_DESTRUCTION_CELL` by name.
    ///
    /// Since SCHEMA_VERSION 39 (ADR-068 rung 4 and its amendment B,
    /// read 7) the same word is a reference's engine state from the server:
    /// `disabled` and `deleted`, the record a host's scripted Enable,
    /// Disable or Delete moved (its report is ScriptCall 75, never this
    /// message), with the object's sequence `seq`; relayed to the
    /// reference's other listeners at once and served behind its create word
    /// (`served` true). A word carrying neither is a destruction word alone.
    /// A seat's report carries neither and a `seq` of 0 (`E_VAL_RANGE`
    /// otherwise).
    pub struct DestructionStage {
        /// `"t": 78`.
        #[serde(default)]
        pub t: MsgT<78>,
        /// The reference, a game-file placement (below 0xff000000); never 0.
        pub refr: u32,
        /// The destruction stage the engine reached, 0 for none; at most 127.
        pub stage: u8,
        /// The reference is destroyed (a spent trap).
        pub destroyed: bool,
        /// The server's record served behind the reference's create word
        /// (a late joiner, a restart) rather than a step just recorded; false
        /// on every report.
        pub served: bool,
        /// The server's word that the reference is disabled (true) or
        /// enabled (false), the ref state's record (ADR-068 rung 4);
        /// absent on a destruction word and on every report.
        pub disabled: Option<bool>,
        /// The server's word that the reference is deleted (a deleted
        /// game-file reference stays disabled on every seat); absent on a
        /// destruction word and on every report.
        pub deleted: Option<bool>,
        /// The object's sequence at the ref state's record (one per object,
        /// owned by the server, shared with its relayed script calls); 0 on
        /// a destruction word and on every report.
        pub seq: u32,
    }
}

wire_struct! {
    /// MsgType 79 (ADR-068 rung 4, AliasFill; amendment B):
    /// a quest's reference alias filled or cleared. A quest is nobody's: every
    /// seat runs its scripts, so each seat reports its own
    /// ReferenceAlias.ForceRefTo or Clear (`served` false). Client to server,
    /// reliable, R2: the server records one fill per (quest, alias), the
    /// latest report winning and an equal one folded (wire-rules
    /// alias_fills), for a QUST with a reference alias of that id. Server to
    /// client, reliable: a fill that moved the record relayed to every other
    /// seat (`served` false), and the record served at login (`served`
    /// true). The items an alias creates are the server's own from the game
    /// files and never travel here. Reason codes: `E_VAL_RANGE` (a quest of
    /// 0 or 0xff000000 and up, an alias past 0xFFFF, a refr 0xff000000 and
    /// up; a report served), `E_VAL_RATE`; the server logs
    /// `E_ALIASFILL_NO_QUEST`, `E_ALIASFILL_NO_ALIAS` and `E_ALIASFILL_REF`
    /// by name.
    pub struct AliasFill {
        /// `"t": 79`.
        #[serde(default)]
        pub t: MsgT<79>,
        /// The QUST, a form of the load order both ends share; never 0.
        pub quest: u32,
        /// The alias's id in its quest (ALST), at most 0xFFFF.
        pub alias: u32,
        /// The reference filling it, a game-file form; 0 when cleared.
        pub refr: u32,
        /// The record served at login rather than a fill just recorded;
        /// false on every report.
        pub served: bool,
    }
}

wire_struct! {
    /// One world global's value (ADR-068 rung 4, WorldGlobal).
    pub struct WorldGlobalEntry {
        /// The GLOB, a form of the load order both ends share; never 0.
        pub global: u32,
        /// Its value (a TESGlobal holds a float whatever its type,
        /// CommonLibSSE-NG include/RE/T/TESGlobal.h:45); finite.
        pub value: f32,
    }
}

wire_struct! {
    /// MsgType 80 (ADR-068 rung 4, WorldGlobal; amendment B): the
    /// GLOBs every seat's scripts write, streamed by one seat. Client to
    /// server, reliable, R2: the world streamer's game reports the values
    /// its once-a-second diff of the GLOB array found moved, under the
    /// streamer's epoch (no `stream`, `served` false); the server judges the
    /// epoch first (wire-rules world_streamer, ADR-066 decision 4) and each
    /// entry (wire-rules world_globals: not the clock's, not a per-player
    /// global, a non-constant GLOB), keeps the latest value per global on the
    /// world's journal and relays what moved to every other seat. Server to
    /// client, reliable: the relay (`served` false), the record at login
    /// (`served` true), and the stream word at each election (`stream` true
    /// to the new streamer, false to the old one; `entries` empty). Reason
    /// codes: `E_VAL_RANGE` (more than 512 entries, a global of 0 or
    /// 0xff000000 and up, one twice; a stream word at epoch 0; a report with
    /// `stream`, `served`, or epoch 0), `E_VAL_NONFINITE`, `E_VAL_RATE`; the
    /// server logs `E_WORLDGLOBAL_EPOCH`, `E_WORLDGLOBAL_OWNER` and the
    /// entries' `E_WORLDGLOBAL_CLOCK`, `E_WORLDGLOBAL_PLAYER`,
    /// `E_WORLDGLOBAL_CONSTANT` and `E_WORLDGLOBAL_NO_GLOB` by name.
    pub struct WorldGlobal {
        /// `"t": 80`.
        #[serde(default)]
        pub t: MsgT<80>,
        /// The streamer's epoch: a report's the one its stream word named,
        /// never 0; the server's the election's at the word, the current one
        /// otherwise.
        pub epoch: u32,
        /// The stream word: true, this seat streams from `epoch`; false, its
        /// stream ends. Absent on every report, relay and serve.
        pub stream: Option<bool>,
        /// The values, each global once; at most 512.
        pub entries: Vec<WorldGlobalEntry, { cap::WORLD_GLOBALS }>,
        /// The record served at login rather than a relay; false on every
        /// report.
        pub served: bool,
    }
}

wire_struct! {
    /// One condition-read variable's key (ADR-068 rung 5,
    /// ScriptVariables): a quest's variable (CTDA 629 GetVMQuestVariable) or a
    /// reference's (630 GetVMScriptVariable), named by its form, the attached
    /// script whose chain declares it and the variable's name as the
    /// condition carries it (`::vampirestatus_var`).
    pub struct ScriptVarKey {
        /// The QUST or REFR, a form of the load order both ends share; never
        /// 0 nor 0xff000000 and up.
        pub form: u32,
        /// The attached script; never empty, no NUL.
        pub script: String<{ cap::PAPYRUS_NAME }>,
        /// The variable; never empty, no NUL.
        pub var: String<{ cap::PAPYRUS_NAME }>,
        /// The key is its player's own (its form a player-class quest): the
        /// seat reports it flagged own, and its value is that player's alone.
        pub own: bool,
    }
}

wire_struct! {
    /// One condition-read variable's value (ADR-068 rung 5,
    /// ScriptVariables): its key's four fields, `k` rung 3's folded kinds a
    /// condition compares (3 an int, 4 a float, 5 a bool) with the one field
    /// that kind names, and the server's sequence for the key.
    pub struct ScriptVarEntry {
        /// The QUST or REFR; never 0 nor 0xff000000 and up.
        pub form: u32,
        /// The attached script; never empty, no NUL.
        pub script: String<{ cap::PAPYRUS_NAME }>,
        /// The variable; never empty, no NUL.
        pub var: String<{ cap::PAPYRUS_NAME }>,
        /// Its player's own key's value (a report's own, or a player's
        /// record served to it alone).
        pub own: bool,
        /// The kind, 3 to 5.
        pub k: u8,
        /// An int's value (k 3).
        pub i: Option<i32>,
        /// A float's value (k 4); finite.
        pub f: Option<f32>,
        /// A bool's value (k 5).
        pub b: Option<bool>,
        /// The server's sequence for the key, rising at each recorded write;
        /// 0 on a report, never 0 when served.
        pub seq: u32,
    }
}

wire_struct! {
    /// MsgType 81 (ADR-068 rung 5, ScriptVariables): the script
    /// variables a dialogue's conditions read. A topic
    /// info's fragment runs on the talking seat alone and writes many of them
    /// (458 of the census's 770 keys), so every seat reports a listed key its
    /// game changed and the server keeps the latest write per key. Client to
    /// server, reliable, R2: the changed entries (`watch` empty, `served`
    /// false, every `seq` 0), a player-class quest's keys flagged `own`
    /// (wire-rules script_variables: the latest write wins per key in the
    /// server's order, an equal one folded; an own key's on the reporter's
    /// player's record). Server to client, reliable: a recorded world key's
    /// relay to the other seats (`served` false), never an own key's; at
    /// login the watch list (the keys to read, each `own` set, in messages of
    /// at most 256) and the served values (`served` true: the world's record,
    /// and the player's own record to that player alone), each with its
    /// key's sequence, which a receiver keeps per key, applying a value
    /// above the one it holds. Reason codes: `E_VAL_RANGE` (a form of 0 or
    /// 0xff000000 and up, a script or a variable empty or carrying a NUL, a
    /// key named twice in a list, a kind outside 3 to 5 or a payload not
    /// exactly its kind's, a served entry's seq of 0; from a client a
    /// `watch`, `served` true or a seq other than 0), `E_VAL_NONFINITE`,
    /// `E_VAL_RATE`; the server logs `E_SCRIPTVAR_UNLISTED`,
    /// `E_SCRIPTVAR_PLAYER`, `E_SCRIPTVAR_KIND` and `E_SCRIPTVAR_FULL` by
    /// name.
    pub struct ScriptVariables {
        /// `"t": 81`.
        #[serde(default)]
        pub t: MsgT<81>,
        /// The keys to read (server to client only, at a login), each once.
        #[serde(default)]
        pub watch: Vec<ScriptVarKey, { cap::SCRIPT_VARIABLES }>,
        /// The values, each key once.
        pub entries: Vec<ScriptVarEntry, { cap::SCRIPT_VARIABLES }>,
        /// The record served at login rather than a report or a relay;
        /// false on every report.
        pub served: bool,
    }
}

wire_struct! {
    /// MsgType 82: the head
    /// parts a player's own game draws on its own player after that player's
    /// race changed, read from the player's base (CommonLibSSE-NG TESNPC,
    /// include/RE/T/TESNPC.h:242-255 and :285-286): its overlay list
    /// (GetBaseOverlays, GetNumBaseOverlays) while the engine answers
    /// HasOverlays and the list holds parts, else its base list (headParts,
    /// numHeadParts): CommonLib's reading of a type's current part
    /// (src/RE/T/TESNPC.cpp:94-97) while the overlay list holds parts, but
    /// where HasOverlays answers true over an empty overlay list CommonLib's
    /// reading names no part (:111-123) and this read takes the base list.
    /// The gap it closes: after a turn to KhajiitRaceVampire a player's
    /// own game draws FemaleEyesKhajiitVampire 0xee87f from
    /// its overlay list while every other game's figure of it keeps its
    /// stored look's eyes 0xee878. Client to server, reliable, R2 (the owner
    /// computes, the server records): the message names no actor, so it is
    /// only ever the sender's own player's; the server takes it when the race
    /// is the one it records for that player (a race overlay's, or a
    /// stale report's, is refused by name), every part is an HDPT that race
    /// may wear (its valid-race list, RNAM, a part whose record gives none
    /// passing), and the look does not wear exactly these parts already
    /// (wire-rules player_own::own_head_parts), then records them as
    /// the look's head parts with the stored RaceMenu look's part of each
    /// type the report names once rewritten to them, and sends both to every
    /// other game that sees the player, the stored look first, as a recorded
    /// ChangeHeadPart is. Safe to receive twice: a report the look wears
    /// already is folded. Reason codes: `E_VAL_RANGE` (a race or a part of 0
    /// or 0xff000000 and up, no part, a part named twice; from the server
    /// any), `E_VAL_RATE`; the server logs `E_HEADPARTS_NO_LOOK`,
    /// `E_HEADPARTS_RACE`, `E_HEADPARTS_COUNT`, `E_HEADPARTS_KIND` and
    /// `E_HEADPARTS_RACE_LIST` by name.
    pub struct OwnHeadParts {
        /// `"t": 82`.
        #[serde(default)]
        pub t: MsgT<82>,
        /// The race the parts are drawn under, the player's own as its game
        /// has it; a load-order form, never 0.
        pub race: u32,
        /// The parts in the engine's order, each once; 1 to 64 (the
        /// appearance's own cap, `cap::HEADPARTS`).
        pub parts: Vec<u32, { cap::HEADPARTS }>,
        /// The parts are the base's overlay list (else its base list), for
        /// the server's line; never judged.
        pub overlay: bool,
    }
}

wire_struct! {
    /// MsgType 83 (ADR-052
    /// summon): the summon a game's engine placed at a summon effect's
    /// apply, and its end. Client to server, reliable, R2 (the caster's
    /// engine computes its summon's place and life; the server records
    /// within bounds): the caster's game raises summonStart (the platform's
    /// summon tracker, EventHandler.cpp) once the effect's commandedActor
    /// resolves and reports it here, `ended` false, and its end once (the
    /// effect's timer, or the engine's Finish after its death), `ended`
    /// true, where `local_id` and `caster_id` alone are read. The caster is
    /// the sender's own player (`caster_id` 0) or, since SCHEMA_VERSION 58, an
    /// NPC the sender's game simulates, named by its
    /// server id: the summon is its caster's owner's, so the NPC's host
    /// reports it and the sender's game simulates the summon either way
    /// (the server takes an NPC caster from its host alone, ActionListener
    /// OnSummon, as it takes a hosted actor's cast). Reason codes:
    /// `E_VAL_RANGE` (a local id below 0xff000000, or on a start a negative
    /// time left),
    /// `E_VAL_NONFINITE`, `E_VAL_OUT_OF_WORLD`, `E_VAL_RATE`. The base, the
    /// effect and the spell are the report's own words, recorded
    /// unvalidated (R2);
    /// the record's consistencies alone are wire-rules summons':
    /// `E_SUMMON_CASTER`, `_TWICE`, `_BASE`, `_CELL`.
    pub struct Summon {
        /// `"t": 83`.
        #[serde(default)]
        pub t: MsgT<83>,
        /// The summon's id in the caster's engine, a runtime id 0xff000000
        /// and up; names the summon on a start and an end alike.
        pub local_id: u32,
        /// The summon's base, an NPC_ of the load order; read on a start.
        pub base_id: u32,
        /// The summon effect (an MGEF) of the spell that cast it; read on a
        /// start.
        pub effect_id: u32,
        /// The spell as the caster's engine holds it; read on a start.
        pub spell_id: u32,
        /// Where the summon stands, the caster's own coordinates; read on a
        /// start.
        pub pos: [f32; 3],
        /// Which way the summon faces, the engine's own GetAngle words in
        /// degrees, as the movement family's rotations travel (the client
        /// sends them raw); read on a start.
        pub rot: [f32; 3],
        /// The worldspace or cell of the place; read on a start.
        pub world_or_cell: u32,
        /// The seconds the caster's engine reports left of the effect, at
        /// least 0; read on a start.
        pub remaining_s: f32,
        /// False: the start of the summon `local_id` names. True: its end,
        /// the server reading the local id and the caster alone.
        pub ended: bool,
        /// The caster when it is not the sender's own player: an NPC the
        /// sender's game simulates, by its server id (a load-order form, or
        /// a server-made actor's 0xff000000 and up); 0 for the player's own
        /// summon. Read on a start and an end; a report that lacks it reads
        /// 0 (since SCHEMA_VERSION 58).
        #[serde(default)]
        pub caster_id: u32,
    }
}

wire_struct! {
    /// MsgType 85. Client to server, reliable: a script's
    /// ObjectReference.PushActorAway in the sender's game onto an actor
    /// another seat simulates (a puppet there), skipped in the sender's game
    /// and reported, so the actor's own simulator throws it. The script
    /// itself keeps running on its caster's seat. The server checks
    /// consistency only: the caster is the sender's own actor or one it
    /// hosts, the target a live actor no player owns (`E_PUSH_TARGET`), the
    /// force within bounds; then the target's host runs PushActorAway with
    /// the caster's figure as self. Not idempotent: each is a throw.
    pub struct PushActor {
        /// `"t": 85`.
        #[serde(default)]
        pub t: MsgT<85>,
        /// The pusher, the script's self, by its server id.
        pub caster: u32,
        /// The pushed actor, by its server id.
        pub target: u32,
        /// PushActorAway's force (VoicePushEffectScript's PushForce: 15 at
        /// Unrelenting Force's third word), from 0 to [`PUSH_FORCE_MAX`].
        pub force: f32,
    }
}

/// The largest force a reported push carries (PushActor): well past any
/// game script's (VoicePushEffectScript's 15), short of a throw that leaves
/// the world.
pub const PUSH_FORCE_MAX: f32 = 100.0;

wire_struct! {
    /// MsgType 86: the arrested player's own game reports its arrest as its
    /// engine starts it (GoToPrison), before the strip's moves. Client to
    /// server, reliable. The arrest is that game's own: the server records
    /// the jail term and its end on the shared clock, and takes the strip
    /// into the faction's two chests and its jail outfit for the arrest's
    /// window (the jail read from the faction's record, not from this
    /// message). Safe to receive twice: a term running keeps itself, and a
    /// second report's outfit adds nothing the record holds already. Reason
    /// codes: `E_VAL_RANGE` (a faction of 0, a sentence outside 1 to 7 days,
    /// an outfit item outside the load order's forms, a negative count or a
    /// base named twice), `E_VAL_ZERO_DELTA` (an outfit count of 0),
    /// `E_VAL_RATE`.
    pub struct Arrest {
        /// `"t": 86`.
        #[serde(default)]
        pub t: MsgT<86>,
        /// The crime faction that jailed the player; never 0.
        pub faction: u32,
        /// The sentence the engine set, in game days: the hold's bounty over
        /// iCrimeDaysInPrisonMod, 1 to iCrimeMaxNumberofDaysinJail (the
        /// exe's 7).
        pub days: u32,
        /// Since SCHEMA_VERSION 86: the jail outfit the engine put on the
        /// player in this arrest (the faction's JOUT through
        /// InventoryChanges::InitOutfitItems, an inventory add that raises no
        /// container event): what the player's inventory gained against the
        /// record when the arrest's event reached the client, each base
        /// once, its count above zero. Absent on an arrest that strips
        /// nothing (a relaunch's, Winterhold's). R2, the seat's word: the
        /// server records each base its faction's JOUT names (directly or
        /// through a leveled list it names) and refuses the rest.
        pub outfit: Option<Vec<ItemDelta, { cap::ARREST_OUTFIT }>>,
    }
}

wire_struct! {
    /// MsgType 87: one hold's bounty as the player's own game holds it (its
    /// engine's crime gold for the faction, violent and non-violent, whole
    /// gold), sent when it changes.
    /// Client to server, reliable. The record is the server's (R0), given
    /// back at a login; a zero bounty clears the hold's. Safe to receive
    /// twice: the same values change nothing. Reason codes: `E_VAL_RANGE` (a
    /// faction of 0, a value past i32::MAX, the Papyrus int the server tells
    /// it back as), `E_VAL_RATE`.
    pub struct CrimeGold {
        /// `"t": 87`.
        #[serde(default)]
        pub t: MsgT<87>,
        /// The crime faction; never 0.
        pub faction: u32,
        /// The violent crime gold.
        pub violent: u32,
        /// The non-violent crime gold.
        pub non_violent: u32,
        /// The gold the player's own engine paid as it set this bounty, its
        /// fine (PayFine), measured from the player's gold around the call
        /// (SCHEMA_VERSION 67): R1, at most the faction's recorded bounty
        /// and the gold the record holds; never 0.
        pub paid_gold: Option<u32>,
    }
}

wire_struct! {
    /// MsgType 88: a player's jail term as the server's record holds it,
    /// told to that player's own game alone. Server to client, reliable. The
    /// term's end is a time on the shared clock (R0), which runs while the
    /// player is away, so the game learns it from the record rather than
    /// from its own clock: at the arrest's record, at every login while the
    /// term stands, and once when the shared clock passes the end. The game
    /// keeps the newest; its jail bed's answer reads the time left from it,
    /// and a served term starts the release on that game once it is in the
    /// world. A term ends by the game's own release or escape, which the
    /// server records, or by the server's clear (`cleared`, the console's
    /// `mp clearcrime`): the record's term and bounties gone, the game drops
    /// the term it keeps and runs its engine's own clear of the prison
    /// state. Safe to receive twice: the game keeps the newest, a served
    /// term releases once, and a second clear clears nothing more. Reason
    /// codes: `E_VAL_RANGE` (a standing term's faction of 0, an end below 0,
    /// a cleared term marked served), `E_VAL_NONFINITE`.
    pub struct JailTerm {
        /// `"t": 88`.
        #[serde(default)]
        pub t: MsgT<88>,
        /// The crime faction that jailed the player; never 0 for a standing
        /// term. A cleared one names the term that stood, or 0 for none.
        pub faction: u32,
        /// The shared clock's days passed (GameDaysPassed) at which the
        /// sentence ends; finite, at least 0.
        pub release_at: f32,
        /// Whether the shared clock has passed the end.
        pub served: bool,
        /// Whether the server cleared the term (never served too): the game
        /// keeps no term and clears its engine's prison state. Absent in an
        /// older sender's JSON, read as false.
        #[serde(default)]
        pub cleared: bool,
    }
}

wire_struct! {
    /// MsgType 90: the escape the prisoner's own game ran (client to server):
    /// PlayerCharacter::SetEscaping with its escaped argument (fn 40660), which
    /// TESObjectDOOR::Activate (fn 17922) calls when the jailed player passes a
    /// load door, and whose body runs only for a prison faction with an escape
    /// crime value: the escape bounty through the player's own crime gold
    /// (reported as CrimeGold), the ESJA story event and the prison state
    /// cleared, on that game alone. The server ends the term the record holds
    /// for that faction, the prisoner's belongings left in the faction's chest;
    /// a report for another faction, or with no term, changes nothing. Reason
    /// codes: `E_VAL_RANGE` (a faction of 0), `E_VAL_RATE`.
    pub struct JailEscape {
        /// `"t": 90`.
        #[serde(default)]
        pub t: MsgT<90>,
        /// The crime faction the engine held as the player's prison faction
        /// before the escape cleared it; never 0.
        pub faction: u32,
    }
}

wire_struct! {
    /// One skill use: the skill by its ActorValue and
    /// the action's base amount as the engine computed it.
    pub struct SkillUseEntry {
        /// The skill's ActorValue, 6 (One-handed) to 23 (Enchanting).
        pub skill: u8,
        /// The action's base amount (damage dealt, magicka spent, gold traded
        /// and so on), summed over the second; finite and above 0.
        pub amount: f32,
    }
}

wire_struct! {
    /// MsgType 63 (M5 Progression): the skill
    /// uses a player's engine made in the last second, batched. Client to
    /// server, reliable, R1: the engine computes each action's base amount
    /// (its own skill experience is off), the server bounds it and runs the
    /// game's formulas (wire-rules leveling) into the record, answering with
    /// ActorValues (MsgType 40) when a level moves. Reason codes:
    /// `E_VAL_RANGE` (a skill outside 6 to 23 or listed twice, an amount of 0
    /// or below or over 1e6, no use at all), `E_VAL_NONFINITE`, `E_VAL_RATE`.
    pub struct SkillUse {
        /// `"t": 63`.
        #[serde(default)]
        pub t: MsgT<63>,
        /// The uses, each skill once; 1 to 18.
        pub uses: Vec<SkillUseEntry, { cap::SKILL_USES }>,
    }
}

wire_struct! {
    /// MsgType 84, crafting. Client to server, reliable: what one
    /// sitting at a crafting bench did to the player's inventory, as the
    /// crafting engine's own inventory read it at the menu's open and its
    /// close. `lost` are the stacks that left (an
    /// ingredient, an ingot, a soul gem, the item before its temper or its
    /// enchant, a disenchanted item), `gained` the stacks that came (a
    /// potion, a forged or tempered or enchanted item), each in
    /// [`Entry`]'s shape with a created form by its definition, never by a
    /// session id. `learned_enchantments` are the game-file enchantments
    /// the sitting taught (a disenchant's). The server takes `lost` from
    /// the record when the record holds every row and refuses the whole
    /// report otherwise (the seat's inventory is then the record's again),
    /// adds `gained` as reported (recorded unvalidated: the engine computed
    /// it) and keeps the learned enchantments on the player's record. Not
    /// idempotent: a resend whose `lost` is gone is refused whole. A sitting
    /// longer than one report's rows is sent as several, each standing
    /// alone. Each report has its own `seq`, which the server's answer
    /// names (SetInventory's `craft_ack`, SCHEMA_VERSION 62). Reason codes:
    /// `E_VAL_RANGE` (a count of 0, a session id or a 0 form anywhere, a
    /// created form of an unknown kind or without effects, nothing lost and
    /// nothing gained, a `seq` of 0), `E_VAL_NONFINITE`, `E_VAL_RATE`.
    pub struct CraftReport {
        /// `"t": 84`.
        #[serde(default)]
        pub t: MsgT<84>,
        /// The report's number in the sender's session, from 1 up; the
        /// server's answer names it.
        pub seq: u32,
        /// The bench the player sat at, as the sender's view names it (a
        /// game-file reference, or a server-made one).
        pub workbench: u32,
        /// The stacks that left the player's inventory.
        pub lost: Vec<Entry, { cap::CRAFT_ROWS }>,
        /// The stacks that came into it.
        pub gained: Vec<Entry, { cap::CRAFT_ROWS }>,
        /// The game-file enchantments the sitting taught.
        pub learned_enchantments: Vec<u32, { cap::CRAFT_LEARNED }>,
    }
}
