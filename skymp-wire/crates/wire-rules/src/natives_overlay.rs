// The natives table's overlay (ADR-073 step 4; decision 5: the only hand
// data the table takes), included by natives_rules.rs. Each entry is decided
// (it cites the ADR row or D-number that sets its cells) or a stopgap (it
// names the rule that replaces it and the condition that deletes it), and
// sets only the cells the rules give otherwise; natives_rules::generate
// refuses any other. The live entries are the live table in its order, each
// with the comment natives_table.rs writes above its row. Since step 4's S4
// no entry sets an owner the rules ask (decision 6), and the hook cells hold
// what the platform's name lists held (natives::Hook, each code's decision 5
// line). Edit this file,
// then `cargo run -p wire-rules --bin natives-gen` writes the table;
// natives_rules.rs's generated-table test refuses a stale one.

/// Cited by ObjectReference.PlayAnimation, ObjectReference.PlayAnimationAndWait.
const ANIMATION: &str = "ADR-068 rung 2: an action row, the cell's host's, its graph event kept as the subject's lastAnimation (rung 7 retires it)";
/// Cited by Debug.SendAnimationEvent.
const STATIC_ANIMATION: &str = "ADR-068 rung 2: an action row on a static's first argument, the cell's host's";
/// Cited by ObjectReference.SetAnimationVariableBool, ObjectReference.SetAnimationVariableInt, ObjectReference.SetAnimationVariableFloat.
const VARIABLE: &str = "ADR-068 rung 2: an action row, the cell's host's; its variable kept on its subject";
/// Cited by ObjectReference.AddItem, ObjectReference.RemoveItem, ObjectReference.GetItemCount.
const OWN_INVENTORY: &str = "ADR-068 rung 5: the player's own inventory, its own seat's, kept as its own record";
/// Cited by ObjectReference.Enable, ObjectReference.EnableNoWait, ObjectReference.Disable, ObjectReference.DisableNoWait, ObjectReference.Delete.
const REF_STATE: &str = "ADR-068 rung 4, amendment B: the ref state's record, the cell's host's, never relayed as an action";
/// Cited by ObjectReference.PlaceAtMe, ObjectReference.PlaceActorAtMe.
const PLACEMENT: &str = "ADR-068 rung 4, amendment B (the same plan's section 1(a)): the placements' record, the cell's host's, a state row until ADR-073 decision 13's placement";
/// Cited by ObjectReference.MoveTo, ObjectReference.SetOpen, ObjectReference.Lock, ObjectReference.SetLockLevel, ObjectReference.Activate, ObjectReference.SetDestroyed, ObjectReference.DamageObject.
const FLIP_OBJECT: &str = "ADR-068 rung 2's flip (6.3): a world object's state row, the cell's host's, never relayed as an action";
/// Cited by Actor.Kill, Actor.KillSilent, Actor.Resurrect.
const FLIP_ACTOR: &str = "ADR-068 rung 2's flip (6.3): an actor's state row, its simulator's, never relayed as an action";
/// Cited by Quest.SetCurrentStageID, Quest.Start, Quest.Stop, GlobalVariable.SetValue, ReferenceAlias.ForceRefTo.
const NOBODYS: &str = "ADR-068 rung 5's flip: nobody's, every seat runs it";
/// Cited by Game.GetPlayer.
const SEATS_OWN: &str = "ADR-068 rung 2 and rung 5's acting scope: the seat's own, never sent";
/// Cited by ObjectReference.ProcessTrapHit.
const TRAP_HIT: &str = "ADR-068: a trap's hit, the hit actor's simulator's, kept as its death evidence";
/// Cited by ObjectReference.SetMotionType, ObjectReference.ApplyHavokImpulse.
const TRAP_MOTION: &str = "ADR-068: a trap body's motion, its toucher's, a firing's look alone";
/// Cited by Actor.SetFactionRank, Actor.ModFactionRank, Actor.RemoveFromFaction, Actor.RemoveFromAllFactions, Actor.SetCrimeFaction, Actor.SetRelationshipRank.
const STANDING: &str = "ADR-068 rung 4, amendment B: an NPC's standing, its simulator's, kept as its record";
/// Cited by Faction.SetAlly, Faction.SetEnemy, Faction.SetReaction, ActorBase.SetEssential.
const WORLD_FORMS: &str = "ADR-068's one script system and ADR-063: a form nobody owns is the world's, so a script's write to it is reported by the game that made it, kept as the world's record and run on every other game";
/// Cited by ObjectReference.ClearDestruction.
const DESTRUCTION_WRITE: &str = "ADR-068 and ADR-063: a reference's destruction record moves back by its owner's word, the cell's host's, kept as the record and run on every other listener as the same native";
/// Cited by ObjectReference.Reset.
const CONTENTS_RESET: &str = "ADR-095 decision 4 and ADR-068: a container's contents are the server's record, so its owner's Reset (a script's, or the cell's reset pass on the cell's host) is kept as the contents record and the server rolls the container again from its base's lists";
/// Cited by Game.TeachWord.
const WALL_WORD: &str = "ADR-063, ADR-068 and ADR-086: the word a script teaches is the player's own record, the act its acting scope's player's: reported by that player's game for its own act, or forwarded by the cell's host for a guest's, bounded by the calling script's attachments as every own row is";
/// Cited by Actor.SetActorValue.
const AI_VARIABLES: &str = "ADR-062's SetAV row as amended: an NPC's AI variables, its simulator's, kept as its record so they follow the actor to the next game that simulates it (ADR-068 rung 4's state rows)";
/// Cited by ReferenceAlias.Clear.
const ALIAS_CLEAR: &str =
    "ADR-068 rung 4: nobody's, beside ForceRefTo, every seat runs it";
/// Cited by Sound.Play.
const TRIGGER_SOUND: &str = "ADR-068: a trigger's sound in its firing, the cell's host's, a look alone";
/// Cited by ObjectReference.CreateDetectionEvent.
const TRIGGER_NOISE: &str = "ADR-068: a trigger's noise in its firing, a look alone, relayed to the cell's host";
/// Cited by Actor.SetRace, Actor.AddSpell, Actor.RemoveSpell, Actor.AddShout, Actor.RemoveShout, Actor.EquipItem.
const PLAYER_OWN: &str = "ADR-068 rung 5: the player's own, its own seat's, kept as its own record";
/// Cited by Actor.ChangeHeadPart.
const HEAD_PART: &str = "ADR-068 rung 5: the player's own head part, its own seat's, kept as its own record";
/// The spec's New 1 stopgap's replacing rule.
const SINK: &str = "the singleton sink evidence: a native that writes the player singleton's own state takes the acting seat's skip by its sink, never by its name";
/// Its deleting condition.
const SINK_DELETES: &str = "when a trace reads the native's sink and the rule keys on it";
/// The screen's stopgap (ADR-063: a scene runs on one game, so what its own
/// fragment renders on that game's player's screen is put on the screen of
/// every player in its place): its replacing rule.
const SCREEN_SINK: &str = "the singleton sink evidence: a native whose sink is its game's own player's screen (the image space, the camera, the controller's rumble, the HUD's message boxes and notifications, the player's controls) takes the acting seat's skip and the place channel by its sink, never by its name";
/// Cited by Sound.StopInstance and Sound.SetInstanceVolume.
const SOUND_INSTANCE: &str = "ADR-086's act (Audience::Acting): a sound instance is the int Sound.Play returned on the seat whose script played it, every other seat playing its own, so its stop and its volume run where that script runs and are never sent to the acting player's game";

/// The scene starts' stopgap (the V-scene hook): its replacing rule.
const SCENE_CLAIM: &str = "step 5a's scene row (ADR-073 decision 6: the seat that started a scene, the stage's cause seat, claims its actors for its life)";
/// Its deleting condition.
const SCENE_CLAIM_DELETES: &str = "at 5a's scene row, when the cause seat's start claims the scene and the other seats skip theirs";

/// AddToMap's quest marker (step 4's S6): its replacing rule.
const QUEST_MARKERS: &str = "step 1's quest record (ADR-073 decision 2 (c): the markers are the quest record's): a quest-owned marker kept on its quest's record and shown to everyone the quest is shown to";
/// Its deleting condition.
const QUEST_MARKERS_DELETES: &str = "when step 1's quest record holds the quest's markers and serves them at a login and to a late joiner";

/// An actor's look rows (the Undead FX build, merged over step 4).
const ACTOR_LOOK: &str = "ADR-060 as amended and ADR-068 decision 6: an actor's own look, which the script its simulator runs makes, relayed to its listeners as the same native; its owner asked (ADR-073 decision 6), the actor's simulator, or a dead thrall's reanimate caster for the ash window";
/// The five a watcher keeps.
const ACTOR_LOOK_KEPT: &str = "ADR-060 as amended: an actor's own look, its simulator's, relayed as the same native and kept as the actor's look (wire-rules actor_looks), served with its create word";

/// A push onto another player's figure: its replacing rule.
const PUSH_FIGURE: &str = "ADR-073 decision 6's owner asked of the pushed actor (the row's subject its target, Subject::Arg0Method): a player's figure answered by its pusher's seat for the throw, a knocked NPC by the seat whose cause moved it (the live-body kind's claim)";
/// Its deleting condition.
const PUSH_FIGURE_DELETES: &str = "when owner_of answers a knock's cause seat and the row is unstaged with its target the subject";
/// Cited by Form.RegisterForAnimationEvent, Form.UnregisterForAnimationEvent.
const PLAYER_GRAPH: &str = "ADR-086's one script channel and ADR-063: a player's body, and so its animation graph, is its own game's, so a script another seat runs for that player has its registration on the player made on that game too";
/// Cited by GlobalVariable.GetValue.
const ACTING_GLOBAL: &str = "ADR-063 and ADR-086: a player's own global is that player's, so a script another game runs for the player reads the player's value, which that game holds with the player's figure (R2)";
/// Cited by Actor.IsInCombat.
const FIGURE_COMBAT: &str = "ADR-063: one engine owns each actor's combat, so whether a player is in combat is computed by the game that runs the actors fighting it (R2), and a script that game runs for the player reads it there";
/// Cited by Actor.HasLOS.
const PLAYER_LOOK: &str = "ADR-086's look: a player's look is its own game's camera (R3), so a script another seat runs for that player asks that game through the server and answers from its reply";

/// StorageUtil's reads (PapyrusUtil's StorageUtil.psc): a value keyed on a
/// form, kept in this game's SKSE co-save and answered from it, which no
/// channel carries, so the read is this seat's alone. Its replacing rule.
const STORAGE_UTIL: &str = "a channel that carries StorageUtil's values keyed on a form with that form's own record, as ADR-065 decision 5's hand-off carries an object's script state";
/// Its deleting condition.
const STORAGE_UTIL_DELETES: &str = "when a script outside the mods that wrap StorageUtil calls one of its natives, which the census of the deployed scripts' calls refuses until that channel is decided";

/// Cited by NiOverride's and CharGen's writes on a character.
const RACEMENU_LOOK: &str = "ADR-026: where RaceMenu is present a player's look is the one record of its face and body, taken whole from the preset its client saves at the menu's close, so a RaceMenu script's write is the character's state, its owner asked, never relayed as itself";
/// Cited by CharGen.SaveCharacterPreset.
const RACEMENU_PRESET_FILE: &str = "ADR-026 and ADR-073 decision 5 (a): a preset's save writes a file under this game's SKSE plugin folder, the seat's own, from which its client takes the player's look; the call itself is never sent";
/// Cited by NiOverride.EnableTintTextureCache, NiOverride.ReleaseTintTextureCache.
const TINT_CACHE: &str = "ADR-073 decision 5 (a)'s declared R3 set: a cache of this game's renderer held across frequent dye edits, the screen's, never sent";

/// powerofthree's reads of a reference's items into a new array
/// (PO3_SKSEFunctions.psc): a read that changes nothing, by its result,
/// under the rules' replacing rule for a read. Its deleting condition.
const ARRAY_READ_DELETES: &str = "when the batched AddChange trace reads no change for the native, so the rules take it as a read by its effects";
/// AddKeywordToForm (PO3_SKSEFunctions.psc): a keyword added to a form
/// nobody owns, on this game alone. Its replacing rule.
const FORM_KEYWORD: &str = "the world forms' record (a script's write to a form nobody owns reported by the game that made it, kept as the world's record and run on every other game, as Faction.SetAlly's), the keyword's form its subject";
/// Its deleting condition.
const FORM_KEYWORD_DELETES: &str = "when a script outside the mods that wrap AddKeywordToForm calls it, which the census of the deployed scripts' calls refuses until the world's record takes it";
/// Cited by PO3_SKSEFunctions.UpdateCrosshairs.
const CROSSHAIR: &str = "ADR-073 decision 5 (a)'s declared R3 set: this game's crosshair, the screen's, never sent";

/// Cited by ConsoleUtil.SetSelectedReference, DbSKSEFunctions.SetClipBoardText.
const SEAT_CONSOLE: &str = "ADR-073 decision 5 (a)'s declared R3 set: the console's selected reference and the system clipboard are this seat's own, never sent";
/// Cited by PapyrusUtilEx.RemoveFromArray, ResizeArray, SliceArrayOnto.
const SCRIPT_ARRAY: &str = "ADR-065 decision 5: an array property of a script attached to an object is that script's own variable, edited in place on this game and carried with the object's script record as any assignment is, so the call itself is never sent";
/// A console command (ConsoleUtil.ExecuteCommand,
/// DbSKSEFunctions.ExecuteConsoleCommand) runs on this game alone and can
/// change anything. Its replacing rule.
const CONSOLE_COMMAND: &str = "each command's own row: a command a calling script runs, read from its text and judged as the natives it stands for";
/// Its deleting condition.
const CONSOLE_COMMAND_DELETES: &str = "when every console command a deployed script runs is judged by its own row, which the census of the deployed scripts' calls makes due by refusing a caller whose commands are unread";

/// Cited by Intuitive Dragon Ride Control's settings, key mapping and display.
const RIDE_SETTINGS: &str = "ADR-073 decision 5 (a)'s declared R3 set: Dragon Ride Control's settings, key mapping and display in this game's plugin (its script's MCM interface, initialization and display sections), the player's own configuration as an MCM's settings are, never sent";
/// Cited by its ride commands that take a destination.
const RIDE_DESTINATION: &str = "ADR-073 decision 6 (a mount is its rider's for the ride, ending at a dismount): a ride command drives the dragon the calling game's player rides, the rider's own ride run on its own game, and the reference it takes is the ride's destination, not its subject";

/// Every overlay entry: the live table's sixty-one rows in its order (rung
/// 5's fifty, the two scene starts, AddToMap's quest marker, then the Undead
/// FX build's eight look rows of an actor), then the derived rows' decided
/// cells and stopgaps.
pub const OVERLAY: &[Entry] = &[
    Entry {
        native: "ObjectReference.PlayAnimation",
        class: Class::Decided { cites: ANIMATION },
        live: true,
        note: &[
            "the actions: relayed to the subject's listeners as the row's relay",
            "native, the graph variables' kept on the subject as well",
        ],
        cells: &[Cell::Keep(Keep::Last)],
    },
    Entry {
        native: "ObjectReference.PlayAnimationAndWait",
        class: Class::Decided { cites: ANIMATION },
        live: true,
        note: &[],
        cells: &[Cell::Keep(Keep::Last)],
    },
    Entry {
        native: "Debug.SendAnimationEvent",
        class: Class::Decided { cites: STATIC_ANIMATION },
        live: true,
        note: &[],
        cells: &[],
    },
    Entry {
        native: "ObjectReference.SetAnimationVariableBool",
        class: Class::Decided { cites: VARIABLE },
        live: true,
        note: &[],
        cells: &[Cell::Keep(Keep::Variable)],
    },
    Entry {
        native: "ObjectReference.SetAnimationVariableInt",
        class: Class::Decided { cites: VARIABLE },
        live: true,
        note: &[],
        cells: &[Cell::Keep(Keep::Variable)],
    },
    Entry {
        native: "ObjectReference.SetAnimationVariableFloat",
        class: Class::Decided { cites: VARIABLE },
        live: true,
        note: &[],
        cells: &[Cell::Keep(Keep::Variable)],
    },
    Entry {
        native: "ObjectReference.AddItem",
        class: Class::Decided { cites: OWN_INVENTORY },
        live: true,
        note: &[
            "the flip's state rows: the object's record carries them (rung 4: the",
            "ref state's five and the placements' two kept as their subject's",
            "record, the rest still carried by the change form or a typed verb).",
            "a script's AddItem and RemoveItem on the seat's own",
            "player (its subject 0x14) are that player's own inventory record, R2,",
            "judged by wire-rules player_own with no bound (a quest's reward fires",
            "every time, a leveled one or a count its script computes among them);",
            "on any other subject they are the counted state rows they were, with",
            "no channel (record_owner's E_SCRIPTCALL_ROW)",
        ],
        cells: &[Cell::Keep(Keep::Record(RecordKind::PlayerOwn)), Cell::Hook(Hook::LeveledLanding)],
    },
    Entry {
        native: "ObjectReference.RemoveItem",
        class: Class::Decided { cites: OWN_INVENTORY },
        live: true,
        note: &[],
        cells: &[Cell::Keep(Keep::Record(RecordKind::PlayerOwn))],
    },
    Entry {
        native: "ObjectReference.Enable",
        class: Class::Decided { cites: REF_STATE },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::RefState))],
    },
    Entry {
        native: "ObjectReference.EnableNoWait",
        class: Class::Decided { cites: REF_STATE },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::RefState))],
    },
    Entry {
        native: "ObjectReference.Disable",
        class: Class::Decided { cites: REF_STATE },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::RefState))],
    },
    Entry {
        native: "ObjectReference.DisableNoWait",
        class: Class::Decided { cites: REF_STATE },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::RefState))],
    },
    Entry {
        native: "ObjectReference.Delete",
        class: Class::Decided { cites: REF_STATE },
        live: true,
        note: &[],
        cells: &[Cell::Keep(Keep::Record(RecordKind::RefState)), Cell::Hook(Hook::HelperDelete)],
    },
    Entry {
        native: "ObjectReference.PlaceAtMe",
        class: Class::Decided { cites: PLACEMENT },
        live: true,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::State), Cell::Hook(Hook::EffectHelper)],
    },
    Entry {
        native: "ObjectReference.PlaceActorAtMe",
        class: Class::Decided { cites: PLACEMENT },
        live: true,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::State)],
    },
    Entry {
        native: "ObjectReference.MoveTo",
        class: Class::Decided { cites: FLIP_OBJECT },
        live: true,
        note: &[],
        cells: &[],
    },
    Entry {
        native: "ObjectReference.SetOpen",
        class: Class::Decided { cites: FLIP_OBJECT },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "ObjectReference.Lock",
        class: Class::Decided { cites: FLIP_OBJECT },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "ObjectReference.SetLockLevel",
        class: Class::Decided { cites: FLIP_OBJECT },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "ObjectReference.Activate",
        class: Class::Decided { cites: FLIP_OBJECT },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Hook(Hook::ActingActivation)],
    },
    Entry {
        native: "ObjectReference.SetDestroyed",
        class: Class::Decided { cites: FLIP_OBJECT },
        live: true,
        note: &[
            "Also its owner's write to the reference's destruction record (the",
            "destroyed flag set or lifted, wire-rules destruction's write), relayed to",
            "the reference's other listeners as the same native; a trap family's call,",
            "which every seat runs, still reaches DestructionStage's report by its hook",
        ],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::Destruction)), Cell::Hook(Hook::TrapDestroyed)],
    },
    Entry {
        native: "ObjectReference.DamageObject",
        class: Class::Decided { cites: FLIP_OBJECT },
        live: true,
        note: &[],
        cells: &[],
    },
    Entry {
        native: "Actor.Kill",
        class: Class::Decided { cites: FLIP_ACTOR },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Hook(Hook::DeathReport)],
    },
    Entry {
        native: "Actor.KillSilent",
        class: Class::Decided { cites: FLIP_ACTOR },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Hook(Hook::DeathReport)],
    },
    Entry {
        native: "Actor.Resurrect",
        class: Class::Decided { cites: FLIP_ACTOR },
        live: true,
        note: &[],
        cells: &[],
    },
    Entry {
        native: "Quest.SetCurrentStageID",
        class: Class::Decided { cites: NOBODYS },
        live: true,
        note: &[
            "the flip's everyone rows: nobody owns them, every seat runs them (rung 5)",
        ],
        cells: &[Cell::Hook(Hook::QuestStage)],
    },
    Entry {
        native: "Quest.Start",
        class: Class::Decided { cites: NOBODYS },
        live: true,
        note: &[],
        cells: &[Cell::Hook(Hook::QuestStart)],
    },
    Entry {
        native: "Quest.Stop",
        class: Class::Decided { cites: NOBODYS },
        live: true,
        note: &[],
        cells: &[Cell::Hook(Hook::QuestStop)],
    },
    Entry {
        native: "GlobalVariable.SetValue",
        class: Class::Decided { cites: NOBODYS },
        live: true,
        note: &[],
        cells: &[Cell::Hook(Hook::PlayerGlobal)],
    },
    Entry {
        native: "ReferenceAlias.ForceRefTo",
        class: Class::Decided { cites: NOBODYS },
        live: true,
        note: &[],
        cells: &[Cell::Hook(Hook::AliasFill)],
    },
    Entry {
        native: "Game.GetPlayer",
        class: Class::Decided { cites: SEATS_OWN },
        live: true,
        note: &[
            "local: the seat's own (rung 5 adds the acting player's scope)",
        ],
        cells: &[Cell::Hook(Hook::ActingReturn)],
    },
    Entry {
        native: "ObjectReference.ProcessTrapHit",
        class: Class::Decided { cites: TRAP_HIT },
        live: true,
        note: &[
            "ADR-068 (traps follow the interaction): a trap's hit is the hit",
            "actor's own seat's (its self, the hit actor, owned there alone, so a",
            "non-owner's copy skips it), and a trap body's motion is the seat whose",
            "firing moved it; appended so no earlier row's place moves. The hit's",
            "owner reports it, kept as the actor's death evidence (Keep::Evidence;",
            "a blade kill after its",
            "trigger's 30 s was refused)",
        ],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Evidence)],
    },
    Entry {
        native: "ObjectReference.SetMotionType",
        class: Class::Decided { cites: TRAP_MOTION },
        live: true,
        note: &[],
        cells: &[Cell::Look(Look::Only), Cell::Hook(Hook::TrapMotion)],
    },
    Entry {
        native: "ObjectReference.ApplyHavokImpulse",
        class: Class::Decided { cites: TRAP_MOTION },
        live: true,
        note: &[],
        cells: &[Cell::Look(Look::Only), Cell::Hook(Hook::TrapImpulse)],
    },
    Entry {
        native: "Actor.SetFactionRank",
        class: Class::Decided { cites: STANDING },
        live: true,
        note: &[
            "ADR-068 rung 4 (the state rows, amendment B): an NPC's standing, its",
            "simulator's, kept as its record (W3: the server's half and T2 this",
            "rung, no observe point on a seat; the player's own 0x14 refused until",
            "rung 5);",
            "AddToFaction is Papyrus over SetFactionRank, no native of its own. Then",
            "the alias's clear, nobody's like ForceRefTo, which every seat",
            "runs and AliasFill 79 carries. Appended so no earlier row's place moves",
        ],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::Standing))],
    },
    Entry {
        native: "Actor.ModFactionRank",
        class: Class::Decided { cites: STANDING },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::Standing))],
    },
    Entry {
        native: "Actor.RemoveFromFaction",
        class: Class::Decided { cites: STANDING },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::Standing))],
    },
    Entry {
        native: "Actor.RemoveFromAllFactions",
        class: Class::Decided { cites: STANDING },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::Standing))],
    },
    Entry {
        native: "Actor.SetCrimeFaction",
        class: Class::Decided { cites: STANDING },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::Standing))],
    },
    Entry {
        native: "Actor.SetRelationshipRank",
        class: Class::Decided { cites: STANDING },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::Standing))],
    },
    Entry {
        native: "ReferenceAlias.Clear",
        class: Class::Decided { cites: ALIAS_CLEAR },
        live: true,
        note: &[],
        cells: &[Cell::Hook(Hook::AliasFill)],
    },
    Entry {
        native: "Sound.Play",
        class: Class::Decided { cites: TRIGGER_SOUND },
        live: true,
        note: &[
            "ADR-068:",
            "a trap family trigger's sound during its firing, a look",
            "alone, never an action on its own (outside a look the platform counts",
            "it local and queues nothing); its subject is its source, the first",
            "argument, and its self the Sound (Subject::Arg0Method); FunctionsDump's",
            "Play(ObjectReference akSource), a member native returning the instance.",
            "Appended so no earlier row's place moves",
        ],
        cells: &[Cell::Look(Look::Only)],
    },
    Entry {
        native: "ObjectReference.CreateDetectionEvent",
        class: Class::Decided { cites: TRIGGER_NOISE },
        live: true,
        note: &[
            "the trigger script's CreateDetectionEvent during its firing (SoundTrap's",
            "op 23 on itself):",
            "a look alone, relayed to the cell's host alone",
            "(the NPCs' simulator), its akOwner the reporter's figure where the call",
            "named the reporter's own player, so a guest's bone alarm still wakes",
            "the NPCs the host simulates; FunctionsDump's CreateDetectionEvent(Actor",
            "akOwner, Int aiSoundLevel). Appended so no earlier row's place moves",
        ],
        cells: &[Cell::Kind(natives::Kind::Action), Cell::Audience(Audience::Host), Cell::Look(Look::Only)],
    },
    Entry {
        native: "Actor.SetRace",
        class: Class::Decided { cites: PLAYER_OWN },
        live: true,
        note: &[
            "ADR-068 rung 5:",
            "the six natives a per-player",
            "quest's scripts change their own player by (the vampire's twin, cure",
            "and stage abilities, the werewolf's beast form, its abilities, howl",
            "and skin), each a state row on the seat's own player alone",
            "(Owner::Player, its subject 0x14), kept as the player's own record and",
            "judged by wire-rules player_own (the bound, the twin rule, the",
            "overlay); FunctionsDump's SetRace(Race akRace), AddSpell(SPELL",
            "akSpell, Bool abVerbose), RemoveSpell(SPELL akSpell), AddShout(Shout",
            "akShout), RemoveShout(Shout akShout) and EquipItem(Form akItem, Bool",
            "abPreventRemoval, Bool abSilent). Appended so no earlier row's place",
            "moves",
        ],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::PlayerOwn))],
    },
    Entry {
        native: "Actor.AddSpell",
        class: Class::Decided { cites: PLAYER_OWN },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::PlayerOwn))],
    },
    Entry {
        native: "Actor.RemoveSpell",
        class: Class::Decided { cites: PLAYER_OWN },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::PlayerOwn))],
    },
    Entry {
        native: "Actor.AddShout",
        class: Class::Decided { cites: PLAYER_OWN },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::PlayerOwn))],
    },
    Entry {
        native: "Actor.RemoveShout",
        class: Class::Decided { cites: PLAYER_OWN },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::PlayerOwn))],
    },
    Entry {
        native: "Actor.EquipItem",
        class: Class::Decided { cites: PLAYER_OWN },
        live: true,
        note: &[],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::PlayerOwn))],
    },
    Entry {
        native: "Actor.ChangeHeadPart",
        class: Class::Decided { cites: HEAD_PART },
        live: true,
        note: &[
            "ADR-068 rung 5: a seventh player's own row in the",
            "six's shape, a script's swap of its own player's head part (a",
            "race's eyes for another's), judged by wire-rules player_own",
            "(the bound, the head part valid for the recorded race) and recorded on",
            "the look; FunctionsDump's ChangeHeadPart(HeadPart hPart). Appended so",
            "no earlier row's place moves",
        ],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::PlayerOwn))],
    },
    // ADR-073: the two natives that
    // start a scene, whose call inside a scope rooted at a relay the seam
    // counts and runs until step 5a's scene claim, the hook that replaces the
    // platform's own list of them (step 4's S4); creations, judged as state
    // rows, their row never sent
    Entry {
        native: "Scene.Start",
        class: Class::Stopgap { replaced_by: SCENE_CLAIM, deletes: SCENE_CLAIM_DELETES },
        live: true,
        note: &[
            "scene starts (ADR-073, the stage's cause seat owns a",
            "scene a fragment starts): Scene's Start() and ForceStart(), creations",
            "judged as state rows and never sent, whose call inside a scope rooted",
            "at a relay the platform counts and runs (their hook) until step 5a's",
            "scene row claims the scene's actors for its starting seat.",
            "Appended so no earlier row's place moves",
        ],
        cells: &[Cell::Hook(Hook::SceneStart)],
    },
    Entry {
        native: "Scene.ForceStart",
        class: Class::Stopgap { replaced_by: SCENE_CLAIM, deletes: SCENE_CLAIM_DELETES },
        live: true,
        note: &[],
        cells: &[Cell::Hook(Hook::SceneStart)],
    },
    // step 4's S6: a quest script's
    // AddToMap, the map-markers record's report from every seat that runs it,
    // a stopgap until step 1's quest record holds the quest's own markers
    Entry {
        native: "ObjectReference.AddToMap",
        class: Class::Stopgap { replaced_by: QUEST_MARKERS, deletes: QUEST_MARKERS_DELETES },
        live: true,
        note: &[
            "ADR-073 step 4's S6: a quest script's",
            "AddToMap reveals its marker on the map of everyone the quest is shown",
            "to. An everyone row every seat that runs it reports, judged by its",
            "cause (a quest's, a topic info's or a scene's script whose quest the",
            "server holds live) and its subject (a map marker by the master files),",
            "recorded on the map-markers record",
            "and relayed live as AddToMap. Appended so no earlier row's place moves",
        ],
        cells: &[
            Cell::Kind(natives::Kind::Everyone),
            Cell::Owner(natives::Owner::Nobody),
            Cell::Audience(Audience::Everyone),
            Cell::Relay(Relay::Never),
            Cell::Keep(Keep::Record(RecordKind::Marker)),
            Cell::Scoped(Scoped::Runs),
        ],
    },
    Entry {
        native: "EffectShader.Play",
        class: Class::Decided { cites: ACTOR_LOOK_KEPT },
        live: true,
        note: &[
            "ADR-060's amendment, the reanimate looks:",
            "an actor's own looks, which the",
            "script its simulator runs makes (decision 6), relayed to its listeners",
            "as the same native; an effect form's subject is its first argument and",
            "its self the form (Subject::Arg0Method). Kept as the actor's look and",
            "served with its create word. Appended so no earlier row's",
            "place moves",
        ],
        cells: &[Cell::Keep(Keep::Look(natives::LookKeep::ShaderPlay)), Cell::Look(Look::Never)],
    },
    Entry {
        native: "EffectShader.Stop",
        class: Class::Decided { cites: ACTOR_LOOK_KEPT },
        live: true,
        note: &[
        ],
        cells: &[Cell::Keep(Keep::Look(natives::LookKeep::ShaderStop)), Cell::Look(Look::Never)],
    },
    Entry {
        native: "VisualEffect.Play",
        class: Class::Decided { cites: ACTOR_LOOK_KEPT },
        live: true,
        note: &[
        ],
        cells: &[Cell::Keep(Keep::Look(natives::LookKeep::EffectPlay)), Cell::Look(Look::Never)],
    },
    Entry {
        native: "VisualEffect.Stop",
        class: Class::Decided { cites: ACTOR_LOOK_KEPT },
        live: true,
        note: &[
        ],
        cells: &[Cell::Keep(Keep::Look(natives::LookKeep::EffectStop)), Cell::Look(Look::Never)],
    },
    Entry {
        native: "Actor.SetEyeTexture",
        class: Class::Decided { cites: ACTOR_LOOK_KEPT },
        live: true,
        note: &[
        ],
        cells: &[Cell::Kind(natives::Kind::Action), Cell::Audience(Audience::Listeners), Cell::Keep(Keep::Look(natives::LookKeep::Eyes))],
    },
    Entry {
        native: "Actor.SetAlpha",
        class: Class::Decided { cites: ACTOR_LOOK },
        live: true,
        note: &[
            "vanilla ReanimateAshPile's TurnToAsh: the disintegrate shader above, then",
            "SetAlpha, SetCriticalStage and AttachAshPile, a one-shot each, kept",
            "nowhere (a replay at every 3D load would repeat it)",
        ],
        cells: &[Cell::Kind(natives::Kind::Action), Cell::Audience(Audience::Listeners)],
    },
    Entry {
        native: "Actor.SetCriticalStage",
        class: Class::Decided { cites: ACTOR_LOOK },
        live: true,
        note: &[
        ],
        cells: &[Cell::Kind(natives::Kind::Action), Cell::Audience(Audience::Listeners)],
    },
    Entry {
        native: "Actor.AttachAshPile",
        class: Class::Decided { cites: ACTOR_LOOK },
        live: true,
        note: &[
        ],
        cells: &[Cell::Kind(natives::Kind::Action), Cell::Audience(Audience::Listeners)],
    },
    // ADR-062's BlockActivation row ("no hook
    // (host-local)": the engine's own gate on each seat), a declared per-seat
    // cell (ADR-073 decision 5 (a); the spec's New 3)
    Entry {
        native: "ObjectReference.BlockActivation",
        class: Class::Decided { cites: "ADR-062: no hook, host-local, the engine's own gate on each seat; a declared per-seat cell (ADR-073 decision 5 (a))" },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local), Cell::Owner(natives::Owner::Player), Cell::Relay(Relay::Never), Cell::Scoped(Scoped::Runs)],
    },
    // the spec's New 1: the player's own state written by a member native, which
    // inside another player's acting scope runs on the acting seat alone, as a
    // static on no object does by its subject; a stopgap until the native's
    // sink names it
    Entry {
        native: "Faction.SetPlayerEnemy",
        class: Class::Stopgap { replaced_by: SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::ActingSeatAlone)],
    },
    Entry {
        native: "Faction.SetPlayerExpelled",
        class: Class::Stopgap { replaced_by: SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::ActingSeatAlone)],
    },
    Entry {
        native: "Faction.PlayerPayCrimeGold",
        class: Class::Stopgap { replaced_by: SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::ActingSeatAlone)],
    },
    Entry {
        native: "Faction.SendPlayerToJail",
        class: Class::Stopgap { replaced_by: SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::ActingSeatAlone)],
    },
    Entry {
        native: "Faction.SetCrimeGold",
        class: Class::Stopgap { replaced_by: SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::ActingSeatAlone)],
    },
    Entry {
        native: "Faction.ModCrimeGold",
        class: Class::Stopgap { replaced_by: SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::ActingSeatAlone)],
    },
    Entry {
        native: "Form.SetPlayerKnows",
        class: Class::Stopgap { replaced_by: SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::ActingSeatAlone)],
    },
    Entry {
        native: "Actor.SetPlayerResistingArrest",
        class: Class::Stopgap { replaced_by: SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::ActingSeatAlone)],
    },
    Entry {
        native: "Quest.SetActive",
        class: Class::Stopgap { replaced_by: SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::ActingSeatAlone)],
    },
    Entry {
        native: "ImageSpaceModifier.Apply",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::ActingSeatAlone), Cell::Look(Look::Place)],
    },
    Entry {
        native: "ImageSpaceModifier.ApplyCrossFade",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::ActingSeatAlone), Cell::Look(Look::Place)],
    },
    Entry {
        native: "ImageSpaceModifier.PopTo",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::ActingSeatAlone), Cell::Look(Look::Place)],
    },
    // a message a script shows is drawn on the screen of the game that runs
    // the call, so inside another player's acting scope it is the acting
    // player's screen that shows it, as an image space modifier's is
    Entry {
        native: "Message.Show",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::ActingSeatAlone), Cell::Look(Look::Place)],
    },
    Entry {
        native: "Message.ShowAsHelpMessage",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::ActingSeatAlone), Cell::Look(Look::Place)],
    },
    // what a scene's own fragment renders on its game's player's screen
    // alone, beside the image space's and the messages' above: a rumble, the
    // image space's cross fade's end and its removal, a fade, the player's
    // controls and its AI drive, the camera's two, a message box and a
    // notification. The scene runs on one game, so its call names its place
    // and every other game with that place loaded runs it on its own player
    // (ADR-063); derived rows' cells, so no live row's place moves
    Entry {
        native: "Game.shakeController",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Look(Look::Place)],
    },
    Entry {
        native: "Game.FadeOutGame",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Look(Look::Place)],
    },
    Entry {
        native: "Game.DisablePlayerControls",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Look(Look::Place)],
    },
    Entry {
        native: "Game.EnablePlayerControls",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Look(Look::Place)],
    },
    Entry {
        native: "Game.SetPlayerAIDriven",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Look(Look::Place)],
    },
    Entry {
        native: "Game.ForceFirstPerson",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Look(Look::Place)],
    },
    Entry {
        native: "Game.ForceThirdPerson",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Look(Look::Place)],
    },
    Entry {
        native: "ImageSpaceModifier.RemoveCrossFade",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Look(Look::Place)],
    },
    // the removal of an image space a scene applied on every screen in its
    // place, so no game keeps one its owner took away
    Entry {
        native: "ImageSpaceModifier.Remove",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Look(Look::Place)],
    },
    Entry {
        native: "Debug.MessageBox",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Look(Look::Place)],
    },
    Entry {
        native: "Debug.Notification",
        class: Class::Stopgap { replaced_by: SCREEN_SINK, deletes: SINK_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Look(Look::Place)],
    },
    // the spec's New 3: ADR-062's weather row ("the host's
    // forced weather is a weather report") is step 3's to build; until then the
    // three weather natives run where their script runs, ForceActive and
    // SetActive by K7 and ReleaseOverride, a static on no object, by this entry
    // (a known limit)
    Entry {
        native: "Weather.ReleaseOverride",
        class: Class::Stopgap {
            replaced_by: "ADR-062's weather report: the host's forced weather reported to step 3's R0 weather record",
            deletes: "when step 3's R0 weather record takes its owner's report (ADR-073 decision 12)",
        },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Everyone), Cell::Owner(natives::Owner::Nobody), Cell::Audience(Audience::Everyone), Cell::Scoped(Scoped::Runs)],
    },
    // Bleak Falls Sanctum's door: the keyhole's HallofStoriesKeyholeScript
    // counts the claw on
    // Game.GetPlayer(), which inside a guest's relayed press is the guest's
    // figure, and a figure carries no inventory (one owner per inventory,
    // ADR-063). The press's scope carries the guest's record in, and this
    // row's hook answers the count from it; appended so no earlier row's
    // place moves
    Entry {
        native: "ObjectReference.GetItemCount",
        class: Class::Decided { cites: OWN_INVENTORY },
        live: true,
        note: &[
            "local: the seat's own read, answered inside another player's acting scope from that player's record",
        ],
        cells: &[Cell::Hook(Hook::ActingInventory)],
    },
    // VoicePushEffectScript's
    // Caster.PushActorAway(Target, PushForce) ran in the shouter's game on the
    // target's figure (the push's caster half) while the target's own game threw
    // its player and streamed the body: two simulations of one throw. The
    // shouter's push on a player's figure is skipped (OnStaged), the throw its
    // own game's alone; an NPC target is pushed as before. A derived row's
    // stopgap, so no live row's place moves
    Entry {
        native: "ObjectReference.PushActorAway",
        class: Class::Stopgap { replaced_by: PUSH_FIGURE, deletes: PUSH_FIGURE_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Hook(Hook::PushFigure), Cell::Scoped(Scoped::Runs)],
    },
    // a word wall's look test (WordWallTriggerScript.isLooking: the player's
    // Actor.HasLOS to the wall's look marker) run by the host for a guest who
    // entered the wall's trigger asks the guest's figure, and the engine's
    // test refuses a subject that is not its own player when the target is
    // no actor; the hook answers it from the guest's own game's look. A
    // derived row's hook, so no live row's place moves
    Entry {
        native: "Actor.HasLOS",
        class: Class::Decided { cites: PLAYER_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Hook(Hook::ActingLook)],
    },
    // a word wall's script (WordWallTriggerScript) tests three times that the
    // player it runs for is out of combat; run by the wall's host for a
    // guest it asked the guest's figure, whose own combat controller is
    // never set. A derived row's hook, so no live row's place moves
    Entry {
        native: "Actor.IsInCombat",
        class: Class::Decided { cites: FIGURE_COMBAT },
        live: false,
        note: &[],
        cells: &[Cell::Hook(Hook::FigureCombat)],
    },
    // a word wall's script picks which of a shout's words to teach by the
    // shout's count of words found, a global each player's own game keeps for
    // its player; run by the wall's host for a guest it read the host's own
    // count. A derived row's hook, so no live row's place moves
    Entry {
        native: "GlobalVariable.GetValue",
        class: Class::Decided { cites: ACTING_GLOBAL },
        live: false,
        note: &[],
        cells: &[Cell::Hook(Hook::ActingGlobal)],
    },
    // a mining furniture's script (MineOreFurnitureScript) run by the host for
    // a guest who pressed its vein registers for the mining animation's
    // events on Game.GetPlayer(), the guest's figure there, whose graph does
    // not mine; the guest's own player's does. The hook has the registration
    // made on the guest's own game too. Derived rows' hooks, so no live
    // row's place moves
    Entry {
        native: "Form.RegisterForAnimationEvent",
        class: Class::Decided { cites: PLAYER_GRAPH },
        live: false,
        note: &[],
        cells: &[Cell::Hook(Hook::ActingListen)],
    },
    Entry {
        native: "Form.UnregisterForAnimationEvent",
        class: Class::Decided { cites: PLAYER_GRAPH },
        live: false,
        note: &[],
        cells: &[Cell::Hook(Hook::ActingListen)],
    },
    // a sound instance's stop and volume, statics on no object the scoped
    // column would send to the acting player's game as an act on the player:
    // the instance they name is the playing seat's own handle, so they run
    // where their script runs. Derived rows' cells, so no live row's place
    // moves
    Entry {
        native: "Sound.StopInstance",
        class: Class::Decided { cites: SOUND_INSTANCE },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::Runs)],
    },
    Entry {
        native: "Sound.SetInstanceVolume",
        class: Class::Decided { cites: SOUND_INSTANCE },
        live: false,
        note: &[],
        cells: &[Cell::Scoped(Scoped::Runs)],
    },
    // ADR-062's SetAV row ("hosted state (NPCs, R2): covered for NPCs") holds
    // while one game simulates the NPC; its AI variables, which its packages'
    // and idles' conditions read, stay on that game's engine alone when
    // another game comes to simulate it. Kept as the NPC's record, a state
    // row like the standing's: its simulator reports it, the server records
    // Variable01 to Variable10 (wire-rules ai_variables) and carries them to
    // every copy. Appended so no earlier row's place moves
    Entry {
        native: "Actor.SetActorValue",
        class: Class::Decided { cites: AI_VARIABLES },
        live: true,
        note: &[
            "ADR-062's SetAV row as amended: an NPC's AI variables (Variable01 to",
            "Variable10), its simulator's, kept as its record and carried to every",
            "copy, so the next game that simulates the NPC reads the values its",
            "packages' and idles' conditions test; any other actor value runs on",
            "the simulator alone, as before. Appended so no earlier row's place moves",
        ],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::AiVariables))],
    },
    // A faction's relation to another faction and an actor base's essential
    // flag belong to no cell and no player, and each game's engine keeps its
    // own value. A script writes them where it runs (a dialogue line's
    // fragment on the talker's game, a world trigger's script on its cell's
    // host), so two games came to hold two values of one fact: Winterhold's
    // jail faction, allied to the player's by the guard's line on the arrested
    // game and made its enemy by the Chill's trigger on the Chill's host. Kept
    // as the world's record: the game whose script made the write reports it,
    // the server keeps the writes that still stand (wire-rules world_forms)
    // and every other game runs them, at once and after a login. Appended so
    // no earlier row's place moves
    Entry {
        native: "Faction.SetAlly",
        class: Class::Decided { cites: WORLD_FORMS },
        live: true,
        note: &[
            "A write to a form nobody owns: a faction's relation to another faction,",
            "both directions, reported by the game whose script made it and kept as",
            "the world's record, which every other game runs. Appended so no earlier",
            "row's place moves",
        ],
        cells: &[Cell::Keep(Keep::Record(RecordKind::WorldForm))],
    },
    Entry {
        native: "Faction.SetEnemy",
        class: Class::Decided { cites: WORLD_FORMS },
        live: true,
        note: &[
            "A faction's relation to another faction, both directions, as SetAlly's",
        ],
        cells: &[Cell::Keep(Keep::Record(RecordKind::WorldForm))],
    },
    Entry {
        native: "Faction.SetReaction",
        class: Class::Decided { cites: WORLD_FORMS },
        live: true,
        note: &[
            "A faction's reaction to another faction, one direction, as SetAlly's",
        ],
        cells: &[Cell::Keep(Keep::Record(RecordKind::WorldForm))],
    },
    Entry {
        native: "ActorBase.SetEssential",
        class: Class::Decided { cites: WORLD_FORMS },
        live: true,
        note: &[
            "An actor base's essential flag, nobody's as a faction's relation is: a",
            "quest's stage fragment clears it on the games that run the fragment, and",
            "the record carries it to a game that logs in after the stage",
        ],
        cells: &[Cell::Keep(Keep::Record(RecordKind::WorldForm))],
    },
    // A reference's destruction record only moved forward, by the report of a
    // step some game's engine reached, so a reference its owner's script
    // reset (an ore vein's OnReset: ClearDestruction, SetDestroyed(false))
    // stayed destroyed in the record and on every other game. The record
    // moves back by its owner's word: the cell's host's ClearDestruction and
    // SetDestroyed are kept as the destruction record (wire-rules
    // destruction's write) and every other listener runs the same native.
    // Appended so no earlier row's place moves
    Entry {
        native: "ObjectReference.ClearDestruction",
        class: Class::Decided { cites: DESTRUCTION_WRITE },
        live: true,
        note: &[
            "Its owner's write to the reference's destruction record: the stage back",
            "to none, the destroyed flag kept (SetDestroyed's), relayed to the",
            "reference's other listeners as the same native with the object's",
            "sequence. Appended so no earlier row's place moves",
        ],
        cells: &[Cell::Relay(Relay::Never), Cell::Keep(Keep::Record(RecordKind::Destruction))],
    },
    // A container's contents are the server's record (ADR-095 decision 4),
    // which a cell's reset on its host's engine never reached: the host's
    // copy was refilled and the record kept what the players left. The cell's
    // host's Reset of a container, a script's or the reset pass's (the
    // platform queues it at the engine's reset event), is kept as the
    // contents record and the server rolls the container again (wire-rules
    // contents' reset). Appended so no earlier row's place moves
    Entry {
        native: "ObjectReference.Reset",
        class: Class::Decided { cites: CONTENTS_RESET },
        live: true,
        note: &[
            "Its owner's reset of its reference: what the server records of it",
            "returned to what its cell's reset makes of it, once per grant of its",
            "cell (a container rolled again, a dead NPC stood, a harvest back, its",
            "script record dropped); every game that watches it hears the record.",
            "Appended so no earlier row's place moves",
        ],
        cells: &[Cell::Keep(Keep::Record(RecordKind::Reset))],
    },
    // A word a script teaches (a wall's WordWallTriggerScript, by the shout's
    // count of words found) ran on its player's game and reached no record:
    // the server kept a wall's first word instead. Game.TeachWord is the
    // player's own record, its act the acting scope's player's (the host's
    // forward for a guest), its bound the calling script's attachments.
    // Appended so no earlier row's place moves
    Entry {
        native: "Game.TeachWord",
        class: Class::Decided { cites: WALL_WORD },
        live: true,
        note: &[
            "The player's own word of power, the one its script taught: kept as",
            "the player's own record, the form a value of the calling script's",
            "attachments. Appended so no earlier row's place moves",
        ],
        cells: &[Cell::Keep(Keep::Record(RecordKind::PlayerOwn))],
    },
    // StorageUtil's reads answer this game's own co-save, which no channel
    // carries: Local until that channel is decided
    Entry {
        native: "StorageUtil.FormListCount",
        class: Class::Stopgap { replaced_by: STORAGE_UTIL, deletes: STORAGE_UTIL_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "StorageUtil.FormListFilterByTypes",
        class: Class::Stopgap { replaced_by: STORAGE_UTIL, deletes: STORAGE_UTIL_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "StorageUtil.FormListGet",
        class: Class::Stopgap { replaced_by: STORAGE_UTIL, deletes: STORAGE_UTIL_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "StorageUtil.FormListHas",
        class: Class::Stopgap { replaced_by: STORAGE_UTIL, deletes: STORAGE_UTIL_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    // RaceMenu's writes on a character are the player's look, which its
    // preset carries whole at the menu's close: never relayed as themselves
    Entry {
        native: "NiOverride.AddNodeOverrideFloat",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.AddNodeOverrideInt",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.AddNodeOverrideString",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.AddNodeTransformScale",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.ApplyNodeOverrides",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.ApplyOverrides",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.ApplySkinOverrides",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.ClearBodyMorph",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.ClearBodyMorphKeys",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.RemoveNodeTransformScale",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.RevertHeadOverlay",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.RevertOverlay",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.SetBodyMorph",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.UpdateModelWeight",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.UpdateNodeTransform",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "CharGen.LoadCharacterEx",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "CharGen.LoadCharacterPresetEx",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "CharGen.LoadExternalCharacterEx",
        class: Class::Decided { cites: RACEMENU_LOOK },
        live: false,
        note: &[],
        cells: &[Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "CharGen.SaveCharacterPreset",
        class: Class::Decided { cites: RACEMENU_PRESET_FILE },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local), Cell::Owner(natives::Owner::Player), Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "NiOverride.EnableTintTextureCache",
        class: Class::Decided { cites: TINT_CACHE },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "NiOverride.ReleaseTintTextureCache",
        class: Class::Decided { cites: TINT_CACHE },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    // powerofthree's array reads change nothing; its keyword write is this
    // game's alone until the world's record takes it; its crosshair is the
    // screen's
    Entry {
        native: "PO3_SKSEFunctions.AddAllEquippedItemsToArray",
        class: Class::Stopgap { replaced_by: BY_EFFECTS, deletes: ARRAY_READ_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local), Cell::Owner(natives::Owner::Player), Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "PO3_SKSEFunctions.AddAllItemsToArray",
        class: Class::Stopgap { replaced_by: BY_EFFECTS, deletes: ARRAY_READ_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local), Cell::Owner(natives::Owner::Player), Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "PO3_SKSEFunctions.AddKeywordToForm",
        class: Class::Stopgap { replaced_by: FORM_KEYWORD, deletes: FORM_KEYWORD_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "PO3_SKSEFunctions.UpdateCrosshairs",
        class: Class::Decided { cites: CROSSHAIR },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    // Dylbill's libraries and ConsoleUtil: the console's selection, the
    // clipboard and a script's own arrays are this game's; a console
    // command runs here alone until its commands are read
    Entry {
        native: "ConsoleUtil.SetSelectedReference",
        class: Class::Decided { cites: SEAT_CONSOLE },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local), Cell::Owner(natives::Owner::Player), Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "DbSKSEFunctions.SetClipBoardText",
        class: Class::Decided { cites: SEAT_CONSOLE },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "PapyrusUtilEx.RemoveFromArray",
        class: Class::Decided { cites: SCRIPT_ARRAY },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "PapyrusUtilEx.ResizeArray",
        class: Class::Decided { cites: SCRIPT_ARRAY },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "PapyrusUtilEx.SliceArrayOnto",
        class: Class::Decided { cites: SCRIPT_ARRAY },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "ConsoleUtil.ExecuteCommand",
        class: Class::Stopgap { replaced_by: CONSOLE_COMMAND, deletes: CONSOLE_COMMAND_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "DbSKSEFunctions.ExecuteConsoleCommand",
        class: Class::Stopgap { replaced_by: CONSOLE_COMMAND, deletes: CONSOLE_COMMAND_DELETES },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    // Intuitive Dragon Ride Control: its settings are the player's own
    // configuration; a ride command's reference is its destination
    Entry {
        native: "_ts_DR_RideControlScript.InitializeData_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetINIVars_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetKeyMapping_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.UpdateDisplay_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetInitialAutoCombatMode_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetDisplayFlyingMode_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetDragonSpeeds_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetTargetReticleMode_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetReticleLockAnimationStyle_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetTDMLock_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetPrimaryTargetMode_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetMaxTargetDistance_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetDistanceMultiplierSmall_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetDistanceMultiplierLarge_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetDistanceMultiplierExtraLarge_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetMaxTargetScanAngle_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetCameraLockInitiallyEnabled_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetIgnoredCameraPitch_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetBreathShoutList_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetBallShoutList_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.SetDisplayMessages_SKSE",
        class: Class::Decided { cites: RIDE_SETTINGS },
        live: false,
        note: &[],
        cells: &[Cell::Kind(natives::Kind::Local)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.DragonLandPlayerRiding_SKSE",
        class: Class::Decided { cites: RIDE_DESTINATION },
        live: false,
        note: &[],
        cells: &[Cell::Subject(Subject::Nothing), Cell::Owner(natives::Owner::Player), Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.DragonTakeOffPlayerRiding_SKSE",
        class: Class::Decided { cites: RIDE_DESTINATION },
        live: false,
        note: &[],
        cells: &[Cell::Subject(Subject::Nothing), Cell::Owner(natives::Owner::Player), Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.DragonHoverPlayerRiding_SKSE",
        class: Class::Decided { cites: RIDE_DESTINATION },
        live: false,
        note: &[],
        cells: &[Cell::Subject(Subject::Nothing), Cell::Owner(natives::Owner::Player), Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.TriggerLand_SKSE",
        class: Class::Decided { cites: RIDE_DESTINATION },
        live: false,
        note: &[],
        cells: &[Cell::Subject(Subject::Nothing), Cell::Owner(natives::Owner::Player), Cell::Relay(Relay::Never)],
    },
    Entry {
        native: "_ts_DR_RideControlScript.StopFastTravel_SKSE",
        class: Class::Decided { cites: RIDE_DESTINATION },
        live: false,
        note: &[],
        cells: &[Cell::Subject(Subject::Nothing), Cell::Owner(natives::Owner::Player), Cell::Relay(Relay::Never)],
    },
];
