//! The native table's rules (ADR-073 step 4;
//! the step's build spec). Every native skyrim-platform's FunctionsDump.txt declares
//! (1,408), and every native its PexNatives.txt adds after it (the compiled
//! scripts' own declarations of the natives a load order's scripts call that
//! the dump does not list: [`parse_dumps`]), gets its row's cells from rules
//! over what the file says of it: its
//! class's lineage, its name's words, whether it is static or latent, its
//! arguments' and its result's types. The overlay ([`OVERLAY`],
//! natives_overlay.rs) is the only hand data, and each entry is one of
//! decision 5's two admissible kinds: a decided entry citing the ADR row or
//! D-number that sets its cells, or a stopgap naming the rule that replaces
//! it and the condition that deletes it. [`generate`] refuses an entry that
//! names no native, cites nothing, or sets a cell to the rules' own value.
//!
//! The live table ([`crate::natives::TABLE`], natives_table.rs) is the
//! overlay's live entries in the overlay's order: the fifty rows of ADR-068's rungs,
//! each through its decided entry, so the generated table
//! was the hand-kept one byte for byte at step 4's S2, its header aside (the
//! spec's G1; [`table_source`]); since S4 every owner on a subject is the
//! rules' asked one (decision 6), the hook column holds what the platform's
//! name lists held, and the two scene starts follow the fifty, their
//! hook a stopgap until step 5a. Since S5 every other native's row follows
//! them in the dump's order, then PexNatives.txt's natives in its order,
//! derived and staged ([`Generated::staged_rows`]),
//! and the table carries its generated O(1) index ([`index_of`]); since S6
//! AddToMap is a live row after the scene starts, an everyone row kept as a
//! quest's map marker record. The platform
//! reads the live rows through wire-client-ffi's generated header
//! and the client through skymp5-client's nativeRows.generated.ts
//! ([`ts_source`]), never a copy. The `natives-gen` tool
//! (src/bin/natives-gen.rs) does the I/O; this module reads no file.
//!
//! The rules, in the order they are tried ([`Rule`]); each says its decision
//! 5 class, and `natives-gen` names each rule once with one native and then
//! counts it (decision 7's merge rule):
//! - K1, a read: a native with a result whose first word asks (Get, Is, Has,
//!   Can, Find, Will, Worn, Calculate, Scan), or a computation, a member of
//!   Math, StringUtil or PapyrusUtil (each returns a value made from its
//!   arguments alone: SKSE's PapyrusMath.cpp and PapyrusStringUtil.cpp,
//!   PapyrusUtil's array helpers in its PapyrusUtil.psc), is Local. A stopgap: traced
//!   AddChange evidence replaces it (the spec's G6).
//! - K2, the VM's own: a registration (RegisterFor, UnregisterFor), a wait
//!   (Wait, WaitFor), an inventory event filter, a profiling switch, a mod
//!   event, and a member of ModEvent (SKSE's PapyrusModEvent.cpp: Create
//!   stores an event, Send queues it to each script this game's VM holds
//!   registered for its name, as Form.SendModEvent's event reaches them), and
//!   a member of JsonUtil or MiscUtil, a script's own files on this game's
//!   disk (PapyrusUtil's JsonUtil.psc: JSON files under the game's SKSE
//!   plugin folder, saved with this game's save; its MiscUtil.psc: files
//!   read and written under the game's folder), with MiscUtil's console line
//!   and free camera, each this seat's alone, and a member of DbSkseEvents
//!   (Dylbill's global events: a form, an alias or an active effect
//!   registered to receive them, its DbSkseEvents.psc). Local, a declared R3 set (ADR-073 decision 5 (a); "VM registrations and
//!   waits", ADR-073's R3 list).
//! - K3, the screen and the sound: a Show, an Open, a Message or a
//!   Notification (Debug.MessageBox's box, the spec's 2.2), or a member of a
//!   Message, an ImageSpaceModifier, a MusicType, a SoundCategory or UI
//!   (SKSE's PapyrusUI.cpp: this game's menus, read and set through their
//!   movie views, called through the UI manager's queue, a custom menu opened
//!   and closed by its messages), or of MCM Helper's MCM_ConfigBase or MCM
//!   (a mod's configuration menu, run on this game by the plugin, whose
//!   MCM_ConfigBase answers SkyUI's menu events natively, and the settings a
//!   player changes there, kept in per-mod INI files under this game's
//!   MCM/Settings folder). Local, a declared R3 set (the same list's
//!   camera, screen, menus and music; ADR-062's "the player's own screen";
//!   ADR-073 decision 5 (a)'s "a player's own UI"). It no longer
//!   takes a name for containing "Player" (the spec's New 1).
//! - K4, a render: Play, Say, SendAnimationEvent, SetAnimationVariable and
//!   SetSubGraph..Variable, and a Stop on another form's source, on an
//!   object. Action. A stopgap, replaced by traced evidence.
//! - K5, the seat's own game: a static on no object. State, its owner the
//!   player (New 1: a static no longer means Local, so Game.TeachWord and the
//!   progression statics of ADR-062's row are the player's own state).
//! - K6, a creation: a native whose result is a reference, and Scene's Start
//!   and ForceStart. Create, its owner the creator (decision 6). A stopgap,
//!   replaced by traced evidence.
//! - K7, nobody's: a member of a quest, an alias or a global, or of a
//!   form no seat owns. Everyone. A stopgap, replaced by traced evidence.
//! - K8, an owned object's: everything else, a member of a reference or a
//!   cell, a static on a reference, a method on another form's source. State,
//!   its owner asked of owner_of at the call (decision 6).
//!
//! The other cells follow from the kind. The subject: a static's first
//! argument when it is a reference, else nothing; a reference's or a cell's
//! own self; another form's method's first argument when it is a reference
//! (Sound.Play's shape). The audience: an action's listeners, an everyone
//! row's every seat, else nobody. The relay (ADR-068 decision 4): an action
//! or a state row on a subject, with no array parameter, runs as itself when
//! it is not latent; a latent one runs as its non-latent twin (its name less AndWait, or
//! with NoWait) when the twin takes its leading arguments, and is never
//! relayed without one, whatever its kind. The keep: a created reference's
//! placement record, else nothing. The look: an action's own channel first
//! (ADR-068's "the action rows"), else never. The scope (New 1):
//! inside another player's acting scope, a non-latent call with no result
//! whose subject is nothing runs on the acting player's seat alone, the
//! skip keyed on the subject column instead of a name. A state or an action
//! row whose owner is asked, on its self or its first argument, is scoped on
//! the acting player: called on that player's figure it runs on the acting
//! player's seat alone, on that seat's own player (ADR-063), and on any
//! other subject as the scope has it.

use std::collections::BTreeMap;
use std::fmt;

use serde::Deserialize;

pub use crate::natives::Scoped;
use crate::natives::{self, Audience, Hook, Keep, Kind, Look, Owner, Param, RecordKind, Relay, Subject};

/// One argument of a native as the dump declares it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Arg {
    /// Its Papyrus name.
    pub name: &'static str,
    /// Its type.
    pub ty: Type,
}

/// A Papyrus type as the dump declares it: its raw type (Bool, Int, Float,
/// String, Object, one of their arrays, or None for a result) and, for an
/// object, the script it names.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Type {
    /// The raw type.
    pub raw: &'static str,
    /// An object's script, none for any other raw type.
    pub object: Option<&'static str>,
}

/// One native as FunctionsDump.txt declares it. Its `offset` is never read:
/// a callback location from whatever build made the dump, no source for an
/// address.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Native {
    /// Its class, as the dump spells it.
    pub cls: &'static str,
    /// Its name, as the dump spells it (Game.GetPlayer is "getplayer").
    pub name: &'static str,
    /// A global (static) native.
    pub is_static: bool,
    /// A latent native.
    pub latent: bool,
    /// Its arguments in order.
    pub args: Vec<Arg>,
    /// Its result.
    pub ret: Type,
    /// Read from a compiled script's declaration (PexNatives.txt), not from
    /// the VM's dump: nothing read says what it does, so its scoped column
    /// stays [`Scoped::Runs`] (the call runs where it is called, as a call
    /// with no row did) until an overlay entry decides it.
    pub declared: bool,
}

/// FunctionsDump.txt read: every native in the dump's order (its classes
/// sorted by name, each class's statics before its members), and each
/// class's parent.
#[derive(Debug, Clone)]
pub struct Dump {
    natives: Vec<Native>,
    parents: BTreeMap<String, String>,
}

/// Why a dump was not read.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum DumpError {
    /// The text is not the dump's JSON.
    Json(String),
    /// A native both files declare (PexNatives.txt holds only what the dump
    /// lacks).
    Twice(String),
    /// A native declaring more parameters than a row holds
    /// ([`natives::MAX_PARAMS`]), by its name and its count.
    TooManyParams(String, usize),
    /// A type no rule knows, by the native that names it.
    UnknownType {
        /// The native, Class.Name.
        native: String,
        /// The raw type.
        raw: String,
    },
}

impl fmt::Display for DumpError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            DumpError::Json(e) => write!(f, "FunctionsDump.txt is not the dump's JSON: {e}"),
            DumpError::Twice(native) => {
                write!(f, "{native} is in FunctionsDump.txt and PexNatives.txt both")
            }
            DumpError::TooManyParams(native, n) => write!(
                f,
                "{native} declares {n} parameters, past the {} a row holds",
                natives::MAX_PARAMS
            ),
            DumpError::UnknownType { native, raw } => {
                write!(f, "{native} names the raw type {raw}, which no rule knows")
            }
        }
    }
}

#[derive(Deserialize)]
struct DumpFile<'a> {
    #[serde(borrow)]
    types: BTreeMap<&'a str, ClassEntry<'a>>,
}

#[derive(Deserialize)]
struct ClassEntry<'a> {
    #[serde(borrow, rename = "globalFunctions")]
    statics: Vec<FunctionEntry<'a>>,
    #[serde(borrow, rename = "memberFunctions")]
    members: Vec<FunctionEntry<'a>>,
    #[serde(borrow, default)]
    parent: Option<&'a str>,
}

#[derive(Deserialize)]
struct FunctionEntry<'a> {
    #[serde(borrow)]
    arguments: Vec<ArgEntry<'a>>,
    #[serde(rename = "isLatent")]
    latent: bool,
    name: &'a str,
    #[serde(borrow, rename = "returnType")]
    ret: TypeEntry<'a>,
}

#[derive(Deserialize)]
struct ArgEntry<'a> {
    name: &'a str,
    #[serde(borrow, rename = "type")]
    ty: TypeEntry<'a>,
}

#[derive(Deserialize)]
struct TypeEntry<'a> {
    #[serde(rename = "rawType")]
    raw: &'a str,
    #[serde(borrow, default, rename = "objectTypeName")]
    object: Option<&'a str>,
}

/// The raw types an argument may have; a result may also be None.
const RAW_TYPES: [&str; 10] = [
    "Bool",
    "Int",
    "Float",
    "String",
    "Object",
    "BoolArray",
    "IntArray",
    "FloatArray",
    "StringArray",
    "ObjectArray",
];

/// Read FunctionsDump.txt's text, borrowed for the program's life (the tool
/// reads the file once; the tests include it).
pub fn parse_dump(text: &'static str) -> Result<Dump, DumpError> {
    parse_dumps(text, None)
}

/// Read FunctionsDump.txt's text and then PexNatives.txt's, in the dump's
/// shape: the second file's natives follow every one of the dump's, so no
/// row the dump makes moves, and each is [`Native::declared`]. A class both
/// files name keeps the dump's parent. A native both declare is refused.
pub fn parse_dumps(dump: &'static str, pex: Option<&'static str>) -> Result<Dump, DumpError> {
    let mut natives = Vec::new();
    let mut parents = BTreeMap::new();
    read_types(dump, false, &mut natives, &mut parents)?;
    if let Some(pex) = pex {
        let mut seen: std::collections::BTreeSet<(String, bool)> = natives
            .iter()
            .map(|n: &Native| (format!("{}.{}", n.cls, n.name).to_ascii_lowercase(), n.is_static))
            .collect();
        let first = natives.len();
        read_types(pex, true, &mut natives, &mut parents)?;
        for n in natives.get(first..).unwrap_or_default() {
            if !seen.insert((format!("{}.{}", n.cls, n.name).to_ascii_lowercase(), n.is_static)) {
                return Err(DumpError::Twice(format!("{}.{}", n.cls, n.name)));
            }
        }
    }
    Ok(Dump { natives, parents })
}

fn read_types(
    text: &'static str,
    declared: bool,
    natives: &mut Vec<Native>,
    parents: &mut BTreeMap<String, String>,
) -> Result<(), DumpError> {
    let file: DumpFile<'static> =
        serde_json::from_str(text).map_err(|e| DumpError::Json(e.to_string()))?;
    for (cls, entry) in file.types {
        if let Some(parent) = entry.parent.filter(|p| !p.is_empty()) {
            parents
                .entry(cls.to_ascii_lowercase())
                .or_insert_with(|| parent.to_ascii_lowercase());
        }
        for (is_static, functions) in [(true, entry.statics), (false, entry.members)] {
            for f in functions {
                let ty = |t: TypeEntry<'static>| Type {
                    raw: t.raw,
                    object: t.object,
                };
                let native = Native {
                    cls,
                    name: f.name,
                    is_static,
                    latent: f.latent,
                    args: f
                        .arguments
                        .into_iter()
                        .map(|a| Arg {
                            name: a.name,
                            ty: ty(a.ty),
                        })
                        .collect(),
                    ret: ty(f.ret),
                    declared,
                };
                if native.args.len() > natives::MAX_PARAMS {
                    return Err(DumpError::TooManyParams(
                        format!("{cls}.{}", f.name),
                        native.args.len(),
                    ));
                }
                let known = |raw: &str| RAW_TYPES.contains(&raw);
                if let Some(bad) = native
                    .args
                    .iter()
                    .map(|a| a.ty.raw)
                    .find(|r| !known(r))
                    .or(Some(native.ret.raw).filter(|r| *r != "None" && !known(r)))
                {
                    return Err(DumpError::UnknownType {
                        native: format!("{cls}.{}", f.name),
                        raw: bad.to_owned(),
                    });
                }
                natives.push(native);
            }
        }
    }
    Ok(())
}

impl Dump {
    /// Every native, in the dump's order.
    #[must_use]
    pub fn natives(&self) -> &[Native] {
        &self.natives
    }

    /// A class and its ancestors, lower-cased, the class first.
    fn lineage(&self, cls: &str) -> Vec<String> {
        let mut out: Vec<String> = Vec::new();
        let mut next = Some(cls.to_ascii_lowercase());
        while let Some(c) = next.take() {
            if out.contains(&c) {
                break;
            }
            next = self.parents.get(&c).cloned();
            out.push(c);
        }
        out
    }

    fn is_a(&self, cls: &str, ancestor: &str) -> bool {
        self.lineage(cls).iter().any(|c| c == ancestor)
    }

    /// A reference's script (ObjectReference and what extends it).
    fn is_reference(&self, cls: &str) -> bool {
        self.is_a(cls, "objectreference")
    }

    /// The native `name` of `cls` or of an ancestor, the nearest first;
    /// names compare without case.
    fn find(&self, cls: &str, name: &str) -> Option<&Native> {
        self.lineage(cls).iter().find_map(|c| {
            self.natives
                .iter()
                .find(|n| n.cls.eq_ignore_ascii_case(c) && n.name.eq_ignore_ascii_case(name))
        })
    }

    /// The native `cls`.`name` of the dump itself; names compare without case.
    #[must_use]
    pub fn native(&self, cls: &str, name: &str) -> Option<&Native> {
        self.natives
            .iter()
            .find(|n| n.cls.eq_ignore_ascii_case(cls) && n.name.eq_ignore_ascii_case(name))
    }
}

/// Which rule set a row's kind ([`derive`] tries them in this order).
#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
pub enum Rule {
    /// K1: a read, a native with a result whose first word asks, or a
    /// computation.
    Read,
    /// K2: the VM's own: registrations, waits, filters, profiling, mod
    /// events, a script's files on this game.
    Vm,
    /// K3: the screen and the sound.
    Screen,
    /// K4: a render on an object.
    Render,
    /// K5: a static on no object, the seat's own game.
    OwnGame,
    /// K6: a creation.
    Creates,
    /// K7: nobody's.
    Nobodys,
    /// K8: an owned object's.
    Owned,
}

/// Every rule, in the order [`derive`] tries them.
pub const RULES: [Rule; 8] = [
    Rule::Read,
    Rule::Vm,
    Rule::Screen,
    Rule::Render,
    Rule::OwnGame,
    Rule::Creates,
    Rule::Nobodys,
    Rule::Owned,
];

/// The replacing rule the spec's G6 names for the name-keyed rules.
const BY_EFFECTS: &str = "the batched AddChange trace: what the engine saves for a call decides its kind";

impl Rule {
    /// The rule's code in the step 4 spec (K1 to K8).
    #[must_use]
    pub fn code(self) -> &'static str {
        match self {
            Rule::Read => "K1",
            Rule::Vm => "K2",
            Rule::Screen => "K3",
            Rule::Render => "K4",
            Rule::OwnGame => "K5",
            Rule::Creates => "K6",
            Rule::Nobodys => "K7",
            Rule::Owned => "K8",
        }
    }

    /// The rule's line under decision 5: what kind of list it is, and for a
    /// stopgap the rule that replaces it and the condition that deletes it.
    #[must_use]
    pub fn line(self) -> &'static str {
        match self {
            Rule::Read => "a read by its name's question word, or a computation by its class (Math, StringUtil, PapyrusUtil): a stopgap (ADR-073 decision 5 (c)), replaced by the batched AddChange trace; deletes when every K1 row's evidence is a trace",
            Rule::Vm => "VM registrations, waits, mod events and a script's files on this game (ModEvent, JsonUtil, MiscUtil, DbSkseEvents by class): a declared R3 set (ADR-073 decision 5 (a), its R3 list)",
            Rule::Screen => "the screen, menus and music (UI, MCM_ConfigBase and MCM by class): a declared R3 set (ADR-073 decision 5 (a), its R3 list)",
            Rule::Render => "a render by its name's words: a stopgap (ADR-073 decision 5 (c)), replaced by the batched AddChange trace; deletes when every K4 row's evidence is a trace",
            Rule::OwnGame => "a static on no object: keyed on the subject, no list (the spec's New 1)",
            Rule::Creates => "a reference's creation by its result, a scene's start by its name: a stopgap (ADR-073 decision 5 (c)), replaced by the batched AddChange trace; deletes when every K6 row's evidence is a trace",
            Rule::Nobodys => "nobody's by its class (the quest, alias and global, and the forms no seat owns), and by the subject rule's class exclusion: a method's reference first argument is its subject except on a scene, an active magic effect or Form itself, whose subject is their self (so Form's own methods land here, and a scene's and an effect's in K8): a stopgap (ADR-073 decision 5 (c)), replaced by the batched AddChange trace; deletes when every K7 row's evidence is a trace",
            Rule::Owned => "an owned object's: the default, keyed on the subject, no list but the subject rule's class exclusion (a scene's and an active magic effect's methods here with their self as subject: K7's line, its stopgap and deleting condition)",
        }
    }

    /// The replacing rule of a stopgap rule, none for a declared set or a
    /// rule keyed on the subject.
    #[must_use]
    pub fn replaced_by(self) -> Option<&'static str> {
        match self {
            Rule::Read | Rule::Render | Rule::Creates | Rule::Nobodys => Some(BY_EFFECTS),
            Rule::Vm | Rule::Screen | Rule::OwnGame | Rule::Owned => None,
        }
    }
}

/// A row's cells as the rules give them, or as the overlay sets them over
/// the rules'.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Cells {
    /// What a call is.
    pub kind: Kind,
    /// Where its subject stands.
    pub subject: Subject,
    /// Who owns the subject.
    pub owner: Owner,
    /// Who hears an accepted call.
    pub audience: Audience,
    /// What a receiver runs for one.
    pub relay: Relay,
    /// What the server keeps of one.
    pub keep: Keep,
    /// Whether it may cross as a firing's look.
    pub look: Look,
    /// What it does inside another player's acting scope.
    pub scoped: Scoped,
    /// Its parameters in order (an array's among them: the wire's
    /// SnippetArg carries no array, so such a row is never relayed).
    pub params: Vec<Param>,
    /// What the seam or the client does beyond the rest: the overlay's
    /// alone, every rule giving none.
    pub hook: Hook,
}

/// A native's derived row: the rule that set its kind and its cells.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Derived {
    /// The rule.
    pub rule: Rule,
    /// The cells.
    pub cells: Cells,
}

/// The classes nobody owns (a quest's, an alias's, a global's).
const NOBODY: [&str; 3] = ["quest", "alias", "globalvariable"];
/// K1's classes: the computations, each native a value made from its
/// arguments alone.
const COMPUTES: [&str; 3] = ["math", "stringutil", "papyrusutil"];
/// K2's classes: a mod event built and sent to this game's own VM, and a
/// script's own files on this game's disk.
const VM: [&str; 4] = ["modevent", "jsonutil", "miscutil", "dbskseevents"];
/// K3's classes: a message box, an image space, music, a sound category, the
/// menus and a mod's configuration menu.
const SCREEN: [&str; 7] = [
    "message",
    "imagespacemodifier",
    "musictype",
    "soundcategory",
    "ui",
    "mcm_configbase",
    "mcm",
];
/// K3's first words: a menu shown or opened, a message box, a notification.
const SCREEN_WORDS: [&str; 4] = ["show", "open", "message", "notification"];
/// K1's question words.
const READ_WORDS: [&str; 9] = [
    "get",
    "is",
    "has",
    "can",
    "find",
    "will",
    "worn",
    "calculate",
    "scan",
];
/// The call's leading arguments, by index, for a twin's relay: at most
/// [`natives::MAX_RELAYED_ARGS`], a row with more never relayed.
const LEADING: [u8; natives::MAX_RELAYED_ARGS] = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10];

/// A name's words: its camel-case runs (SetSubGraphFloatVariable is Set,
/// Sub, Graph, Float, Variable), lower-cased.
fn words(name: &str) -> Vec<String> {
    let mut out: Vec<String> = Vec::new();
    for c in name.chars() {
        match out.last_mut() {
            Some(w) if !c.is_ascii_uppercase() => w.push(c.to_ascii_lowercase()),
            _ => out.push(c.to_ascii_lowercase().to_string()),
        }
    }
    out
}

/// Whether a name's words begin with `first`: a name the dump spells all in
/// lower case has no word boundaries left ("getplayer"), so its first word
/// is read as its prefix.
fn begins(name: &str, first: &[&str]) -> bool {
    if !name.chars().any(|c| c.is_ascii_uppercase()) {
        return name.starts_with(&first.concat());
    }
    let w = words(name);
    w.len() >= first.len() && w.iter().zip(first).all(|(a, b)| a == b)
}

fn contains_words(name: &str, run: &[&str]) -> bool {
    let w = words(name);
    w.windows(run.len())
        .any(|win| win.iter().zip(run).all(|(a, b)| a == b))
}

fn param_of(ty: &Type) -> Option<Param> {
    match ty.raw {
        "Bool" => Some(Param::Bool),
        "Int" => Some(Param::Int),
        "Float" => Some(Param::Float),
        "String" => Some(Param::String),
        "Object" => Some(Param::Object),
        "BoolArray" => Some(Param::BoolArray),
        "IntArray" => Some(Param::IntArray),
        "FloatArray" => Some(Param::FloatArray),
        "StringArray" => Some(Param::StringArray),
        "ObjectArray" => Some(Param::ObjectArray),
        _ => None,
    }
}

/// The rules' row for `native` of `dump`.
#[must_use]
pub fn derive(dump: &Dump, native: &Native) -> Derived {
    let lineage = dump.lineage(native.cls);
    let in_lineage = |set: &[&str]| lineage.iter().any(|c| set.contains(&c.as_str()));
    let owned = dump.is_reference(native.cls) || lineage.iter().any(|c| c == "cell");
    let scene = in_lineage(&["scene"]);
    let first_is_reference = native
        .args
        .first()
        .and_then(|a| a.ty.object)
        .is_some_and(|o| dump.is_reference(o));
    let subject = if native.is_static {
        if first_is_reference {
            Subject::Arg0
        } else {
            Subject::Nothing
        }
    } else if owned {
        Subject::SelfRef
    } else if !in_lineage(&NOBODY)
        && !in_lineage(&["scene", "activemagiceffect"])
        && !native.cls.eq_ignore_ascii_case("form")
        && first_is_reference
    {
        Subject::Arg0Method
    } else {
        Subject::SelfRef
    };
    let name = native.name;
    let has_result = native.ret.raw != "None";
    let creates_reference =
        native.ret.raw == "Object" && native.ret.object.is_some_and(|o| dump.is_reference(o));
    let (rule, kind) = if has_result
        && (READ_WORDS.iter().any(|w| begins(name, &[*w])) || in_lineage(&COMPUTES))
    {
        (Rule::Read, Kind::Local)
    } else if begins(name, &["register", "for"])
        || begins(name, &["unregister", "for"])
        || begins(name, &["wait"])
        || contains_words(name, &["inventory", "event", "filter"])
        || contains_words(name, &["object", "profiling"])
        || contains_words(name, &["mod", "event"])
        || in_lineage(&VM)
    {
        (Rule::Vm, Kind::Local)
    } else if SCREEN_WORDS.iter().any(|w| begins(name, &[*w])) || in_lineage(&SCREEN) {
        (Rule::Screen, Kind::Local)
    } else if subject != Subject::Nothing
        && (begins(name, &["play"])
            || begins(name, &["say"])
            || begins(name, &["send", "animation", "event"])
            || begins(name, &["set", "animation", "variable"])
            || (begins(name, &["set", "sub", "graph"])
                && words(name).last().is_some_and(|w| w == "variable"))
            || (subject == Subject::Arg0Method && begins(name, &["stop"])))
    {
        (Rule::Render, Kind::Action)
    } else if native.is_static && subject == Subject::Nothing {
        (Rule::OwnGame, Kind::State)
    } else if creates_reference
        || (scene
            && (name.eq_ignore_ascii_case("Start") || name.eq_ignore_ascii_case("ForceStart")))
    {
        (Rule::Creates, Kind::Create)
    } else if !native.is_static
        && (in_lineage(&NOBODY)
            || (!owned
                && !in_lineage(&["scene", "activemagiceffect"])
                && subject != Subject::Arg0Method))
    {
        (Rule::Nobodys, Kind::Everyone)
    } else {
        (Rule::Owned, Kind::State)
    };
    let mut owner = match (kind, rule) {
        (Kind::Local, _) | (_, Rule::OwnGame) => {
            Owner::Player
        }
        (Kind::Everyone, _) => Owner::Nobody,
        (Kind::Create, _) => Owner::Creator,
        (Kind::Action | Kind::State, _) => Owner::Asked,
    };
    if scene && kind != Kind::Local {
        owner = Owner::Creator;
    }
    let audience = match kind {
        Kind::Action => Audience::Listeners,
        Kind::Everyone => Audience::Everyone,
        Kind::State | Kind::Local | Kind::Create => Audience::Nobody,
    };
    // parse_dump admits no other raw type, so every argument has its Param
    let params: Vec<Param> = native.args.iter().filter_map(|a| param_of(&a.ty)).collect();
    // a row with more parameters than a relay carries is never relayed
    // (natives::MAX_RELAYED_ARGS: a relay of none of its arguments would
    // otherwise go out)
    let relayed = matches!(
        kind,
        Kind::Action | Kind::State
    ) && subject != Subject::Nothing
        && !params.iter().any(|p| p.is_array())
        && params.len() <= natives::MAX_RELAYED_ARGS;
    let relay = if !relayed {
        Relay::Never
    } else if !native.latent {
        Relay::Same
    } else {
        twin(dump, native).unwrap_or(Relay::Never)
    };
    let keep = if kind == Kind::Create && !scene {
        Keep::Record(RecordKind::Placement)
    } else {
        Keep::Nothing
    };
    let look = if kind == Kind::Action {
        Look::Also
    } else {
        Look::Never
    };
    let scoped = if native.declared {
        // a compiled script's declaration says nothing of what the native
        // does: no route by a rule's reading of its shape
        Scoped::Runs
    } else if subject == Subject::Nothing && !native.latent && !has_result {
        Scoped::ActingSeatAlone
    } else if matches!(kind, Kind::State | Kind::Action)
        && owner == Owner::Asked
        && matches!(subject, Subject::SelfRef | Subject::Arg0)
    {
        Scoped::OnActingPlayer
    } else {
        Scoped::Runs
    };
    Derived {
        rule,
        cells: Cells {
            kind,
            subject,
            owner,
            audience,
            relay,
            keep,
            look,
            scoped,
            params,
            hook: Hook::None,
        },
    }
}

/// A latent native's non-latent twin (ADR-068 decision 4: a receiver never
/// runs a latent native): its name less AndWait, or with NoWait, in its
/// class or an ancestor, taking the call's leading arguments by name.
fn twin(dump: &Dump, native: &Native) -> Option<Relay> {
    let lower = native.name.to_ascii_lowercase();
    let stem = lower.strip_suffix("andwait").and_then(|_| {
        native
            .name
            .get(..native.name.len().saturating_sub("AndWait".len()))
    });
    let no_wait = format!("{}NoWait", native.name);
    let candidates = stem
        .into_iter()
        .map(str::to_owned)
        .chain(std::iter::once(no_wait));
    for candidate in candidates {
        let Some(t) = dump.find(native.cls, &candidate).filter(|t| !t.latent) else {
            continue;
        };
        let leading = native.args.len() >= t.args.len()
            && native
                .args
                .iter()
                .zip(&t.args)
                .all(|(a, b)| a.name.eq_ignore_ascii_case(b.name));
        // every argument of the latent call: the twin's own first, then the
        // rest, which say what its wait ends on (an animation's end event),
        // so a receiver that shows the call can wait for that end with its
        // own engine and never guess its length
        let args = LEADING.get(..native.args.len())?;
        if leading {
            return Some(Relay::Twin {
                cls: t.cls,
                func: t.name,
                args,
            });
        }
    }
    None
}

/// The class of an overlay entry (decision 5: the only two kinds of hand
/// data admissible).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Class {
    /// A cell an accepted decision sets.
    Decided {
        /// The ADR row or D-number that sets it.
        cites: &'static str,
    },
    /// A stopgap until a rule lands (ADR-073 decision 5 (c)).
    Stopgap {
        /// The rule that replaces it.
        replaced_by: &'static str,
        /// The condition that deletes it.
        deletes: &'static str,
    },
}

/// A cell an overlay entry sets over the rules'.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Cell {
    /// The kind.
    Kind(Kind),
    /// Where the subject stands, where the rules' reading of a reference
    /// argument as the subject is wrong (a destination is no subject).
    Subject(Subject),
    /// The owner.
    Owner(Owner),
    /// The audience.
    Audience(Audience),
    /// The relay.
    Relay(Relay),
    /// The keep.
    Keep(Keep),
    /// The look.
    Look(Look),
    /// The acting scope's rule.
    Scoped(Scoped),
    /// The hook (the seam's name lists as one column, ADR-073 step 4's
    /// S4), each code's line its decision 5 class ([`Hook::line`]).
    Hook(Hook),
}

impl Cell {
    fn name(self) -> &'static str {
        match self {
            Cell::Kind(_) => "kind",
            Cell::Subject(_) => "subject",
            Cell::Owner(_) => "owner",
            Cell::Audience(_) => "audience",
            Cell::Relay(_) => "relay",
            Cell::Keep(_) => "keep",
            Cell::Look(_) => "look",
            Cell::Scoped(_) => "scoped",
            Cell::Hook(_) => "hook",
        }
    }

    /// Whether `cells` already holds this cell's value.
    fn holds(self, cells: &Cells) -> bool {
        match self {
            Cell::Kind(k) => cells.kind == k,
            Cell::Subject(s) => cells.subject == s,
            Cell::Owner(o) => cells.owner == o,
            Cell::Audience(a) => cells.audience == a,
            Cell::Relay(r) => cells.relay == r,
            Cell::Keep(k) => cells.keep == k,
            Cell::Look(l) => cells.look == l,
            Cell::Scoped(s) => cells.scoped == s,
            Cell::Hook(h) => cells.hook == h,
        }
    }

    fn set(self, cells: &mut Cells) {
        match self {
            Cell::Kind(k) => cells.kind = k,
            Cell::Subject(s) => cells.subject = s,
            Cell::Owner(o) => cells.owner = o,
            Cell::Audience(a) => cells.audience = a,
            Cell::Relay(r) => cells.relay = r,
            Cell::Keep(k) => cells.keep = k,
            Cell::Look(l) => cells.look = l,
            Cell::Scoped(s) => cells.scoped = s,
            Cell::Hook(h) => cells.hook = h,
        }
    }
}

/// One overlay entry.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Entry {
    /// The native, Class.Name; a live row's spelling is this one.
    pub native: &'static str,
    /// Its decision 5 class.
    pub class: Class,
    /// A row of the live table, in the overlay's order.
    pub live: bool,
    /// The comment lines the generated table writes above a live row.
    pub note: &'static [&'static str],
    /// The cells it sets over the rules'.
    pub cells: &'static [Cell],
}

impl Entry {
    /// The entry's class and name.
    fn names(&self) -> Option<(&'static str, &'static str)> {
        self.native.split_once('.')
    }
}

include!("natives_overlay.rs");

/// Why the overlay was refused: each names its entry.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Refusal {
    /// The entry names no native of the dump.
    Unknown(&'static str),
    /// Two entries name one native.
    Twice(&'static str),
    /// A decided entry cites nothing, or a stopgap names no replacing rule or
    /// no deleting condition.
    Incomplete(&'static str),
    /// The entry sets a cell to the rules' own value, or sets nothing and is
    /// not live.
    Unchanged {
        /// The entry's native.
        native: &'static str,
        /// The cell, "nothing" for an entry with none.
        cell: &'static str,
    },
    /// The entry sets one cell twice.
    Repeated {
        /// The entry's native.
        native: &'static str,
        /// The cell.
        cell: &'static str,
    },
    /// A twin relay names no non-latent native of the dump.
    NoTwin(&'static str),
    /// Two natives whose names compare equal without case, which the
    /// table's index cannot tell apart (the dump holds none).
    Collides(&'static str),
}

impl fmt::Display for Refusal {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Refusal::Unknown(n) => write!(f, "{n}: no such native in FunctionsDump.txt"),
            Refusal::Twice(n) => write!(f, "{n}: a second entry for one native"),
            Refusal::Incomplete(n) => write!(f, "{n}: incomplete (a decided entry cites its decision; a stopgap names its replacing rule and its deleting condition)"),
            Refusal::Unchanged { native, cell } => write!(f, "{native}: sets {cell} to the rules' own value"),
            Refusal::Repeated { native, cell } => write!(f, "{native}: sets {cell} twice"),
            Refusal::NoTwin(n) => write!(f, "{n}: its twin relay names no non-latent native of the dump"),
            Refusal::Collides(n) => write!(f, "{n}: another native's name compares equal without case"),
        }
    }
}

/// One native's row after the overlay.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct GeneratedRow {
    /// Its class: a live row's entry's spelling, else the dump's.
    pub cls: &'static str,
    /// Its name, spelled as its class is.
    pub func: &'static str,
    /// The native as the dump declares it.
    pub native: Native,
    /// The rules' row.
    pub derived: Derived,
    /// The cells, the overlay's over the rules'.
    pub cells: Cells,
    /// Its overlay entry.
    pub entry: Option<Entry>,
}

/// Every native's row, and the live table's.
#[derive(Debug, Clone)]
pub struct Generated {
    /// Every native's row, in the dump's order.
    pub rows: Vec<GeneratedRow>,
    /// The live table: indices into `rows`, in the overlay's order.
    pub live: Vec<usize>,
}

/// Every native's row: the rules' cells, the overlay's entries over them.
pub fn generate(dump: &Dump, overlay: &[Entry]) -> Result<Generated, Vec<Refusal>> {
    let mut refusals = Vec::new();
    let mut rows: Vec<GeneratedRow> = dump
        .natives()
        .iter()
        .map(|n| {
            let derived = derive(dump, n);
            GeneratedRow {
                cls: n.cls,
                func: n.name,
                native: n.clone(),
                cells: derived.cells.clone(),
                derived,
                entry: None,
            }
        })
        .collect();
    let mut live = Vec::new();
    for entry in overlay {
        let complete = match entry.class {
            Class::Decided { cites } => !cites.trim().is_empty(),
            Class::Stopgap {
                replaced_by,
                deletes,
            } => !replaced_by.trim().is_empty() && !deletes.trim().is_empty(),
        };
        if !complete {
            refusals.push(Refusal::Incomplete(entry.native));
        }
        let found = entry.names().and_then(|(cls, func)| {
            rows.iter()
                .position(|r| {
                    r.native.cls.eq_ignore_ascii_case(cls)
                        && r.native.name.eq_ignore_ascii_case(func)
                })
                .map(|i| (i, cls, func))
        });
        let Some((i, cls, func)) = found else {
            refusals.push(Refusal::Unknown(entry.native));
            continue;
        };
        let Some(row) = rows.get_mut(i) else {
            refusals.push(Refusal::Unknown(entry.native));
            continue;
        };
        if row.entry.is_some() {
            refusals.push(Refusal::Twice(entry.native));
            continue;
        }
        if entry.cells.is_empty() && !entry.live {
            refusals.push(Refusal::Unchanged {
                native: entry.native,
                cell: "nothing",
            });
        }
        for (n, cell) in entry.cells.iter().enumerate() {
            if entry.cells.iter().take(n).any(|c| c.name() == cell.name()) {
                refusals.push(Refusal::Repeated {
                    native: entry.native,
                    cell: cell.name(),
                });
            }
            if cell.holds(&row.derived.cells) {
                refusals.push(Refusal::Unchanged {
                    native: entry.native,
                    cell: cell.name(),
                });
            }
            if let Cell::Relay(Relay::Twin {
                cls: tc, func: tf, ..
            }) = cell
            {
                if dump.native(tc, tf).is_none_or(|t| t.latent) {
                    refusals.push(Refusal::NoTwin(entry.native));
                }
            }
            cell.set(&mut row.cells);
        }
        row.entry = Some(*entry);
        if entry.live {
            row.cls = cls;
            row.func = func;
            live.push(i);
        }
    }
    let mut keys = std::collections::BTreeSet::new();
    for row in &rows {
        if !keys.insert((row.cls.to_ascii_lowercase(), row.func.to_ascii_lowercase())) {
            refusals.push(Refusal::Collides(row.native.name));
        }
    }
    let generated = Generated { rows, live };
    if refusals.is_empty() {
        Ok(generated)
    } else {
        Err(refusals)
    }
}

impl Generated {
    /// The live table's rows, in its order.
    pub fn live_rows(&self) -> impl Iterator<Item = &GeneratedRow> {
        self.live.iter().filter_map(|&i| self.rows.get(i))
    }

    /// The derived rows the table holds staged (step 4's S5): every native
    /// no live entry names, in the dump's order.
    pub fn staged_rows(&self) -> impl Iterator<Item = &GeneratedRow> {
        self.rows
            .iter()
            .enumerate()
            .filter(|(i, _)| !self.live.contains(i))
            .map(|(_, r)| r)
    }

    /// Every row of the table in its order: the live rows, then the staged.
    pub fn table_rows(&self) -> impl Iterator<Item = &GeneratedRow> {
        self.live_rows().chain(self.staged_rows())
    }
}

/// A live row in the table's own types ([`natives::Row`]'s cells, its
/// parameters owned).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct TableRow {
    /// The class.
    pub cls: &'static str,
    /// The name.
    pub func: &'static str,
    /// The kind.
    pub kind: Kind,
    /// The subject.
    pub subject: Subject,
    /// The owner.
    pub owner: Owner,
    /// The audience.
    pub audience: Audience,
    /// The relay.
    pub relay: Relay,
    /// The keep.
    pub keep: Keep,
    /// The look.
    pub look: Look,
    /// What it does inside another player's acting scope.
    pub scoped: Scoped,
    /// The parameters.
    pub params: Vec<Param>,
    /// The hook.
    pub hook: Hook,
    /// Latent.
    pub latent: bool,
    /// Staged.
    pub staged: bool,
}

impl TableRow {
    /// A row of the committed table.
    #[must_use]
    pub fn of(row: &natives::Row) -> Self {
        TableRow {
            cls: row.cls,
            func: row.func,
            kind: row.kind,
            subject: row.subject,
            owner: row.owner,
            audience: row.audience,
            relay: row.relay,
            keep: row.keep,
            look: row.look,
            scoped: row.scoped,
            params: row.params.to_vec(),
            hook: row.hook,
            latent: row.latent,
            staged: row.staged,
        }
    }

    /// A generated row in the table's types: staged unless a live entry
    /// names it.
    #[must_use]
    pub fn of_generated(row: &GeneratedRow) -> Self {
        TableRow {
            cls: row.cls,
            func: row.func,
            kind: row.cells.kind,
            subject: row.cells.subject,
            owner: row.cells.owner,
            audience: row.cells.audience,
            relay: row.cells.relay,
            keep: row.cells.keep,
            look: row.cells.look,
            scoped: row.cells.scoped,
            params: row.cells.params.clone(),
            hook: row.cells.hook,
            latent: row.native.latent,
            staged: !row.entry.is_some_and(|e| e.live),
        }
    }

    /// The row's line in natives_table.rs.
    #[must_use]
    pub fn line(&self) -> String {
        let relay = match self.relay {
            Relay::Same => "Relay::Same".to_owned(),
            Relay::Never => "Relay::Never".to_owned(),
            Relay::Twin { cls, func, args } => {
                let args: Vec<String> = args.iter().map(u8::to_string).collect();
                format!(
                    "Relay::Twin {{ cls: \"{cls}\", func: \"{func}\", args: &[{}] }}",
                    args.join(", ")
                )
            }
        };
        let keep = match self.keep {
            Keep::Record(kind) => format!("Keep::Record(RecordKind::{kind:?})"),
            Keep::Look(look) => format!("Keep::Look(LookKeep::{look:?})"),
            other => format!("Keep::{other:?}"),
        };
        let params: Vec<String> = self
            .params
            .iter()
            .map(|p| format!("Param::{p:?}"))
            .collect();
        format!(
            "    Row {{ cls: \"{}\", func: \"{}\", kind: Kind::{:?}, subject: Subject::{:?}, owner: Owner::{:?}, audience: Audience::{:?}, relay: {relay}, keep: {keep}, look: Look::{:?}, scoped: Scoped::{:?}, params: &[{}], hook: Hook::{:?}, latent: {}, staged: {} }},",
            self.cls,
            self.func,
            self.kind,
            self.subject,
            self.owner,
            self.audience,
            self.look,
            self.scoped,
            params.join(", "),
            self.hook,
            self.latent,
            self.staged
        )
    }
}

/// natives_table.rs's header.
const TABLE_HEADER: &str = concat!(
    "// Generated by wire-rules natives-gen (ADR-073 step 4);\n",
    "// do not edit by hand. Each row is natives_rules.rs's derivation from\n",
    "// skyrim-platform's FunctionsDump.txt, every parameter list the native's own,\n",
    "// with its overlay entry's cells over it (natives_overlay.rs, which holds\n",
    "// the comment above a row and the decision each row cites, or for a\n",
    "// stopgap's hook its replacing rule); the rows are the overlay's live\n",
    "// entries in its order, so no earlier row's place moves. Edit the overlay\n",
    "// and run `cargo run -p wire-rules --bin\n",
    "// natives-gen`; natives_rules.rs's generated-table test refuses a copy that\n",
    "// differs. The platform reads these rows through wire-client-ffi's generated\n",
    "// header (skymp_wire.h's SkympNativeRows), never a copy of its own. Included\n",
    "// by natives.rs, whose types it names.\n",
);

/// The live table's doc comment, as rung 5 and step 4's S4 left it.
const TABLE_DOC: &str = concat!(
    "/// Every tabled native (ADR-068 decision 3): rung 2's set, the six\n",
    "/// action rows, the flip's twenty-four state and everyone rows and\n",
    "/// Game.GetPlayer, local; then the three trap rows (ProcessTrapHit,\n",
    "/// SetMotionType, ApplyHavokImpulse), the first kept as its actor's death\n",
    "/// evidence; then rung 4's seven, the standing's six kept as the NPC's record\n",
    "/// and ReferenceAlias.Clear beside ForceRefTo; then Sound.Play and\n",
    "/// CreateDetectionEvent, a firing's looks alone; then rung 5's six, a\n",
    "/// player's own race, spells, shouts and equipment, kept as its own record,\n",
    "/// and the head part; the flip's AddItem and RemoveItem keep the\n",
    "/// player's own inventory on its own 0x14; then the two\n",
    "/// scene starts (ADR-073 step 4's S4), creations judged as state rows whose\n",
    "/// hook is the scene count; then (step 4's S6) AddToMap, an\n",
    "/// everyone row kept as a quest's map marker record. Every owner on a\n",
    "/// subject is asked (ADR-073 decision 6), and the hook column holds what\n",
    "/// the seam's name lists held. Fifty-three live rows; then (step 4's S5)\n",
    "/// every other native of\n",
    "/// FunctionsDump.txt, staged: counted on its seat by what it would do and\n",
    "/// run there as before, refused by the server until its batch unstages.\n",
    "/// A native with no live row has no channel.\n",
);

/// The staged rows' comment in natives_table.rs, above the first.
const STAGED_NOTE: &str = concat!(
    "    // the derived rows, staged (ADR-073 step 4's S5): every other\n",
    "    // native of FunctionsDump.txt in the dump's order, its cells the rules'\n",
    "    // with any overlay entry's over them, counted on its seat as\n",
    "    // would-forward, would-relay, would-filter, would-skip or would-run by\n",
    "    // its stack's root kind and run there as before; the server refuses it\n",
    "    // by its row (channel_of) until its batch unstages (S8)\n",
);

/// The index's doc comment in natives_table.rs.
const INDEX_DOC: &str = concat!(
    "/// The table's open-addressed index (natives-gen): a pair's slot is\n",
    "/// row_key_hash's low bits under INDEX_MASK, its row the first slot of the\n",
    "/// probe from there that names it, an empty slot u16::MAX; twice the rows'\n",
    "/// count rounded up to a power of two, so every probe ends at an empty slot\n",
    "/// (ADR-073 step 4's S5: no packet scans the table).\n",
);

/// The table's index as natives-gen lays it out: each row of the table, in
/// its order, at the first free slot of its key's probe.
#[must_use]
pub fn index_of(rows: &[TableRow]) -> Vec<u16> {
    let slots = rows.len().saturating_mul(2).next_power_of_two().max(64);
    let mask = slots.saturating_sub(1);
    let mut index = vec![u16::MAX; slots];
    for (i, row) in rows.iter().enumerate() {
        let Ok(at) = u16::try_from(i) else {
            break;
        };
        let hash = natives::row_key_hash(row.cls, row.func);
        let mut slot = usize::from(u16::try_from(hash & 0xffff).unwrap_or(0)) & mask;
        for _ in 0..slots {
            match index.get_mut(slot) {
                Some(free) if *free == u16::MAX => {
                    *free = at;
                    break;
                }
                _ => slot = slot.wrapping_add(1) & mask,
            }
        }
    }
    index
}

/// natives_table.rs as the rows make it: the header, the table's doc
/// comment, then each live row under its entry's note, in the overlay's
/// order, then the staged rows in the dump's, then the index. natives-gen
/// writes it; the generated-table test compares it with the committed file
/// byte for byte.
#[must_use]
pub fn table_source(generated: &Generated) -> String {
    let mut out = String::from(TABLE_HEADER);
    out.push('\n');
    out.push_str(TABLE_DOC);
    out.push_str("pub const TABLE: &[Row] = &[\n");
    let mut rows = Vec::new();
    for (n, row) in generated.table_rows().enumerate() {
        let table = TableRow::of_generated(row);
        if n == generated.live.len() {
            out.push_str(STAGED_NOTE);
        }
        for line in row.entry.filter(|e| e.live).map_or(&[][..], |e| e.note) {
            out.push_str("    //");
            if !line.is_empty() {
                out.push(' ');
                out.push_str(line);
            }
            out.push('\n');
        }
        out.push_str(&table.line());
        out.push('\n');
        rows.push(table);
    }
    out.push_str("];\n");
    let index = index_of(&rows);
    out.push('\n');
    out.push_str("/// The mask of a slot in [`INDEX`]: its length less one.\n");
    out.push_str(&format!("pub const INDEX_MASK: usize = {};\n", index.len().saturating_sub(1)));
    out.push('\n');
    out.push_str(INDEX_DOC);
    out.push_str(&format!("pub const INDEX: [u16; {}] = [\n", index.len()));
    for chunk in index.chunks(16) {
        let cells: Vec<String> = chunk.iter().map(u16::to_string).collect();
        out.push_str(&format!("    {},\n", cells.join(", ")));
    }
    out.push_str("];\n");
    out
}

/// The client's generated file (skymp5-client src/lib/nativeRows.generated.ts),
/// its header.
const TS_HEADER: &str = concat!(
    "// Generated by wire-rules natives-gen (ADR-073 step 4);\n",
    "// do not edit by hand. The live table's columns (skymp-wire wire-rules\n",
    "// natives_table.rs) as the client reads them, in place of the name lists its\n",
    "// services kept (scriptCallService.ts's record rows, hooks, evidence rows,\n",
    "// graph events and method subjects, spSnippetService.ts's look rows and\n",
    "// graph variables): natives-gen derives each from the table's keep, look,\n",
    "// subject, hook and relay cells, and natives_rules.rs's generated-table\n",
    "// test refuses a copy that differs. Names are the table's spelling, a\n",
    "// relay's in lower case as SpSnippetService compares them.\n",
);

/// A live row's relay native, or the row itself for one never relayed.
fn relay_or_self(row: &TableRow) -> (&'static str, &'static str) {
    match row.relay {
        Relay::Same | Relay::Never => (row.cls, row.func),
        Relay::Twin { cls, func, .. } => (cls, func),
    }
}

/// A TypeScript string literal of `text`, which a native's name never needs
/// escaped beyond a quote or a backslash.
fn ts_text(text: &str) -> String {
    format!("\"{}\"", text.replace('\\', "\\\\").replace('"', "\\\""))
}

/// nativeRows.generated.ts as the live rows make it: the record rows by
/// family, the look rows as a relay names them, the look-only rows a relay
/// names with its subject's sequence, and the graph variable rows' value
/// kinds. natives-gen writes it; the generated-table test compares it with
/// the committed file byte for byte.
#[must_use]
pub fn ts_source(generated: &Generated) -> String {
    let rows: Vec<TableRow> = generated.live_rows().map(TableRow::of_generated).collect();
    let mut out = String::from(TS_HEADER);
    out.push_str("\n// the record rows by their keep (Keep::Record): \"ref\" the ref state's, \"standing\"\n");
    out.push_str("// the standing's, \"own\" a player's own, \"marker\" a quest's map marker (an\n");
    out.push_str("// everyone row, ADR-073 step 4's S6), \"ai\" an NPC's AI variables (ADR-062's\n");
    out.push_str("// SetAV row as amended), \"world\" a write to a form nobody owns (an everyone\n");
    out.push_str("// row: a faction's relation, an actor base's essential flag), \"destruction\" an\n");
    out.push_str("// owner's write to its reference's destruction (the destroyed flag lifted, the\n");
    out.push_str("// destruction cleared), \"reset\" an owner's reset of its reference (its\n");
    out.push_str("// record returned to its cell's reset); a placement's is none of them (W3: the\n");
    out.push_str("// platform never batches it)\n");
    out.push_str("export const NATIVE_RECORD_FAMILIES: { readonly [native: string]: \"ref\" | \"standing\" | \"own\" | \"marker\" | \"ai\" | \"world\" | \"destruction\" | \"reset\" } = {\n");
    for row in &rows {
        let family = match row.keep {
            Keep::Record(RecordKind::RefState) => "ref",
            Keep::Record(RecordKind::Standing) => "standing",
            Keep::Record(RecordKind::PlayerOwn) => "own",
            Keep::Record(RecordKind::Marker) => "marker",
            Keep::Record(RecordKind::AiVariables) => "ai",
            Keep::Record(RecordKind::WorldForm) => "world",
            Keep::Record(RecordKind::Destruction) => "destruction",
            Keep::Record(RecordKind::Reset) => "reset",
            Keep::Record(RecordKind::Placement) | Keep::Nothing | Keep::Last | Keep::Evidence | Keep::Variable | Keep::Look(_) => continue,
        };
        out.push_str(&format!("  {}: {},\n", ts_text(&format!("{}.{}", row.cls, row.func)), ts_text(family)));
    }
    out.push_str("};\n");
    let names = |keep: &dyn Fn(&TableRow) -> Option<String>| -> Vec<String> {
        let mut seen: Vec<String> = Vec::new();
        for row in &rows {
            if let Some(name) = keep(row).filter(|n| !seen.contains(n)) {
                seen.push(name);
            }
        }
        seen
    };
    let relays = names(&|r| {
        // a firing's look: a row whose look is the place is never one
        matches!(r.look, Look::Also | Look::Only).then(|| {
            let (cls, func) = relay_or_self(r);
            format!("{cls}.{func}").to_ascii_lowercase()
        })
    });
    let look_only = names(&|r| (r.look == Look::Only && r.subject != Subject::Arg0Method).then(|| r.func.to_ascii_lowercase()));
    out.push_str("\n// the look rows as a relay names them (class.function in lower case): every\n");
    out.push_str("// row whose look is Also or Only (ADR-068), by its relay native, a\n");
    out.push_str("// twin's for a latent row, or by itself for a row never relayed as an action\n");
    out.push_str("export const NATIVE_LOOK_RELAYS: readonly string[] = [\n");
    for name in &relays {
        out.push_str(&format!("  {},\n", ts_text(name)));
    }
    out.push_str("];\n");
    out.push_str("\n// the look-only rows a relay names with its subject's seq (Look::Only on a\n");
    out.push_str("// subject its self names, so not Sound.Play's), by function in lower case\n");
    out.push_str("export const NATIVE_LOOK_ONLY_FNS: readonly string[] = [\n");
    for name in &look_only {
        out.push_str(&format!("  {},\n", ts_text(name)));
    }
    out.push_str("];\n");
    out.push_str("\n// the graph variable rows (Keep::Variable) by\n");
    out.push_str("// function in lower case: ScriptVar's folded kind of the value, its second\n");
    out.push_str("// parameter's (3 an int, 4 a float, 5 a bool)\n");
    out.push_str("export const NATIVE_GRAPH_VAR_KINDS: { readonly [fn: string]: number } = {\n");
    for row in &rows {
        if row.keep != Keep::Variable {
            continue;
        }
        let kind = match row.params.get(1) {
            Some(Param::Int) => 3,
            Some(Param::Float) => 4,
            Some(Param::Bool) => 5,
            _ => continue,
        };
        out.push_str(&format!("  {}: {kind},\n", row.func.to_ascii_lowercase()));
    }
    out.push_str("};\n");
    // ADR-073: the hook, keep, relay and
    // subject cells the client's batch reader keyed by spelling
    out.push_str("\n// the hook rows by their hook code (wire-rules natives.rs Hook::name; each\n");
    out.push_str("// code's decision 5 line is its verb doc's \"Content-specific code:\" line)\n");
    out.push_str("export const NATIVE_HOOKS: { readonly [native: string]: string } = {\n");
    for row in &rows {
        if row.hook != Hook::None {
            out.push_str(&format!("  {}: {},\n", ts_text(&format!("{}.{}", row.cls, row.func)), ts_text(row.hook.name())));
        }
    }
    out.push_str("};\n");
    out.push_str("\n// the rows kept as their subject's evidence (Keep::Evidence): sent from the\n");
    out.push_str("// batch as a ScriptCall, relayed to nobody\n");
    out.push_str("export const NATIVE_EVIDENCE: readonly string[] = [\n");
    for row in rows.iter().filter(|r| r.keep == Keep::Evidence) {
        out.push_str(&format!("  {},\n", ts_text(&format!("{}.{}", row.cls, row.func))));
    }
    out.push_str("];\n");
    out.push_str("\n// the rows whose relay sends a behavior graph event on the call's own self\n");
    out.push_str("// (natives.rs GRAPH_EVENT_RELAYS, a twin's for a latent row), by the index of\n");
    out.push_str("// the argument naming the event, its first string parameter\n");
    out.push_str("export const NATIVE_GRAPH_EVENT_RELAYS: { readonly [native: string]: number } = {\n");
    for row in &rows {
        let target = match row.relay {
            Relay::Same => Some((row.cls, row.func)),
            Relay::Twin { cls, func, .. } => Some((cls, func)),
            Relay::Never => None,
        };
        if row.subject != Subject::SelfRef || !target.is_some_and(|(c, f)| natives::relays_graph_event(c, f)) {
            continue;
        }
        if let Some(arg) = row.params.iter().position(|p| *p == Param::String) {
            out.push_str(&format!("  {}: {arg},\n", ts_text(&format!("{}.{}", row.cls, row.func))));
        }
    }
    out.push_str("};\n");
    out.push_str("\n// the methods whose subject is their first argument, their self another form\n");
    out.push_str("// (Subject::Arg0Method: Sound.Play's source)\n");
    out.push_str("export const NATIVE_ARG0_SUBJECTS: readonly string[] = [\n");
    for row in rows.iter().filter(|r| r.subject == Subject::Arg0Method) {
        out.push_str(&format!("  {},\n", ts_text(&format!("{}.{}", row.cls, row.func))));
    }
    out.push_str("];\n");
    out
}

fn kind_name(kind: Kind) -> String {
    format!("{kind:?}")
}

fn owner_name(owner: Owner) -> String {
    format!("{owner:?}")
}

fn relay_name(relay: Relay) -> String {
    match relay {
        Relay::Same => "same".to_owned(),
        Relay::Never => "none".to_owned(),
        Relay::Twin { cls, func, .. } => format!("twin:{cls}.{func}"),
    }
}

fn type_name(ty: &Type) -> &'static str {
    ty.object.unwrap_or(ty.raw)
}

/// A native's signature as the ledger shows it, "static Bool
/// Game.UsingGamepad() latent".
#[must_use]
pub fn signature(n: &Native) -> String {
    let args: Vec<String> = n
        .args
        .iter()
        .map(|a| format!("{} {}", type_name(&a.ty), a.name))
        .collect();
    format!(
        "{}{} {}.{}({}){}",
        if n.is_static { "static " } else { "" },
        type_name(&n.ret),
        n.cls,
        n.name,
        args.join(", "),
        if n.latent { " latent" } else { "" }
    )
}

/// The TSV's header line.
pub const TSV_HEADER: &str = "native\tsignature\tkind\tsubject\towner\taudience\trelay\tkeep\tlook\tscoped\thook\tparams\trule\trow\tstage\tsource\tevidence";

/// Every native's row as natives.tsv, one line per native, the header
/// first, in the table's
/// order. `row` is the native's index in the table, `stage` "live" or
/// "staged" (step 4's S5); `source` the rule's code and decision
/// 5 line, or the entry's class and citation; `evidence` what the row rests
/// on ("static": the dump's declaration and a rule; a trace writes
/// "trace").
#[must_use]
pub fn tsv(generated: &Generated) -> String {
    let mut out = String::from(TSV_HEADER);
    out.push('\n');
    for (place, row) in generated.table_rows().enumerate() {
        let c = &row.cells;
        let params = c
            .params
            .iter()
            .map(|x| format!("{x:?}"))
            .collect::<Vec<_>>()
            .join(",");
        let stage = if row.entry.is_some_and(|e| e.live) { "live" } else { "staged" };
        let source = match row.entry.map(|e| e.class) {
            Some(Class::Decided { cites }) => format!("decided: {cites}"),
            Some(Class::Stopgap {
                replaced_by,
                deletes,
            }) => format!("stopgap: replaced by {replaced_by}; deletes {deletes}"),
            None => format!("{}: {}", row.derived.rule.code(), row.derived.rule.line()),
        };
        let keep = match c.keep {
            Keep::Record(k) => format!("Record({k:?})"),
            other => format!("{other:?}"),
        };
        let fields = [
            format!("{}.{}", row.cls, row.func),
            signature(&row.native),
            kind_name(c.kind),
            format!("{:?}", c.subject),
            owner_name(c.owner),
            format!("{:?}", c.audience),
            relay_name(c.relay),
            keep,
            format!("{:?}", c.look),
            format!("{:?}", c.scoped),
            if c.hook == Hook::None { "none".to_owned() } else { c.hook.name().to_owned() },
            params,
            row.derived.rule.code().to_owned(),
            place.to_string(),
            stage.to_owned(),
            source,
            "static".to_owned(),
        ];
        out.push_str(&fields.map(|f| f.replace(['\t', '\n'], " ")).join("\t"));
        out.push('\n');
    }
    out
}

/// A rule's count over every native, with the first native it took (the
/// tool's summary: decision 7, a list named once with one subject, then
/// counted).
#[must_use]
pub fn rule_counts(generated: &Generated) -> Vec<(Rule, usize, Option<String>)> {
    RULES
        .iter()
        .map(|&rule| {
            let mut taken = generated.rows.iter().filter(|r| r.derived.rule == rule);
            let first = taken
                .next()
                .map(|r| format!("{}.{}", r.native.cls, r.native.name));
            (
                rule,
                usize::from(first.is_some()).saturating_add(taken.count()),
                first,
            )
        })
        .collect()
}

#[cfg(test)]
#[allow(clippy::panic)] // a test's failure message, never a packet's path
mod tests {
    use super::*;

    const DUMP: &str = include_str!(
        "../../../../skyrim-platform/src/platform_se/codegen/convert-files/FunctionsDump.txt"
    );

    const PEX: &str = include_str!(
        "../../../../skyrim-platform/src/platform_se/codegen/convert-files/PexNatives.txt"
    );

    fn dump() -> Dump {
        parse_dumps(DUMP, Some(PEX)).unwrap_or_else(|e| panic!("{e}"))
    }

    fn generated() -> Generated {
        generate(&dump(), OVERLAY).unwrap_or_else(|r| {
            panic!(
                "{}",
                r.iter()
                    .map(ToString::to_string)
                    .collect::<Vec<_>>()
                    .join("\n")
            )
        })
    }

    fn entry(native: &'static str, class: Class, cells: &'static [Cell]) -> Entry {
        Entry {
            native,
            class,
            live: false,
            note: &[],
            cells,
        }
    }

    fn derived(d: &Dump, cls: &str, name: &str) -> Derived {
        let n = d
            .native(cls, name)
            .unwrap_or_else(|| panic!("{cls}.{name}"));
        derive(d, n)
    }

    #[test]
    fn the_dump_holds_its_natives_and_never_an_offset() {
        let d = parse_dump(DUMP).unwrap_or_else(|e| panic!("{e}"));
        assert_eq!(d.natives().len(), 1411);
        // and PexNatives.txt adds the compiled scripts' 275
        assert_eq!(dump().natives().len(), 1686);
        assert_eq!(d.natives().iter().filter(|n| n.is_static).count(), 302);
        assert_eq!(d.natives().iter().filter(|n| n.latent).count(), 48);
        // the reader keeps no offset: Native has no field for one
        let n = d
            .native("Game", "GetPlayer")
            .unwrap_or_else(|| panic!("GetPlayer"));
        assert_eq!((n.cls, n.name), ("Game", "getplayer"));
        assert!(matches!(parse_dump("{}"), Err(DumpError::Json(_))));
    }

    // PexNatives.txt's natives follow every one of the dump's, so no row the
    // dump makes moves; each is declared, and its scoped column is Runs
    // whatever the rules would read from its shape
    #[test]
    fn a_compiled_scripts_natives_follow_the_dumps_and_route_nowhere() {
        let alone = parse_dump(DUMP).unwrap_or_else(|e| panic!("{e}"));
        let both = dump();
        let n = alone.natives().len();
        assert_eq!(both.natives().get(..n), Some(alone.natives()));
        let declared = both.natives().get(n..).unwrap_or_default();
        assert!(!declared.is_empty());
        for native in declared {
            assert!(native.declared, "{}.{}", native.cls, native.name);
            assert_eq!(derive(&both, native).cells.scoped, Scoped::Runs, "{}.{}", native.cls, native.name);
        }
        // a static with no object and no result, which the rules route to the
        // acting player's seat when the dump declares it
        let shaped = r#"{"types": {"Kit": {"globalFunctions": [{"arguments": [], "isLatent": false, "name": "Ping",
            "returnType": {"rawType": "None"}}], "memberFunctions": []}}}"#;
        let from_dump = parse_dumps(shaped, None).unwrap_or_else(|e| panic!("{e}"));
        let from_pex = parse_dumps("{\"types\": {}}", Some(shaped)).unwrap_or_else(|e| panic!("{e}"));
        let ping = |d: &Dump| derive(d, d.native("Kit", "Ping").unwrap_or_else(|| panic!("Ping"))).cells.scoped;
        assert_eq!(ping(&from_dump), Scoped::ActingSeatAlone);
        assert_eq!(ping(&from_pex), Scoped::Runs);
        // a native both files declare is refused
        let twice = parse_dumps(shaped, Some(shaped)).err();
        assert_eq!(twice, Some(DumpError::Twice("Kit.Ping".to_owned())));
        assert_eq!(
            twice.map(|e| e.to_string()).unwrap_or_default(),
            "Kit.Ping is in FunctionsDump.txt and PexNatives.txt both"
        );
        // and one with more parameters than a row holds
        let arg = r#"{"name": "a", "type": {"rawType": "Int"}}"#;
        let args = vec![arg; natives::MAX_PARAMS + 1].join(", ");
        let long: &'static str = Box::leak(
            format!(r#"{{"types": {{"Kit": {{"globalFunctions": [{{"arguments": [{args}], "isLatent": false, "name": "Long", "returnType": {{"rawType": "None"}}}}], "memberFunctions": []}}}}}}"#)
                .into_boxed_str(),
        );
        let too_long = parse_dumps("{\"types\": {}}", Some(long)).err();
        assert_eq!(too_long, Some(DumpError::TooManyParams("Kit.Long".to_owned(), natives::MAX_PARAMS + 1)));
        assert_eq!(
            too_long.map(|e| e.to_string()).unwrap_or_default(),
            "Kit.Long declares 25 parameters, past the 24 a row holds"
        );
    }

    #[test]
    fn each_rule_takes_its_natives() {
        let d = dump();
        let k = |cls: &str, name: &str| {
            let r = derived(&d, cls, name);
            (r.rule, r.cells.kind, r.cells.owner)
        };
        use natives::Kind as K;
        use natives::Owner as O;
        // K1: a question with a result
        assert_eq!(
            k("Actor", "WornHasKeyword"),
            (Rule::Read, K::Local, O::Player)
        );
        assert_eq!(
            k("Game", "GetPlayer"),
            (Rule::Read, K::Local, O::Player)
        );
        // K2: a wait is the VM's own
        assert_eq!(
            k("ObjectReference", "WaitForAnimationEvent"),
            (Rule::Vm, K::Local, O::Player)
        );
        assert_eq!(
            k("utility", "Wait"),
            (Rule::Vm, K::Local, O::Player)
        );
        // K3: the screen
        assert_eq!(
            k("ImageSpaceModifier", "Apply"),
            (Rule::Screen, K::Local, O::Player)
        );
        // K4: a render on an object, a static's on its first argument
        assert_eq!(
            k("Debug", "SendAnimationEvent"),
            (Rule::Render, K::Action, Owner::Asked)
        );
        assert_eq!(
            derived(&d, "Debug", "SendAnimationEvent").cells.subject,
            Subject::Arg0
        );
        // a Player in a name is no rule: PlayerKnows asks nothing by its
        // first word and is nobody's, a Form's
        assert_eq!(
            k("Form", "PlayerKnows"),
            (Rule::Nobodys, K::Everyone, O::Nobody)
        );
        // K5: a static on no object is the player's own state, never Local
        // (New 1): the word wall's TeachWord, its skip by its subject
        let teach = derived(&d, "Game", "TeachWord");
        assert_eq!(
            (
                teach.rule,
                teach.cells.kind,
                teach.cells.subject,
                teach.cells.owner
            ),
            (
                Rule::OwnGame,
                K::State,
                Subject::Nothing,
                O::Player
            )
        );
        assert_eq!(teach.cells.scoped, Scoped::ActingSeatAlone);
        assert_eq!(
            derived(&d, "Debug", "MessageBox").cells.scoped,
            Scoped::ActingSeatAlone
        );
        // the latent wait and every read keep running in a scope
        assert_eq!(derived(&d, "utility", "Wait").cells.scoped, Scoped::Runs);
        assert_eq!(derived(&d, "Game", "GetPlayer").cells.scoped, Scoped::Runs);
        // K6: a scene's start is its starter's
        assert_eq!(
            k("Scene", "Start"),
            (Rule::Creates, Kind::Create, Owner::Creator)
        );
        assert_eq!(
            k("ObjectReference", "PlaceAtMe"),
            (Rule::Creates, Kind::Create, Owner::Creator)
        );
        // K7: a faction is nobody's
        assert_eq!(
            k("Faction", "SetEnemy"),
            (Rule::Nobodys, K::Everyone, O::Nobody)
        );
        // K8: a hire is no longer Local (decision 6's hire row, step 5)
        assert_eq!(
            k("Actor", "SetPlayerTeammate"),
            (Rule::Owned, K::State, Owner::Asked)
        );
    }

    // SKSE's own scripts change nothing a player owns: Math's and
    // StringUtil's natives return a value made from their arguments alone
    // (SKSE's PapyrusMath.cpp, PapyrusStringUtil.cpp), a ModEvent is built
    // and sent to this game's own VM registrations as Form.SendModEvent's is
    // (PapyrusModEvent.cpp: Create stores it, Send queues it to each script
    // registered for its name), UI's natives read and call this game's menus
    // (PapyrusUI.cpp), and SKSE's report its own version
    #[test]
    fn skses_own_scripts_are_local() {
        let d = dump();
        let k = |cls: &str, name: &str| {
            let r = derived(&d, cls, name);
            (r.rule, r.cells.kind, r.cells.owner)
        };
        use natives::Kind as K;
        use natives::Owner as O;
        // K1: a computation is a read of its arguments
        for (cls, name) in [
            ("math", "sin"),
            ("math", "LeftShift"),
            ("stringutil", "Substring"),
            ("stringutil", "Split"),
            ("stringutil", "AsOrd"),
        ] {
            assert_eq!(k(cls, name), (Rule::Read, K::Local, O::Player), "{cls}.{name}");
        }
        // K2: a mod event is the VM's own
        for name in ["Create", "PushForm", "Send"] {
            assert_eq!(k("modevent", name), (Rule::Vm, K::Local, O::Player), "modevent.{name}");
        }
        // K3: a menu is the screen
        for name in ["InvokeString", "SetFloat", "CloseCustomMenu"] {
            assert_eq!(k("UI", name), (Rule::Screen, K::Local, O::Player), "UI.{name}");
        }
        // a menu's call with no result, inside another player's acting
        // scope, runs on the acting player's seat alone, as a message box
        // does
        assert_eq!(
            derived(&d, "UI", "InvokeString").cells.scoped,
            Scoped::ActingSeatAlone
        );
        let skses = ["math", "stringutil", "modevent", "ui", "skse"];
        let mut seen = 0;
        for n in d.natives() {
            if skses.contains(&n.cls.to_ascii_lowercase().as_str()) {
                seen += 1;
                assert_eq!(derive(&d, n).cells.kind, K::Local, "{}.{}", n.cls, n.name);
            }
        }
        // Math 15, StringUtil 8, ModEvent 6, UI 21 and SKSE 5
        assert_eq!(seen, 55);
    }

    // PapyrusUtil's scripts change nothing another game holds: its array
    // helpers return a value made from their arguments alone
    // (PapyrusUtil.psc), JsonUtil and MiscUtil read and write files on this
    // game's own disk and switch its console and free camera (JsonUtil.psc,
    // MiscUtil.psc), and MiscUtil's scans read this game's loaded cell.
    // StorageUtil's reads answer the values this game's own SKSE co-save
    // keeps on a form (StorageUtil.psc), which no channel carries: Local, a
    // stopgap naming that channel
    #[test]
    fn papyrusutils_scripts_are_local() {
        let d = dump();
        let k = |cls: &str, name: &str| {
            let r = derived(&d, cls, name);
            (r.rule, r.cells.kind, r.cells.owner)
        };
        use natives::Kind as K;
        use natives::Owner as O;
        // K1: an array helper is a computation, a scan a read
        for (cls, name) in [
            ("PapyrusUtil", "MergeStringArray"),
            ("PapyrusUtil", "CountForm"),
            ("PapyrusUtil", "StringSplit"),
            ("MiscUtil", "ScanCellNPCs"),
        ] {
            assert_eq!(k(cls, name), (Rule::Read, K::Local, O::Player), "{cls}.{name}");
        }
        // K2: a script's files on this game's disk are the VM's own
        for (cls, name) in [
            ("JsonUtil", "SetIntValue"),
            ("JsonUtil", "Save"),
            ("JsonUtil", "FormListAdd"),
            ("MiscUtil", "WriteToFile"),
            ("MiscUtil", "FilesInFolder"),
        ] {
            assert_eq!(k(cls, name), (Rule::Vm, K::Local, O::Player), "{cls}.{name}");
        }
        let g = generated();
        let mut seen = 0;
        for r in &g.rows {
            let cls = r.cls.to_ascii_lowercase();
            if !["papyrusutil", "jsonutil", "miscutil", "storageutil"].contains(&cls.as_str()) {
                continue;
            }
            seen += 1;
            assert_eq!(r.cells.kind, K::Local, "{}.{}", r.cls, r.func);
            if cls == "storageutil" {
                // the rules read a static on no object as the player's own
                // state; the overlay says what it is, and what replaces it
                assert_eq!(r.derived.rule, Rule::OwnGame, "{}", r.func);
                let class = r.entry.map(|e| e.class);
                assert!(matches!(class, Some(Class::Stopgap { replaced_by, deletes }) if replaced_by.contains("StorageUtil's values keyed on a form") && deletes.contains("census")), "StorageUtil.{}: {class:?}", r.func);
            } else {
                assert!(r.entry.is_none(), "{}.{}", r.cls, r.func);
            }
        }
        // JsonUtil 85, PapyrusUtil 7, MiscUtil 6 and StorageUtil 4
        assert_eq!(seen, 102);
    }

    // RaceMenu's natives change a character's look (its NiOverride.psc and
    // CharGen.psc): where RaceMenu is present a player's look is the one
    // record of its face and body, taken whole from the preset its client
    // saves at the menu's close (ADR-026), so a write stays the character's
    // state, its owner asked, and is never relayed as itself; a preset's save
    // is a file on this game's disk and the tint cache this game's
    // renderer's, both Local; the reads are K1's
    #[test]
    fn racemenus_natives_are_the_players_look() {
        use natives::Kind as K;
        let g = generated();
        let mut seen = 0;
        for r in &g.rows {
            let cls = r.cls.to_ascii_lowercase();
            if cls != "nioverride" && cls != "chargen" {
                continue;
            }
            seen += 1;
            let func = r.func.to_ascii_lowercase();
            let class = r.entry.map(|e| e.class);
            assert_eq!(r.cells.relay, Relay::Never, "{}.{}", r.cls, r.func);
            if func.starts_with("get") {
                assert_eq!((r.derived.rule, r.cells.kind, class), (Rule::Read, K::Local, None), "{}.{}", r.cls, r.func);
            } else if ["savecharacterpreset", "enabletinttexturecache", "releasetinttexturecache"].contains(&func.as_str()) {
                assert!(r.cells.kind == K::Local && matches!(class, Some(Class::Decided { .. })), "{}.{}: {:?} {class:?}", r.cls, r.func, r.cells.kind);
            } else {
                assert_eq!((r.cells.kind, r.cells.subject, r.cells.owner), (K::State, Subject::Arg0, Owner::Asked), "{}.{}", r.cls, r.func);
                assert!(matches!(class, Some(Class::Decided { cites }) if cites.contains("ADR-026")), "{}.{}: {class:?}", r.cls, r.func);
            }
        }
        // NiOverride 29 and CharGen 4
        assert_eq!(seen, 33);
    }

    // MCM Helper runs a mod's configuration menu on this game (its
    // MCM_ConfigBase answers SkyUI's menu events natively) and keeps each
    // setting a player changes in a per-mod INI file on this game's disk:
    // the player's own UI, never another game's or the world's (the rules
    // read MCM_ConfigBase, a quest, as nobody's and ran it on every seat)
    #[test]
    fn mcm_helpers_menus_are_the_screen() {
        let d = dump();
        let k = |cls: &str, name: &str| {
            let r = derived(&d, cls, name);
            (r.rule, r.cells.kind, r.cells.audience)
        };
        use natives::Kind as K;
        for name in ["SetModSettingInt", "SetModSettingBool", "RefreshMenu", "LoadConfig"] {
            assert_eq!(k("MCM_ConfigBase", name), (Rule::Screen, K::Local, Audience::Nobody), "MCM_ConfigBase.{name}");
        }
        let mut seen = 0;
        for n in d.natives() {
            let cls = n.cls.to_ascii_lowercase();
            if cls == "mcm_configbase" || cls == "mcm" {
                seen += 1;
                assert_eq!(derive(&d, n).cells.kind, K::Local, "{}.{}", n.cls, n.name);
            }
        }
        // MCM_ConfigBase 8 and MCM 1
        assert_eq!(seen, 9);
    }

    // powerofthree's natives (its PO3_SKSEFunctions.psc and po3_Tweaks):
    // two return a new array of a reference's items, a read that changes
    // nothing (a stopgap the AddChange trace replaces); AddKeywordToForm
    // writes a form nobody owns on this game alone, which the world forms'
    // record would carry (a stopgap until a script outside the mods that wrap
    // it calls it); UpdateCrosshairs is this game's screen; the detection
    // switches stay the rules' state of the actor, run by its simulator
    // (ADR-063), and the reads K1's
    #[test]
    fn powerofthrees_natives_are_read_where_they_change_nothing() {
        use natives::Kind as K;
        let g = generated();
        let row = |func: &str| {
            g.rows
                .iter()
                .find(|r| r.cls == "PO3_SKSEFunctions" && r.func == func)
                .unwrap_or_else(|| panic!("{func}"))
        };
        for func in ["AddAllEquippedItemsToArray", "AddAllItemsToArray", "AddKeywordToForm"] {
            let r = row(func);
            assert_eq!((r.cells.kind, r.cells.relay), (K::Local, Relay::Never), "{func}");
            assert!(matches!(r.entry.map(|e| e.class), Some(Class::Stopgap { .. })), "{func}");
        }
        assert!(matches!(row("AddKeywordToForm").entry.map(|e| e.class), Some(Class::Stopgap { replaced_by, .. }) if replaced_by.contains("world's record")));
        let cross = row("UpdateCrosshairs");
        assert!(cross.cells.kind == K::Local && matches!(cross.entry.map(|e| e.class), Some(Class::Decided { .. })));
        for func in ["PreventActorDetecting", "ResetActorDetecting"] {
            let r = row(func);
            assert_eq!((r.derived.rule, r.cells.kind, r.cells.owner, r.entry.is_none()), (Rule::Owned, K::State, Owner::Asked, true), "{func}");
        }
        for func in ["GetAllFormsInMod", "GetParentLocation"] {
            assert_eq!((row(func).cells.kind, row(func).derived.rule), (K::Local, Rule::Read), "{func}");
        }
        let seen = g.rows.iter().filter(|r| r.cls.eq_ignore_ascii_case("PO3_SKSEFunctions") || r.cls.eq_ignore_ascii_case("po3_Tweaks")).count();
        // PO3_SKSEFunctions 8 and po3_Tweaks 1
        assert_eq!(seen, 9);
    }

    // Dylbill's libraries and ConsoleUtil change nothing another game holds:
    // DbSkseEvents registers a script for global events (the VM's own, K2);
    // PapyrusUtilEx edits a script's own array property in place, a variable
    // its object's script record carries (ADR-065 decision 5); the console's
    // selected reference and the clipboard are this seat's; and a console
    // command runs on this game alone, a stopgap until its commands are read
    #[test]
    fn dylbills_libraries_are_this_games() {
        use natives::Kind as K;
        let g = generated();
        let mut seen = 0;
        for r in &g.rows {
            if !["DbSkseEvents", "DbSKSEFunctions", "ConsoleUtil", "PapyrusUtilEx"].contains(&r.cls) {
                continue;
            }
            seen += 1;
            let class = r.entry.map(|e| e.class);
            assert_eq!((r.cells.kind, r.cells.relay), (K::Local, Relay::Never), "{}.{}", r.cls, r.func);
            if r.cls == "DbSkseEvents" && !r.func.starts_with("Is") {
                assert_eq!((r.derived.rule, class), (Rule::Vm, None), "{}", r.func);
            } else if r.func.starts_with("Execute") {
                assert!(matches!(class, Some(Class::Stopgap { .. })), "{}.{}", r.cls, r.func);
            } else if ["SetSelectedReference", "SetClipBoardText", "RemoveFromArray", "ResizeArray", "SliceArrayOnto"].contains(&r.func) {
                assert!(matches!(class, Some(Class::Decided { .. })), "{}.{}", r.cls, r.func);
            } else {
                assert_eq!((r.derived.rule, class), (Rule::Read, None), "{}.{}", r.cls, r.func);
            }
        }
        // DbSkseEvents 9, DbSKSEFunctions 10, ConsoleUtil 4 and PapyrusUtilEx 4
        assert_eq!(seen, 27);
    }

    // Intuitive Dragon Ride Control's natives (its _ts_DR_RideControlScript
    // .psc): its settings, key mapping and display (the script's MCM
    // interface, initialization and display sections) are the player's own
    // configuration on this game, Local; a ride command drives the dragon its
    // player rides, the rider's own ride (ADR-073 decision 6: a mount is its
    // rider's), so the reference a landing, a take-off, a hover or a stopped
    // fast travel takes is its destination, not its subject; a combat target
    // cleared is the dragon's own state, its owner asked
    #[test]
    fn dragon_ride_controls_are_the_riders() {
        use natives::Kind as K;
        let g = generated();
        let settings = [
            "InitializeData_SKSE", "SetINIVars_SKSE", "SetKeyMapping_SKSE", "UpdateDisplay_SKSE", "SetInitialAutoCombatMode_SKSE",
            "SetDisplayFlyingMode_SKSE", "SetDragonSpeeds_SKSE", "SetTargetReticleMode_SKSE", "SetReticleLockAnimationStyle_SKSE",
            "SetTDMLock_SKSE", "SetPrimaryTargetMode_SKSE", "SetMaxTargetDistance_SKSE", "SetDistanceMultiplierSmall_SKSE",
            "SetDistanceMultiplierLarge_SKSE", "SetDistanceMultiplierExtraLarge_SKSE", "SetMaxTargetScanAngle_SKSE",
            "SetCameraLockInitiallyEnabled_SKSE", "SetIgnoredCameraPitch_SKSE", "SetBreathShoutList_SKSE", "SetBallShoutList_SKSE",
            "SetDisplayMessages_SKSE",
        ];
        let destinations = ["DragonLandPlayerRiding_SKSE", "DragonTakeOffPlayerRiding_SKSE", "DragonHoverPlayerRiding_SKSE", "TriggerLand_SKSE", "StopFastTravel_SKSE"];
        let mut seen = 0;
        for r in g.rows.iter().filter(|r| r.cls.starts_with("_ts_DR_")) {
            seen += 1;
            let class = r.entry.map(|e| e.class);
            let cells = (r.cells.kind, r.cells.subject, r.cells.owner, r.cells.relay);
            if settings.contains(&r.func) {
                assert!(r.cells.kind == K::Local && matches!(class, Some(Class::Decided { .. })), "{}: {cells:?}", r.func);
            } else if destinations.contains(&r.func) {
                assert_eq!(cells, (K::State, Subject::Nothing, Owner::Player, Relay::Never), "{}", r.func);
                assert!(matches!(class, Some(Class::Decided { cites }) if cites.contains("ADR-073 decision 6")), "{}", r.func);
            } else if r.func == "ClearCombatTargets" {
                assert_eq!((r.derived.rule, cells.0, cells.1, cells.2, class), (Rule::Owned, K::State, Subject::Arg0, Owner::Asked, None));
            } else if r.derived.rule == Rule::OwnGame {
                // the other ride commands: the rider's own ride, as the rules read them
                assert_eq!((cells, class), ((K::State, Subject::Nothing, Owner::Player, Relay::Never), None), "{}", r.func);
            } else {
                assert!(matches!(r.derived.rule, Rule::Read | Rule::Vm) && r.cells.kind == K::Local && class.is_none(), "{}", r.func);
            }
        }
        // _ts_DR_RideControlScript 47 and _ts_DR_PlayerAliasScript 1
        assert_eq!(seen, 48);
    }

    #[test]
    fn four_twins_and_no_latent_row_relayed_as_itself() {
        let d = dump();
        let mut twins: Vec<String> = Vec::new();
        for n in d.natives() {
            let r = derive(&d, n);
            match r.cells.relay {
                Relay::Twin { cls, func, args } => {
                    assert!(n.latent, "{}.{}", n.cls, n.name);
                    assert!(
                        args.iter().all(|&a| usize::from(a) < n.args.len()),
                        "{}.{}",
                        n.cls,
                        n.name
                    );
                    twins.push(format!("{}.{} as {cls}.{func}", n.cls, n.name));
                }
                Relay::Same => assert!(
                    !n.latent,
                    "{}.{} is latent and relayed as itself",
                    n.cls, n.name
                ),
                Relay::Never => {}
            }
        }
        assert_eq!(
            twins,
            [
                "ObjectReference.Disable as ObjectReference.DisableNoWait",
                "ObjectReference.Enable as ObjectReference.EnableNoWait",
                "ObjectReference.PlayAnimationAndWait as ObjectReference.PlayAnimation",
                "Sound.PlayAndWait as Sound.Play",
            ]
        );
    }

    #[test]
    fn the_kinds_and_rules_are_pinned() {
        let g = generated();
        use natives::Kind as K;
        let kinds = |of: &dyn Fn(&GeneratedRow) -> Kind| {
            [
                K::Local,
                K::State,
                K::Everyone,
                K::Action,
                Kind::Create,
            ]
            .map(|k| g.rows.iter().filter(|r| of(r) == k).count())
        };
        // the rules' kinds (Local, State, Everyone, Action, Create), then the
        // overlay's: BlockActivation Local, the weather's release and
        // AddToMap's quest marker Everyone (S6), CreateDetectionEvent and the
        // Undead FX build's four Actor look rows (SetEyeTexture, SetAlpha,
        // SetCriticalStage, AttachAshPile) actions, and the two placements
        // state rows; PexNatives.txt's 275 add 195 Local and 80 State by the
        // rules, and StorageUtil's four reads, RaceMenu's
        // preset save and its two tint cache switches, powerofthree's two
        // array reads, keyword write and crosshair, and Dylbill's console
        // selection, clipboard, three array edits and two console commands,
        // and Dragon Ride Control's 21 settings are overlaid Local. SKSE's own scripts are Local (Math's 15, StringUtil's 3 and
        // ModEvent's 6 of PexNatives.txt's, and UI's 14 of the dump's, that K5
        // read as State), and so are PapyrusUtil's (its array helpers 6 and
        // MiscUtil's scan by K1, JsonUtil's 74 and MiscUtil's 5 files by K2),
        // and so are MCM Helper's 5 writes, K3's, that K7 read as Everyone,
        // and DbSkseEvents' 6 registrations, K2's
        assert_eq!(kinds(&|r| r.derived.cells.kind), [1009, 411, 239, 22, 5]);
        assert_eq!(kinds(&|r| r.cells.kind), [1049, 366, 241, 27, 3]);
        let by_rule: Vec<(&str, usize)> = rule_counts(&g)
            .iter()
            .map(|(r, n, _)| (r.code(), *n))
            .collect();
        // PexNatives.txt's 275 by rule: K1 97, K2 93, K3 5, K5 50, K8 30;
        // K1 takes Math's and StringUtil's 18 and PapyrusUtil's 6 from K5 and
        // MiscUtil's scan from K8, K2 ModEvent's 6 and JsonUtil's and
        // MiscUtil's 79 and K3 UI's 14, each from K5, and K3 MCM Helper's 5
        // from K7, and K2 DbSkseEvents' 6 from K5
        assert_eq!(
            by_rule,
            [
                ("K1", 741),
                ("K2", 220),
                ("K3", 48),
                ("K4", 22),
                ("K5", 171),
                ("K6", 5),
                ("K7", 239),
                ("K8", 240)
            ]
        );
    }

    #[test]
    fn the_overlay_reproduces_the_table() {
        let g = generated();
        let rows: Vec<TableRow> = g.table_rows().map(TableRow::of_generated).collect();
        let table: Vec<TableRow> = natives::TABLE.iter().map(TableRow::of).collect();
        assert_eq!(rows.len(), table.len());
        for (generated, committed) in rows.iter().zip(&table) {
            assert_eq!(generated, committed);
            assert_eq!(generated.line(), committed.line());
        }
        // the sixty-nine live rows first (Reset, an owner's reset of a
        // container, the last), every other native after them staged (S5),
        // the dump's whole and PexNatives.txt's 275 after it
        assert_eq!(table.len(), 1686);
        assert_eq!(table.iter().position(|r| r.staged), Some(70));
        assert!(table.iter().skip(70).all(|r| r.staged));
        assert_eq!(index_of(&rows), natives::INDEX.to_vec());
        // every live row is a decided entry's, or a stopgap's whose only cell
        // is a hook naming its own deleting condition (the scene starts,
        // until step 5a), or the stopgap of AddToMap's record,
        // whose entry names the step 1 quest record that replaces it: the
        // table is decisions over the rules
        for r in g.live_rows() {
            match r.entry.map(|e| (e.class, e.cells)) {
                Some((Class::Decided { .. }, _)) => {}
                Some((Class::Stopgap { .. }, [Cell::Hook(hook)])) => assert!(hook.line().contains("deletes"), "{}", r.func),
                Some((Class::Stopgap { replaced_by, deletes }, _)) if r.cells.keep == Keep::Record(RecordKind::Marker) => {
                    assert!(replaced_by.contains("step 1's quest record") && deletes.contains("step 1's quest record"), "{}", r.func);
                }
                other => panic!("{}.{}: {other:?}", r.cls, r.func),
            }
        }
    }

    // the generated-table check (it replaces the parity test against the
    // platform's NativeRows.inc, now retired): natives_table.rs is
    // what the rules and the overlay make, byte for byte
    #[test]
    fn the_generated_table_is_the_committed_one() {
        let g = generated();
        let made = table_source(&g);
        let committed = include_str!("natives_table.rs");
        if made != committed {
            let at = made
                .lines()
                .zip(committed.lines())
                .position(|(a, b)| a != b);
            panic!("natives_table.rs is stale (first differing line {at:?}): run `cargo run -p wire-rules --bin natives-gen`");
        }
        assert_eq!(made.matches("    Row {").count(), natives::TABLE.len());
        // and the client's file (step 4's S4: the TS lists read it)
        let ts = ts_source(&g);
        let committed = include_str!("../../../../skymp5-client/src/lib/nativeRows.generated.ts");
        if ts != committed {
            panic!("skymp5-client src/lib/nativeRows.generated.ts is stale: run `cargo run -p wire-rules --bin natives-gen`");
        }
    }

    // the client's file holds exactly the name lists it replaced
    // (scriptCallService.ts's refStateRows, standingRows, playerOwnRows and
    // playerItemRows; spSnippetService.ts's LOOK_ROWS, LOOK_ONLY_FNS and
    // GRAPH_VAR_KINDS), each now a column's
    #[test]
    fn the_client_file_holds_the_lists_it_replaced() {
        let ts = ts_source(&generated());
        let section = |from: &str| -> Vec<String> {
            let start = ts.find(from).unwrap_or_else(|| panic!("{from}"));
            ts.get(start..)
                .unwrap_or_default()
                .lines()
                .skip(1)
                .take_while(|l| l.starts_with("  "))
                .map(|l| l.trim().trim_end_matches(',').to_owned())
                .collect()
        };
        let mut families: Vec<String> = Vec::new();
        for (cls, funcs, family) in [
            ("ObjectReference", &["AddItem", "RemoveItem"][..], "own"),
            ("ObjectReference", &["Enable", "EnableNoWait", "Disable", "DisableNoWait", "Delete"][..], "ref"),
            ("Actor", &["SetFactionRank", "ModFactionRank", "RemoveFromFaction", "RemoveFromAllFactions", "SetCrimeFaction", "SetRelationshipRank"][..], "standing"),
            ("Actor", &["SetRace", "AddSpell", "RemoveSpell", "AddShout", "RemoveShout", "EquipItem", "ChangeHeadPart"][..], "own"),
            ("ObjectReference", &["AddToMap"][..], "marker"),
            ("Actor", &["SetActorValue"][..], "ai"),
            ("Faction", &["SetAlly", "SetEnemy", "SetReaction"][..], "world"),
            ("ActorBase", &["SetEssential"][..], "world"),
            ("ObjectReference", &["SetDestroyed", "ClearDestruction"][..], "destruction"),
            ("ObjectReference", &["Reset"][..], "reset"),
            ("Game", &["TeachWord"][..], "own"),
        ] {
            families.extend(funcs.iter().map(|f| format!("\"{cls}.{f}\": \"{family}\"")));
        }
        let mut got = section("NATIVE_RECORD_FAMILIES");
        got.sort();
        families.sort();
        assert_eq!(got, families);
        assert_eq!(
            section("NATIVE_LOOK_RELAYS"),
            [
                "\"objectreference.playanimation\"",
                "\"debug.sendanimationevent\"",
                "\"objectreference.setanimationvariablebool\"",
                "\"objectreference.setanimationvariableint\"",
                "\"objectreference.setanimationvariablefloat\"",
                "\"objectreference.setmotiontype\"",
                "\"objectreference.applyhavokimpulse\"",
                "\"sound.play\"",
                "\"objectreference.createdetectionevent\"",
            ]
        );
        assert_eq!(section("NATIVE_LOOK_ONLY_FNS"), ["\"setmotiontype\"", "\"applyhavokimpulse\"", "\"createdetectionevent\""]);
        assert_eq!(section("NATIVE_GRAPH_VAR_KINDS"), ["setanimationvariablebool: 5", "setanimationvariableint: 3", "setanimationvariablefloat: 4"]);
        // scriptCallService.ts's by-name branches
        // (Kill and KillSilent, SetDestroyed, SetMotionType and
        // ApplyHavokImpulse, ForceRefTo and Clear; ProcessTrapHit;
        // isAnimationRow; subjectOf's Sound.Play)
        let hooks = section("NATIVE_HOOKS");
        for line in [
            "\"Actor.Kill\": \"death-report\"",
            "\"Actor.KillSilent\": \"death-report\"",
            "\"ObjectReference.SetDestroyed\": \"trap-destroyed\"",
            "\"ObjectReference.SetMotionType\": \"trap-motion\"",
            "\"ObjectReference.ApplyHavokImpulse\": \"trap-impulse\"",
            "\"ReferenceAlias.ForceRefTo\": \"alias-fill\"",
            "\"ReferenceAlias.Clear\": \"alias-fill\"",
        ] {
            assert!(hooks.iter().any(|h| h == line), "{line}");
        }
        assert_eq!(hooks.len(), natives::TABLE.iter().filter(|r| !r.staged && r.hook != Hook::None).count());
        assert_eq!(section("NATIVE_EVIDENCE"), ["\"ObjectReference.ProcessTrapHit\""]);
        assert_eq!(section("NATIVE_GRAPH_EVENT_RELAYS"), ["\"ObjectReference.PlayAnimation\": 0", "\"ObjectReference.PlayAnimationAndWait\": 0"]);
        assert_eq!(section("NATIVE_ARG0_SUBJECTS"), ["\"Sound.Play\"", "\"EffectShader.Play\"", "\"EffectShader.Stop\"", "\"VisualEffect.Play\"", "\"VisualEffect.Stop\""]);
        assert!(!ts.contains('\u{2014}'));
    }

    #[test]
    fn the_overlay_refuses_what_is_no_decision() {
        let d = dump();
        let decided = Class::Decided {
            cites: "ADR-062 :4020",
        };
        let refused = |entries: &[Entry]| generate(&d, entries).err().unwrap_or_default();
        // a native the dump does not declare (ObjectReference.Unlock: a
        // script unlocks with Lock(False))
        assert_eq!(
            refused(&[entry(
                "ObjectReference.Unlock",
                decided,
                &[Cell::Kind(natives::Kind::Local)]
            )]),
            [Refusal::Unknown("ObjectReference.Unlock")]
        );
        // a decided entry citing nothing, a stopgap with no deleting condition
        assert_eq!(
            refused(&[entry(
                "ObjectReference.BlockActivation",
                Class::Decided { cites: " " },
                &[Cell::Kind(natives::Kind::Local)]
            )]),
            [Refusal::Incomplete("ObjectReference.BlockActivation")]
        );
        assert_eq!(
            refused(&[entry(
                "ObjectReference.BlockActivation",
                Class::Stopgap {
                    replaced_by: "a rule",
                    deletes: ""
                },
                &[Cell::Kind(natives::Kind::Local)]
            )]),
            [Refusal::Incomplete("ObjectReference.BlockActivation")]
        );
        // a cell the rules already give, and an entry that sets nothing
        assert_eq!(
            refused(&[entry(
                "Quest.Start",
                decided,
                &[Cell::Kind(natives::Kind::Everyone)]
            )]),
            [Refusal::Unchanged {
                native: "Quest.Start",
                cell: "kind"
            }]
        );
        assert_eq!(
            refused(&[entry("Quest.Start", decided, &[])]),
            [Refusal::Unchanged {
                native: "Quest.Start",
                cell: "nothing"
            }]
        );
        // one native twice, one cell twice
        let local = &[Cell::Kind(natives::Kind::Local)];
        assert_eq!(
            refused(&[
                entry("ObjectReference.BlockActivation", decided, local),
                entry("objectreference.blockactivation", decided, local)
            ]),
            [Refusal::Twice("objectreference.blockactivation")]
        );
        assert_eq!(
            refused(&[entry(
                "ObjectReference.BlockActivation",
                decided,
                &[
                    Cell::Kind(natives::Kind::Local),
                    Cell::Kind(natives::Kind::Everyone)
                ]
            )]),
            [Refusal::Repeated {
                native: "ObjectReference.BlockActivation",
                cell: "kind"
            }]
        );
        // a twin the dump does not hold
        assert_eq!(
            refused(&[entry(
                "ObjectReference.MoveTo",
                decided,
                &[Cell::Relay(Relay::Twin {
                    cls: "ObjectReference",
                    func: "MoveToNoWait",
                    args: &[0]
                })]
            )]),
            [Refusal::NoTwin("ObjectReference.MoveTo")]
        );
    }

    // the scope's rule for a call on the acting player: a state or an action
    // row whose owner is asked, on its self or its first argument; a read, a
    // form's method with the player its source, and a static on no object
    // keep their cells
    #[test]
    fn a_call_on_the_acting_player_is_scoped_to_that_players_seat() {
        let d = dump();
        for (cls, name) in [
            ("ObjectReference", "AddItem"),
            ("ObjectReference", "RemoveItem"),
            ("ObjectReference", "MoveTo"),
            ("Actor", "PlayIdle"),
            ("Actor", "EquipItem"),
            ("Debug", "SendAnimationEvent"),
        ] {
            assert_eq!(derived(&d, cls, name).cells.scoped, Scoped::OnActingPlayer, "{cls}.{name}");
        }
        for (cls, name) in [("ObjectReference", "GetItemCount"), ("Sound", "Play"), ("Form", "RegisterForAnimationEvent"), ("Quest", "SetCurrentStageID")] {
            assert_eq!(derived(&d, cls, name).cells.scoped, Scoped::Runs, "{cls}.{name}");
        }
        assert_eq!(derived(&d, "Game", "TeachWord").cells.scoped, Scoped::ActingSeatAlone);
    }

    // the table's rows scoped on the acting player, pinned: every one a state
    // or an action row whose owner is asked, on its self or its first
    // argument, the live rows among them
    #[test]
    fn the_table_scopes_its_rows_on_the_acting_player() {
        let on_player: Vec<&natives::Row> = natives::TABLE.iter().filter(|r| r.scoped == Scoped::OnActingPlayer).collect();
        assert_eq!(on_player.len(), 216);
        assert_eq!(on_player.iter().filter(|r| !r.staged).count(), 47);
        assert_eq!(on_player.iter().filter(|r| r.kind == Kind::Action).count(), 21);
        assert_eq!(on_player.iter().filter(|r| r.subject == Subject::Arg0).count(), 26);
        for r in &on_player {
            assert!(matches!(r.kind, Kind::State | Kind::Action), "{}.{}", r.cls, r.func);
            assert_eq!(r.owner, natives::Owner::Asked, "{}.{}", r.cls, r.func);
            assert!(matches!(r.subject, Subject::SelfRef | Subject::Arg0), "{}.{}", r.cls, r.func);
        }
        let first: Vec<String> = on_player.iter().take(3).map(|r| format!("{}.{}", r.cls, r.func)).collect();
        assert_eq!(first, ["ObjectReference.PlayAnimation", "ObjectReference.PlayAnimationAndWait", "Debug.SendAnimationEvent"]);
    }

    // a message is drawn on the screen of the game that runs the call, so
    // the overlay scopes its two shows to the acting player's seat over the
    // rule's cell
    #[test]
    fn a_message_shown_inside_an_acting_scope_is_the_acting_seats() {
        let g = generated();
        for native in ["Message.Show", "Message.ShowAsHelpMessage"] {
            let row = g
                .rows
                .iter()
                .find(|r| format!("{}.{}", r.native.cls, r.native.name).eq_ignore_ascii_case(native))
                .unwrap_or_else(|| panic!("{native}"));
            assert_eq!(row.cells.scoped, Scoped::ActingSeatAlone, "{native}");
            assert_eq!(row.derived.cells.scoped, Scoped::Runs, "{native}");
        }
    }

    // the overlay keeps three rows the rule would scope on the acting player
    // running as the scope has them: a push, whose own route judges it, and
    // the two rows the overlay decides are nobody's and the seat's own
    #[test]
    fn the_overlay_keeps_a_push_and_two_decided_rows_running_in_a_scope() {
        let g = generated();
        for native in ["ObjectReference.PushActorAway", "ObjectReference.AddToMap", "ObjectReference.BlockActivation"] {
            let row = g
                .rows
                .iter()
                .find(|r| format!("{}.{}", r.native.cls, r.native.name).eq_ignore_ascii_case(native))
                .unwrap_or_else(|| panic!("{native}"));
            assert_eq!(row.derived.cells.scoped, Scoped::OnActingPlayer, "{native}");
            assert_eq!(row.cells.scoped, Scoped::Runs, "{native}");
        }
    }

    #[test]
    fn two_natives_one_name_without_case_are_refused() {
        // the index cannot tell them apart (Papyrus names compare without
        // case); the real dump holds no such pair
        let d = parse_dump(
            r#"{"types": {"Foo": {"parent": "Form", "globalFunctions": [
                {"name": "Bar", "isLatent": false, "arguments": [], "returnType": {"rawType": "None"}},
                {"name": "bar", "isLatent": false, "arguments": [], "returnType": {"rawType": "None"}}
            ], "memberFunctions": []}}}"#,
        )
        .unwrap_or_else(|e| panic!("{e}"));
        assert_eq!(generate(&d, &[]).err(), Some(vec![Refusal::Collides("bar")]));
        assert!(generate(&dump(), &[]).is_ok());
    }

    #[test]
    fn a_row_past_a_relays_arguments_is_never_relayed() {
        // TESModPlatform.AddItemEx takes twelve: relayed as itself it would
        // carry none of them (relay_args' EVERY_ARG holds eleven)
        let g = generated();
        let r = g
            .rows
            .iter()
            .find(|r| r.native.cls == "TESModPlatform" && r.native.name == "AddItemEx")
            .unwrap_or_else(|| panic!("AddItemEx"));
        assert_eq!((r.cells.subject, r.cells.params.len()), (Subject::Arg0, 12));
        assert_eq!(r.cells.relay, Relay::Never);
        for row in &g.rows {
            if row.cells.relay != Relay::Never {
                assert!(row.cells.params.len() <= natives::MAX_RELAYED_ARGS, "{}.{}", row.cls, row.func);
            }
        }
        for row in natives::TABLE {
            if row.relay != Relay::Never {
                assert_eq!(row.relay_args().len(), match row.relay {
                    Relay::Same => row.params.len(),
                    Relay::Twin { args, .. } => args.len(),
                    Relay::Never => 0,
                }, "{}.{}", row.cls, row.func);
            }
        }
    }

    #[test]
    fn the_stopgaps_name_their_rule_and_the_tsv_holds_every_native() {
        let g = generated();
        let stopgaps: Vec<&str> = OVERLAY
            .iter()
            .filter(|e| matches!(e.class, Class::Stopgap { .. }))
            .map(|e| e.native)
            .collect();
        assert!(
            stopgaps.contains(&"Faction.SetCrimeGold")
                && stopgaps.contains(&"Weather.ReleaseOverride"),
            "{stopgaps:?}"
        );
        // the player's own member natives take the acting seat's skip
        let row = |n: &str| {
            g.rows
                .iter()
                .find(|r| format!("{}.{}", r.native.cls, r.native.name).eq_ignore_ascii_case(n))
                .unwrap_or_else(|| panic!("{n}"))
        };
        assert_eq!(row("Quest.SetActive").cells.scoped, Scoped::ActingSeatAlone);
        assert_eq!(row("Quest.SetActive").derived.cells.scoped, Scoped::Runs);
        // the weather runs where its script runs until step 3's record
        assert_eq!(row("Weather.ReleaseOverride").cells.scoped, Scoped::Runs);
        let tsv = tsv(&g);
        assert_eq!(tsv.lines().count(), 1687);
        assert_eq!(tsv.lines().next(), Some(TSV_HEADER));
        assert!(tsv
            .lines()
            .all(|l| l.split('\t').count() == TSV_HEADER.split('\t').count()));
        assert!(!tsv.contains('\u{2014}'));
    }
}
