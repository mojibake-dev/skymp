//! Script natives (ADR-068, the one seam). A
//! script runs on the engine that owns its object, and every native it calls
//! passes the engine's one dispatch (NativeFunctionBase::Call), where the
//! platform reads the call's typed frame and the owner reports a tabled call
//! as ScriptCall (MsgType 75). The table is data, one row per native
//! ([`TABLE`], natives_table.rs, which wire-rules natives-gen writes from
//! natives_rules.rs's rules and its overlay, ADR-073 step 4;
//! the platform reads it through wire-client-ffi's generated header): what a
//! call is (kind), whose object it concerns (subject), who owns that object's
//! scripts (owner), who hears it (audience), what a receiver runs for it
//! (relay), what the server keeps of it (keep) and its parameters' types.
//! Since step 4's S5 every native of FunctionsDump.txt has a row: the
//! fifty-three live rows the seam judges, then every derived row staged
//! ([`Row::staged`]), which the seam counts by what it would do and runs as
//! before and the shape step refuses by its row (`E_SCRIPTCALL_ROW`) until
//! its batch unstages; a row is found through the generated index
//! ([`row_index`], O(1)).
//!
//! The server never understands an action: the shape is the gate, judged in
//! two steps. The shape step ([`ScriptCalls::shape`]) comes first, before the
//! core reads anything of the subject: the reporter is within its budget,
//! [`BURST`] then [`PER_SECOND`] a second, a token spent by every call that
//! reaches the step, refused or not (`E_SCRIPTCALL_RATE`); the pair is a
//! tabled action row the server relays (`E_SCRIPTCALL_ROW`); the arguments
//! are the row's count and kinds and the subject is one the reporter may name
//! (`E_SCRIPTCALL_ARGS`). So a flood of malformed calls is cut off by the
//! rate, and a call refused there costs the core no lookup (a subject the
//! server does not hold is read from its game-file record). The owner step
//! ([`ScriptCalls::owner`]) judges a shaped call over the facts the core then
//! gathers for its subject: a world object whose cell the reporter hosts at
//! the reported epoch (`E_SCRIPTCALL_OWNER`), a reference the server holds or
//! a game-file placement it holds none for, placed by its record
//! ([`SubjectKind::Record`]: a STAT or another base the loader never
//! attaches; since physics rung 4, the loader holds every movable
//! static, so Bleak Falls Sanctum's door FX is a held reference). A door's or
//! a container's call is dropped quietly (its open is Activate's isOpen, as
//! ObjectAnimation's handler drops it) and an actor's animation is refused as
//! the streams' (`E_SCRIPTCALL_ROW`: the row is local for an actor; an
//! actor's look row is its simulator's, below). A value is never judged
//! (ADR-062's amendment). An accepted call takes its subject's
//! next sequence (6.11 item 1: one per object, owned by the server, so a
//! receiver applies one object's relays in order and drops a stale one) and
//! goes to the row's audience but the reporter as the row's relay native.
//!
//! One state row passes too: a row the table keeps as evidence
//! ([`Keep::Evidence`], ProcessTrapHit's), which the core notes for its
//! subject and relays to no seat (a trap's hit on an NPC its host simulates is that NPC's death evidence for
//! the trap window, whenever the trap was set off). Its owner step judges the
//! subject as an actor the reporter simulates (its simulator, the death
//! report's own rule), never the reporter's own player; it reads no epoch and
//! takes no sequence ([`Verdict::Kept`]).
//!
//! Rung 4's state rows pass as records (ADR-068 rung 4 and its
//! amendment B): a
//! row the table keeps as its subject's record ([`Keep::Record`]: the ref
//! state's five, the standing's six, the two placements) is the subject's
//! owner's report of a state its engine changed, which the server records and
//! carries to every other seat as the record's own word, never as an action.
//! Its owner step ([`record_owner`]): a world object, held, placed by its
//! record, a door or a container among them, is its cell's host's at the
//! epoch; an actor is its simulator's (the epoch unread), and one nobody
//! simulates is its cell's host's at the epoch (an ambush draugr the loader
//! never held, placed by its ACHR's cell); a standing row is an NPC's alone,
//! its simulator's; the reporter's own player is no record row's
//! (`E_SCRIPTCALL_ROW`: rung 5's acting-player scope). An accepted record
//! takes its subject's next sequence, the one sequence the object's actions
//! and rung 3's script record share ([`Verdict::Record`]), and spends a
//! budget of its own ([`BURST_RECORD`] then [`PER_SECOND_RECORD`] a second),
//! so no state row is lost to an action burst. R2: the value is the owner's
//! engine's word, recorded; the record's own rule (wire-rules ref_state,
//! standing, placements) judges what it must.
//!
//! One everyone row passes as a record too (ADR-073 step 4's S6): ObjectReference.AddToMap, a quest script's
//! reveal of a map marker, which every seat that runs it reports
//! ([`RecordKind::Marker`]). Its owner step ([`marker_owner`]) asks no
//! object's owner: the subject is a map marker by the server's master-file
//! facts, and the calling script a quest's, a topic info's or a scene's
//! (QF, TIF or SF, by the game files' attachment) whose quest the server
//! holds live for the reporter. It takes no sequence and spends the record
//! rows' budget; the core records the marker with its travel flag for every
//! player the quest is shown to and relays it live to the others. R2
//! (recorded as reported: the marker, a cause attached and the cause's live
//! quest are consistency bounds, and the calling script is the reporter's
//! word), a stopgap until step 1's quest
//! record holds quest-owned markers.
//!
//! The look channel (ADR-068): during a firing its presser's
//! owner started, that seat owns the trap family trigger's own calls on
//! itself (a Tripwire's SetMotionType on its rope, a PressurePlate's 'Down'
//! and 'Up', the trigger's sound), which cross from the firing seat and play
//! on every other seat. A row the table marks [`Look::Also`] (the six action
//! rows) takes its own channel first and, from a seat that does not host the
//! subject's cell, the look channel; a row marked [`Look::Only`]
//! (SetMotionType, ApplyHavokImpulse, Sound.Play and CreateDetectionEvent)
//! has the look channel alone, CreateDetectionEvent's relayed to the cell's
//! host alone ([`Audience::Host`]) with its owner named as the reporter's
//! figure, so a guest's bone alarm still wakes the NPCs the host simulates. Its owner rule is wire-rules trigger_entry's firing_source over the
//! call's own facts ([`look_owner`]): the cell's host at the epoch, or a game
//! with the cell loaded one of whose actors stands within the subject's
//! firing reach, judged per call and never by a window anchored on the
//! firing's report (a Tripwire's and a bone alarm's motion calls come before
//! their own Activate: the window is the platform's). A look is relayed to
//! the subject's other listeners as the row's relay native, or as the call
//! itself for a row never relayed as an action, with the subject's next
//! sequence (none for a [`Subject::Arg0Method`] row, whose relay's self is
//! the method's own and shared by many triggers), kept nowhere (a firing's
//! look is a one-shot), and spends the subject's look cap ([`LOOK_BURST`]
//! then [`LOOK_PER_SECOND`] a second) beside the reporter's action budget.
//! Its refusals: `E_SCRIPTCALL_OWNER` (no host at the epoch and no game with
//! the cell loaded: the own channel's refusal stands), `E_SCRIPTCALL_FAR` (a
//! game with the cell loaded, none of whose actors stands within the reach),
//! `E_SCRIPTCALL_LOOK_RATE` and `E_SCRIPTCALL_ROW` (a look-only row on an
//! actor, a door or a container, the reporter's own player among them). R2:
//! that the reporter's press fired the trigger is its word, as an entry's firing
//! is.
//!
//! An actor's look rows (ADR-060's amendment, the Undead FX build): an
//! action row that is an
//! actor's look ([`Row::actor_look`]: EffectShader.Play and Stop,
//! VisualEffect.Play and Stop, Actor.SetEyeTexture, SetAlpha,
//! SetCriticalStage and AttachAshPile), whose asked owner (ADR-073 decision
//! 6) is the actor's simulator, is a look a script on an actor makes,
//! which the engine running that script plays and every other seat plays as
//! the call (ADR-068 decision 6: an actor's scripts are its simulator's). Its
//! owner step is an actor's ([`simulated_by_reporter`], the evidence row's
//! rule): the subject an actor the server holds, simulated by the reporter
//! now, the epoch unread; the reporter's own player, a world object, a door
//! or a container is refused by the row (`E_SCRIPTCALL_ROW`), another seat's
//! actor or one nobody simulates by its owner (`E_SCRIPTCALL_OWNER`), except
//! a dead thrall's look from the caster of the reanimate the server accepted
//! on it, for [`ASH_WINDOW_MS`] after its death ([`actor_look_owner`]: the
//! ash that vanilla's TurnToAsh makes on the caster's engine once ADR-060
//! ended the command at the death). An
//! accepted look goes to the actor's other listeners as the same native with
//! the next sequence of its relay's self, the receiver's key: the actor's for
//! a row on its self, the effect form's for a [`Subject::Arg0Method`] row
//! (one shader played on many actors keeps the server's order on every
//! receiver, and none is dropped as stale). The shaders', the visual
//! effects' and the eye texture's five are kept as the actor's look
//! ([`Keep::Look`], wire-rules actor_looks),
//! served with its create word and named on the
//! relay; SetAlpha, SetCriticalStage and AttachAshPile, one-shots, are kept
//! nowhere. R2: the look is the simulator's engine's word, its arguments
//! never judged.
//!
//! The place channel (ADR-063): a scene runs on one game, its owner's (a
//! relayed stage's Scene.Start is skipped on every other game), so a call its
//! own fragment makes of a row that renders on that game's player's screen
//! alone ([`Look::Place`]: a rumble, an image space, a fade, a message box,
//! the player's controls and camera) names its place, the cell that player
//! stands in (ScriptCall's `cell`). Its shape step
//! ([`ScriptCalls::shape_place`]) takes such a row alone, staged or live
//! (`E_SCRIPTCALL_ROW` for any other: a record's, a menu's or the world's
//! change stays on the game that ran it); its owner step ([`place`]) takes
//! the place from its host at the epoch alone (R1) and a cause that is a
//! scene's own fragment (`E_SCRIPTCALL_OWNER` otherwise). The core serves an
//! accepted call to every other game that has the place loaded
//! ([`Audience::Place`]) as the same native, each running it on its own
//! player; no sequence, nothing kept.

use std::collections::HashMap;

use crate::trigger_entry;

/// What a call of a native is (6.3's kind column).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Kind {
    /// A consequence the engine never saves (an animation event, a graph
    /// variable, an actor's shader): the call itself is the message, relayed
    /// to run on every other seat.
    Action,
    /// A consequence the engine saves for the object, carried by its change
    /// form or its typed verb (rungs 4 and 5), never relayed as an action.
    State,
    /// A call on what nobody owns (a quest, a global, an alias), run
    /// on every seat, its consequences meeting the gates at their own selves
    /// (rung 5).
    Everyone,
    /// A call whose consequence stays on its seat; never sent.
    Local,
    /// A call that creates a reference or starts a scene (ADR-073
    /// decision 6: a created reference is its creator's, a scene its
    /// starter's): judged as a state row until decision 13's
    /// placement ([`channel_of`]).
    Create,
}

/// Where a call's subject stands.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Subject {
    /// The call's self: a method native's.
    SelfRef,
    /// The call's first argument: a static native's target
    /// (Debug.SendAnimationEvent's reference).
    Arg0,
    /// The call's first argument, of a method native whose own self is
    /// another form: Sound.Play's source, the Sound its self. The message's
    /// selfId is the method's self, carried to
    /// the relay as its self; the subject is the first argument.
    Arg0Method,
    /// None: a static native on no object.
    Nothing,
}

/// Who owns the subject's scripts (6.6, ADR-063 decision 1). Since ADR-073
/// step 4's S4 the table names no owner a subject's kind would
/// infer (decision 6: "owners are asked, never inferred"): a row on a
/// subject asks, and each end keeps its runtime test until step 5's
/// owner_of (the server's owner steps over the facts the core gathers, the
/// platform's OwnedHere and OwnedForRecord).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Owner {
    /// Asked of owner_of at the call: the cell's host for a world object, the
    /// simulator for an actor, the toucher for a moving trap body, the
    /// player's own seat for its own actor (decision 6's open row kinds).
    Asked,
    /// The seat that created the subject or started the scene (decision 6;
    /// the starting seat for a scene, the stage's cause seat for a stage's).
    Creator,
    /// The seat's own game: a static on no object (the spec's New 1), or a
    /// row that never leaves its seat.
    Player,
    /// A quest's, a global's, an alias's: nobody's.
    Nobody,
}

/// Who hears an accepted call.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Audience {
    /// The subject's listeners.
    Listeners,
    /// Every seat.
    Everyone,
    /// No seat.
    Nobody,
    /// The subject's cell's host alone, the engine that simulates its NPCs
    /// (ADR-068: a trigger's CreateDetectionEvent during its
    /// firing, so a guest's bone alarm wakes the NPCs the host simulates).
    Host,
    /// The acting player's own game alone: a question about that player.
    Player,
    /// The seats that asked a question about the reporter's own player: its
    /// answer.
    Askers,
    /// The acting player's own game alone: an act a script another seat
    /// runs for that player makes on the player ([`Scoped::ActingSeatAlone`]
    /// rows: Game.TeachWord, ImageSpaceModifier.Apply, Debug.Notification;
    /// [`Scoped::OnActingPlayer`] rows called on the player:
    /// ObjectReference.AddItem, Actor.PlayIdle).
    Acting,
    /// The games that have the call's place loaded, but the reporter's: a
    /// call a scene's own fragment made of a row whose look is
    /// [`Look::Place`] on the game that runs the scene, run on each of them
    /// on its own player (ADR-063).
    Place,
}

/// What a receiver runs for an accepted call.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Relay {
    /// The same native with the same arguments.
    Same,
    /// A non-latent twin (6.11 item 2: a receiver never runs a latent native,
    /// so no guest stack waits) with the call's arguments at `args`, in that
    /// order: the twin's own, then any the latent call has beyond them, which
    /// name what its wait ends on (PlayAnimationAndWait's end event). The
    /// receiver runs the twin with its own and may wait for that end itself.
    Twin {
        /// The twin's class.
        cls: &'static str,
        /// The twin's name.
        func: &'static str,
        /// The call's arguments the twin takes, by index.
        args: &'static [u8],
    },
    /// Nothing: the row is never relayed.
    Never,
}

/// What the server keeps of an accepted call on its subject.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Keep {
    /// Nothing.
    Nothing,
    /// The call's behavior graph event as the subject's lastAnimation
    /// (CreateActor's prop, so a late joiner replays it); rung 7 retires it
    /// when the record carries the script's own state.
    Last,
    /// The call itself as evidence the core notes for its subject, relayed to
    /// no seat: a state row's call the subject's owner reports, which the
    /// rule passes though no action is relayed (ProcessTrapHit's: the
    /// simulator's word that a trap, its first argument, hit an actor it
    /// simulates, that actor's death evidence for the trap window). R2:
    /// recorded, the value never
    /// judged.
    Evidence,
    /// The call as its subject's record ([`RecordKind`]): a state row the
    /// subject's owner reports as its engine ran it, which the server
    /// records and carries to the other seats as the record's own word,
    /// never as an action (ADR-068 rung 4, the state rows). R2:
    /// recorded; the record's own rule judges what it must.
    Record(RecordKind),
    /// The call's behavior graph variable, its name and its value, kept on
    /// its subject with the call's sequence ([`variable_slot`] places it)
    /// and served with the subject's script record; the call is still
    /// relayed as an action (an
    /// owner reports a record only at a stack's end that moved its scripts'
    /// hash, so a stack whose only act is a SetAnimationVariable takes no
    /// new record, and a view stamped at the record's take would miss it).
    /// The three SetAnimationVariable rows. R2: recorded as reported, the
    /// value never judged.
    Variable,
    /// The call as its actor's look ([`LookKeep`], the Undead FX build):
    /// an actor's look row its simulator's
    /// script ran, kept on the actor by wire-rules actor_looks (the last Play
    /// per shader and per visual effect and the last eye texture, each
    /// cleared by its Stop or by None) and served with the actor's create
    /// word, so a seat whose subscription to the actor begins after the call
    /// draws what the simulator's engine drew. The call is still relayed as
    /// an action, its keep named on the relay ([`LookKeep::code`], SpSnippet's
    /// `keep`), so a receiver keeps it for its copy's 3D loads by the row's
    /// own word. R2: recorded as reported, the forms and the seconds never
    /// judged.
    Look(LookKeep),
}

/// Which look an actor's look row keeps on its actor ([`Keep::Look`]): a
/// Play is kept per (actor, form) until its Stop or its seconds run out, an
/// eye texture per actor until None or the next one.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum LookKeep {
    /// EffectShader.Play(akObject, afDuration): the shader on the actor, for
    /// its seconds, below 0 until its Stop.
    ShaderPlay,
    /// EffectShader.Stop(akObject): the shader's kept Play cleared.
    ShaderStop,
    /// VisualEffect.Play(akObject, afTime, akFacingObject): the effect on
    /// the actor, for its seconds, below 0 until its Stop, facing an object
    /// or None.
    EffectPlay,
    /// VisualEffect.Stop(akObject): the effect's kept Play cleared.
    EffectStop,
    /// Actor.SetEyeTexture(akNewTexture): the actor's eye texture; None
    /// clears the kept one.
    Eyes,
}

impl LookKeep {
    /// Its number on the wire (SpSnippet's `keep`, a served look's `keep`)
    /// and the bridge's: 1 a shader's Play, 2 its Stop, 3 a visual effect's
    /// Play, 4 its Stop, 5 an eye texture; 0 is no look.
    #[must_use]
    pub fn code(self) -> u8 {
        match self {
            LookKeep::ShaderPlay => 1,
            LookKeep::ShaderStop => 2,
            LookKeep::EffectPlay => 3,
            LookKeep::EffectStop => 4,
            LookKeep::Eyes => 5,
        }
    }

    /// The kind a code names, none for any other number.
    #[must_use]
    pub fn of_code(code: u8) -> Option<LookKeep> {
        match code {
            1 => Some(LookKeep::ShaderPlay),
            2 => Some(LookKeep::ShaderStop),
            3 => Some(LookKeep::EffectPlay),
            4 => Some(LookKeep::EffectStop),
            5 => Some(LookKeep::Eyes),
            _ => None,
        }
    }

    /// The kept look a call of this kind names: a Stop names its Play's,
    /// every other kind its own.
    #[must_use]
    pub fn kept_as(self) -> LookKeep {
        match self {
            LookKeep::ShaderStop => LookKeep::ShaderPlay,
            LookKeep::EffectStop => LookKeep::EffectPlay,
            other => other,
        }
    }

    /// A Stop, which clears what it names and keeps nothing.
    #[must_use]
    pub fn is_stop(self) -> bool {
        matches!(self, LookKeep::ShaderStop | LookKeep::EffectStop)
    }
}

/// Which record a row kept as its subject's record moves (ADR-068 rung
/// 4).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum RecordKind {
    /// A reference's engine state: Enable, EnableNoWait, Disable,
    /// DisableNoWait and Delete set its disabled and deleted flags
    /// (wire-rules ref_state), served and relayed as DestructionStage 78's
    /// disabled and deleted words (amendment B, read 7).
    RefState,
    /// An NPC's standing: its factions' ranks, its crime faction and its
    /// relationship ranks (wire-rules standing), relayed as applier
    /// snippets (W3: the server's half and T2 this rung).
    Standing,
    /// A script's placement at its self: PlaceAtMe and PlaceActorAtMe open a
    /// script set anchored at the self (wire-rules placements'
    /// `Anchor::SelfRef`), its pose the reporter's through PlacedRequest and
    /// PlacedReport (W3: no observe point on a seat this rung).
    Placement,
    /// A player's own race, learned spells and shouts and equipment (ADR-068
    /// rung 5, the two transformations): Actor.SetRace, AddSpell,
    /// RemoveSpell, AddShout, RemoveShout and EquipItem on the reporter's own
    /// player alone, judged by wire-rules player_own (the bound, the twin
    /// rule, the overlay) into its change form or its overlay. R1. Also
    /// Actor.ChangeHeadPart, and the player's inventory:
    /// ObjectReference.AddItem and RemoveItem, recorded as the seat reports
    /// them with no bound (R2, recorded as unvalidated).
    PlayerOwn,
    /// A quest's map marker (ADR-073 step 4's S6; a quest script's AddToMap
    /// reveals the marker on the map
    /// of everyone the quest is shown to): ObjectReference.AddToMap, an
    /// everyone row every seat that runs it reports, judged by
    /// [`marker_owner`] (the subject a map marker by the server's
    /// master-file facts, the calling script a quest's, a topic info's or a
    /// scene's whose quest the server holds live) and recorded with its
    /// travel flag on the map-markers record of every player the quest is
    /// shown to (the world's for a world
    /// quest, served at every login; the reporter's own for a quest each
    /// seat keeps), relayed live as AddToMap to the other players shown it.
    /// R2: recorded as reported, the marker, the cause and its live quest
    /// consistency bounds, the calling script the reporter's word (ADR-063's
    /// default rung). A
    /// stopgap (ADR-073 decision 5 (c)), replaced by step 1's quest
    /// record holding quest-owned markers (ADR-073 decision 2 (c)); deletes when
    /// that record serves them.
    Marker,
    /// An NPC's AI variables (ADR-062's SetAV row as amended: its
    /// simulator's, kept as its record so they follow the actor to the next
    /// game that simulates it): Actor.SetActorValue on Variable01 to
    /// Variable10, the values its packages' and idles' conditions read
    /// (WebIdleExit's GetActorValue(Variable03) == 5, a webbed actor's sit
    /// while Variable03 != 5), judged by wire-rules ai_variables, recorded on
    /// the actor's change form and carried to every seat with a copy as
    /// SetActorValue, at once and behind its create word. Any other actor
    /// value the call names runs on the simulator alone, as before. R2:
    /// recorded as the simulator's engine set it.
    AiVariables,
    /// A script's write to a form nobody owns (ADR-068, ADR-063): a
    /// faction's relation to another faction (Faction.SetAlly, SetEnemy and
    /// SetReaction) and an actor base's essential flag
    /// (ActorBase.SetEssential), everyone rows the game whose script made
    /// the write reports, judged by [`world_form_owner`] (the subject a
    /// record of the row's own class by the server's master-file facts) and
    /// by wire-rules world_forms into the world's record, the writes that
    /// still stand in their order, relayed to every other game as the same
    /// native and served at every login. R2: recorded as reported, the
    /// forms' classes and the record's size consistency bounds.
    WorldForm,
    /// An owner's write to its reference's destruction (ADR-068, ADR-063):
    /// SetDestroyed sets or lifts the destroyed flag and ClearDestruction
    /// takes the stage to none (wire-rules destruction's `write`), the
    /// record DestructionStage 78's reports only move forward. A world
    /// object's, its cell's host's at the epoch as the ref state's is;
    /// relayed to the reference's other listeners as the same native with
    /// the object's sequence, and served with the record. R2: recorded as
    /// the owner's script made it.
    Destruction,
    /// An owner's reset of its reference (ADR-095 decisions 1 and 4,
    /// ADR-068): the cell's host's ObjectReference.Reset, a script's or the
    /// cell's reset pass's, returns what the server records of the reference
    /// to what its cell's reset makes of it, once per grant (wire-rules
    /// reset's `judge`): a dead NPC stood at its placement, a harvested flora
    /// or a taken item back, its script record dropped. A container's
    /// contents are never rolled by the server: the report's own (`landed`,
    /// R2) are the record, once per grant for an ordinary container and once
    /// a day for a merchant's. Any reference's, its cell's host's at the
    /// epoch (an actor's simulator's while one simulates it); a container a
    /// player holds is its holder's alone (ADR-063: a container's opener owns
    /// it, [`Facts::holder`]); every game that watches it hears the record.
    Reset,
}

impl RecordKind {
    /// The bridge's number for the kind: 1 the ref state, 2 the standing, 3
    /// a placement, 4 a player's own, 5 a quest's map marker, 6 an NPC's AI
    /// variables, 7 a write to a form nobody owns, 8 an owner's write to a
    /// reference's destruction, 9 an owner's reset of a container; 0 is no
    /// record.
    #[must_use]
    pub fn code(self) -> u8 {
        match self {
            RecordKind::RefState => 1,
            RecordKind::Standing => 2,
            RecordKind::Placement => 3,
            RecordKind::PlayerOwn => 4,
            RecordKind::Marker => 5,
            RecordKind::AiVariables => 6,
            RecordKind::WorldForm => 7,
            RecordKind::Destruction => 8,
            RecordKind::Reset => 9,
        }
    }
}

/// Whether a call of a row may cross as a firing's look (ADR-068):
/// a trap family
/// trigger's own call on itself during a firing its presser's owner
/// started, reported from that seat.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Look {
    /// Never a look.
    Never,
    /// Its own channel first, then, from a seat that does not host the
    /// subject's cell, the look channel (the six action rows).
    Also,
    /// The look channel alone (SetMotionType, ApplyHavokImpulse, Sound.Play).
    Only,
    /// Never a firing's look: the call renders on its game's own player's
    /// screen alone (a rumble, an image space, a fade, a message, the
    /// player's controls and camera), so a scene's own fragment's call of
    /// it, which runs on the scene's game alone, crosses with its place to
    /// every other game that has the place loaded, each running it on its
    /// own player ([`Audience::Place`], ADR-063).
    Place,
}

/// What the platform's seam or the client does with a row's call beyond its
/// other cells (ADR-073 step 4's S4): the seam's name lists
/// (ScriptNatives.cpp's ten and the V-scene's scene starts) made one column,
/// set by the overlay's entries. Each code is a list under decision 5 and
/// says its class, its replacing rule and its deleting condition in
/// [`Hook::line`], the "Content-specific code:" line of [`Hook::verb`]'s doc.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Hook {
    /// Nothing beyond the row's other cells.
    None,
    /// Actor.Kill, KillSilent: batched, the death report's cause 3.
    DeathReport,
    /// ObjectReference.SetDestroyed on a trap family reference: batched,
    /// DestructionStage's single-use result (ADR-068).
    TrapDestroyed,
    /// ObjectReference.SetMotionType on a trap family body: batched for the
    /// prop claim, neutralized on a followed body.
    TrapMotion,
    /// ObjectReference.ApplyHavokImpulse on a trap family body: as
    /// [`Hook::TrapMotion`], its magnitude the neutral argument.
    TrapImpulse,
    /// ReferenceAlias.ForceRefTo, Clear: batched on every seat as AliasFill
    /// 79 (ADR-068 rung 4, amendment B).
    AliasFill,
    /// Game.GetPlayer: its result the acting player's figure inside another
    /// player's acting scope (rung 5's return swap).
    ActingReturn,
    /// Quest.SetCurrentStageID: the acting scope carried to the stage it
    /// sets, its cause marked (read 7's propagation).
    QuestStage,
    /// Quest.Start: as [`Hook::QuestStage`], for the start.
    QuestStart,
    /// Quest.Stop: as [`Hook::QuestStage`], for the stop.
    QuestStop,
    /// GlobalVariable.SetValue: never written on a player's own global inside
    /// another player's acting scope; from a press or an entry the call is
    /// forwarded for that player's own game to make ([`act`]).
    PlayerGlobal,
    /// ObjectReference.PlaceAtMe: a helper's placement inside this seat's own
    /// player's effect.
    EffectHelper,
    /// ObjectReference.Delete: a helper let go.
    HelperDelete,
    /// ObjectReference.AddItem: a leveled list on the seat's own player
    /// parked until its roll lands.
    LeveledLanding,
    /// Scene.Start, ForceStart: counted and run inside a scope rooted at a
    /// relay (ADR-073).
    SceneStart,
    /// ObjectReference.GetItemCount: on the acting player's figure inside
    /// another player's acting scope, its answer the server's record of
    /// that player's inventory, carried in by the relayed press.
    ActingInventory,
    /// ObjectReference.PushActorAway onto another player's figure, skipped on
    /// the seat whose script calls it: the figure is thrown by its player's
    /// own game alone, and every other screen follows that throw's stream
    /// (ADR-063: a player's body is its own game's). A
    /// hook on a staged row, read by the platform's OnStaged.
    PushFigure,
    /// Actor.HasLOS on the acting player's figure inside another player's
    /// acting scope: answered from that player's own game's look, asked of
    /// it through the server as a question on ScriptCall and answered on
    /// the same message; a staged row's, read by the platform's OnStaged.
    ActingLook,
    /// ObjectReference.Activate called inside an acting scope with its
    /// script events (abDefaultProcessingOnly false): the scope is carried
    /// to the activated reference, whose OnActivate handlers run for the
    /// scope's player as a relayed press's do.
    ActingActivation,
    /// Form.RegisterForAnimationEvent and UnregisterForAnimationEvent on the
    /// acting player's figure inside another player's acting scope: run
    /// where the script runs, and forwarded too, for that player's own game
    /// to make on its own player, whose graph is the one that raises the
    /// event; a staged row's, read by the platform's OnStaged.
    ActingListen,
    /// Actor.IsInCombat on another player's figure: answered by the engine's
    /// rule for a player, asked of the figure on this game (a combat group
    /// with members holds it as a target), in place of the actor's own
    /// combat controller, which a figure never has; a staged row's, read by
    /// the platform's OnStaged. Nothing is sent.
    FigureCombat,
    /// GlobalVariable.GetValue on a player's own global inside another
    /// player's acting scope: answered with the acting player's value, which
    /// reaches this game with that player's figure (PlayerGlobals' `actor`),
    /// in place of this game's own; a staged row's, read by the platform's
    /// OnStaged. Nothing is sent.
    ActingGlobal,
}

impl Hook {
    /// Every code, in the order of its number.
    pub const ALL: [Hook; 22] = [
        Hook::None,
        Hook::DeathReport,
        Hook::TrapDestroyed,
        Hook::TrapMotion,
        Hook::TrapImpulse,
        Hook::AliasFill,
        Hook::ActingReturn,
        Hook::QuestStage,
        Hook::QuestStart,
        Hook::QuestStop,
        Hook::PlayerGlobal,
        Hook::EffectHelper,
        Hook::HelperDelete,
        Hook::LeveledLanding,
        Hook::SceneStart,
        Hook::ActingInventory,
        Hook::PushFigure,
        Hook::ActingLook,
        Hook::ActingActivation,
        Hook::ActingListen,
        Hook::FigureCombat,
        Hook::ActingGlobal,
    ];

    /// The code's number, skymp_wire.h's `SKYMP_NATIVE_HOOK_*`.
    #[must_use]
    pub fn code(self) -> u8 {
        match self {
            Hook::None => 0,
            Hook::DeathReport => 1,
            Hook::TrapDestroyed => 2,
            Hook::TrapMotion => 3,
            Hook::TrapImpulse => 4,
            Hook::AliasFill => 5,
            Hook::ActingReturn => 6,
            Hook::QuestStage => 7,
            Hook::QuestStart => 8,
            Hook::QuestStop => 9,
            Hook::PlayerGlobal => 10,
            Hook::EffectHelper => 11,
            Hook::HelperDelete => 12,
            Hook::LeveledLanding => 13,
            Hook::SceneStart => 14,
            Hook::ActingInventory => 15,
            Hook::PushFigure => 16,
            Hook::ActingLook => 17,
            Hook::ActingActivation => 18,
            Hook::ActingListen => 19,
            Hook::FigureCombat => 20,
            Hook::ActingGlobal => 21,
        }
    }

    /// The code's name in the ledger and the generated client file.
    #[must_use]
    pub fn name(self) -> &'static str {
        match self {
            Hook::None => "",
            Hook::DeathReport => "death-report",
            Hook::TrapDestroyed => "trap-destroyed",
            Hook::TrapMotion => "trap-motion",
            Hook::TrapImpulse => "trap-impulse",
            Hook::AliasFill => "alias-fill",
            Hook::ActingReturn => "acting-return",
            Hook::QuestStage => "quest-stage",
            Hook::QuestStart => "quest-start",
            Hook::QuestStop => "quest-stop",
            Hook::PlayerGlobal => "player-global",
            Hook::EffectHelper => "effect-helper",
            Hook::HelperDelete => "helper-delete",
            Hook::LeveledLanding => "leveled-landing",
            Hook::SceneStart => "scene-start",
            Hook::ActingInventory => "acting-inventory",
            Hook::PushFigure => "push-figure",
            Hook::ActingLook => "acting-look",
            Hook::ActingActivation => "acting-activation",
            Hook::ActingListen => "acting-listen",
            Hook::FigureCombat => "figure-combat",
            Hook::ActingGlobal => "acting-global",
        }
    }

    /// The verb doc whose Ownership section carries the
    /// code's "Content-specific code:" line; none for [`Hook::None`].
    #[must_use]
    pub fn verb(self) -> &'static str {
        match self {
            Hook::None => "",
            Hook::DeathReport => "npc-fate",
            Hook::TrapDestroyed | Hook::TrapMotion | Hook::TrapImpulse => "traps",
            Hook::AliasFill | Hook::ActingReturn | Hook::QuestStage | Hook::QuestStart | Hook::QuestStop | Hook::SceneStart | Hook::ActingInventory => "quest-stage",
            Hook::PlayerGlobal => "player-globals",
            Hook::EffectHelper | Hook::HelperDelete => "second-hand",
            Hook::LeveledLanding => "papyrus-events",
            Hook::PushFigure => "push",
            Hook::ActingLook => "player-look",
            Hook::ActingActivation | Hook::ActingListen => "forward",
            Hook::FigureCombat => "the-player",
            Hook::ActingGlobal => "player-globals",
        }
    }

    /// The code's line under ADR-073 decision 5: its class ((a) a
    /// declared R3 set, (b) a consistency bound, (c) a stopgap), and for a
    /// stopgap the rule that replaces it and the condition that deletes it.
    #[must_use]
    pub fn line(self) -> &'static str {
        match self {
            Hook::None => "",
            Hook::DeathReport => "Actor.Kill and KillSilent are batched for the client's DeathReportService, which reads a script's kill as cause 3: a stopgap (ADR-073 decision 5 (c)), replaced by step 7's observe point (decision 10: the actor's change form carries its death); deletes when ChangeForm 72 carries a living actor's death and the death report reads its cause there",
            Hook::TrapDestroyed => "ObjectReference.SetDestroyed on a trap family reference is batched as DestructionStage's single-use result (ADR-068): a stopgap (ADR-073 decision 5 (c)), replaced by step 7's observe point (decision 10: the reference's change form carries its destroyed flag); deletes when ChangeForm 72 carries a non-actor reference's destruction",
            Hook::TrapMotion => "ObjectReference.SetMotionType on a trap family body is batched for PropService's claim and, on a body another seat streams, run with motion type 4 (Keyframed) (ADR-068): a stopgap (ADR-073 decision 5 (c)), replaced by ADR-071's one prop stream (every Havok body one prop row, owned by the engine that set it moving); deletes when a trap body's claim comes from that stream's own motion read",
            Hook::TrapImpulse => "ObjectReference.ApplyHavokImpulse on a trap family body is batched for PropService's claim and, on a body another seat streams, run with magnitude 0 (ADR-068): a stopgap (ADR-073 decision 5 (c)), replaced by ADR-071's one prop stream; deletes with the trap-motion hook",
            Hook::AliasFill => "ReferenceAlias.ForceRefTo and Clear are batched on every seat as AliasFill 79 (ADR-068 rung 4, amendment B): a stopgap (ADR-073 decision 5 (c)), replaced by step 7's observe point (decision 10: the quest's change form carries its alias fills, assumed); deletes when ChangeForm 72 carries a quest's aliases",
            Hook::ActingReturn => "Game.GetPlayer's result is the acting player's figure inside another player's acting scope (ADR-068 rung 5's return swap): a stopgap (ADR-073 decision 5 (c)), replaced by the singleton sink evidence (a read whose result is the player singleton, by its sink); deletes when a trace reads GetPlayer's result as the singleton and the rule keys on it",
            Hook::QuestStage => "Quest.SetCurrentStageID carries the acting scope to the stage it sets and marks its cause: a stopgap (ADR-073 decision 5 (c)), replaced by ADR-073 decision 2 (c)'s quest record (the server's record of the quest's stages and run words) carrying the stage's cause as decision 11's cause key; deletes when step 1's quest record and the forward take the cause from the record alone",
            Hook::QuestStart => "Quest.Start carries the acting scope to the start and marks its cause: as the quest-stage hook, a stopgap (ADR-073 decision 5 (c)) with the same replacing rule and deleting condition",
            Hook::QuestStop => "Quest.Stop carries the acting scope to the stop and marks its cause: as the quest-stage hook, a stopgap (ADR-073 decision 5 (c)) with the same replacing rule and deleting condition",
            Hook::PlayerGlobal => "GlobalVariable.SetValue is skipped on a player's own global (playerGlobals) inside another player's acting scope, and forwarded to that player's own game from a press or an entry: a stopgap (ADR-073 decision 5 (c)), replaced by the acting-seat rule keyed on a global ADR-073 makes derived (playerGlobals from every reader); deletes when playerGlobals is derived and the scoped column carries it",
            Hook::EffectHelper => "ObjectReference.PlaceAtMe of an activator, a static or a light inside this seat's own player's effect places a local helper: a declared R3 set (ADR-073 decision 5 (a): an effect's local helpers, ADR-073's R3 list), its natives named by this hook until decision 13's spell channel types a spell's placement; deletes with spellPlacedObjects when that channel lands",
            Hook::HelperDelete => "ObjectReference.Delete on a local helper lets it go: the effect-helper hook's declared R3 set (ADR-073 decision 5 (a)), deleting with it",
            Hook::LeveledLanding => "ObjectReference.AddItem of a leveled list on the seat's own player is parked until its AddItemFunctor lands the roll (the leveled roll's landing): a stopgap (ADR-073 decision 5 (c)), replaced by step 7's observe point (decision 10: the player's inventory change form carries what landed); deletes when the player's inventory travels by its change form",
            Hook::SceneStart => "Scene.Start and ForceStart are counted and run inside a scope rooted at a relay (ADR-073): a stopgap (ADR-073 decision 5 (c)), replaced by step 5a's scene row (decision 6: the starting seat, the stage's cause seat, claims the scene's actors); deletes at 5a's scene row",
            Hook::ActingInventory => "ObjectReference.GetItemCount on the acting player's figure inside another player's acting scope answers the server's record of that player's inventory, carried in by the relayed press (ADR-063: one owner per inventory, no figure inventory): a stopgap (ADR-073 decision 5 (c)), replaced by step 7's observe point (decision 10: the player's inventory travels by its change form, every seat reading the one record); deletes when a figure's inventory reads take the player's record from that change form",
            Hook::PushFigure => "ObjectReference.PushActorAway onto another player's figure (an actor with a dynamic form id on base 0x7, the server's IsCreatedAsPlayer) runs on the seat whose own player pushes and is skipped on every other, and a push onto a seat's own player by another player's figure is skipped there, so the pusher's own game throws its copy and claims the body for the flight while every other screen follows that throw's live-body stream until its rest hands the body back (a player's body is its pusher's for the throw, as its gripper's for a grip): a stopgap (ADR-073 decision 5 (c)), replaced by the row's subject the pushed actor (Subject::Arg0Method) with its owner asked (decision 6), a player's figure answered by its pusher's seat for the throw and a knocked NPC by the seat whose cause moved it; deletes when owner_of answers a knock's cause seat and the row is unstaged with its target the subject",
            Hook::ActingLook => "Actor.HasLOS on the acting player's figure inside another player's acting scope answers that player's own game's look at the target (the engine's test refuses a subject that is not its own player when the target is no actor): the seam asks that game through the server (a question on ScriptCall) and keeps its answers (ScriptCall's answer, setPlayerLook), and answers false while none stands; ADR-073 decision 5 (a), a player's own camera (R3), its own game's",
            Hook::ActingActivation => "ObjectReference.Activate called with its script events (abDefaultProcessingOnly false) inside an acting scope arms the activated reference for the scope's player, so the OnActivate it raises there runs for that player as a relayed press's does (ADR-086: the one script channel): a stopgap (ADR-073 decision 5 (c)), replaced by the singleton sink evidence the acting-return hook waits for (a script's read of the player, by its sink, wherever the script's stack is rooted); deletes with the acting-return hook",
            Hook::ActingListen => "Form.RegisterForAnimationEvent and UnregisterForAnimationEvent on the acting player's figure inside another player's acting scope run where the script runs and are forwarded too, so that player's own game registers the same reference on its own player, whose graph raises the event (ADR-086: the one script channel; ADR-063: a player's body is its own game's): a stopgap (ADR-073 decision 5 (c)), replaced by the singleton sink evidence the acting-return hook waits for (a script's registration on the player, by its sink); deletes with the acting-return hook",
            Hook::FigureCombat => "Actor.IsInCombat on another player's figure (an actor with a dynamic form id on base 0x7, the server's IsCreatedAsPlayer) answers the engine's rule for a player, asked of the figure on this game: a combat group with members holds it as a target. The engine's own test reads the actor's combat controller, which a figure never has, so a script asking whether that player is in combat was answered no in a fight. The game that runs the fighting actors computes the answer (R2) and nothing is sent (ADR-063, ADR-086): a stopgap (ADR-073 decision 5 (c)), replaced by one rule that answers every player test asked of a figure, a condition's as a script's; deletes when that rule answers a figure's combat state",
            Hook::ActingGlobal => "GlobalVariable.GetValue on a player's own global (playerGlobals) inside another player's acting scope answers that player's value, held with its figure on this game (PlayerGlobals' actor): a stopgap (ADR-073 decision 5 (c)), replaced by the acting-seat rule keyed on a global ADR-073 makes derived; deletes with the player-global hook",
        }
    }
}

/// A parameter's Papyrus type, as the platform reads the frame's variable.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Param {
    /// Bool.
    Bool,
    /// Int, a number on the wire.
    Int,
    /// Float, a number on the wire.
    Float,
    /// String.
    String,
    /// An object, its form id and type name on the wire, or None.
    Object,
    /// An array of Bools: the wire's SnippetArg carries no array, so a row
    /// with an array parameter is never relayed and no call fits it.
    BoolArray,
    /// An array of Ints.
    IntArray,
    /// An array of Floats.
    FloatArray,
    /// An array of Strings.
    StringArray,
    /// An array of objects.
    ObjectArray,
}

impl Param {
    /// Whether the parameter is an array, which no call on the wire fits.
    #[must_use]
    pub fn is_array(self) -> bool {
        matches!(self, Param::BoolArray | Param::IntArray | Param::FloatArray | Param::StringArray | Param::ObjectArray)
    }
}

/// What a call does inside another player's acting scope (the spec's New
/// 1), the platform's to read from the row (SkympNativeRow's `scoped`;
/// ADR-073: one copy of the rule, natives-gen
/// its maker, the overlay's stopgaps on it reaching the seam).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Scoped {
    /// It runs as the scope has it (the acting scope's swaps).
    Runs,
    /// It runs on the acting player's seat alone, skipped on the others, keyed on the
    /// row's subject instead of a name.
    ActingSeatAlone,
    /// Called on the acting player (the figure the scope swapped in, as the
    /// call's self or its first argument), it runs on the acting player's
    /// seat alone, on that seat's own player; on any other subject it runs
    /// as the scope has it (ADR-063: a player's own game owns that player).
    OnActingPlayer,
}

/// One native's row of the table.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Row {
    /// The native's Papyrus class.
    pub cls: &'static str,
    /// The native's name.
    pub func: &'static str,
    /// What a call of it is.
    pub kind: Kind,
    /// Where its subject stands.
    pub subject: Subject,
    /// Who owns the subject's scripts.
    pub owner: Owner,
    /// Who hears an accepted call.
    pub audience: Audience,
    /// What a receiver runs for one.
    pub relay: Relay,
    /// What the server keeps of one.
    pub keep: Keep,
    /// Whether a call of it may cross as a firing's look, or with its place
    /// as a render on one player's screen.
    pub look: Look,
    /// What a call of it does inside another player's acting scope.
    pub scoped: Scoped,
    /// Its parameters in order (FunctionsDump.txt's types for the native).
    pub params: &'static [Param],
    /// What the seam or the client does with its call beyond the rest.
    pub hook: Hook,
    /// The native is latent (FunctionsDump.txt's isLatent), which the
    /// platform's install check holds against the VM's own binding.
    pub latent: bool,
    /// A derived row (ADR-073 step 4's S5): the seam counts its call
    /// by what it would do and runs it as before, and the server refuses it
    /// by its row (`E_SCRIPTCALL_ROW`) until its batch unstages (S8). The
    /// live rows (the fifty-three) are never staged.
    pub staged: bool,
}

include!("natives_table.rs");

/// The generated index's empty slot.
const NO_ROW: u16 = u16::MAX;

/// A pair's key for the generated index: FNV-1a over the class's and the
/// name's bytes lower-cased, a dot between (Papyrus names compare without
/// case). natives-gen places each row by it; [`row_index`] finds one by it.
#[must_use]
pub fn row_key_hash(cls: &str, func: &str) -> u64 {
    let mut hash: u64 = 0xcbf2_9ce4_8422_2325;
    for b in cls.bytes().chain(std::iter::once(b'.')).chain(func.bytes()) {
        hash = (hash ^ u64::from(b.to_ascii_lowercase())).wrapping_mul(0x0100_0000_01b3);
    }
    hash
}

/// The first slot a key's probe reads in [`INDEX`].
#[must_use]
pub fn index_slot(hash: u64) -> usize {
    usize::from(u16::try_from(hash & 0xffff).unwrap_or(0)) & INDEX_MASK
}

/// The natives whose relay sends a behavior graph event, the family
/// ObjectAnimation (MsgType 71) carried: an accepted call of a row relayed
/// as one of these also writes the "animates" line ObjectAnimation's handler
/// wrote, until rung 7 retires
/// lastAnimation. Content-specific code (ADR-073 decision 5): a
/// stopgap (ADR-073 decision 5 (c)), replaced by rung 7's script record carrying the
/// graph's own state; deletes with lastAnimation at rung 7. The client reads
/// it through natives-gen's NATIVE_GRAPH_EVENT_RELAYS, never a copy
/// ([`relays_graph_event`]).
const GRAPH_EVENT_RELAYS: [(&str, &str); 2] = [("ObjectReference", "PlayAnimation"), ("Debug", "SendAnimationEvent")];

/// Whether a relay of `cls`.`func` sends a behavior graph event
/// ([`GRAPH_EVENT_RELAYS`]); names compare without case.
#[must_use]
pub fn relays_graph_event(cls: &str, func: &str) -> bool {
    GRAPH_EVENT_RELAYS.iter().any(|(c, f)| c.eq_ignore_ascii_case(cls) && f.eq_ignore_ascii_case(func))
}

/// The most arguments a relay carries: a game native takes at most eleven
/// (CommonLibSSE-NG src/RE/N/NativeFunctionBase.cpp:15, "native supports max
/// 11"), and a row with more (the platform's own TESModPlatform.Add and
/// AddItemEx, twelve) is never relayed: natives_rules' derive gives it
/// `Relay::Never` (ADR-073).
pub const MAX_RELAYED_ARGS: usize = 11;

/// The most parameters a row may declare: a plugin's native takes
/// twenty-one (a ride-control script's data setter), past the dump's
/// longest, twelve. The platform's row holds this many parameter cells
/// (wire-client-ffi's SKYMP_NATIVE_MAX_PARAMS), and natives_rules refuses a
/// native that declares more, so no table is generated that the platform
/// could not hold.
pub const MAX_PARAMS: usize = 24;

/// Argument indices for a relay of every argument, at most
/// [`MAX_RELAYED_ARGS`].
const EVERY_ARG: [u8; MAX_RELAYED_ARGS] = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10];

/// Where the players' figures and the server's own forms begin: a client
/// names neither (the server does).
const SERVER_NAMED: u32 = 0xff00_0000;

/// The reporter's own player as its engine names it (the player character's
/// form id): the subject a reporter names for its own actor.
const OWN_PLAYER: u32 = 0x14;

/// What a refusal of a [`SubjectKind::Record`] subject adds to its words:
/// the server holds no reference for it and placed it by its record.
const BY_RECORD: &str = " (a reference the server does not load, placed by its game-file record)";

/// The row of `cls`.`func`, its place in [`TABLE`]; Papyrus names compare
/// without case. O(1) through the generated open-addressed [`INDEX`]
/// (ADR-073 step 4's S5: the bridge asks it before the shape
/// step's rate, so no packet scans the table): a probe from the key's slot
/// reads at most the table's longest run, which natives-gen fixes and the
/// tests pin, and stops at the first empty slot.
#[must_use]
pub fn row_index(cls: &str, func: &str) -> Option<usize> {
    let start = index_slot(row_key_hash(cls, func));
    for probe in 0..INDEX.len() {
        let at = start.wrapping_add(probe) & INDEX_MASK;
        let row = *INDEX.get(at)?;
        if row == NO_ROW {
            return None;
        }
        let i = usize::from(row);
        if TABLE.get(i).is_some_and(|r| r.cls.eq_ignore_ascii_case(cls) && r.func.eq_ignore_ascii_case(func)) {
            return Some(i);
        }
    }
    None
}

/// The row of `cls`.`func`.
#[must_use]
pub fn row(cls: &str, func: &str) -> Option<&'static Row> {
    row_index(cls, func).and_then(|i| TABLE.get(i))
}

impl Row {
    /// An actor's look row (the Undead FX build; ADR-073 decision 6's asked
    /// owner, the actor's simulator, [`actor_look_owner`]): an action row an
    /// effect form's look keeps on its actor ([`Keep::Look`]), or an action
    /// row of the Actor class, a render a script on an actor makes on it.
    /// ObjectReference's animation rows stay the action and animation
    /// streams' on an actor.
    #[must_use]
    pub fn actor_look(&self) -> bool {
        self.kind == Kind::Action && (matches!(self.keep, Keep::Look(_)) || self.cls == "Actor")
    }

    /// The native a receiver runs for an accepted call, none when the row is
    /// never relayed.
    #[must_use]
    pub fn relay_target(&self) -> Option<(&'static str, &'static str)> {
        match self.relay {
            Relay::Same => Some((self.cls, self.func)),
            Relay::Twin { cls, func, .. } => Some((cls, func)),
            Relay::Never => None,
        }
    }

    /// The call's arguments a relay carries, by index, in order.
    #[must_use]
    pub fn relay_args(&self) -> &'static [u8] {
        match self.relay {
            Relay::Same => EVERY_ARG.get(..self.params.len()).unwrap_or(&[]),
            Relay::Twin { args, .. } => args,
            Relay::Never => &[],
        }
    }

    /// The call's argument naming its behavior graph event (the row's first
    /// string parameter) when the row's relay sends one, for the "animates"
    /// line and a keep-last row's lastAnimation.
    #[must_use]
    pub fn graph_event_arg(&self) -> Option<u8> {
        let (cls, func) = self.relay_target()?;
        if !relays_graph_event(cls, func) {
            return None;
        }
        self.params.iter().position(|p| *p == Param::String).and_then(|i| u8::try_from(i).ok())
    }

    /// The kept variable's folded kind for a row kept as its subject's
    /// variable ([`Keep::Variable`]), its value parameter's (the second):
    /// ScriptVar's kinds, 3 an int, 4 a float, 5 a bool; none for every
    /// other row.
    #[must_use]
    pub fn variable_kind(&self) -> Option<u8> {
        if self.keep != Keep::Variable {
            return None;
        }
        match self.params.get(1) {
            Some(Param::Int) => Some(3),
            Some(Param::Float) => Some(4),
            Some(Param::Bool) => Some(5),
            _ => None,
        }
    }
}

/// How many graph variables a subject's record keeps (UNMEASURED): a new
/// name past them takes the oldest's place. A served
/// record's variables are bounded by the same number on the wire
/// (ScriptStateApply's graph_vars, cap::GRAPH_VARS in the plan's section
/// 1(a)).
pub const VARIABLES_KEPT: usize = 16;

/// One variable a subject's record keeps, as the core reads it for
/// [`variable_slot`]: whether it names the reported call's variable (the
/// core compares the names without case, as the engine's BSFixedString
/// compares a string: CommonLibSSE-NG include/RE/B/BSFixedString.h, its
/// strncmp over `_strnicmp`) and the sequence it was kept at.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct KeptVariable {
    /// It names the reported call's variable.
    pub same_name: bool,
    /// The sequence it was kept at.
    pub seq: u32,
}

/// Where a reported call's variable goes in its subject's record.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum VariableSlot {
    /// In place of the kept entry at this index: the same variable, or, with
    /// the record full, the oldest (the lowest sequence, the first of
    /// equals).
    Replace(usize),
    /// A new entry at the record's end.
    Append,
    /// Nowhere: the record keeps the same variable at a later sequence.
    Stale,
}

/// The slot rule of a subject's kept variables: a
/// variable the record keeps is replaced by a call at its
/// sequence or after it and left by an earlier one; a new variable is
/// appended while fewer than [`VARIABLES_KEPT`] are kept, and takes the
/// oldest's place after that, so the record never grows past the bound.
#[must_use]
pub fn variable_slot(kept: &[KeptVariable], seq: u32) -> VariableSlot {
    if let Some((i, same)) = kept.iter().enumerate().find(|(_, k)| k.same_name) {
        return if same.seq > seq { VariableSlot::Stale } else { VariableSlot::Replace(i) };
    }
    if kept.len() < VARIABLES_KEPT {
        return VariableSlot::Append;
    }
    kept.iter().enumerate().min_by_key(|&(i, k)| (k.seq, i)).map_or(VariableSlot::Append, |(i, _)| VariableSlot::Replace(i))
}

/// One argument of a reported call as the server read it: its kind, and an
/// object's form id (the value is never judged).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Arg {
    /// JSON null: an argument the boundary could not read, or a None object.
    Absent,
    /// A Bool.
    Bool,
    /// An Int or a Float.
    Number,
    /// A String.
    String,
    /// An object, by its form id.
    Object(u64),
}

impl Arg {
    fn name(self) -> &'static str {
        match self {
            Arg::Absent => "null",
            Arg::Bool => "a bool",
            Arg::Number => "a number",
            Arg::String => "a string",
            Arg::Object(_) => "an object",
        }
    }

    /// Whether this argument may stand for a parameter of `param`'s type
    /// (a None object is null).
    fn fits(self, param: Param) -> bool {
        matches!(
            (self, param),
            (Arg::Bool, Param::Bool)
                | (Arg::Number, Param::Int | Param::Float)
                | (Arg::String, Param::String)
                | (Arg::Object(_) | Arg::Absent, Param::Object)
        )
    }
}

/// A form id a reporter may name as a subject: a load-order form, or 0x14
/// for its own player; never 0 and never one the server names.
fn nameable(id: u64) -> Option<u32> {
    u32::try_from(id).ok().filter(|&id| id != 0 && id < SERVER_NAMED)
}

/// The subject of a call of `row` reported with `self_id` and `args`, as the
/// reporter named it (0x14 for its own player), for the core to gather the
/// subject's facts; none when the call names no subject the reporter may
/// name.
#[must_use]
pub fn subject_of(row: &Row, self_id: u32, args: &[Arg]) -> Option<u32> {
    match row.subject {
        Subject::SelfRef => nameable(u64::from(self_id)),
        Subject::Arg0 | Subject::Arg0Method => match args.first() {
            Some(Arg::Object(id)) => nameable(*id),
            _ => None,
        },
        // a player's own row on no object (Game.TeachWord): its subject is
        // the reporter's own player, whose act it is
        Subject::Nothing if row.keep == Keep::Record(RecordKind::PlayerOwn) => Some(OWN_PLAYER),
        Subject::Nothing => None,
    }
}

/// Whether a call's object arguments name only what the reporter may name
/// (ADR-068 rung 5): a load-order form, its own 0x14 or None, or a
/// server form that is a connected player's actor (`players`, the core's
/// list): the acting player's figure, which a scoped call names where its
/// script named the player (a relayed fragment's ForceRefTo, an owned NPC's
/// SetRelationshipRank) and the seat sends by the player's actor id. Any
/// other server form (a server copy of an NPC, the journal, an id nobody
/// holds) is `E_SCRIPTCALL_ARGS`. The call's subject is [`subject_of`]'s
/// alone: a figure is never one.
pub fn figures(args: &[Arg], players: &[u32]) -> Result<(), Refusal> {
    for (i, arg) in args.iter().enumerate() {
        let Arg::Object(id) = *arg else {
            continue;
        };
        if id < u64::from(SERVER_NAMED) {
            continue;
        }
        if !u32::try_from(id).is_ok_and(|id| players.contains(&id)) {
            return Err(refusal(Code::Args, format!("argument {i} names {id:x}, a server form that is no connected player's actor")));
        }
    }
    Ok(())
}

/// What the server holds at a reported call's subject.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum SubjectKind {
    /// No reference the server holds, and no game-file placement it can
    /// place by its record.
    Unknown,
    /// A world object: no actor, no door, no container.
    WorldObject,
    /// A world object the server holds no reference for: a game-file
    /// placement (a REFR, never an actor's ACHR) whose base the loader never
    /// attaches (a STAT or another base it skips: Bleak Falls Sanctum's room
    /// marker 0x23358; the door FX 0x5256c, which
    /// HallofStoriesKeyholeScript.openDoor plays FXDoorOpen on, was one until
    /// physics rung 4 held every movable static), placed by its record's
    /// cell. Judged as a world object; its listeners are the
    /// games with that cell loaded, since no reference of the server's has
    /// any, and the server keeps nothing of it.
    Record,
    /// A door or a container, whose open is Activate's isOpen.
    DoorOrContainer,
    /// An actor (the reporter's own player among them).
    Actor,
}

/// Whose script made a call, by the game files' attachment of the calling
/// script's class (its VMAD on a QUST, an INFO or a SCEN record: a quest's
/// fragment or script, a topic info's fragment, a scene's fragment), for a
/// quest's map marker ([`RecordKind::Marker`]); the class is never read by
/// its name.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Cause {
    /// No QUST, INFO or SCEN of the game files attaches the calling script.
    None,
    /// A quest's (QF_ fragments, and the quest's own scripts).
    Quest,
    /// A topic info's (TIF fragments), its quest its topic's (DIAL QNAM).
    TopicInfo,
    /// A scene's (SF fragments), its quest the scene's (SCEN PNAM).
    Scene,
}

/// What the core knows of a reported call.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Facts {
    /// The reporter's actor.
    pub sender: u32,
    /// The message's selfId: the call's subject.
    pub self_id: u32,
    /// The message's epoch: the subject's owner epoch the reporter holds.
    pub epoch: u32,
    /// What the server holds at the subject.
    pub kind: SubjectKind,
    /// The subject's cell, 0 when the server cannot place it.
    pub cell: u32,
    /// The subject's owner by its kind: the host of its cell for a world
    /// object, held or placed by its record, 0 while nobody hosts it; an
    /// actor's simulator for an actor (0 for none), which a row kept as
    /// evidence and an actor's look row read (an animation row on an actor
    /// is the streams'); 0 for every other kind.
    pub owner: u32,
    /// That owner's standing epoch (a world object's host's; unread for an
    /// actor).
    pub owner_epoch: u32,
    /// The host of an actor's cell, 0 while nobody hosts it (the cell the
    /// server holds the actor in, or its ACHR's for one it holds no
    /// reference for): the owner of a ref state's or a placement's record
    /// row on an actor nobody simulates (ADR-068 rung 4), checked at
    /// [`Facts::host_epoch`]; unread for every other kind and row.
    pub host: u32,
    /// That host's standing epoch.
    pub host_epoch: u32,
    /// The reporter's game reports the subject's cell loaded (a look's
    /// facts, gathered for a row with a look channel; false otherwise).
    pub loader: bool,
    /// How far the nearest of the reporter's actors (its player, or an
    /// actor it simulates) stands from the subject, units (a look's facts,
    /// wire-rules trigger_entry's firing reach); none when none stands in
    /// the subject's cell or world, the server holds no reference of it, or
    /// nothing was gathered.
    pub nearest: Option<f32>,
    /// The subject's size: the farthest point of its bounds, times its
    /// scale (a look's facts).
    pub subject_size: f32,
    /// The subject actor is dead on the record (an actor's facts, which an
    /// actor's look row reads for [`ASH_WINDOW_MS`]; false for every other
    /// kind).
    pub dead: bool,
    /// How long ago the subject actor last died on the server's clock, ms
    /// (MpActor::DiedAgo, the death SendAndSetDeathState recorded); none for
    /// no death this process recorded, or a subject that is no actor.
    pub died_ago_ms: Option<u64>,
    /// The caster of the reanimate the server last accepted on the subject
    /// actor (MpActor::ReanimateAcceptedCaster, from the hit the server
    /// numbered: a server fact, never the reporter's word), 0 for none.
    pub reanimate_caster: u32,
    /// The subject is a map marker by the server's master-file facts: a
    /// reference whose base is the MapMarker STAT, Skyrim.esm 0x00000010
    /// (a quest marker's facts, gathered
    /// for a [`RecordKind::Marker`] row alone; false otherwise).
    pub marker: bool,
    /// Whose script made the call (a quest marker's facts; [`Cause::None`]
    /// otherwise).
    pub cause: Cause,
    /// The cause's quest is live for the reporter as the server holds it: a
    /// world quest the journal records running or staged, or a Start Game
    /// Enabled one it records no stop of; a quest the scope classes the
    /// player's (a quest marker's facts; false otherwise).
    pub cause_live: bool,
    /// The subject is a record of the row's own class by the server's
    /// master-file facts: a FACT for a Faction row, an NPC_ for an ActorBase
    /// row (gathered for a [`RecordKind::WorldForm`] row alone; false
    /// otherwise).
    pub world_form: bool,
    /// The subject is one of the players' own globals by the server's list
    /// (wire-rules player_globals), read for a forwarded write of one
    /// ([`Hook::PlayerGlobal`]); false otherwise.
    pub own_global: bool,
    /// The call is a faction's relation write ([`RecordKind::WorldForm`] on
    /// a Faction row) whose self or other faction is one the player's base
    /// lists by the server's master-file facts (wire-rules
    /// player_relations), read for a forward of one; false otherwise.
    pub player_relation: bool,
    /// The call's acting player (ScriptCall's `acting`), 0 for none.
    pub acting: u32,
    /// The acting player is a connected player other than the reporter.
    pub acting_other: bool,
    /// What started the call (ScriptCall's `cause`), kind 0 for none.
    pub origin: Origin,
    /// A digest of the call's argument values: one cause's call is folded
    /// by its native, its subject and these.
    pub args_digest: u64,
    /// The cause is a quest stage the server relays to every seat, the
    /// subject's owner among them, whose own run of the stage makes the call.
    pub origin_relayed: bool,
    /// The call is ObjectReference.Activate with default processing only
    /// whose activator is the acting player, by the core's read of its two
    /// arguments: the engine's own use of the subject by that player.
    pub acting_use: bool,
    /// How long ago the reporter's own player pressed the subject, as the
    /// core noted the press it relayed to the subject's owner, milliseconds;
    /// none for no press it still holds. Read for a shown frame alone.
    pub pressed_ago_ms: Option<u64>,
    /// The player holding the subject, a container a player's open or
    /// barter holds (ADR-063: a container's opener owns it), 0 for none;
    /// read for a [`RecordKind::Reset`] row on a door or a container alone.
    pub holder: u32,
    /// The reporter's arrest's window names the subject's cell as its jail's
    /// (ADR-063: an arrest's forced reset of its jail's cell is the arrested
    /// player's engine's); read for a [`RecordKind::Reset`] row on a world
    /// object, a door or a container alone.
    pub prisoner: bool,
}

/// What started a script call (ScriptCall's `cause`): its kind (1 a quest
/// stage, 2 a conversation line, 3 a scene, 4 a package, 5 an interaction
/// event, 6 another player's relayed entry or press; 0 none), the form at
/// its root and the kind's number (a stage, a relay's sequence, else 0).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Default)]
pub struct Origin {
    /// The kind, 0 for none.
    pub kind: u8,
    /// The form at the cause's root.
    pub form: u32,
    /// The kind's number.
    pub n: u32,
}

/// How long one cause's call is folded after its first delivery,
/// milliseconds: every seat that runs the same root reports within it.
pub const FOLD_MS: u64 = 10_000;

/// How long a line the server relayed from its owner folds the forwards its
/// fragment causes on the other games, milliseconds (ADR-063): the line's
/// begin fragment runs at its say there, its end fragment at its last
/// response (UNMEASURED; the client's scope over the line is 30 s).
pub const LINE_FOLD_MS: u64 = 60_000;

/// A cause's kind for a conversation line ([`Origin`]'s kind 2, a topic
/// info's fragment; its form the INFO).
pub const ORIGIN_LINE: u8 = 2;

/// The name a line's fold is said by, each time (ADR-063).
pub const FOLD_LINE: &str = "FOLD_LINE";

/// The relayed lines kept at once; past it the oldest goes.
pub const LINES_CAP: usize = 256;

/// Why a reported call is refused.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Code {
    /// The pair is no tabled action row the server relays.
    Row,
    /// The arguments are not the row's count and kinds, or the subject is
    /// none the reporter may name.
    Args,
    /// The reporter does not own the subject at the epoch.
    Owner,
    /// The reporter's budget is spent.
    Rate,
    /// A look from a game with the subject's cell loaded, none of whose
    /// actors stands within the subject's firing reach.
    Far,
    /// A look past the subject's look cap.
    LookRate,
}

impl Code {
    /// The stable name the server logs.
    #[must_use]
    pub fn name(self) -> &'static str {
        match self {
            Code::Row => "E_SCRIPTCALL_ROW",
            Code::Args => "E_SCRIPTCALL_ARGS",
            Code::Owner => "E_SCRIPTCALL_OWNER",
            Code::Rate => "E_SCRIPTCALL_RATE",
            Code::Far => "E_SCRIPTCALL_FAR",
            Code::LookRate => "E_SCRIPTCALL_LOOK_RATE",
        }
    }
}

/// A refused call: the code and why, for the log.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Refusal {
    /// The code.
    pub code: Code,
    /// Why, in the facts' words.
    pub why: String,
}

/// An accepted call: what the server relays, to whom, with which sequence.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Accept {
    /// The subject's form id.
    pub subject: u32,
    /// The subject's sequence after this call, 1 for its first; for an
    /// actor's look row on an effect form ([`Subject::Arg0Method`]) its
    /// relay's self's, the form's, the key a receiver orders the relay by.
    pub seq: u32,
    /// The relay native's class.
    pub relay_cls: &'static str,
    /// The relay native's name.
    pub relay_fn: &'static str,
    /// The call's arguments the relay carries, by index, in order.
    pub relay_args: &'static [u8],
    /// The relay's self: the subject for a method native's row, the
    /// method's own for a [`Subject::Arg0Method`] row (the effect form, the
    /// Sound), 0 for a static one's (the target travels among the
    /// arguments).
    pub relay_self: u32,
    /// Who hears it.
    pub audience: Audience,
    /// What the server keeps of it.
    pub keep: Keep,
    /// The argument naming its behavior graph event, for the "animates" line.
    pub graph_event_arg: Option<u8>,
    /// The kept variable's folded kind (3 an int, 4 a float, 5 a bool) for
    /// a row kept as its subject's variable ([`Keep::Variable`]): the core
    /// keeps the call's name and value with `seq`; none for every other.
    pub variable_kind: Option<u8>,
    /// Taken as a firing's look (ADR-068): relayed to the
    /// subject's other listeners, or its cell's host alone, and kept
    /// nowhere, `seq` 0 for a relay with no sequence
    /// ([`Subject::Arg0Method`]'s).
    pub look: bool,
    /// The relay names the reporter's own player (0x14 among the call's
    /// object arguments) as its figure, the reporter's actor, which each
    /// receiving seat holds as the reporter's copy: a look's
    /// (CreateDetectionEvent's akOwner), since the relay never goes back to
    /// the reporter.
    pub figure_args: bool,
}

/// The rule's word on a reported call.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Verdict {
    /// Relayed: the row's relay native to the audience but the reporter.
    Accept(Accept),
    /// Kept as the subject's evidence and relayed to no seat: the owner's
    /// call of a row the table keeps as evidence ([`Keep::Evidence`]), which
    /// the core notes for the subject; no sequence is taken.
    Kept {
        /// The subject's form id.
        subject: u32,
    },
    /// Recorded: the owner's call of a row the table keeps as its subject's
    /// record ([`Keep::Record`]), which the core writes and carries as the
    /// record's own word; it takes the subject's next sequence, the one its
    /// actions share (ADR-068 rung 4). A player's own row
    /// ([`RecordKind::PlayerOwn`], rung 5) takes none: its subject, 0x14, is
    /// each reporter's own player, and its words ride the player's own
    /// messages (its appearance, its learned set, its equipment, its
    /// inventory), which no receiver orders by an object's sequence.
    Record {
        /// The subject's form id (0x14 for a player's own row).
        subject: u32,
        /// The subject's sequence after this call; 0 for a player's own row.
        seq: u32,
        /// Which record it moves.
        kind: RecordKind,
    },
    /// Dropped quietly: a door's or a container's call.
    Skip,
    /// Not delivered, said: a forward whose cause was delivered already, or
    /// whose cause's quest stage reached the owner, whose own run makes it,
    /// or (ADR-063, [`FOLD_LINE`]) whose cause is a line the server relayed
    /// from the owner, whose own engine ran the call.
    Folded {
        /// Why, for the core's line.
        why: &'static str,
        /// A fold the core says each time, by this name; empty for the ones
        /// it counts into one line a minute.
        name: &'static str,
    },
    /// Refused, logged by the code's name.
    Refuse(Refusal),
}

fn refusal(code: Code, why: String) -> Refusal {
    Refusal { code, why }
}

fn refuse(code: Code, why: String) -> Verdict {
    Verdict::Refuse(refusal(code, why))
}

/// How a shaped call leaves the rule: as the native a receiver runs for it,
/// or kept as its subject's evidence and relayed to no seat.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Channel {
    /// An action row's relay native, to the row's audience.
    Relay {
        /// The relay native's class.
        cls: &'static str,
        /// The relay native's name.
        func: &'static str,
    },
    /// A state row the table keeps as evidence ([`Keep::Evidence`]).
    Evidence,
    /// A state row the table keeps as its subject's record
    /// ([`Keep::Record`]).
    Record(RecordKind),
    /// A row with the look channel alone ([`Look::Only`]), relayed as this
    /// native.
    Look {
        /// The relay native's class.
        cls: &'static str,
        /// The relay native's name.
        func: &'static str,
    },
    /// A forwarded state call ([`ScriptCalls::shape_forward`]), run by the
    /// subject's owner.
    Forward,
    /// A question about the acting player, a read only that player's own
    /// game can answer ([`Hook::ActingLook`]), sent to that game.
    Question,
    /// A player's game's answer to a question about its own player, sent to
    /// the seats that asked.
    Answer,
    /// An act on the player a script another seat runs for the acting
    /// player makes ([`Scoped::ActingSeatAlone`]), run on that player's own
    /// game.
    Act,
    /// A shown frame ([`ScriptCalls::shape_shown`]): the graph state a
    /// game's own copy held after a relayed animation, sent to the object's
    /// owner.
    Shown,
    /// A call that names its place ([`ScriptCalls::shape_place`]): a render
    /// on one player's screen a scene's own fragment made, served to every
    /// other game with the place loaded.
    Place,
}

/// How a reported call asks to leave: by its row's own channel, as a
/// forward to the subject's owner, or with its place.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Way {
    /// Its row's own channel ([`channel_of`]).
    Own,
    /// A forward ([`forward_channel_of`]).
    Forward,
    /// With its place ([`place_channel_of`]).
    Place,
}

/// The channel a forwarded call of `row` leaves by ("forward, never
/// drop"): a live, non-latent state row's call the
/// sender's engine skipped on a subject it does not own, which the subject's
/// owner runs. A staged row is counted on its seat until its batch unstages,
/// an action row relays from its owner, and a latent row would leave the
/// owner's game waiting in a call no stack of its own made; each is refused
/// by its row (`E_SCRIPTCALL_ROW`). A row scoped on the acting player
/// ([`Scoped::OnActingPlayer`]) whose forward names the player as its
/// subject (`names_player`: 0x14, which a forward carries only with its
/// acting player) is an act on that player, latent or staged alike; on any
/// other subject it is judged as every other row.
fn forward_channel_of(row: &Row, names_player: bool) -> Result<Channel, Refusal> {
    // a read only the player's own game can answer, asked of that game
    if row.hook == Hook::ActingLook {
        return Ok(Channel::Question);
    }
    // a call on the acting player, run on that player's own game
    if row.scoped == Scoped::OnActingPlayer && names_player {
        return Ok(Channel::Act);
    }
    // a registration on the acting player's figure, made on that player's
    // own game too
    if row.hook == Hook::ActingListen {
        return Ok(Channel::Act);
    }
    // a write of a player's own global the sender's script made for the
    // acting player: that player's value, set on that player's own game
    if row.hook == Hook::PlayerGlobal {
        return Ok(Channel::Act);
    }
    // a faction's relation write the sender's script made for the acting
    // player: a relation to a players' faction is that player's own, set on
    // that player's own game (the owner step checks the faction)
    if row.cls == "Faction" && row.keep == Keep::Record(RecordKind::WorldForm) {
        return Ok(Channel::Act);
    }
    // an act on the player, run on the acting player's own game; a quit is
    // never another seat's to make
    if row.scoped == Scoped::ActingSeatAlone {
        if row.cls == "Debug" && row.func == "QuitGame" {
            return Err(refusal(Code::Row, "a quit is the seat's own, never sent to another game".to_owned()));
        }
        return Ok(Channel::Act);
    }
    if row.staged {
        return Err(refusal(Code::Row, "a staged row: counted on its seat, never forwarded until its batch unstages".to_owned()));
    }
    if row.kind != Kind::State {
        return Err(refusal(Code::Row, "not a state row: a forward carries a state call the sender's engine skipped".to_owned()));
    }
    if row.latent {
        return Err(refusal(Code::Row, "a latent row: its owner's game would wait in a call no stack of its own made".to_owned()));
    }
    Ok(Channel::Forward)
}

/// The channel a call of `row` leaves by: an action row the table relays to
/// the subject's listeners (a world object's, its cell host's, or an actor's
/// look, its simulator's), a state row it keeps as evidence or as its
/// subject's record, an everyone row it keeps as a record (AddToMap's quest
/// marker, ADR-073 step 4's S6: every seat that runs it reports it);
/// any other row is refused by its row (`E_SCRIPTCALL_ROW`).
fn channel_of(row: &Row) -> Result<Channel, Refusal> {
    if row.staged {
        return Err(refusal(Code::Row, "a staged row (ADR-073 step 4's S5): counted on its seat and run there as before, never sent until its batch unstages".to_owned()));
    }
    if row.look == Look::Only {
        // a row never relayed as an action crosses a look as the call itself
        let (cls, func) = row.relay_target().unwrap_or((row.cls, row.func));
        return Ok(Channel::Look { cls, func });
    }
    match row.kind {
        Kind::Action => {}
        // a creation is judged as a state row until ADR-073 decision 13's
        // placement (the step 4 spec's 2.1)
        Kind::State | Kind::Create => {
            return match row.keep {
                Keep::Evidence => Ok(Channel::Evidence),
                Keep::Record(kind) => Ok(Channel::Record(kind)),
                Keep::Nothing | Keep::Last | Keep::Variable | Keep::Look(_) => Err(refusal(
                    Code::Row,
                    "a state row with no record channel: its consequence travels as the object's change form or a typed verb, never as an action".to_owned(),
                )),
            };
        }
        // an everyone row with a record keep is that record's report from
        // every seat that runs it (AddToMap's quest marker), judged by its
        // record's owner step; every other everyone row stays its seat's
        Kind::Everyone => {
            return match row.keep {
                Keep::Record(kind) => Ok(Channel::Record(kind)),
                Keep::Nothing | Keep::Last | Keep::Evidence | Keep::Variable | Keep::Look(_) => {
                    Err(refusal(Code::Row, "an everyone row: every seat runs it (rung 5), never relayed as an action".to_owned()))
                }
            };
        }
        Kind::Local => return Err(refusal(Code::Row, "a local row: its consequence stays on its seat".to_owned())),
    }
    let Some((cls, func)) = row.relay_target() else {
        return Err(refusal(Code::Row, "an action row the table never relays".to_owned()));
    };
    // the owner is asked at the owner step (ADR-073 decision 6), never
    // read from the row: an action row is relayed to its subject's listeners
    if row.audience != Audience::Listeners {
        return Err(refusal(Code::Row, format!("an action row for the {:?}: no relay before its rung", row.audience)));
    }
    Ok(Channel::Relay { cls, func })
}

/// The channel a call that names its place leaves by (ADR-063): a row whose
/// look is [`Look::Place`], staged or live, which renders on its game's own
/// player's screen alone. Any other row is refused by its row
/// (`E_SCRIPTCALL_ROW`): its consequence is a record's, a menu's or the
/// world's, never one screen's, so it stays on the game that ran it.
fn place_channel_of(row: &Row) -> Result<Channel, Refusal> {
    if row.look == Look::Place {
        return Ok(Channel::Place);
    }
    Err(refusal(Code::Row, "a row that renders on no one player's screen alone: its call stays on the game that ran it, never served by its place".to_owned()))
}

/// What started a call a scene's own fragment made (ScriptCall's cause
/// kind 3).
const SCENE_CAUSE: u8 = 3;

/// What a refusal of a place call adds to its words.
const THE_PLACE: &str = " (the call's place)";

/// The owner step on a place call (ADR-063: a scene runs on one game, its
/// owner's, so what its own fragment renders on that game's player's screen
/// is put on the screen of every player in its place): its cause a scene's
/// own fragment (kind 3), and the reporter the host of the place
/// (`facts.cell`, the call's `cell`; `facts.owner` and `facts.owner_epoch`
/// that cell's host and its standing epoch) at the reported epoch (R1,
/// [`hosts_at_epoch`]). Sent to every other game that has the place loaded
/// ([`Audience::Place`]) as the same native, on the form for a method on one
/// (an image space modifier, a message) and as a static otherwise, each game
/// running it on its own player; every argument, no sequence, nothing kept.
/// The cause's form is the reporter's word (R2), never read against the game
/// files.
fn place(row: Row, subject: u32, facts: &Facts) -> Verdict {
    if facts.origin.kind != SCENE_CAUSE {
        return refuse(Code::Owner, format!("its cause is no scene's own fragment (kind {}): only a scene, which runs on one game, puts its render on every screen in its place", facts.origin.kind));
    }
    if let Err(refused) = hosts_at_epoch(facts, facts.owner, facts.owner_epoch, THE_PLACE) {
        return Verdict::Refuse(refused);
    }
    Verdict::Accept(Accept {
        subject,
        seq: 0,
        relay_cls: row.cls,
        relay_fn: row.func,
        relay_args: EVERY_ARG.get(..row.params.len()).unwrap_or(&[]),
        relay_self: if row.subject == Subject::SelfRef { subject } else { 0 },
        audience: Audience::Place,
        keep: Keep::Nothing,
        graph_event_arg: None,
        variable_kind: None,
        look: false,
        figure_args: false,
    })
}

/// The owner step on the call of a row kept as evidence ([`Keep::Evidence`]):
/// its subject an actor the reporter simulates now (`facts.owner`, the core's
/// simulator of the actor, the death report's own E_DEATH_NOT_HOST rule),
/// never the reporter's own player (a player's trap hit is its own seat's:
/// the hit counts on that seat alone, ADR-068, and the player's
/// health is its own report). An actor's owner is its simulator, so the epoch
/// is not read; nothing is relayed, so no sequence is taken.
fn keep_evidence(subject: u32, facts: &Facts) -> Verdict {
    match simulated_by_reporter(subject, facts, "an actor's death evidence", "a player's trap hit is its own seat's") {
        Ok(()) => Verdict::Kept { subject },
        Err(refused) => Verdict::Refuse(refused),
    }
}

/// An actor's owner step, the evidence row's and an actor's look row's
/// (ADR-063 decision 1; the death report's own E_DEATH_NOT_HOST rule): the
/// subject an actor the server holds, simulated by the reporter now
/// (`facts.owner`, the core's simulator of the actor), never the reporter's
/// own player; an actor's owner is its simulator, so the epoch is not read.
/// The words name what the row is (`row_is`) for a subject that is no actor,
/// and why the reporter's own player is no subject of it (`own_player`).
fn simulated_by_reporter(subject: u32, facts: &Facts, row_is: &str, own_player: &str) -> Result<(), Refusal> {
    match facts.kind {
        SubjectKind::Actor => {}
        SubjectKind::Unknown => return Err(refusal(Code::Owner, "the server holds no such reference".to_owned())),
        SubjectKind::WorldObject | SubjectKind::Record | SubjectKind::DoorOrContainer => {
            return Err(refusal(Code::Row, format!("the subject is no actor: the row is {row_is}")));
        }
    }
    if subject == OWN_PLAYER {
        return Err(refusal(Code::Row, format!("the reporter's own player: {own_player} (the row is local for a player)")));
    }
    if facts.owner == 0 {
        return Err(refusal(Code::Owner, format!("nobody simulates {subject:x}")));
    }
    if facts.owner != facts.sender {
        return Err(refusal(Code::Owner, format!("{:x} simulates {subject:x}, not the reporter", facts.owner)));
    }
    Ok(())
}

/// An actor's look row's owner step: [`simulated_by_reporter`]'s, and one
/// more owner past it, the caster of the reanimate the server accepted on a
/// dead thrall, for [`ASH_WINDOW_MS`] after the death it recorded
/// (TurnToAsh on the caster's engine after ADR-060
/// ended the command at the death). Both are server facts, the hit it
/// numbered and the death it recorded, never the reporter's word.
/// The simulator's refusal stands otherwise, its words saying so when the
/// reporter is that caster past the window.
fn actor_look_owner(subject: u32, facts: &Facts) -> Result<(), Refusal> {
    let refused = match simulated_by_reporter(subject, facts, "an actor's look, its simulator's", "a player's own looks stay on its seat") {
        Ok(()) => return Ok(()),
        Err(refused) => refused,
    };
    let caster = refused.code == Code::Owner && facts.kind == SubjectKind::Actor && facts.dead && facts.reanimate_caster != 0 && facts.reanimate_caster == facts.sender;
    if !caster {
        return Err(refused);
    }
    match facts.died_ago_ms {
        Some(ms) if ms <= ASH_WINDOW_MS => Ok(()),
        Some(ms) => Err(refusal(Code::Owner, format!("{} (its reanimate's caster, {ms} ms after its death, past the ash window's {ASH_WINDOW_MS})", refused.why))),
        None => Err(refusal(Code::Owner, format!("{} (its reanimate's caster, no death of this process recorded)", refused.why))),
    }
}

/// Whether the reporter hosts `cell` at the reported epoch: `host` the cell's
/// host (0 while nobody hosts it) and `host_epoch` its standing epoch, the
/// refusal's words ending in `placed` (what kind of subject the cell was
/// read for). A world object's owner step, an action's or a record's, and a
/// record row's on an actor nobody simulates.
fn hosts_at_epoch(facts: &Facts, host: u32, host_epoch: u32, placed: &str) -> Result<(), Refusal> {
    if facts.cell == 0 {
        return Err(refusal(Code::Owner, format!("the subject's cell is unknown to the server{placed}")));
    }
    if host == 0 {
        return Err(refusal(Code::Owner, format!("nobody hosts cell {:x}{placed}", facts.cell)));
    }
    if host != facts.sender {
        return Err(refusal(Code::Owner, format!("{host:x} hosts cell {:x}, not the reporter{placed}", facts.cell)));
    }
    if host_epoch != facts.epoch {
        return Err(refusal(Code::Owner, format!("cell {:x} stands at epoch {host_epoch}, the report names {}{placed}", facts.cell, facts.epoch)));
    }
    Ok(())
}

/// What a refusal of a record row on an actor nobody simulates adds to its
/// words: the actor's cell's host was asked instead.
const UNSIMULATED: &str = " (an actor nobody simulates, judged by its cell's host)";

/// The owner step on the call of a row kept as its subject's record
/// ([`Keep::Record`], ADR-068 rung 4, `record_owner`). The
/// reporter's own player is a player's own row's subject alone (rung 5:
/// [`RecordKind::PlayerOwn`], every other subject `E_SCRIPTCALL_ROW`) and no
/// other record row's (`E_SCRIPTCALL_ROW`: a player's own standing, ref
/// state or placement is its seat's, never the world's). A standing row is an NPC's,
/// its simulator's, the epoch unread (an actor's owner is its simulator);
/// any other subject is refused by its row. A ref state's or a placement's
/// subject: a world object, held, placed by its record, a door or a
/// container (whose open is Activate's, but whose enabled state is this
/// rung's), is its cell's host's at the epoch; an actor is its simulator's,
/// and one nobody simulates (an ambush draugr the loader never held, placed
/// by its ACHR's cell) is its cell's host's at the epoch ([`Facts::host`]).
fn record_owner(subject: u32, kind: RecordKind, facts: &Facts) -> Result<(), Refusal> {
    // rung 5: a player's own row is the reporter's own player's alone, the
    // one record row whose subject 0x14 is; its form and its race are
    // wire-rules player_own's to judge
    if kind == RecordKind::PlayerOwn {
        return if subject == OWN_PLAYER {
            Ok(())
        } else {
            Err(refusal(
                Code::Row,
                "a player's own row on another subject: its channel is the reporter's own player alone (an NPC's race, spells and equipment and a container's or an NPC's inventory are its change form's)".to_owned(),
            ))
        };
    }
    if subject == OWN_PLAYER {
        return Err(refusal(
            Code::Row,
            "the reporter's own player: a record row on it is its own seat's (the standing waits for rung 5's acting-player scope)".to_owned(),
        ));
    }
    // a quest's marker is nobody's object; its owner is its cause
    if kind == RecordKind::Marker {
        return marker_owner(subject, facts);
    }
    let placed = if facts.kind == SubjectKind::Record { BY_RECORD } else { "" };
    match (kind, facts.kind) {
        // a form nobody owns is no reference of the server's: its class is asked
        (RecordKind::WorldForm, _) => world_form_owner(subject, facts),
        (_, SubjectKind::Unknown) => Err(refusal(Code::Owner, "the server holds no such reference".to_owned())),
        (RecordKind::Standing, SubjectKind::WorldObject | SubjectKind::Record | SubjectKind::DoorOrContainer) => {
            Err(refusal(Code::Row, "the subject is no actor: a standing row is an NPC's".to_owned()))
        }
        (RecordKind::AiVariables, SubjectKind::WorldObject | SubjectKind::Record | SubjectKind::DoorOrContainer) => {
            Err(refusal(Code::Row, "the subject is no actor: an AI variable row is an NPC's".to_owned()))
        }
        (RecordKind::Destruction, SubjectKind::Actor) => Err(refusal(Code::Row, "the subject is an actor: a destruction row is a world object's".to_owned())),
        (_, SubjectKind::Actor) if facts.owner != 0 => {
            if facts.owner == facts.sender {
                Ok(())
            } else {
                Err(refusal(Code::Owner, format!("{:x} simulates {subject:x}, not the reporter", facts.owner)))
            }
        }
        (RecordKind::Standing | RecordKind::AiVariables, SubjectKind::Actor) => Err(refusal(Code::Owner, format!("nobody simulates {subject:x}"))),
        (RecordKind::RefState | RecordKind::Placement | RecordKind::Reset, SubjectKind::Actor) => hosts_at_epoch(facts, facts.host, facts.host_epoch, UNSIMULATED),
        // ADR-063 (a container's opener owns it): a container a player holds
        // is its holder's to reset, the epoch unread, and never its cell's
        // host's while held
        (RecordKind::Reset, SubjectKind::DoorOrContainer) if facts.holder != 0 => {
            if facts.holder == facts.sender {
                Ok(())
            } else {
                Err(refusal(Code::Owner, format!("{:x} holds it, not the reporter", facts.holder)))
            }
        }
        // ADR-063: an arrest's forced reset of its jail's cell is the arrested
        // player's engine's, inside its arrest's window: its own pass, at no
        // epoch, whoever hosts the cell. What of the record it returns is
        // wire-rules reset's to judge: all of it in a cell nobody hosts, the
        // lock and open records alone in a cell another game runs
        (RecordKind::Reset, SubjectKind::WorldObject | SubjectKind::Record | SubjectKind::DoorOrContainer) if facts.prisoner => Ok(()),
        (
            RecordKind::RefState | RecordKind::Placement | RecordKind::Destruction | RecordKind::Reset,
            SubjectKind::WorldObject | SubjectKind::Record | SubjectKind::DoorOrContainer,
        ) => hosts_at_epoch(facts, facts.owner, facts.owner_epoch, placed),
        // judged above, its subject alone, and its cause alone
        (RecordKind::PlayerOwn | RecordKind::Marker, _) => Ok(()),
    }
}

/// The owner step on a write to a form nobody owns
/// ([`RecordKind::WorldForm`]): the record's arm of [`record_owner`], which
/// takes any reporter, since the form is no game's and the script that
/// wrote it ran on the reporter's. The subject is a record of the row's own
/// class by the server's master-file facts ([`Facts::world_form`]: a FACT
/// for a Faction row, an NPC_ for an ActorBase row, else
/// `E_SCRIPTCALL_ROW`). No epoch, host or cause is read. The write itself
/// (its other faction, its value, the record's size) is wire-rules
/// world_forms' to judge. R2: the class is a consistency bound, the write
/// the reporter's word.
fn world_form_owner(subject: u32, facts: &Facts) -> Result<(), Refusal> {
    if !facts.world_form {
        return Err(refusal(Code::Row, format!("{subject:x} is no record of the native's class by the master files: the write is a faction's or an actor base's")));
    }
    Ok(())
}

/// The owner step on a quest's map marker ([`RecordKind::Marker`], ADR-073
/// step 4's S6): the record's arm of
/// [`record_owner`], which takes any reporter with a live fragment cause.
/// The subject is a map marker by the server's master-file facts
/// ([`Facts::marker`]: its base the MapMarker STAT, else
/// `E_SCRIPTCALL_ROW`, AddToMap's record being a map marker's); the calling
/// script is a quest's, a topic info's or a scene's by the game files'
/// attachment ([`Facts::cause`], QF, TIF or SF: else `E_SCRIPTCALL_OWNER`,
/// no cause to own the marker); and the cause's quest is live for the
/// reporter as the server holds it ([`Facts::cause_live`], else
/// `E_SCRIPTCALL_OWNER`). The rate is the record rows' own budget, spent at
/// the shape step. No epoch is read (a map's marker is no hosted object's),
/// and the travel flag is never judged (the engine's word, as discovery's
/// is). R2: the three are consistency bounds (ADR-073 decision 2 (d)), not
/// a validation of the cause, which comes from ScriptCall's `caller`, the
/// reporter's word; so a seat can name any marker from any script a live
/// quest attaches (a known limit; fast travel stays off,
/// disableFastTravelService.ts).
fn marker_owner(subject: u32, facts: &Facts) -> Result<(), Refusal> {
    if !facts.marker {
        return Err(refusal(
            Code::Row,
            format!("{subject:x} is no map marker by the master files (its base is not the MapMarker STAT): AddToMap's record is a map marker's"),
        ));
    }
    let cause = match facts.cause {
        Cause::None => {
            return Err(refusal(Code::Owner, "no fragment cause: the calling script is attached to no quest, topic info or scene of the game files".to_owned()));
        }
        Cause::Quest => "quest",
        Cause::TopicInfo => "topic info",
        Cause::Scene => "scene",
    };
    if !facts.cause_live {
        return Err(refusal(Code::Owner, format!("the calling {cause}'s quest is not live for the reporter (no run, stage or start the server holds)")));
    }
    Ok(())
}

/// A reported call the shape step passed: its row, the subject it names and
/// how it leaves (the native a receiver runs for it, or the subject's
/// evidence), for the core to gather the subject's facts and ask the owner
/// step. Only [`ScriptCalls::shape`] makes one, after it took the reporter's
/// token, and [`ScriptCalls::owner`] takes it by value, so the owner step
/// judges each shaped call once and never a call the shape step refused.
#[derive(Debug, PartialEq, Eq)]
pub struct Shaped {
    row: Row,
    subject: u32,
    channel: Channel,
    /// The method's own self for a [`Subject::Arg0Method`] row (the
    /// message's selfId), carried to the relay; 0 for every other.
    method_self: u32,
    /// The shape step's clock, which a look's cap reads at the owner step.
    now_ms: u64,
}

impl Shaped {
    /// The subject's form id as the reporter named it (0x14 for its own
    /// player): the call's selfId, a form the reporter may name.
    #[must_use]
    pub fn subject(&self) -> u32 {
        self.subject
    }
}

/// How many calls a reporter may send at once (a pillar's turn is two, a
/// trap's swing and reset a few; ObjectAnimation's and ActorSpeech's burst).
/// UNMEASURED: the lab's whole-game count at 104651 (6.11 item 11) sets it.
pub const BURST: u32 = 32;

/// How many calls a second after the burst. UNMEASURED, as [`BURST`].
pub const PER_SECOND: u32 = 8;

/// How many record rows a reporter may send at once, a budget of their own
/// beside the actions' (ADR-068 rung 4), so no state row is lost to an
/// action burst: a stage that enables a chain, or a cell's lifecycle
/// Disables at a guest's arrival. UNMEASURED: no census has sized it
/// (a refused state is lost state, E_SCRIPTCALL_RATE).
pub const BURST_RECORD: u32 = 128;

/// How many record rows a second after their burst. UNMEASURED, as
/// [`BURST_RECORD`].
pub const PER_SECOND_RECORD: u32 = 32;

/// How many looks one subject may take at once (ADR-068),
/// beside the reporter's action budget. UNMEASURED: the most a firing makes
/// is SoundTrap's, ten a pass, since it fires on the enter and again on the
/// leave, five looks each (its motion, sound, detection event, impulse and
/// animation); a Tripwire makes three, a
/// plate its sound, 'Down' and 'Up'.
pub const LOOK_BURST: u32 = 12;

/// How many looks a second one subject takes after its burst. UNMEASURED,
/// as [`LOOK_BURST`].
pub const LOOK_PER_SECOND: u32 = 2;

/// How long after a dead thrall's recorded death the caster of the reanimate
/// the server accepted on it still owns the actor's looks on it, ms (the
/// Undead FX build). ADR-060 ends the command
/// at the death, and vanilla ReanimateAshPile's TurnToAsh, which the
/// effect's OnDying runs on the caster's engine, makes the ash's calls after
/// it: SetCriticalStage and the shader's Play at once, AttachAshPile after
/// `Utility.Wait(fDelay)`, then Stop, SetAlpha and SetCriticalStage after
/// `Utility.Wait(fDelayEnd)`. Skyrim.esm's MGEF 0xf52ab sets fDelay 1.25 s
/// and ShaderDuration 4.0 s in its VMAD and leaves fDelayEnd at the script's
/// own 1.65 s (scripts/reanimateashpile.pex), so the last call comes 2.9 s
/// after OnDying.
/// This is that with room for the death report's and the calls' trips and a
/// short menu (Utility.Wait pauses in one): a bound of the server's policy,
/// MpActor::kReanimateWindowMs's size, not an engine number. UNMEASURED.
pub const ASH_WINDOW_MS: u64 = 10_000;

/// The words a refusal adds for a placement the server holds no reference
/// for.
fn placed_of(facts: &Facts) -> &'static str {
    if facts.kind == SubjectKind::Record {
        BY_RECORD
    } else {
        ""
    }
}

/// Whose word a call taken by [`look_owner`] is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum LookSource {
    /// The subject's cell's host at the epoch: an action row's own channel.
    Host,
    /// A game with the cell loaded one of whose actors stands by the
    /// subject: a firing's look.
    Firing,
}

/// The look channel's owner rule (ADR-068; wire-rules
/// trigger_entry's firing_source over the call's own facts, as it judges a
/// firing): the subject's cell's host at the epoch, judged at the epoch alone
/// (ADR-066 decision 4: the host's report under another grant stays the
/// own channel's refusal, never a look); any other seat with the cell loaded
/// one of whose actors stands within the subject's firing reach. A seat with
/// the cell unloaded keeps the own channel's refusal (`E_SCRIPTCALL_OWNER`);
/// a loader with no actor by the subject is `E_SCRIPTCALL_FAR`, and a
/// placement the server holds no reference for measures no reach, so only
/// its host's word is taken.
fn look_owner(facts: &Facts, placed: &str) -> Result<LookSource, Refusal> {
    let host_refusal = match hosts_at_epoch(facts, facts.owner, facts.owner_epoch, placed) {
        Ok(()) => return Ok(LookSource::Host),
        Err(refused) => refused,
    };
    if facts.cell == 0 || (facts.owner != 0 && facts.owner == facts.sender) {
        return Err(host_refusal);
    }
    let firing = trigger_entry::FiringFacts {
        reporter: facts.sender,
        cell: facts.cell,
        host: facts.owner,
        loader: facts.loader,
        nearest: facts.nearest,
        trigger_size: facts.subject_size,
    };
    match trigger_entry::firing_source(&firing) {
        trigger_entry::FiringVerdict::Taken(_) => Ok(LookSource::Firing),
        trigger_entry::FiringVerdict::Refuse(r) if r.code == trigger_entry::FiringCode::Far => {
            let why = match facts.nearest.filter(|d| d.is_finite() && *d >= 0.0) {
                Some(d) => format!(
                    "a game with cell {:x} loaded whose nearest actor stands {d:.0} units off the subject, the firing reach {:.0}{placed}",
                    facts.cell,
                    trigger_entry::firing_reach(d, facts.subject_size).bound
                ),
                None if facts.kind == SubjectKind::Record => {
                    format!("a game with cell {:x} loaded, and no reference of the server's to measure its reach from, so only the host's word is taken{placed}", facts.cell)
                }
                None => format!("a game with cell {:x} loaded none of whose actors stands where the subject does{placed}", facts.cell),
            };
            Err(refusal(Code::Far, why))
        }
        trigger_entry::FiringVerdict::Refuse(_) => Err(host_refusal),
    }
}

/// One reporter's budget: a token bucket on the caller's monotonic clock,
/// `burst` at once and `per_second` after (the actions' [`BURST`] and
/// [`PER_SECOND`], or the record rows' own).
#[derive(Debug, Clone, Copy)]
struct Bucket {
    tokens: u32,
    last_refill_ms: u64,
}

impl Bucket {
    fn full(burst: u32, now_ms: u64) -> Self {
        Self { tokens: burst, last_refill_ms: now_ms }
    }

    /// Credit the refill for the time since the last, then take a token.
    fn take(&mut self, burst: u32, per_second: u32, now_ms: u64) -> bool {
        let elapsed_ms = now_ms.saturating_sub(self.last_refill_ms);
        let refill = elapsed_ms.saturating_mul(u64::from(per_second)).checked_div(1000).unwrap_or(0);
        if refill > 0 {
            let refill_u32 = u32::try_from(refill).unwrap_or(u32::MAX);
            self.tokens = self.tokens.saturating_add(refill_u32).min(burst);
            // credit exactly the time those tokens took, so fractions carry
            let credited_ms = refill.saturating_mul(1000).checked_div(u64::from(per_second)).unwrap_or(0);
            self.last_refill_ms = self.last_refill_ms.saturating_add(credited_ms);
        }
        match self.tokens.checked_sub(1) {
            Some(t) => {
                self.tokens = t;
                true
            }
            None => false,
        }
    }
}

/// The owner step on a question (a read only the acting player's own game
/// can answer, asked by a script another seat runs for that player): the
/// acting player is a connected player other than the reporter; sent to that
/// player's game alone ([`Audience::Player`]) as the same native on its own
/// player, every argument, no sequence and nothing kept. The reporter hears
/// the question's answers for QUESTION_MS ([`ScriptCalls::askers`]).
fn question_accept(row: Row, facts: &Facts) -> Verdict {
    if facts.acting == 0 || !facts.acting_other {
        return refuse(Code::Owner, format!("a question about {:x}: no other connected player acts", facts.acting));
    }
    Verdict::Accept(Accept {
        subject: OWN_PLAYER,
        seq: 0,
        relay_cls: row.cls,
        relay_fn: row.func,
        relay_args: EVERY_ARG.get(..row.params.len()).unwrap_or(&[]),
        relay_self: facts.acting,
        audience: Audience::Player,
        keep: Keep::Nothing,
        graph_event_arg: None,
        variable_kind: None,
        look: false,
        figure_args: false,
    })
}

/// The owner step on an act (an [`Scoped::ActingSeatAlone`] row, or an
/// [`Scoped::OnActingPlayer`] row called on the acting player, that a script
/// another seat runs for the acting player called, skipped on that seat):
/// the acting player is a connected player other than the reporter, and a
/// quest stage that started it never reached every seat (the acting
/// player's own game ran the stage and made the act itself); sent to that
/// player's game alone ([`Audience::Acting`]) as the same native, on the
/// subject for a method on a form (an image space modifier, a faction), on
/// the acting player's actor for a method on the player (its game names it
/// 0x14), and as a static otherwise, every argument, no sequence and
/// nothing kept. A write of a player's own global
/// ([`Hook::PlayerGlobal`], GlobalVariable.SetValue forwarded from a press or
/// an entry the sender ran for the acting player) is such an act on the
/// global: that player's own game sets it and reports it as its own
/// (PlayerGlobals), which is how the record hears it.
fn act(row: Row, subject: u32, facts: &Facts) -> Verdict {
    // a global's write is another game's to make only for one of the
    // players' own globals (the server's list): any other global is each
    // game's own, or the world's
    if row.hook == Hook::PlayerGlobal && !facts.own_global {
        return refuse(Code::Row, format!("{subject:x} is no player's own global: its write stays on the game that made it"));
    }
    // a faction's relation is another game's to make only toward a players'
    // faction: any other pair is the world's, reported by the game whose
    // script made it
    if row.keep == Keep::Record(RecordKind::WorldForm) && !facts.player_relation {
        return refuse(Code::Row, format!("{subject:x}'s relation names no players' faction: it is the world's, reported by the game that made it"));
    }
    if facts.acting == 0 || !facts.acting_other {
        return refuse(Code::Owner, format!("an act for {:x}: no other connected player acts", facts.acting));
    }
    if facts.origin.kind != 0 && facts.origin_relayed {
        return Verdict::Folded { why: "its cause's quest stage reached the acting player's own game, whose own run makes the act", name: "" };
    }
    let relay_self = match row.subject {
        Subject::SelfRef if subject == OWN_PLAYER => facts.acting,
        Subject::SelfRef => subject,
        _ => 0,
    };
    Verdict::Accept(Accept {
        subject,
        seq: 0,
        relay_cls: row.cls,
        relay_fn: row.func,
        relay_args: EVERY_ARG.get(..row.params.len()).unwrap_or(&[]),
        relay_self,
        audience: Audience::Acting,
        keep: Keep::Nothing,
        graph_event_arg: None,
        variable_kind: None,
        look: false,
        figure_args: false,
    })
}

/// The owner step on the acting player's own use of a reference: an
/// ObjectReference.Activate with default processing only whose activator is
/// the acting player, called by a script the reporter runs for that player
/// and skipped there (a mining furniture's seat of the player who pressed
/// its vein). The acting player is a connected player other than the
/// reporter, and the subject a world object. Accepted for the acting player
/// ([`Audience::Acting`]) with the subject as its self and every argument,
/// no sequence, kept nowhere: the core runs it as that player's own
/// activation of the reference, the path the player's own press of a
/// furniture takes, and hands no game the native.
fn use_by(row: Row, subject: u32, facts: &Facts) -> Verdict {
    if facts.acting == 0 || !facts.acting_other {
        return refuse(Code::Owner, format!("a use for {:x}: no other connected player acts", facts.acting));
    }
    if facts.kind != SubjectKind::WorldObject {
        return refuse(Code::Row, "a use is of a world object: a door's, a container's and an actor's activations are the server's own paths".to_owned());
    }
    Verdict::Accept(Accept {
        subject,
        seq: 0,
        relay_cls: row.cls,
        relay_fn: row.func,
        relay_args: EVERY_ARG.get(..row.params.len()).unwrap_or(&[]),
        relay_self: subject,
        audience: Audience::Acting,
        keep: Keep::Nothing,
        graph_event_arg: None,
        variable_kind: None,
        look: false,
        figure_args: false,
    })
}

/// How long after a player's press of a world object a relayed animation of
/// it is that press's answer, milliseconds: the press reaches the owner, its
/// script runs and reports, the relay comes back, and the presser's copy
/// plays it to its end before its frame is read.
pub const PRESS_FRAME_MS: u64 = 10_000;

/// The owner step on a shown frame: the subject is a world object another
/// seat owns, and the reporter's own player pressed it within
/// [`PRESS_FRAME_MS`], so the relayed animation its copy played answers its
/// own press, which the owner answered at once without playing it. Sent to
/// the owner alone ([`Audience::Host`]) as the same native with every
/// argument, at the subject's sequence as it stands (a frame is no call and
/// takes none), kept nowhere. R2: the frame is the reporter's word about its
/// own copy, which the server cannot read.
fn shown(row: Row, subject: u32, facts: &Facts, seq: u32) -> Verdict {
    match facts.kind {
        SubjectKind::WorldObject => {}
        SubjectKind::Unknown => return refuse(Code::Owner, "the server holds no such reference".to_owned()),
        SubjectKind::Actor | SubjectKind::DoorOrContainer | SubjectKind::Record => {
            return refuse(Code::Row, "a frame is a world object's: an actor's, a door's, a container's and a placement's looks travel their own ways".to_owned());
        }
    }
    if facts.owner == 0 {
        return refuse(Code::Owner, format!("nobody owns {subject:x}: a frame is for its owner's graph"));
    }
    if facts.owner == facts.sender {
        return refuse(Code::Owner, format!("the reporter owns {subject:x}: its own graph is the object's"));
    }
    match facts.pressed_ago_ms {
        Some(ago) if ago <= PRESS_FRAME_MS => {}
        Some(ago) => return refuse(Code::Owner, format!("the reporter pressed {subject:x} {ago} ms ago, past {PRESS_FRAME_MS}: the animation answers no press of its own")),
        None => return refuse(Code::Owner, format!("the reporter did not press {subject:x}: a frame is its presser's")),
    }
    Verdict::Accept(Accept {
        subject,
        seq,
        relay_cls: row.cls,
        relay_fn: row.func,
        relay_args: EVERY_ARG.get(..row.params.len()).unwrap_or(&[]),
        relay_self: subject,
        audience: Audience::Host,
        keep: Keep::Nothing,
        graph_event_arg: None,
        variable_kind: None,
        look: false,
        figure_args: false,
    })
}

/// The owner step on an answer: the reporter answers about its own player,
/// sent to the seats that asked ([`Audience::Askers`]) as the same native on
/// the reporter's actor, every argument, no sequence and nothing kept.
fn answer(row: Row, facts: &Facts) -> Verdict {
    Verdict::Accept(Accept {
        subject: OWN_PLAYER,
        seq: 0,
        relay_cls: row.cls,
        relay_fn: row.func,
        relay_args: EVERY_ARG.get(..row.params.len()).unwrap_or(&[]),
        relay_self: facts.sender,
        audience: Audience::Askers,
        keep: Keep::Nothing,
        graph_event_arg: None,
        variable_kind: None,
        look: false,
        figure_args: false,
    })
}

/// The server's script-call state: every reporter's budget and every
/// subject's sequence, by form id. Runtime only: a restart starts every
/// budget full and every sequence at 0, and an object's stored record (rung
/// 3, wire-rules script_state: the record keeps the sequence it was taken
/// at) seeds its sequence back ([`ScriptCalls::seed`]) before the sequence is
/// read or moved again. A budget outlives its reporter's disconnect, as a
/// voice's recovery does, so a reconnect does not refill it. A reporter has
/// two: its actions' and other rows', and its record rows' (ADR-068
/// rung 4).
#[derive(Debug, Default)]
pub struct ScriptCalls {
    budgets: HashMap<u32, Bucket>,
    record_budgets: HashMap<u32, Bucket>,
    /// Each subject's look cap (ADR-068), by its form id.
    look_budgets: HashMap<u32, Bucket>,
    seqs: HashMap<u32, u32>,
    /// Each cause's forwarded call, by its cause, native, subject and
    /// arguments' digest, to the time it was delivered (FOLD_MS).
    folds: HashMap<(Origin, &'static str, &'static str, u32, u64), u64>,
    /// Each open question, by the player asked, its native and its
    /// arguments' digest, to the seats that asked it and until when
    /// (QUESTION_MS after each ask).
    questions: HashMap<(u32, &'static str, &'static str, u64), HashMap<u32, u64>>,
    /// Each line the server relayed from its owner (ADR-063), by its INFO
    /// and that owner, to when (LINE_FOLD_MS, at most LINES_CAP).
    lines: HashMap<(u32, u32), u64>,
}

/// How long an asking seat hears a question's answers after its ask,
/// milliseconds: the wire's LOOK_WATCH_MS, the asked game's watch.
pub const QUESTION_MS: u64 = 10_000;

impl ScriptCalls {
    /// A line the server relayed from `owner`, the host of its speaker's
    /// cell, its INFO `info`, at `now_ms` (ADR-063): kept for LINE_FOLD_MS,
    /// so a forward its fragment causes on another game is folded; the
    /// lapsed go first, then the oldest past LINES_CAP.
    pub fn note_line(&mut self, info: u32, owner: u32, now_ms: u64) {
        self.lines.retain(|_, at| now_ms.saturating_sub(*at) < LINE_FOLD_MS);
        if self.lines.len() >= LINES_CAP && !self.lines.contains_key(&(info, owner)) {
            if let Some(oldest) = self.lines.iter().min_by_key(|(_, at)| **at).map(|(key, _)| *key) {
                self.lines.remove(&oldest);
            }
        }
        self.lines.insert((info, owner), now_ms);
    }

    /// Whether `owner` relayed the line `info` within LINE_FOLD_MS of `now_ms`.
    fn line_relayed(&self, info: u32, owner: u32, now_ms: u64) -> bool {
        self.lines.get(&(info, owner)).is_some_and(|at| now_ms.saturating_sub(*at) < LINE_FOLD_MS)
    }

    /// The shape step on one reported call of `row` (none for a pair the
    /// table lacks) with `args`, from `sender` naming `self_id`, at `now_ms`
    /// on a monotonic clock: the core asks it before it reads anything of
    /// the subject. The reporter's token comes first, spent by every call
    /// that reaches the step, refused or not, so a flood of malformed calls
    /// is cut off by the rate (a record row's from the record rows' own
    /// budget, every other call's from the actions'); then the row, the
    /// arguments and the subject's form. A call refused here costs the core
    /// no lookup.
    pub fn shape(&mut self, row: Option<&Row>, args: &[Arg], sender: u32, self_id: u32, now_ms: u64) -> Result<Shaped, Refusal> {
        self.shape_with(row, args, sender, self_id, now_ms, Way::Own)
    }

    /// The shape step on a forwarded call: as
    /// [`ScriptCalls::shape`], from the actions' budget, its row a live,
    /// non-latent state row ([`forward_channel_of`]) whatever the row keeps.
    pub fn shape_forward(&mut self, row: Option<&Row>, args: &[Arg], sender: u32, self_id: u32, now_ms: u64) -> Result<Shaped, Refusal> {
        self.shape_with(row, args, sender, self_id, now_ms, Way::Forward)
    }

    /// The shape step on a call that names its place (ScriptCall's `cell`,
    /// ADR-063): as [`ScriptCalls::shape`], from the actions' budget, its row
    /// one whose look is [`Look::Place`] ([`place_channel_of`]), staged or
    /// live, a static's subject the reporter's own player.
    pub fn shape_place(&mut self, row: Option<&Row>, args: &[Arg], sender: u32, self_id: u32, now_ms: u64) -> Result<Shaped, Refusal> {
        self.shape_with(row, args, sender, self_id, now_ms, Way::Place)
    }

    /// The shape step on a player's game's answer to a question about its
    /// own player (ScriptCall's `answer`): a row a question asks
    /// ([`Hook::ActingLook`]) on the reporter's own player, from the
    /// actions' budget.
    pub fn shape_answer(&mut self, row: Option<&Row>, args: &[Arg], sender: u32, self_id: u32, now_ms: u64) -> Result<Shaped, Refusal> {
        if row.is_some_and(|r| r.hook != Hook::ActingLook) {
            return Err(refusal(Code::Row, "an answer to no question: the row asks nothing of a player's own game".to_owned()));
        }
        if self_id != OWN_PLAYER {
            return Err(refusal(Code::Args, format!("an answer about {self_id:x}: a player's game answers about its own player alone")));
        }
        let mut shaped = self.shape_with(row, args, sender, self_id, now_ms, Way::Forward)?;
        shaped.channel = Channel::Answer;
        Ok(shaped)
    }

    /// The shape step on a shown frame (ScriptCall's `graph`): the call names
    /// an animation the table keeps as its subject's last ([`Keep::Last`]),
    /// the relay the reporter's own copy played, on an object that is not
    /// the reporter's own player; from the actions' budget.
    pub fn shape_shown(&mut self, row: Option<&Row>, args: &[Arg], sender: u32, self_id: u32, now_ms: u64) -> Result<Shaped, Refusal> {
        if row.is_some_and(|r| r.kind != Kind::Action || !matches!(r.keep, Keep::Last)) {
            return Err(refusal(Code::Row, "a frame beside no animation: the row is not one the table keeps as its subject's last animation".to_owned()));
        }
        if self_id == OWN_PLAYER {
            return Err(refusal(Code::Args, "a frame of the reporter's own player: a frame is a world object's".to_owned()));
        }
        let mut shaped = self.shape_with(row, args, sender, self_id, now_ms, Way::Own)?;
        shaped.channel = Channel::Shown;
        Ok(shaped)
    }

    fn shape_with(&mut self, row: Option<&Row>, args: &[Arg], sender: u32, self_id: u32, now_ms: u64, way: Way) -> Result<Shaped, Refusal> {
        let record = way == Way::Own && row.is_some_and(|r| matches!(r.keep, Keep::Record(_)) && !r.staged);
        let (budgets, burst, per_second, whose) =
            if record { (&mut self.record_budgets, BURST_RECORD, PER_SECOND_RECORD, " (its record rows' own budget)") } else { (&mut self.budgets, BURST, PER_SECOND, "") };
        if !budgets.entry(sender).or_insert_with(|| Bucket::full(burst, now_ms)).take(burst, per_second, now_ms) {
            return Err(refusal(Code::Rate, format!("past the reporter's {burst} at once and {per_second} a second{whose}")));
        }
        let Some(row) = row else {
            return Err(refusal(Code::Row, "the pair has no row in the table".to_owned()));
        };
        let channel = match way {
            Way::Own => channel_of(row)?,
            Way::Forward => forward_channel_of(row, self_id == OWN_PLAYER)?,
            Way::Place => place_channel_of(row)?,
        };
        if args.len() != row.params.len() {
            return Err(refusal(Code::Args, format!("{} argument(s), the row's {}", args.len(), row.params.len())));
        }
        for (i, (arg, param)) in args.iter().zip(row.params.iter()).enumerate() {
            if !arg.fits(*param) {
                return Err(refusal(Code::Args, format!("argument {i} is {}, the row's {param:?}", arg.name())));
            }
        }
        // an act of a static on no object names the player it is about as
        // 0x14 (the acting player, ScriptCall's `acting`), and so does an act
        // of a static on the player (its first argument the reporter's id of
        // the acting player's figure, which the relay hands on as it came);
        // a place call of a static names the player each game runs it on
        let subject = if matches!(channel, Channel::Act | Channel::Place) && matches!(row.subject, Subject::Nothing | Subject::Arg0) && self_id == OWN_PLAYER {
            Some(OWN_PLAYER)
        } else {
            subject_of(row, self_id, args)
        };
        let Some(subject) = subject else {
            return Err(refusal(Code::Args, format!("no subject the reporter may name (selfId {self_id:x})")));
        };
        // a method whose subject is its first argument names its own self
        // apart (Sound.Play: the Sound), a form the reporter may name and
        // never its own player
        let method_self = if row.subject == Subject::Arg0Method {
            match nameable(u64::from(self_id)) {
                Some(own) if own != OWN_PLAYER => own,
                _ => return Err(refusal(Code::Args, format!("no method self the reporter may name (selfId {self_id:x})"))),
            }
        } else {
            if subject != self_id {
                return Err(refusal(Code::Args, format!("selfId {self_id:x} is not the call's subject {subject:x}")));
            }
            0
        };
        Ok(Shaped { row: *row, subject, channel, method_self, now_ms })
    }

    /// The owner step on a call the shape step passed, over the `facts` the
    /// core gathered for its subject: the subject's kind, its cell, that
    /// cell's host and the host's epoch, against `facts.sender` and
    /// `facts.epoch`. An accepted call takes its subject's next sequence. A
    /// call of a row kept as evidence is judged by its actor's simulator
    /// alone (`facts.owner`), never the reporter's own player, and is kept
    /// ([`Verdict::Kept`]) with no sequence. A call of a row kept as its
    /// subject's record is judged by [`record_owner`] and recorded
    /// ([`Verdict::Record`]) with the subject's next sequence.
    pub fn owner(&mut self, shaped: Shaped, facts: &Facts) -> Verdict {
        let Shaped { row, subject, channel, method_self, now_ms } = shaped;
        let (relay_cls, relay_fn) = match channel {
            Channel::Relay { cls, func } => (cls, func),
            Channel::Forward => return self.forward(row, subject, facts, now_ms),
            Channel::Question => return self.question(row, facts, now_ms),
            Channel::Answer => return answer(row, facts),
            Channel::Act => return act(row, subject, facts),
            Channel::Place => return place(row, subject, facts),
            Channel::Shown => return shown(row, subject, facts, self.seq_of(subject)),
            Channel::Evidence => return keep_evidence(subject, facts),
            Channel::Record(kind) => {
                return match record_owner(subject, kind, facts) {
                    // a player's own row and a quest's marker take no
                    // object's sequence: the one is each reporter's own
                    // player, the other a map's, which no receiver orders
                    Ok(()) if matches!(kind, RecordKind::PlayerOwn | RecordKind::Marker | RecordKind::WorldForm) => Verdict::Record { subject, seq: 0, kind },
                    Ok(()) => Verdict::Record { subject, seq: self.next_seq(subject), kind },
                    Err(refused) => Verdict::Refuse(refused),
                };
            }
            Channel::Look { cls, func } => {
                // a look-only row: a trigger's own call on a world object
                match facts.kind {
                    SubjectKind::WorldObject | SubjectKind::Record => {}
                    SubjectKind::Actor if subject == OWN_PLAYER => {
                        return refuse(Code::Row, "the subject is the reporter's own player: a look is a trigger's own call on a world object".to_owned());
                    }
                    SubjectKind::Actor | SubjectKind::DoorOrContainer => {
                        return refuse(Code::Row, "the subject is an actor, a door or a container: a look is a trigger's own call on a world object".to_owned());
                    }
                    SubjectKind::Unknown => return refuse(Code::Owner, "the server holds no such reference".to_owned()),
                }
                return match look_owner(facts, placed_of(facts)) {
                    Ok(_) => self.look(row, subject, method_self, cls, func, now_ms),
                    Err(refused) => Verdict::Refuse(refused),
                };
            }
        };
        // an actor's look row (the Undead FX build): its simulator's, or a
        // dead thrall's reanimate caster's inside the ash window
        if row.actor_look() {
            return match actor_look_owner(subject, facts) {
                Ok(()) => self.actor_look(row, subject, method_self, relay_cls, relay_fn),
                Err(refused) => Verdict::Refuse(refused),
            };
        }
        match facts.kind {
            SubjectKind::WorldObject | SubjectKind::Record => {}
            SubjectKind::DoorOrContainer => return Verdict::Skip,
            SubjectKind::Actor => return refuse(Code::Row, "the subject is an actor: its animations are the action and animation streams' (the row is local for an actor)".to_owned()),
            SubjectKind::Unknown => return refuse(Code::Owner, "the server holds no such reference".to_owned()),
        }
        // a placement the server holds no reference for says so in each
        // refusal, so a reader asks its record's cell, not the loader
        let placed = placed_of(facts);
        if row.look == Look::Also {
            // the action's own channel first (the cell's host at the epoch),
            // then the look channel from a seat that does not host the cell
            match look_owner(facts, placed) {
                Ok(LookSource::Host) => {}
                Ok(LookSource::Firing) => return self.look(row, subject, method_self, relay_cls, relay_fn, now_ms),
                Err(refused) => return Verdict::Refuse(refused),
            }
        } else if let Err(refused) = hosts_at_epoch(facts, facts.owner, facts.owner_epoch, placed) {
            return Verdict::Refuse(refused);
        }
        let seq = self.next_seq(subject);
        Verdict::Accept(Accept {
            subject,
            seq,
            relay_cls,
            relay_fn,
            relay_args: row.relay_args(),
            relay_self: if row.subject == Subject::SelfRef { subject } else { 0 },
            audience: row.audience,
            keep: row.keep,
            graph_event_arg: row.graph_event_arg(),
            variable_kind: row.variable_kind(),
            look: false,
            figure_args: false,
        })
    }

    /// A forwarded call after its shape: its
    /// subject a world object, a door or a container, a placement's record or
    /// an actor, which some seat owns and the reporter does not
    /// (`facts.owner`: a world object's cell host, an actor's simulator),
    /// never the reporter's own player; relayed as the same native with every
    /// argument to that owner alone ([`Audience::Host`]) with the subject's
    /// next sequence, the reporter's own player among its object arguments
    /// named as its figure, and kept nowhere: the owner's own run carries its
    /// consequence as the object's change form or record. The epoch is not
    /// read: the reporter claims no authority, and the owner standing now
    /// runs it. A subject nobody owns is refused until the frozen cell's
    /// record takes forwards.
    fn question(&mut self, row: Row, facts: &Facts, now_ms: u64) -> Verdict {
        let verdict = question_accept(row, facts);
        if matches!(verdict, Verdict::Accept(_)) {
            let askers = self.questions.entry((facts.acting, row.cls, row.func, facts.args_digest)).or_default();
            askers.insert(facts.sender, now_ms.saturating_add(QUESTION_MS));
        }
        verdict
    }

    /// The seats that asked `player`'s game the question its answer of
    /// `row` with these arguments (their digest) answers, each within
    /// QUESTION_MS of its last ask; the expired ones dropped.
    pub fn askers(&mut self, player: u32, row: Option<&Row>, args_digest: u64, now_ms: u64) -> Vec<u32> {
        let Some(row) = row else {
            return Vec::new();
        };
        let key = (player, row.cls, row.func, args_digest);
        let Some(askers) = self.questions.get_mut(&key) else {
            return Vec::new();
        };
        askers.retain(|_, until| *until > now_ms);
        let mut out: Vec<u32> = askers.keys().copied().collect();
        out.sort_unstable();
        if askers.is_empty() {
            self.questions.remove(&key);
        }
        out
    }

    fn forward(&mut self, row: Row, subject: u32, facts: &Facts, now_ms: u64) -> Verdict {
        if facts.kind == SubjectKind::Unknown {
            return refuse(Code::Owner, "the server holds no such reference".to_owned());
        }
        if subject == OWN_PLAYER {
            return refuse(Code::Owner, "the reporter's own player: its calls are its own seat's".to_owned());
        }
        if facts.owner == 0 {
            return refuse(Code::Owner, format!("nobody owns {subject:x}: a forward waits for a seat that hosts its cell"));
        }
        // the acting player's own use of a reference, which the reporter's
        // script called for that player and skipped: no owner's to run
        if row.hook == Hook::ActingActivation && facts.acting_use {
            return use_by(row, subject, facts);
        }
        if facts.owner == facts.sender {
            return refuse(Code::Owner, format!("the reporter owns {subject:x}: its own call runs on its own game"));
        }
        if facts.origin.kind != 0 {
            if facts.origin_relayed {
                return Verdict::Folded { why: "its cause's quest stage reached the owner, whose own run makes the call", name: "" };
            }
            if facts.origin.kind == ORIGIN_LINE && self.line_relayed(facts.origin.form, facts.owner, now_ms) {
                return Verdict::Folded { why: "its cause is a line the server relayed from the owner, whose own engine ran the call", name: FOLD_LINE };
            }
            let key = (facts.origin, row.cls, row.func, subject, facts.args_digest);
            self.folds.retain(|_, at| now_ms.saturating_sub(*at) < FOLD_MS);
            if self.folds.contains_key(&key) {
                return Verdict::Folded { why: "its cause's call was delivered already", name: "" };
            }
            self.folds.insert(key, now_ms);
        }
        let seq = self.next_seq(subject);
        Verdict::Accept(Accept {
            subject,
            seq,
            relay_cls: row.cls,
            relay_fn: row.func,
            relay_args: EVERY_ARG.get(..row.params.len()).unwrap_or(&[]),
            relay_self: if row.subject == Subject::SelfRef { subject } else { 0 },
            audience: Audience::Host,
            keep: Keep::Nothing,
            graph_event_arg: None,
            variable_kind: None,
            look: false,
            figure_args: true,
        })
    }

    /// A call taken as a firing's look (ADR-068) after its
    /// owner rule: the subject's look cap spent, then relayed as
    /// `cls`.`func` (the row's twin's arguments, or every argument) to the
    /// subject's other listeners, or to its cell's host alone for a row whose
    /// audience is the host (CreateDetectionEvent's: the NPCs' simulator),
    /// the reporter's own player among its object arguments named as its
    /// figure, with the subject's next sequence, or none for a
    /// [`Subject::Arg0Method`] row (its self is the method's own, shared by
    /// many triggers), and kept nowhere.
    fn look(&mut self, row: Row, subject: u32, method_self: u32, cls: &'static str, func: &'static str, now_ms: u64) -> Verdict {
        if !self.look_budgets.entry(subject).or_insert_with(|| Bucket::full(LOOK_BURST, now_ms)).take(LOOK_BURST, LOOK_PER_SECOND, now_ms) {
            return refuse(Code::LookRate, format!("past the subject's look cap, {LOOK_BURST} at once and {LOOK_PER_SECOND} a second"));
        }
        let relay_args = match row.relay {
            Relay::Twin { args, .. } => args,
            Relay::Same | Relay::Never => EVERY_ARG.get(..row.params.len()).unwrap_or(&[]),
        };
        let (seq, relay_self) = match row.subject {
            Subject::SelfRef => (self.next_seq(subject), subject),
            Subject::Arg0 => (self.next_seq(subject), 0),
            Subject::Arg0Method => (0, method_self),
            Subject::Nothing => (self.next_seq(subject), 0),
        };
        Verdict::Accept(Accept {
            subject,
            seq,
            relay_cls: cls,
            relay_fn: func,
            relay_args,
            relay_self,
            audience: if row.audience == Audience::Host { Audience::Host } else { Audience::Listeners },
            keep: Keep::Nothing,
            graph_event_arg: None,
            variable_kind: None,
            look: true,
            figure_args: true,
        })
    }

    /// An actor's look its simulator reported (the Undead FX build), after
    /// its owner step: relayed to the actor's listeners as the row's relay
    /// native with the next sequence of the relay's self, the key a receiver
    /// orders a relay by (skymp5-client spSnippetService's takeSeq): the
    /// actor's for a row on its self, the effect form's for a
    /// [`Subject::Arg0Method`] row, a form one script plays on many actors,
    /// so its relays keep the server's order on every receiver and none is
    /// dropped as stale; kept nowhere (the row's keep, Keep::Nothing).
    fn actor_look(&mut self, row: Row, subject: u32, method_self: u32, cls: &'static str, func: &'static str) -> Verdict {
        let relay_self = if row.subject == Subject::Arg0Method { method_self } else { subject };
        let seq = self.next_seq(relay_self);
        Verdict::Accept(Accept {
            subject,
            seq,
            relay_cls: cls,
            relay_fn: func,
            relay_args: row.relay_args(),
            relay_self,
            audience: row.audience,
            keep: row.keep,
            graph_event_arg: row.graph_event_arg(),
            variable_kind: row.variable_kind(),
            look: false,
            figure_args: false,
        })
    }

    /// Both steps on one call in the core's order, the shape step and then
    /// the owner step on a call it passed, for the tests, whose facts are at
    /// hand before the call (the core gathers them only for a shaped call).
    #[cfg(test)]
    fn judge(&mut self, row: Option<&Row>, args: &[Arg], facts: &Facts, now_ms: u64) -> Verdict {
        match self.shape(row, args, facts.sender, facts.self_id, now_ms) {
            Ok(shaped) => self.owner(shaped, facts),
            Err(refused) => Verdict::Refuse(refused),
        }
    }

    /// The subject's next sequence, taken: one per object across its
    /// actions and its records (6.11 item 1).
    fn next_seq(&mut self, subject: u32) -> u32 {
        let seq = self.seqs.entry(subject).or_insert(0);
        *seq = seq.saturating_add(1);
        *seq
    }

    /// The subject's sequence: its accepted calls so far, or the stored
    /// record's it was seeded with.
    #[must_use]
    pub fn seq_of(&self, subject: u32) -> u32 {
        self.seqs.get(&subject).copied().unwrap_or(0)
    }

    /// Raise the subject's sequence to `seq` where it stands below, never
    /// lower it (ADR-068 rung 3): `seq` is the object's stored record's,
    /// the sequence it was taken at, read back after a restart started every
    /// sequence at 0, so the next accepted call on the object takes a number
    /// above every one a seat applied and a record taken now never names one
    /// below the record served before it. A seed of 0 changes nothing.
    pub fn seed(&mut self, subject: u32, seq: u32) {
        if seq == 0 {
            return;
        }
        let at = self.seqs.entry(subject).or_insert(0);
        *at = (*at).max(seq);
    }
}

#[cfg(test)]
#[allow(clippy::panic)] // a test's failure message, never a packet's path
mod tests {
    use super::*;

    // Bleak Falls Temple 0x371de's puzzle pillar 0xaa8cb,
    // its host's actor and a guest's
    const PILLAR: u32 = 0xaa8cb;
    const TEMPLE: u32 = 0x371de;
    const HOST: u32 = 0xff00_0000;
    const GUEST: u32 = 0xff00_0001;

    fn hosted(self_id: u32) -> Facts {
        Facts { sender: HOST, self_id, epoch: 3, kind: SubjectKind::WorldObject, cell: TEMPLE, owner: HOST, owner_epoch: 3, host: 0, host_epoch: 0, loader: false, nearest: None, subject_size: 0.0, dead: false, died_ago_ms: None, reanimate_caster: 0, marker: false, cause: Cause::None, cause_live: false, acting: 0, acting_other: false, origin: Origin::default(), args_digest: 0, origin_relayed: false, acting_use: false, pressed_ago_ms: None, world_form: false, own_global: false, player_relation: false, holder: 0, prisoner: false }
    }

    fn accepted(v: &Verdict) -> Accept {
        match v {
            Verdict::Accept(a) => *a,
            other => panic!("not accepted: {other:?}"),
        }
    }

    fn code(v: &Verdict) -> Option<Code> {
        match v {
            Verdict::Refuse(r) => Some(r.code),
            _ => None,
        }
    }

    fn refused_by(shaped: Result<Shaped, Refusal>) -> Option<Code> {
        shaped.err().map(|r| r.code)
    }

    // the live rows (ADR-073 step 4's S5 and S6): the table's first
    // fifty-three, every other row staged
    fn live() -> impl Iterator<Item = &'static Row> {
        TABLE.iter().filter(|r| !r.staged)
    }

    #[test]
    fn the_hosts_animation_is_relayed_with_the_pillars_next_sequence() {
        let mut s = ScriptCalls::default();
        let row = row("ObjectReference", "PlayAnimation");
        let first = accepted(&s.judge(row, &[Arg::String], &hosted(PILLAR), 0));
        assert_eq!((first.subject, first.seq, first.relay_self), (PILLAR, 1, PILLAR));
        assert_eq!((first.relay_cls, first.relay_fn, first.relay_args), ("ObjectReference", "PlayAnimation", &[0u8][..]));
        assert_eq!((first.audience, first.keep, first.graph_event_arg), (Audience::Listeners, Keep::Last, Some(0)));
        assert_eq!(accepted(&s.judge(row, &[Arg::String], &hosted(PILLAR), 10)).seq, 2);
        assert_eq!(s.seq_of(PILLAR), 2);
        // the sequence is per object: another subject starts at 1
        assert_eq!(accepted(&s.judge(row, &[Arg::String], &hosted(0xaa8cc), 20)).seq, 1);
        assert_eq!(s.seq_of(0xaa8cd), 0);
    }

    // the forward: a guest's dialogue fragment
    // unlocking Whiterun's gate (Skyrim.esm 0x1b1f1, a door) in a cell the
    // host's game hosts; the guest's engine skipped the call and forwards it
    fn forwarded(s: &mut ScriptCalls, row: Option<&Row>, args: &[Arg], facts: &Facts) -> Verdict {
        match s.shape_forward(row, args, facts.sender, facts.self_id, 0) {
            Ok(shaped) => s.owner(shaped, facts),
            Err(r) => Verdict::Refuse(r),
        }
    }

    // a guest pressed Bleak Falls Temple's iron vein; the host's script
    // handed the press to the mining furniture, whose script seats the
    // player with self.Activate(akActionRef, True). The host's platform
    // skipped it on the guest's figure and forwards it: the guest's own use
    #[test]
    fn a_seat_of_the_acting_player_is_that_players_own_use_of_the_furniture() {
        const FURNITURE: u32 = 0x10d4bf;
        let activate = row("ObjectReference", "Activate");
        let args = [Arg::Object(u64::from(GUEST)), Arg::Bool];
        let seat = Facts { acting: GUEST, acting_other: true, acting_use: true, ..hosted(FURNITURE) };
        let mut s = ScriptCalls::default();
        let a = accepted(&forwarded(&mut s, activate, &args, &seat));
        assert_eq!((a.subject, a.relay_self, a.seq), (FURNITURE, FURNITURE, 0));
        assert_eq!((a.relay_cls, a.relay_fn, a.relay_args), ("ObjectReference", "Activate", &[0u8, 1][..]));
        assert_eq!((a.audience, a.keep, a.look, a.figure_args), (Audience::Acting, Keep::Nothing, false, false));
        // with no other connected player acting, and of a door, it is no use
        assert_eq!(code(&forwarded(&mut s, activate, &args, &Facts { acting_other: false, ..seat })), Some(Code::Owner));
        assert_eq!(code(&forwarded(&mut s, activate, &args, &Facts { acting: 0, ..seat })), Some(Code::Owner));
        assert_eq!(code(&forwarded(&mut s, activate, &args, &Facts { kind: SubjectKind::DoorOrContainer, ..seat })), Some(Code::Row));
        // any other Activate the owner's own script made runs on its own
        // game, as before, and no other row takes the use
        assert_eq!(code(&forwarded(&mut s, activate, &args, &Facts { acting_use: false, ..seat })), Some(Code::Owner));
        assert_eq!(code(&forwarded(&mut s, row("ObjectReference", "Lock"), &[Arg::Bool, Arg::Bool], &seat)), Some(Code::Owner));
    }

    fn shown_by(s: &mut ScriptCalls, row: Option<&Row>, args: &[Arg], facts: &Facts) -> Verdict {
        match s.shape_shown(row, args, facts.sender, facts.self_id, 0) {
            Ok(shaped) => s.owner(shaped, facts),
            Err(r) => Verdict::Refuse(r),
        }
    }

    // SCHEMA_VERSION 80: a guest pressed Bleak Falls Temple's first pillar,
    // the host's script turned it and answered its wait at once, and the
    // guest's own copy played the relayed turn. The guest's frame of that
    // copy goes to the host alone at the pillar's sequence as it stands
    #[test]
    fn a_pressers_frame_of_a_relayed_animation_goes_to_the_objects_owner_alone() {
        const PILLAR: u32 = 0xaa8cb;
        let play = row("ObjectReference", "PlayAnimation");
        let args = [Arg::String];
        let pressed = Facts { sender: GUEST, epoch: 0, pressed_ago_ms: Some(1700), ..hosted(PILLAR) };
        let mut s = ScriptCalls::default();
        // the host's own report of the turn took the pillar's first sequence
        assert_eq!(accepted(&s.judge(row("ObjectReference", "PlayAnimationAndWait"), &[Arg::String, Arg::String], &hosted(PILLAR), 0)).seq, 1);
        let a = accepted(&shown_by(&mut s, play, &args, &pressed));
        assert_eq!((a.subject, a.relay_self, a.seq), (PILLAR, PILLAR, 1));
        assert_eq!((a.relay_cls, a.relay_fn, a.relay_args), ("ObjectReference", "PlayAnimation", &[0u8][..]));
        assert_eq!((a.audience, a.keep, a.look, a.figure_args), (Audience::Host, Keep::Nothing, false, false));
        // a frame is no call: the pillar's sequence stands
        assert_eq!(s.seq_of(PILLAR), 1);
        // from a game whose player did not press it, or pressed it long ago
        assert_eq!(code(&shown_by(&mut s, play, &args, &Facts { pressed_ago_ms: None, ..pressed })), Some(Code::Owner));
        assert_eq!(code(&shown_by(&mut s, play, &args, &Facts { pressed_ago_ms: Some(PRESS_FRAME_MS + 1), ..pressed })), Some(Code::Owner));
        // the owner's own graph is the object's; nobody owning it; no such
        // reference; an actor's animation is its stream's
        assert_eq!(code(&shown_by(&mut s, play, &args, &Facts { sender: HOST, ..pressed })), Some(Code::Owner));
        assert_eq!(code(&shown_by(&mut s, play, &args, &Facts { owner: 0, ..pressed })), Some(Code::Owner));
        assert_eq!(code(&shown_by(&mut s, play, &args, &Facts { kind: SubjectKind::Unknown, ..pressed })), Some(Code::Owner));
        assert_eq!(code(&shown_by(&mut s, play, &args, &Facts { kind: SubjectKind::Actor, ..pressed })), Some(Code::Row));
        // a frame rides an animation the table keeps as the last, nothing else
        assert_eq!(refused_by(s.shape_shown(row("ObjectReference", "Lock"), &[Arg::Bool, Arg::Bool], GUEST, PILLAR, 0)), Some(Code::Row));
        assert_eq!(code(&shown_by(&mut s, row("ObjectReference", "Lock"), &[Arg::Bool, Arg::Bool], &pressed)), Some(Code::Row));
        assert_eq!(refused_by(s.shape_shown(play, &args, GUEST, OWN_PLAYER, 0)), Some(Code::Args));
    }

    #[test]
    fn a_guests_forwarded_state_call_goes_to_the_subjects_owner_alone() {
        const GATE: u32 = 0x1b1f1;
        let lock = row("ObjectReference", "Lock");
        let args = [Arg::Bool, Arg::Bool];
        let gate = Facts { sender: GUEST, kind: SubjectKind::DoorOrContainer, epoch: 0, ..hosted(GATE) };
        let mut s = ScriptCalls::default();
        let a = accepted(&forwarded(&mut s, lock, &args, &gate));
        assert_eq!((a.subject, a.relay_self, a.seq), (GATE, GATE, 1));
        assert_eq!((a.relay_cls, a.relay_fn, a.relay_args), ("ObjectReference", "Lock", &[0u8, 1][..]));
        assert_eq!((a.audience, a.keep, a.look, a.figure_args), (Audience::Host, Keep::Nothing, false, true));
        // not as an action: the state row has no channel of its own
        assert_eq!(code(&s.judge(lock, &args, &gate, 0)), Some(Code::Row));
        // the owner's own call runs on its own game; nobody owning it, the
        // server holding no such reference, and the reporter's own player
        assert_eq!(code(&forwarded(&mut s, lock, &args, &Facts { sender: HOST, ..gate })), Some(Code::Owner));
        assert_eq!(code(&forwarded(&mut s, lock, &args, &Facts { owner: 0, ..gate })), Some(Code::Owner));
        assert_eq!(code(&forwarded(&mut s, lock, &args, &Facts { kind: SubjectKind::Unknown, ..gate })), Some(Code::Owner));
        // an actor's owner is its simulator
        let npc = Facts { kind: SubjectKind::Actor, ..gate };
        assert_eq!(accepted(&forwarded(&mut s, lock, &args, &npc)).audience, Audience::Host);
        // an action row relays from its owner, never forwarded
        assert_eq!(code(&forwarded(&mut s, row("ObjectReference", "PlayAnimation"), &[Arg::String], &gate)), Some(Code::Row));
        // a staged row and a latent state row are refused by their rows
        if let Some(staged) = TABLE.iter().find(|r| r.staged && r.kind == Kind::State) {
            let none = vec![Arg::Absent; staged.params.len()];
            assert_eq!(refused_by(s.shape_forward(Some(staged), &none, GUEST, GATE, 0)), Some(Code::Row), "{}.{}", staged.cls, staged.func);
        }
        if let Some(latent) = live().find(|r| r.latent && r.kind == Kind::State) {
            let none = vec![Arg::Absent; latent.params.len()];
            assert_eq!(refused_by(s.shape_forward(Some(latent), &none, GUEST, GATE, 0)), Some(Code::Row), "{}.{}", latent.cls, latent.func);
        }
        // the arguments are the row's
        assert_eq!(code(&forwarded(&mut s, lock, &[Arg::Bool], &gate)), Some(Code::Args));
    }

    // the mining furniture's script, run on the host for the guest who
    // pressed its vein, registers for "AddToInventory" on Game.GetPlayer(),
    // the guest's figure there. The registration is the guest's own game's
    // to make too: its player's graph is the one that raises the event
    #[test]
    fn a_registration_on_the_acting_players_figure_goes_to_that_players_own_game() {
        const FURNITURE: u32 = 0x10d4bf;
        let args = [Arg::Object(u64::from(GUEST)), Arg::String];
        let listens = Facts { acting: GUEST, acting_other: true, ..hosted(FURNITURE) };
        let mut s = ScriptCalls::default();
        for name in ["RegisterForAnimationEvent", "UnregisterForAnimationEvent"] {
            let a = accepted(&forwarded(&mut s, row("Form", name), &args, &listens));
            assert_eq!((a.audience, a.relay_self, a.relay_cls, a.relay_fn, a.relay_args), (Audience::Acting, FURNITURE, "Form", name, &[0u8, 1][..]), "{name}");
            assert_eq!((a.seq, a.keep, a.figure_args), (0, Keep::Nothing, false), "{name}");
        }
        // no other connected player acting: nobody's game to make it on
        assert_eq!(code(&forwarded(&mut s, row("Form", "RegisterForAnimationEvent"), &args, &Facts { acting_other: false, ..listens })), Some(Code::Owner));
        // never as the script's own report: the row stays local where it runs
        assert_eq!(code(&s.judge(row("Form", "RegisterForAnimationEvent"), &args, &listens, 0)), Some(Code::Row));
        // a registration on another class of script stays its seat's own
        assert_eq!(refused_by(s.shape_forward(row("Alias", "RegisterForAnimationEvent"), &args, HOST, FURNITURE, 0)), Some(Code::Row));
    }

    // the one script channel: the host's word wall script asks whether the
    // guest sees the wall's look marker, a read only the guest's own game can
    // answer; the guest's game answers about its own player
    #[test]
    fn a_question_goes_to_the_acting_players_own_game_and_its_answer_to_the_askers() {
        const MARKER: u64 = 0x709d4;
        let look = row("Actor", "HasLOS");
        let args = [Arg::Object(MARKER)];
        let mut s = ScriptCalls::default();
        let asked = Facts { kind: SubjectKind::Actor, acting: GUEST, acting_other: true, ..hosted(OWN_PLAYER) };
        let q = accepted(&forwarded(&mut s, look, &args, &asked));
        assert_eq!((q.audience, q.relay_self, q.relay_cls, q.relay_fn, q.relay_args), (Audience::Player, GUEST, "Actor", "HasLOS", &[0u8][..]));
        assert_eq!((q.seq, q.keep, q.figure_args), (0, Keep::Nothing, false));
        // no other connected player acting: nobody to ask
        assert_eq!(code(&forwarded(&mut s, look, &args, &Facts { acting_other: false, ..asked })), Some(Code::Owner));
        // the guest's game answers about its own player
        let answered = Facts { sender: GUEST, kind: SubjectKind::Actor, ..hosted(OWN_PLAYER) };
        let a = match s.shape_answer(look, &args, GUEST, OWN_PLAYER, 0) {
            Ok(shaped) => accepted(&s.owner(shaped, &answered)),
            Err(r) => panic!("{r:?}"),
        };
        assert_eq!((a.audience, a.relay_self, a.relay_fn), (Audience::Askers, GUEST, "HasLOS"));
        // the host asked within the window: it hears the answer; past it, nobody
        assert_eq!(s.askers(GUEST, look, 0, 1_000), vec![HOST]);
        assert_eq!(s.askers(GUEST, look, 0, QUESTION_MS + 1), Vec::<u32>::new());
        // an answer to no question, or about another subject
        assert_eq!(refused_by(s.shape_answer(row("ObjectReference", "Lock"), &[Arg::Bool, Arg::Bool], GUEST, OWN_PLAYER, 0)), Some(Code::Row));
        assert_eq!(refused_by(s.shape_answer(look, &args, GUEST, 0x1b1f1, 0)), Some(Code::Args));
    }

    // one cause, delivered once: the gate's unlock from stage 10 of the gate
    // quest, reported by two seats running the same stage
    #[test]
    fn a_forward_is_delivered_once_per_cause_and_never_when_its_stage_reached_the_owner() {
        const GATE: u32 = 0x1b1f1;
        let lock = row("ObjectReference", "Lock");
        let args = [Arg::Bool, Arg::Bool];
        let stage = Origin { kind: 1, form: 0xd1984, n: 10 };
        let gate = Facts { sender: GUEST, kind: SubjectKind::DoorOrContainer, epoch: 0, origin: stage, args_digest: 7, ..hosted(GATE) };
        let mut s = ScriptCalls::default();
        let forward = |s: &mut ScriptCalls, facts: &Facts, now: u64| match s.shape_forward(lock, &args, facts.sender, facts.self_id, now) {
            Ok(shaped) => s.owner(shaped, facts),
            Err(r) => Verdict::Refuse(r),
        };
        assert!(matches!(forward(&mut s, &gate, 0), Verdict::Accept(_)));
        // the same cause's same call from another seat inside the window
        let third = 0xff00_0002;
        assert!(matches!(forward(&mut s, &Facts { sender: third, ..gate }, 500), Verdict::Folded { .. }));
        // another value is another call; past the window the cause is new
        assert!(matches!(forward(&mut s, &Facts { args_digest: 8, ..gate }, 600), Verdict::Accept(_)));
        assert!(matches!(forward(&mut s, &gate, FOLD_MS + 1), Verdict::Accept(_)));
        // a stage the server relays to the owner: the owner's own run makes it
        assert!(matches!(forward(&mut s, &Facts { origin_relayed: true, origin: Origin { n: 20, ..stage }, ..gate }, 0), Verdict::Folded { .. }));
        // no cause read: delivered as before
        assert!(matches!(forward(&mut s, &Facts { origin: Origin::default(), ..gate }, 700), Verdict::Accept(_)));
    }

    // ADR-063: a line the server relayed from its owner, the host of its
    // speaker's cell, whose engine ran the line's fragment: a forward whose
    // cause is that line (kind 2, its INFO) is folded inside LINE_FOLD_MS. A
    // line no relay named, one relayed from another game than the subject's
    // owner, and one past the window go to the owner. INFO 0xb646a and
    // 0x93bc8, the chest 0x371e9 (Skyrim.esm)
    #[test]
    fn a_forward_whose_cause_is_a_line_relayed_from_its_owner_is_folded() {
        const CHEST: u32 = 0x371e9;
        let lock = row("ObjectReference", "Lock");
        let args = [Arg::Bool, Arg::Bool];
        let line = Origin { kind: 2, form: 0xb646a, n: 0 };
        let other = Origin { form: 0x93bc8, ..line };
        let chest = Facts { sender: GUEST, kind: SubjectKind::DoorOrContainer, epoch: 0, origin: line, args_digest: 1, ..hosted(CHEST) };
        let mut s = ScriptCalls::default();
        let forward = |s: &mut ScriptCalls, facts: &Facts, now: u64| s.shape_forward(lock, &args, facts.sender, facts.self_id, now).map_or_else(Verdict::Refuse, |shaped| s.owner(shaped, facts));
        s.note_line(line.form, chest.owner, 100);
        s.note_line(other.form, GUEST, 100);
        assert!(matches!(forward(&mut s, &chest, 200), Verdict::Folded { .. }));
        // the same line's call from a third seat, and another call of it
        assert!(matches!(forward(&mut s, &Facts { sender: 0xff00_0002, args_digest: 2, ..chest }, 300), Verdict::Folded { .. }));
        // a line relayed from another game than the chest's owner, a line no
        // relay named, the relayed line past its window
        assert!(matches!(forward(&mut s, &Facts { origin: other, args_digest: 3, ..chest }, 400), Verdict::Accept(_)));
        assert!(matches!(forward(&mut s, &Facts { origin: Origin { form: 0x10d4c1, ..line }, args_digest: 4, ..chest }, 500), Verdict::Accept(_)));
        assert!(matches!(forward(&mut s, &Facts { args_digest: 5, ..chest }, 100 + LINE_FOLD_MS), Verdict::Accept(_)));
    }

    // the relayed lines are bounded: past LINES_CAP the oldest goes, and a
    // line noted again keeps its place
    #[test]
    fn the_relayed_lines_keep_their_cap_the_oldest_going_first() {
        let mut s = ScriptCalls::default();
        let cap = u32::try_from(LINES_CAP).unwrap_or(0);
        for (info, at) in (1..=cap).zip(0u64..) {
            s.note_line(info, HOST, at);
        }
        assert_eq!(s.lines.len(), LINES_CAP);
        s.note_line(cap, HOST, 1_000);
        assert_eq!(s.lines.len(), LINES_CAP);
        s.note_line(cap + 1, HOST, 1_000);
        assert_eq!(s.lines.len(), LINES_CAP);
        assert!(!s.line_relayed(1, HOST, 1_000));
        assert!(s.line_relayed(2, HOST, 1_000));
        assert!(s.line_relayed(cap + 1, HOST, 1_000));
    }

    // the wall's count of its shout's words is the walker's own: the write
    // the host's script made for the guest goes to the guest's own game
    #[test]
    fn a_write_of_a_players_own_global_goes_to_the_acting_players_own_game() {
        const COUNT: u32 = 0x7096d;
        let set = row("GlobalVariable", "SetValue");
        let mut s = ScriptCalls::default();
        let acting = Facts { kind: SubjectKind::Unknown, acting: GUEST, acting_other: true, own_global: true, ..hosted(COUNT) };
        let a = accepted(&forwarded(&mut s, set, &[Arg::Number], &acting));
        assert_eq!((a.audience, a.relay_self, a.relay_cls, a.relay_fn, a.seq, a.keep), (Audience::Acting, COUNT, "GlobalVariable", "SetValue", 0, Keep::Nothing));
        assert_eq!(a.relay_args, &[0]);
        // a global that is no player's own is never another game's to write
        assert_eq!(code(&forwarded(&mut s, set, &[Arg::Number], &Facts { own_global: false, ..acting })), Some(Code::Row));
        // nobody else acts: nobody to send it to
        assert_eq!(code(&forwarded(&mut s, set, &[Arg::Number], &Facts { acting_other: false, ..acting })), Some(Code::Owner));
        // the row's own argument
        assert_eq!(code(&forwarded(&mut s, set, &[], &acting)), Some(Code::Args));
        // reported and not forwarded, the write stays its seat's own
        assert_eq!(code(&s.judge(set, &[Arg::Number], &acting, 0)), Some(Code::Row));
    }

    // the channel's OUT half: the host runs the word wall's script for the
    // guest, whose Game.TeachWord (a static on the player) and the wall's
    // image space modifier 0x6a8 go to the guest's own game; a quit never
    #[test]
    fn an_act_on_the_player_goes_to_the_acting_players_own_game() {
        let teach = row("Game", "TeachWord");
        let mut s = ScriptCalls::default();
        let acting = Facts { kind: SubjectKind::Actor, acting: GUEST, acting_other: true, ..hosted(OWN_PLAYER) };
        let shaped = match s.shape_forward(teach, &[Arg::Object(0x13e22)], HOST, OWN_PLAYER, 0) {
            Ok(shaped) => shaped,
            Err(r) => panic!("{r:?}"),
        };
        let a = accepted(&s.owner(shaped, &acting));
        assert_eq!((a.audience, a.relay_self, a.relay_cls, a.relay_fn, a.seq), (Audience::Acting, 0, "Game", "TeachWord", 0));
        // nobody else acting: nobody to send it to
        let shaped = match s.shape_forward(teach, &[Arg::Object(0x13e22)], HOST, OWN_PLAYER, 0) {
            Ok(shaped) => shaped,
            Err(r) => panic!("{r:?}"),
        };
        assert_eq!(code(&s.owner(shaped, &Facts { acting_other: false, ..acting })), Some(Code::Owner));
        // a method on a form: the form is the relay's self
        let imod = row("ImageSpaceModifier", "Apply");
        let shaped = match s.shape_forward(imod, &[Arg::Number], HOST, 0x6a8, 0) {
            Ok(shaped) => shaped,
            Err(r) => panic!("{r:?}"),
        };
        let a = accepted(&s.owner(shaped, &Facts { kind: SubjectKind::Record, ..acting }));
        assert_eq!((a.audience, a.relay_self), (Audience::Acting, 0x6a8));
        // a method on the player: the acting player's actor, which its own
        // game names 0x14
        let shaped = match s.shape_forward(row("Actor", "SetPlayerResistingArrest"), &[], HOST, OWN_PLAYER, 0) {
            Ok(shaped) => shaped,
            Err(r) => panic!("{r:?}"),
        };
        let a = accepted(&s.owner(shaped, &acting));
        assert_eq!((a.audience, a.relay_self), (Audience::Acting, GUEST));
        // a quit is never sent
        assert_eq!(refused_by(s.shape_forward(row("Debug", "QuitGame"), &[], HOST, OWN_PLAYER, 0)), Some(Code::Row));
    }

    // a vein's script the host runs for the guest gives the player ore
    // (OreIron 0x71cf3) and a roll of a leveled list (lItemGems10 0x10e992):
    // each AddItem on the player goes to the guest's own game as the same
    // native on that game's own player, so one game rolls the list, once. A
    // static on the player goes the same way; the same row on a chest keeps
    // its refusal
    #[test]
    fn an_item_a_script_gives_the_acting_player_goes_to_that_players_own_game() {
        let add = row("ObjectReference", "AddItem");
        let mut s = ScriptCalls::default();
        let acting = Facts { kind: SubjectKind::Actor, acting: GUEST, acting_other: true, ..hosted(OWN_PLAYER) };
        for item in [0x71cf3, 0x0010_e992] {
            let Ok(shaped) = s.shape_forward(add, &[Arg::Object(item), Arg::Number, Arg::Bool], HOST, OWN_PLAYER, 0) else { panic!("the forward was refused") };
            let a = accepted(&s.owner(shaped, &acting));
            assert_eq!((a.audience, a.relay_self, a.relay_cls, a.relay_fn, a.seq), (Audience::Acting, GUEST, "ObjectReference", "AddItem", 0));
            assert_eq!(a.relay_args, &[0, 1, 2]);
        }
        // nobody else acting: nobody to send it to
        let Ok(shaped) = s.shape_forward(add, &[Arg::Object(0x71cf3), Arg::Number, Arg::Bool], HOST, OWN_PLAYER, 0) else { panic!("the forward was refused") };
        assert_eq!(code(&s.owner(shaped, &Facts { acting_other: false, ..acting })), Some(Code::Owner));
        // a static on the player (Debug.SendAnimationEvent's reference): its
        // first argument is the reporter's id of the figure, its self the player
        let Ok(shaped) = s.shape_forward(row("Debug", "SendAnimationEvent"), &[Arg::Object(u64::from(GUEST)), Arg::String], HOST, OWN_PLAYER, 0) else { panic!("the forward was refused") };
        let a = accepted(&s.owner(shaped, &acting));
        assert_eq!((a.audience, a.relay_self, a.relay_fn), (Audience::Acting, 0, "SendAnimationEvent"));
        // the same latent row on a chest another seat owns is no act
        assert_eq!(refused_by(s.shape_forward(add, &[Arg::Object(0x71cf3), Arg::Number, Arg::Bool], HOST, 0x0010_d4c1, 0)), Some(Code::Row));
    }

    // a message a script the host runs for the guest shows (MESG 0xe2bc9, its
    // nine numbers) goes to the guest's own game, the message its self
    #[test]
    fn a_message_shown_for_the_acting_player_goes_to_that_players_own_game() {
        let show = row("Message", "Show");
        let mut s = ScriptCalls::default();
        let acting = Facts { kind: SubjectKind::Record, acting: GUEST, acting_other: true, ..hosted(0xe2bc9) };
        let Ok(shaped) = s.shape_forward(show, &[Arg::Number; 9], HOST, 0xe2bc9, 0) else { panic!("the forward was refused") };
        let a = accepted(&s.owner(shaped, &acting));
        assert_eq!((a.audience, a.relay_self, a.relay_cls, a.relay_fn, a.seq), (Audience::Acting, 0xe2bc9, "Message", "Show", 0));
    }

    // what a scene's own fragment puts on one player's screen: a rumble, the
    // image space's four and its removal, a fade, the player's controls and
    // its AI drive, the camera's two, the message boxes and the notification
    const SCREEN: [(&str, &str); 16] = [
        ("Game", "shakeController"),
        ("Game", "FadeOutGame"),
        ("Game", "DisablePlayerControls"),
        ("Game", "EnablePlayerControls"),
        ("Game", "SetPlayerAIDriven"),
        ("Game", "ForceFirstPerson"),
        ("Game", "ForceThirdPerson"),
        ("ImageSpaceModifier", "Apply"),
        ("ImageSpaceModifier", "ApplyCrossFade"),
        ("ImageSpaceModifier", "RemoveCrossFade"),
        ("ImageSpaceModifier", "PopTo"),
        ("ImageSpaceModifier", "Remove"),
        ("Message", "Show"),
        ("Message", "ShowAsHelpMessage"),
        ("Debug", "MessageBox"),
        ("Debug", "Notification"),
    ];

    // ADR-063: a scene runs on one game, its owner's, and what its fragment
    // renders on that game's player's screen is put on the screen of every
    // player in its place. The table marks those rows by their look column
    // (Look::Place), and no row that changes a player's record, the world's
    // or a menu's state carries it: an achievement, a stat, a word, an item,
    // a perk, a move, a crime's gold, the race menu, chargen, fast travel
    #[test]
    fn the_rows_that_render_on_one_players_screen_cross_with_their_place_and_no_record_row_does() {
        let look = |cls: &str, func: &str| row(cls, func).map(|r| r.look);
        for (cls, func) in SCREEN {
            assert_eq!(look(cls, func), Some(Look::Place), "{cls}.{func}");
        }
        for (cls, func) in [
            ("Game", "AddAchievement"),
            ("Game", "IncrementStat"),
            ("Game", "TeachWord"),
            ("ObjectReference", "AddItem"),
            ("Actor", "AddPerk"),
            ("ObjectReference", "MoveTo"),
            ("Faction", "SetCrimeGold"),
            ("Game", "ShowRaceMenu"),
            ("Game", "SetInChargen"),
            ("Game", "EnableFastTravel"),
        ] {
            assert!(look(cls, func).is_some_and(|l| l != Look::Place), "{cls}.{func}");
        }
        assert_eq!(TABLE.iter().filter(|r| r.look == Look::Place).count(), SCREEN.len());
        // every one stays staged, counted on its seat; none is a firing's look
        assert!(TABLE.iter().filter(|r| r.look == Look::Place).all(|r| r.staged));
    }

    // a call that names its place, shaped and judged as the core does
    fn placing(s: &mut ScriptCalls, row: Option<&Row>, args: &[Arg], facts: &Facts) -> Verdict {
        match s.shape_place(row, args, facts.sender, facts.self_id, 0) {
            Ok(shaped) => s.owner(shaped, facts),
            Err(r) => Verdict::Refuse(r),
        }
    }

    // MQ204's Greybeards' introduction (SCEN 0xb3a40,
    // MQ204GreybeardsIntroScene) runs on the game of the host of High
    // Hrothgar (CELL 0x87764), whose Fragment_0 rumbles its player's
    // controller: the call names the cell as its place and goes to every
    // other game that has the cell loaded, as the same native on each game's
    // own player. The wall's fade (IMAD 0x4e77b) is a method on a form, its
    // relay's self
    #[test]
    fn a_scenes_screen_call_goes_to_the_games_in_its_place_from_the_places_host() {
        const SCENE: u32 = 0xb3a40;
        const HROTHGAR: u32 = 0x87764;
        const FADE: u32 = 0x4e77b;
        let scene = Origin { kind: 3, form: SCENE, n: 0 };
        let placed = |sender: u32| Facts { sender, kind: SubjectKind::Unknown, cell: HROTHGAR, origin: scene, ..hosted(OWN_PLAYER) };
        let shake = row("Game", "shakeController");
        let mut s = ScriptCalls::default();
        let a = accepted(&placing(&mut s, shake, &[Arg::Number; 3], &placed(HOST)));
        assert_eq!((a.subject, a.relay_self, a.relay_cls, a.relay_fn, a.relay_args), (OWN_PLAYER, 0, "Game", "shakeController", &[0u8, 1, 2][..]));
        assert_eq!((a.audience, a.seq, a.keep, a.look, a.figure_args), (Audience::Place, 0, Keep::Nothing, false, false));
        let a = accepted(&placing(&mut s, row("ImageSpaceModifier", "Apply"), &[Arg::Number], &Facts { self_id: FADE, ..placed(HOST) }));
        assert_eq!((a.audience, a.subject, a.relay_self, a.relay_fn), (Audience::Place, FADE, FADE, "Apply"));
        // a message box shows on each game; its nine numbers go with it
        let a = accepted(&placing(&mut s, row("Message", "Show"), &[Arg::Number; 9], &Facts { self_id: 0xe2bc9, ..placed(HOST) }));
        assert_eq!((a.audience, a.relay_self, a.relay_args.len()), (Audience::Place, 0xe2bc9, 9));
        // the place is its host's word at the epoch (R1): another game's,
        // an older grant's, a cell nobody hosts or the server cannot name
        let refused = |s: &mut ScriptCalls, facts: &Facts| code(&placing(s, shake, &[Arg::Number; 3], facts));
        assert_eq!(refused(&mut s, &placed(GUEST)), Some(Code::Owner));
        assert_eq!(refused(&mut s, &Facts { epoch: 2, ..placed(HOST) }), Some(Code::Owner));
        assert_eq!(refused(&mut s, &Facts { owner: 0, owner_epoch: 0, ..placed(HOST) }), Some(Code::Owner));
        assert_eq!(refused(&mut s, &Facts { cell: 0, ..placed(HOST) }), Some(Code::Owner));
        // a cause that is no scene's own fragment: a topic line's (its
        // talker's act), a package's, an event's, a stage's, none
        for origin in [
            Origin { kind: 2, form: 0xc4368, n: 0 },
            Origin { kind: 4, form: 0x65c92, n: 0 },
            Origin { kind: 5, form: 0xb649d, n: 0 },
            Origin { kind: 1, form: 0x2d515, n: 29 },
            Origin::default(),
        ] {
            assert_eq!(refused(&mut s, &Facts { origin, ..placed(HOST) }), Some(Code::Owner), "{origin:?}");
        }
        // a row that changes a record or opens a menu never takes a place:
        // refused at its shape, before any owner is asked
        for (cls, func, args) in [
            ("Game", "AddAchievement", vec![Arg::Number]),
            ("Game", "IncrementStat", vec![Arg::String, Arg::Number]),
            ("Game", "ShowRaceMenu", vec![]),
            ("ObjectReference", "AddItem", vec![Arg::Object(0xf), Arg::Number, Arg::Bool]),
        ] {
            assert_eq!(code(&placing(&mut s, row(cls, func), &args, &placed(HOST))), Some(Code::Row), "{cls}.{func}");
        }
        // a place carries no sequence of its own subject's
        assert_eq!(s.seq_of(OWN_PLAYER), 0);
    }

    // an act whose cause is a quest stage every seat ran is the acting
    // player's own game's already; one from a stage only the reporter ran
    // goes there
    #[test]
    fn an_act_from_a_stage_every_seat_ran_is_folded() {
        let teach = row("Game", "TeachWord");
        let mut s = ScriptCalls::default();
        let stage = Origin { kind: 1, form: 0x39645, n: 10 };
        let acting = Facts { kind: SubjectKind::Actor, acting: GUEST, acting_other: true, origin: stage, ..hosted(OWN_PLAYER) };
        for (relayed, delivered) in [(true, false), (false, true)] {
            let shaped = match s.shape_forward(teach, &[Arg::Object(0x13e22)], HOST, OWN_PLAYER, 0) {
                Ok(shaped) => shaped,
                Err(r) => panic!("{r:?}"),
            };
            let verdict = s.owner(shaped, &Facts { origin_relayed: relayed, ..acting });
            assert_eq!(matches!(verdict, Verdict::Accept(_)), delivered, "relayed {relayed}");
            assert_eq!(matches!(verdict, Verdict::Folded { .. }), !delivered, "relayed {relayed}");
        }
    }

    #[test]
    fn a_latent_row_is_relayed_as_its_twin() {
        // PlayAnimationAndWait("Trigger02", "Turned02") as PlayAnimation
        // with "Trigger02", the twin's own argument, and then "Turned02", the
        // event the wait ends on, for a receiver that waits for the end
        // itself
        let mut s = ScriptCalls::default();
        let a = accepted(&s.judge(row("ObjectReference", "PlayAnimationAndWait"), &[Arg::String, Arg::String], &hosted(PILLAR), 0));
        assert_eq!((a.relay_cls, a.relay_fn, a.relay_args), ("ObjectReference", "PlayAnimation", &[0u8, 1][..]));
        assert_eq!((a.keep, a.graph_event_arg, a.seq), (Keep::Last, Some(0), 1));
        // the names compare without case, as Papyrus's do
        assert!(matches!(s.judge(row("objectreference", "playanimationandwait"), &[Arg::String, Arg::String], &hosted(PILLAR), 0), Verdict::Accept(_)));
    }

    #[test]
    fn a_static_row_is_relayed_with_no_self_its_target_first() {
        // Debug.SendAnimationEvent(akRef, asEvent): the subject is the target,
        // named again as selfId; the relay is static (self 0), the arguments
        // unchanged, the sequence the target's
        let mut s = ScriptCalls::default();
        let row = row("Debug", "SendAnimationEvent");
        let args = [Arg::Object(u64::from(PILLAR)), Arg::String];
        let a = accepted(&s.judge(row, &args, &hosted(PILLAR), 0));
        assert_eq!((a.subject, a.relay_self, a.seq), (PILLAR, 0, 1));
        assert_eq!((a.relay_cls, a.relay_fn, a.relay_args), ("Debug", "SendAnimationEvent", &[0u8, 1][..]));
        assert_eq!((a.keep, a.graph_event_arg), (Keep::Nothing, Some(1)));
        // one sequence per object across its rows
        assert_eq!(accepted(&s.judge(super::row("ObjectReference", "PlayAnimation"), &[Arg::String], &hosted(PILLAR), 0)).seq, 2);
        // a static call's selfId is its target: 0 or another form is refused
        assert_eq!(code(&s.judge(row, &args, &hosted(0), 0)), Some(Code::Args));
        assert_eq!(code(&s.judge(row, &args, &hosted(0xaa8cc), 0)), Some(Code::Args));
        // the target must be an object the reporter may name
        assert_eq!(code(&s.judge(row, &[Arg::Absent, Arg::String], &hosted(PILLAR), 0)), Some(Code::Args));
        assert_eq!(code(&s.judge(row, &[Arg::Object(0xff00_0002), Arg::String], &hosted(PILLAR), 0)), Some(Code::Args));
    }

    #[test]
    fn a_graph_variable_row_relays_as_itself_and_keeps_its_variable() {
        // still relayed as an action, and kept on its
        // subject with the call's sequence and its value's kind
        let mut s = ScriptCalls::default();
        for (i, (func, value, kind)) in [("SetAnimationVariableBool", Arg::Bool, 5), ("SetAnimationVariableInt", Arg::Number, 3), ("SetAnimationVariableFloat", Arg::Number, 4)].into_iter().enumerate() {
            let a = accepted(&s.judge(row("ObjectReference", func), &[Arg::String, value], &hosted(PILLAR), 0));
            assert_eq!((a.relay_fn, a.relay_args, a.keep, a.graph_event_arg), (func, &[0u8, 1][..], Keep::Variable, None), "{func}");
            assert_eq!((a.variable_kind, a.seq), (Some(kind), u32::try_from(i).unwrap_or(0).saturating_add(1)), "{func}");
        }
        assert_eq!(code(&s.judge(row("ObjectReference", "SetAnimationVariableBool"), &[Arg::String, Arg::Number], &hosted(PILLAR), 0)), Some(Code::Args));
        // every other accepted call keeps no variable
        let a = accepted(&s.judge(row("ObjectReference", "PlayAnimation"), &[Arg::String], &hosted(PILLAR), 0));
        assert_eq!(a.variable_kind, None);
    }

    fn kept(entries: &[(bool, u32)]) -> Vec<KeptVariable> {
        entries.iter().map(|&(same_name, seq)| KeptVariable { same_name, seq }).collect()
    }

    #[test]
    fn a_kept_variable_is_replaced_by_its_own_name_and_the_record_holds_sixteen() {
        // the web's fToggleBlend first, then again at a later sequence
        assert_eq!(variable_slot(&[], 1), VariableSlot::Append);
        assert_eq!(variable_slot(&kept(&[(true, 1)]), 2), VariableSlot::Replace(0));
        // the same call again is the same entry; an earlier one is stale
        assert_eq!(variable_slot(&kept(&[(true, 2)]), 2), VariableSlot::Replace(0));
        assert_eq!(variable_slot(&kept(&[(true, 3)]), 2), VariableSlot::Stale);
        // another name is appended while the record holds fewer than sixteen
        assert_eq!(variable_slot(&kept(&[(false, 1), (true, 2), (false, 3)]), 4), VariableSlot::Replace(1));
        assert_eq!(variable_slot(&kept(&[(false, 1), (false, 2)]), 3), VariableSlot::Append);
        // full, a new name takes the oldest's place, the first of equals
        let full: Vec<(bool, u32)> = (0..16u32).map(|i| (false, 20u32.saturating_sub(i))).collect();
        assert_eq!(variable_slot(&kept(&full), 30), VariableSlot::Replace(15));
        let ties = vec![(false, 7u32); 16];
        assert_eq!(variable_slot(&kept(&ties), 30), VariableSlot::Replace(0));
        // a record past the bound (a hand-edited save) never grows
        let over = vec![(false, 5u32); 17];
        assert_eq!(variable_slot(&kept(&over), 30), VariableSlot::Replace(0));
        assert_eq!(VARIABLES_KEPT, 16);
    }

    // the slot rule's property, in its own module for proptest's prelude
    mod variable_slot_property {
        use super::super::{variable_slot, KeptVariable, VariableSlot, VARIABLES_KEPT};
        use proptest::prelude::*;

        proptest! {
            #[test]
            fn the_slot_rule_never_grows_the_record_past_the_bound_and_keeps_the_newest(
                entries in proptest::collection::vec((any::<bool>(), any::<u32>()), 0..24),
                seq in any::<u32>(),
            ) {
                let record: Vec<KeptVariable> = entries.iter().map(|&(same_name, at)| KeptVariable { same_name, seq: at }).collect();
                let same = record.iter().position(|k| k.same_name);
                match variable_slot(&record, seq) {
                    VariableSlot::Append => {
                        prop_assert!(same.is_none());
                        prop_assert!(record.len() < VARIABLES_KEPT);
                    }
                    VariableSlot::Replace(i) => {
                        prop_assert!(i < record.len());
                        match same {
                            Some(first) => {
                                prop_assert_eq!(i, first);
                                prop_assert!(record.get(i).is_some_and(|k| k.seq <= seq));
                            }
                            None => {
                                prop_assert!(record.len() >= VARIABLES_KEPT);
                                let oldest = record.iter().map(|k| k.seq).min();
                                prop_assert_eq!(record.get(i).map(|k| k.seq), oldest);
                            }
                        }
                    }
                    VariableSlot::Stale => {
                        prop_assert!(same.is_some_and(|first| record.get(first).is_some_and(|k| k.seq > seq)));
                    }
                }
            }
        }
    }

    #[test]
    fn a_pair_that_is_no_relayed_action_row_is_refused_by_its_row() {
        let mut s = ScriptCalls::default();
        let f = hosted(PILLAR);
        assert_eq!(code(&s.judge(row("Debug", "Notification"), &[Arg::String], &f, 0)), Some(Code::Row));
        assert_eq!(code(&s.judge(None, &[], &f, 0)), Some(Code::Row));
        // the flip's rows: state with no record channel and everyone,
        // tallied at rung 2 (Enable is rung 4's record row now)
        assert_eq!(code(&s.judge(row("ObjectReference", "SetOpen"), &[Arg::Bool], &f, 0)), Some(Code::Row));
        assert_eq!(code(&s.judge(row("Quest", "SetCurrentStageID"), &[Arg::Number], &f, 0)), Some(Code::Row));
        assert_eq!(code(&s.judge(row("Game", "GetPlayer"), &[], &f, 0)), Some(Code::Row));
        // an actor's animation is the streams', the player's own among them
        assert_eq!(code(&s.judge(row("ObjectReference", "PlayAnimation"), &[Arg::String], &Facts { kind: SubjectKind::Actor, ..f }, 0)), Some(Code::Row));
        assert_eq!(s.seq_of(PILLAR), 0);
    }

    #[test]
    fn the_arguments_are_the_rows_count_and_kinds() {
        let mut s = ScriptCalls::default();
        let row = row("ObjectReference", "PlayAnimation");
        let f = hosted(PILLAR);
        assert_eq!(code(&s.judge(row, &[], &f, 0)), Some(Code::Args));
        assert_eq!(code(&s.judge(row, &[Arg::String, Arg::String], &f, 0)), Some(Code::Args));
        assert_eq!(code(&s.judge(row, &[Arg::Number], &f, 0)), Some(Code::Args));
        assert_eq!(code(&s.judge(row, &[Arg::Absent], &f, 0)), Some(Code::Args), "an unread string cannot be relayed");
        // a method row's self: never 0, never one the server names
        assert_eq!(code(&s.judge(row, &[Arg::String], &hosted(0), 0)), Some(Code::Args));
        assert_eq!(code(&s.judge(row, &[Arg::String], &hosted(0xff00_0002), 0)), Some(Code::Args));
    }

    #[test]
    fn a_door_or_a_container_is_dropped_quietly_and_takes_no_sequence() {
        let mut s = ScriptCalls::default();
        let f = Facts { kind: SubjectKind::DoorOrContainer, ..hosted(0x371e9) };
        assert_eq!(s.judge(row("ObjectReference", "PlayAnimation"), &[Arg::String], &f, 0), Verdict::Skip);
        assert_eq!(s.seq_of(0x371e9), 0);
    }

    #[test]
    fn only_the_subjects_cell_host_at_its_epoch_is_relayed() {
        let mut s = ScriptCalls::default();
        let row = row("ObjectReference", "PlayAnimation");
        let f = hosted(PILLAR);
        assert_eq!(code(&s.judge(row, &[Arg::String], &Facts { sender: GUEST, ..f }, 0)), Some(Code::Owner));
        assert_eq!(code(&s.judge(row, &[Arg::String], &Facts { owner: 0, ..f }, 0)), Some(Code::Owner));
        assert_eq!(code(&s.judge(row, &[Arg::String], &Facts { cell: 0, owner: 0, ..f }, 0)), Some(Code::Owner));
        assert_eq!(code(&s.judge(row, &[Arg::String], &Facts { kind: SubjectKind::Unknown, ..f }, 0)), Some(Code::Owner));
        // a stale epoch: the cell passed on and came back since the report
        assert_eq!(code(&s.judge(row, &[Arg::String], &Facts { epoch: 2, ..f }, 0)), Some(Code::Owner));
        assert_eq!(code(&s.judge(row, &[Arg::String], &Facts { epoch: 0, ..f }, 0)), Some(Code::Owner));
        assert_eq!(s.seq_of(PILLAR), 0);
        assert!(matches!(s.judge(row, &[Arg::String], &f, 0), Verdict::Accept(_)));
        // the words name the facts
        match s.judge(row, &[Arg::String], &Facts { sender: GUEST, ..f }, 0) {
            Verdict::Refuse(r) => assert_eq!(r.why, "ff000000 hosts cell 371de, not the reporter"),
            other => panic!("a guest's report is refused: {other:?}"),
        }
    }

    // Bleak Falls Sanctum 0x371dd's door FX 0x5256c (base RuinsPuzzleDoorFX
    // 0x52172, an MSTT the loader attached no reference for until physics
    // rung 4), which
    // HallofStoriesKeyholeScript.openDoor plays FXDoorOpen on (rung 2's
    // merged-head review, the hall door's FX): the facts here stand for any
    // placement by its record
    const DOOR_FX: u32 = 0x5256c;
    const SANCTUM: u32 = 0x371dd;

    #[test]
    fn a_placement_the_server_does_not_load_is_judged_by_its_records_cell() {
        let mut s = ScriptCalls::default();
        let row = row("ObjectReference", "PlayAnimation");
        let f = Facts { kind: SubjectKind::Record, cell: SANCTUM, ..hosted(DOOR_FX) };
        let refused = |v: Verdict| match v {
            Verdict::Refuse(r) => (r.code, r.why),
            other => panic!("not refused: {other:?}"),
        };
        // its cell's host at the epoch: relayed as a held world object is
        let a = accepted(&s.judge(row, &[Arg::String], &f, 0));
        assert_eq!((a.subject, a.seq, a.relay_self), (DOOR_FX, 1, DOOR_FX));
        assert_eq!((a.relay_cls, a.relay_fn, a.relay_args), ("ObjectReference", "PlayAnimation", &[0u8][..]));
        assert_eq!((a.audience, a.keep, a.graph_event_arg), (Audience::Listeners, Keep::Last, Some(0)));
        // a reporter that does not host the record's cell at the epoch is
        // refused, the words naming the case
        assert_eq!(refused(s.judge(row, &[Arg::String], &Facts { sender: GUEST, ..f }, 0)), (Code::Owner, format!("ff000000 hosts cell 371dd, not the reporter{BY_RECORD}")));
        assert_eq!(refused(s.judge(row, &[Arg::String], &Facts { owner: 0, ..f }, 0)), (Code::Owner, format!("nobody hosts cell 371dd{BY_RECORD}")));
        assert_eq!(refused(s.judge(row, &[Arg::String], &Facts { epoch: 2, ..f }, 0)), (Code::Owner, format!("cell 371dd stands at epoch 3, the report names 2{BY_RECORD}")));
        assert_eq!(refused(s.judge(row, &[Arg::String], &Facts { cell: 0, owner: 0, ..f }, 0)), (Code::Owner, format!("the subject's cell is unknown to the server{BY_RECORD}")));
        // no placement by a record (another record type, an actor's ACHR, no
        // record): today's refusal, its words unchanged
        assert_eq!(refused(s.judge(row, &[Arg::String], &Facts { kind: SubjectKind::Unknown, ..f }, 0)), (Code::Owner, "the server holds no such reference".to_owned()));
        // no refusal took a sequence, and the object's one sequence runs on
        // across its rows (the static row names it as its target)
        assert_eq!(accepted(&s.judge(row, &[Arg::String], &f, 0)).seq, 2);
        let send = super::row("Debug", "SendAnimationEvent");
        let target = accepted(&s.judge(send, &[Arg::Object(u64::from(DOOR_FX)), Arg::String], &f, 0));
        assert_eq!((target.subject, target.relay_self, target.seq), (DOOR_FX, 0, 3));
        assert_eq!(s.seq_of(DOOR_FX), 3);
    }

    #[test]
    fn a_reporter_sends_thirty_two_at_once_then_eight_a_second() {
        let mut s = ScriptCalls::default();
        let row = row("ObjectReference", "PlayAnimation");
        let f = hosted(PILLAR);
        for _ in 0..BURST {
            assert!(matches!(s.judge(row, &[Arg::String], &f, 1_000), Verdict::Accept(_)));
        }
        assert_eq!(code(&s.judge(row, &[Arg::String], &f, 1_000)), Some(Code::Rate));
        assert_eq!(code(&s.judge(row, &[Arg::String], &f, 1_124)), Some(Code::Rate));
        // one token every 125 ms
        assert!(matches!(s.judge(row, &[Arg::String], &f, 1_125), Verdict::Accept(_)));
        assert_eq!(code(&s.judge(row, &[Arg::String], &f, 1_125)), Some(Code::Rate));
        assert_eq!(s.seq_of(PILLAR), BURST + 1, "a refused call takes no sequence");
        // the budget is the reporter's: another reporter's is full
        assert_eq!(code(&s.judge(row, &[Arg::String], &Facts { sender: GUEST, ..f }, 1_125)), Some(Code::Owner));
        // and a second's rest refills eight
        for _ in 0..PER_SECOND {
            assert!(matches!(s.judge(row, &[Arg::String], &f, 2_125), Verdict::Accept(_)));
        }
        assert_eq!(code(&s.judge(row, &[Arg::String], &f, 2_125)), Some(Code::Rate));
        // a shape refusal spends a token as an accepted call does:
        // a burst of malformed calls leaves
        // none for a well-formed one
        let mut fresh = ScriptCalls::default();
        for _ in 0..BURST {
            assert_eq!(code(&fresh.judge(row, &[], &f, 0)), Some(Code::Args));
        }
        assert_eq!(code(&fresh.judge(row, &[Arg::String], &f, 0)), Some(Code::Rate));
    }

    #[test]
    fn a_shape_refusal_spends_a_token_and_never_reaches_the_owner_step() {
        // the core gathers a subject's
        // facts (for one the server does not hold, a read of its game-file
        // record) only for a call the shape step passed, and every call the
        // shape step sees spends the reporter's token, so a flood of
        // malformed calls is cut off by the rate before the core reads
        // anything
        let mut s = ScriptCalls::default();
        let play = row("ObjectReference", "PlayAnimation");
        // E_SCRIPTCALL_ROW: a pair the table lacks, a state row with no
        // record channel; E_SCRIPTCALL_ARGS: the row's count, a figure the
        // server names
        let malformed: [(Option<&Row>, &[Arg], u32, Code); 4] = [
            (None, &[], PILLAR, Code::Row),
            (row("ObjectReference", "SetOpen"), &[Arg::Bool], PILLAR, Code::Row),
            (play, &[], PILLAR, Code::Args),
            (play, &[Arg::String], 0xff00_0002, Code::Args),
        ];
        // each refused at the shape step, which makes no shaped call for the
        // owner step to judge
        for (n, (r, args, self_id, want)) in (0..BURST).zip(malformed.iter().cycle()) {
            assert_eq!(refused_by(s.shape(*r, args, HOST, *self_id, 0)), Some(*want), "call {n}");
        }
        // the burst is spent: a well-formed call is cut off by the rate, and
        // a malformed one before its row is read
        assert_eq!(refused_by(s.shape(play, &[Arg::String], HOST, PILLAR, 0)), Some(Code::Rate));
        assert_eq!(refused_by(s.shape(None, &[], HOST, PILLAR, 0)), Some(Code::Rate));
        // whatever facts the core would hold, a shape refusal is the verdict:
        // never the owner step's quiet drop of a door, nor its no reference
        let door = Facts { kind: SubjectKind::DoorOrContainer, ..hosted(PILLAR) };
        let unheld = Facts { kind: SubjectKind::Unknown, ..hosted(PILLAR) };
        assert_eq!(code(&s.judge(play, &[Arg::String], &door, 0)), Some(Code::Rate));
        let mut fresh = ScriptCalls::default();
        assert_eq!(code(&fresh.judge(None, &[], &door, 0)), Some(Code::Row));
        assert_eq!(code(&fresh.judge(play, &[], &unheld, 0)), Some(Code::Args));
        assert_eq!(fresh.judge(play, &[Arg::String], &door, 0), Verdict::Skip, "a shaped call reaches the owner step");
        // no refusal took a sequence; the budget is the reporter's (another's
        // is full) and a token comes back in 125 ms
        assert_eq!(s.seq_of(PILLAR), 0);
        assert_eq!(s.shape(play, &[Arg::String], GUEST, PILLAR, 0).map(|shaped| shaped.subject()), Ok(PILLAR));
        assert!(matches!(s.judge(play, &[Arg::String], &hosted(PILLAR), 125), Verdict::Accept(Accept { seq: 1, .. })));
    }

    #[test]
    fn the_owner_step_judges_the_subject_the_shape_step_names() {
        // the subject whose facts the core gathers is the shaped call's: the
        // self of a method row, the target of a static one (named again as
        // selfId), the reporter's own player as 0x14
        let mut s = ScriptCalls::default();
        let play = row("ObjectReference", "PlayAnimation");
        let send = row("Debug", "SendAnimationEvent");
        let subject = |shaped: &Result<Shaped, Refusal>| shaped.as_ref().map(Shaped::subject).map_err(|r| r.code);
        let fx = s.shape(play, &[Arg::String], HOST, DOOR_FX, 0);
        let target = s.shape(send, &[Arg::Object(u64::from(PILLAR)), Arg::String], HOST, PILLAR, 0);
        let own = s.shape(play, &[Arg::String], HOST, 0x14, 0);
        assert_eq!((subject(&fx), subject(&target), subject(&own)), (Ok(DOOR_FX), Ok(PILLAR), Ok(0x14)));
        let (Ok(fx), Ok(target), Ok(own)) = (fx, target, own) else {
            panic!("all three shaped");
        };
        // the owner step over each one's facts: the record's cell, the held
        // pillar's, an actor's (the streams')
        let a = accepted(&s.owner(fx, &Facts { kind: SubjectKind::Record, cell: SANCTUM, ..hosted(DOOR_FX) }));
        assert_eq!((a.subject, a.seq, a.relay_self), (DOOR_FX, 1, DOOR_FX));
        let t = accepted(&s.owner(target, &hosted(PILLAR)));
        assert_eq!((t.subject, t.seq, t.relay_self), (PILLAR, 1, 0));
        assert_eq!(code(&s.owner(own, &Facts { kind: SubjectKind::Actor, ..hosted(0x14) })), Some(Code::Row));
        // the owner step spends no token: the three shapes took three of the
        // burst
        for _ in 3..BURST {
            assert!(s.shape(play, &[Arg::String], HOST, PILLAR, 0).is_ok());
        }
        assert_eq!(refused_by(s.shape(play, &[Arg::String], HOST, PILLAR, 0)), Some(Code::Rate));
    }

    #[test]
    fn a_seed_raises_a_sequence_and_never_lowers_it() {
        // ADR-068 rung 3: the pillar's stored record was taken at
        // sequence 5 before a restart, which started every sequence at 0
        let mut s = ScriptCalls::default();
        let row = row("ObjectReference", "PlayAnimation");
        s.seed(PILLAR, 5);
        assert_eq!(s.seq_of(PILLAR), 5);
        // the next accepted call takes the number after the record's
        assert_eq!(accepted(&s.judge(row, &[Arg::String], &hosted(PILLAR), 0)).seq, 6);
        // a lower or an equal seed changes nothing (a second serve of the
        // same record, an older record)
        s.seed(PILLAR, 3);
        s.seed(PILLAR, 6);
        assert_eq!(s.seq_of(PILLAR), 6);
        // a higher one raises it, and the calls run on from there
        s.seed(PILLAR, 9);
        assert_eq!(s.seq_of(PILLAR), 9);
        assert_eq!(accepted(&s.judge(row, &[Arg::String], &hosted(PILLAR), 0)).seq, 10);
        // a seed of 0 is no record's: nothing changes; and the sequence is
        // per object
        s.seed(0xaa8cc, 0);
        assert_eq!(s.seq_of(0xaa8cc), 0);
        assert_eq!(accepted(&s.judge(row, &[Arg::String], &hosted(0xaa8cc), 0)).seq, 1);
        assert_eq!(s.seq_of(PILLAR), 10);
    }

    #[test]
    fn the_codes_have_their_names() {
        assert_eq!(Code::Row.name(), "E_SCRIPTCALL_ROW");
        assert_eq!(Code::Args.name(), "E_SCRIPTCALL_ARGS");
        assert_eq!(Code::Owner.name(), "E_SCRIPTCALL_OWNER");
        assert_eq!(Code::Rate.name(), "E_SCRIPTCALL_RATE");
        assert_eq!(Code::Far.name(), "E_SCRIPTCALL_FAR");
        assert_eq!(Code::LookRate.name(), "E_SCRIPTCALL_LOOK_RATE");
    }

    #[test]
    fn the_subject_stands_where_the_row_says() {
        let play = row("ObjectReference", "PlayAnimation");
        let send = row("Debug", "SendAnimationEvent");
        assert_eq!(play.and_then(|r| subject_of(r, PILLAR, &[Arg::String])), Some(PILLAR));
        assert_eq!(play.and_then(|r| subject_of(r, 0x14, &[Arg::String])), Some(0x14), "the reporter's own player");
        assert_eq!(play.and_then(|r| subject_of(r, 0, &[Arg::String])), None);
        assert_eq!(send.and_then(|r| subject_of(r, 0, &[Arg::Object(u64::from(PILLAR)), Arg::String])), Some(PILLAR));
        assert_eq!(send.and_then(|r| subject_of(r, 0, &[Arg::Object(0x1_0000_0000), Arg::String])), None);
        assert_eq!(send.and_then(|r| subject_of(r, 0, &[Arg::String, Arg::String])), None);
        // a method whose subject is its first argument (Sound.Play's source),
        // whatever its own self
        let sound = row("Sound", "Play");
        assert_eq!(sound.and_then(|r| subject_of(r, 0x1d492, &[Arg::Object(u64::from(PILLAR))])), Some(PILLAR));
        assert_eq!(sound.and_then(|r| subject_of(r, 0x1d492, &[Arg::Absent])), None);
    }

    #[test]
    fn the_table_is_rung_fives_and_holds_together() {
        // the six action rows, the flip's twenty-four, Game.GetPlayer, the
        // three trap rows, rung 4's seven (the standing's six and
        // ReferenceAlias.Clear), the look channel's Sound.Play and CreateDetectionEvent
        // and rung 5's seven player's own rows (ChangeHeadPart the
        // seventh), then the two scene starts (ADR-073 step 4's
        // S4, the V-scene hook), AddToMap's quest marker (S6) and the
        // Undead FX build's eight look rows of an actor, and the
        // GetItemCount (its acting-inventory hook): "62 of
        // 62 table rows bound". The flip's AddItem and
        // RemoveItem stay in place as the player's own inventory, so nine rows are
        // the player's own, in player_own's order; then the four writes to a
        // form nobody owns (a faction's relation, an actor base's essential
        // flag), appended, ClearDestruction, an owner's write to its
        // reference's destruction, after them, then Reset, an owner's reset of
        // a container, and Game.TeachWord, the player's own word, last
        assert_eq!(live().count(), 70);
        let own: Vec<(&str, &str)> = live().filter(|r| r.keep == Keep::Record(RecordKind::PlayerOwn)).map(|r| (r.cls, r.func)).collect();
        assert_eq!(own, crate::player_own::rows().collect::<Vec<_>>());
        assert_eq!(own.len(), 10);
        assert!(own.iter().all(|(c, f)| crate::player_own::Row::of(c, f).is_some_and(|r| r.class() == *c)));
        assert_eq!((row_index("ObjectReference", "AddItem"), row_index("ObjectReference", "RemoveItem")), (Some(6), Some(7)));
        assert_eq!(row_index("Actor", "SetRace"), Some(43));
        let actions: Vec<&str> = live().filter(|r| r.kind == Kind::Action).map(|r| r.func).collect();
        assert_eq!(actions, ["PlayAnimation", "PlayAnimationAndWait", "SendAnimationEvent", "SetAnimationVariableBool", "SetAnimationVariableInt", "SetAnimationVariableFloat", "Play", "CreateDetectionEvent", "Play", "Stop", "Play", "Stop", "SetEyeTexture", "SetAlpha", "SetCriticalStage", "AttachAshPile"]);
        // the Undead FX build's eight, an actor's looks, its simulator's by the
        // owner step (decision 6's asked owner, actor_look_owner): appended,
        // so every earlier row keeps its place
        let actor_looks: Vec<String> = live().filter(|r| r.actor_look()).map(|r| format!("{}.{}", r.cls, r.func)).collect();
        assert_eq!(
            actor_looks,
            ["EffectShader.Play", "EffectShader.Stop", "VisualEffect.Play", "VisualEffect.Stop", "Actor.SetEyeTexture", "Actor.SetAlpha", "Actor.SetCriticalStage", "Actor.AttachAshPile"]
        );
        assert_eq!(
            (row_index("Actor", "ChangeHeadPart"), row_index("ObjectReference", "AddToMap"), row_index("EffectShader", "Play"), row_index("Actor", "AttachAshPile")),
            (Some(49), Some(52), Some(53), Some(60))
        );
        // the look column: the six action rows also, the two motion rows
        // and the sound alone, every other row never
        let looks = |look: Look| -> Vec<String> { live().filter(|r| r.look == look).map(|r| format!("{}.{}", r.cls, r.func)).collect() };
        assert_eq!(looks(Look::Also), ["ObjectReference.PlayAnimation", "ObjectReference.PlayAnimationAndWait", "Debug.SendAnimationEvent", "ObjectReference.SetAnimationVariableBool", "ObjectReference.SetAnimationVariableInt", "ObjectReference.SetAnimationVariableFloat"]);
        assert_eq!(looks(Look::Only), ["ObjectReference.SetMotionType", "ObjectReference.ApplyHavokImpulse", "Sound.Play", "ObjectReference.CreateDetectionEvent"]);
        assert_eq!(row_index("Sound", "Play"), Some(41));
        assert_eq!(row_index("ObjectReference", "CreateDetectionEvent"), Some(42));
        // one row goes to the cell's host alone: the detection event
        let to_host: Vec<&str> = live().filter(|r| r.audience == Audience::Host).map(|r| r.func).collect();
        assert_eq!(to_host, ["CreateDetectionEvent"]);
        for (i, r) in live().enumerate() {
            let name = format!("{}.{}", r.cls, r.func);
            // one row per pair, names compared without case
            assert_eq!(row_index(r.cls, r.func), Some(i), "{name}");
            assert!(r.params.len() <= EVERY_ARG.len(), "{name}");
            // an action row relays to the subject's listeners, its twin's
            // arguments among the call's; every other row is never relayed
            // every owner on a subject is asked (ADR-073 decision 6), a
            // creation's its creator's, nobody's row nobody's, and the seat's
            // own row (Game.GetPlayer) its player's
            let owner = match r.kind {
                Kind::Everyone => Owner::Nobody,
                Kind::Local => Owner::Player,
                Kind::Create => Owner::Creator,
                Kind::Action | Kind::State if r.keep == Keep::Record(RecordKind::Placement) => Owner::Creator,
                // a static native on no object kept as the player's own
                // record (Game.TeachWord): its act is its player's, no
                // subject to ask of
                Kind::State if r.subject == Subject::Nothing && r.keep == Keep::Record(RecordKind::PlayerOwn) => Owner::Player,
                Kind::Action | Kind::State => Owner::Asked,
            };
            assert_eq!(r.owner, owner, "{name}");
            if r.kind == Kind::Action {
                let audience = r.audience == Audience::Listeners || (r.look == Look::Only && r.audience == Audience::Host);
                assert!(r.relay_target().is_some() && audience, "{name}");
                assert!(r.relay_args().iter().all(|&a| usize::from(a) < r.params.len()), "{name}");
                if r.actor_look() {
                    assert!(matches!(r.subject, Subject::SelfRef | Subject::Arg0Method), "{name}");
                    assert_eq!((r.audience, r.relay, r.look), (Audience::Listeners, Relay::Same, Look::Never), "{name}");
                    assert!(matches!(r.keep, Keep::Nothing | Keep::Look(_)), "{name}");
                }
            } else if r.keep == Keep::Evidence {
                // a row kept as evidence is an actor's state row, its
                // simulator's, heard by nobody, its subject its self and its
                // first parameter the object the evidence names
                assert_eq!((r.kind, r.subject, r.audience, r.relay), (Kind::State, Subject::SelfRef, Audience::Nobody, Relay::Never), "{name}");
                assert_eq!(r.params.first(), Some(&Param::Object), "{name}");
            } else if r.keep == Keep::Record(RecordKind::Marker) {
                // a quest's map marker (S6) is an everyone row on its
                // self, every player shown the quest its audience, never
                // relayed as an action (the core relays the record's own
                // AddToMap), one Bool its travel flag
                assert_eq!((r.kind, r.subject, r.audience, r.relay), (Kind::Everyone, Subject::SelfRef, Audience::Everyone, Relay::Never), "{name}");
                assert_eq!(r.params, &[Param::Bool], "{name}");
            } else if r.keep == Keep::Record(RecordKind::WorldForm) {
                // a write to a form nobody owns is an everyone row on its
                // self, the faction or the actor base, never relayed as an
                // action (the core relays the record's own write)
                assert_eq!((r.kind, r.subject, r.owner, r.audience, r.relay), (Kind::Everyone, Subject::SelfRef, Owner::Nobody, Audience::Everyone, Relay::Never), "{name}");
            } else if let Keep::Record(kind) = r.keep {
                // a row kept as its subject's record is a state row on its
                // self, heard by nobody as an action, never relayed; whose
                // record it is the owner step asks (record_owner: the cell's
                // host for the ref state, the simulator for the standing, the
                // reporter's own player for a player's own)
                // (a player's own static native on no object, Game.TeachWord,
                // is its player's with no self: the subject Nothing)
                let subject = if kind == RecordKind::PlayerOwn && r.subject == Subject::Nothing { Subject::Nothing } else { Subject::SelfRef };
                assert_eq!((r.kind, r.subject, r.audience, r.relay), (Kind::State, subject, Audience::Nobody, Relay::Never), "{name}");
                assert!(
                    matches!(kind, RecordKind::RefState | RecordKind::Standing | RecordKind::Placement | RecordKind::PlayerOwn | RecordKind::AiVariables | RecordKind::Destruction | RecordKind::Reset),
                    "{name}"
                );
            } else {
                assert_eq!((r.relay, r.keep), (Relay::Never, Keep::Nothing), "{name}");
            }
            // a static native's subject is its first argument, an object, and
            // so is a method's whose self is another form (Sound.Play's source)
            if matches!(r.subject, Subject::Arg0 | Subject::Arg0Method) {
                assert_eq!(r.params.first(), Some(&Param::Object), "{name}");
            }
            // a look-only row is on a world object's own call: an action row's
            // shape or a trap row's state, never kept
            if r.look == Look::Only {
                assert_eq!(r.keep, Keep::Nothing, "{name}");
            }
            // a kept row keeps a graph event
            if r.keep == Keep::Last {
                assert!(r.graph_event_arg().is_some(), "{name}");
            }
            // a variable row is an action on its self, a name and a value
            if r.keep == Keep::Variable {
                assert_eq!((r.kind, r.subject, r.relay), (Kind::Action, Subject::SelfRef, Relay::Same), "{name}");
                assert_eq!(r.params.first(), Some(&Param::String), "{name}");
                assert!(r.variable_kind().is_some(), "{name}");
            } else {
                assert_eq!(r.variable_kind(), None, "{name}");
            }
        }
        let everyone: Vec<String> = live().filter(|r| r.kind == Kind::Everyone).map(|r| format!("{}.{}", r.cls, r.func)).collect();
        assert_eq!(
            everyone,
            [
                "Quest.SetCurrentStageID",
                "Quest.Start",
                "Quest.Stop",
                "GlobalVariable.SetValue",
                "ReferenceAlias.ForceRefTo",
                "ReferenceAlias.Clear",
                "ObjectReference.AddToMap",
                "Faction.SetAlly",
                "Faction.SetEnemy",
                "Faction.SetReaction",
                "ActorBase.SetEssential"
            ]
        );
        // the flip's nineteen state rows, the traps' three, the standing's six,
        // rung 5's seven player's own, the AI variables' SetActorValue and
        // ClearDestruction, an owner's write to its reference's destruction,
        // Reset, an owner's reset of a container, and Game.TeachWord, the
        // player's own word; the two scene starts are
        // creations, judged as state rows (channel_of)
        assert_eq!(live().filter(|r| r.kind == Kind::State).count(), 39);
        let creations: Vec<String> = live().filter(|r| r.kind == Kind::Create).map(|r| format!("{}.{}", r.cls, r.func)).collect();
        assert_eq!(creations, ["Scene.Start", "Scene.ForceStart"]);
        assert_eq!((row_index("Scene", "Start"), row_index("Scene", "ForceStart")), (Some(50), Some(51)));
        // S6's quest marker is appended after them: every earlier row keeps
        // its place
        assert_eq!(row_index("ObjectReference", "AddToMap"), Some(52));
        assert_eq!(live().filter(|r| r.keep == Keep::Record(RecordKind::Marker)).map(|r| r.func).collect::<Vec<_>>(), ["AddToMap"]);
        // the hooks (ADR-073 step 4's S4): each code's rows, the seam's
        // ten name lists and the V-scene's scene starts as one column, and
        // every code a line under decision 5 naming its verb doc
        let hooked = |hook: Hook| -> Vec<String> { live().filter(|r| r.hook == hook).map(|r| format!("{}.{}", r.cls, r.func)).collect() };
        assert_eq!(hooked(Hook::DeathReport), ["Actor.Kill", "Actor.KillSilent"]);
        assert_eq!(hooked(Hook::TrapDestroyed), ["ObjectReference.SetDestroyed"]);
        assert_eq!(hooked(Hook::TrapMotion), ["ObjectReference.SetMotionType"]);
        assert_eq!(hooked(Hook::TrapImpulse), ["ObjectReference.ApplyHavokImpulse"]);
        assert_eq!(hooked(Hook::AliasFill), ["ReferenceAlias.ForceRefTo", "ReferenceAlias.Clear"]);
        assert_eq!(hooked(Hook::ActingReturn), ["Game.GetPlayer"]);
        assert_eq!(hooked(Hook::ActingInventory), ["ObjectReference.GetItemCount"]);
        assert_eq!(hooked(Hook::QuestStage), ["Quest.SetCurrentStageID"]);
        assert_eq!(hooked(Hook::QuestStart), ["Quest.Start"]);
        assert_eq!(hooked(Hook::QuestStop), ["Quest.Stop"]);
        assert_eq!(hooked(Hook::PlayerGlobal), ["GlobalVariable.SetValue"]);
        assert_eq!(hooked(Hook::EffectHelper), ["ObjectReference.PlaceAtMe"]);
        assert_eq!(hooked(Hook::HelperDelete), ["ObjectReference.Delete"]);
        assert_eq!(hooked(Hook::LeveledLanding), ["ObjectReference.AddItem"]);
        assert_eq!(hooked(Hook::ActingActivation), ["ObjectReference.Activate"]);
        // the look hook rides a staged row, as the push figure's does
        let staged_hooked = |hook: Hook| -> Vec<String> { TABLE.iter().filter(|r| r.hook == hook).map(|r| format!("{}.{}", r.cls, r.func)).collect() };
        assert_eq!(staged_hooked(Hook::ActingLook), ["Actor.HasLOS"]);
        assert_eq!(hooked(Hook::SceneStart), ["Scene.Start", "Scene.ForceStart"]);
        // the two hooks on staged rows, both read by the platform's OnStaged:
        // the acting look and the push figure
        let staged_hooked: Vec<String> = TABLE.iter().filter(|r| r.staged && r.hook != Hook::None).map(|r| format!("{}.{}", r.cls, r.func)).collect();
        assert_eq!(
            staged_hooked,
            ["Actor.HasLOS", "Actor.IsInCombat", "Form.RegisterForAnimationEvent", "Form.UnregisterForAnimationEvent", "GlobalVariable.GetValue", "ObjectReference.PushActorAway"]
        );
        // a global's read is answered where the script runs: the row stays
        // local, never relayed and never forwarded
        let read = row("GlobalVariable", "GetValue");
        assert!(read.is_some_and(|r| r.hook == Hook::ActingGlobal && r.staged && r.kind == Kind::Local));
        assert_eq!(refused_by(ScriptCalls::default().shape_forward(read, &[], 0xff00_0000, 0x7096d, 0)), Some(Code::Row));
        // a figure's combat state is read where the script runs: the row
        // stays local, never relayed and never forwarded
        let combat = row("Actor", "IsInCombat");
        assert!(combat.is_some_and(|r| r.hook == Hook::FigureCombat && r.staged && r.kind == Kind::Local));
        assert_eq!(refused_by(ScriptCalls::default().shape_forward(combat, &[], 0xff00_0000, 0xff00_0001, 0)), Some(Code::Row));
        for (i, hook) in Hook::ALL.iter().enumerate() {
            assert_eq!(usize::from(hook.code()), i, "{hook:?}");
            assert_eq!((hook.name().is_empty(), hook.verb().is_empty(), hook.line().is_empty()), (*hook == Hook::None, *hook == Hook::None, *hook == Hook::None), "{hook:?}");
            assert!(*hook == Hook::None || hook.line().contains("decision 5 ("), "{hook:?}");
            assert!(!hook.line().contains('\u{2014}'), "{hook:?}");
        }
        assert_eq!(row("Game", "GetPlayer").map(|r| r.kind), Some(Kind::Local));
        // the three rows kept as their subject's variable
        let variables: Vec<&str> = live().filter(|r| r.keep == Keep::Variable).map(|r| r.func).collect();
        assert_eq!(variables, ["SetAnimationVariableBool", "SetAnimationVariableInt", "SetAnimationVariableFloat"]);
        // the five rows kept as their actor's look, each kind once; the other
        // three look rows, one-shots, keep nothing
        let looks: Vec<(String, u8)> = TABLE
            .iter()
            .filter_map(|r| match r.keep {
                Keep::Look(k) => Some((format!("{}.{}", r.cls, r.func), k.code())),
                _ => None,
            })
            .collect();
        let named: Vec<(&str, u8)> = looks.iter().map(|(n, c)| (n.as_str(), *c)).collect();
        assert_eq!(named, [("EffectShader.Play", 1), ("EffectShader.Stop", 2), ("VisualEffect.Play", 3), ("VisualEffect.Stop", 4), ("Actor.SetEyeTexture", 5)]);
        for func in ["SetAlpha", "SetCriticalStage", "AttachAshPile"] {
            assert_eq!(row("Actor", func).map(|r| r.keep), Some(Keep::Nothing), "{func}");
        }
        // every code names its kind back, a Stop its Play's, and no other
        // number is a look
        for k in [LookKeep::ShaderPlay, LookKeep::ShaderStop, LookKeep::EffectPlay, LookKeep::EffectStop, LookKeep::Eyes] {
            assert_eq!(LookKeep::of_code(k.code()), Some(k));
            assert!(!k.kept_as().is_stop());
            assert_eq!(k.is_stop(), k.kept_as() != k);
        }
        assert_eq!((LookKeep::of_code(0), LookKeep::of_code(6)), (None, None));
        // one row kept as evidence: a trap's hit on an actor
        let evidence: Vec<String> = live().filter(|r| r.keep == Keep::Evidence).map(|r| format!("{}.{}", r.cls, r.func)).collect();
        assert_eq!(evidence, ["ObjectReference.ProcessTrapHit"]);
        // the thirteen rows kept as their subject's record, by kind
        let records = |kind: RecordKind| -> Vec<&str> { live().filter(|r| r.keep == Keep::Record(kind)).map(|r| r.func).collect() };
        assert_eq!(records(RecordKind::RefState), ["Enable", "EnableNoWait", "Disable", "DisableNoWait", "Delete"]);
        assert_eq!(records(RecordKind::Placement), ["PlaceAtMe", "PlaceActorAtMe"]);
        assert_eq!(records(RecordKind::Standing), ["SetFactionRank", "ModFactionRank", "RemoveFromFaction", "RemoveFromAllFactions", "SetCrimeFaction", "SetRelationshipRank"]);
        assert!(live().filter(|r| matches!(r.keep, Keep::Record(RecordKind::Standing))).all(|r| r.cls == "Actor"));
        // ADR-062's SetAV row as amended: an NPC's AI variables, appended last
        assert_eq!(records(RecordKind::AiVariables), ["SetActorValue"]);
        assert_eq!(row_index("Actor", "SetActorValue"), Some(62));
        assert_eq!(RecordKind::AiVariables.code(), 6);
        // a script's writes to forms nobody owns, appended after it
        assert_eq!(records(RecordKind::WorldForm), ["SetAlly", "SetEnemy", "SetReaction", "SetEssential"]);
        assert_eq!((row_index("Faction", "SetAlly"), row_index("ActorBase", "SetEssential")), (Some(63), Some(66)));
        // an owner's writes to its reference's destruction: SetDestroyed in
        // its old place, ClearDestruction appended
        assert_eq!(records(RecordKind::Destruction), ["SetDestroyed", "ClearDestruction"]);
        assert_eq!(records(RecordKind::Reset), ["Reset"]);
        assert_eq!((row_index("ObjectReference", "SetDestroyed"), row_index("ObjectReference", "ClearDestruction")), (Some(20), Some(67)));
        // rung 4's seven are appended: every earlier row keeps its place
        assert_eq!(row_index("ObjectReference", "ApplyHavokImpulse"), Some(33));
        assert_eq!(row_index("Actor", "SetFactionRank"), Some(34));
        assert_eq!(row_index("ReferenceAlias", "Clear"), Some(40));
        assert_eq!((RecordKind::RefState.code(), RecordKind::Standing.code(), RecordKind::Placement.code()), (1, 2, 3));
        assert_eq!(RecordKind::Marker.code(), 5);
    }

    // ADR-073 step 4's S4: channel_of reads no owner (decision 6, owners
    // asked at the owner step), so an action row whose owner is asked is
    // relayed, and a creation is judged as a state row until decision 13
    #[test]
    fn an_asked_action_row_is_relayed_and_a_creation_is_judged_as_state() {
        let play = row("ObjectReference", "PlayAnimation");
        assert_eq!(play.map(|r| r.owner), Some(Owner::Asked));
        assert!(play.is_some_and(|r| matches!(channel_of(r), Ok(Channel::Relay { .. }))));
        let mut s = ScriptCalls::default();
        assert!(matches!(s.judge(play, &[Arg::String], &hosted(PILLAR), 0), Verdict::Accept(_)));
        // every action row of the table passes channel_of
        assert!(live().filter(|r| r.kind == Kind::Action).all(|r| channel_of(r).is_ok()), "an action row refused by its row");
        // a scene's start: a creation, its starter's, with no record channel
        let start = row("Scene", "Start");
        assert_eq!(start.map(|r| (r.kind, r.owner, r.hook)), Some((Kind::Create, Owner::Creator, Hook::SceneStart)));
        let refused = start.and_then(|r| channel_of(r).err());
        assert_eq!(refused.as_ref().map(|r| r.code), Some(Code::Row));
        assert!(refused.is_some_and(|r| r.why.starts_with("a state row with no record channel")));
        assert_eq!(code(&s.judge(start, &[], &hosted(PILLAR), 0)), Some(Code::Row));
    }

    // step 4's S5: every native of FunctionsDump.txt has a row, and every one
    // PexNatives.txt adds after it, the derived ones staged after the live,
    // each found in O(1) by its pair without case and refused by its row until
    // its batch unstages
    #[test]
    fn every_native_has_a_row_found_by_the_index_and_a_staged_one_is_refused() {
        assert_eq!(TABLE.len(), 1686);
        assert_eq!(TABLE.iter().filter(|r| r.staged).count(), 1616);
        assert_eq!(TABLE.iter().position(|r| r.staged), Some(70));
        assert_eq!(INDEX.len().checked_sub(1), Some(INDEX_MASK));
        assert!(INDEX.len() >= TABLE.len().saturating_mul(2) && INDEX.len().is_power_of_two());
        let mut longest = 0usize;
        for (i, r) in TABLE.iter().enumerate() {
            assert_eq!(row_index(r.cls, r.func), Some(i), "{}.{}", r.cls, r.func);
            assert_eq!(row_index(&r.cls.to_ascii_uppercase(), &r.func.to_ascii_lowercase()), Some(i), "{}.{}", r.cls, r.func);
            // the probe's length from the key's slot to the row's
            let start = index_slot(row_key_hash(r.cls, r.func));
            let at = INDEX.iter().position(|&x| usize::from(x) == i).unwrap_or_else(|| panic!("{}.{} has no slot", r.cls, r.func));
            longest = longest.max(at.wrapping_sub(start) & INDEX_MASK);
        }
        // the longest probe a found pair reads (natives-gen's layout, pinned:
        // a table whose probes grow past it is a hash to look at again)
        assert!(longest <= 16, "longest probe {longest}");
        // a pair no row holds stops at an empty slot
        for (cls, func) in [("ObjectReference", "Unlock"), ("Debug", "Notifications"), ("", ""), ("ObjectReference.", "PlayAnimation")] {
            assert_eq!(row_index(cls, func), None, "{cls}.{func}");
        }
        assert_eq!(INDEX.iter().filter(|&&x| x == NO_ROW).count(), INDEX.len().saturating_sub(TABLE.len()));
        // Game.TeachWord, live: the word a script teaches, the player's own
        // record (wall_word below)
        let teach = row("Game", "TeachWord");
        assert_eq!(teach.map(|r| (r.kind, r.owner, r.staged)), Some((Kind::State, Owner::Player, false)));
        let mut s = ScriptCalls::default();
        assert_eq!(code(&s.judge(row("Actor", "SetGhost"), &[Arg::Bool], &hosted(PILLAR), 0)), Some(Code::Row));
        // a staged action row is never relayed (ObjectReference.PlayGamebryoAnimation)
        let gamebryo = row("ObjectReference", "PlayGamebryoAnimation");
        assert_eq!(gamebryo.map(|r| (r.kind, r.staged)), Some((Kind::Action, true)));
        assert!(gamebryo.is_some_and(|r| channel_of(r).is_err()));
        // an array parameter fits no argument, and its row is never relayed
        let forms = row("FormList", "AddForms");
        assert_eq!(forms.map(|r| (r.params, r.relay)), Some((&[Param::ObjectArray][..], Relay::Never)));
        assert!(TABLE.iter().filter(|r| r.params.iter().any(|p| p.is_array())).all(|r| r.relay == Relay::Never));
        // the live rows' latency is the dump's (the platform's install check
        // holds it against the VM's binding)
        let latent: Vec<String> = live().filter(|r| r.latent).map(|r| format!("{}.{}", r.cls, r.func)).collect();
        assert_eq!(latent.len(), 14, "{latent:?}");
    }

    // Bleak Falls Temple's ambush draugr 0x800a6, which the hanging blades
    // killed on its host after their trigger box 0x86018's notes had lapsed
    // (22:00:54Z: E_DEATH_UNCHECKED), and the middle blade
    // 0x3ac35
    const DRAUGR: u32 = 0x800a6;
    const BLADE: u32 = 0x3ac35;

    // TrapHitBase's `akTarget.ProcessTrapHit(self, damage, ...)` as the
    // boundary reads it: the trap, then the native's ten numbers
    // (FunctionsDump.txt: eight Floats, an Int, a Float)
    fn trap_hit(trap: Arg) -> [Arg; 11] {
        [trap, Arg::Number, Arg::Number, Arg::Number, Arg::Number, Arg::Number, Arg::Number, Arg::Number, Arg::Number, Arg::Number, Arg::Number]
    }

    // the draugr in the temple, simulated by the host (its cell's), the
    // reporter
    fn simulated(self_id: u32) -> Facts {
        Facts { sender: HOST, self_id, epoch: 3, kind: SubjectKind::Actor, cell: TEMPLE, owner: HOST, owner_epoch: 0, host: HOST, host_epoch: 3, loader: false, nearest: None, subject_size: 0.0, dead: false, died_ago_ms: None, reanimate_caster: 0, marker: false, cause: Cause::None, cause_live: false, acting: 0, acting_other: false, origin: Origin::default(), args_digest: 0, origin_relayed: false, acting_use: false, pressed_ago_ms: None, world_form: false, own_global: false, player_relation: false, holder: 0, prisoner: false }
    }

    #[test]
    fn a_trap_hit_is_kept_as_its_actors_evidence_from_its_simulator_alone() {
        let mut s = ScriptCalls::default();
        let row = row("ObjectReference", "ProcessTrapHit");
        let blade = trap_hit(Arg::Object(u64::from(BLADE)));
        // its simulator's report: kept, relayed to nobody, no sequence taken
        assert_eq!(s.judge(row, &blade, &simulated(DRAUGR), 0), Verdict::Kept { subject: DRAUGR });
        assert_eq!(s.seq_of(DRAUGR), 0);
        // an actor's owner is its simulator: the epoch is not read
        assert_eq!(s.judge(row, &blade, &Facts { epoch: 0, ..simulated(DRAUGR) }, 0), Verdict::Kept { subject: DRAUGR });
        // a None trap fits the row's object parameter (a value is never judged)
        assert_eq!(s.judge(row, &trap_hit(Arg::Absent), &simulated(DRAUGR), 0), Verdict::Kept { subject: DRAUGR });
        let refused = |v: Verdict| match v {
            Verdict::Refuse(r) => (r.code, r.why),
            other => panic!("not refused: {other:?}"),
        };
        // a guest's report: another seat simulates the actor
        assert_eq!(refused(s.judge(row, &blade, &Facts { sender: GUEST, ..simulated(DRAUGR) }, 0)), (Code::Owner, "ff000000 simulates 800a6, not the reporter".to_owned()));
        // nobody simulates it
        assert_eq!(refused(s.judge(row, &blade, &Facts { owner: 0, ..simulated(DRAUGR) }, 0)), (Code::Owner, "nobody simulates 800a6".to_owned()));
        // the reporter's own player: a player's trap hit is its own seat's
        assert_eq!(code(&s.judge(row, &blade, &simulated(0x14), 0)), Some(Code::Row));
        // no actor: a world object, a placement by its record, a door; and
        // nothing the server holds
        for kind in [SubjectKind::WorldObject, SubjectKind::Record, SubjectKind::DoorOrContainer] {
            assert_eq!(code(&s.judge(row, &blade, &Facts { kind, ..simulated(PILLAR) }, 0)), Some(Code::Row), "{kind:?}");
        }
        assert_eq!(code(&s.judge(row, &blade, &Facts { kind: SubjectKind::Unknown, ..simulated(DRAUGR) }, 0)), Some(Code::Owner));
        // the row's count and kinds: ten arguments, a string for the trap
        let ten: Vec<Arg> = blade.iter().copied().take(10).collect();
        assert_eq!(code(&s.judge(row, &ten, &simulated(DRAUGR), 0)), Some(Code::Args));
        let mut texted = blade.to_vec();
        if let Some(first) = texted.first_mut() {
            *first = Arg::String;
        }
        assert_eq!(code(&s.judge(row, &texted, &simulated(DRAUGR), 0)), Some(Code::Args));
        // a figure the server names is no subject a reporter may name
        assert_eq!(code(&s.judge(row, &blade, &simulated(0xff00_0002), 0)), Some(Code::Args));
        assert_eq!(s.seq_of(DRAUGR), 0, "nothing kept took a sequence");
    }

    #[test]
    fn a_trap_hit_spends_the_reporters_budget_as_any_call_does() {
        // the shape step's token comes first for an evidence row too, so the
        // hits are rate-limited with the reporter's every other call
        let mut s = ScriptCalls::default();
        let hit = row("ObjectReference", "ProcessTrapHit");
        let blade = trap_hit(Arg::Object(u64::from(BLADE)));
        for _ in 0..BURST {
            assert_eq!(s.judge(hit, &blade, &simulated(DRAUGR), 1_000), Verdict::Kept { subject: DRAUGR });
        }
        assert_eq!(code(&s.judge(hit, &blade, &simulated(DRAUGR), 1_000)), Some(Code::Rate));
        // the spent budget is the reporter's whole: its animation waits too
        assert_eq!(code(&s.judge(row("ObjectReference", "PlayAnimation"), &[Arg::String], &hosted(PILLAR), 1_000)), Some(Code::Rate));
        // a token every 125 ms
        assert_eq!(s.judge(hit, &blade, &simulated(DRAUGR), 1_125), Verdict::Kept { subject: DRAUGR });
    }

    // the Undead FX build:
    // vanilla's ShockDisintegrate01FXS 0xd22fb, TurnToAsh's shader, and
    // Undead FX's US_Disintegrate_full_flat 0x50cba at UndeadFX.esp's
    // runtime index 0x2b; RFCT 0x107d9b DA10ReanimateTargetFX; Riverwood's
    // Hilde 0x35534, the thrall, beside the temple's draugr
    const DISINTEGRATE: u32 = 0xd22fb;
    const DECAY_FULL: u32 = 0x2b05_0cba;
    const REANIMATE_FX: u32 = 0x10_7d9b;
    const THRALL: u32 = 0x35534;

    // an effect form's call on an actor: the form the message's self
    fn played_on(form: u32, actor: u32) -> Facts {
        Facts { self_id: form, ..simulated(actor) }
    }

    #[test]
    fn an_actors_look_is_its_simulators_relayed_on_its_selfs_sequence() {
        let mut s = ScriptCalls::default();
        let play = row("EffectShader", "Play");
        let on = |actor: u32| [Arg::Object(u64::from(actor)), Arg::Number];
        // TurnToAsh's ShockDisintegrate01FXS.Play(Victim, 4.0) from the
        // simulator: relayed on the shader to the actor's listeners, every
        // argument, the shader's sequence, kept as the actor's look,
        // no firing's look
        let a = accepted(&s.judge(play, &on(DRAUGR), &played_on(DISINTEGRATE, DRAUGR), 0));
        assert_eq!((a.subject, a.relay_self, a.seq), (DRAUGR, DISINTEGRATE, 1));
        assert_eq!((a.relay_cls, a.relay_fn, a.relay_args), ("EffectShader", "Play", &[0u8, 1][..]));
        assert_eq!((a.audience, a.keep, a.graph_event_arg, a.variable_kind, a.look, a.figure_args), (Audience::Listeners, Keep::Look(LookKeep::ShaderPlay), None, None, false, false));
        // the same shader on another actor runs on the shader's sequence, so
        // a receiver keyed by the relay's self drops neither as stale
        assert_eq!(accepted(&s.judge(play, &on(THRALL), &played_on(DISINTEGRATE, THRALL), 0)).seq, 2);
        assert_eq!((s.seq_of(DISINTEGRATE), s.seq_of(DRAUGR), s.seq_of(THRALL)), (2, 0, 0));
        // another form starts its own
        let decay = accepted(&s.judge(play, &on(THRALL), &played_on(DECAY_FULL, THRALL), 0));
        assert_eq!((decay.relay_self, decay.seq), (DECAY_FULL, 1));
        let stop = accepted(&s.judge(row("EffectShader", "Stop"), &[Arg::Object(u64::from(THRALL))], &played_on(DECAY_FULL, THRALL), 0));
        assert_eq!((stop.relay_fn, stop.relay_self, stop.seq, stop.relay_args, stop.keep), ("Stop", DECAY_FULL, 2, &[0u8][..], Keep::Look(LookKeep::ShaderStop)));
        // a visual effect's three arguments, its facing object None
        let fx = accepted(&s.judge(row("VisualEffect", "Play"), &[Arg::Object(u64::from(THRALL)), Arg::Number, Arg::Absent], &played_on(REANIMATE_FX, THRALL), 0));
        assert_eq!((fx.relay_cls, fx.relay_self, fx.seq, fx.relay_args), ("VisualEffect", REANIMATE_FX, 1, &[0u8, 1, 2][..]));
        // a row on the actor's self takes the actor's own sequence: the
        // rest of TurnToAsh, the ash pile its engine's default (None)
        let stage = accepted(&s.judge(row("Actor", "SetCriticalStage"), &[Arg::Number], &simulated(DRAUGR), 0));
        assert_eq!((stage.subject, stage.relay_self, stage.seq, stage.relay_fn), (DRAUGR, DRAUGR, 1, "SetCriticalStage"));
        let pile = accepted(&s.judge(row("Actor", "AttachAshPile"), &[Arg::Absent], &simulated(DRAUGR), 0));
        assert_eq!((pile.relay_self, pile.seq, pile.keep), (DRAUGR, 2, Keep::Nothing));
        let alpha = accepted(&s.judge(row("Actor", "SetAlpha"), &[Arg::Number, Arg::Bool], &simulated(DRAUGR), 0));
        assert_eq!((alpha.relay_self, alpha.seq, alpha.relay_args), (DRAUGR, 3, &[0u8, 1][..]));
        let eyes = accepted(&s.judge(row("Actor", "SetEyeTexture"), &[Arg::Object(0x2b01_264b)], &simulated(THRALL), 0));
        assert_eq!((eyes.relay_self, eyes.seq, eyes.keep), (THRALL, 1, Keep::Look(LookKeep::Eyes)));
        // an actor's owner is its simulator: the epoch is not read
        assert!(matches!(s.judge(play, &on(DRAUGR), &Facts { epoch: 0, ..played_on(DISINTEGRATE, DRAUGR) }, 0), Verdict::Accept(_)));
    }

    #[test]
    fn an_actors_look_from_any_other_seat_or_on_anything_else_is_refused() {
        let mut s = ScriptCalls::default();
        let play = row("EffectShader", "Play");
        let alpha = row("Actor", "SetAlpha");
        let on = |actor: u32| [Arg::Object(u64::from(actor)), Arg::Number];
        let refused = |v: Verdict| match v {
            Verdict::Refuse(r) => (r.code, r.why),
            other => panic!("not refused: {other:?}"),
        };
        // another seat simulates the actor, or nobody does: its owner's
        // refusal, the words the evidence row's
        assert_eq!(refused(s.judge(play, &on(DRAUGR), &Facts { sender: GUEST, ..played_on(DISINTEGRATE, DRAUGR) }, 0)), (Code::Owner, "ff000000 simulates 800a6, not the reporter".to_owned()));
        assert_eq!(refused(s.judge(alpha, &[Arg::Number, Arg::Bool], &Facts { owner: 0, ..simulated(DRAUGR) }, 0)), (Code::Owner, "nobody simulates 800a6".to_owned()));
        assert_eq!(refused(s.judge(alpha, &[Arg::Number, Arg::Bool], &Facts { kind: SubjectKind::Unknown, ..simulated(DRAUGR) }, 0)), (Code::Owner, "the server holds no such reference".to_owned()));
        // the reporter's own player, by its self or as the effect's subject
        let own = (Code::Row, "the reporter's own player: a player's own looks stay on its seat (the row is local for a player)".to_owned());
        assert_eq!(refused(s.judge(alpha, &[Arg::Number, Arg::Bool], &simulated(0x14), 0)), own.clone());
        assert_eq!(refused(s.judge(play, &on(0x14), &played_on(DISINTEGRATE, 0x14), 0)), own);
        // no actor: a world object, a placement by its record, a door or a
        // container, refused by the row and never dropped as a door's open is
        for kind in [SubjectKind::WorldObject, SubjectKind::Record, SubjectKind::DoorOrContainer] {
            assert_eq!(refused(s.judge(play, &on(PILLAR), &Facts { kind, ..played_on(DISINTEGRATE, PILLAR) }, 0)), (Code::Row, "the subject is no actor: the row is an actor's look, its simulator's".to_owned()), "{kind:?}");
        }
        // the shape: the method's self is a form the reporter may name and
        // never its own player; a row on the actor's self names its subject
        // by that self, whose facts the core then gathers
        assert_eq!(code(&s.judge(play, &on(DRAUGR), &played_on(0x14, DRAUGR), 0)), Some(Code::Args));
        assert_eq!(code(&s.judge(play, &on(DRAUGR), &played_on(0, DRAUGR), 0)), Some(Code::Args));
        assert_eq!(s.shape(alpha, &[Arg::Number, Arg::Bool], HOST, DRAUGR, 0).map(|shaped| shaped.subject()), Ok(DRAUGR));
        // the rows' count and kinds, and a subject the server names
        assert_eq!(code(&s.judge(play, &[Arg::Object(u64::from(DRAUGR))], &played_on(DISINTEGRATE, DRAUGR), 0)), Some(Code::Args));
        assert_eq!(code(&s.judge(play, &[Arg::Number, Arg::Number], &played_on(DISINTEGRATE, DRAUGR), 0)), Some(Code::Args));
        assert_eq!(code(&s.judge(alpha, &[Arg::Bool, Arg::Number], &simulated(DRAUGR), 0)), Some(Code::Args));
        assert_eq!(code(&s.judge(row("VisualEffect", "Play"), &[Arg::Object(u64::from(DRAUGR)), Arg::Number], &played_on(REANIMATE_FX, DRAUGR), 0)), Some(Code::Args));
        assert_eq!(code(&s.judge(play, &on(0xff00_0002), &played_on(DISINTEGRATE, 0xff00_0002), 0)), Some(Code::Args));
        assert_eq!((s.seq_of(DISINTEGRATE), s.seq_of(DRAUGR), s.seq_of(0x14)), (0, 0, 0), "no refusal took a sequence");
        // an animation row on an actor is still the streams'
        assert_eq!(code(&s.judge(row("ObjectReference", "PlayAnimation"), &[Arg::String], &simulated(DRAUGR), 0)), Some(Code::Row));
    }

    #[test]
    fn a_dead_thralls_ash_is_its_reanimate_casters_for_the_window() {
        // TurnToAsh on the caster's engine once ADR-060 ended the command at
        // the death: the cell's host (HOST) simulates the body again, and
        // the reanimate's caster (GUEST) reports the ash's calls, each at its
        // time after the death (the shader's Play at once, AttachAshPile
        // after fDelay's 1.25 s, Stop after fDelayEnd's 1.65 s more)
        let mut s = ScriptCalls::default();
        let pile = row("Actor", "AttachAshPile");
        let stop = row("EffectShader", "Stop");
        let ash = |ago: u64| Facts { sender: GUEST, dead: true, died_ago_ms: Some(ago), reanimate_caster: GUEST, ..simulated(THRALL) };
        let play = accepted(&s.judge(row("EffectShader", "Play"), &[Arg::Object(u64::from(THRALL)), Arg::Number], &Facts { self_id: DISINTEGRATE, ..ash(0) }, 0));
        assert_eq!((play.subject, play.relay_self, play.seq), (THRALL, DISINTEGRATE, 1));
        let a = accepted(&s.judge(pile, &[Arg::Absent], &ash(1_250), 0));
        assert_eq!((a.subject, a.relay_self, a.seq, a.relay_fn, a.look), (THRALL, THRALL, 1, "AttachAshPile", false));
        let off = accepted(&s.judge(stop, &[Arg::Object(u64::from(THRALL))], &Facts { self_id: DISINTEGRATE, ..ash(2_900) }, 0));
        assert_eq!((off.relay_self, off.seq), (DISINTEGRATE, 2));
        // the window's own edge is inside it
        assert_eq!(accepted(&s.judge(row("Actor", "SetCriticalStage"), &[Arg::Number], &ash(ASH_WINDOW_MS), 0)).seq, 2);
        let refused = |v: Verdict| match v {
            Verdict::Refuse(r) => (r.code, r.why),
            other => panic!("not refused: {other:?}"),
        };
        // past the window, or with no death this process recorded: the
        // simulator's refusal, its words saying why
        let past = ASH_WINDOW_MS + 1;
        assert_eq!(
            refused(s.judge(pile, &[Arg::Absent], &ash(past), 0)),
            (Code::Owner, format!("ff000000 simulates 35534, not the reporter (its reanimate's caster, {past} ms after its death, past the ash window's {ASH_WINDOW_MS})"))
        );
        assert_eq!(
            refused(s.judge(pile, &[Arg::Absent], &Facts { died_ago_ms: None, ..ash(0) }, 0)),
            (Code::Owner, "ff000000 simulates 35534, not the reporter (its reanimate's caster, no death of this process recorded)".to_owned())
        );
        // another seat than the caster, a living thrall, no reanimate
        // recorded: the simulator's words alone
        let plain = (Code::Owner, "ff000000 simulates 35534, not the reporter".to_owned());
        assert_eq!(refused(s.judge(pile, &[Arg::Absent], &Facts { reanimate_caster: 0xff00_0002, ..ash(0) }, 0)), plain.clone());
        assert_eq!(refused(s.judge(pile, &[Arg::Absent], &Facts { dead: false, ..ash(0) }, 0)), plain.clone());
        assert_eq!(refused(s.judge(pile, &[Arg::Absent], &Facts { reanimate_caster: 0, ..ash(0) }, 0)), plain);
        // nobody simulating the body leaves the caster's window as it is
        assert!(matches!(s.judge(pile, &[Arg::Absent], &Facts { owner: 0, ..ash(0) }, 0), Verdict::Accept(_)));
        // the row's refusals stand: the reporter's own player, a world
        // object, an animation row on the thrall
        assert_eq!(code(&s.judge(pile, &[Arg::Absent], &Facts { self_id: 0x14, ..ash(0) }, 0)), Some(Code::Row));
        assert_eq!(code(&s.judge(pile, &[Arg::Absent], &Facts { kind: SubjectKind::WorldObject, ..ash(0) }, 0)), Some(Code::Row));
        assert_eq!(code(&s.judge(row("ObjectReference", "PlayAnimation"), &[Arg::String], &ash(0), 0)), Some(Code::Row));
        // the simulator's own report needs no window
        assert!(matches!(s.judge(pile, &[Arg::Absent], &Facts { sender: HOST, ..ash(past) }, 0), Verdict::Accept(_)));
        assert_eq!(s.seq_of(THRALL), 4, "every refusal took no sequence");
    }

    // ADR-068 rung 4 (the state rows): Bleak Falls Temple's cobweb
    // 0x1fc43 a world object its host disables, the Temple's puzzle door
    // 0x371e9 a door, and the Temple's ambush draugr 0x380ba (an ACHR of the
    // NPC_ 0x38922 in 0x371de, initially disabled)
    // an actor the loader never held, placed by its ACHR's cell
    const COBWEB: u32 = 0x1fc43;
    const AMBUSH: u32 = 0x380ba;

    fn recorded(v: &Verdict) -> (u32, u32, RecordKind) {
        match v {
            Verdict::Record { subject, seq, kind } => (*subject, *seq, *kind),
            other => panic!("not recorded: {other:?}"),
        }
    }

    // an actor nobody simulates, its cell's host at epoch 3 the reporter
    fn unsimulated(self_id: u32) -> Facts {
        Facts { sender: HOST, self_id, epoch: 3, kind: SubjectKind::Actor, cell: TEMPLE, owner: 0, owner_epoch: 0, host: HOST, host_epoch: 3, loader: false, nearest: None, subject_size: 0.0, dead: false, died_ago_ms: None, reanimate_caster: 0, marker: false, cause: Cause::None, cause_live: false, acting: 0, acting_other: false, origin: Origin::default(), args_digest: 0, origin_relayed: false, acting_use: false, pressed_ago_ms: None, world_form: false, own_global: false, player_relation: false, holder: 0, prisoner: false }
    }

    #[test]
    fn the_hosts_disable_is_recorded_with_the_objects_next_sequence() {
        let mut s = ScriptCalls::default();
        let disable = row("ObjectReference", "Disable");
        // its cell's host at the epoch: recorded, the object's first number
        assert_eq!(recorded(&s.judge(disable, &[Arg::Bool], &hosted(COBWEB), 0)), (COBWEB, 1, RecordKind::RefState));
        // the four other ref state rows, their own arguments
        assert_eq!(recorded(&s.judge(row("ObjectReference", "DisableNoWait"), &[Arg::Bool], &hosted(COBWEB), 0)).1, 2);
        assert_eq!(recorded(&s.judge(row("ObjectReference", "Enable"), &[Arg::Bool], &hosted(COBWEB), 0)).1, 3);
        assert_eq!(recorded(&s.judge(row("ObjectReference", "EnableNoWait"), &[Arg::Bool], &hosted(COBWEB), 0)).1, 4);
        assert_eq!(recorded(&s.judge(row("ObjectReference", "Delete"), &[], &hosted(COBWEB), 0)).1, 5);
        // the one sequence an object's actions and records share
        assert_eq!(accepted(&s.judge(row("ObjectReference", "PlayAnimation"), &[Arg::String], &hosted(COBWEB), 0)).seq, 6);
        assert_eq!(recorded(&s.judge(disable, &[Arg::Bool], &hosted(COBWEB), 0)).1, 7);
        // a stored record seeds it as it seeds an action (rung 3)
        s.seed(COBWEB, 20);
        assert_eq!(recorded(&s.judge(disable, &[Arg::Bool], &hosted(COBWEB), 0)).1, 21);
        // the row's count and kinds hold for a record row too
        assert_eq!(code(&s.judge(disable, &[], &hosted(COBWEB), 0)), Some(Code::Args));
        assert_eq!(code(&s.judge(disable, &[Arg::Number], &hosted(COBWEB), 0)), Some(Code::Args));
        // a placement by its record and a placement row: the cell's host's too
        let fx = Facts { kind: SubjectKind::Record, cell: SANCTUM, ..hosted(DOOR_FX) };
        assert_eq!(recorded(&s.judge(row("ObjectReference", "EnableNoWait"), &[Arg::Bool], &fx, 0)), (DOOR_FX, 1, RecordKind::RefState));
        let place = [Arg::Object(0x4e2b8), Arg::Number, Arg::Bool, Arg::Bool];
        assert_eq!(recorded(&s.judge(row("ObjectReference", "PlaceAtMe"), &place, &hosted(COBWEB), 0)), (COBWEB, 22, RecordKind::Placement));
    }

    #[test]
    fn a_guests_disable_is_refused_by_its_owner() {
        let mut s = ScriptCalls::default();
        let disable = row("ObjectReference", "Disable");
        let refused = |v: Verdict| match v {
            Verdict::Refuse(r) => (r.code, r.why),
            other => panic!("not refused: {other:?}"),
        };
        let f = hosted(COBWEB);
        assert_eq!(refused(s.judge(disable, &[Arg::Bool], &Facts { sender: GUEST, ..f }, 0)), (Code::Owner, "ff000000 hosts cell 371de, not the reporter".to_owned()));
        assert_eq!(refused(s.judge(disable, &[Arg::Bool], &Facts { owner: 0, ..f }, 0)), (Code::Owner, "nobody hosts cell 371de".to_owned()));
        assert_eq!(refused(s.judge(disable, &[Arg::Bool], &Facts { epoch: 2, ..f }, 0)), (Code::Owner, "cell 371de stands at epoch 3, the report names 2".to_owned()));
        assert_eq!(refused(s.judge(disable, &[Arg::Bool], &Facts { cell: 0, owner: 0, ..f }, 0)).0, Code::Owner);
        assert_eq!(refused(s.judge(disable, &[Arg::Bool], &Facts { kind: SubjectKind::Unknown, ..f }, 0)), (Code::Owner, "the server holds no such reference".to_owned()));
        // the hall door's FX by its record: the words name the case
        let fx = Facts { kind: SubjectKind::Record, cell: SANCTUM, sender: GUEST, ..hosted(DOOR_FX) };
        assert_eq!(refused(s.judge(disable, &[Arg::Bool], &fx, 0)), (Code::Owner, format!("ff000000 hosts cell 371dd, not the reporter{BY_RECORD}")));
        // no refusal took a sequence
        assert_eq!((s.seq_of(COBWEB), s.seq_of(DOOR_FX)), (0, 0));
    }

    #[test]
    fn a_doors_enable_is_recorded_not_dropped() {
        // a door's open is Activate's isOpen, so its animation is dropped
        // quietly; its enabled state is this rung's, judged by its cell's host
        let mut s = ScriptCalls::default();
        let door = Facts { kind: SubjectKind::DoorOrContainer, ..hosted(0x371e9) };
        assert_eq!(recorded(&s.judge(row("ObjectReference", "Enable"), &[Arg::Bool], &door, 0)), (0x371e9, 1, RecordKind::RefState));
        assert_eq!(s.judge(row("ObjectReference", "PlayAnimation"), &[Arg::String], &door, 0), Verdict::Skip);
        assert_eq!(code(&s.judge(row("ObjectReference", "Enable"), &[Arg::Bool], &Facts { sender: GUEST, ..door }, 0)), Some(Code::Owner));
        assert_eq!(s.seq_of(0x371e9), 1);
    }

    #[test]
    fn an_actor_is_its_simulators_and_one_nobody_simulates_its_cell_hosts() {
        let mut s = ScriptCalls::default();
        let enable = row("ObjectReference", "Enable");
        let refused = |v: Verdict| match v {
            Verdict::Refuse(r) => (r.code, r.why),
            other => panic!("not refused: {other:?}"),
        };
        // a simulated actor: its simulator's, the epoch unread
        assert_eq!(recorded(&s.judge(enable, &[Arg::Bool], &Facts { epoch: 0, ..simulated(DRAUGR) }, 0)), (DRAUGR, 1, RecordKind::RefState));
        assert_eq!(refused(s.judge(enable, &[Arg::Bool], &Facts { sender: GUEST, ..simulated(DRAUGR) }, 0)), (Code::Owner, "ff000000 simulates 800a6, not the reporter".to_owned()));
        // the unnamed ambush draugr: nobody simulates it, so its cell's host
        // at the epoch owns its Enable (the host's own, before its 3D)
        assert_eq!(recorded(&s.judge(enable, &[Arg::Bool], &unsimulated(AMBUSH), 0)), (AMBUSH, 1, RecordKind::RefState));
        let f = unsimulated(AMBUSH);
        assert_eq!(refused(s.judge(enable, &[Arg::Bool], &Facts { sender: GUEST, ..f }, 0)), (Code::Owner, format!("ff000000 hosts cell 371de, not the reporter{UNSIMULATED}")));
        assert_eq!(refused(s.judge(enable, &[Arg::Bool], &Facts { epoch: 4, ..f }, 0)), (Code::Owner, format!("cell 371de stands at epoch 3, the report names 4{UNSIMULATED}")));
        assert_eq!(refused(s.judge(enable, &[Arg::Bool], &Facts { host: 0, ..f }, 0)), (Code::Owner, format!("nobody hosts cell 371de{UNSIMULATED}")));
        assert_eq!(refused(s.judge(enable, &[Arg::Bool], &Facts { cell: 0, host: 0, ..f }, 0)).0, Code::Owner);
        // a placement anchored at an actor follows the same rule
        let place = [Arg::Object(0x2a), Arg::Number, Arg::Object(0)];
        assert_eq!(recorded(&s.judge(row("ObjectReference", "PlaceActorAtMe"), &place, &f, 0)), (AMBUSH, 2, RecordKind::Placement));
        // the reporter's own player is no record row's subject
        assert_eq!(code(&s.judge(enable, &[Arg::Bool], &simulated(0x14), 0)), Some(Code::Row));
        assert_eq!(s.seq_of(DRAUGR), 1);
    }

    #[test]
    fn a_players_own_row_is_its_own_players_alone_and_takes_no_sequence() {
        // rung 5 (the two transformations): RaceCompatibility's
        // VampireChange on the reporter's own player, its race argument
        // (KhajiitRaceVampire 0x88845), the werewolf's AddSpell and the skin's
        // EquipItem; the shape's kinds are FunctionsDump's
        let mut s = ScriptCalls::default();
        let own = Facts { sender: GUEST, self_id: OWN_PLAYER, kind: SubjectKind::Actor, ..simulated(OWN_PLAYER) };
        let set_race = row("Actor", "SetRace");
        assert_eq!(recorded(&s.judge(set_race, &[Arg::Object(0x88845)], &own, 0)), (OWN_PLAYER, 0, RecordKind::PlayerOwn));
        assert_eq!(recorded(&s.judge(row("Actor", "AddSpell"), &[Arg::Object(0x92c48), Arg::Bool], &own, 0)), (OWN_PLAYER, 0, RecordKind::PlayerOwn));
        assert_eq!(recorded(&s.judge(row("Actor", "EquipItem"), &[Arg::Object(0x10d4f9), Arg::Bool, Arg::Bool], &own, 0)), (OWN_PLAYER, 0, RecordKind::PlayerOwn));
        // a None argument passes the shape (player_own's bound refuses it)
        assert_eq!(recorded(&s.judge(row("Actor", "RemoveSpell"), &[Arg::Absent], &own, 0)).2, RecordKind::PlayerOwn);
        assert_eq!(s.seq_of(OWN_PLAYER), 0, "no sequence for a player's own row");
        // any other subject: an NPC another seat or this one simulates, a world object
        assert_eq!(code(&s.judge(set_race, &[Arg::Object(0x88845)], &simulated(DRAUGR), 0)), Some(Code::Row));
        assert_eq!(code(&s.judge(set_race, &[Arg::Object(0x88845)], &hosted(COBWEB), 0)), Some(Code::Row));
        // the shape's kinds: an AddSpell without its bool, a race as a number
        assert_eq!(code(&s.judge(row("Actor", "AddSpell"), &[Arg::Object(0x92c48)], &own, 0)), Some(Code::Args));
        assert_eq!(code(&s.judge(set_race, &[Arg::Number], &own, 0)), Some(Code::Args));
        assert_eq!(RecordKind::PlayerOwn.code(), 4);
        // A Lovely Letter's Game.GetPlayer().AddItem(Gold, 25,
        // False) (Gold 0xf) and a quest's RemoveItem on the player, its other
        // container None, are the player's own; the same rows on an NPC or a
        // world container have no channel, and the shape's kinds are
        // FunctionsDump's (Form, Int, Bool and Form, Int, Bool, ObjectReference)
        let add = row("ObjectReference", "AddItem");
        let remove = row("ObjectReference", "RemoveItem");
        assert_eq!(recorded(&s.judge(add, &[Arg::Object(0xf), Arg::Number, Arg::Bool], &own, 0)), (OWN_PLAYER, 0, RecordKind::PlayerOwn));
        assert_eq!(recorded(&s.judge(remove, &[Arg::Object(0xf), Arg::Number, Arg::Bool, Arg::Absent], &own, 0)), (OWN_PLAYER, 0, RecordKind::PlayerOwn));
        assert_eq!(s.seq_of(OWN_PLAYER), 0, "no sequence for the player's inventory either");
        assert_eq!(code(&s.judge(add, &[Arg::Object(0xf), Arg::Number, Arg::Bool], &simulated(DRAUGR), 0)), Some(Code::Row));
        assert_eq!(code(&s.judge(remove, &[Arg::Object(0xf), Arg::Number, Arg::Bool, Arg::Absent], &hosted(COBWEB), 0)), Some(Code::Row));
        assert_eq!(code(&s.judge(add, &[Arg::Object(0xf), Arg::Bool], &own, 0)), Some(Code::Args));
        assert_eq!(code(&s.judge(remove, &[Arg::Object(0xf), Arg::Number, Arg::Bool], &own, 0)), Some(Code::Args));
    }

    #[test]
    fn a_scoped_calls_figure_is_a_connected_players_actor_and_no_other_server_form() {
        // rung 5: c1's figure on c2's seat (c1 0xff000000 and c2 0xff000001
        // connected) where a relayed fragment's SetRelationshipRank named
        // the player; a load-order form, 0x14 and None pass as before
        let players = [0xff00_0000, 0xff00_0001];
        assert_eq!(figures(&[Arg::Object(0xff00_0000), Arg::Number], &players), Ok(()));
        assert_eq!(figures(&[Arg::Object(0x39655), Arg::Object(0x14), Arg::Absent, Arg::Bool], &players), Ok(()));
        // a server copy of an NPC, the journal, a free id, past 32 bits
        for id in [0xff00_0002_u64, 0xffff_ff00, 0xffff_ffff, 0x1_0000_0000] {
            let refused = figures(&[Arg::Object(0x39655), Arg::Object(id)], &players);
            assert_eq!(refused.as_ref().map_err(|r| r.code), Err(Code::Args), "{id:x}");
            assert!(refused.is_err_and(|r| r.why.starts_with("argument 1 names")), "{id:x}");
        }
        assert_eq!(figures(&[Arg::Object(0xff00_0000)], &[]).map_err(|r| r.code), Err(Code::Args));
    }

    #[test]
    fn a_standing_row_is_an_npcs_and_never_the_reporters_own_player() {
        let mut s = ScriptCalls::default();
        let set_rank = row("Actor", "SetFactionRank");
        let faction = [Arg::Object(0x5c84e), Arg::Number];
        // its simulator's: recorded, the epoch unread
        assert_eq!(recorded(&s.judge(set_rank, &faction, &Facts { epoch: 0, ..simulated(DRAUGR) }, 0)), (DRAUGR, 1, RecordKind::Standing));
        // the player's own standing waits for rung 5
        let own = s.judge(set_rank, &faction, &simulated(0x14), 0);
        assert_eq!(code(&own), Some(Code::Row));
        // another seat's NPC, and one nobody simulates (no cell host's
        // fallback for the standing)
        assert_eq!(code(&s.judge(set_rank, &faction, &Facts { sender: GUEST, ..simulated(DRAUGR) }, 0)), Some(Code::Owner));
        match s.judge(set_rank, &faction, &unsimulated(AMBUSH), 0) {
            Verdict::Refuse(r) => assert_eq!((r.code, r.why), (Code::Owner, "nobody simulates 380ba".to_owned())),
            other => panic!("not refused: {other:?}"),
        }
        // a world object has no standing
        for kind in [SubjectKind::WorldObject, SubjectKind::Record, SubjectKind::DoorOrContainer] {
            assert_eq!(code(&s.judge(set_rank, &faction, &Facts { kind, ..hosted(COBWEB) }, 0)), Some(Code::Row), "{kind:?}");
        }
        // the six rows' own arguments
        assert_eq!(recorded(&s.judge(row("Actor", "ModFactionRank"), &faction, &simulated(DRAUGR), 0)).1, 2);
        assert_eq!(recorded(&s.judge(row("Actor", "RemoveFromFaction"), &[Arg::Object(0x5c84e)], &simulated(DRAUGR), 0)).1, 3);
        assert_eq!(recorded(&s.judge(row("Actor", "RemoveFromAllFactions"), &[], &simulated(DRAUGR), 0)).1, 4);
        assert_eq!(recorded(&s.judge(row("Actor", "SetCrimeFaction"), &[Arg::Absent], &simulated(DRAUGR), 0)).1, 5);
        assert_eq!(recorded(&s.judge(row("Actor", "SetRelationshipRank"), &[Arg::Object(0x14), Arg::Number], &simulated(DRAUGR), 0)).1, 6);
        assert_eq!(code(&s.judge(row("Actor", "SetRelationshipRank"), &[Arg::Object(0x14)], &simulated(DRAUGR), 0)), Some(Code::Args));
        // ReferenceAlias.Clear is an everyone row: AliasFill 79 carries it
        assert_eq!(code(&s.judge(row("ReferenceAlias", "Clear"), &[], &hosted(COBWEB), 0)), Some(Code::Row));
    }

    // ADR-062's SetAV row as amended: SetActorValue is the AI variables'
    // record row, its simulator's alone, as the standing's
    #[test]
    fn an_ai_variable_row_is_an_npcs_simulators_alone() {
        let mut s = ScriptCalls::default();
        let set_av = row("Actor", "SetActorValue");
        let variable = [Arg::String, Arg::Number];
        assert_eq!(recorded(&s.judge(set_av, &variable, &Facts { epoch: 0, ..simulated(DRAUGR) }, 0)), (DRAUGR, 1, RecordKind::AiVariables));
        assert_eq!(code(&s.judge(set_av, &variable, &simulated(0x14), 0)), Some(Code::Row));
        assert_eq!(code(&s.judge(set_av, &variable, &Facts { sender: GUEST, ..simulated(DRAUGR) }, 0)), Some(Code::Owner));
        let unsimulated_actor = s.judge(set_av, &variable, &unsimulated(AMBUSH), 0);
        assert!(matches!(&unsimulated_actor, Verdict::Refuse(r) if r.code == Code::Owner && r.why == "nobody simulates 380ba"), "{unsimulated_actor:?}");
        // a world object has no AI variables
        for kind in [SubjectKind::WorldObject, SubjectKind::Record, SubjectKind::DoorOrContainer] {
            assert_eq!(code(&s.judge(set_av, &variable, &Facts { kind, ..hosted(COBWEB) }, 0)), Some(Code::Row), "{kind:?}");
        }
        assert_eq!(code(&s.judge(set_av, &[Arg::String], &simulated(DRAUGR), 0)), Some(Code::Args));
    }

    #[test]
    fn record_rows_spend_their_own_budget() {
        let mut s = ScriptCalls::default();
        let disable = row("ObjectReference", "Disable");
        let play = row("ObjectReference", "PlayAnimation");
        let f = hosted(COBWEB);
        // an action burst spends the actions' budget alone: a record row
        // still passes
        for _ in 0..BURST {
            assert!(matches!(s.judge(play, &[Arg::String], &f, 1_000), Verdict::Accept(_)));
        }
        assert_eq!(code(&s.judge(play, &[Arg::String], &f, 1_000)), Some(Code::Rate));
        assert_eq!(recorded(&s.judge(disable, &[Arg::Bool], &f, 1_000)).2, RecordKind::RefState);
        // the record rows' own burst, the one above already spent among it
        for _ in 1..BURST_RECORD {
            assert!(matches!(s.judge(disable, &[Arg::Bool], &f, 1_000), Verdict::Record { .. }));
        }
        let spent = s.judge(disable, &[Arg::Bool], &f, 1_000);
        match &spent {
            Verdict::Refuse(r) => assert_eq!((r.code, r.why.as_str()), (Code::Rate, "past the reporter's 128 at once and 32 a second (its record rows' own budget)")),
            other => panic!("not refused: {other:?}"),
        }
        // one token every 31.25 ms, the fractions carried
        assert_eq!(code(&s.judge(disable, &[Arg::Bool], &f, 1_031)), Some(Code::Rate));
        assert!(matches!(s.judge(disable, &[Arg::Bool], &f, 1_032), Verdict::Record { .. }));
        assert!(matches!(s.judge(disable, &[Arg::Bool], &f, 1_063), Verdict::Record { .. }));
        assert_eq!(code(&s.judge(disable, &[Arg::Bool], &f, 1_063)), Some(Code::Rate));
        // the actions' budget is unmoved by the record rows: its own 125 ms
        assert!(matches!(s.judge(play, &[Arg::String], &f, 1_125), Verdict::Accept(_)));
        // no refusal took a sequence: 33 actions and 130 records accepted
        assert_eq!(s.seq_of(COBWEB), BURST + BURST_RECORD + 2 + 1);
        // each reporter's own
        let other = Facts { sender: GUEST, owner: GUEST, ..f };
        assert!(matches!(s.judge(disable, &[Arg::Bool], &other, 1_063), Verdict::Record { .. }));
    }

    // ADR-068's look channel: Bleak Falls Temple's plate
    // 0x567f2 (PressurePlate: TriggerSound.Play(self), then 'Down') and
    // Embershard's tripwire 0xb6d3f (Tripwire: SetMotionType(self, 1, true)
    // before its own Activate) with its sound TRPTripwire 0x1d492 (the
    // census); the guest's game has the cell
    // loaded, its player 40 units off the trigger (a stand-in size of 64:
    // the firing reach is 452 + 64 + 512)
    mod look {
        use super::super::*;
        use super::{accepted, code, hosted, row, GUEST, HOST, TEMPLE};
        use proptest::prelude::*;

        const PLATE: u32 = 0x567f2;
        const TRIPWIRE: u32 = 0xb6d3f;
        const TRIP_SOUND: u32 = 0x1d492;

        /// The guest's game, the cell loaded, its player by `subject`.
        fn guest_by(subject: u32) -> Facts {
            Facts { sender: GUEST, loader: true, nearest: Some(40.0), subject_size: 64.0, ..hosted(subject) }
        }

        fn refused(v: Verdict) -> (Code, String) {
            match v {
                Verdict::Refuse(r) => (r.code, r.why),
                other => panic!("not refused: {other:?}"),
            }
        }

        #[test]
        fn a_guests_action_row_by_the_trigger_is_its_firings_look_kept_nowhere() {
            let mut s = ScriptCalls::default();
            let play = row("ObjectReference", "PlayAnimation");
            let a = accepted(&s.judge(play, &[Arg::String], &guest_by(PLATE), 0));
            assert!(a.look);
            assert_eq!((a.subject, a.seq, a.relay_self), (PLATE, 1, PLATE));
            assert_eq!((a.relay_cls, a.relay_fn, a.relay_args), ("ObjectReference", "PlayAnimation", &[0u8][..]));
            // kept nowhere: no lastAnimation, no variable, no "animates" line
            assert_eq!((a.audience, a.keep, a.graph_event_arg, a.variable_kind), (Audience::Listeners, Keep::Nothing, None, None));
            // the twin's relay and its arguments, as the action's own channel
            let wait = row("ObjectReference", "PlayAnimationAndWait");
            let w = accepted(&s.judge(wait, &[Arg::String, Arg::String], &guest_by(PLATE), 0));
            assert_eq!((w.look, w.relay_fn, w.relay_args, w.seq), (true, "PlayAnimation", &[0u8, 1][..], 2));
            // a variable row's look keeps no variable either
            let blend = row("ObjectReference", "SetAnimationVariableFloat");
            let v = accepted(&s.judge(blend, &[Arg::String, Arg::Number], &guest_by(PLATE), 0));
            assert_eq!((v.look, v.keep, v.variable_kind, v.seq), (true, Keep::Nothing, None, 3));
            // nobody hosting the cell: the presser's owner fired it all the same
            let unhosted = Facts { owner: 0, owner_epoch: 3, ..guest_by(PLATE) };
            assert!(accepted(&s.judge(play, &[Arg::String], &unhosted, 0)).look);
        }

        #[test]
        fn the_cells_host_at_the_epoch_keeps_its_own_channel_and_another_epoch_is_refused() {
            let mut s = ScriptCalls::default();
            let play = row("ObjectReference", "PlayAnimation");
            // the host's action: its own channel, kept as before
            let a = accepted(&s.judge(play, &[Arg::String], &hosted(PLATE), 0));
            assert_eq!((a.look, a.keep, a.graph_event_arg, a.seq), (false, Keep::Last, Some(0), 1));
            // under another grant: the own channel's refusal, never a look,
            // though its game has the cell loaded and its player stands there
            let stale = Facts { epoch: 2, loader: true, nearest: Some(10.0), ..hosted(PLATE) };
            assert_eq!(refused(s.judge(play, &[Arg::String], &stale, 0)), (Code::Owner, "cell 371de stands at epoch 3, the report names 2".to_owned()));
            // a look takes the object's next sequence, one per object
            assert_eq!(accepted(&s.judge(play, &[Arg::String], &guest_by(PLATE), 0)).seq, 2);
        }

        #[test]
        fn a_guest_without_the_cell_or_far_from_the_trigger_is_refused_by_name() {
            let mut s = ScriptCalls::default();
            let play = row("ObjectReference", "PlayAnimation");
            // the cell unloaded: the own channel's refusal stands
            let unloaded = Facts { loader: false, ..guest_by(PLATE) };
            assert_eq!(refused(s.judge(play, &[Arg::String], &unloaded, 0)), (Code::Owner, "ff000000 hosts cell 371de, not the reporter".to_owned()));
            // loaded, its nearest actor across the temple
            let far = Facts { nearest: Some(5281.4), ..guest_by(PLATE) };
            assert_eq!(
                refused(s.judge(play, &[Arg::String], &far, 0)),
                (Code::Far, "a game with cell 371de loaded whose nearest actor stands 5281 units off the subject, the firing reach 1028".to_owned())
            );
            let nowhere = Facts { nearest: None, ..guest_by(PLATE) };
            assert_eq!(refused(s.judge(play, &[Arg::String], &nowhere, 0)), (Code::Far, "a game with cell 371de loaded none of whose actors stands where the subject does".to_owned()));
            // a placement the server holds no reference for measures no reach
            let placed = Facts { kind: SubjectKind::Record, nearest: None, ..guest_by(PLATE) };
            assert_eq!(
                refused(s.judge(play, &[Arg::String], &placed, 0)),
                (Code::Far, format!("a game with cell 371de loaded, and no reference of the server's to measure its reach from, so only the host's word is taken{BY_RECORD}"))
            );
            // a door's action is still dropped quietly, before any look
            let door = Facts { kind: SubjectKind::DoorOrContainer, ..guest_by(0x371e9) };
            assert_eq!(s.judge(play, &[Arg::String], &door, 0), Verdict::Skip);
            // and no refusal took a sequence
            assert_eq!(s.seq_of(PLATE), 0);
        }

        #[test]
        fn a_look_only_row_crosses_as_itself_from_the_host_or_the_firings_seat() {
            let mut s = ScriptCalls::default();
            let motion = row("ObjectReference", "SetMotionType");
            let args = [Arg::Number, Arg::Bool];
            // the tripwire's rope from the guest that tripped it
            let a = accepted(&s.judge(motion, &args, &guest_by(TRIPWIRE), 0));
            assert_eq!((a.look, a.subject, a.seq, a.relay_self), (true, TRIPWIRE, 1, TRIPWIRE));
            assert_eq!((a.relay_cls, a.relay_fn, a.relay_args, a.keep), ("ObjectReference", "SetMotionType", &[0u8, 1][..], Keep::Nothing));
            // the host's own at the epoch is a look as well (no own channel)
            assert!(accepted(&s.judge(motion, &args, &hosted(TRIPWIRE), 0)).look);
            let impulse = row("ObjectReference", "ApplyHavokImpulse");
            let i = accepted(&s.judge(impulse, &[Arg::Number, Arg::Number, Arg::Number, Arg::Number], &guest_by(TRIPWIRE), 0));
            assert_eq!((i.look, i.relay_fn, i.relay_args), (true, "ApplyHavokImpulse", &[0u8, 1, 2, 3][..]));
            // a look-only row on an actor, a door or a container, the
            // reporter's own player among them, is refused by its row
            for kind in [SubjectKind::Actor, SubjectKind::DoorOrContainer] {
                assert_eq!(code(&s.judge(motion, &args, &Facts { kind, ..guest_by(TRIPWIRE) }, 0)), Some(Code::Row), "{kind:?}");
            }
            let own = Facts { self_id: OWN_PLAYER, kind: SubjectKind::Actor, ..guest_by(OWN_PLAYER) };
            assert_eq!(refused(s.judge(motion, &args, &own, 0)).0, Code::Row);
            assert_eq!(code(&s.judge(motion, &args, &Facts { kind: SubjectKind::Unknown, ..guest_by(TRIPWIRE) }, 0)), Some(Code::Owner));
            // the guest's game without the cell, and the host under another
            // grant, keep the owner's refusal
            assert_eq!(code(&s.judge(motion, &args, &Facts { loader: false, ..guest_by(TRIPWIRE) }, 0)), Some(Code::Owner));
            assert_eq!(code(&s.judge(motion, &args, &Facts { epoch: 2, loader: true, nearest: Some(0.0), ..hosted(TRIPWIRE) }, 0)), Some(Code::Owner));
            // SetOpen has no look: a state row with no channel, as before
            assert_eq!(code(&s.judge(row("ObjectReference", "SetOpen"), &[Arg::Bool], &guest_by(TRIPWIRE), 0)), Some(Code::Row));
        }

        #[test]
        fn the_sound_is_its_sources_look_relayed_on_the_sound_with_no_sequence() {
            let mut s = ScriptCalls::default();
            let play = row("Sound", "Play");
            // TriggerSound.Play(self): the selfId is the Sound, the subject the
            // source, the tripwire
            let source = [Arg::Object(u64::from(TRIPWIRE))];
            let facts = Facts { self_id: TRIP_SOUND, ..guest_by(TRIPWIRE) };
            let a = accepted(&s.judge(play, &source, &facts, 0));
            assert_eq!((a.look, a.subject, a.relay_self, a.seq), (true, TRIPWIRE, TRIP_SOUND, 0));
            assert_eq!((a.relay_cls, a.relay_fn, a.relay_args, a.keep), ("Sound", "Play", &[0u8][..], Keep::Nothing));
            // no sequence taken: the Sound is shared by many triggers
            assert_eq!(s.seq_of(TRIPWIRE), 0);
            assert_eq!(s.seq_of(TRIP_SOUND), 0);
            // the method's self must be a form the reporter may name, never
            // its own player; the source an object it may name
            assert_eq!(code(&s.judge(play, &source, &Facts { self_id: 0, ..facts }, 0)), Some(Code::Args));
            assert_eq!(code(&s.judge(play, &source, &Facts { self_id: OWN_PLAYER, ..facts }, 0)), Some(Code::Args));
            assert_eq!(code(&s.judge(play, &[Arg::Absent], &facts, 0)), Some(Code::Args));
            // the reporter's own player as the source: an actor, refused by
            // the row
            let own = Facts { kind: SubjectKind::Actor, ..facts };
            assert_eq!(code(&s.judge(play, &[Arg::Object(u64::from(OWN_PLAYER))], &own, 0)), Some(Code::Row));
        }

        #[test]
        fn a_subjects_looks_are_capped_twelve_at_once_then_two_a_second() {
            let mut s = ScriptCalls::default();
            let play = row("ObjectReference", "PlayAnimation");
            for i in 0..LOOK_BURST {
                assert!(accepted(&s.judge(play, &[Arg::String], &guest_by(PLATE), 0)).look, "look {i}");
            }
            assert_eq!(
                refused(s.judge(play, &[Arg::String], &guest_by(PLATE), 0)),
                (Code::LookRate, "past the subject's look cap, 12 at once and 2 a second".to_owned())
            );
            // another trigger's cap is its own
            assert!(accepted(&s.judge(play, &[Arg::String], &guest_by(TRIPWIRE), 0)).look);
            // the host's own action spends no look cap
            assert!(!accepted(&s.judge(play, &[Arg::String], &hosted(PLATE), 0)).look);
            // a refused look spends none: half a second on, one token back
            assert_eq!(code(&s.judge(play, &[Arg::String], &Facts { nearest: Some(9000.0), ..guest_by(PLATE) }, 500)), Some(Code::Far));
            assert!(accepted(&s.judge(play, &[Arg::String], &guest_by(PLATE), 500)).look);
            assert_eq!(code(&s.judge(play, &[Arg::String], &guest_by(PLATE), 500)), Some(Code::LookRate));
            // a bone alarm's pass, its enter's five looks and its leave's,
            // fits with room
            assert_eq!((LOOK_BURST, LOOK_PER_SECOND), (12, 2));
        }

        #[test]
        fn a_detection_event_is_the_firings_look_for_the_cells_host_alone() {
            // SoundTrap's CreateDetectionEvent(lastTriggerRef, soundLevel) on
            // the bone alarm 0x10481e, the guest's own player its owner
            const BONE_ALARM: u32 = 0x10481e;
            let mut s = ScriptCalls::default();
            let detect = row("ObjectReference", "CreateDetectionEvent");
            let args = [Arg::Object(u64::from(OWN_PLAYER)), Arg::Number];
            let a = accepted(&s.judge(detect, &args, &guest_by(BONE_ALARM), 0));
            assert_eq!((a.look, a.subject, a.relay_self, a.seq), (true, BONE_ALARM, BONE_ALARM, 1));
            assert_eq!((a.relay_cls, a.relay_fn, a.relay_args), ("ObjectReference", "CreateDetectionEvent", &[0u8, 1][..]));
            // the host alone, the reporter's own player named as its figure
            assert_eq!((a.audience, a.figure_args, a.keep), (Audience::Host, true, Keep::Nothing));
            // every other look goes to the listeners, its own player mapped too
            let play = accepted(&s.judge(row("ObjectReference", "PlayAnimation"), &[Arg::String], &guest_by(BONE_ALARM), 0));
            assert_eq!((play.audience, play.figure_args), (Audience::Listeners, true));
            // the action's own channel maps nothing, as before
            let own = accepted(&s.judge(row("ObjectReference", "PlayAnimation"), &[Arg::String], &hosted(BONE_ALARM), 0));
            assert_eq!((own.look, own.figure_args), (false, false));
            // the firing's rule judges it: far, or the cell unloaded, refused
            assert_eq!(code(&s.judge(detect, &args, &Facts { nearest: Some(4000.0), ..guest_by(BONE_ALARM) }, 0)), Some(Code::Far));
            assert_eq!(code(&s.judge(detect, &args, &Facts { loader: false, ..guest_by(BONE_ALARM) }, 0)), Some(Code::Owner));
            // its owner argument is an actor or None, of the row's kinds
            assert!(code(&s.judge(detect, &[Arg::Absent, Arg::Number], &guest_by(BONE_ALARM), 0)).is_none());
            assert_eq!(code(&s.judge(detect, &[Arg::String, Arg::Number], &guest_by(BONE_ALARM), 0)), Some(Code::Args));
        }

        proptest! {
            #[test]
            fn a_look_is_the_hosts_at_the_epoch_or_a_near_loaders_and_nothing_else(
                sender in prop_oneof![Just(HOST), Just(GUEST)],
                owner in prop_oneof![Just(0u32), Just(HOST), Just(GUEST)],
                epoch in 2u32..5,
                cell in prop_oneof![Just(0u32), Just(TEMPLE)],
                loader in any::<bool>(),
                nearest in prop_oneof![Just(None), (0.0f32..3000.0).prop_map(Some), Just(Some(f32::NAN))],
                record in any::<bool>(),
            ) {
                let mut s = ScriptCalls::default();
                let kind = if record { SubjectKind::Record } else { SubjectKind::WorldObject };
                let facts = Facts { sender, epoch, kind, cell, owner, owner_epoch: 3, loader, nearest, subject_size: 64.0, ..hosted(TRIPWIRE) };
                let host_at_epoch = cell != 0 && owner != 0 && owner == sender && epoch == 3;
                let near = nearest.is_some_and(|d| crate::trigger_entry::firing_reach(d, 64.0).allowed);
                let firing = cell != 0 && !(owner != 0 && owner == sender) && loader && near;
                match s.judge(row("ObjectReference", "SetMotionType"), &[Arg::Number, Arg::Bool], &facts, 0) {
                    Verdict::Accept(a) => {
                        prop_assert!(a.look && a.keep == Keep::Nothing);
                        prop_assert!(host_at_epoch || firing);
                    }
                    Verdict::Refuse(r) => {
                        prop_assert!(!host_at_epoch && !firing);
                        match r.code {
                            Code::Far => prop_assert!(cell != 0 && owner != sender && loader && !near),
                            Code::Owner => prop_assert!(cell == 0 || (owner != 0 && owner == sender) || !loader),
                            other => prop_assert!(false, "unexpected {:?}", other),
                        }
                    }
                    other => prop_assert!(false, "unexpected {:?}", other),
                }
            }
        }
    }

    // ADR-073 step 4's S6: a quest
    // script's AddToMap, the map-markers record's report from every seat that
    // runs it. Riverwood's Sleeping Giant Inn rumor, Skyrim.esm INFO 0x24528
    // (DIAL 0x24390 DA01IntroRumorsTopic, QNAM DA01Intro 0x92e25), whose
    // fragment script TIF__00024528 names MapMarker 0x92496 (the Shrine of
    // Azura's REFR, base 0x10 the MapMarker STAT); MS13's Camilla scene, SCEN
    // 0x383a3 (PNAM MS13 0x39645), whose SF_MS13CamillaStage10Scene_000383A3
    // names BleakFallsMapMarker 0x16232 (base 0x10), by Skyrim.esm's VMAD
    // and NAME fields
    mod reference_reset {
        use super::*;

        #[test]
        fn an_owners_reset_is_a_live_state_row_kept_as_the_reset_record() {
            let r = row("ObjectReference", "Reset");
            assert_eq!(
                r.map(|r| (r.kind, r.subject, r.owner, r.relay, r.keep, r.staged)),
                Some((Kind::State, Subject::SelfRef, Owner::Asked, Relay::Never, Keep::Record(RecordKind::Reset), false))
            );
            assert!(r.is_some_and(|r| matches!(channel_of(r), Ok(Channel::Record(RecordKind::Reset)))));
            assert_eq!(RecordKind::Reset.code(), 9);
            // a cell's Reset stays its seat's own
            assert!(row("Cell", "Reset").is_some_and(|r| r.keep == Keep::Nothing));
        }

        #[test]
        fn the_hosts_reset_of_any_reference_is_recorded_and_no_other_reporters_is() {
            let mut s = ScriptCalls::default();
            let reset = row("ObjectReference", "Reset");
            // the Temple's bandit chest, a container in a cell its host runs at epoch 3
            let chest = Facts { kind: SubjectKind::DoorOrContainer, ..hosted(0x371e9) };
            // its one parameter, the target to move to, unread
            assert_eq!(recorded(&s.judge(reset, &[Arg::Absent], &chest, 0)).2, RecordKind::Reset);
            // the record is reset by its owner's word alone
            assert_eq!(code(&s.judge(reset, &[Arg::Absent], &Facts { sender: GUEST, ..chest }, 0)), Some(Code::Owner));
            assert_eq!(code(&s.judge(reset, &[Arg::Absent], &Facts { epoch: 2, ..chest }, 0)), Some(Code::Owner));
            // a world object's, a placement's, a simulated actor's and a dead
            // body's nobody simulates are their owners' as well: the cell's
            // host at its epoch, or the actor's simulator
            let body = Facts { owner: 0, dead: true, ..simulated(0x380b3) };
            for subject in [hosted(0x9b0fb), Facts { kind: SubjectKind::Record, ..hosted(0x23358) }, simulated(0x380b3), body] {
                assert_eq!(recorded(&s.judge(reset, &[Arg::Absent], &subject, 0)).2, RecordKind::Reset);
                assert_eq!(code(&s.judge(reset, &[Arg::Absent], &Facts { sender: GUEST, ..subject }, 0)), Some(Code::Owner));
            }
            assert_eq!(code(&s.judge(reset, &[Arg::Absent], &Facts { host_epoch: 2, ..body }, 0)), Some(Code::Owner));
        }

        #[test]
        fn a_prisoners_reset_in_its_jails_cell_is_taken_whoever_hosts_the_cell() {
            // Whiterun's jail cell door 0xa7618 in a cell the host runs at
            // epoch 3: the guest, arrested, reports its own pass at no epoch
            let mut s = ScriptCalls::default();
            let reset = row("ObjectReference", "Reset");
            let door = Facts { kind: SubjectKind::DoorOrContainer, sender: GUEST, epoch: 0, ..hosted(0xa7618) };
            assert_eq!(code(&s.judge(reset, &[Arg::Absent], &door, 0)), Some(Code::Owner));
            assert_eq!(recorded(&s.judge(reset, &[Arg::Absent], &Facts { prisoner: true, ..door }, 0)).2, RecordKind::Reset);
            // and in a cell nobody hosts
            assert_eq!(recorded(&s.judge(reset, &[Arg::Absent], &Facts { prisoner: true, owner: 0, owner_epoch: 0, ..door }, 0)).2, RecordKind::Reset);
            // a container another player holds stays its holder's
            assert_eq!(code(&s.judge(reset, &[Arg::Absent], &Facts { prisoner: true, holder: HOST, ..door }, 0)), Some(Code::Owner));
        }

        #[test]
        fn a_held_containers_reset_is_its_holders_and_never_its_cell_hosts() {
            // ADR-063: Belethor's merchant chest 0x9caf9 in a shop its host
            // runs at epoch 3, held by the guest's barter
            let mut s = ScriptCalls::default();
            let reset = row("ObjectReference", "Reset");
            let chest = Facts { kind: SubjectKind::DoorOrContainer, holder: GUEST, ..hosted(0x9caf9) };
            let host = s.judge(reset, &[Arg::Absent], &chest, 0);
            assert_eq!(code(&host), Some(Code::Owner));
            assert!(matches!(&host, Verdict::Refuse(r) if r.why == "ff000001 holds it, not the reporter"), "{host:?}");
            // the holder's, at any epoch it names
            assert_eq!(recorded(&s.judge(reset, &[Arg::Absent], &Facts { sender: GUEST, epoch: 0, ..chest }, 0)).2, RecordKind::Reset);
            // released, the cell's host's again
            assert_eq!(recorded(&s.judge(reset, &[Arg::Absent], &Facts { holder: 0, ..chest }, 0)).2, RecordKind::Reset);
            // a holder of an actor is no container's: a body's reset stays its owner's
            let body = Facts { owner: 0, dead: true, holder: GUEST, ..simulated(0x380b3) };
            assert_eq!(recorded(&s.judge(reset, &[Arg::Absent], &body, 0)).2, RecordKind::Reset);
        }
    }

    mod wall_word {
        use super::*;

        #[test]
        fn a_scripts_teachword_is_a_live_row_kept_as_the_players_own_record() {
            let r = row("Game", "TeachWord");
            assert_eq!(r.map(|r| (r.keep, r.staged)), Some((Keep::Record(RecordKind::PlayerOwn), false)));
            assert!(r.is_some_and(|r| matches!(channel_of(r), Ok(Channel::Record(RecordKind::PlayerOwn)))));
            // on no object: its subject is the reporter's own player, whatever self the call names
            assert_eq!(r.and_then(|r| subject_of(r, 0x14, &[Arg::Object(0x20e18)])), Some(0x14));
            assert_eq!(r.and_then(|r| subject_of(r, 0x20e18, &[Arg::Object(0x20e18)])), Some(0x14));
        }
    }

    mod destruction_write {
        use super::*;

        // an ore vein, a world object in a cell its host runs at epoch 3
        const VEIN: u32 = 0x10d4c0;

        #[test]
        fn the_two_rows_are_live_state_rows_kept_as_the_destruction_record() {
            let set = row("ObjectReference", "SetDestroyed");
            let clear = row("ObjectReference", "ClearDestruction");
            for r in [set, clear] {
                assert_eq!(
                    r.map(|r| (r.kind, r.subject, r.owner, r.relay, r.keep, r.staged, r.latent)),
                    Some((Kind::State, Subject::SelfRef, Owner::Asked, Relay::Never, Keep::Record(RecordKind::Destruction), false, false))
                );
                assert!(r.is_some_and(|r| matches!(channel_of(r), Ok(Channel::Record(RecordKind::Destruction)))));
            }
            // a trap family's SetDestroyed still reaches the trap result by its hook
            assert_eq!((set.map(|r| r.hook), clear.map(|r| r.hook)), (Some(Hook::TrapDestroyed), Some(Hook::None)));
            assert_eq!(RecordKind::Destruction.code(), 8);
        }

        #[test]
        fn the_hosts_write_is_recorded_with_the_objects_next_sequence() {
            let mut s = ScriptCalls::default();
            let set = row("ObjectReference", "SetDestroyed");
            let clear = row("ObjectReference", "ClearDestruction");
            // the vein's reset on its cell's host: the object's first two numbers
            assert_eq!(recorded(&s.judge(clear, &[], &hosted(VEIN), 0)), (VEIN, 1, RecordKind::Destruction));
            assert_eq!(recorded(&s.judge(set, &[Arg::Bool], &hosted(VEIN), 0)), (VEIN, 2, RecordKind::Destruction));
            // a placement the server holds by its record alone, and a door: the cell's host's too
            let by_record = Facts { kind: SubjectKind::Record, ..hosted(VEIN) };
            assert_eq!(recorded(&s.judge(clear, &[], &by_record, 0)).2, RecordKind::Destruction);
            let door = Facts { kind: SubjectKind::DoorOrContainer, ..hosted(VEIN) };
            assert_eq!(recorded(&s.judge(set, &[Arg::Bool], &door, 0)).2, RecordKind::Destruction);
            // each row's own arguments
            assert_eq!(code(&s.judge(clear, &[Arg::Bool], &hosted(VEIN), 0)), Some(Code::Args));
            assert_eq!(code(&s.judge(set, &[], &hosted(VEIN), 0)), Some(Code::Args));
            assert_eq!(code(&s.judge(set, &[Arg::Number], &hosted(VEIN), 0)), Some(Code::Args));
        }

        #[test]
        fn a_guests_write_and_a_write_on_an_actor_are_refused() {
            let mut s = ScriptCalls::default();
            let set = row("ObjectReference", "SetDestroyed");
            let clear = row("ObjectReference", "ClearDestruction");
            let f = hosted(VEIN);
            // the record moves back by its owner's word alone
            assert_eq!(code(&s.judge(clear, &[], &Facts { sender: GUEST, ..f }, 0)), Some(Code::Owner));
            assert_eq!(code(&s.judge(set, &[Arg::Bool], &Facts { sender: GUEST, ..f }, 0)), Some(Code::Owner));
            // nobody hosts the cell, or the report names an older grant
            assert_eq!(code(&s.judge(clear, &[], &Facts { owner: 0, ..f }, 0)), Some(Code::Owner));
            assert_eq!(code(&s.judge(clear, &[], &Facts { epoch: 2, ..f }, 0)), Some(Code::Owner));
            // an actor has no destruction record, whoever simulates it
            assert_eq!(code(&s.judge(set, &[Arg::Bool], &simulated(DRAUGR), 0)), Some(Code::Row));
            assert_eq!(code(&s.judge(clear, &[], &unsimulated(DRAUGR), 0)), Some(Code::Row));
            // the reporter's own player is no record row's
            assert_eq!(code(&s.judge(set, &[Arg::Bool], &Facts { kind: SubjectKind::Actor, ..hosted(0x14) }, 0)), Some(Code::Row));
            // nothing was recorded: the vein's next write is its first
            assert_eq!(recorded(&s.judge(clear, &[], &f, 0)), (VEIN, 1, RecordKind::Destruction));
        }
    }

    mod world_form {
        use super::*;

        // Winterhold's jail faction and the player's; Thonar's base
        const JAIL: u32 = 0xea8;
        const THONAR: u32 = 0x133ba;

        // a call on a record of the row's own class by the master files:
        // the server holds no reference of it
        fn fits(self_id: u32) -> Facts {
            Facts { kind: SubjectKind::Unknown, owner: 0, world_form: true, ..hosted(self_id) }
        }

        fn rows() -> [(&'static str, &'static str, Vec<Arg>); 4] {
            [
                ("Faction", "SetAlly", vec![Arg::Object(0xdb1), Arg::Bool, Arg::Bool]),
                ("Faction", "SetEnemy", vec![Arg::Object(0xdb1), Arg::Bool, Arg::Bool]),
                ("Faction", "SetReaction", vec![Arg::Object(0xdb1), Arg::Number]),
                ("ActorBase", "SetEssential", vec![Arg::Bool]),
            ]
        }

        #[test]
        fn the_four_rows_are_live_everyone_rows_kept_as_the_worlds_record() {
            for (cls, func, _) in rows() {
                let r = row(cls, func);
                assert_eq!(
                    r.map(|r| (r.kind, r.subject, r.owner, r.audience, r.relay, r.keep, r.staged)),
                    Some((Kind::Everyone, Subject::SelfRef, Owner::Nobody, Audience::Everyone, Relay::Never, Keep::Record(RecordKind::WorldForm), false)),
                    "{cls}.{func}"
                );
                assert!(r.is_some_and(|r| matches!(channel_of(r), Ok(Channel::Record(RecordKind::WorldForm)))), "{cls}.{func}");
            }
            assert_eq!(RecordKind::WorldForm.code(), 7);
            // a base's protected flag is no row of this record: it stays its seat's
            assert!(row("ActorBase", "SetProtected").is_some_and(|r| r.staged && r.keep == Keep::Nothing));
        }

        #[test]
        fn a_write_from_any_game_is_recorded_with_no_sequence() {
            let mut s = ScriptCalls::default();
            for (cls, func, args) in rows() {
                let subject = if cls == "ActorBase" { THONAR } else { JAIL };
                assert_eq!(s.judge(row(cls, func), &args, &fits(subject), 0), Verdict::Record { subject, seq: 0, kind: RecordKind::WorldForm }, "{cls}.{func}");
                // a guest's game, at any epoch: the form is no game's
                let guest = Facts { sender: GUEST, epoch: 9, ..fits(subject) };
                assert_eq!(s.judge(row(cls, func), &args, &guest, 0), Verdict::Record { subject, seq: 0, kind: RecordKind::WorldForm }, "{cls}.{func}");
            }
            assert_eq!((s.seq_of(JAIL), s.seq_of(THONAR)), (0, 0));
        }

        #[test]
        fn a_subject_that_is_no_record_of_the_rows_class_is_refused() {
            let mut s = ScriptCalls::default();
            let ally = row("Faction", "SetAlly");
            let args = [Arg::Object(0xdb1), Arg::Bool, Arg::Bool];
            let why = |v: Verdict| match v {
                Verdict::Refuse(r) => Some((r.code, r.why)),
                _ => None,
            };
            assert_eq!(
                why(s.judge(ally, &args, &Facts { world_form: false, own_global: false, ..fits(THONAR) }, 0)),
                Some((Code::Row, "133ba is no record of the native's class by the master files: the write is a faction's or an actor base's".to_owned()))
            );
            assert_eq!(why(s.judge(ally, &args, &fits(JAIL), 0)), None);
            // the reporter's own player is no faction; the shape is the row's
            assert_eq!(code(&s.judge(ally, &args, &Facts { kind: SubjectKind::Actor, ..fits(0x14) }, 0)), Some(Code::Row));
            assert_eq!(code(&s.judge(ally, &[Arg::Object(0xdb1)], &fits(JAIL), 0)), Some(Code::Args));
            assert_eq!(code(&s.judge(row("ActorBase", "SetEssential"), &[Arg::Number], &fits(THONAR), 0)), Some(Code::Args));
            // a base's flag is never forwarded: nobody owns the form to
            // forward it to (a faction's relation forwarded for the acting
            // player is an act, judged by its faction at the owner step)
            assert_eq!(refused_by(s.shape_forward(row("ActorBase", "SetEssential"), &[Arg::Bool], GUEST, THONAR, 0)), Some(Code::Row));
        }

        #[test]
        fn a_relation_write_a_host_forwards_for_the_acting_player_is_an_act_on_that_player() {
            // the host's run of a trigger the guest walked into: its write of a
            // faction's relation to the player's faction is the guest's own,
            // run on the guest's game (the platform forwards one only when it
            // names the player's faction, and the server checks that by the
            // files); a base's flag names no player and is never forwarded
            let mut s = ScriptCalls::default();
            for (cls, func, args) in rows() {
                let shaped = s.shape_forward(row(cls, func), &args, HOST, if cls == "ActorBase" { THONAR } else { JAIL }, 0);
                if cls == "Faction" {
                    assert!(matches!(shaped.map(|s| s.channel), Ok(Channel::Act)), "{cls}.{func}");
                } else {
                    assert_eq!(refused_by(shaped), Some(Code::Row), "{cls}.{func}");
                }
            }
        }

        #[test]
        fn a_forwarded_relation_goes_to_the_acting_players_game_only_toward_the_players_faction() {
            let mut s = ScriptCalls::default();
            let enemy = row("Faction", "SetEnemy");
            let args = [Arg::Object(0xdb1), Arg::Bool, Arg::Bool];
            let acting = Facts { sender: HOST, acting: GUEST, acting_other: true, player_relation: true, ..fits(JAIL) };
            let accepted = forwarded(&mut s, enemy, &args, &acting);
            let Verdict::Accept(a) = accepted else { panic!("refused: {accepted:?}") };
            assert_eq!((a.audience, a.relay_self, a.relay_cls, a.relay_fn, a.seq, a.keep), (Audience::Acting, JAIL, "Faction", "SetEnemy", 0, Keep::Nothing));
            assert_eq!(a.relay_args, &[0u8, 1, 2][..]);
            // a pair that names no player's faction is the world's
            assert_eq!(code(&forwarded(&mut s, enemy, &[Arg::Object(0x1bcc0), Arg::Bool, Arg::Bool], &Facts { player_relation: false, ..acting })), Some(Code::Row));
            // no other connected player acts
            assert_eq!(code(&forwarded(&mut s, enemy, &args, &Facts { acting_other: false, ..acting })), Some(Code::Owner));
        }

        #[test]
        fn writes_spend_the_record_rows_budget() {
            let mut s = ScriptCalls::default();
            let essential = row("ActorBase", "SetEssential");
            let f = fits(THONAR);
            for _ in 0..BURST_RECORD {
                assert!(matches!(s.judge(essential, &[Arg::Bool], &f, 0), Verdict::Record { .. }));
            }
            assert_eq!(code(&s.judge(essential, &[Arg::Bool], &f, 0)), Some(Code::Rate));
            assert!(matches!(s.judge(essential, &[Arg::Bool], &f, 1000), Verdict::Record { .. }));
        }
    }

    mod quest_marker {
        use super::*;
        use proptest::prelude::*;

        const AZURA: u32 = 0x92496;
        const BLEAK_FALLS: u32 = 0x16232;

        // the reporter's call of AddToMap(true) on a marker of the master
        // files, its cause a topic info whose quest the server holds live
        fn live_marker(self_id: u32) -> Facts {
            Facts { kind: SubjectKind::Record, marker: true, cause: Cause::TopicInfo, cause_live: true, ..hosted(self_id) }
        }

        fn add_to_map() -> Option<&'static Row> {
            row("ObjectReference", "AddToMap")
        }

        fn refused(v: Verdict) -> (Code, String) {
            match v {
                Verdict::Refuse(r) => (r.code, r.why),
                other => panic!("not refused: {other:?}"),
            }
        }

        #[test]
        fn the_row_is_an_everyone_row_kept_as_a_quest_marker_record() {
            let r = add_to_map();
            assert_eq!(
                r.map(|r| (r.kind, r.subject, r.owner, r.audience, r.relay, r.keep, r.staged)),
                Some((Kind::Everyone, Subject::SelfRef, Owner::Nobody, Audience::Everyone, Relay::Never, Keep::Record(RecordKind::Marker), false))
            );
            assert!(r.is_some_and(|r| matches!(channel_of(r), Ok(Channel::Record(RecordKind::Marker)))));
            // every other everyone row keeps its refusal: every seat runs it
            for other in live().filter(|r| r.kind == Kind::Everyone && r.keep == Keep::Nothing) {
                let refused = channel_of(other).err();
                assert!(refused.is_some_and(|r| r.code == Code::Row && r.why.starts_with("an everyone row")), "{}.{}", other.cls, other.func);
            }
        }

        #[test]
        fn a_live_cause_on_a_marker_is_recorded_with_no_sequence() {
            let mut s = ScriptCalls::default();
            assert_eq!(s.judge(add_to_map(), &[Arg::Bool], &live_marker(AZURA), 0), Verdict::Record { subject: AZURA, seq: 0, kind: RecordKind::Marker });
            // every cause kind, from any reporter (no epoch, no host read): a
            // guest's scene fragment, a quest's fragment at a stale epoch
            let scene = Facts { sender: GUEST, owner: 0, cause: Cause::Scene, ..live_marker(BLEAK_FALLS) };
            assert_eq!(s.judge(add_to_map(), &[Arg::Bool], &scene, 0), Verdict::Record { subject: BLEAK_FALLS, seq: 0, kind: RecordKind::Marker });
            let quest = Facts { epoch: 9, cause: Cause::Quest, ..live_marker(BLEAK_FALLS) };
            assert_eq!(s.judge(add_to_map(), &[Arg::Bool], &quest, 0), Verdict::Record { subject: BLEAK_FALLS, seq: 0, kind: RecordKind::Marker });
            // no object's sequence moves
            assert_eq!((s.seq_of(AZURA), s.seq_of(BLEAK_FALLS)), (0, 0));
        }

        #[test]
        fn a_marker_needs_a_marker_a_cause_and_a_live_quest() {
            let mut s = ScriptCalls::default();
            let row = add_to_map();
            let (not_marker, why) = refused(s.judge(row, &[Arg::Bool], &Facts { marker: false, ..live_marker(PILLAR) }, 0));
            assert_eq!(not_marker, Code::Row);
            assert!(why.starts_with("aa8cb is no map marker by the master files"), "{why}");
            assert_eq!(
                refused(s.judge(row, &[Arg::Bool], &Facts { cause: Cause::None, ..live_marker(AZURA) }, 0)),
                (Code::Owner, "no fragment cause: the calling script is attached to no quest, topic info or scene of the game files".to_owned())
            );
            assert_eq!(
                refused(s.judge(row, &[Arg::Bool], &Facts { cause_live: false, ..live_marker(AZURA) }, 0)),
                (Code::Owner, "the calling topic info's quest is not live for the reporter (no run, stage or start the server holds)".to_owned())
            );
            // the reporter's own player is no marker's subject
            assert_eq!(code(&s.judge(row, &[Arg::Bool], &Facts { kind: SubjectKind::Actor, ..live_marker(0x14) }, 0)), Some(Code::Row));
            // the shape: one Bool, the travel flag
            assert_eq!(code(&s.judge(row, &[], &live_marker(AZURA), 0)), Some(Code::Args));
            assert_eq!(code(&s.judge(row, &[Arg::Number], &live_marker(AZURA), 0)), Some(Code::Args));
        }

        #[test]
        fn markers_spend_the_record_rows_budget() {
            let mut s = ScriptCalls::default();
            let row = add_to_map();
            let f = live_marker(AZURA);
            for _ in 0..BURST_RECORD {
                assert!(matches!(s.judge(row, &[Arg::Bool], &f, 0), Verdict::Record { .. }));
            }
            assert_eq!(code(&s.judge(row, &[Arg::Bool], &f, 0)), Some(Code::Rate));
            // the actions' budget is the actions' own
            assert!(matches!(s.judge(super::row("ObjectReference", "PlayAnimation"), &[Arg::String], &hosted(PILLAR), 0), Verdict::Accept(_)));
            // a second later, the record rows' own refill
            assert!(matches!(s.judge(row, &[Arg::Bool], &f, 1000), Verdict::Record { .. }));
        }

        proptest! {
            // the marker's owner step over any facts: recorded with no
            // sequence exactly when the subject is a marker, the cause one
            // of the three and its quest live, and never the reporter's own
            // player; any other verdict a refusal by row or owner
            #[test]
            fn recorded_iff_a_marker_with_a_live_cause(
                self_id in prop_oneof![Just(AZURA), Just(BLEAK_FALLS), Just(0x14u32), 1u32..0xff00_0000],
                sender in prop_oneof![Just(HOST), Just(GUEST)],
                epoch in 0u32..5,
                kind in prop_oneof![Just(SubjectKind::Unknown), Just(SubjectKind::WorldObject), Just(SubjectKind::Record), Just(SubjectKind::DoorOrContainer), Just(SubjectKind::Actor)],
                marker in any::<bool>(),
                cause in prop_oneof![Just(Cause::None), Just(Cause::Quest), Just(Cause::TopicInfo), Just(Cause::Scene)],
                cause_live in any::<bool>(),
                travel in any::<bool>(),
            ) {
                let _ = travel;
                let mut s = ScriptCalls::default();
                let facts = Facts { sender, epoch, kind, marker, cause, cause_live, ..hosted(self_id) };
                let takes = self_id != 0x14 && marker && cause != Cause::None && cause_live;
                match s.judge(add_to_map(), &[Arg::Bool], &facts, 0) {
                    Verdict::Record { subject, seq, kind: RecordKind::Marker } => {
                        prop_assert!(takes);
                        prop_assert_eq!((subject, seq), (self_id, 0));
                        prop_assert_eq!(s.seq_of(self_id), 0);
                    }
                    Verdict::Refuse(r) => {
                        prop_assert!(!takes);
                        prop_assert!(matches!(r.code, Code::Row | Code::Owner), "{:?}", r.code);
                        let dash = !r.why.contains('\u{2014}');
                        prop_assert!(dash, "a refusal's words hold no em dash");
                    }
                    other => prop_assert!(false, "unexpected {:?}", other),
                }
            }
        }
    }
}
