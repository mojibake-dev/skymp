//! The wire contract. Every message that crosses the network is a variant of
//! [`Message`]. Ids are append-only: the variant's position is its id on the
//! wire. Collections are [`bounded`] so an over-long input fails at decode,
//! at the field that overflowed, never later (ADR-012, ADR-019).
//!
//! Two families share the enum. The M0 variants (ids 0 to 8) are the
//! authority model's messages, reserved until its verbs land. The SkyMP
//! variants (ids 9 to 57, id = MsgType + 8) are SkyMP's own protocol, ported
//! field for field in [`skymp`], and the MsgTypes appended after
//! SkyMP's 33; their JSON form is what the C++ core and skymp5-client
//! exchange in-process (`wire-json`).
//!
//! Capacities are named constants in [`cap`], chosen from the game; every
//! message has a byte cap in [`Message::max_len`], which the codec checks
//! before it decodes a body. Every variant documents its direction, rung,
//! idempotency and the reason codes `wire-validate` can emit for it.
#![no_std]

extern crate alloc;
// The Arbitrary derive names `::std`; the feature is for the fuzz targets only.
#[cfg(feature = "arbitrary")]
extern crate std;

pub mod bounded;
pub mod finite;
mod shape;
pub mod skymp;

use serde::{Deserialize, Serialize};

use bounded::{String, Vec};

/// Bump when any variant changes shape. It is part of netcode's protocol id,
/// so peers built against another schema never complete a handshake.
/// 21: QuestStage's mode byte and PropTransform,
/// PropClaim, PropOwner (ADR-058): one bump for the
/// build that carries both.
/// 22: PlacedRequest and PlacedReport (ADR-057 shape A):
/// the server asks the caster where its engine stands a
/// listed spell's objects and places its copies as reported.
/// 23: SkillUse: a player's
/// skill uses batched for the server's formulas.
/// 24: LockReport, LockPrompt and CreateActorProps.lock: the
/// server's lock state on every
/// reference, the prompt and the report around the engine's minigame.
/// 25: SetWeather: the server's
/// weather for the place a player is in.
/// 26: PerkPick and PerkState: a perk
/// pick judged by the server, the perk set and points it holds.
/// 27: WordWall: retired at 87, its wire id the dead row ReservedWordWall.
/// 28: RelayedActivation: a linked
/// activation the cell's host reported, told to the cell's other games.
/// 29: CreateActorProps.restricted_races and .permitted_races (the permit,
/// by race): the races
/// the server restricts to listed profiles and the ones the player's own
/// profile may wear, on its own CreateActor.
/// 30: ObjectAnimation (ADR-059 decision 3):
/// a world object's animation event the cell's host
/// reported, recorded as its lastAnimation and told to the cell's other games.
/// 31: TrapHit. 32: SpellCast's `decal` (the rune's glyph).
/// 33: ChangeForm, ChangeFormAck and ChangeFormApply (ADR-065 system 1,
/// the wire half): an
/// actor's change form as the owner's engine serialized it, recorded by the
/// server, acked by its hash and served to every seat that sees the actor.
/// Their `t` numbers 72 to 74 and wire ids 80 to 82 are positional (the wire
/// id is `t` plus 8, the variant index; the tests below pin both) and collide
/// with TrapHit's 72 in the doc of record:
/// the branch that lands on parity second renumbers, the ids shifting with
/// the variant order either way. 33 so that no two builds at 31 disagree on
/// what a 72 means.
/// 34: 33's three messages with 32's `decal` on SpellCast (the rune's glyph
/// on the observer) merged on canon, the baseline of
/// everything known to work; a 33 image without the field is on the lab, so
/// the union is a new number.
/// 35: ActorFateEntry.inv:
/// the record's inventory rows on the fate.
/// 36: ScriptCall and SpSnippet's `seq` (ADR-068, the one seam,
/// rung 2): a tabled native the subject's owner ran, reported at the
/// native boundary, and its relay with the subject's sequence.
/// 37: DestructionStage (traps follow the interaction; ADR-068's
/// DestructionStage 78, pulled ahead of rung 4): a
/// reference's destruction stage and destroyed flag, reported by the seat
/// whose engine reached the step first, recorded once and served to a late
/// seat; and the two reserved rows at ids 84 and 85 (ADR-068's ScriptState
/// 76 and ScriptStateApply 77, rung 3's, numbered ahead of their shapes), so
/// MsgType 78 keeps `wire id = MsgType + 8` (ADR-019 decision 1).
/// 38: ScriptState and ScriptStateApply (ADR-068 rung 3, the script
/// record) in place of the two reserved rows, at the
/// same ids 84 and 85: the scripts attached to a reference as its owner's
/// engine read them at a quiescent point, recorded by the server with the
/// object's sequence and its view, and served ahead of a grant and behind a
/// create word.
/// 39: the state rows (ADR-068 rung 4 and its amendment B):
/// DestructionStage widened to a reference's engine
/// state (`disabled`, `deleted` and the object's `seq` beside the stage and
/// destroyed, the server's word alone), AliasFill (MsgType 79, wire id 87: a
/// quest's reference alias filled or cleared, nobody's, the latest report
/// recorded and relayed) and WorldGlobal (MsgType 80, wire id 88: the GLOBs
/// every seat's scripts write, streamed by one seat at an epoch), and
/// CreateActor's `placedBy` on a script's placement (STAT, NPC_ and items
/// beside MSTT and ACTI).
/// 40: the trigger entry channel: Activate's
/// and RelayedActivation's optional `entry` (1 OnTriggerEnter, 2
/// OnTriggerLeave), a guest's entry into a trigger whose world script runs
/// on the cell's host, relayed to the host alone; no new message, so the
/// next free MsgType stays 81. And ScriptStateApply's `graph_vars`: a world
/// object's behavior graph variables served beside
/// the record's view, each with its own sequence.
/// 41: rung 5's quests (ADR-068 rung 5):
/// QuestStage's optional `word` (1 a start, 2 a stop), `acting` (the acting
/// player's actor) and `served` (the login replay), and ScriptVariables
/// (MsgType 81, wire id 89: the condition-read script variables any seat
/// reports, the latest write recorded per key with the server's sequence,
/// a player-class quest's keys its player's own). The rung's server half
/// adds, inside 41 before any build of it shipped:
/// CreateActorProps' and UpdateAppearance's optional `overlay` (a
/// player's race overlay on its figure), and a ScriptCall object argument at
/// 0xff000000 and up (a scoped call's figure, its player's actor by its
/// server id), which the core takes only when it names a connected player;
/// and QuestStage's optional `player` on the login's list (the player-class
/// quests, whose scripts each seat runs for its own player).
/// 42: rung 5's follow-up (ADR-068 rung 5;
/// ADR-064 amendment A): QuestStage's optional `wordStages` on a start or a
/// stop word, the stages whose fragments the engine runs with it (stage 0
/// and the quest's start-up stages for a start, its shut-down stages for a
/// stop, so a served word's receiver suppresses them), and
/// QuestStage's byte cap at 4 KiB (the login's list with its `player`).
/// The number moves for 41's server half too: CreateActorProps' and
/// UpdateAppearance's `overlay`, ScriptCall's figure argument and
/// QuestStage's `player` changed layouts inside 41 after a built
/// image carried an earlier 41.
/// 43: ADR-068 rung 5: QuestStage's
/// optional `cause` (1 a world cause, 2 the seat's own) and `root` (the
/// root frame of the script stack that made the report, "<Script>.
/// <Function>") on a seat's report, so the server refuses a run word, or a
/// report it judges a start, whose cause is the seat's own; R2, the seat's
/// own word.
/// 44: ScriptCall's optional `landed`: on a
/// leveled AddItem on the sender's own player, the bases
/// and counts the engine's roll put in its inventory, read inside the call's
/// AddItemFunctor, so the server records the roll where it refused the list
/// by name (E_SCRIPTCALL_LEVELED).
/// 45: PropOwner's player 0 (ADR-071's physics rung 1, the props rule
/// A1 to A7): the host of the cell the prop's
/// record stands in, the word of every return at rest, departure and unload.
/// No shape moved; the number moves by ADR-071's amendment (a bump at each
/// rung that changes what an older peer accepts):
/// a client built before it validates every server message and counts a
/// refusal without a word (wire-transport's receive, `validate_server`), so
/// it would drop each player-0 word and keep a stale owner with no sign,
/// and the handshake's protocol id (`protocol_id`) is the one guard that
/// fails loudly. Rung 2's sample and claim shapes take 46.
/// 46: PropTransform v2 and PropClaim v2 (ADR-071 decision 6, physics
/// rung 2): a sample carries the owner epoch its sender
/// holds, a sequence within it, the owner's clock, both velocities, the
/// engine's own grab and up to 64 body poses (empty until a world object's
/// parts, rung 4, or a dead actor's bones, rung 5), and the server's record
/// answer to a refused sample is the same message at sequence 0; a claim
/// names one to sixteen references, each judged alone. The bump is the
/// guard as at 45: the handshake's protocol id carries the number,
/// where a refused server message would otherwise be dropped into a counter
/// without a word.
/// 47: ActorClaim's optional `purpose`, `quest`, `package` and `scene`
/// (ADR-073 step 5a): a claim
/// names a talk, a quest's lead (its own package on its alias actor) or a
/// scene its seat started, and outlives a grant into its cell. Taken as the
/// number the merge order gives ADR-073's first step after canon's 44,
/// ADR-060's return's 45 and the physics heads' 46; it shipped alone in
/// its own server and client builds.
/// 48: no shape of its own: the physics heads' 45 and 46 above (PropOwner's
/// player 0, PropTransform v2 and PropClaim v2; ADR-071 rungs 1 to 5a,
/// the statics included), merged after 47's
/// images carried step 5a alone, so a 47 peer would pass the handshake and
/// drop each v2 sample, claim and player-0 word with no sign (45's
/// reason, 42's precedent). In the merge order ADR-060's return (written as
/// 45 on its branch, a number physics rung 1 also shipped) takes the number
/// its merge comes to.
/// 49: ActorClaim's optional `why` (ADR-073 step 5a):
/// a lead's release says its game stopped running
/// the actor (another quest's package or none, her unload there). It was
/// written under 47 on its branch, but the 48 images (the merge's
/// pipeline, its server image and its Windows dist with MpClientPlugin.dll)
/// carried ActorClaim without it. postcard writes a struct's fields in order
/// with one presence byte per Option, so a 48 client's claim arrives one byte
/// short and wire-codec's decode refuses it as Malformed: every claim, a talk
/// as canon sends it included, would fail while the handshake passed (45's
/// reason, 42's and 48's precedent).
/// 50: OwnHeadParts (MsgType 82, wire id 90):
/// the head parts a player's own game draws on its
/// own player after its race changed (its base's overlay list where the
/// engine answers HasOverlays, else its base list), recorded as the player's
/// look and sent to every other game that sees the player, R2. Written as 49
/// on its branch while 49 went to ActorClaim's `why`,
/// so the merge moves it here: one number, one shape (45's
/// reason), and a 49 peer, which knows no wire id 90, fails the handshake.
/// 51: LockReport's optional `locked` and `level` and its outcome 3, the
/// owner's engine write (ADR-073 step 3, decision 12):
/// a lock an engine wrote by itself, recorded from the seat that
/// hosts the reference or its load door's other side. Merged after 50's images
/// carried LockReport without them: postcard is
/// positional, so a 50 client's report arrives two presence bytes short and is
/// refused as Malformed while the handshake passed (45's reason, 42's and
/// 48's precedent).
/// 52: MagicEffects' per-effect `caster` (ADR-060's return): the
/// server's form id of who applied each effect, 0 for none, so a fresh game
/// that simulates a full thrall knows whether its own player is the
/// thrall's caster and commands it. Merged after 51's
/// tree, so it takes the next number (the merge order), one number,
/// one shape (45's reason).
/// 53: CreateActorProps' optional `looks` and SpSnippet's optional `keep`
/// (the Undead FX build; the client's 3D keep): the looks an
/// actor's simulator's script drew on it and has not stopped, kept by the
/// server (wire-rules actor_looks) and served with the actor's create word,
/// and the keep of a relayed look row named on its relay, so the client's 3D
/// keep has no row table of its own. Written as 51 on its branch
/// over canon's 44 and merged after 52's tree, so it takes the next number
/// (the merge order), one number per shape (45's reason: postcard
/// writes one presence byte per Option, so a 52 peer would misread every
/// CreateActor and SpSnippet of a 53 server while the handshake passed).
/// 54: HostedActorState's optional `effects` (the NPC puppet's
/// ownership; ADR-073 decision 1, ADR-063): the running
/// effects whose look the host's engine draws on an actor it simulates,
/// recorded by the server and relayed, so a watcher plays exactly those on
/// its puppet in place of the ability scan and its conditioned skip (the
/// flame atronach's art, the vampires' sunlight fire). Built on its own
/// branch and merged after 53's tree, so it
/// takes the next number, one number per shape (45's reason: postcard
/// writes one presence byte per Option, so a 53 peer would misread every
/// HostedActorState of a 54 server while the handshake passed).
/// 55: ScriptCall's optional `placed` and a subject or object argument of
/// 0xff000000 and up naming the sender's own created reference (ADR-073
/// decision 13, the spell channel's first slice, Raise Wall): a
/// script's placement and its calls on what it placed reach every screen as
/// the creator's calls, one shape for every spell, one number per shape
/// (45's reason: postcard writes one presence byte per Option, so a 54
/// peer would misread every ScriptCall of a 55 client while the handshake
/// passed).
/// 56: ScriptState's and ScriptStateApply's optional `graph` (the wire half
/// and its
/// platform half): a world object's animation graph
/// state as its owner's engine saves it for a 3D unload and a save, the
/// engine's frame as lowercase hex; the server keeps the last one given and
/// serves a record whose graph state moved at once to the reference's other
/// listeners. Written for 50 on canon and merged after 55's tree, so it takes
/// the next number, one number per shape (45's reason: postcard writes
/// one presence byte per Option, so a 55 peer would misread every ScriptState
/// of a 56 client while the handshake passed).
/// 57: Summon (MsgType 83, wire id 91) and CreateActorProps' optional
/// `own_local` (ADR-052 decision 3
/// ADR-063: the caster's row owns its summon): a
/// player's engine's summon reported at its summon effect's apply (its
/// place, its base, the effect and the spell, the time left) and at its end,
/// and the engine reference the summon's create word names to its caster
/// alone, so the caster's view binds the engine's own summon instead of
/// placing a copy (the summon is R2: the caster's engine simulates it, the
/// server records within bounds). One number, one shape (45's reason:
/// postcard writes a struct's fields in order with one presence byte per
/// Option, so a 56 peer would misread every CreateActor of a 57 server
/// while the handshake passed).
/// 58: Summon's `caster_id`: an
/// NPC's summon reported by the game that simulates the NPC, the caster
/// named by its server id, 0 for the sender's own player as before. 57 has
/// shipped in a server image and a Windows dist,
/// so the field takes the next number (45's reason: postcard writes a
/// struct's fields in order, so a 57 server would read a 58 client's Summon
/// four bytes long while the handshake passed).
/// 59: CreateActorProps' optional `summon_effect`: the summon effect a
/// watcher's copy
/// of a summon plays the arrival art of, on its create word to every listener
/// but the caster within the record's arrival window. 58 has shipped (a
/// client and a server image carried it), so the field
/// takes the next number (45's reason: postcard writes a struct's fields
/// in order with one presence byte per Option, so a 58 peer would misread
/// every CreateActor of a 59 server while the handshake passed).
/// 60: RelayedActivation's `presser_inventory`: a player's press of a scripted
/// world object relayed to the
/// cell's host with the presser's recorded inventory, which the host's
/// acting scope answers GetItemCount from. A new trailing field, so the
/// number moves for 45's reason.
/// 61: CraftReport (MsgType 84, wire id 92) and the created forms: Entry's,
/// PutItem's and TakeItem's optional `created_base`, `created_enchantment`
/// and `created_poison` and OnEquip's optional `created_base`, a brewed
/// potion or poison or a made enchantment named by its definition, never by
/// the crafting session's own id; and a crafting sitting's lost and gained
/// stacks and learned enchantments, recorded as the crafter's engine read
/// them. One number, one shape: postcard writes a struct's fields in order
/// with one presence byte per Option, so a 60 peer would misread every
/// inventory of a 61 server while the handshake passed.
/// 62: CraftReport's `seq` and SetInventory's optional `craft_ack`: the
/// server's answer to a crafting report names it, so the seat ends its hold
/// on that answer and on no inventory sent before the report was read. A 61
/// peer would misread every SetInventory of a 62 server while the handshake
/// passed.
/// 63: DropItem carries the dropped stack's extras and its three created
/// forms, as PutItem and TakeItem do, so a dropped brew or enchanted item
/// matches its row of the record; and SpellCast's data carries
/// `created_spell`, a made enchantment by its definition, which the
/// server's relay of an enchanted weapon's hit names to the struck actor's
/// own game. A 62 peer would misread every DropItem and SpellCast.
/// 64: PushActor (MsgType 85, wire id 93): a script's push onto an actor
/// another seat simulates, reported for that actor's simulator to throw.
/// 65: Arrest and CrimeGold (MsgType 86 and 87, wire ids 94 and 95): an
/// arrest the arrested player's own game reports, and one hold's bounty as
/// that game holds it, the term, its end on the shared clock and the bounty
/// per hold the server's record; and Entry's, PutItem's and TakeItem's
/// optional `owner_id`, a stack's owner, the engine's stolen mark, recorded
/// from the player's own game so the engine's confiscation into a hold's
/// evidence chest moves it on the record too.
/// 66: DropItem's optional `owner_id`, the dropped stack's owner, so the
/// record takes the copy the player's own game dropped, a stolen one or a
/// clean one of the same item beside it. A 65 peer would misread every
/// DropItem.
/// 67: CrimeGold's optional `paid_gold`, the gold the player's own engine
/// paid as it set the bounty (a fine), so the record pays it too. A 66 peer
/// would misread every CrimeGold.
/// 68: the one script channel: ScriptCall's optional `forward` (a call the
/// sender skipped, for its owner: a state call on another seat's subject, or
/// a question about the acting player for that player's own game), `cause`
/// (what started it, delivered once), `acting` (the player who acted) and
/// `answer` (a player's game's answer about itself); SpSnippet's `acting`,
/// `question` and `answer`. A 67 peer would misread every ScriptCall and
/// SpSnippet.
/// 69: RelayedActivation's optional `event` (a script event the owner's
/// engine sends to the object's scripts alone: OnActivate, OnHit,
/// OnItemAdded, OnItemRemoved, OnMagicEffectApply) with its `source`,
/// `projectile`, `count` and `flags`: an act another seat made on an object
/// this seat owns. A 68 peer would misread every RelayedActivation.
/// 70: UpdateMovement's optional `turn_rate`, the turn rate the sender's
/// engine stepped the actor at, so another seat's copy of it turns at that
/// rate and its graph plays the turn. A 69 peer would misread every
/// UpdateMovement.
/// 71: HostedActorState's optional `detects`:
/// a hosted actor's detection level of each player's
/// figure, relayed so a guest's engine answers its puppet's detection of its
/// own player with the host's level and a theft in that actor's view finds a
/// witness. A 70 peer would misread every HostedActorState (postcard writes
/// one presence byte per Option).
/// 72: JailTerm (MsgType 88, wire id 96): a player's jail term as the
/// server's record holds it, told to that player's own game, its end a time
/// on the shared clock. A 71 peer has no wire id 96.
/// 73: ScriptStateOverride (MsgType 89, wire id 97): the state of a world
/// object's scripts a player's own record decides, by name, put back on the
/// copy the object's owner runs (a word wall's second learner).
/// A 72 peer has no wire id 97.
/// 74: OnHit's optional `damage`, the number the engine that registered the
/// hit computed (ADR-093), which the server records in place of its
/// own formula. A 73 peer would misread every OnHit.
/// 75: OnHit's optional `blocked_share`, the share of the hit the
/// registering engine saw blocked, which the server takes back out of the
/// number to apply the victim's own block (ADR-093). A 74 peer would misread
/// every OnHit.
/// 76: ActorClaim's purpose CLAIM_FORCE_GREET (3) with its `package`: the
/// claimant's game runs the actor's ForceGreet package for its own player. A
/// 75 peer refuses the purpose.
/// 77: HostedActorState's optional `sit_state`, the actor's sit state on the
/// simulator's engine, so a claim waits through a furniture exit (ADR-063). A
/// 76 peer would misread every HostedActorState.
/// 78: PerkState's and ActorValues' optional `actor`, the player whose perks
/// and values a server message carries when they are another player's, so
/// that player's figure on the receiving game holds them (ADR-094). A 77 peer
/// would misread every PerkState and ActorValues.
/// 79: ObjectAnimation's optional `heard`, a client's report of an event its
/// own player's graph raised that a reference's script registered for, and
/// RelayedActivation's script event 6 (OnAnimationEvent) with its optional
/// `name`, which carries it to the script's owner. A 78 peer would misread
/// both messages.
/// 80: ScriptCall's and SpSnippet's optional `graph`: the graph state a
/// game's own copy of a world object held after it played a relayed
/// animation its own player's press started, sent to the object's owner,
/// whose graph never played it. A 79 peer would misread both messages.
/// 81: UpdateMovement's optional `collisions_disabled`, set while the
/// sender's engine has the actor's collisions disabled, so another seat's
/// copy of it holds where its record puts it instead of falling. An 80
/// peer would misread every UpdateMovement.
/// 82: PlayerGlobals' optional `actor`, the player whose own globals a server
/// message carries when they are another player's, so that player's figure
/// on the receiving game holds them for the scripts that game runs for it. An
/// 81 peer would misread every PlayerGlobals.
/// 83: HostGrant's optional `left_hour`, the game hour the cell's last host
/// left it, sent once with the first grant after the cell stood unhosted, so
/// the new host's engine can judge the cell's reset by it. An 82 peer would
/// misread such a grant.
/// 84: ActorClaim's purpose 4, a crime's witness: an actor this game holds a
/// copy of that the crime of its player was handed to, claimed to react on
/// the claimant's game. An 83 peer would refuse such a claim.
/// 85: JailEscape (MsgType 90, wire id 98): the escape the prisoner's own
/// game ran (SetEscaping's escape, fn 40660), so the server ends that hold's
/// term on the record. An 84 peer has no wire id 98.
/// 86: Arrest's optional `outfit`, the jail outfit the arrested player's own
/// engine put on it in the arrest (InventoryChanges::InitOutfitItems, which
/// raises no container event), each base once with its count, so the record
/// holds what the engine dressed the prisoner in. An 85 peer would misread
/// every Arrest.
/// 87: WordWall (MsgType 69) retired: wire id 77 is the dead row
/// ReservedWordWall, MsgType 69 names nothing, and a client's report is
/// refused by its direction. An 86 peer's word wall report is refused.
/// 88: HostedActorState's optional `furniture` and `furniture_marker`, the
/// furniture the actor occupies on the simulator's engine and its marker,
/// so another game's copy holds the furniture its relayed lean or seat
/// shows (ADR-063). An 87 peer would misread every HostedActorState.
/// 89: PlayerBowShot's optional `world_or_cell`, the worldspace or interior
/// cell the shooter's game held the shooter in at the shot, the frame its
/// launch's origin is in, so the server measures that origin only against a
/// recorded place in the same frame (ADR-079). An 88 peer would misread every
/// PlayerBowShot.
/// 90: Activate's optional `merchant`, a barter's hold of its merchant's
/// container; ScriptCall's `landed` also on an ObjectReference.Reset of a
/// container the sender holds, its contents after the engine's reset; and
/// CreateActorProps' optional `vendor_reset_day`, a merchant's container's
/// recorded restock day (ADR-063). An 89 peer would misread every Activate.
/// Within 90 (none of it shipped before): Activate's optional `contents`, the
/// opener's engine's contents of a container on its first activation, which
/// the server records when it holds no record of the container, since it
/// never rolls a container's contents (ADR-063); Activate's byte cap grows
/// from 64 to 3 KiB for them.
/// 91: QuestStage's optional `cell`, the place of a seat's world-caused stage
/// report, the cell its root ran in, so the server relays a stage that names
/// no acting player with no acting player to the games that have that cell
/// loaded when the reporter hosts it (ADR-063). A 90 peer would misread every
/// QuestStage.
/// 92: ActorSpeech's optional `speaker`, the reference that speaks a line when
/// it is no actor (a marker a scene's alias forces), with `idx` u32::MAX, so
/// the host of the reference's cell relays the line its engine voiced to
/// every other game that has the cell loaded (ADR-063). A 91 peer would
/// misread every ActorSpeech.
/// 93: ScriptCall's optional `cell`, the place of a call a scene's own
/// fragment made of a row that renders on its game's own player's screen
/// alone, the cell that player stands in, so the server serves the call to
/// every other game that has that cell loaded when the reporter hosts it at
/// the epoch, each running it on its own player (ADR-063). A 92 peer would
/// misread every ScriptCall.
/// 94: ScriptState's optional `madeFor` and `pre` and ScriptStateApply's
/// optional `pre`, `made` and `doneFor` (ADR-097 decision 2): a world
/// object's one-time work is the player's whose visit taught that player
/// something it keeps; the owner's record at the visit's end names the player
/// and the fields' values before the visit, and the server's serve carries
/// the two images and the players done. A 93 peer would misread every
/// ScriptState and ScriptStateApply. ScriptStateOverride (MsgType 89)
/// retires with them: wire id 97 is the dead row ReservedScriptStateOverride,
/// MsgType 89 names nothing, and the server sends none.
/// MsgTypes 84 to 90 (wire ids 92 to 98) are all built here; none is held.
/// 95: JailTerm's `cleared`, the server's own end of a player's jail term
/// (a crime state put back to clean): the player's game drops the term it
/// keeps and runs the engine's own clear. A 94 peer would misread every
/// JailTerm.
/// 96: ActorSpeech's optional `cell` and `pos`, the place of a line a
/// reference made in play speaks (an XMarker a quest's alias creates), whose
/// form id names nothing on another game, so the host of that cell relays the
/// line its engine voiced to every other game that has the cell loaded, each
/// saying it on a marker it places there (ADR-063). A 95 peer would misread
/// every ActorSpeech.
pub const SCHEMA_VERSION: u16 = 96;

/// Capacities. Strings are in UTF-8 bytes, sequences in elements. Named so
/// the reason for each number is greppable.
pub mod cap {
    /// A player, item or actor name.
    pub const NAME: usize = 256;
    /// Mods in a load-order hash list.
    pub const MODS: usize = 255;
    /// Items in one M0 inventory delta; larger changes are split by the sender.
    pub const INVENTORY_DELTA: usize = 32;
    /// Active effects reported in one M0 record message.
    pub const EFFECTS: usize = 24;
    /// A path inside the game's archives (Windows MAX_PATH).
    pub const TEXTURE_PATH: usize = 260;
    /// Head parts on one character (a Nord in the lab has 8).
    pub const HEADPARTS: usize = 64;
    /// Face morph values (the engine has 19).
    pub const FACE_OPTIONS: usize = 64;
    /// Face preset values (the engine has 4).
    pub const FACE_PRESETS: usize = 16;
    /// Tint layers on one character (a Nord in the lab has 34).
    pub const TINTS: usize = 128;
    /// Stacks in one inventory: a merchant chest, not just a player.
    pub const INVENTORY: usize = 4096;
    /// Spells one actor knows.
    pub const SPELLS: usize = 2048;
    /// Favorites one player keeps, items and magic: far past what the
    /// inventory and magic menus show a player at once.
    pub const FAVORITES: usize = 128;
    /// Sighted actors one host names in one report:
    /// a village's residents and visitors at once, with room.
    pub const ACTOR_SIGHTINGS: usize = 64;
    /// Fates in one message (ADR-049): the game-file
    /// actors of the cells a player's engine is about to attach, with room.
    pub const ACTOR_FATES: usize = 64;
    /// Worn items the server's outfit roll put on one actor.
    pub const FATE_WORN: usize = 32;
    /// Inventory rows the server's container roll put in one actor's record
    /// apart from the worn items: a bandit's loot is a
    /// handful; a vendor's wares sit in its chest, not on it. Sixty-four
    /// fates of thirty-two rows keep ActorFate's bound at 32 KiB.
    pub const FATE_INV: usize = 32;
    /// Leveled templates one NPC resolves through.
    pub const TEMPLATE_CHAIN: usize = 64;
    /// Races a server restricts to listed profiles (Skyrim.esm has 99 RACE
    /// records, ten of them playable; a mod list's custom races are a few).
    pub const RACES: usize = 128;
    /// Forms in one list of a player's race overlay (ADR-068:
    /// the spells, shouts or items a worn race's scripts added; the
    /// werewolf's level abilities, its howl and WolfSkinFXArmor are a few),
    /// the client's own bound (sync/raceOverlay.ts).
    pub const OVERLAY_FORMS: usize = 64;
    /// Looks one actor's CreateActor serves (the Undead FX build):
    /// the server keeps at most
    /// this many per actor (wire-rules actor_looks::LOOKS_KEPT), as the
    /// client does (LOOKS_MAX, objectAnimationService.ts).
    pub const LOOKS: usize = 8;
    /// Node overrides on one reference.
    pub const NODES: usize = 256;
    /// A node name in a model.
    pub const NODE_NAME: usize = 128;
    /// A property, event-source or function name.
    pub const PROP_NAME: usize = 256;
    /// A property value as JSON text.
    pub const PROP_JSON: usize = 64 * 1024;
    /// A record type code, for example `"NPC_"`.
    pub const RECORD_TYPE: usize = 16;
    /// A behavior graph event name.
    pub const ANIM_EVENT: usize = 128;
    /// Packed behavior graph variables of one kind.
    pub const ANIM_VARS: usize = 8 * 1024;
    /// A movement run mode.
    pub const RUN_MODE: usize = 32;
    /// A custom packet, JSON text.
    pub const CUSTOM_PACKET_JSON: usize = 1024 * 1024;
    /// A RaceMenu preset, JSON text: under the
    /// transport's 256 KiB from a client, until a sculpted preset measured in
    /// the lab sets it.
    pub const RACEMENU_PRESET: usize = 192 * 1024;
    /// Actor values the engine has (CommonLibSSE-NG
    /// include/RE/A/ActorValues.h, 0 to 163).
    pub const ACTOR_VALUES: usize = 164;
    /// Skills in the player's progress (PlayerSkills::Skills::kTotal).
    pub const SKILLS: usize = 18;
    /// Effects running on one actor (wire-rules magic::MAX_EFFECTS).
    pub const MAGIC_EFFECTS: usize = 32;
    /// Players one hosted actor's detection is reported for: the players whose
    /// figure the host's game
    /// loads, a server's few, with room.
    pub const PLAYERS_DETECTED: usize = 16;
    /// Globals the server keeps per player (Apocalypse's 55 with room for more
    /// mods).
    pub const PLAYER_GLOBALS: usize = 256;
    /// Bases one PlacedRequest asks for: wire-rules placements' MAX_OBJECTS
    /// (Raise Wall's two, with room for a cage's walls).
    pub const PLACED_BASES: usize = 8;
    /// Skill uses one SkillUse carries: one per skill, the eighteen skills.
    pub const SKILL_USES: usize = 18;
    /// The most perks one PerkState carries (Skyrim's trees
    /// hold 251 ranks).
    pub const PERKS: usize = 512;
    /// Quests whose stages are the world's (the server's `sharedQuests` list,
    /// Riverwood's first).
    pub const SHARED_QUESTS: usize = 256;
    /// The stages one run word names whose fragments the engine runs with it
    /// (ADR-068 rung 5): stage 0 and the start-up stages, or
    /// the shut-down stages; a quest flags one or two (Skyrim.esm).
    pub const WORD_STAGES: usize = 16;
    /// A report's root frame (ADR-068 rung 5), a script and
    /// one of its functions, "<Script>.<Function>": two [`PAPYRUS_NAME`]s
    /// and the dot between them.
    pub const QUEST_ROOT: usize = 2 * PAPYRUS_NAME + 1;
    /// Actor values one actor's running buffs touch: two per effect at most
    /// (a dual value modifier's second).
    pub const EFFECT_MODIFIERS: usize = 2 * MAGIC_EFFECTS;
    /// A gamemode event name.
    pub const EVENT_NAME: usize = 256;
    /// Arguments of one gamemode event.
    pub const EVENT_ARGS: usize = 64;
    /// One gamemode event argument, JSON text.
    pub const EVENT_ARG_JSON: usize = 64 * 1024;
    /// A console command name.
    pub const CONSOLE_COMMAND: usize = 64;
    /// A console reply's line.
    pub const CONSOLE_OUTPUT: usize = 1024;
    /// Arguments of one console command.
    pub const CONSOLE_ARGS: usize = 32;
    /// One console command argument.
    pub const CONSOLE_ARG: usize = 256;
    /// A Papyrus class, function or type name.
    pub const PAPYRUS_NAME: usize = 128;
    /// Arguments of one delegated Papyrus call.
    pub const SNIPPET_ARGS: usize = 64;
    /// Arguments of one reported native call (ADR-068): the most a
    /// native takes (CommonLibSSE-NG src/RE/N/NativeFunctionBase.cpp:15,
    /// "native supports max 11").
    pub const SCRIPT_CALL_ARGS: usize = 11;
    /// Landings one reported leveled AddItem carries: a use-all list lands
    /// each of its entries, and a
    /// leveled list's entry count is one byte (CommonLibSSE-NG
    /// include/RE/T/TESLeveledList.h:72, `numEntries`, LLCT); the platform
    /// folds the landings by base and never sends more.
    pub const SCRIPT_CALL_LANDED: usize = 255;
    /// The jail outfit one arrest reports (Arrest's `outfit`): an outfit's
    /// INAM list is at most six forms in the masters (Skyrim.esm's 481 OTFT
    /// records, Dawnguard's, HearthFires' and Dragonborn's),
    /// and a leveled entry among them may roll several; each base once.
    pub const ARREST_OUTFIT: usize = 32;
    /// A Papyrus string argument or return value.
    pub const SNIPPET_STRING: usize = 16 * 1024;
    /// Scripts one script record carries (ADR-068 rung 3): the scripts
    /// attached to one reference (the Temple's puzzle lever 0xaa8c3 carries
    /// two). UNMEASURED beyond the
    /// census.
    pub const SCRIPT_OBJECTS: usize = 16;
    /// Variables of one attached script, its chain's total
    /// (GetTotalNumVariables): the largest the save read met,
    /// TrapSwingingWall over MovingTrap over TrapBase, has 52.
    pub const SCRIPT_VARS: usize = 512;
    /// A string variable's value in a script record. UNMEASURED: a save
    /// read's string histogram (rung 3's script-save-trace.js v2.1) sets it.
    pub const SCRIPT_STRING: usize = 1024;
    /// Elements of one array variable: the VM's own bound (CommonLibSSE-NG
    /// include/RE/A/Array.h:69, MAX_SIZE 128).
    pub const SCRIPT_ARRAY: usize = 128;
    /// Players one world object's one-time record names (ADR-097 decision
    /// 2, ScriptStateApply's `done_for`): the players whose visits marked
    /// it, each once. UNMEASURED: the transport's default holds 128 players
    /// at once; the server stops adding past it and says so.
    pub const DONE_FOR: usize = 256;
    /// Behavior graph variables one ScriptStateApply serves for its
    /// reference: the server keeps at most this
    /// many per reference, a new name past them replacing the oldest; the
    /// cobweb's script sets one (fToggleBlend). UNMEASURED.
    pub const GRAPH_VARS: usize = 16;
    /// A world object's animation graph state as its owner's engine saves it
    /// (ADR-065 decision 2):
    /// the frame the engine's own BGSLoadGameSubBuffer::SaveAnimation
    /// (Address Library 1.6.1170 36015) writes at a 3D unload, a version
    /// byte, the data's size as the engine's variable-width value and
    /// TESObjectREFR::SaveAnimation's data (20098, the bytes a save's
    /// kAnimation chunk carries). UNMEASURED: no world object's capture is
    /// read yet; a capture past it is not
    /// sent and its rung 3 replay stands.
    pub const GRAPH_STATE: usize = 8 * 1024;
    /// The same frame as it travels: two lowercase hex characters a byte,
    /// ChangeForm's spelling (the platform's SerializeGraphState hands it so
    /// and the client forwards it as is).
    pub const GRAPH_STATE_HEX: usize = 2 * GRAPH_STATE;
    /// World globals in one WorldGlobal (ADR-068 rung 4): Skyrim.esm's
    /// GLOB records number in the hundreds and a second's diff moves a
    /// handful (UNMEASURED).
    pub const WORLD_GLOBALS: usize = 512;
    /// Keys in one ScriptVariables's watch list, and entries in one (ADR-068
    /// rung 5): the census lists 770 condition-read keys in the
    /// five masters, so
    /// a login sends the watch in several messages; a second's report moves
    /// a handful. UNMEASURED past the census.
    pub const SCRIPT_VARIABLES: usize = 256;
    /// Entries in one gamemode code list.
    pub const GAMEMODE_ENTRIES: usize = 256;
    /// One gamemode function's JavaScript source.
    pub const GAMEMODE_SOURCE: usize = 256 * 1024;
    /// Gamemode properties on one form.
    pub const CUSTOM_PROPS: usize = 256;
    /// A change-form record's body as the engine packs it (ADR-065): the
    /// research note's largest
    /// actor record is 4,795 bytes (an ACHR at kDying with its process
    /// block), so 64 KiB holds a record with its inventory many times over
    /// and still stops a flood at the shape.
    pub const CHANGE_FORM_BODY: usize = 65536;
    /// The same body as it travels: two lowercase hex characters a byte, the
    /// spelling the native's serializer hands the client and the client
    /// forwards as is (the JSON form and the wire's are one string).
    pub const CHANGE_FORM_BODY_HEX: usize = 2 * CHANGE_FORM_BODY;
    /// Remap rows one record carries: the type-0 ids its body names
    /// (Sven's kDead record had 152 ids, 103 of them portable).
    pub const CHANGE_FORM_REMAP: usize = 256;
    /// Body poses one prop sample carries (ADR-071 decision 6,
    /// PropTransform v2): a humanoid's ragdoll has 19 bodies, 18 bones and
    /// the weapon (fitsIn64 true); creatures
    /// and multi-body world objects are unread, so 64 with room.
    pub const PROP_BONES: usize = 64;
    /// Effects of one created form: a brewed potion's are the effects its
    /// ingredients share, and three ingredients of four effects each share
    /// at most six (twelve slots, two to an effect); an enchantment made at
    /// the enchanter joins at most two known enchantments (the Extra Effect
    /// perk), each with its own list, whose longest in the masters is unread
    /// (UNMEASURED). Eight holds a potion's six and two enchantments of four;
    /// a form past it is not sent and its stack stays the crafter's seat's
    /// alone.
    pub const CREATED_EFFECTS: usize = 8;
    /// Stacks one crafting report names on each side: a sitting's distinct
    /// inputs and products, a forge's or a lab's run of several recipes; the
    /// client sends a longer sitting as several reports, each standing alone.
    pub const CRAFT_ROWS: usize = 64;
    /// Enchantments one crafting report teaches: a disenchant destroys one
    /// stack's item and teaches its game-file enchantment or that
    /// enchantment's base, two per lost stack at most (assumes the engine's
    /// disenchant teaches nothing more).
    pub const CRAFT_LEARNED: usize = 2 * CRAFT_ROWS;
    /// References one prop claim names (PropClaim v2): one for a touch, an
    /// impact's bodies for rung 3; the Riverwood cart's blast moved at most
    /// eight with every item Dynamic, so 16 with room.
    pub const PROP_CLAIM_REFRS: usize = 16;
}

/// Newtype over an engine form id. Validated against the server's load order
/// before it is used as a key anywhere.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[cfg_attr(feature = "arbitrary", derive(arbitrary::Arbitrary))]
pub struct FormId(pub u32);

/// Server-assigned client id; never client-supplied.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[cfg_attr(feature = "arbitrary", derive(arbitrary::Arbitrary))]
pub struct ClientId(pub u64);

/// Position and rotation in engine units. Bounds are enforced in
/// `wire-validate`, not here; this type only has to be representable.
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
#[cfg_attr(feature = "arbitrary", derive(arbitrary::Arbitrary))]
pub struct Transform {
    /// World x, engine units.
    pub x: f32,
    /// World y, engine units.
    pub y: f32,
    /// World z, engine units.
    pub z: f32,
    /// Heading, radians.
    pub yaw: f32,
    /// Look pitch, radians.
    pub pitch: f32,
}

/// Session family, client to server, rung R0: the server decides everything
/// about a session. Sent once per connection; a second `Hello` on a live
/// connection is a protocol error the server closes on. Reason codes:
/// `E_VAL_SCHEMA_VERSION`.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[cfg_attr(feature = "arbitrary", derive(arbitrary::Arbitrary))]
pub struct Hello {
    /// Must equal [`SCHEMA_VERSION`].
    pub schema_version: u16,
    /// Build number of the client stack, compared against the server's allowlist.
    pub client_build: u32,
    /// Hash per mod in load order; the server compares against its own.
    pub mod_hashes: Vec<u64, { cap::MODS }>,
    /// Display name the player asked for; the server may rename.
    pub name: String<{ cap::NAME }>,
}

/// Intent family, client to server, rung R1. Sent at the client's sample rate
/// on the Unreliable channel; safe to receive twice: the newest `seq` wins and
/// anything not newer than the last accepted sample is dropped. Reason codes:
/// `E_VAL_NONFINITE`, `E_VAL_OUT_OF_WORLD`, `E_VAL_SEQ_REPLAY`, `E_VAL_RATE`.
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
#[cfg_attr(feature = "arbitrary", derive(arbitrary::Arbitrary))]
pub struct MovementSample {
    /// Monotonic per client; the validator drops anything not newer.
    pub seq: u32,
    /// The actor moved; ownership is checked by the server, not here.
    pub actor: FormId,
    /// Where the actor is now.
    pub transform: Transform,
    /// Running flag as the engine reports it.
    pub run: bool,
    /// Sneaking flag as the engine reports it.
    pub sneak: bool,
}

/// Intent family, client to server, rung R1. Rides ReliableUnordered, so it
/// may arrive out of order; idempotent on `seq` inside a 64-wide replay
/// window. Reason codes: `E_VAL_SEQ_REPLAY`, `E_VAL_RATE`.
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
#[cfg_attr(feature = "arbitrary", derive(arbitrary::Arbitrary))]
pub struct HitIntent {
    /// Per-client hit counter; a repeat inside the window is dropped.
    pub seq: u32,
    /// Who swung.
    pub attacker: FormId,
    /// Who was hit, as the client saw it; the server re-checks range and angle.
    pub target: FormId,
    /// Weapon form used, or the unarmed form.
    pub weapon: FormId,
    /// Power attack flag.
    pub power_attack: bool,
    /// Client's estimate of when it saw the hit, for lag compensation.
    pub client_time_ms: u32,
}

/// One inventory change. Positive count adds, negative removes; the server
/// decides whether it happens (R0). A zero count is invalid
/// (`E_VAL_ZERO_DELTA`).
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
#[cfg_attr(feature = "arbitrary", derive(arbitrary::Arbitrary))]
pub struct ItemDelta {
    /// The item form.
    pub item: FormId,
    /// Signed count; never zero.
    pub count: i32,
}

/// Record family, host client to server, rung R2: the cell host reports an
/// NPC it simulates. Rides ReliableUnordered; the server keeps the latest per
/// actor, so a duplicate is harmless. Reason codes: `E_VAL_NONFINITE`,
/// `E_VAL_OUT_OF_WORLD`, `E_VAL_ZERO_DELTA`.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[cfg_attr(feature = "arbitrary", derive(arbitrary::Arbitrary))]
pub struct ReservedHostedActorState {
    /// The NPC.
    pub actor: FormId,
    /// Where the host's engine has it.
    pub transform: Transform,
    /// Current health as the host's engine has it.
    pub health: f32,
    /// Inventory changes since the last report.
    pub inventory_delta: Vec<ItemDelta, { cap::INVENTORY_DELTA }>,
}

/// Which way a message may travel.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Direction {
    /// Only a client sends it.
    ClientToServer,
    /// Only the server sends it.
    ServerToClient,
    /// Either sends it (SkyMP relays these, or sends its own).
    Both,
}

/// Every message on the wire. Variant order is the id; append only.
///
/// The variants differ a lot in size (CreateActor's props against a
/// DestroyActor's one index), and wire types carry no `Box` (wire rules), so
/// the lint is silenced for that reason only; the large collections inside
/// are heap backed, so no value is large.
#[allow(clippy::large_enum_variant)]
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[cfg_attr(feature = "arbitrary", derive(arbitrary::Arbitrary))]
#[non_exhaustive]
pub enum Message {
    /// Id 0: Client to server, R0. See [`Hello`].
    Hello(Hello),
    /// Id 1: Server to client, R0. Answers `Hello`; sent once per connection.
    Welcome {
        /// The id the server will use for this client.
        client_id: ClientId,
        /// Server clock at send time, milliseconds.
        server_time_ms: u64,
    },
    /// Id 2: Server to client, R0. Why the server is dropping the connection;
    /// the code is a `wire-transport` reason code. Sent at most once.
    Refuse {
        /// Reason code.
        reason: u16,
    },
    /// Id 3: Client to server, R1. See [`MovementSample`].
    Movement(MovementSample),
    /// Id 4: Client to server, R1. See [`HitIntent`].
    Hit(HitIntent),
    /// Id 5: the M0 row for a host's NPC state, reserved and dead (the state
    /// travels as the family message
    /// [`skymp::HostedActorState`], MsgType 53; ADR-012 keeps the id). See
    /// [`ReservedHostedActorState`].
    ReservedHostedActor(ReservedHostedActorState),
    /// Id 6: Server to clients, R0 output: one applied inventory change for
    /// clients to render. The server sends each applied delta exactly once
    /// over ReliableUnordered; clients apply what they receive.
    InventoryApply {
        /// Whose inventory.
        owner: FormId,
        /// The change.
        delta: ItemDelta,
    },
    /// Id 7: the M0 reserved grant, `{ cell }`, never sent; kept dead so the
    /// ids stay (ADR-012). The cell-host verb's grant is [`Message::HostGrant`],
    /// id 56, in the SkyMP family's shape.
    ReservedHostGrant {
        /// The cell form.
        cell: FormId,
    },
    /// Id 8: the M0 reserved release, the same way; the verb's is
    /// [`Message::HostRelease`], id 57.
    ReservedHostRelease {
        /// The cell form.
        cell: FormId,
    },
    /// 9, MsgType 1. See [`skymp::CustomPacket`].
    CustomPacket(skymp::CustomPacket),
    /// 10, MsgType 2. See [`skymp::UpdateMovement`].
    UpdateMovement(skymp::UpdateMovement),
    /// 11, MsgType 3. See [`skymp::UpdateAnimation`].
    UpdateAnimation(skymp::UpdateAnimation),
    /// 12, MsgType 4. See [`skymp::UpdateAppearance`].
    UpdateAppearance(skymp::UpdateAppearance),
    /// 13, MsgType 5. See [`skymp::UpdateEquipment`].
    UpdateEquipment(skymp::UpdateEquipment),
    /// 14, MsgType 6. See [`skymp::Activate`].
    Activate(skymp::Activate),
    /// 15, MsgType 7. See [`skymp::UpdateProperty`].
    UpdateProperty(skymp::UpdateProperty),
    /// 16, MsgType 8. See [`skymp::PutItem`].
    PutItem(skymp::PutItem),
    /// 17, MsgType 9. See [`skymp::TakeItem`].
    TakeItem(skymp::TakeItem),
    /// 18, MsgType 10. See [`skymp::FinishSpSnippet`].
    FinishSpSnippet(skymp::FinishSpSnippet),
    /// 19, MsgType 11. See [`skymp::OnEquip`].
    OnEquip(skymp::OnEquip),
    /// 20, MsgType 12. See [`skymp::ConsoleCommand`].
    ConsoleCommand(skymp::ConsoleCommand),
    /// 21, MsgType 13. See [`skymp::CraftItem`].
    CraftItem(skymp::CraftItem),
    /// 22, MsgType 14. See [`skymp::Host`].
    Host(skymp::Host),
    /// 23, MsgType 15. See [`skymp::CustomEvent`].
    CustomEvent(skymp::CustomEvent),
    /// 24, MsgType 16. See [`skymp::ChangeValues`].
    ChangeValues(skymp::ChangeValues),
    /// 25, MsgType 17. See [`skymp::OnHit`].
    OnHit(skymp::OnHit),
    /// 26, MsgType 18. See [`skymp::DeathStateContainer`].
    DeathStateContainer(skymp::DeathStateContainer),
    /// 27, MsgType 19. See [`skymp::DropItem`].
    DropItem(skymp::DropItem),
    /// 28, MsgType 20. See [`skymp::Teleport`].
    Teleport(skymp::Teleport),
    /// 29, MsgType 21. See [`skymp::OpenContainer`].
    OpenContainer(skymp::OpenContainer),
    /// 30, MsgType 22. See [`skymp::PlayerBowShot`].
    PlayerBowShot(skymp::PlayerBowShot),
    /// 31, MsgType 23. See [`skymp::SpellCast`].
    SpellCast(skymp::SpellCast),
    /// 32, MsgType 24. See [`skymp::UpdateAnimVariables`].
    UpdateAnimVariables(skymp::UpdateAnimVariables),
    /// 33, MsgType 25. See [`skymp::DestroyActor`].
    DestroyActor(skymp::DestroyActor),
    /// 34, MsgType 26. See [`skymp::HostStart`].
    HostStart(skymp::HostStart),
    /// 35, MsgType 27. See [`skymp::HostStop`].
    HostStop(skymp::HostStop),
    /// 36, MsgType 28. See [`skymp::SetInventory`].
    SetInventory(skymp::SetInventory),
    /// 37, MsgType 29. See [`skymp::SetRaceMenuOpen`].
    SetRaceMenuOpen(skymp::SetRaceMenuOpen),
    /// 38, MsgType 30. See [`skymp::SpSnippet`].
    SpSnippet(skymp::SpSnippet),
    /// 39, MsgType 31. See [`skymp::Teleport2`].
    Teleport2(skymp::Teleport2),
    /// 40, MsgType 32. See [`skymp::UpdateGamemodeData`].
    UpdateGamemodeData(skymp::UpdateGamemodeData),
    /// 41, MsgType 33. See [`skymp::CreateActor`].
    CreateActor(skymp::CreateActor),
    /// 42, MsgType 34. See [`skymp::SetGameTime`].
    SetGameTime(skymp::SetGameTime),
    /// 43, MsgType 35. See [`skymp::RestIntent`].
    RestIntent(skymp::RestIntent),
    /// 44, MsgType 36. See [`skymp::MapMarkerDiscovered`].
    MapMarkerDiscovered(skymp::MapMarkerDiscovered),
    /// 45, MsgType 37. See [`skymp::IngredientEffectsKnown`].
    IngredientEffectsKnown(skymp::IngredientEffectsKnown),
    /// 46, MsgType 38. See [`skymp::Favorites`].
    Favorites(skymp::Favorites),
    /// 47, MsgType 39. See [`skymp::RaceMenuPreset`].
    RaceMenuPreset(skymp::RaceMenuPreset),
    /// 48, MsgType 40. See [`skymp::ActorValues`].
    ActorValues(skymp::ActorValues),
    /// 49, MsgType 41. See [`skymp::ConsoleOutput`].
    ConsoleOutput(skymp::ConsoleOutput),
    /// 50, MsgType 42. See [`skymp::ArrowShot`].
    ArrowShot(skymp::ArrowShot),
    /// 51, MsgType 43. See [`skymp::MagicEffects`].
    MagicEffects(skymp::MagicEffects),
    /// 52, MsgType 44. See [`skymp::UpdateAction`].
    UpdateAction(skymp::UpdateAction),
    /// 53, MsgType 45. See [`skymp::PlayerGlobals`].
    PlayerGlobals(skymp::PlayerGlobals),
    /// 54, MsgType 46. See [`skymp::ActorJump`].
    ActorJump(skymp::ActorJump),
    /// 55, MsgType 47. See [`skymp::CellLoaded`].
    CellLoaded(skymp::CellLoaded),
    /// 56, MsgType 48. See [`skymp::HostGrant`].
    HostGrant(skymp::HostGrant),
    /// 57, MsgType 49. See [`skymp::HostRelease`].
    HostRelease(skymp::HostRelease),
    /// 58, MsgType 50. See [`skymp::ActorSightings`].
    ActorSightings(skymp::ActorSightings),
    /// 59, MsgType 51. See [`skymp::ActorFate`].
    ActorFate(skymp::ActorFate),
    /// 60, MsgType 52. See [`skymp::ActorDeath`].
    ActorDeath(skymp::ActorDeath),
    /// 61, MsgType 53. See [`skymp::HostedActorState`].
    HostedActorState(skymp::HostedActorState),
    /// 62, MsgType 54. See [`skymp::ActorSpeech`].
    ActorSpeech(skymp::ActorSpeech),
    /// 63, MsgType 55. See [`skymp::DamageCause`].
    DamageCause(skymp::DamageCause),
    /// 64, MsgType 56. See [`skymp::ActorClaim`].
    ActorClaim(skymp::ActorClaim),
    /// 65, MsgType 57. See [`skymp::QuestStage`].
    QuestStage(skymp::QuestStage),
    /// 66, MsgType 58. See [`skymp::PropTransform`].
    PropTransform(skymp::PropTransform),
    /// 67, MsgType 59. See [`skymp::PropClaim`].
    PropClaim(skymp::PropClaim),
    /// 68, MsgType 60. See [`skymp::PropOwner`].
    PropOwner(skymp::PropOwner),
    /// 69, MsgType 61. See [`skymp::PlacedRequest`].
    PlacedRequest(skymp::PlacedRequest),
    /// 70, MsgType 62. See [`skymp::PlacedReport`].
    PlacedReport(skymp::PlacedReport),
    /// 71, MsgType 63. See [`skymp::SkillUse`].
    SkillUse(skymp::SkillUse),
    /// 72, MsgType 64. See [`skymp::LockReport`].
    LockReport(skymp::LockReport),
    /// 73, MsgType 65. See [`skymp::LockPrompt`].
    LockPrompt(skymp::LockPrompt),
    /// 74, MsgType 66. See [`skymp::SetWeather`].
    SetWeather(skymp::SetWeather),
    /// 75, MsgType 67. See [`skymp::PerkPick`].
    PerkPick(skymp::PerkPick),
    /// 76, MsgType 68. See [`skymp::PerkState`].
    PerkState(skymp::PerkState),
    /// 77: the word wall report MsgType 69 was, retired at SCHEMA_VERSION 87
    /// (a wall's word is the wall script's own TeachWord); kept dead so the
    /// ids stay (ADR-012), never sent.
    ReservedWordWall {
        /// The wall trigger's reference id it named.
        wall: u32,
    },
    /// 78, MsgType 70. See [`skymp::RelayedActivation`].
    RelayedActivation(skymp::RelayedActivation),
    /// 79, MsgType 71. See [`skymp::ObjectAnimation`].
    ObjectAnimation(skymp::ObjectAnimation),
    /// 80, MsgType 72. See [`skymp::ChangeForm`].
    ChangeForm(skymp::ChangeForm),
    /// 81, MsgType 73. See [`skymp::ChangeFormAck`].
    ChangeFormAck(skymp::ChangeFormAck),
    /// 82, MsgType 74. See [`skymp::ChangeFormApply`].
    ChangeFormApply(skymp::ChangeFormApply),
    /// 83, MsgType 75. See [`skymp::ScriptCall`].
    ScriptCall(skymp::ScriptCall),
    /// 84, MsgType 76 (ADR-068 rung 3; the id held for it while
    /// DestructionStage, 78, was built first). See [`skymp::ScriptState`].
    ScriptState(skymp::ScriptState),
    /// 85, MsgType 77 (ADR-068 rung 3, held the same way). See
    /// [`skymp::ScriptStateApply`].
    ScriptStateApply(skymp::ScriptStateApply),
    /// 86, MsgType 78. See [`skymp::DestructionStage`].
    DestructionStage(skymp::DestructionStage),
    /// 87, MsgType 79 (ADR-068 rung 4). See [`skymp::AliasFill`].
    AliasFill(skymp::AliasFill),
    /// 88, MsgType 80 (ADR-068 rung 4). See [`skymp::WorldGlobal`].
    WorldGlobal(skymp::WorldGlobal),
    /// 89, MsgType 81 (ADR-068 rung 5). See [`skymp::ScriptVariables`].
    ScriptVariables(skymp::ScriptVariables),
    /// 90, MsgType 82. See [`skymp::OwnHeadParts`].
    OwnHeadParts(skymp::OwnHeadParts),
    /// 91, MsgType 83. See
    /// [`skymp::Summon`].
    Summon(skymp::Summon),
    /// 92, MsgType 84 (crafting). See [`skymp::CraftReport`].
    CraftReport(skymp::CraftReport),
    /// 93, MsgType 85. See [`skymp::PushActor`].
    PushActor(skymp::PushActor),
    /// 94, MsgType 86. See [`skymp::Arrest`].
    Arrest(skymp::Arrest),
    /// 95, MsgType 87. See [`skymp::CrimeGold`].
    CrimeGold(skymp::CrimeGold),
    /// 96, MsgType 88. See [`skymp::JailTerm`].
    JailTerm(skymp::JailTerm),
    /// 97: the script override MsgType 89 was, retired at SCHEMA_VERSION 94
    /// (a world object's one-time work is the player's whose visit taught it,
    /// ADR-097 decision 2, in place of a put-back by name); kept dead so the
    /// ids stay (ADR-012), never sent.
    ReservedScriptStateOverride {
        /// The world object's reference id it named.
        refr_id: u32,
    },
    /// 98, MsgType 90. See [`skymp::JailEscape`].
    JailEscape(skymp::JailEscape),
}

/// One row per wire id: name, SkyMP MsgType (0 for the M0 family), the byte
/// cap the codec enforces before decoding, and the direction.
struct Row {
    name: &'static str,
    msg_type: u8,
    max_len: usize,
    direction: Direction,
}

const KIB: usize = 1024;
const MIB: usize = 1024 * 1024;

const fn row(name: &'static str, msg_type: u8, max_len: usize, direction: Direction) -> Row {
    Row {
        name,
        msg_type,
        max_len,
        direction,
    }
}

use Direction::{Both, ClientToServer as C2S, ServerToClient as S2C};

/// The table, indexed by wire id. Byte caps are the largest legal encoding
/// with room to spare, from the capacities above, where a size test pins
/// it; the transport's own per-direction cap (smaller from clients) applies
/// on top. The inventory-carrying messages are the exception, their caps
/// below the product of their capacities: a stack at its caps is 877 bytes
/// since SCHEMA_VERSION 65 (the name and three created forms at theirs, and
/// the owner), so cap::INVENTORY's 4096 such stacks would take 3.6 MB, past
/// SetInventory's and RelayedActivation's 2 MiB, CreateActor's two
/// inventories past every cap, and UpdateEquipment past the 256 KiB the
/// transport takes from a client. No real inventory nears it (a merchant's
/// chest holds hundreds of stacks of a few dozen bytes each), and a message
/// past its cap is refused at its encode, whole, never truncated.
const TABLE: [Row; 99] = [
    row("Hello", 0, 4 * KIB, C2S),
    row("Welcome", 0, 32, S2C),
    row("Refuse", 0, 8, S2C),
    row("Movement", 0, 64, C2S),
    row("Hit", 0, 64, C2S),
    row("ReservedHostedActor", 0, KIB, C2S),
    row("InventoryApply", 0, 32, S2C),
    row("ReservedHostGrant", 0, 16, S2C),
    row("ReservedHostRelease", 0, 16, S2C),
    row("CustomPacket", 1, MIB + 16, Both),
    row("UpdateMovement", 2, 256, Both),
    row("UpdateAnimation", 3, 256, Both),
    row("UpdateAppearance", 4, 64 * KIB, Both),
    row("UpdateEquipment", 5, 256 * KIB, Both),
    // two ten-byte varints, the flag, an entry, a merchant, and since
    // SCHEMA_VERSION 90 a container's contents at SCRIPT_CALL_LANDED's 255
    // entries of ten bytes (2,588 bytes at the longest, pinned by
    // an_entry_rides_inside_its_messages_byte_caps)
    row("Activate", 6, 3 * KIB, C2S),
    row("UpdateProperty", 7, 65 * KIB, S2C),
    // the stack's id, count and target, its extras with the name at its
    // cap, and since SCHEMA_VERSION 61 three created forms at their caps
    // (877 bytes at the longest, pinned by
    // a_stack_with_its_created_forms_fits_its_messages_byte_caps)
    row("PutItem", 8, KIB, C2S),
    row("TakeItem", 9, KIB, C2S),
    row("FinishSpSnippet", 10, 17 * KIB, C2S),
    // the base, and since SCHEMA_VERSION 61 a brewed potion's definition at
    // its caps (193 bytes at the longest, pinned by the same test)
    row("OnEquip", 11, 256, C2S),
    row("ConsoleCommand", 12, 16 * KIB, C2S),
    row("CraftItem", 13, 64 * KIB, C2S),
    row("Host", 14, 16, C2S),
    row("CustomEvent", 15, 256 * KIB, C2S),
    row("ChangeValues", 16, 32, Both),
    row("OnHit", 17, 64, C2S),
    row("DeathStateContainer", 18, 66 * KIB, S2C),
    // the base and the count, since SCHEMA_VERSION 63 a put's extras and
    // three created forms, and since 66 the owner (pinned by the same test as
    // PutItem's)
    row("DropItem", 19, KIB, C2S),
    row("Teleport", 20, 64, S2C),
    row("OpenContainer", 21, 16, S2C),
    row("PlayerBowShot", 22, 64, C2S),
    row("SpellCast", 23, 32 * KIB, Both),
    row("UpdateAnimVariables", 24, 32 * KIB, Both),
    row("DestroyActor", 25, 16, S2C),
    row("HostStart", 26, 16, S2C),
    row("HostStop", 27, 16, S2C),
    row("SetInventory", 28, 2 * MIB, S2C),
    row("SetRaceMenuOpen", 29, 8, S2C),
    row("SpSnippet", 30, MIB, S2C),
    row("Teleport2", 31, 64, S2C),
    row("UpdateGamemodeData", 32, 4 * MIB, S2C),
    row("CreateActor", 33, 2 * MIB, S2C),
    row("SetGameTime", 34, 32, S2C),
    row("RestIntent", 35, 16, C2S),
    row("MapMarkerDiscovered", 36, 16, C2S),
    row("IngredientEffectsKnown", 37, 16, C2S),
    row("Favorites", 38, KIB, Both),
    row("RaceMenuPreset", 39, 200 * KIB, Both),
    row("ActorValues", 40, 2 * KIB, Both),
    row("ConsoleOutput", 41, 2 * KIB, S2C),
    row("ArrowShot", 42, 64, S2C),
    row("MagicEffects", 43, KIB, S2C),
    row("UpdateAction", 44, 32 * KIB, Both),
    row("PlayerGlobals", 45, 4 * KIB, Both),
    row("ActorJump", 46, 16, S2C),
    row("CellLoaded", 47, 16, C2S),
    row("HostGrant", 48, 32, S2C),
    row("HostRelease", 49, 32, S2C),
    row("ActorSightings", 50, 4 * KIB, C2S),
    row("ActorFate", 51, 32 * KIB, S2C),
    row("ActorDeath", 52, KIB, C2S),
    // the tag, the idx, three floats, five ids and three bytes (36 at their
    // widest), and the host's running effects: a presence byte, a one-byte
    // length and 32 ids of five bytes (198 at the caps, pinned by
    // a_hosted_state_with_its_effects_at_the_cap_fits_its_byte_cap, Ownership)
    row("HostedActorState", 53, 512, Both),
    // the tag, the idx, the topic, the info and since SCHEMA_VERSION 92 a
    // speaker at five-byte varints, and since SCHEMA_VERSION 96 a cell and
    // three floats, each optional with its presence byte (41 bytes at the
    // widest)
    row("ActorSpeech", 54, 48, Both),
    row("DamageCause", 55, 32, S2C),
    // an idx, the flag and since SCHEMA_VERSION 47 a purpose, three form ids
    // and a release's why, each with its presence byte: 29 bytes at the caps
    // (ADR-073 step 5a)
    row("ActorClaim", 56, 48, C2S),
    row("QuestStage", 57, 4 * KIB, Both),
    // every id and the sequence at their widest varints, the four vectors,
    // the two flags and 64 bones of 28 bytes (ADR-071 decision 6,
    // SCHEMA_VERSION 46; 1,862 bytes at the longest, pinned by
    // a_prop_sample_and_claim_at_their_longest_fit_their_caps)
    row("PropTransform", 58, 2 * KIB, Both),
    // 16 references at five-byte varints and the touch (83 bytes)
    row("PropClaim", 59, 96, C2S),
    row("PropOwner", 60, 32, S2C),
    row("PlacedRequest", 61, 64, S2C),
    row("PlacedReport", 62, 48, C2S),
    row("SkillUse", 63, 128, C2S),
    // a five-byte refr, the outcome and the broken count, and since ADR-073
    // step 3 an engine write's `locked` and `level`, each behind its presence
    // byte: 12 bytes with the wire id (an_engine_lock_write_fits_its_byte_cap)
    row("LockReport", 64, 16, C2S),
    row("LockPrompt", 65, 8, S2C),
    row("SetWeather", 66, 16, S2C),
    row("PerkPick", 67, 8, C2S),
    row("PerkState", 68, 4 * KIB, S2C),
    row("ReservedWordWall", 0, 8, S2C),
    // a target, a caster and the entry byte (SCHEMA_VERSION 40;
    // 13 bytes at the longest, pinned by wire_id_matches_postcard_variant_index)
    // since SCHEMA_VERSION 60 it may carry the
    // presser's inventory, SetInventory's own shape, so SetInventory's cap
    row("RelayedActivation", 70, 2 * MIB, S2C),
    row("ObjectAnimation", 71, 160, Both),
    // a record's hex body at its cap (128 KiB) plus every remap row at
    // five-byte varints and the scalars, with room
    row("ChangeForm", 72, 136 * KIB, C2S),
    row("ChangeFormAck", 73, 16, S2C),
    row("ChangeFormApply", 74, 136 * KIB, S2C),
    // eleven arguments at SNIPPET_STRING's 16 KiB each, the four names at
    // PAPYRUS_NAME and, since SCHEMA_VERSION 44, 255 landings at ten varint
    // bytes each, since SCHEMA_VERSION 68 an answer at SNIPPET_STRING and
    // since SCHEMA_VERSION 80 a shown frame at GRAPH_STATE_HEX, with room
    // (216,172 bytes at the fullest, pinned by the size test)
    row("ScriptCall", 75, 216 * KIB, C2S),
    // a reference's script record (ADR-068 rung 3): under the 256 KiB
    // the transport takes from a client, with room over the 160 KiB answer
    // the owner's native refuses past (its JSON, which postcard spells
    // shorter); since SCHEMA_VERSION 94 a visit's pre-image beside it, which
    // the owner sends only within 48 KiB of JSON (ADR-097 decision 2); the
    // apply adds the sequence, the view and the two images
    row("ScriptState", 76, 248 * KIB, C2S),
    row("ScriptStateApply", 77, 384 * KIB, S2C),
    // a reference, a stage byte, two flags, the ref state's two words and
    // the object's sequence (ADR-068 rung 4; 16 bytes at the
    // longest, pinned by wire_id_matches_postcard_variant_index)
    row("DestructionStage", 78, 32, Both),
    // a quest, an alias, a reference and a flag (ADR-068 rung 4; 17
    // bytes at the longest)
    row("AliasFill", 79, 32, Both),
    // 512 entries at nine bytes and the scalars (ADR-068 rung 4;
    // 4,617 bytes at the longest)
    row("WorldGlobal", 80, 8 * KIB, Both),
    // 256 watched keys and 256 entries, every name at PAPYRUS_NAME and
    // every number at its widest varint (ADR-068 rung 5; 141,062
    // bytes at the longest, pinned by the size test), under the 256 KiB the
    // transport takes from a client
    row("ScriptVariables", 81, 144 * KIB, Both),
    // a race and 64 parts at five-byte varints, the count and the flag
    // (328 bytes at the longest, pinned by the size test)
    row("OwnHeadParts", 82, 512, C2S),
    // the local id, the base, the effect and the spell at five-byte varints,
    // the two triple floats, the cell, the time and the flag (55 bytes at the
    // longest, pinned by the size test)
    row("Summon", 83, 64, C2S),
    // the bench and since SCHEMA_VERSION 62 the report's seq at five-byte
    // varints, 64 lost and 64 gained stacks at their longest (877 bytes
    // each, three created forms at their caps beside the name's and the
    // owner) and 128 learned enchantments at five-byte varints (112,911
    // bytes at the longest, pinned by the size test), under the 256 KiB the
    // transport takes from a client
    row("CraftReport", 84, 112 * KIB, C2S),
    // two ids at five-byte varints and the force (16 bytes at the longest)
    row("PushActor", 85, 32, C2S),
    // a faction and a sentence at five-byte varints
    row("Arrest", 86, 512, C2S),
    // a faction, two sums and the paid gold at five-byte varints
    row("CrimeGold", 87, 32, C2S),
    // a faction at a five-byte varint, the end's four bytes and the two flags
    row("JailTerm", 88, 16, S2C),
    row("ReservedScriptStateOverride", 0, 8, S2C),
    // a faction at a five-byte varint
    row("JailEscape", 90, 16, C2S),
];

/// Wire ids in use: one past the last variant, the table's length, so a row
/// added to the table is a wire id the decode takes.
#[allow(clippy::as_conversions)]
pub const WIRE_IDS: u32 = TABLE.len() as u32;
#[allow(clippy::as_conversions)]
const _: () = assert!(WIRE_IDS as usize == TABLE.len(), "WIRE_IDS is the table's length");

/// The wire id of the first SkyMP variant; `wire id = MsgType + SKYMP_OFFSET`.
pub const SKYMP_OFFSET: u32 = 8;

/// The largest byte cap of any message: nothing longer is ever decoded.
pub const MAX_ENCODED_LEN: usize = 4 * MIB;

impl Message {
    /// Largest encoding of any message; inputs longer than this are refused
    /// before decoding (the per-variant cap is [`Message::max_len`]).
    pub const MAX_ENCODED_LEN: usize = MAX_ENCODED_LEN;

    /// The byte cap for the variant with this wire id, or `None` for an id
    /// that names no variant.
    pub fn max_len(wire_id: u32) -> Option<usize> {
        usize::try_from(wire_id)
            .ok()
            .and_then(|i| TABLE.get(i))
            .map(|r| r.max_len)
    }

    /// This message's wire id: its variant's position.
    pub fn wire_id(&self) -> u32 {
        match self {
            Message::Hello(_) => 0,
            Message::Welcome { .. } => 1,
            Message::Refuse { .. } => 2,
            Message::Movement(_) => 3,
            Message::Hit(_) => 4,
            Message::ReservedHostedActor(_) => 5,
            Message::InventoryApply { .. } => 6,
            Message::ReservedHostGrant { .. } => 7,
            Message::ReservedHostRelease { .. } => 8,
            Message::CustomPacket(_) => 9,
            Message::UpdateMovement(_) => 10,
            Message::UpdateAnimation(_) => 11,
            Message::UpdateAppearance(_) => 12,
            Message::UpdateEquipment(_) => 13,
            Message::Activate(_) => 14,
            Message::UpdateProperty(_) => 15,
            Message::PutItem(_) => 16,
            Message::TakeItem(_) => 17,
            Message::FinishSpSnippet(_) => 18,
            Message::OnEquip(_) => 19,
            Message::ConsoleCommand(_) => 20,
            Message::CraftItem(_) => 21,
            Message::Host(_) => 22,
            Message::CustomEvent(_) => 23,
            Message::ChangeValues(_) => 24,
            Message::OnHit(_) => 25,
            Message::DeathStateContainer(_) => 26,
            Message::DropItem(_) => 27,
            Message::Teleport(_) => 28,
            Message::OpenContainer(_) => 29,
            Message::PlayerBowShot(_) => 30,
            Message::SpellCast(_) => 31,
            Message::UpdateAnimVariables(_) => 32,
            Message::DestroyActor(_) => 33,
            Message::HostStart(_) => 34,
            Message::HostStop(_) => 35,
            Message::SetInventory(_) => 36,
            Message::SetRaceMenuOpen(_) => 37,
            Message::SpSnippet(_) => 38,
            Message::Teleport2(_) => 39,
            Message::UpdateGamemodeData(_) => 40,
            Message::CreateActor(_) => 41,
            Message::SetGameTime(_) => 42,
            Message::RestIntent(_) => 43,
            Message::MapMarkerDiscovered(_) => 44,
            Message::IngredientEffectsKnown(_) => 45,
            Message::Favorites(_) => 46,
            Message::RaceMenuPreset(_) => 47,
            Message::ActorValues(_) => 48,
            Message::ConsoleOutput(_) => 49,
            Message::ArrowShot(_) => 50,
            Message::MagicEffects(_) => 51,
            Message::UpdateAction(_) => 52,
            Message::PlayerGlobals(_) => 53,
            Message::ActorJump(_) => 54,
            Message::CellLoaded(_) => 55,
            Message::HostGrant(_) => 56,
            Message::HostRelease(_) => 57,
            Message::ActorSightings(_) => 58,
            Message::ActorFate(_) => 59,
            Message::ActorDeath(_) => 60,
            Message::HostedActorState(_) => 61,
            Message::ActorSpeech(_) => 62,
            Message::DamageCause(_) => 63,
            Message::ActorClaim(_) => 64,
            Message::QuestStage(_) => 65,
            Message::PropTransform(_) => 66,
            Message::PropClaim(_) => 67,
            Message::PropOwner(_) => 68,
            Message::PlacedRequest(_) => 69,
            Message::PlacedReport(_) => 70,
            Message::SkillUse(_) => 71,
            Message::LockReport(_) => 72,
            Message::LockPrompt(_) => 73,
            Message::SetWeather(_) => 74,
            Message::PerkPick(_) => 75,
            Message::PerkState(_) => 76,
            Message::ReservedWordWall { .. } => 77,
            Message::RelayedActivation(_) => 78,
            Message::ObjectAnimation(_) => 79,
            Message::ChangeForm(_) => 80,
            Message::ChangeFormAck(_) => 81,
            Message::ChangeFormApply(_) => 82,
            Message::ScriptCall(_) => 83,
            Message::ScriptState(_) => 84,
            Message::ScriptStateApply(_) => 85,
            Message::DestructionStage(_) => 86,
            Message::AliasFill(_) => 87,
            Message::WorldGlobal(_) => 88,
            Message::ScriptVariables(_) => 89,
            Message::OwnHeadParts(_) => 90,
            Message::Summon(_) => 91,
            Message::CraftReport(_) => 92,
            Message::PushActor(_) => 93,
            Message::Arrest(_) => 94,
            Message::CrimeGold(_) => 95,
            Message::JailTerm(_) => 96,
            Message::ReservedScriptStateOverride { .. } => 97,
            Message::JailEscape(_) => 98,
        }
    }

    fn row(&self) -> Option<&'static Row> {
        usize::try_from(self.wire_id())
            .ok()
            .and_then(|i| TABLE.get(i))
    }

    /// The variant's name, stable, for logs and the differential harness.
    pub fn name(&self) -> &'static str {
        self.row().map_or("?", |r| r.name)
    }

    /// SkyMP's MsgType for the SkyMP family; `None` for the M0 family.
    pub fn msg_type(&self) -> Option<u8> {
        self.row().map(|r| r.msg_type).filter(|t| *t != 0)
    }

    /// Which way this message may travel.
    pub fn direction(&self) -> Direction {
        self.row().map_or(Direction::Both, |r| r.direction)
    }
}

/// The name of the variant with this SkyMP MsgType, if there is one.
pub fn name_of_msg_type(msg_type: u8) -> Option<&'static str> {
    TABLE
        .iter()
        .find(|r| r.msg_type == msg_type && msg_type != 0)
        .map(|r| r.name)
}

#[cfg(test)]
mod tests {
    use super::*;
    use alloc::vec;

    #[test]
    fn names_are_the_variant_identifiers() {
        assert_eq!(Message::Refuse { reason: 0 }.name(), "Refuse");
        assert_eq!(Message::HostGrant(skymp::HostGrant::default()).name(), "HostGrant");
        assert_eq!(Message::ReservedHostGrant { cell: FormId(1) }.name(), "ReservedHostGrant");
        assert_eq!(Message::ScriptState(skymp::ScriptState::default()).name(), "ScriptState");
        assert_eq!(Message::ScriptStateApply(skymp::ScriptStateApply::default()).name(), "ScriptStateApply");
        assert_eq!(Message::DestructionStage(skymp::DestructionStage::default()).name(), "DestructionStage");
        assert_eq!(Message::AliasFill(skymp::AliasFill::default()).name(), "AliasFill");
        assert_eq!(Message::WorldGlobal(skymp::WorldGlobal::default()).name(), "WorldGlobal");
        assert_eq!(Message::ScriptVariables(skymp::ScriptVariables::default()).name(), "ScriptVariables");
        assert_eq!(Message::OwnHeadParts(skymp::OwnHeadParts::default()).name(), "OwnHeadParts");
        assert_eq!(Message::Summon(skymp::Summon::default()).name(), "Summon");
        assert_eq!(Message::CraftReport(skymp::CraftReport::default()).name(), "CraftReport");
        assert_eq!(Message::Arrest(skymp::Arrest::default()).name(), "Arrest");
        assert_eq!(Message::CrimeGold(skymp::CrimeGold::default()).name(), "CrimeGold");
        assert_eq!(Message::JailTerm(skymp::JailTerm::default()).name(), "JailTerm");
        assert_eq!(Message::ReservedScriptStateOverride { refr_id: 1 }.name(), "ReservedScriptStateOverride");
        assert_eq!(Message::JailEscape(skymp::JailEscape::default()).name(), "JailEscape");
        assert_eq!(
            Message::CreateActor(skymp::CreateActor::default()).name(),
            "CreateActor"
        );
    }

    #[test]
    fn skymp_wire_ids_are_msg_type_plus_offset() {
        for (i, r) in TABLE.iter().enumerate() {
            let id = u32::try_from(i).unwrap_or(u32::MAX);
            if r.msg_type != 0 {
                assert_eq!(id, u32::from(r.msg_type) + SKYMP_OFFSET, "{}", r.name);
            }
        }
        assert_eq!(
            Message::UpdateMovement(skymp::UpdateMovement::default()).msg_type(),
            Some(2)
        );
        assert_eq!(Message::Refuse { reason: 1 }.msg_type(), None);
        assert_eq!(name_of_msg_type(33), Some("CreateActor"));
        assert_eq!(name_of_msg_type(34), Some("SetGameTime"));
        assert_eq!(name_of_msg_type(35), Some("RestIntent"));
        assert_eq!(name_of_msg_type(36), Some("MapMarkerDiscovered"));
        assert_eq!(name_of_msg_type(37), Some("IngredientEffectsKnown"));
        assert_eq!(name_of_msg_type(38), Some("Favorites"));
        assert_eq!(name_of_msg_type(39), Some("RaceMenuPreset"));
        assert_eq!(name_of_msg_type(40), Some("ActorValues"));
        assert_eq!(name_of_msg_type(41), Some("ConsoleOutput"));
        assert_eq!(name_of_msg_type(42), Some("ArrowShot"));
        assert_eq!(name_of_msg_type(43), Some("MagicEffects"));
        assert_eq!(name_of_msg_type(44), Some("UpdateAction"));
        assert_eq!(name_of_msg_type(45), Some("PlayerGlobals"));
        assert_eq!(name_of_msg_type(46), Some("ActorJump"));
        assert_eq!(name_of_msg_type(47), Some("CellLoaded"));
        assert_eq!(name_of_msg_type(48), Some("HostGrant"));
        assert_eq!(name_of_msg_type(49), Some("HostRelease"));
        assert_eq!(name_of_msg_type(50), Some("ActorSightings"));
        assert_eq!(name_of_msg_type(0), None);
        assert_eq!(name_of_msg_type(51), Some("ActorFate"));
        assert_eq!(name_of_msg_type(52), Some("ActorDeath"));
        assert_eq!(name_of_msg_type(53), Some("HostedActorState"));
        assert_eq!(name_of_msg_type(54), Some("ActorSpeech"));
        assert_eq!(name_of_msg_type(55), Some("DamageCause"));
        assert_eq!(name_of_msg_type(56), Some("ActorClaim"));
        assert_eq!(name_of_msg_type(57), Some("QuestStage"));
        assert_eq!(name_of_msg_type(58), Some("PropTransform"));
        assert_eq!(name_of_msg_type(59), Some("PropClaim"));
        assert_eq!(name_of_msg_type(60), Some("PropOwner"));
        assert_eq!(name_of_msg_type(61), Some("PlacedRequest"));
        assert_eq!(name_of_msg_type(62), Some("PlacedReport"));
        assert_eq!(name_of_msg_type(63), Some("SkillUse"));
        assert_eq!(name_of_msg_type(64), Some("LockReport"));
        assert_eq!(name_of_msg_type(65), Some("LockPrompt"));
        assert_eq!(name_of_msg_type(66), Some("SetWeather"));
        assert_eq!(name_of_msg_type(67), Some("PerkPick"));
        assert_eq!(name_of_msg_type(68), Some("PerkState"));
        assert_eq!(name_of_msg_type(69), None);
        assert_eq!(name_of_msg_type(70), Some("RelayedActivation"));
        assert_eq!(name_of_msg_type(71), Some("ObjectAnimation"));
        assert_eq!(name_of_msg_type(72), Some("ChangeForm"));
        assert_eq!(name_of_msg_type(73), Some("ChangeFormAck"));
        assert_eq!(name_of_msg_type(74), Some("ChangeFormApply"));
        assert_eq!(name_of_msg_type(75), Some("ScriptCall"));
        // ADR-068's 76 and 77 at the ids held for them
        assert_eq!(name_of_msg_type(76), Some("ScriptState"));
        assert_eq!(name_of_msg_type(77), Some("ScriptStateApply"));
        assert_eq!(name_of_msg_type(78), Some("DestructionStage"));
        // ADR-068 rung 4's two, after 78: wire ids 87 and 88
        assert_eq!(name_of_msg_type(79), Some("AliasFill"));
        assert_eq!(name_of_msg_type(80), Some("WorldGlobal"));
        // ADR-068 rung 5's one, after 80: wire id 89
        assert_eq!(name_of_msg_type(81), Some("ScriptVariables"));
        // OwnHeadParts, after 81: wire id 90
        assert_eq!(name_of_msg_type(82), Some("OwnHeadParts"));
        // Summon, after 82: wire id 91
        assert_eq!(name_of_msg_type(83), Some("Summon"));
        // CraftReport and PushActor, after 83: wire ids 92 and 93
        assert_eq!(name_of_msg_type(84), Some("CraftReport"));
        assert_eq!(name_of_msg_type(85), Some("PushActor"));
        assert_eq!(Message::CraftReport(skymp::CraftReport::default()).wire_id(), 92);
        assert_eq!(Message::PushActor(skymp::PushActor::default()).wire_id(), 93);
        assert_eq!(Message::PushActor(skymp::PushActor::default()).name(), "PushActor");
        assert_eq!(Message::PushActor(skymp::PushActor::default()).direction(), Direction::ClientToServer);
        // Arrest and CrimeGold, after 85: wire ids 94 and 95
        assert_eq!(name_of_msg_type(86), Some("Arrest"));
        assert_eq!(name_of_msg_type(87), Some("CrimeGold"));
        // JailTerm, after 87: wire id 96, the server's word to one player
        assert_eq!(name_of_msg_type(88), Some("JailTerm"));
        // ScriptStateOverride's 89, retired at 94: wire id 97 is a dead row
        assert_eq!(name_of_msg_type(89), None);
        // JailEscape, after 89: wire id 98, the prisoner's own game's escape
        assert_eq!(name_of_msg_type(90), Some("JailEscape"));
        assert_eq!(name_of_msg_type(91), None);
        assert_eq!(Message::OwnHeadParts(skymp::OwnHeadParts::default()).wire_id(), 90);
        assert_eq!(Message::OwnHeadParts(skymp::OwnHeadParts::default()).msg_type(), Some(82));
        assert_eq!(Message::OwnHeadParts(skymp::OwnHeadParts::default()).direction(), Direction::ClientToServer);
        assert_eq!(Message::Summon(skymp::Summon::default()).wire_id(), 91);
        assert_eq!(Message::Summon(skymp::Summon::default()).msg_type(), Some(83));
        assert_eq!(Message::Summon(skymp::Summon::default()).direction(), Direction::ClientToServer);
        assert_eq!(Message::Arrest(skymp::Arrest::default()).wire_id(), 94);
        assert_eq!(Message::Arrest(skymp::Arrest::default()).msg_type(), Some(86));
        assert_eq!(Message::Arrest(skymp::Arrest::default()).direction(), Direction::ClientToServer);
        assert_eq!(Message::CrimeGold(skymp::CrimeGold::default()).wire_id(), 95);
        assert_eq!(Message::CrimeGold(skymp::CrimeGold::default()).msg_type(), Some(87));
        assert_eq!(Message::CrimeGold(skymp::CrimeGold::default()).direction(), Direction::ClientToServer);
        assert_eq!(Message::JailTerm(skymp::JailTerm::default()).wire_id(), 96);
        assert_eq!(Message::JailTerm(skymp::JailTerm::default()).msg_type(), Some(88));
        assert_eq!(Message::JailTerm(skymp::JailTerm::default()).direction(), Direction::ServerToClient);
        assert_eq!(Message::ReservedScriptStateOverride { refr_id: 1 }.wire_id(), 97);
        assert_eq!(Message::ReservedScriptStateOverride { refr_id: 1 }.msg_type(), None);
        assert_eq!(Message::JailEscape(skymp::JailEscape::default()).wire_id(), 98);
        assert_eq!(Message::JailEscape(skymp::JailEscape::default()).msg_type(), Some(90));
        assert_eq!(Message::JailEscape(skymp::JailEscape::default()).direction(), Direction::ClientToServer);
        assert_eq!(Message::ScriptVariables(skymp::ScriptVariables::default()).wire_id(), 89);
        assert_eq!(Message::ScriptVariables(skymp::ScriptVariables::default()).msg_type(), Some(81));
        assert_eq!(Message::ScriptVariables(skymp::ScriptVariables::default()).direction(), Direction::Both);
        assert_eq!(Message::AliasFill(skymp::AliasFill::default()).wire_id(), 87);
        assert_eq!(Message::WorldGlobal(skymp::WorldGlobal::default()).wire_id(), 88);
        assert_eq!(Message::AliasFill(skymp::AliasFill::default()).direction(), Direction::Both);
        assert_eq!(Message::WorldGlobal(skymp::WorldGlobal::default()).direction(), Direction::Both);
        assert_eq!(Message::ScriptState(skymp::ScriptState::default()).msg_type(), Some(76));
        assert_eq!(Message::ScriptStateApply(skymp::ScriptStateApply::default()).msg_type(), Some(77));
        assert_eq!(Message::ScriptState(skymp::ScriptState::default()).wire_id(), 84);
        assert_eq!(Message::ScriptStateApply(skymp::ScriptStateApply::default()).wire_id(), 85);
        assert_eq!(Message::ScriptState(skymp::ScriptState::default()).direction(), Direction::ClientToServer);
        assert_eq!(Message::ScriptStateApply(skymp::ScriptStateApply::default()).direction(), Direction::ServerToClient);
        assert_eq!(Message::DestructionStage(skymp::DestructionStage::default()).direction(), Direction::Both);
    }

    /// A script record near the owner's native's answer cap (ADR-068
    /// rung 3: the native refuses an answer past 160 KiB of JSON): sixteen
    /// scripts with their names at the cap, each with twenty-four strings of
    /// 384 bytes, the first one also with an object array of 128 handles at
    /// their caps.
    fn script_record_at_its_answer_cap() -> bounded::Vec<skymp::ScriptObjectState, { cap::SCRIPT_OBJECTS }> {
        let name = || -> String<{ cap::PAPYRUS_NAME }> { "x".repeat(cap::PAPYRUS_NAME).try_into().unwrap_or_default() };
        let handle = skymp::ScriptHandle { kind: 2, mid: u16::MAX, form: 0xfeff_ffff, cls: name() };
        let strings: alloc::vec::Vec<skymp::ScriptVar> = (0..24).map(|_| skymp::ScriptVar { k: 2, s: Some("x".repeat(384).try_into().unwrap_or_default()), ..Default::default() }).collect();
        let handles = skymp::ScriptVar {
            k: 11,
            elem: Some(name()),
            a: Some((0..cap::SCRIPT_ARRAY).map(|_| skymp::ScriptValue { k: 1, o: Some(handle.clone()), ..Default::default() }).collect::<alloc::vec::Vec<_>>().try_into().unwrap_or_default()),
            ..Default::default()
        };
        (0..cap::SCRIPT_OBJECTS)
            .map(|n| {
                let mut vars = strings.clone();
                if n == 0 {
                    vars.push(handles.clone());
                }
                skymp::ScriptObjectState { cls: name(), state: name(), flags: u8::MAX, vars: vars.try_into().unwrap_or_default() }
            })
            .collect::<alloc::vec::Vec<_>>()
            .try_into()
            .unwrap_or_default()
    }

    /// A prop's sample at its longest (ADR-071 decision 6,
    /// SCHEMA_VERSION 46): every id and the sequence at their widest
    /// varints, every float carried, both flags and 64 bones.
    fn prop_sample_at_its_longest() -> skymp::PropTransform {
        let bone = skymp::PropBone { pos: [f32::MAX; 3], quat: [f32::MAX; 4] };
        skymp::PropTransform {
            refr: u32::MAX,
            epoch: u32::MAX,
            seq: u16::MAX,
            t_ms: u32::MAX,
            pos: [f32::MAX; 3],
            rot: [f32::MAX; 3],
            lin: [f32::MAX; 3],
            ang: [f32::MAX; 3],
            asleep: true,
            held: true,
            bones: (0..cap::PROP_BONES).map(|_| bone.clone()).collect::<alloc::vec::Vec<_>>().try_into().unwrap_or_default(),
            ..Default::default()
        }
    }

    /// A prop claim at its longest: 16 references at five-byte varints.
    fn prop_claim_at_its_longest() -> skymp::PropClaim {
        skymp::PropClaim {
            refrs: (0..cap::PROP_CLAIM_REFRS).map(|_| u32::MAX).collect::<alloc::vec::Vec<_>>().try_into().unwrap_or_default(),
            touch: u8::MAX,
            ..Default::default()
        }
    }

    #[test]
    fn a_prop_sample_and_claim_at_their_longest_fit_their_caps() {
        // ADR-071 decision 6 (SCHEMA_VERSION 46): the tag, five-byte
        // refr, epoch and t_ms, a three-byte seq, four Vec3s, two flags, the
        // bones' length and 64 bones of 28 bytes; the claim's tag, its
        // length, 16 five-byte references and the touch
        let sample = Message::PropTransform(prop_sample_at_its_longest());
        assert_eq!(postcard::to_allocvec(&sample).map(|b| b.len()), Ok(1_862));
        assert_eq!(Message::max_len(sample.wire_id()), Some(2 * KIB));
        let claim = Message::PropClaim(prop_claim_at_its_longest());
        assert_eq!(postcard::to_allocvec(&claim).map(|b| b.len()), Ok(83));
        assert_eq!(Message::max_len(claim.wire_id()), Some(96));
        // a 65th bone and a 17th reference are no shape (the bounds at decode)
        let bones = postcard::to_allocvec(&alloc::vec![skymp::PropBone::default(); cap::PROP_BONES + 1]).unwrap_or_default();
        assert!(postcard::from_bytes::<bounded::Vec<skymp::PropBone, { cap::PROP_BONES }>>(&bones).is_err());
        let refrs = postcard::to_allocvec(&alloc::vec![1_u32; cap::PROP_CLAIM_REFRS + 1]).unwrap_or_default();
        assert!(postcard::from_bytes::<bounded::Vec<u32, { cap::PROP_CLAIM_REFRS }>>(&refrs).is_err());
    }

    /// A serve's graph variables at their longest: sixteen,
    /// each name at its cap, every payload carried, every number a
    /// five-byte varint.
    fn graph_vars_at_their_cap() -> Option<bounded::Vec<skymp::GraphVar, { cap::GRAPH_VARS }>> {
        let var = || skymp::GraphVar {
            name: "x".repeat(cap::ANIM_EVENT).try_into().unwrap_or_default(),
            k: u8::MAX,
            i: Some(i32::MIN),
            f: Some(f32::MAX),
            b: Some(true),
            seq: u32::MAX,
        };
        (0..cap::GRAPH_VARS).map(|_| var()).collect::<alloc::vec::Vec<_>>().try_into().ok()
    }

    /// A record's graph state at its cap: GRAPH_STATE_HEX characters.
    fn graph_state_at_its_cap() -> Option<String<{ cap::GRAPH_STATE_HEX }>> {
        "f".repeat(cap::GRAPH_STATE_HEX).try_into().ok()
    }

    #[test]
    fn a_script_record_at_the_natives_answer_cap_fits_its_byte_cap() {
        let scripts = script_record_at_its_answer_cap();
        // the sample is whole, not a default left by a refused conversion
        assert_eq!(scripts.len(), cap::SCRIPT_OBJECTS);
        assert!(scripts.iter().all(|s| s.vars.len() >= 24));
        assert_eq!(scripts.first().and_then(|s| s.vars.last()).and_then(|v| v.a.as_ref()).map(|a| a.len()), Some(cap::SCRIPT_ARRAY));
        // with its graph state at its cap, the whole string, not a default
        // left by a refused one
        let graph = graph_state_at_its_cap();
        assert_eq!(graph.as_ref().map(|g| g.len()), Some(cap::GRAPH_STATE_HEX));
        let state = Message::ScriptState(skymp::ScriptState { epoch: u32::MAX, form_id: 0xfeff_ffff, fnv1a: u32::MAX, scripts: scripts.clone(), graph: graph.clone(), ..Default::default() });
        let bytes = postcard::to_allocvec(&state).unwrap_or_default();
        assert!(bytes.len() > 150 * KIB && bytes.len() <= 192 * KIB, "{}", bytes.len());
        // the serve with its graph variables at their cap too
        let graph_vars = graph_vars_at_their_cap();
        assert_eq!(graph_vars.as_ref().map(|v| v.len()), Some(cap::GRAPH_VARS));
        let apply = Message::ScriptStateApply(skymp::ScriptStateApply {
            form_id: 0xfeff_ffff,
            fnv1a: u32::MAX,
            seq: u32::MAX,
            event: Some("x".repeat(cap::ANIM_EVENT).try_into().unwrap_or_default()),
            scripts,
            graph_vars,
            graph,
            ..Default::default()
        });
        let served = postcard::to_allocvec(&apply).unwrap_or_default();
        assert!(served.len() > bytes.len() && served.len() <= 256 * KIB, "{}", served.len());
        // since SCHEMA_VERSION 94 a visit's record with its pre-image at the
        // owner's 48 KiB of JSON, and the serve with both images at it
        let pre = image_at_the_owners_budget();
        assert_eq!(pre.scripts.len(), cap::SCRIPT_OBJECTS);
        let marked = Message::ScriptState(skymp::ScriptState {
            epoch: u32::MAX,
            form_id: 0xfeff_ffff,
            fnv1a: u32::MAX,
            scripts: script_record_at_its_answer_cap(),
            graph: graph_state_at_its_cap(),
            made_for: Some(u32::MAX),
            pre: Some(pre.clone()),
            ..Default::default()
        });
        let marked_bytes = postcard::to_allocvec(&marked).unwrap_or_default();
        assert!(marked_bytes.len() > bytes.len() + 48 * KIB && marked_bytes.len() <= 248 * KIB, "{}", marked_bytes.len());
        let done_for = (0..cap::DONE_FOR).map(|_| u32::MAX).collect::<alloc::vec::Vec<_>>().try_into().ok();
        let served_marked = Message::ScriptStateApply(skymp::ScriptStateApply {
            form_id: 0xfeff_ffff,
            fnv1a: u32::MAX,
            seq: u32::MAX,
            event: Some("x".repeat(cap::ANIM_EVENT).try_into().unwrap_or_default()),
            scripts: script_record_at_its_answer_cap(),
            graph_vars: graph_vars_at_their_cap(),
            graph: graph_state_at_its_cap(),
            pre: Some(pre.clone()),
            made: Some(pre),
            done_for,
            ..Default::default()
        });
        let served_marked_bytes = postcard::to_allocvec(&served_marked).unwrap_or_default();
        assert!(served_marked_bytes.len() > served.len() + 96 * KIB && served_marked_bytes.len() <= 384 * KIB, "{}", served_marked_bytes.len());
    }

    /// A per-player image at the owner's budget (48 KiB of JSON, ADR-097
    /// decision 2): sixteen scripts, each named at its cap and holding three
    /// string variables at SCRIPT_STRING, each placed at a two-byte varint.
    fn image_at_the_owners_budget() -> skymp::ScriptImage {
        let name = || -> String<{ cap::PAPYRUS_NAME }> { "x".repeat(cap::PAPYRUS_NAME).try_into().unwrap_or_default() };
        let var = |at: u16| skymp::ScriptImageVar {
            at,
            v: skymp::ScriptVar { k: 2, s: Some("x".repeat(cap::SCRIPT_STRING).try_into().unwrap_or_default()), ..Default::default() },
        };
        let script = || skymp::ScriptImageScript {
            cls: name(),
            state: Some(name()),
            vars: (509..512).map(var).collect::<alloc::vec::Vec<_>>().try_into().unwrap_or_default(),
        };
        skymp::ScriptImage {
            scripts: (0..cap::SCRIPT_OBJECTS).map(|_| script()).collect::<alloc::vec::Vec<_>>().try_into().unwrap_or_default(),
            disabled: Some(true),
        }
    }

    /// A ScriptVariables at its caps (ADR-068 rung 5): 256 watched
    /// keys and 256 entries, every name at PAPYRUS_NAME, every number a
    /// varint at its widest and every payload field carried.
    fn script_variables_at_their_caps() -> skymp::ScriptVariables {
        let name = || -> String<{ cap::PAPYRUS_NAME }> { "x".repeat(cap::PAPYRUS_NAME).try_into().unwrap_or_default() };
        let key = || skymp::ScriptVarKey { form: u32::MAX, script: name(), var: name(), own: true };
        let entry = || skymp::ScriptVarEntry { form: u32::MAX, script: name(), var: name(), own: true, k: u8::MAX, i: Some(i32::MIN), f: Some(f32::MAX), b: Some(true), seq: u32::MAX };
        skymp::ScriptVariables {
            watch: (0..cap::SCRIPT_VARIABLES).map(|_| key()).collect::<alloc::vec::Vec<_>>().try_into().unwrap_or_default(),
            entries: (0..cap::SCRIPT_VARIABLES).map(|_| entry()).collect::<alloc::vec::Vec<_>>().try_into().unwrap_or_default(),
            served: true,
            ..Default::default()
        }
    }

    #[test]
    fn a_script_variables_message_at_its_caps_fits_its_byte_cap() {
        let full = script_variables_at_their_caps();
        // the sample is whole, not a default left by a refused conversion
        assert_eq!((full.watch.len(), full.entries.len()), (cap::SCRIPT_VARIABLES, cap::SCRIPT_VARIABLES));
        let m = Message::ScriptVariables(full);
        let bytes = postcard::to_allocvec(&m).unwrap_or_default();
        assert_eq!(bytes.len(), 141_062);
        assert!(bytes.len() <= Message::max_len(m.wire_id()).unwrap_or(0));
        // a quest stage with every rung 5 field, the login's list and its
        // player class full, stays inside its 4 KiB (2 KiB held the list
        // alone; the class doubles it, ADR-068 rung 5)
        let full = || (0..cap::SHARED_QUESTS).map(|_| u32::MAX).collect::<alloc::vec::Vec<_>>().try_into().unwrap_or_default();
        let stage = Message::QuestStage(skymp::QuestStage {
            quest: u32::MAX,
            stage: u16::MAX,
            shared: full(),
            mode: u8::MAX,
            word: Some(u8::MAX),
            acting: Some(u32::MAX),
            served: Some(true),
            player: Some(full()),
            word_stages: Some((0..cap::WORD_STAGES).map(|_| u16::MAX).collect::<alloc::vec::Vec<_>>().try_into().unwrap_or_default()),
            // SCHEMA_VERSION 43: a report's cause and its root at
            // the cap
            cause: Some(u8::MAX),
            root: Some(core::iter::repeat_n('_', cap::QUEST_ROOT).collect::<alloc::string::String>().as_str().try_into().unwrap_or_default()),
            // SCHEMA_VERSION 91: a world-caused stage's place
            cell: Some(u32::MAX),
            ..Default::default()
        });
        if let Message::QuestStage(q) = &stage {
            assert_eq!((q.shared.len(), q.player.as_ref().map(|p| p.len()), q.word_stages.as_ref().map(|w| w.len())), (cap::SHARED_QUESTS, Some(cap::SHARED_QUESTS), Some(cap::WORD_STAGES)));
            assert_eq!(q.root.as_ref().map(|r| r.len()), Some(cap::QUEST_ROOT));
        }
        let bytes = postcard::to_allocvec(&stage).unwrap_or_default();
        assert!(bytes.len() > 2 * KIB && bytes.len() <= 4 * KIB, "{}", bytes.len());
        assert!(bytes.len() <= Message::max_len(stage.wire_id()).unwrap_or(0));
    }

    /// A reported native call at its caps (ADR-068): eleven arguments,
    /// each a string at SNIPPET_STRING, every name at PAPYRUS_NAME, every
    /// number a five-byte varint, since SCHEMA_VERSION 44 (`landed`)
    /// 255 landings, each an item and a count at five varint bytes
    /// apiece, since SCHEMA_VERSION 55 (the spell channel) a creation's
    /// result and every argument marked as a created reference, and since
    /// SCHEMA_VERSION 68 a forward's mark, and since SCHEMA_VERSION 93 a
    /// place.
    fn script_call_at_its_caps() -> skymp::ScriptCall {
        let name = || -> String<{ cap::PAPYRUS_NAME }> { "x".repeat(cap::PAPYRUS_NAME).try_into().unwrap_or_default() };
        skymp::ScriptCall {
            epoch: u32::MAX,
            self_id: 0xfeff_ffff,
            cls: name(),
            func: name(),
            args: (0..cap::SCRIPT_CALL_ARGS)
                .map(|_| Some(skymp::SnippetArg::String("x".repeat(cap::SNIPPET_STRING).try_into().unwrap_or_default())))
                .collect::<alloc::vec::Vec<_>>()
                .try_into()
                .unwrap_or_default(),
            caller: name(),
            handler: name(),
            latent: true,
            landed: (0..cap::SCRIPT_CALL_LANDED).map(|_| ItemDelta { item: FormId(u32::MAX), count: i32::MIN }).collect::<alloc::vec::Vec<_>>().try_into().ok(),
            placed: Some(u32::MAX),
            local_args: Some(u16::MAX),
            forward: Some(true),
            cause: Some(skymp::ScriptCause { kind: u8::MAX, form: u32::MAX, n: u32::MAX }),
            acting: Some(u32::MAX),
            answer: Some(skymp::SnippetArg::String("x".repeat(cap::SNIPPET_STRING).try_into().unwrap_or_default())),
            graph: graph_state_at_its_cap(),
            cell: Some(u32::MAX),
            ..Default::default()
        }
    }

    #[test]
    fn a_script_call_at_its_caps_fits_its_byte_cap() {
        let full = script_call_at_its_caps();
        // the sample is whole, not a default left by a refused conversion
        assert_eq!((full.args.len(), full.landed.as_ref().map(|l| l.len())), (cap::SCRIPT_CALL_ARGS, Some(cap::SCRIPT_CALL_LANDED)));
        let m = Message::ScriptCall(full);
        let bytes = postcard::to_allocvec(&m).unwrap_or_default();
        // 180,812 before SCHEMA_VERSION 44, then the landings' presence byte,
        // their two-byte length and 255 of ten bytes (the table's comment),
        // and since SCHEMA_VERSION 55 `placed` (a presence byte and five)
        // and `local_args` (a presence byte and three), and since
        // SCHEMA_VERSION 68 `forward` (a presence byte and one), `cause` (a
        // presence byte and eleven), `acting` (one and five) and `answer` (a
        // presence byte, the string's tag and length, and SNIPPET_STRING),
        // and since SCHEMA_VERSION 80 `graph` (a presence byte, a three-byte
        // length and GRAPH_STATE_HEX), and since SCHEMA_VERSION 93 `cell` (a
        // presence byte and five)
        assert_eq!(bytes.len(), 216_178);
        assert!(bytes.len() <= Message::max_len(m.wire_id()).unwrap_or(0));
        // an absent landing costs its presence byte alone
        let plain = Message::ScriptCall(skymp::ScriptCall { landed: None, ..script_call_at_its_caps() });
        assert_eq!(postcard::to_allocvec(&plain).map(|b| b.len()), Ok(213_626));
        // a 256th landing fails at the bound, before any check
        let over: Result<bounded::Vec<ItemDelta, { cap::SCRIPT_CALL_LANDED }>, _> = (0..=cap::SCRIPT_CALL_LANDED).map(|_| ItemDelta { item: FormId(0xf), count: 1 }).collect::<alloc::vec::Vec<_>>().try_into();
        assert!(over.is_err());
    }

    // a host's state with its running effects and its
    // detection of each player at their caps, its sit state and its
    // furniture with its marker, fits the row's 512 bytes; an absent list,
    // sit state, furniture or marker costs its presence byte alone
    #[test]
    fn a_hosted_state_with_its_effects_at_the_cap_fits_its_byte_cap() {
        let widest = skymp::HostedActorState {
            idx: u32::MAX,
            health: f32::MAX,
            magicka: f32::MAX,
            stamina: f32::MAX,
            combat_target: u32::MAX,
            package: u32::MAX,
            gaze_target: u32::MAX,
            gaze_slot: u8::MAX,
            emotion_type: u8::MAX,
            emotion_value: u8::MAX,
            effects: (0..cap::MAGIC_EFFECTS).map(|_| 0xfeff_ffff).collect::<alloc::vec::Vec<_>>().try_into().ok(),
            detects: (0..cap::PLAYERS_DETECTED)
                .map(|_| skymp::PlayerDetection { player: u32::MAX, level: i32::MIN })
                .collect::<alloc::vec::Vec<_>>()
                .try_into()
                .ok(),
            sit_state: Some(u8::MAX),
            furniture: Some(u32::MAX),
            furniture_marker: Some(u32::MAX),
            ..Default::default()
        };
        assert_eq!(widest.effects.as_ref().map(|e| e.len()), Some(cap::MAGIC_EFFECTS));
        assert_eq!(widest.detects.as_ref().map(|d| d.len()), Some(cap::PLAYERS_DETECTED));
        let m = Message::HostedActorState(widest.clone());
        let bytes = postcard::to_allocvec(&m).unwrap_or_default();
        assert_eq!(bytes.len(), 374);
        assert!(bytes.len() <= Message::max_len(m.wire_id()).unwrap_or(0));
        let plain = Message::HostedActorState(skymp::HostedActorState {
            effects: None,
            detects: None,
            sit_state: None,
            furniture: None,
            furniture_marker: None,
            ..widest
        });
        assert_eq!(postcard::to_allocvec(&plain).map(|b| b.len()), Ok(41));
    }

    #[test]
    fn wire_id_matches_postcard_variant_index() {
        let samples = vec![
            Message::Refuse { reason: 7 },
            Message::CustomPacket(skymp::CustomPacket::default()),
            Message::UpdateMovement(skymp::UpdateMovement::default()),
            Message::DeathStateContainer(skymp::DeathStateContainer::default()),
            Message::CreateActor(skymp::CreateActor::default()),
            Message::SetGameTime(skymp::SetGameTime {
                year: u32::MAX,
                month: 11,
                day: 31,
                hour: 23.9,
                days_passed: 1.0e9,
                time_scale: 20.0,
                ..Default::default()
            }),
            Message::RestIntent(skymp::RestIntent { hours: 24.0, sleep: true, ..Default::default() }),
            Message::MapMarkerDiscovered(skymp::MapMarkerDiscovered { marker_type: 59, can_travel: true, ..Default::default() }),
            Message::IngredientEffectsKnown(skymp::IngredientEffectsKnown { ingredient: 0x0003_4cdd, mask: 0x0f, ..Default::default() }),
            Message::Favorites(skymp::Favorites {
                entries: (0..cap::FAVORITES)
                    .map(|i| skymp::FavoriteEntry { form: u32::MAX - u32::try_from(i).unwrap_or(0), hotkey: if i < 8 { i8::try_from(i).unwrap_or(-1) } else { -1 } })
                    .collect::<alloc::vec::Vec<_>>()
                    .try_into()
                    .unwrap_or_default(),
                ..Default::default()
            }),
            // a host's roster at its fullest: every id a five-byte varint,
            // every float carried
            Message::ActorSightings(skymp::ActorSightings {
                sightings: (0..cap::ACTOR_SIGHTINGS)
                    .map(|_| skymp::ActorSighting { refr_id: 0xfeff_ffff, world_or_cell: u32::MAX, pos: [f32::MAX; 3], rot: [f32::MAX; 3] })
                    .collect::<alloc::vec::Vec<_>>()
                    .try_into()
                    .unwrap_or_default(),
                ..Default::default()
            }),
            // the fates of a full ring at their fullest: every id a five-byte
            // varint, every worn list full
            Message::ActorFate(skymp::ActorFate {
                fates: (0..cap::ACTOR_FATES)
                    .map(|_| skymp::ActorFateEntry {
                        refr_id: 0xfeff_ffff,
                        base_id: u32::MAX,
                        level: u16::MAX,
                        worn: (0..cap::FATE_WORN).map(|_| u32::MAX).collect::<alloc::vec::Vec<_>>().try_into().unwrap_or_default(),
                        inv: (0..cap::FATE_INV).map(|_| skymp::FateInvRow { base_id: u32::MAX, count: u32::MAX }).collect::<alloc::vec::Vec<_>>().try_into().unwrap_or_default(),
                    })
                    .collect::<alloc::vec::Vec<_>>()
                    .try_into()
                    .unwrap_or_default(),
                ..Default::default()
            }),
            Message::ActorDeath(skymp::ActorDeath { refr_id: 0xfeff_ffff, cause: u8::MAX, killer: u32::MAX, pos: [f32::MAX; 3], ..Default::default() }),
            Message::HostedActorState(skymp::HostedActorState {
                idx: u32::MAX,
                health: f32::MAX,
                magicka: f32::MAX,
                stamina: f32::MAX,
                combat_target: u32::MAX,
                package: u32::MAX,
                gaze_target: u32::MAX,
                gaze_slot: u8::MAX,
                emotion_type: u8::MAX,
                emotion_value: u8::MAX,
                // the host's running effects at their cap
                effects: (0..cap::MAGIC_EFFECTS).map(|_| u32::MAX).collect::<alloc::vec::Vec<_>>().try_into().ok(),
                ..Default::default()
            }),
            Message::ActorSpeech(skymp::ActorSpeech { idx: u32::MAX, topic: u32::MAX, info: u32::MAX, speaker: Some(u32::MAX), cell: Some(u32::MAX), pos: Some([f32::MAX; 3]), ..Default::default() }),
            // a prop's sample, claim and owner word at their longest: every id
            // a five-byte varint, every float carried (ADR-058)
            Message::PropTransform(prop_sample_at_its_longest()),
            Message::PropClaim(prop_claim_at_its_longest()),
            Message::PropOwner(skymp::PropOwner { refr: u32::MAX, player: u32::MAX, epoch: u32::MAX, ..Default::default() }),
            // a placement request with every base slot full and a report
            // with every float carried (ADR-057 shape A)
            Message::PlacedRequest(skymp::PlacedRequest {
                set: u64::MAX,
                bases: (0..cap::PLACED_BASES).map(|_| u32::MAX).collect::<alloc::vec::Vec<_>>().try_into().unwrap_or_default(),
                window_ms: u32::MAX,
                ..Default::default()
            }),
            Message::PlacedReport(skymp::PlacedReport { set: u64::MAX, base: u32::MAX, pos: [f32::MAX; 3], yaw: f32::MAX, ..Default::default() }),
            // every skill used at once, each amount carried
            Message::SkillUse(skymp::SkillUse {
                uses: (0..cap::SKILL_USES)
                    .map(|_| skymp::SkillUseEntry { skill: u8::MAX, amount: f32::MAX })
                    .collect::<alloc::vec::Vec<_>>()
                    .try_into()
                    .unwrap_or_default(),
                ..Default::default()
            }),
            // a lock report and a prompt at their longest
            Message::LockReport(skymp::LockReport { refr: u32::MAX, outcome: u8::MAX, broken: u8::MAX, locked: Some(true), level: Some(u8::MAX), ..Default::default() }),
            Message::LockPrompt(skymp::LockPrompt { refr: u32::MAX, ..Default::default() }),
            // a weather word at its longest
            Message::SetWeather(skymp::SetWeather { place: u32::MAX, weather: u32::MAX, transition: true, ..Default::default() }),
            // a perk pick and the fullest perk set
            Message::PerkPick(skymp::PerkPick { perk: u32::MAX, ..Default::default() }),
            // the retired word wall report's dead row
            Message::ReservedWordWall { wall: u32::MAX },
            // an arrest and a bounty at their longest
            Message::Arrest(skymp::Arrest { faction: u32::MAX, days: u32::MAX, ..Default::default() }),
            Message::CrimeGold(skymp::CrimeGold { faction: u32::MAX, violent: u32::MAX, non_violent: u32::MAX, paid_gold: Some(u32::MAX), ..Default::default() }),
            Message::JailTerm(skymp::JailTerm { faction: u32::MAX, release_at: f32::MAX, served: true, cleared: true, ..Default::default() }),
            Message::JailEscape(skymp::JailEscape { faction: u32::MAX, ..Default::default() }),
            // the retired script override's dead row
            Message::ReservedScriptStateOverride { refr_id: u32::MAX },
            // a linked activation relayed, and
            // since SCHEMA_VERSION 40 an activation and its relay with the
            // entry byte at their longest (24 and 13 bytes)
            Message::RelayedActivation(skymp::RelayedActivation { target: u32::MAX, caster: u32::MAX, ..Default::default() }),
            Message::RelayedActivation(skymp::RelayedActivation { target: u32::MAX, caster: u32::MAX, entry: Some(u8::MAX), ..Default::default() }),
            Message::Activate(skymp::Activate {
                data: skymp::ActivateData { caster: u64::MAX, target: u64::MAX, is_second_activation: true, entry: Some(u8::MAX), ..Default::default() },
                ..Default::default()
            }),
            Message::ObjectAnimation(skymp::ObjectAnimation {
                refr: u32::MAX,
                event: "x".repeat(cap::ANIM_EVENT).try_into().unwrap_or_default(),
                ..Default::default()
            }),
            // a change-form record at its fullest: the body at its cap,
            // every remap row carried at five-byte varints, every scalar at
            // its widest (ADR-065)
            Message::ChangeForm(skymp::ChangeForm {
                epoch: u32::MAX,
                form_id: 0xfeff_ffff,
                form_type: u8::MAX,
                flags: u32::MAX,
                version: u8::MAX,
                body: "f".repeat(cap::CHANGE_FORM_BODY_HEX).try_into().unwrap_or_default(),
                fnv1a: u32::MAX,
                remap: (0..cap::CHANGE_FORM_REMAP)
                    .map(|_| skymp::ChangeFormRemap { offset: u32::MAX, form_id: u32::MAX, index: u32::MAX })
                    .collect::<alloc::vec::Vec<_>>()
                    .try_into()
                    .unwrap_or_default(),
                ..Default::default()
            }),
            Message::ChangeFormAck(skymp::ChangeFormAck { form_id: u32::MAX, fnv1a: u32::MAX, ..Default::default() }),
            Message::ChangeFormApply(skymp::ChangeFormApply {
                form_id: 0xfeff_ffff,
                form_type: u8::MAX,
                flags: u32::MAX,
                version: u8::MAX,
                body: "f".repeat(cap::CHANGE_FORM_BODY_HEX).try_into().unwrap_or_default(),
                remap: (0..cap::CHANGE_FORM_REMAP)
                    .map(|_| skymp::ChangeFormRemap { offset: u32::MAX, form_id: u32::MAX, index: u32::MAX })
                    .collect::<alloc::vec::Vec<_>>()
                    .try_into()
                    .unwrap_or_default(),
                ..Default::default()
            }),
            // a reported native call at its fullest: eleven arguments, each a
            // string at its cap, every name at its cap, every number a
            // five-byte varint (ADR-068), and since SCHEMA_VERSION 44
            // its landings at their cap
            Message::ScriptCall(script_call_at_its_caps()),
            // a script record and its apply near the native's answer cap
            // (ADR-068 rung 3), and a destruction report at its
            // longest: the reference a five-byte varint, the stage and both
            // flags
            Message::ScriptState(skymp::ScriptState { epoch: u32::MAX, form_id: 0xfeff_ffff, fnv1a: u32::MAX, scripts: script_record_at_its_answer_cap(), graph: graph_state_at_its_cap(), ..Default::default() }),
            Message::ScriptStateApply(skymp::ScriptStateApply {
                form_id: 0xfeff_ffff,
                fnv1a: u32::MAX,
                seq: u32::MAX,
                event: Some("x".repeat(cap::ANIM_EVENT).try_into().unwrap_or_default()),
                scripts: script_record_at_its_answer_cap(),
                graph_vars: graph_vars_at_their_cap(),
                graph: graph_state_at_its_cap(),
                ..Default::default()
            }),
            Message::DestructionStage(skymp::DestructionStage {
                refr: u32::MAX,
                stage: u8::MAX,
                destroyed: true,
                served: true,
                disabled: Some(true),
                deleted: Some(true),
                seq: u32::MAX,
                ..Default::default()
            }),
            // an alias fill and a world global report at their longest
            // (ADR-068 rung 4)
            Message::AliasFill(skymp::AliasFill { quest: u32::MAX, alias: u32::MAX, refr: u32::MAX, served: true, ..Default::default() }),
            Message::WorldGlobal(skymp::WorldGlobal {
                epoch: u32::MAX,
                stream: Some(true),
                entries: (0..cap::WORLD_GLOBALS)
                    .map(|_| skymp::WorldGlobalEntry { global: u32::MAX, value: f32::MAX })
                    .collect::<alloc::vec::Vec<_>>()
                    .try_into()
                    .unwrap_or_default(),
                served: true,
                ..Default::default()
            }),
            // the condition-read variables at their caps and a stage word at
            // its longest (ADR-068 rung 5)
            Message::ScriptVariables(script_variables_at_their_caps()),
            // the fullest own head parts report
            Message::OwnHeadParts(own_head_parts_at_their_caps()),
            Message::QuestStage(skymp::QuestStage { quest: u32::MAX, stage: u16::MAX, word: Some(u8::MAX), acting: Some(u32::MAX), served: Some(true), word_stages: Some(core::iter::repeat_n(u16::MAX, cap::WORD_STAGES).collect::<alloc::vec::Vec<u16>>().try_into().unwrap_or_default()), cause: Some(u8::MAX), root: Some("QF_dunEmbershardQST_000B6FEF.Fragment_16".try_into().unwrap_or_default()), cell: Some(u32::MAX), ..Default::default() }),
            // and its relay, the sequence carried (ADR-068)
            Message::SpSnippet(skymp::SpSnippet {
                class: "ObjectReference".try_into().unwrap_or_default(),
                function: "PlayAnimation".try_into().unwrap_or_default(),
                self_id: 0xfeff_ffff,
                snippet_idx: i64::from(u32::MAX),
                seq: Some(u32::MAX),
                keep: Some(u8::MAX),
                ..Default::default()
            }),
            Message::PerkState(skymp::PerkState {
                perks: core::iter::repeat_n(u32::MAX, cap::PERKS).collect::<alloc::vec::Vec<u32>>().try_into().unwrap_or_default(),
                points: u16::MAX,
                ..Default::default()
            }),
            Message::RaceMenuPreset(skymp::RaceMenuPreset {
                actor: u32::MAX,
                preset: "x".repeat(cap::RACEMENU_PRESET).try_into().unwrap_or_default(),
                ..Default::default()
            }),
            Message::ActorValues(skymp::ActorValues {
                bases: (0..cap::ACTOR_VALUES)
                    .map(|i| skymp::ActorValueBase { av: u8::try_from(i).unwrap_or(u8::MAX), base: f32::MAX })
                    .collect::<alloc::vec::Vec<_>>()
                    .try_into()
                    .unwrap_or_default(),
                skills: (0..cap::SKILLS)
                    .map(|i| skymp::SkillProgress { skill: u8::try_from(i).unwrap_or(u8::MAX), level: f32::MAX, xp: f32::MAX, threshold: f32::MAX })
                    .collect::<alloc::vec::Vec<_>>()
                    .try_into()
                    .unwrap_or_default(),
                xp: f32::MAX,
                threshold: f32::MAX,
                level: u16::MAX,
                legendary: (0..cap::SKILLS)
                    .map(|i| skymp::LegendarySkill { skill: u8::try_from(i).unwrap_or(u8::MAX), count: u16::MAX })
                    .collect::<alloc::vec::Vec<_>>()
                    .try_into()
                    .unwrap_or_default(),
                ..Default::default()
            }),
            Message::ConsoleOutput(skymp::ConsoleOutput {
                text: "x".repeat(cap::CONSOLE_OUTPUT).try_into().unwrap_or_default(),
                refused: true,
                ..Default::default()
            }),
            // a shot and its relay at their longest: every id a five-byte
            // varint, the launch carried
            Message::PlayerBowShot(skymp::PlayerBowShot {
                idx: u32::MAX,
                weapon_id: u32::MAX,
                ammo_id: u32::MAX,
                power: 1.0,
                is_sun_gazing: true,
                aim_angle: f32::MAX,
                aim_heading: f32::MAX,
                has_launch: true,
                origin_x: f32::MAX,
                origin_y: f32::MAX,
                origin_z: f32::MAX,
                launch_angle_x: f32::MAX,
                launch_angle_z: f32::MAX,
                ..Default::default()
            }),
            Message::ArrowShot(skymp::ArrowShot {
                idx: u32::MAX,
                weapon_id: u32::MAX,
                ammo_id: u32::MAX,
                power: 1.0,
                aim_angle: f32::MAX,
                aim_heading: f32::MAX,
                has_launch: true,
                origin_x: f32::MAX,
                origin_y: f32::MAX,
                origin_z: f32::MAX,
                launch_angle_x: f32::MAX,
                launch_angle_z: f32::MAX,
                ..Default::default()
            }),
            // a cast at its longest: every id and the hand a five-byte
            // varint, the graph's variables full, the launch carried
            Message::SpellCast(skymp::SpellCast {
                data: skymp::SpellCastData {
                    caster: u32::MAX,
                    target: u32::MAX,
                    spell: u32::MAX,
                    is_dual_casting: true,
                    interrupt_cast: true,
                    casting_source: i32::MIN,
                    aim_angle: f32::MAX,
                    aim_heading: f32::MAX,
                    has_launch: true,
                    origin_x: f32::MAX,
                    origin_y: f32::MAX,
                    origin_z: f32::MAX,
                    launch_angle_x: f32::MAX,
                    launch_angle_z: f32::MAX,
                    actor_animation_variables: skymp::ActorAnimationVariables {
                        booleans: alloc::vec![u8::MAX; cap::ANIM_VARS].try_into().unwrap_or_default(),
                        floats: alloc::vec![u8::MAX; cap::ANIM_VARS].try_into().unwrap_or_default(),
                        integers: alloc::vec![u8::MAX; cap::ANIM_VARS].try_into().unwrap_or_default(),
                    },
                    decal: Some(skymp::SpellDecal { normal_x: f32::MAX, normal_y: f32::MAX, normal_z: f32::MAX, material_id: u32::MAX }),
                    created_spell: Some(created_form_at_its_caps()),
                },
                ..Default::default()
            }),
        ];
        for m in samples {
            let bytes = postcard::to_allocvec(&m).unwrap_or_default();
            // the first byte is the variant index (a varint; every id fits in one byte)
            assert_eq!(bytes.first().copied().map(u32::from), Some(m.wire_id()), "{}", m.name());
            assert!(bytes.len() <= Message::max_len(m.wire_id()).unwrap_or(0), "{}", m.name());
        }
    }

    /// An own head parts report at its caps: the widest race
    /// and 64 parts at their widest varints, the overlay flag set.
    fn own_head_parts_at_their_caps() -> skymp::OwnHeadParts {
        skymp::OwnHeadParts {
            race: u32::MAX,
            parts: core::iter::repeat_n(u32::MAX, cap::HEADPARTS).collect::<alloc::vec::Vec<u32>>().try_into().unwrap_or_default(),
            overlay: true,
            ..Default::default()
        }
    }

    #[test]
    fn an_arrest_at_its_caps_fits_its_byte_cap() {
        // SCHEMA_VERSION 86: the wire id, a five-byte faction and sentence,
        // the outfit's tag and count's bytes and 32 items of a five-byte id
        // and a five-byte count; a 33rd item is no shape
        let full = Message::Arrest(skymp::Arrest {
            faction: u32::MAX,
            days: u32::MAX,
            outfit: (0..cap::ARREST_OUTFIT).map(|_| ItemDelta { item: FormId(u32::MAX), count: i32::MIN }).collect::<alloc::vec::Vec<_>>().try_into().ok(),
            ..Default::default()
        });
        assert_eq!(postcard::to_allocvec(&full).map(|b| b.len()), Ok(333));
        assert_eq!(Message::max_len(full.wire_id()), Some(512));
        let over: Result<bounded::Vec<ItemDelta, { cap::ARREST_OUTFIT }>, _> = (0..=cap::ARREST_OUTFIT).map(|_| ItemDelta { item: FormId(0x13105), count: 1 }).collect::<alloc::vec::Vec<_>>().try_into();
        assert!(over.is_err());
    }

    #[test]
    fn own_head_parts_at_their_caps_fit_their_byte_cap() {
        // SCHEMA_VERSION 50: the wire id, a five-byte race,
        // the count's one byte, 64 five-byte parts and the flag; a
        // seven-part overlay list, every id a three-byte varint,
        // costs 27
        let full = Message::OwnHeadParts(own_head_parts_at_their_caps());
        assert_eq!(postcard::to_allocvec(&full).map(|b| b.len()), Ok(328));
        assert_eq!(Message::max_len(full.wire_id()), Some(512));
        let overlay_report = Message::OwnHeadParts(skymp::OwnHeadParts {
            race: 0x88845,
            parts: alloc::vec![0x51612, 0x511a8, 0xee87f, 0xd82f6, 0x85de9, 0x85ddf, 0xf3916].try_into().unwrap_or_default(),
            overlay: true,
            ..Default::default()
        });
        assert_eq!(postcard::to_allocvec(&overlay_report).map(|b| b.len()), Ok(27));
        let over: Result<bounded::Vec<u32, { cap::HEADPARTS }>, _> = core::iter::repeat_n(1u32, cap::HEADPARTS + 1).collect::<alloc::vec::Vec<u32>>().try_into();
        assert!(over.is_err());
    }

    #[test]
    fn summon_at_its_longest_fits_its_byte_cap() {
        // SCHEMA_VERSION 57: the wire id, the local id,
        // the base, the effect and the spell at five-byte varints, the two
        // triple floats, the cell at a five-byte varint, the time and the
        // flag; since 58 the caster at a five-byte varint
        // last; the baseline's report (its caster 0 at one byte) costs 46
        let full = Message::Summon(skymp::Summon {
            local_id: u32::MAX,
            base_id: u32::MAX,
            effect_id: u32::MAX,
            spell_id: u32::MAX,
            pos: [f32::MAX; 3],
            rot: [f32::MAX; 3],
            world_or_cell: u32::MAX,
            remaining_s: f32::MAX,
            ended: true,
            caster_id: u32::MAX,
            ..Default::default()
        });
        assert_eq!(postcard::to_allocvec(&full).map(|b| b.len()), Ok(60));
        assert_eq!(Message::max_len(full.wire_id()), Some(64));
        let baseline = Message::Summon(skymp::Summon {
            local_id: 0xff00_08fd,
            base_id: 0x4e940,
            effect_id: 0x4e945,
            spell_id: 0x100e76,
            pos: [8849.0, -58073.0, 1446.0],
            rot: [0.0, 0.0, 2.46],
            world_or_cell: 0x3c,
            remaining_s: 59.5,
            ..Default::default()
        });
        assert_eq!(postcard::to_allocvec(&baseline).map(|b| b.len()), Ok(46));
    }

    /// A created form at its caps: every effect's MGEF, area and duration at
    /// five-byte varints, both floats carried.
    fn created_form_at_its_caps() -> skymp::CreatedForm {
        skymp::CreatedForm {
            kind: skymp::CREATED_POISON,
            effects: core::iter::repeat_n(
                skymp::CreatedEffect { mgef: u32::MAX, magnitude: f32::MAX, area: u32::MAX, duration: u32::MAX, cost: f32::MAX },
                cap::CREATED_EFFECTS,
            )
            .collect::<alloc::vec::Vec<_>>()
            .try_into()
            .unwrap_or_default(),
        }
    }

    /// A stack at its longest: every id a five-byte varint, every extra
    /// carried, the name at its cap, the three created forms at theirs and
    /// the owner.
    fn entry_at_its_caps() -> skymp::Entry {
        skymp::Entry {
            base_id: u32::MAX,
            count: u32::MAX,
            health: Some(f32::MAX),
            enchantment_id: Some(u32::MAX),
            max_charge: Some(f32::MAX),
            remove_enchantment_on_unequip: Some(true),
            charge_percent: Some(f32::MAX),
            name: Some("x".repeat(cap::NAME).try_into().unwrap_or_default()),
            soul: Some(u8::MAX),
            poison_id: Some(u32::MAX),
            poison_count: Some(u32::MAX),
            worn: Some(true),
            worn_left: Some(true),
            created_base: Some(created_form_at_its_caps()),
            created_enchantment: Some(created_form_at_its_caps()),
            created_poison: Some(created_form_at_its_caps()),
            owner_id: Some(u32::MAX),
        }
    }

    #[test]
    fn a_stack_with_its_created_forms_fits_its_messages_byte_caps() {
        // a created form at its caps is its kind, the count's byte and eight
        // effects of 23 bytes; a stack carries three behind their presence
        // bytes, so a put or a take at its longest is the wire id, the three
        // ids, the extras with the name at its cap, the three forms and the
        // owner (SCHEMA_VERSION 65)
        let form = created_form_at_its_caps();
        assert_eq!(postcard::to_allocvec(&form).map(|b| b.len()), Ok(186));
        let e = entry_at_its_caps();
        assert_eq!(postcard::to_allocvec(&e).map(|b| b.len()), Ok(877));
        let put = Message::PutItem(skymp::PutItem {
            base_id: u32::MAX,
            count: u32::MAX,
            target: u32::MAX,
            health: e.health,
            enchantment_id: e.enchantment_id,
            max_charge: e.max_charge,
            remove_enchantment_on_unequip: e.remove_enchantment_on_unequip,
            charge_percent: e.charge_percent,
            name: e.name.clone(),
            soul: e.soul,
            poison_id: e.poison_id,
            poison_count: e.poison_count,
            worn: e.worn,
            worn_left: e.worn_left,
            created_base: e.created_base.clone(),
            created_enchantment: e.created_enchantment.clone(),
            created_poison: e.created_poison.clone(),
            owner_id: e.owner_id,
            ..Default::default()
        });
        assert_eq!(postcard::to_allocvec(&put).map(|b| b.len()), Ok(883));
        assert_eq!(Message::max_len(put.wire_id()), Some(KIB));
        // a drop at its longest, a put's fields with a u64 base and no target
        // or worn flags (SCHEMA_VERSION 63), and the owner (66)
        let drop = Message::DropItem(skymp::DropItem {
            base_id: u64::MAX,
            count: u32::MAX,
            health: e.health,
            enchantment_id: e.enchantment_id,
            max_charge: e.max_charge,
            remove_enchantment_on_unequip: e.remove_enchantment_on_unequip,
            charge_percent: e.charge_percent,
            name: e.name.clone(),
            soul: e.soul,
            poison_id: e.poison_id,
            poison_count: e.poison_count,
            created_base: e.created_base.clone(),
            created_enchantment: e.created_enchantment.clone(),
            created_poison: e.created_poison.clone(),
            owner_id: e.owner_id,
            ..Default::default()
        });
        assert_eq!(postcard::to_allocvec(&drop).map(|b| b.len()), Ok(879));
        assert_eq!(Message::max_len(drop.wire_id()), Some(KIB));
        let take = Message::TakeItem(skymp::TakeItem {
            base_id: u32::MAX,
            count: u32::MAX,
            target: u32::MAX,
            name: e.name.clone(),
            health: e.health,
            enchantment_id: e.enchantment_id,
            max_charge: e.max_charge,
            remove_enchantment_on_unequip: e.remove_enchantment_on_unequip,
            charge_percent: e.charge_percent,
            soul: e.soul,
            poison_id: e.poison_id,
            poison_count: e.poison_count,
            worn: e.worn,
            worn_left: e.worn_left,
            created_base: e.created_base.clone(),
            created_enchantment: e.created_enchantment.clone(),
            created_poison: e.created_poison.clone(),
            owner_id: e.owner_id,
            ..Default::default()
        });
        assert_eq!(postcard::to_allocvec(&take).map(|b| b.len()), Ok(883));
        assert_eq!(Message::max_len(take.wire_id()), Some(KIB));
        let drink = Message::OnEquip(skymp::OnEquip { base_id: u32::MAX, created_base: Some(form), ..Default::default() });
        assert_eq!(postcard::to_allocvec(&drink).map(|b| b.len()), Ok(193));
        assert_eq!(Message::max_len(drink.wire_id()), Some(256));
        // a plain stack costs the three forms' presence bytes and the
        // owner's alone, and a plain equip report one
        let plain = skymp::Entry { base_id: 0x12eb7, count: 1, ..Default::default() };
        assert_eq!(postcard::to_allocvec(&plain).map(|b| b.len()), Ok(19));
        let equip = Message::OnEquip(skymp::OnEquip { base_id: 0x3eadd, ..Default::default() });
        assert_eq!(postcard::to_allocvec(&equip).map(|b| b.len()), Ok(5));
        let over: Result<bounded::Vec<skymp::CreatedEffect, { cap::CREATED_EFFECTS }>, _> =
            core::iter::repeat_n(skymp::CreatedEffect::default(), cap::CREATED_EFFECTS + 1).collect::<alloc::vec::Vec<_>>().try_into();
        assert!(over.is_err());
    }

    #[test]
    fn a_craft_report_at_its_caps_fits_its_byte_cap() {
        // the wire id, a five-byte bench and (since SCHEMA_VERSION 62) a
        // five-byte seq, 64 stacks lost and 64 gained at their longest and
        // 128 learned enchantments at five-byte varints
        let full = Message::CraftReport(skymp::CraftReport {
            workbench: u32::MAX,
            seq: u32::MAX,
            lost: core::iter::repeat_n(entry_at_its_caps(), cap::CRAFT_ROWS).collect::<alloc::vec::Vec<_>>().try_into().unwrap_or_default(),
            gained: core::iter::repeat_n(entry_at_its_caps(), cap::CRAFT_ROWS).collect::<alloc::vec::Vec<_>>().try_into().unwrap_or_default(),
            learned_enchantments: core::iter::repeat_n(u32::MAX, cap::CRAFT_LEARNED).collect::<alloc::vec::Vec<u32>>().try_into().unwrap_or_default(),
            ..Default::default()
        });
        let full_len = postcard::to_allocvec(&full).map(|b| b.len());
        assert_eq!(full_len, Ok(112_911));
        assert!(full_len.unwrap_or(usize::MAX) <= Message::max_len(full.wire_id()).unwrap_or(0));
        assert_eq!(Message::max_len(full.wire_id()), Some(112 * KIB));
        assert_eq!(full.name(), "CraftReport");
        assert_eq!(full.msg_type(), Some(84));
        assert_eq!(full.direction(), Direction::ClientToServer);
        // a brew of two ingredients into one potion: the bench at a
        // three-byte varint, two plain stacks lost, one created stack gained
        let brew = Message::CraftReport(skymp::CraftReport {
            workbench: 0x000b_e9a1,
            seq: 1,
            lost: alloc::vec![
                skymp::Entry { base_id: 0x0003_4cdd, count: 1, ..Default::default() },
                skymp::Entry { base_id: 0x0006_bc02, count: 1, ..Default::default() },
            ]
            .try_into()
            .unwrap_or_default(),
            gained: alloc::vec![skymp::Entry {
                base_id: 0x0003_eadd,
                count: 1,
                created_base: Some(skymp::CreatedForm {
                    kind: skymp::CREATED_POTION,
                    effects: alloc::vec![skymp::CreatedEffect { mgef: 0x0003_eb15, magnitude: 25.0, area: 0, duration: 0, cost: 12.5 }].try_into().unwrap_or_default(),
                }),
                ..Default::default()
            }]
            .try_into()
            .unwrap_or_default(),
            ..Default::default()
        });
        assert!(postcard::to_allocvec(&brew).map(|b| b.len()).unwrap_or(usize::MAX) < 128);
        // the answer's ack costs its presence byte and the seq (62)
        let answer = Message::SetInventory(skymp::SetInventory { craft_ack: Some(u32::MAX), ..Default::default() });
        assert_eq!(postcard::to_allocvec(&answer).map(|b| b.len()), Ok(8));
        let plain = Message::SetInventory(skymp::SetInventory::default());
        assert_eq!(postcard::to_allocvec(&plain).map(|b| b.len()), Ok(3));
    }

    #[test]
    fn an_engine_lock_write_fits_its_byte_cap() {
        // ADR-073 step 3: the wire id, a five-byte refr, the outcome,
        // the broken count, then `locked` and `level` behind their presence
        // bytes; a pick's report as canon sent it costs the two presence
        // bytes alone
        let write = Message::LockReport(skymp::LockReport {
            refr: u32::MAX,
            outcome: skymp::LOCK_ENGINE_WRITE,
            locked: Some(true),
            level: Some(u8::MAX),
            ..Default::default()
        });
        assert_eq!(postcard::to_allocvec(&write).map(|b| b.len()), Ok(12));
        assert_eq!(Message::max_len(write.wire_id()), Some(16));
        let pick = Message::LockReport(skymp::LockReport { refr: u32::MAX, ..Default::default() });
        assert_eq!(postcard::to_allocvec(&pick).map(|b| b.len()), Ok(10));
    }

    #[test]
    fn an_actor_claim_at_its_caps_fits_its_byte_cap() {
        // ADR-073 step 5a (SCHEMA_VERSION 47; the why since 49): the
        // wire id, a five-byte idx, the flag, then the purpose's two bytes,
        // three five-byte ids and the release's why, each behind
        // its presence byte; a
        // talk as canon sent it costs the five presence bytes alone
        let full = Message::ActorClaim(skymp::ActorClaim {
            idx: u32::MAX,
            claim: true,
            purpose: Some(u8::MAX),
            quest: Some(u32::MAX),
            package: Some(u32::MAX),
            scene: Some(u32::MAX),
            why: Some(u8::MAX),
            ..Default::default()
        });
        assert_eq!(postcard::to_allocvec(&full).map(|b| b.len()), Ok(29));
        assert_eq!(Message::max_len(full.wire_id()), Some(48));
        let talk = Message::ActorClaim(skymp::ActorClaim { idx: u32::MAX, claim: true, ..Default::default() });
        assert_eq!(postcard::to_allocvec(&talk).map(|b| b.len()), Ok(12));
    }

    #[test]
    fn an_entry_rides_inside_its_messages_byte_caps() {
        // SCHEMA_VERSION 40: the relay's longest entry is its
        // wire id, two five-byte varints and the entry's presence and byte,
        // and since SCHEMA_VERSION 60 the absent inventory's presence
        // byte, and since SCHEMA_VERSION 69 the absent script event's five
        // presence bytes, and since SCHEMA_VERSION 79 its absent name's; the
        // report's two ten-byte varints, the flag and the same two, and
        // since SCHEMA_VERSION 90 the absent merchant's and the absent
        // contents' presence bytes. The relay's cap is SetInventory's, for
        // the presser's inventory
        let relay = Message::RelayedActivation(skymp::RelayedActivation { target: u32::MAX, caster: u32::MAX, entry: Some(skymp::ENTRY_LEAVE), ..Default::default() });
        assert_eq!(postcard::to_allocvec(&relay).map(|b| b.len()), Ok(20));
        assert_eq!(Message::max_len(relay.wire_id()), Some(2 * MIB));
        let report = Message::Activate(skymp::Activate {
            data: skymp::ActivateData { caster: u64::MAX, target: u64::MAX, entry: Some(skymp::ENTRY_ENTER), ..Default::default() },
            ..Default::default()
        });
        assert_eq!(postcard::to_allocvec(&report).map(|b| b.len()), Ok(26));
        assert_eq!(Message::max_len(report.wire_id()), Some(3 * KIB));
        // a barter's hold at its widest: the merchant's ten-byte varint and
        // its presence byte in place of the entry's, and the absent
        // contents' presence byte
        let hold = Message::Activate(skymp::Activate {
            data: skymp::ActivateData { caster: u64::MAX, target: u64::MAX, merchant: Some(u64::MAX), ..Default::default() },
            ..Default::default()
        });
        assert_eq!(postcard::to_allocvec(&hold).map(|b| b.len()), Ok(35));
        // since SCHEMA_VERSION 90 a container's contents at their cap: a
        // presence byte, a two-byte length and 255 entries of a five-byte
        // item and a five-byte count, beside every other field at its widest
        let full = Message::Activate(skymp::Activate {
            data: skymp::ActivateData {
                caster: u64::MAX,
                target: u64::MAX,
                is_second_activation: true,
                entry: Some(u8::MAX),
                merchant: Some(u64::MAX),
                contents: (0..cap::SCRIPT_CALL_LANDED).map(|_| ItemDelta { item: FormId(u32::MAX), count: i32::MIN }).collect::<alloc::vec::Vec<_>>().try_into().ok(),
                ..Default::default()
            },
            ..Default::default()
        });
        assert!(matches!(&full, Message::Activate(a) if a.data.contents.as_ref().map(|c| c.len()) == Some(cap::SCRIPT_CALL_LANDED)));
        assert_eq!(postcard::to_allocvec(&full).map(|b| b.len()), Ok(2588));
        assert!(2588 <= Message::max_len(full.wire_id()).unwrap_or(0));
        // an absent entry, an absent inventory and an absent script event
        // with its absent name cost their presence bytes alone
        let plain = Message::RelayedActivation(skymp::RelayedActivation { target: u32::MAX, caster: u32::MAX, ..Default::default() });
        assert_eq!(postcard::to_allocvec(&plain).map(|b| b.len()), Ok(19));
    }

    #[test]
    fn caps_hold_at_decode() {
        type Three = bounded::Vec<u8, 3>;
        let ok = postcard::to_allocvec(&alloc::vec![1u8, 2, 3]).unwrap_or_default();
        assert_eq!(postcard::from_bytes::<Three>(&ok).map(|v| v.len()), Ok(3));
        let over = postcard::to_allocvec(&alloc::vec![1u8, 2, 3, 4]).unwrap_or_default();
        assert!(postcard::from_bytes::<Three>(&over).is_err());
        type Short = bounded::String<4>;
        let s = postcard::to_allocvec("hello").unwrap_or_default();
        assert!(postcard::from_bytes::<Short>(&s).is_err());
        let s = postcard::to_allocvec("hell").unwrap_or_default();
        assert_eq!(postcard::from_bytes::<Short>(&s).map(|v| v.len()), Ok(4));
    }

    #[test]
    fn a_huge_length_prefix_allocates_nothing_and_fails() {
        // varint 0xFFFFFFFF as a sequence length, then nothing
        let bytes = [0xFF, 0xFF, 0xFF, 0xFF, 0x0F];
        assert!(postcard::from_bytes::<bounded::Vec<u64, 4096>>(&bytes).is_err());
        assert!(postcard::from_bytes::<bounded::String<256>>(&bytes).is_err());
    }

    #[test]
    fn msg_t_is_zero_bytes_on_the_wire() {
        let bytes = postcard::to_allocvec(&skymp::DestroyActor { t: skymp::MsgT, idx: 5 })
            .unwrap_or_default();
        assert_eq!(bytes, vec![5u8]);
    }
}
