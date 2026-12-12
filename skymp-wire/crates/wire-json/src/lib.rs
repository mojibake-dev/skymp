//! SkyMP's JSON form at the in-process edge (ADR-019). On the wire a message
//! is postcard; in-process, the C++ core (MessageSerializer's JSON path,
//! simdjson in, nlohmann out) and skymp5-client (JSON.parse, JSON.stringify)
//! speak the JSON that SkyMP's JsonOutputArchive writes. This crate is the
//! only translation between the two, so nothing but Rust ever reads a byte a
//! peer sent:
//!
//! - [`render`]: a decoded, validated message to JSON text. Absent optionals
//!   are omitted (JsonOutputArchive writes no key, not null), `"t"` is the
//!   MsgType, keys come out sorted, as nlohmann's do.
//! - [`recognize`]: JSON text from the C++ core or the client to a typed
//!   message, choosing the type by `"t"`. Unknown keys are ignored and a
//!   required key missing is an error, as SimdJsonInputArchive does; a null
//!   optional reads as absent (the C++ reader would throw, and the old
//!   fakeclient sends one). Every capacity applies.
//!
//! Only the SkyMP family has a JSON form; the M0 variants are refused.

use serde_json::Value;
use wire_schema::Message;

/// Longest JSON text accepted or produced. The longest postcard message is
/// `Message::MAX_ENCODED_LEN`; JSON spells numbers and keys out, so the text
/// may run a few times longer.
pub const MAX_JSON_LEN: usize = 4 * Message::MAX_ENCODED_LEN;

/// Why a JSON text could not be recognized or a message rendered. The names
/// are stable and greppable in lab logs.
#[derive(Debug, Clone, thiserror::Error, PartialEq, Eq)]
pub enum JsonError {
    /// Longer than [`MAX_JSON_LEN`]; refused before parsing.
    #[error("E_JSON_TOO_LONG: {len} > {max}")]
    TooLong {
        /// Length received.
        len: usize,
        /// [`MAX_JSON_LEN`].
        max: usize,
    },
    /// Not JSON, or not UTF-8.
    #[error("E_JSON_SYNTAX: {0}")]
    Syntax(String),
    /// Not an object with an integer `"t"`.
    #[error("E_JSON_NO_TYPE")]
    NoType,
    /// A `"t"` that names no SkyMP message.
    #[error("E_JSON_UNKNOWN_TYPE: {0}")]
    UnknownType(u64),
    /// The fields do not fit the message: a key missing, a wrong type, a
    /// capacity exceeded.
    #[error("E_JSON_SHAPE: {0}")]
    Shape(String),
    /// An M0 message, which has no SkyMP JSON form.
    #[error("E_JSON_NO_FORM: {0}")]
    NoForm(&'static str),
    /// A NaN or an infinity, which JSON cannot spell.
    #[error("E_JSON_NONFINITE")]
    NonFinite,
}

/// The SkyMP family, MsgType and variant, once, for both directions.
macro_rules! skymp_family {
    ($m:ident) => {
        $m! {
            1 CustomPacket, 2 UpdateMovement, 3 UpdateAnimation, 4 UpdateAppearance,
            5 UpdateEquipment, 6 Activate, 7 UpdateProperty, 8 PutItem, 9 TakeItem,
            10 FinishSpSnippet, 11 OnEquip, 12 ConsoleCommand, 13 CraftItem, 14 Host,
            15 CustomEvent, 16 ChangeValues, 17 OnHit, 18 DeathStateContainer,
            19 DropItem, 20 Teleport, 21 OpenContainer, 22 PlayerBowShot, 23 SpellCast,
            24 UpdateAnimVariables, 25 DestroyActor, 26 HostStart, 27 HostStop,
            28 SetInventory, 29 SetRaceMenuOpen, 30 SpSnippet, 31 Teleport2,
            32 UpdateGamemodeData, 33 CreateActor, 34 SetGameTime, 35 RestIntent,
            36 MapMarkerDiscovered, 37 IngredientEffectsKnown, 38 Favorites,
            39 RaceMenuPreset, 40 ActorValues, 41 ConsoleOutput, 42 ArrowShot,
            43 MagicEffects, 44 UpdateAction, 45 PlayerGlobals, 46 ActorJump,
            47 CellLoaded, 48 HostGrant, 49 HostRelease, 50 ActorSightings,
            51 ActorFate, 52 ActorDeath, 53 HostedActorState, 54 ActorSpeech, 55 DamageCause, 56 ActorClaim, 57 QuestStage,
            58 PropTransform, 59 PropClaim, 60 PropOwner, 61 PlacedRequest, 62 PlacedReport, 63 SkillUse, 64 LockReport, 65 LockPrompt, 66 SetWeather, 67 PerkPick, 68 PerkState, 70 RelayedActivation, 71 ObjectAnimation,
            72 ChangeForm, 73 ChangeFormAck, 74 ChangeFormApply, 75 ScriptCall,
            76 ScriptState, 77 ScriptStateApply, 78 DestructionStage, 79 AliasFill,
            80 WorldGlobal, 81 ScriptVariables, 82 OwnHeadParts, 83 Summon,
            84 CraftReport, 85 PushActor, 86 Arrest, 87 CrimeGold, 88 JailTerm, 90 JailEscape
        }
    };
}

/// The JSON value of a SkyMP message, absent optionals already removed.
pub fn render_value(msg: &Message) -> Result<Value, JsonError> {
    if !wire_schema::finite::all_finite(msg) {
        return Err(JsonError::NonFinite);
    }
    macro_rules! arms {
        ($($t:literal $name:ident),*) => {
            match msg {
                $(Message::$name(m) => serde_json::to_value(m),)*
                other => return Err(JsonError::NoForm(other.name())),
            }
        };
    }
    let mut v = skymp_family!(arms).map_err(|e| JsonError::Shape(e.to_string()))?;
    strip_absent(&mut v);
    Ok(v)
}

/// The JSON text of a SkyMP message.
pub fn render(msg: &Message) -> Result<String, JsonError> {
    let text = serde_json::to_string(&render_value(msg)?)
        .map_err(|e| JsonError::Shape(e.to_string()))?;
    if text.len() > MAX_JSON_LEN {
        return Err(JsonError::TooLong {
            len: text.len(),
            max: MAX_JSON_LEN,
        });
    }
    Ok(text)
}

/// Remove null object members, recursively. JsonOutputArchive writes no key
/// for an absent optional, and no member it writes is otherwise null; array
/// elements stay (an absent SpSnippet argument is a null element there too).
fn strip_absent(v: &mut Value) {
    match v {
        Value::Object(map) => {
            map.retain(|_, x| !x.is_null());
            for x in map.values_mut() {
                strip_absent(x);
            }
        }
        Value::Array(items) => {
            for x in items.iter_mut() {
                strip_absent(x);
            }
        }
        _ => {}
    }
}

/// A SkyMP message from JSON text.
pub fn recognize(text: &str) -> Result<Message, JsonError> {
    if text.len() > MAX_JSON_LEN {
        return Err(JsonError::TooLong {
            len: text.len(),
            max: MAX_JSON_LEN,
        });
    }
    let value: Value =
        serde_json::from_str(text).map_err(|e| JsonError::Syntax(e.to_string()))?;
    recognize_value(value)
}

/// A SkyMP message from JSON bytes, which must be UTF-8.
pub fn recognize_bytes(bytes: &[u8]) -> Result<Message, JsonError> {
    let text = std::str::from_utf8(bytes).map_err(|e| JsonError::Syntax(e.to_string()))?;
    recognize(text)
}

/// A SkyMP message from a parsed JSON value.
pub fn recognize_value(value: Value) -> Result<Message, JsonError> {
    let t = value
        .as_object()
        .and_then(|o| o.get("t"))
        .and_then(Value::as_u64)
        .ok_or(JsonError::NoType)?;
    macro_rules! arms {
        ($($t:literal $name:ident),*) => {
            match t {
                $($t => serde_json::from_value(value).map(Message::$name),)*
                other => return Err(JsonError::UnknownType(other)),
            }
        };
    }
    skymp_family!(arms).map_err(|e| JsonError::Shape(e.to_string()))
}

#[cfg(test)]
#[allow(clippy::panic, clippy::indexing_slicing)] // serde_json Value indexing returns Null, it never panics
mod tests {
    use super::*;
    use wire_schema::skymp;

    fn movement() -> Message {
        Message::UpdateMovement(skymp::UpdateMovement {
            t: skymp::MsgT,
            idx: 7,
            data: skymp::MovementData {
                world_or_cell: 0x3c,
                pos: [133857.0, -61130.0, 14662.0],
                rot: [0.0, 0.0, 72.0],
                direction: 0.0,
                health_percentage: 1.0,
                speed: 0.0,
                run_mode: "Standing".try_into().unwrap_or_default(),
                is_in_jump_state: false,
                is_sneaking: false,
                is_blocking: false,
                is_weap_drawn: false,
                is_dead: false,
                look_at: None,
                turn_rate: None,
                collisions_disabled: None,
            },
        })
    }

    #[test]
    fn movement_renders_as_skymp_writes_it() {
        let text = render(&movement()).unwrap_or_default();
        let v: Value = serde_json::from_str(&text).unwrap_or(Value::Null);
        assert_eq!(v["t"], 2);
        assert_eq!(v["idx"], 7);
        assert_eq!(v["data"]["runMode"], "Standing");
        assert_eq!(v["data"]["worldOrCell"], 0x3c);
        assert_eq!(v["data"]["pos"][1], -61130.0);
        assert!(v["data"].get("lookAt").is_none(), "an absent optional is no key: {text}");
        assert!(!text.contains("null"), "{text}");
    }

    #[test]
    fn round_trip_through_json() {
        let m = movement();
        assert_eq!(recognize(&render(&m).unwrap_or_default()), Ok(m));
    }

    #[test]
    fn the_nested_t_quirks_render() {
        let m = Message::Activate(skymp::Activate {
            t: skymp::MsgT,
            data: skymp::ActivateData {
                t: skymp::MsgT,
                caster: 0x14,
                target: 0xff00_0001,
                is_second_activation: false,
                entry: None,
                merchant: None,
                contents: None,
            },
        });
        let v = render_value(&m).unwrap_or(Value::Null);
        assert_eq!(v["t"], 6);
        assert_eq!(v["data"]["t"], 6);
        // an absent entry, an absent merchant and absent contents are no key
        assert!(v["data"].get("entry").is_none());
        assert!(v["data"].get("merchant").is_none());
        assert!(v["data"].get("contents").is_none());
        let d = Message::DeathStateContainer(skymp::DeathStateContainer {
            t: skymp::MsgT,
            t_teleport: Some(skymp::Teleport::default()),
            t_change_values: None,
            t_is_dead: None,
        });
        let v = render_value(&d).unwrap_or(Value::Null);
        assert_eq!(v["t"], 18);
        assert_eq!(v["tTeleport"]["t"], 20);
        assert!(v.get("tChangeValues").is_none());
    }

    #[test]
    fn what_the_old_fakeclient_sends_is_recognized() {
        // fakeclient/main.cpp: the login, an AddItem, a FinishSpSnippet with a null result
        let login = r#"{"t":1,"contentJsonDump":"{\"customPacketType\":\"loginWithSkympIo\",\"gameData\":{\"profileId\":1}}"}"#;
        assert!(matches!(recognize(login), Ok(Message::CustomPacket(_))));
        let add = r#"{"t":12,"data":{"commandName":"AddItem","args":[20,77495,1]}}"#;
        match recognize(add) {
            Ok(Message::ConsoleCommand(c)) => {
                assert_eq!(c.data.command_name.as_str(), "AddItem");
                assert_eq!(c.data.args.first(), Some(&skymp::ConsoleArg::Int(20)));
            }
            other => panic!("{other:?}"),
        }
        let fin = r#"{"t":10,"returnValue":null,"snippetIdx":3}"#;
        assert!(matches!(recognize(fin), Ok(Message::FinishSpSnippet(f)) if f.return_value.is_none() && f.snippet_idx == 3));
        let mv = r#"{"t":2,"idx":1,"data":{"worldOrCell":60,"pos":[1,2,3],"rot":[0,0,0],"direction":0.0,"healthPercentage":1.0,"speed":0.0,"runMode":"Walking","isInJumpState":false,"isSneaking":false,"isBlocking":false,"isWeapDrawn":false,"isDead":false}}"#;
        assert!(matches!(recognize(mv), Ok(Message::UpdateMovement(m)) if m.data.look_at.is_none() && m.data.pos == [1.0, 2.0, 3.0]));
    }

    #[test]
    fn untagged_variants_resolve_in_alternative_order() {
        let s = r#"{"t":30,"class":"Debug","function":"Notification","arguments":[true,1.5,7,"hi",{"formId":20,"type":"Actor"},null],"selfId":0,"snippetIdx":4}"#;
        let m = recognize(s);
        match &m {
            Ok(Message::SpSnippet(sp)) => {
                let a = sp.arguments.as_slice();
                assert_eq!(a.first(), Some(&Some(skymp::SnippetArg::Bool(true))));
                assert_eq!(a.get(1), Some(&Some(skymp::SnippetArg::Number(1.5))));
                assert_eq!(a.get(2), Some(&Some(skymp::SnippetArg::Number(7.0))));
                assert!(matches!(a.get(3), Some(Some(skymp::SnippetArg::String(s))) if s.as_str() == "hi"));
                assert!(matches!(a.get(4), Some(Some(skymp::SnippetArg::Object(o))) if o.form_id == 20 && o.kind.as_str() == "Actor"));
                assert_eq!(a.get(5), Some(&None));
            }
            other => panic!("{other:?}"),
        }
        // the null element survives rendering: only object members are stripped
        let text = m.as_ref().map(render).ok().and_then(Result::ok).unwrap_or_default();
        assert!(text.contains(",null]"), "{text}");
    }

    #[test]
    fn errors_have_their_codes() {
        assert_eq!(recognize("[1]"), Err(JsonError::NoType));
        assert_eq!(recognize(r#"{"t":"2"}"#), Err(JsonError::NoType));
        assert_eq!(recognize(r#"{"t":99}"#), Err(JsonError::UnknownType(99)));
        assert!(matches!(recognize("{"), Err(JsonError::Syntax(_))));
        assert!(matches!(recognize(r#"{"t":25}"#), Err(JsonError::Shape(_))), "idx is required");
        let long_mode = "x".repeat(wire_schema::cap::RUN_MODE + 1);
        let over = format!(r#"{{"t":2,"idx":1,"data":{{"worldOrCell":60,"pos":[1,2,3],"rot":[0,0,0],"direction":0,"healthPercentage":1,"speed":0,"runMode":"{long_mode}","isInJumpState":false,"isSneaking":false,"isBlocking":false,"isWeapDrawn":false,"isDead":false}}}}"#);
        assert!(matches!(recognize(&over), Err(JsonError::Shape(_))), "capacity");
        assert_eq!(render(&Message::Refuse { reason: 1 }), Err(JsonError::NoForm("Refuse")));
        let mut m = movement();
        if let Message::UpdateMovement(u) = &mut m {
            u.data.speed = f32::NAN;
        }
        assert_eq!(render(&m), Err(JsonError::NonFinite));
    }

    #[test]
    fn doubles_round_trip_exactly() {
        // fuzz/validate found it: serde_json's default float parser is not
        // correctly rounded, and this argument came back one digit off; the
        // workspace turns on serde_json's float_roundtrip, which is
        for x in [1.928_591_755_796_954_1e-168, 3.046_446_040_377_607_6e299, 0.1, -0.0, 5e-324, f64::MAX] {
            let m = Message::SpSnippet(skymp::SpSnippet {
                arguments: [Some(skymp::SnippetArg::Number(x))].to_vec().try_into().unwrap_or_default(),
                ..Default::default()
            });
            let text = render(&m).unwrap_or_default();
            assert_eq!(recognize(&text), Ok(m), "{text}");
        }
    }

    fn fixtures_dir() -> std::path::PathBuf {
        std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("fixtures")
    }

    /// The shared JSON contract: every fixture recognizes and renders back
    /// to the same JSON. The C++ core's unit test (unit/WireJsonContractTest)
    /// reads the same files through ReadJson and WriteJson and must do the
    /// same, so the two sides agree on every message's shape.
    /// slice 3: an equipment entry's count is
    /// u32 on the wire, so the -1 an ExtraCount delta once produced
    /// is refused at the shape and never carried; a worn
    /// entry of one is the shape a host sends for an actor it simulates.
    #[test]
    fn an_equipment_count_below_one_is_no_shape() {
        let refused = r#"{"t":5,"idx":3,"data":{"numChanges":1,"inv":{"entries":[{"baseId":77495,"count":-1}]}}}"#;
        assert!(matches!(recognize(refused), Err(JsonError::Shape(_))));
        let worn = r#"{"t":5,"idx":3,"data":{"numChanges":1,"inv":{"entries":[{"baseId":77495,"count":1,"worn":true}]}}}"#;
        assert!(recognize(worn).is_ok());
    }

    #[test]
    fn fixtures_round_trip() {
        let mut n = 0;
        let mut types = std::collections::BTreeSet::new();
        for entry in std::fs::read_dir(fixtures_dir()).into_iter().flatten().flatten() {
            let path = entry.path();
            if path.extension().and_then(|e| e.to_str()) != Some("json") {
                continue;
            }
            let text = std::fs::read_to_string(&path).unwrap_or_default();
            let m = recognize(&text).unwrap_or_else(|e| panic!("{}: {e}", path.display()));
            types.insert(m.msg_type());
            let again: Value = serde_json::from_str(&render(&m).unwrap_or_default()).unwrap_or(Value::Null);
            let want: Value = serde_json::from_str(&text).unwrap_or(Value::Null);
            assert_eq!(again, want, "{}", path.display());
            n += 1;
        }
        // every MsgType the schema names (WordWall's 69 retired at 87,
        // ScriptStateOverride's 89 at 93)
        let named = (1..=u8::MAX).filter(|t| wire_schema::name_of_msg_type(*t).is_some()).count();
        assert_eq!(named, 88);
        assert!(n >= named, "{n} fixtures");
        assert_eq!(types.len(), named, "every SkyMP type has fixtures");
    }

    /// Writes the fixtures: two per SkyMP type, from arbitrary values with
    /// fixed seeds, finite floats only. Run by hand when the schema grows:
    /// `cargo test -p wire-json -- --ignored write_fixtures`.
    #[test]
    #[ignore]
    #[allow(clippy::arithmetic_side_effects, clippy::as_conversions)]
    fn write_fixtures() {
        use arbitrary::{Arbitrary, Unstructured};
        let dir = fixtures_dir();
        std::fs::create_dir_all(&dir).unwrap_or_default();
        macro_rules! each {
            ($($t:literal $name:ident),*) => {
                $(
                    let mut written = 0;
                    let mut seed: u64 = $t;
                    while written < 2 {
                        seed = seed.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
                        let bytes: Vec<u8> = (0..4096u64).map(|i| ((seed.wrapping_add(i).wrapping_mul(0x9E3779B97F4A7C15)) >> 56) as u8).collect();
                        let mut u = Unstructured::new(&bytes);
                        let Ok(v) = skymp::$name::arbitrary(&mut u) else { continue };
                        let m = Message::$name(v);
                        let Ok(text) = render(&m) else { continue }; // non-finite: try another seed
                        let pretty = serde_json::to_string_pretty(&serde_json::from_str::<Value>(&text).unwrap_or(Value::Null)).unwrap_or_default();
                        std::fs::write(dir.join(format!("{:02}-{}-{}.json", $t, stringify!($name), written)), pretty + "\n").unwrap_or_default();
                        written += 1;
                    }
                )*
            };
        }
        skymp_family!(each);
    }

    /// ADR-065: the ChangeForm fixtures
    /// are the contract's refusals as well as its shapes. 0 and 1 are
    /// records the validator takes (an ACHR with one remap row, the lab's
    /// own REFR record); 2 to 6 each break one rule and name its code, so
    /// the C++ contract test reads the refused shapes too and the client's
    /// agent can replay them against its own encoder.
    #[test]
    fn change_form_fixtures_validate_as_named() {
        use wire_validate::{validate_server, Reject};
        let verdicts: [(&str, Result<(), Reject>); 7] = [
            ("72-ChangeForm-0.json", Ok(())),
            ("72-ChangeForm-1.json", Ok(())),
            ("72-ChangeForm-2.json", Err(Reject::ChangeFormRange)),
            ("72-ChangeForm-3.json", Err(Reject::ChangeFormHeader)),
            ("72-ChangeForm-4.json", Err(Reject::ChangeFormHash)),
            ("72-ChangeForm-5.json", Err(Reject::ChangeFormRemap)),
            ("72-ChangeForm-6.json", Err(Reject::ChangeFormSize)),
        ];
        for (name, want) in verdicts {
            let text = std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
            let m = recognize(&text).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), want, "{name}");
        }
        for name in ["73-ChangeFormAck-0.json", "73-ChangeFormAck-1.json", "74-ChangeFormApply-0.json", "74-ChangeFormApply-1.json"] {
            let text = std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
            let m = recognize(&text).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), Ok(()), "{name}");
        }
    }

    /// A cleared term: the server's own end of a player's jail term, told to
    /// that player's game. 88-JailTerm-0 and -1 are standing terms (-1
    /// served); 88-JailTerm-2 clears with no term on the record (faction 0)
    /// and -3 clears Whiterun's (CrimeFactionWhiterun 0x267ea). All four
    /// validate; a term with no `cleared` key, an older sender's, is no
    /// clear.
    #[test]
    fn jail_term_fixtures_validate_as_named() {
        use wire_validate::{validate_server, Reject};
        let named: [(&str, bool); 4] = [
            ("88-JailTerm-0.json", false),
            ("88-JailTerm-1.json", false),
            ("88-JailTerm-2.json", true),
            ("88-JailTerm-3.json", true),
        ];
        for (name, cleared) in named {
            let text = std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
            let m = recognize(&text).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), Ok(()), "{name}");
            let back: Value = serde_json::from_str(&render(&m).unwrap_or_default()).unwrap_or(Value::Null);
            assert_eq!(back.get("cleared"), Some(&Value::Bool(cleared)), "{name}");
        }
        let older = r#"{"t":88,"faction":157674,"releaseAt":2.625,"served":false}"#;
        let m = recognize(older).unwrap_or_else(|e| panic!("{e}"));
        let back: Value = serde_json::from_str(&render(&m).unwrap_or_default()).unwrap_or(Value::Null);
        assert_eq!(back.get("cleared"), Some(&Value::Bool(false)));
        // a standing term still names its faction
        let no_faction = r#"{"t":88,"faction":0,"releaseAt":2.625,"served":false,"cleared":false}"#;
        let m = recognize(no_faction).unwrap_or_else(|e| panic!("{e}"));
        assert_eq!(validate_server(&m), Err(Reject::Range));
    }

    /// ADR-049: 51-ActorFate-2 is a placed leveled item's fate, the actor's
    /// entry in shape: Dustman's Cairn's helmet 0x5b27d (DummyHelmet, XLIB
    /// LItemArmorHelmetAny) rolled a HideHelmet 0x13913 at the loader's
    /// level 1, with no worn items and no inventory rows, which render as
    /// empty arrays. 0 and 1 are generated.
    #[test]
    fn a_placed_leveled_items_fate_fixture_is_an_entry_with_no_worn_and_no_rows() {
        use wire_validate::validate_server;
        let text = std::fs::read_to_string(fixtures_dir().join("51-ActorFate-2.json")).unwrap_or_default();
        let m = recognize(&text).unwrap_or_else(|e| panic!("51-ActorFate-2.json: {e}"));
        assert_eq!(validate_server(&m), Ok(()));
        let entries: Vec<(u32, u32, u16, usize, usize)> = if let Message::ActorFate(f) = &m { f.fates.iter().map(|e| (e.refr_id, e.base_id, e.level, e.worn.len(), e.inv.len())).collect() } else { Vec::new() };
        assert_eq!(entries, vec![(0x5b27d, 0x13913, 1, 0, 0)]);
        let rendered = render(&m).unwrap_or_default();
        assert!(rendered.contains("\"worn\":[]") && rendered.contains("\"inv\":[]"), "{rendered}");
    }

    /// ADR-068 (the one seam): the ScriptCall fixtures are the
    /// contract's shapes and its refusals, as the ChangeForm ones are. 0 is
    /// the puzzle pillar's turn on Bleak Falls Temple's 0xaa8cb (a method
    /// native, latent, two strings, of
    /// defaultPuzzlePillarScript), 1 a static native on a world object (the
    /// subject first among the arguments and named again as `selfId`); 2
    /// names a player's actor as an object argument (since ADR-068
    /// rung 5 a scoped call's figure, which the edge passes and the server's
    /// rule takes for a connected player alone, wire-rules natives::figures);
    /// 3 names a subject at 0xff000000 and up, since SCHEMA_VERSION 55 the
    /// sender's own created reference by its local id (the spell channel,
    /// the server's rule's to map or refuse), and 4 an object argument past
    /// 32 bits, refused by the shape. 5 (SCHEMA_VERSION 44, a leveled
    /// roll's landings) is MS01's stage 39 reward on the seat's own player,
    /// LvlQuestReward02Medium 0xc0405 x1, with the roll its AddItemFunctor
    /// landed, Gold001 0xf x400; the
    /// other six carry no `landed` and render none. 6 (ADR-073 step
    /// 4's S6) is Riverwood's rumor's AddToMap(true) on the
    /// Shrine of Azura's marker 0x92496 from its topic info's fragment,
    /// TIF__00024528.Fragment_0 (Skyrim.esm INFO 0x24528's VMAD), the quest
    /// marker record's report: the shape alone at the
    /// edge, its cause and its marker judged by wire-rules natives. The
    /// SpSnippet fixture 2 is the pillar's relay with the subject's
    /// sequence; 0 and 1, the snippets without one, render no `seq`, nor
    /// does 3, the server's AddToMap(true) on that marker, the quest
    /// marker's live relay and its login serve. 7 and 8 (SCHEMA_VERSION 55,
    /// ADR-073 decision 13, the spell channel) are Raise Wall's
    /// WB_FabricateWall_Script.OnEffectStart as a seat's engine ran it:
    /// the PlaceAtMe of the wall 0x1a098529 on
    /// the player, its result the caster's 0xff0008fa (`placed`), and the
    /// wall's shader 0x1a0735e7 played on that reference, marked as the
    /// sender's created one (`localArgs` bit 0). 9 (SCHEMA_VERSION 68, the
    /// forward) is a guest's dialogue fragment's
    /// unlock of Whiterun's gate, Skyrim.esm 0x1b1f1, which the host's game
    /// owns: Lock(false, false) as the guest's engine skipped it, sent on to
    /// the gate's owner (`forward`); the fragment's script is unread, so
    /// `caller` and `handler` are empty. 10 to 12 (SCHEMA_VERSION 68, the one
    /// script channel): the host's word wall script asking whether the guest
    /// (actor 0xff000001) sees the wall's look marker 0x709d4 (a question: 0x14
    /// with `acting`, its cause the guest's relayed entry of the wall's
    /// trigger 0x709d2), the guest's game's answer about its own player, and
    /// the gate's unlock with its cause, stage 10 of the gate quest 0xd1984,
    /// and the guest as its acting player.
    #[test]
    fn script_call_fixtures_validate_as_named() {
        use wire_validate::{validate_server, Reject};
        let verdicts: [(&str, Result<(), Reject>); 13] = [
            ("75-ScriptCall-0.json", Ok(())),
            ("75-ScriptCall-1.json", Ok(())),
            ("75-ScriptCall-2.json", Ok(())),
            ("75-ScriptCall-3.json", Ok(())),
            ("75-ScriptCall-4.json", Err(Reject::Range)),
            ("75-ScriptCall-5.json", Ok(())),
            ("75-ScriptCall-6.json", Ok(())),
            ("75-ScriptCall-7.json", Ok(())),
            ("75-ScriptCall-8.json", Ok(())),
            ("75-ScriptCall-9.json", Ok(())),
            ("75-ScriptCall-10.json", Ok(())),
            ("75-ScriptCall-11.json", Ok(())),
            ("75-ScriptCall-12.json", Ok(())),
        ];
        for (name, want) in verdicts {
            let text = std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
            let m = recognize(&text).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert!(matches!(m, Message::ScriptCall(_)), "{name}");
            assert_eq!(validate_server(&m), want, "{name}");
            let landed = name == "75-ScriptCall-5.json";
            assert_eq!(render(&m).unwrap_or_default().contains("\"landed\""), landed, "{name}: `landed` renders only when carried");
        }
        let text = std::fs::read_to_string(fixtures_dir().join("75-ScriptCall-5.json")).unwrap_or_default();
        match recognize(&text) {
            Ok(Message::ScriptCall(c)) => {
                let landed: Vec<(u32, i32)> = c.landed.iter().flat_map(|l| l.iter()).map(|d| (d.item.0, d.count)).collect();
                assert_eq!((c.self_id, landed), (0x14, vec![(0xf, 400)]));
            }
            other => panic!("{other:?}"),
        }
        // a 256th landing is no shape (the bound at decode)
        let over = text.replacen("\"landed\": [", &format!("\"landed\": [{}", "{\"item\": 15, \"count\": 1}, ".repeat(255)), 1);
        assert!(matches!(recognize(&over), Err(JsonError::Shape(_))), "256 landings");
        let text = std::fs::read_to_string(fixtures_dir().join("30-SpSnippet-2.json")).unwrap_or_default();
        match recognize(&text) {
            Ok(Message::SpSnippet(s)) => assert_eq!(s.seq, Some(1)),
            other => panic!("{other:?}"),
        }
        // S6's quest marker: the report names the marker by its load-order
        // id and its cause's script by name, one Bool its travel flag
        let text = std::fs::read_to_string(fixtures_dir().join("75-ScriptCall-6.json")).unwrap_or_default();
        match recognize(&text) {
            Ok(Message::ScriptCall(c)) => {
                assert_eq!((c.self_id, c.cls.as_str(), c.func.as_str(), c.caller.as_str(), c.handler.as_str()), (0x92496, "ObjectReference", "AddToMap", "TIF__00024528", "Fragment_0"));
                assert_eq!(c.args.len(), 1);
            }
            other => panic!("{other:?}"),
        }
        for name in ["30-SpSnippet-0.json", "30-SpSnippet-1.json", "30-SpSnippet-3.json"] {
            let text = std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
            let m = recognize(&text).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert!(matches!(&m, Message::SpSnippet(s) if s.seq.is_none()), "{name}");
            assert!(!render(&m).unwrap_or_default().contains("\"seq\""), "{name}: an absent sequence is no key");
        }
    }

    /// ADR-071 decision 6 (physics rung 2, SCHEMA_VERSION 46): the
    /// prop fixtures in the v2 shapes. 58-0 and 58-1 are v1's two samples
    /// (Riverwood's basket 0x54a44 awake, a drop 0xff000004 at rest) with an
    /// epoch, a sequence, the owner's clock and the velocities; 58-2 a held
    /// sample; 58-3 the server's record answer to a refused sample (sequence
    /// 0, the owner's clock 0, at rest, no velocity), which a client may never
    /// send; 58-4 a sample with two body poses (rung 4's and rung 5's shape,
    /// exercised now so no later rung adds one). 59-0 and 59-1 are v1's claims
    /// as one-element lists; 59-2 an impact of the Riverwood Trader's six
    /// cabbages 0x1c0c6 to 0x1c0cb by one impulse.
    #[test]
    fn prop_fixtures_validate_as_named() {
        use wire_validate::{validate, validate_server, ClientGuard, Reject};
        let verdicts: [(&str, Result<(), Reject>); 8] = [
            ("58-PropTransform-0.json", Ok(())),
            ("58-PropTransform-1.json", Ok(())),
            ("58-PropTransform-2.json", Ok(())),
            ("58-PropTransform-3.json", Err(Reject::Range)),
            ("58-PropTransform-4.json", Ok(())),
            ("59-PropClaim-0.json", Ok(())),
            ("59-PropClaim-1.json", Ok(())),
            ("59-PropClaim-2.json", Ok(())),
        ];
        for (name, from_a_client) in verdicts {
            let text = std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
            let m = recognize(&text).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), Ok(()), "{name}");
            assert_eq!(validate(&m, &mut ClientGuard::default(), 0), from_a_client, "{name}");
        }
        let text = std::fs::read_to_string(fixtures_dir().join("58-PropTransform-4.json")).unwrap_or_default();
        match recognize(&text) {
            Ok(Message::PropTransform(t)) => assert_eq!((t.seq, t.held, t.bones.len()), (2, true, 2)),
            other => panic!("{other:?}"),
        }
        let text = std::fs::read_to_string(fixtures_dir().join("59-PropClaim-2.json")).unwrap_or_default();
        match recognize(&text) {
            Ok(Message::PropClaim(c)) => assert_eq!((c.refrs.to_vec(), c.touch), ((0x1c0c6..=0x1c0cb).collect::<Vec<u32>>(), 3)),
            other => panic!("{other:?}"),
        }
        // a v1 sample (no epoch, sequence, clock, velocities, hold or bones)
        // and a v1 claim (one refr) are no shape now
        assert!(recognize("{\"t\": 58, \"refr\": 346692, \"pos\": [0.0, 0.0, 0.0], \"rot\": [0.0, 0.0, 0.0], \"asleep\": false}").is_err());
        assert!(recognize("{\"t\": 59, \"refr\": 346692, \"touch\": 0}").is_err());
    }

    /// ADR-068's DestructionStage row: one fixture each way.
    /// 0 is a seat's report, Bleak Falls Temple's oil lamp 0x9b0fb at its
    /// first stage (the census's TrapFallingOilLampColLayer, its first shot's
    /// DamageObject); 1 the server's record served behind a create word,
    /// Embershard Mine's tripwire 0xb6d3f spent (SetDestroyed true after its
    /// firing). Named by MsgType,
    /// 78, as every fixture is.
    #[test]
    fn destruction_stage_fixtures_validate_as_named() {
        // 78-0 and 78-1 (a seat's report, a served destruction) with
        // rung 4's sequence of 0, then the ref state's: 78-2 the server's
        // served word for Bleak Falls Temple's cobweb 0x1fc43, disabled at
        // the object's sequence 3, and 78-3 a seat's report carrying the
        // server's words: shapes either side may hold, the ref state's words
        // refused from a client at the edge
        use wire_validate::{validate, validate_server, ClientGuard, Reject};
        type Want = (&'static str, u32, u8, bool, bool, Option<bool>, Option<bool>, u32, Result<(), Reject>);
        let wants: [Want; 4] = [
            ("78-DestructionStage-0.json", 0x9b0fb, 1, false, false, None, None, 0, Ok(())),
            ("78-DestructionStage-1.json", 0xb6d3f, 0, true, true, None, None, 0, Ok(())),
            ("78-DestructionStage-2.json", 0x1fc43, 0, false, true, Some(true), None, 3, Err(Reject::Range)),
            ("78-DestructionStage-3.json", 0x1fc43, 0, false, false, Some(true), Some(false), 1, Err(Reject::Range)),
        ];
        for (name, refr, stage, destroyed, served, disabled, deleted, seq, from_client) in wants {
            let text = std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
            match recognize(&text) {
                Ok(m @ Message::DestructionStage(_)) => {
                    assert_eq!(validate_server(&m), Ok(()), "{name}");
                    assert_eq!(validate(&m, &mut ClientGuard::default(), 0), from_client, "{name}");
                    if let Message::DestructionStage(d) = m {
                        assert_eq!((d.refr, d.stage, d.destroyed, d.served, d.disabled, d.deleted, d.seq), (refr, stage, destroyed, served, disabled, deleted, seq), "{name}");
                    }
                }
                other => panic!("{name}: {other:?}"),
            }
        }
    }

    /// ADR-068 rung 4: the AliasFill and WorldGlobal fixtures, shapes
    /// and refusals. 79-0 a relay of MS13 0x39645's ArvelWeb alias 10, forced
    /// to the web 0x1fc43 (Skyrim.esm); 79-1 its alias
    /// 3 served cleared; 79-2 a fill naming a server form, refused. 80-0 the
    /// streamer's report at epoch 2 of DA04MinLevel 0xe316c (a Skyrim.esm
    /// GLOB), 80-1 the stream word at epoch 3 with its empty
    /// entries, 80-2 a global named twice, refused (JSON cannot spell the
    /// NaN the plan named; the unit tests carry it).
    #[test]
    fn alias_fill_and_world_global_fixtures_validate_as_named() {
        use wire_validate::{validate, validate_server, ClientGuard, Reject};
        type Verdict = (&'static str, Result<(), Reject>, Result<(), Reject>);
        let verdicts: [Verdict; 6] = [
            ("79-AliasFill-0.json", Ok(()), Ok(())),
            ("79-AliasFill-1.json", Ok(()), Err(Reject::Range)),
            ("79-AliasFill-2.json", Err(Reject::Range), Err(Reject::Range)),
            ("80-WorldGlobal-0.json", Ok(()), Ok(())),
            ("80-WorldGlobal-1.json", Ok(()), Err(Reject::Range)),
            ("80-WorldGlobal-2.json", Err(Reject::Range), Err(Reject::Range)),
        ];
        for (name, shape, from_client) in verdicts {
            let text = std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
            let m = recognize(&text).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), shape, "{name}");
            assert_eq!(validate(&m, &mut ClientGuard::default(), 0), from_client, "{name}");
        }
        // the stream word's entries are present though empty
        let text = std::fs::read_to_string(fixtures_dir().join("80-WorldGlobal-1.json")).unwrap_or_default();
        let m = recognize(&text).unwrap_or_else(|e| panic!("80-WorldGlobal-1.json: {e}"));
        let rendered: Value = serde_json::from_str(&render(&m).unwrap_or_default()).unwrap_or(Value::Null);
        assert_eq!(rendered.get("entries"), Some(&Value::Array(Vec::new())));
        assert_eq!(rendered.get("stream"), Some(&Value::Bool(true)));
        // a report carries no stream key
        let text = std::fs::read_to_string(fixtures_dir().join("80-WorldGlobal-0.json")).unwrap_or_default();
        let m = recognize(&text).unwrap_or_else(|e| panic!("80-WorldGlobal-0.json: {e}"));
        let rendered: Value = serde_json::from_str(&render(&m).unwrap_or_default()).unwrap_or(Value::Null);
        assert_eq!(rendered.get("stream"), None);
    }

    /// ADR-068 rung 5 (the ownership rule): 57-QuestStage-6 is mode
    /// all's login list naming MQ102 0x4e50d denied and the player class,
    /// PlayerWerewolfQuest 0x2ba16 and PlayerVampireQuest 0xeafd5, in
    /// `player` too; the other QuestStage fixtures carry none and render
    /// none.
    #[test]
    fn the_logins_player_class_validates_and_renders_only_when_present() {
        use wire_validate::validate_server;
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        match recognize(&read("57-QuestStage-6.json")) {
            Ok(m @ Message::QuestStage(_)) => {
                assert_eq!(validate_server(&m), Ok(()));
                if let Message::QuestStage(q) = m {
                    assert_eq!(q.player.map(|p| p.to_vec()), Some(vec![0x2ba16, 0xeafd5]));
                }
            }
            other => panic!("{other:?}"),
        }
        for n in 0..=5 {
            let name = format!("57-QuestStage-{n}.json");
            let m = recognize(&read(&name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert!(!render(&m).unwrap_or_default().contains("\"player\""), "{name}: an absent class is no key");
        }
    }

    /// ADR-068 rung 5 (SCHEMA_VERSION 42): a run word's
    /// engine stages. 57-QuestStage-7 is a relayed start of
    /// dunEldergleamT03 0x15cc2 (stage 0 and its start-up stage 10), with
    /// a player 0xff000000 acting; 57-QuestStage-8 a served stop of
    /// ClearSkiesQuest 0x1e3b1 (its shut-down stage 100; Skyrim.esm).
    /// The other QuestStage fixtures
    /// carry none and render none.
    #[test]
    fn a_run_words_engine_stages_validate_and_render_only_when_present() {
        use wire_validate::validate_server;
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        for (name, quest, word, stages) in [("57-QuestStage-7.json", 0x15cc2, 1, vec![0u16, 10]), ("57-QuestStage-8.json", 0x1e3b1, 2, vec![100])] {
            match recognize(&read(name)) {
                Ok(m @ Message::QuestStage(_)) => {
                    assert_eq!(validate_server(&m), Ok(()), "{name}");
                    assert!(render(&m).unwrap_or_default().contains("\"wordStages\""), "{name}");
                    if let Message::QuestStage(q) = m {
                        assert_eq!((q.quest, q.word, q.word_stages.map(|s| s.to_vec())), (quest, Some(word), Some(stages)), "{name}");
                    }
                }
                other => panic!("{name}: {other:?}"),
            }
        }
        for n in 0..=6 {
            let name = format!("57-QuestStage-{n}.json");
            let m = recognize(&read(&name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert!(!render(&m).unwrap_or_default().contains("\"wordStages\""), "{name}: absent stages are no key");
        }
    }

    /// ADR-068 rung 5 (SCHEMA_VERSION 43): a seat's report
    /// names its cause and its stack's root. 57-QuestStage-9 is c1's stop of
    /// dunEmbershardQST 0xb6fef from its stage 40 fragment, a world cause.
    /// The other QuestStage fixtures carry neither
    /// and render neither.
    #[test]
    fn a_reports_cause_and_root_validate_and_render_only_when_present() {
        use wire_validate::{validate, ClientGuard};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        match recognize(&read("57-QuestStage-9.json")) {
            Ok(m @ Message::QuestStage(_)) => {
                assert_eq!(validate(&m, &mut ClientGuard::default(), 0), Ok(()));
                let text = render(&m).unwrap_or_default();
                assert!(text.contains("\"cause\"") && text.contains("\"root\""), "{text}");
                if let Message::QuestStage(q) = m {
                    assert_eq!((q.quest, q.word, q.cause, q.root.as_deref()), (0xb6fef, Some(2), Some(1), Some("QF_dunEmbershardQST_000B6FEF.Fragment_16")));
                }
            }
            other => panic!("{other:?}"),
        }
        for n in 0..=8 {
            let name = format!("57-QuestStage-{n}.json");
            let text = render(&recognize(&read(&name)).unwrap_or_else(|e| panic!("{name}: {e}"))).unwrap_or_default();
            assert!(!text.contains("\"cause\"") && !text.contains("\"root\""), "{name}: an absent cause and root are no keys");
        }
    }

    /// ADR-063: a world-caused stage report names its place, the cell its
    /// root ran in, which the server takes from that cell's host alone.
    /// 57-QuestStage-10 is a host's report of MS13 0x39645's stage 10 from a
    /// trigger's OnTriggerEnter in RiverwoodAlvorsHouse, CELL 0x133c8
    /// (Skyrim.esm; the pairing illustrative). A place is a load-order form,
    /// 1 to 0xfeffffff, on a world-caused stage alone; the other QuestStage
    /// fixtures carry none and render none.
    #[test]
    fn a_world_caused_stages_place_validates_and_renders_only_when_present() {
        use wire_validate::{validate, ClientGuard, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        let fixture = read("57-QuestStage-10.json");
        let m = recognize(&fixture).unwrap_or_else(|e| panic!("57-QuestStage-10.json: {e}"));
        assert_eq!(validate(&m, &mut ClientGuard::default(), 0), Ok(()));
        let rendered: Value = serde_json::from_str(&render(&m).unwrap_or_default()).unwrap_or(Value::Null);
        assert_eq!(rendered.get("cell"), Some(&Value::from(0x133c8u32)));
        for n in 0..=9 {
            let name = format!("57-QuestStage-{n}.json");
            let text = render(&recognize(&read(&name)).unwrap_or_else(|e| panic!("{name}: {e}"))).unwrap_or_default();
            assert!(!text.contains("\"cell\""), "{name}: an absent place is no key");
        }
        // the fixture's report with its keys edited: Some sets a key, None
        // removes it
        let edited = |keys: &[(&str, Option<Value>)]| {
            let mut o: serde_json::Map<String, Value> = serde_json::from_str(&fixture).unwrap_or_default();
            for (key, value) in keys {
                match value {
                    Some(value) => o.insert((*key).to_owned(), value.clone()),
                    None => o.remove(*key),
                };
            }
            let text = Value::Object(o).to_string();
            let m = recognize(&text).unwrap_or_else(|e| panic!("{text}: {e}"));
            validate(&m, &mut ClientGuard::default(), 0)
        };
        // the last load-order form is a place
        assert_eq!(edited(&[("cell", Some(Value::from(0xfeff_ffffu32)))]), Ok(()));
        // no cell, a server-made form
        for bad in [0u32, 0xff00_0000, u32::MAX] {
            assert_eq!(edited(&[("cell", Some(Value::from(bad)))]), Err(Reject::Range), "{bad:x}");
        }
        // a place beside the seat's own cause, beside no cause, on a run word
        assert_eq!(edited(&[("cause", Some(Value::from(2u8)))]), Err(Reject::Range));
        assert_eq!(edited(&[("cause", None), ("root", None)]), Err(Reject::Range));
        assert_eq!(edited(&[("stage", Some(Value::from(0u16))), ("word", Some(Value::from(2u8)))]), Err(Reject::Range));
    }

    /// ADR-063: a scene runs on its owner's game alone, and what its own
    /// fragment renders on that game's player's screen names its place, the
    /// cell that player stands in, which the server takes from that cell's
    /// host alone. 75-ScriptCall-17 is the host's report of
    /// MQ204GreybeardsIntroScene's (SCEN 0xb3a40) Fragment_0 rumbling its
    /// player's controller in High Hrothgar (CELL 0x87764; Skyrim.esm, the
    /// numbers illustrative). A place is a load-order form, 1 to 0xfeffffff,
    /// beside the call's cause, on a call of the sender's own player or of a
    /// load-order form, and beside nothing else of the channel's (a forward,
    /// an acting player, an answer, a frame, a landing, a creation); the
    /// other ScriptCall fixtures carry none and render none.
    #[test]
    fn a_scenes_screen_call_names_its_place_and_validates_only_as_one() {
        use wire_validate::{validate, ClientGuard, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        let fixture = read("75-ScriptCall-17.json");
        let m = recognize(&fixture).unwrap_or_else(|e| panic!("75-ScriptCall-17.json: {e}"));
        assert_eq!(validate(&m, &mut ClientGuard::default(), 0), Ok(()));
        let rendered: Value = serde_json::from_str(&render(&m).unwrap_or_default()).unwrap_or(Value::Null);
        assert_eq!(rendered.get("cell"), Some(&Value::from(0x87764u32)));
        for n in 0..=16 {
            let name = format!("75-ScriptCall-{n}.json");
            let text = render(&recognize(&read(&name)).unwrap_or_else(|e| panic!("{name}: {e}"))).unwrap_or_default();
            assert!(!text.contains("\"cell\""), "{name}: an absent place is no key");
        }
        // the fixture's call with its keys edited: Some sets a key, None
        // removes it
        let edited = |keys: &[(&str, Option<Value>)]| {
            let mut o: serde_json::Map<String, Value> = serde_json::from_str(&fixture).unwrap_or_default();
            for (key, value) in keys {
                match value {
                    Some(value) => o.insert((*key).to_owned(), value.clone()),
                    None => o.remove(*key),
                };
            }
            let text = Value::Object(o).to_string();
            let m = recognize(&text).unwrap_or_else(|e| panic!("{text}: {e}"));
            validate(&m, &mut ClientGuard::default(), 0)
        };
        // the last load-order form is a place; a method on a form names one
        assert_eq!(edited(&[("cell", Some(Value::from(0xfeff_ffffu32)))]), Ok(()));
        assert_eq!(edited(&[("cls", Some(Value::from("ImageSpaceModifier"))), ("fn", Some(Value::from("Apply"))), ("selfId", Some(Value::from(0x4e77bu32))), ("args", Some(serde_json::json!([1.0])))]), Ok(()));
        // no cell, a form made in play
        for bad in [0u32, 0xff00_0000, u32::MAX] {
            assert_eq!(edited(&[("cell", Some(Value::from(bad)))]), Err(Reject::Range), "{bad:x}");
        }
        // a place beside no cause, on a reference the sender's game created
        assert_eq!(edited(&[("cause", None)]), Err(Reject::Range));
        assert_eq!(edited(&[("selfId", Some(Value::from(0xff00_08fau32)))]), Err(Reject::Range));
        // beside a forward, an acting player, an answer, a frame, a landing
        for (key, value) in [
            ("forward", Value::from(true)),
            ("acting", Value::from(0xff00_0001u32)),
            ("answer", Value::from(true)),
            ("graph", Value::from("00")),
            ("landed", serde_json::json!([])),
        ] {
            assert_eq!(edited(&[(key, Some(value))]), Err(Reject::Range), "{key}");
        }
    }

    /// ADR-063: a line a reference speaks, the reference by its form id and
    /// no actor named. 54-ActorSpeech-2 is a host's line spoken by XMarker
    /// 0xb649e, INFO 0xb646a of topic 0xb6469 (Skyrim.esm): its idx is
    /// u32::MAX and its speaker a load-order form, 1 to 0xfeffffff; an
    /// actor's line names its idx and no speaker. The actor lines 54-0 and
    /// 54-1 carry none and render none.
    #[test]
    fn a_reference_speakers_line_validates_and_renders_only_when_present() {
        use wire_validate::{validate, validate_server, ClientGuard, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        let fixture = read("54-ActorSpeech-2.json");
        let m = recognize(&fixture).unwrap_or_else(|e| panic!("54-ActorSpeech-2.json: {e}"));
        assert_eq!(validate(&m, &mut ClientGuard::default(), 0), Ok(()));
        assert_eq!(validate_server(&m), Ok(()));
        let rendered: Value = serde_json::from_str(&render(&m).unwrap_or_default()).unwrap_or(Value::Null);
        assert_eq!(rendered.get("speaker"), Some(&Value::from(0xb649eu32)));
        for n in 0..=1 {
            let name = format!("54-ActorSpeech-{n}.json");
            let text = render(&recognize(&read(&name)).unwrap_or_else(|e| panic!("{name}: {e}"))).unwrap_or_default();
            assert!(!text.contains("\"speaker\""), "{name}: an actor's line names no speaker");
        }
        // the fixture's line with its keys edited: Some sets a key, None
        // removes it
        let edited = |keys: &[(&str, Option<Value>)]| {
            let mut o: serde_json::Map<String, Value> = serde_json::from_str(&fixture).unwrap_or_default();
            for (key, value) in keys {
                match value {
                    Some(value) => o.insert((*key).to_owned(), value.clone()),
                    None => o.remove(*key),
                };
            }
            let text = Value::Object(o).to_string();
            let m = recognize(&text).unwrap_or_else(|e| panic!("{text}: {e}"));
            validate(&m, &mut ClientGuard::default(), 0)
        };
        // the last load-order form speaks
        assert_eq!(edited(&[("speaker", Some(Value::from(0xfeff_ffffu32)))]), Ok(()));
        // no reference, a server-made form
        for bad in [0u32, 0xff00_0000, u32::MAX] {
            assert_eq!(edited(&[("speaker", Some(Value::from(bad)))]), Err(Reject::Range), "{bad:x}");
        }
        // a reference speaker beside an actor's idx, and no actor with no
        // speaker
        assert_eq!(edited(&[("idx", Some(Value::from(7u32)))]), Err(Reject::Range));
        assert_eq!(edited(&[("speaker", None)]), Err(Reject::Range));
    }

    /// ADR-063, SCHEMA_VERSION 96: a line a reference made in play speaks
    /// (an XMarker a quest's alias creates), whose form id names nothing on
    /// another game, names its place. 54-ActorSpeech-3 is a host's line
    /// spoken at (1024.5, -2048.25, 64) in cell 0x165a3 (Skyrim.esm), INFO
    /// 0xb646a of topic 0xb6469: its idx is u32::MAX, its cell a load-order
    /// form and its position in the world, and it names no speaker. A line
    /// names exactly one of an actor, a speaker or a place; the lines 54-0 to
    /// 54-2 carry no place and render none.
    #[test]
    fn a_made_references_line_names_its_place_validates_and_renders_only_when_present() {
        use wire_validate::{validate, validate_server, ClientGuard, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        let fixture = read("54-ActorSpeech-3.json");
        let m = recognize(&fixture).unwrap_or_else(|e| panic!("54-ActorSpeech-3.json: {e}"));
        assert_eq!(validate(&m, &mut ClientGuard::default(), 0), Ok(()));
        assert_eq!(validate_server(&m), Ok(()));
        let rendered: Value = serde_json::from_str(&render(&m).unwrap_or_default()).unwrap_or(Value::Null);
        assert_eq!(rendered.get("cell"), Some(&Value::from(0x165a3u32)));
        assert_eq!(rendered.get("pos"), Some(&serde_json::json!([1024.5, -2048.25, 64.0])));
        assert_eq!(rendered.get("speaker"), None);
        for n in 0..=2 {
            let name = format!("54-ActorSpeech-{n}.json");
            let text = render(&recognize(&read(&name)).unwrap_or_else(|e| panic!("{name}: {e}"))).unwrap_or_default();
            assert!(!text.contains("\"cell\"") && !text.contains("\"pos\""), "{name}: a line naming an actor or a reference names no place");
        }
        // the fixture's line with its keys edited: Some sets a key, None
        // removes it
        let edited = |keys: &[(&str, Option<Value>)]| {
            let mut o: serde_json::Map<String, Value> = serde_json::from_str(&fixture).unwrap_or_default();
            for (key, value) in keys {
                match value {
                    Some(value) => o.insert((*key).to_owned(), value.clone()),
                    None => o.remove(*key),
                };
            }
            let text = Value::Object(o).to_string();
            let m = recognize(&text).unwrap_or_else(|e| panic!("{text}: {e}"));
            validate(&m, &mut ClientGuard::default(), 0)
        };
        // the last load-order cell
        assert_eq!(edited(&[("cell", Some(Value::from(0xfeff_ffffu32)))]), Ok(()));
        // no cell, a cell made in play
        for bad in [0u32, 0xff00_0000, u32::MAX] {
            assert_eq!(edited(&[("cell", Some(Value::from(bad)))]), Err(Reject::Range), "{bad:x}");
        }
        // half a place: a cell with no position, a position with no cell
        assert_eq!(edited(&[("pos", None)]), Err(Reject::Range));
        assert_eq!(edited(&[("cell", None)]), Err(Reject::Range));
        // a place beside a speaker, beside an actor's idx, and neither a
        // place nor a speaker nor an actor
        assert_eq!(edited(&[("speaker", Some(Value::from(0xb649eu32)))]), Err(Reject::Range));
        assert_eq!(edited(&[("idx", Some(Value::from(7u32)))]), Err(Reject::Range));
        assert_eq!(edited(&[("cell", None), ("pos", None)]), Err(Reject::Range));
        // a position past the world's bounds
        assert_eq!(edited(&[("pos", Some(serde_json::json!([0.0, 0.0, 2.0e6])))]), Err(Reject::OutOfWorld));
    }

    /// ADR-097 decision 2: a visit's record and the serve of a one-time
    /// record. 76-ScriptState-4 is the Sanctum's wall 0x709d2 (461266) at
    /// the end of a guest's teaching visit, its player 0xff000f7b and the
    /// pre-image of the fields the visit changed (the word script back to its
    /// empty state, the listener to listening, the trigger on);
    /// 77-ScriptStateApply-5 is its serve with both images and the player
    /// done. Records and serves without them (76-0 to 3, 77-0 to 4) render
    /// none of the keys.
    #[test]
    fn a_visits_mark_and_the_one_time_serve_validate_and_render_only_when_present() {
        use wire_validate::{validate, validate_server, ClientGuard, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        let state = read("76-ScriptState-4.json");
        let m = recognize(&state).unwrap_or_else(|e| panic!("76-ScriptState-4.json: {e}"));
        assert_eq!(validate(&m, &mut ClientGuard::default(), 0), Ok(()));
        let rendered: Value = serde_json::from_str(&render(&m).unwrap_or_default()).unwrap_or(Value::Null);
        assert_eq!(rendered.get("madeFor"), Some(&Value::from(0xff00_0f7bu32)));
        let apply = read("77-ScriptStateApply-5.json");
        let served = recognize(&apply).unwrap_or_else(|e| panic!("77-ScriptStateApply-5.json: {e}"));
        assert_eq!(validate_server(&served), Ok(()));
        for n in 0..=4 {
            let names = if n < 4 { vec![format!("76-ScriptState-{n}.json"), format!("77-ScriptStateApply-{n}.json")] } else { vec![format!("77-ScriptStateApply-{n}.json")] };
            for name in names {
                let text = render(&recognize(&read(&name)).unwrap_or_else(|e| panic!("{name}: {e}"))).unwrap_or_default();
                for key in ["\"madeFor\"", "\"pre\"", "\"made\"", "\"doneFor\""] {
                    assert!(!text.contains(key), "{name}: a record of the world's names no {key}");
                }
            }
        }
        // the fixtures with a key edited: Some sets it, None removes it
        let edited = |text: &str, key: &str, value: Option<Value>| {
            let mut o: serde_json::Map<String, Value> = serde_json::from_str(text).unwrap_or_default();
            match value {
                Some(value) => o.insert(key.to_owned(), value),
                None => o.remove(key),
            };
            let text = Value::Object(o).to_string();
            let m = recognize(&text).unwrap_or_else(|e| panic!("{text}: {e}"));
            validate_server(&m)
        };
        // a player and its pre-image travel together
        assert_eq!(edited(&state, "pre", None), Err(Reject::Range));
        assert_eq!(edited(&state, "madeFor", None), Err(Reject::Range));
        // a seat's own player is no server id
        assert_eq!(edited(&state, "madeFor", Some(Value::from(0x14u32))), Err(Reject::Range));
        // the serve's three travel together, each player once
        assert_eq!(edited(&apply, "made", None), Err(Reject::Range));
        assert_eq!(edited(&apply, "doneFor", Some(serde_json::json!([0xff00_0f7bu32, 0xff00_0f7bu32]))), Err(Reject::Range));
    }

    /// ADR-073 step 3 (decision 12): an owner's engine write.
    /// 64-LockReport-2 is a host's report that its engine locked Alvor and
    /// Sigrid's house, the interior door 0x133fb (78843), whose XLOC holds the
    /// pair's lock at level 0 (Skyrim.esm); the
    /// picks' 64-0 and 64-1 carry no lock and render none.
    #[test]
    fn an_engine_lock_write_validates_and_its_lock_renders_only_when_present() {
        use wire_validate::{validate, ClientGuard};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        match recognize(&read("64-LockReport-2.json")) {
            Ok(m @ Message::LockReport(_)) => {
                assert_eq!(validate(&m, &mut ClientGuard::default(), 0), Ok(()));
                if let Message::LockReport(r) = m {
                    assert_eq!((r.refr, r.outcome, r.broken, r.locked, r.level), (0x133fb, 3, 0, Some(true), Some(0)));
                }
            }
            other => panic!("64-LockReport-2.json: {other:?}"),
        }
        for n in 0..=1 {
            let name = format!("64-LockReport-{n}.json");
            let text = render(&recognize(&read(&name)).unwrap_or_else(|e| panic!("{name}: {e}"))).unwrap_or_default();
            assert!(!text.contains("\"locked\"") && !text.contains("\"level\""), "{name}: a pick's report names no lock");
        }
    }

    /// ADR-073 step 5a (SCHEMA_VERSION 47): a claim's purpose.
    /// 56-ActorClaim-2 is c1's lead on Camilla (idx 41 illustrative) for MS13
    /// 0x39645 (235077) from its travel package 0x2e4cc (189644), -4 its
    /// release, -5 its release saying c1's game no longer holds her loaded
    /// (why 2), -3 c1's scene claim on Lucan (idx 40) for
    /// 0x38386's argument 0x3839b (230278, 230299; Skyrim.esm records),
    /// -6 a crime witness's claim (SCHEMA_VERSION 84, idx 12 illustrative).
    /// The talks 56-0 and 56-1 carry no purpose and
    /// render none, and no claim but -5 renders a why.
    #[test]
    fn a_claims_purpose_validates_and_renders_only_when_present() {
        use wire_validate::{validate, ClientGuard};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        let named = [
            ("56-ActorClaim-2.json", (true, Some(1), Some(0x39645), Some(0x2e4cc), None, None)),
            ("56-ActorClaim-3.json", (true, Some(2), Some(0x38386), None, Some(0x3839b), None)),
            ("56-ActorClaim-4.json", (false, Some(1), Some(0x39645), Some(0x2e4cc), None, None)),
            ("56-ActorClaim-5.json", (false, Some(1), Some(0x39645), Some(0x2e4cc), None, Some(2))),
            ("56-ActorClaim-6.json", (true, Some(4), None, None, None, None)),
        ];
        for (name, want) in named {
            match recognize(&read(name)) {
                Ok(m @ Message::ActorClaim(_)) => {
                    assert_eq!(validate(&m, &mut ClientGuard::default(), 0), Ok(()), "{name}");
                    if let Message::ActorClaim(c) = m {
                        assert_eq!((c.claim, c.purpose, c.quest, c.package, c.scene, c.why), want, "{name}");
                    }
                }
                other => panic!("{name}: {other:?}"),
            }
        }
        for n in 0..=1 {
            let name = format!("56-ActorClaim-{n}.json");
            let text = render(&recognize(&read(&name)).unwrap_or_else(|e| panic!("{name}: {e}"))).unwrap_or_default();
            assert!(!text.contains("\"purpose\"") && !text.contains("\"quest\"") && !text.contains("\"package\"") && !text.contains("\"scene\""), "{name}: an absent purpose and its forms are no keys");
        }
        for n in 0..=4 {
            let name = format!("56-ActorClaim-{n}.json");
            let text = render(&recognize(&read(&name)).unwrap_or_else(|e| panic!("{name}: {e}"))).unwrap_or_default();
            assert!(!text.contains("\"why\""), "{name}: an absent why is no key");
        }
    }

    /// ADR-068 rung 5: a player's race overlay on another
    /// player's figure. 33-CreateActor-4 is a player's figure (0xff000000)
    /// in Bleak Falls Barrow wearing WerewolfBeastRace 0xcdd84 over NordRace
    /// 0x13746, 04-UpdateAppearance-2 its look with the same overlay (the
    /// spell, shout and item ids illustrative); the other CreateActor and
    /// UpdateAppearance fixtures carry none and render none.
    #[test]
    fn overlay_fixtures_validate_and_render_only_when_present() {
        use wire_validate::{validate, validate_server, ClientGuard, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        for name in ["33-CreateActor-4.json", "04-UpdateAppearance-2.json"] {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), Ok(()), "{name}");
        }
        match recognize(&read("33-CreateActor-4.json")) {
            Ok(Message::CreateActor(c)) => {
                let o = c.props.overlay.unwrap_or_default();
                assert_eq!((o.open, o.race, o.base, o.spells.len(), o.shouts.len(), o.items.len()), (true, 0xcdd84, 0x13746, 1, 1, 1));
            }
            other => panic!("{other:?}"),
        }
        // a seat's own look never carries one
        let own = recognize(&read("04-UpdateAppearance-2.json")).unwrap_or_else(|e| panic!("{e}"));
        assert_eq!(validate(&own, &mut ClientGuard::default(), 0), Err(Reject::Range));
        for name in ["33-CreateActor-0.json", "33-CreateActor-1.json", "33-CreateActor-2.json", "33-CreateActor-3.json", "04-UpdateAppearance-0.json", "04-UpdateAppearance-1.json"] {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert!(!render(&m).unwrap_or_default().contains("\"overlay\""), "{name}: an absent overlay is no key");
        }
    }

    /// ADR-068 rung 5 (SCHEMA_VERSION 41): QuestStage's run word,
    /// acting player and replay flag, and ScriptVariables 81, shapes and
    /// refusals. 57-2 the relayed start of the script-started quest
    /// 0x10d3bb with c1 0xff000000 acting; 57-3 a stop word with stage 10,
    /// refused; 57-4 A Lovely Letter 0x74a83's stage 10 served at a login;
    /// 57-5 a seat's start word claiming the replay, refused from a client.
    /// 81-0 a seat's report of MS13 0x39645's ::camillaescort_var (the
    /// census's topic-info and scene write); 81-1 the login's watch (it and
    /// MG01 0x1f251's ::niryaskillvar_var) and its served value at the key's
    /// sequence 2; 81-2 a kind 2, refused; 81-3 a seat's own entry,
    /// PlayerVampireQuest 0xeafd5's ::vampirestatus_var (the player cut, its
    /// kind illustrative). 57-0 and 57-1 carry none of the new fields and
    /// render none.
    #[test]
    fn quest_word_and_script_variable_fixtures_validate_as_named() {
        use wire_validate::{validate, validate_server, ClientGuard, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        type Verdict = (&'static str, Result<(), Reject>, Result<(), Reject>);
        let verdicts: [Verdict; 8] = [
            ("57-QuestStage-2.json", Ok(()), Ok(())),
            ("57-QuestStage-3.json", Err(Reject::Range), Err(Reject::Range)),
            ("57-QuestStage-4.json", Ok(()), Err(Reject::Range)),
            ("57-QuestStage-5.json", Ok(()), Err(Reject::Range)),
            ("81-ScriptVariables-0.json", Ok(()), Ok(())),
            ("81-ScriptVariables-1.json", Ok(()), Err(Reject::Range)),
            ("81-ScriptVariables-2.json", Err(Reject::Range), Err(Reject::Range)),
            ("81-ScriptVariables-3.json", Ok(()), Ok(())),
        ];
        for (name, shape, from_client) in verdicts {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), shape, "{name}");
            assert_eq!(validate(&m, &mut ClientGuard::default(), 0), from_client, "{name}");
        }
        match recognize(&read("57-QuestStage-2.json")) {
            Ok(Message::QuestStage(q)) => assert_eq!((q.quest, q.stage, q.word, q.acting, q.served), (0x10d3bb, 0, Some(skymp::QUEST_START), Some(0xff00_0000), None)),
            other => panic!("{other:?}"),
        }
        match recognize(&read("57-QuestStage-4.json")) {
            Ok(Message::QuestStage(q)) => assert_eq!((q.quest, q.stage, q.word, q.acting, q.served), (0x74a83, 10, None, None, Some(true))),
            other => panic!("{other:?}"),
        }
        for name in ["57-QuestStage-0.json", "57-QuestStage-1.json"] {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            let rendered = render(&m).unwrap_or_default();
            assert!(!rendered.is_empty() && ["\"word\"", "\"acting\"", "\"served\""].iter().all(|k| !rendered.contains(k)), "{name}: {rendered}");
        }
        match recognize(&read("81-ScriptVariables-1.json")) {
            Ok(Message::ScriptVariables(v)) => {
                assert_eq!(v.watch.iter().map(|k| (k.form, k.var.as_str(), k.own)).collect::<Vec<_>>(), vec![(0x39645, "::camillaescort_var", false), (0x1f251, "::niryaskillvar_var", false)]);
                assert_eq!(v.entries.iter().map(|e| (e.form, e.k, e.i, e.seq)).collect::<Vec<_>>(), vec![(0x39645, 3, Some(1), 2)]);
                assert!(v.served);
            }
            other => panic!("{other:?}"),
        }
        match recognize(&read("81-ScriptVariables-3.json")) {
            Ok(Message::ScriptVariables(v)) => {
                assert_eq!(v.entries.iter().map(|e| (e.form, e.script.as_str(), e.var.as_str(), e.own, e.seq)).collect::<Vec<_>>(), vec![(0xeafd5, "PlayerVampireQuestScript", "::vampirestatus_var", true, 0)]);
                assert!(v.watch.is_empty() && !v.served);
            }
            other => panic!("{other:?}"),
        }
        // a report's watch may be absent (a client's spelling of none)
        let bare = read("81-ScriptVariables-0.json").replacen("\"watch\": []", "\"absent\": 0", 1);
        assert!(matches!(recognize(&bare), Ok(Message::ScriptVariables(v)) if v.watch.is_empty() && v.entries.len() == 1));
    }

    /// SCHEMA_VERSION 50: OwnHeadParts 82. 82-0 is
    /// a player's overlay list after a turn to a vampire race
    /// (KhajiitRaceVampire 0x88845, its eyes
    /// FemaleEyesKhajiitVampire 0xee87f), 82-1 its base list under
    /// KhajiitRace 0x13745 before it (its look's eyes
    /// FemaleEyesKhajiitBlueNarrow 0xee878), 82-2 a part named twice,
    /// refused by the shape from either side.
    #[test]
    fn own_head_parts_fixtures_validate_as_named() {
        use wire_validate::{validate, validate_server, ClientGuard, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        type Verdict = (&'static str, Result<(), Reject>);
        let verdicts: [Verdict; 3] = [("82-OwnHeadParts-0.json", Ok(())), ("82-OwnHeadParts-1.json", Ok(())), ("82-OwnHeadParts-2.json", Err(Reject::Range))];
        for (name, verdict) in verdicts {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), verdict, "{name}");
            assert_eq!(validate(&m, &mut ClientGuard::default(), 0), verdict, "{name}");
        }
        match recognize(&read("82-OwnHeadParts-0.json")) {
            Ok(Message::OwnHeadParts(o)) => assert_eq!((o.race, o.parts.len(), o.parts.get(2).copied(), o.overlay), (0x88845, 7, Some(0xee87f), true)),
            other => panic!("{other:?}"),
        }
    }

    /// SCHEMA_VERSION 57:
    /// Summon 83. 83-0 is the baseline's start (its engine's id
    /// 0xff0008fd of SummonAtronachFlamePotent 0x4e940 by effect 0x4e945 of
    /// ConjureFlameAtronachRightHand 0x100e76, at Embershard's door landing
    /// in Tamriel 0x3c, 59.5 s of the effect's 60 left), 83-1 its end (the
    /// local id alone), 83-2 a start with a negative time left, refused by
    /// the wire's own sanity from either side (the base, the effect and the
    /// spell are the report's own words, recorded unvalidated, R2). 33-5 is
    /// the summon's create word, its ownLocal naming that engine reference
    /// to its caster alone. Since SCHEMA_VERSION 58 each
    /// carries `casterId`, 0 for the sender's own player; 83-3 is an NPC's
    /// start as its host reports it (the server-made conjurer 0xff000002 of
    /// a recorded frame, its atronach 0xff0009c3 in the host's
    /// engine, in Riverwood's yard), and a report without the field reads 0.
    /// Since SCHEMA_VERSION 59 33-6 is the same summon's
    /// create word to a watcher, its summonEffect naming the effect whose
    /// arrival art the watcher's copy plays.
    #[test]
    fn summon_fixtures_validate_as_named() {
        use wire_validate::{validate, validate_server, ClientGuard, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        type Verdict = (&'static str, Result<(), Reject>);
        let verdicts: [Verdict; 4] = [("83-Summon-0.json", Ok(())), ("83-Summon-1.json", Ok(())), ("83-Summon-2.json", Err(Reject::Range)), ("83-Summon-3.json", Ok(()))];
        for (name, verdict) in verdicts {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), verdict, "{name}");
            assert_eq!(validate(&m, &mut ClientGuard::default(), 0), verdict, "{name}");
        }
        match recognize(&read("83-Summon-0.json")) {
            Ok(Message::Summon(s)) => assert_eq!(
                (s.local_id, s.base_id, s.effect_id, s.spell_id, s.world_or_cell, s.remaining_s, s.ended),
                (0xff00_08fd, 0x4e940, 0x4e945, 0x100e76, 0x3c, 59.5, false)
            ),
            other => panic!("{other:?}"),
        }
        match recognize(&read("83-Summon-1.json")) {
            Ok(Message::Summon(s)) => assert_eq!((s.local_id, s.ended, s.base_id, s.caster_id), (0xff00_08fd, true, 0, 0)),
            other => panic!("{other:?}"),
        }
        match recognize(&read("83-Summon-3.json")) {
            Ok(Message::Summon(s)) => assert_eq!((s.caster_id, s.local_id, s.base_id, s.ended), (0xff00_0002, 0xff00_09c3, 0x4e940, false)),
            other => panic!("{other:?}"),
        }
        // a 57 client's report, the caster absent, reads the sender's player
        let older = r#"{"t":83,"localId":4278192381,"baseId":321856,"effectId":321861,"spellId":1052278,"pos":[1.0,2.0,3.0],"rot":[0.0,0.0,0.0],"worldOrCell":60,"remainingS":59.5,"ended":false}"#;
        match recognize(older) {
            Ok(Message::Summon(s)) => assert_eq!(s.caster_id, 0),
            other => panic!("{other:?}"),
        }
        let word = recognize(&read("33-CreateActor-5.json")).unwrap_or_else(|e| panic!("33-CreateActor-5.json: {e}"));
        assert_eq!(validate_server(&word), Ok(()));
        match word {
            Message::CreateActor(c) => assert_eq!(
                (c.base_id, c.base_record_type.as_deref().map(str::to_string), c.props.own_local, c.is_me),
                (Some(0x4e940), Some("NPC_".to_owned()), Some(0xff00_08fd), false)
            ),
            other => panic!("{other:?}"),
        }
        // SCHEMA_VERSION 59: 33-6 is the same summon's create
        // word to a watcher, its summonEffect naming the effect whose
        // arrival art the watcher's copy plays (0x4e945, the potent
        // atronach's), with no bind
        let watched = recognize(&read("33-CreateActor-6.json")).unwrap_or_else(|e| panic!("33-CreateActor-6.json: {e}"));
        assert_eq!(validate_server(&watched), Ok(()));
        match watched {
            Message::CreateActor(c) => assert_eq!(
                (c.base_id, c.base_record_type.as_deref().map(str::to_string), c.props.summon_effect, c.props.own_local, c.is_me),
                (Some(0x4e940), Some("NPC_".to_owned()), Some(0x4e945), None, false)
            ),
            other => panic!("{other:?}"),
        }
    }

    /// ADR-068 rung 4: a script set's placement names its reporter on
    /// a STAT (33-CreateActor-3: an XMarker 0x3b placed at Bleak Falls
    /// Temple's cobweb, the reporter 0xff000000), a pairing the server sends
    #[test]
    fn a_script_placements_create_word_validates() {
        use wire_validate::validate_server;
        let text = std::fs::read_to_string(fixtures_dir().join("33-CreateActor-3.json")).unwrap_or_default();
        let m = recognize(&text).unwrap_or_else(|e| panic!("33-CreateActor-3.json: {e}"));
        assert_eq!(validate_server(&m), Ok(()));
        match m {
            Message::CreateActor(c) => {
                assert_eq!((c.props.placed_by, c.base_record_type.as_ref().map(|t| t.as_str())), (Some(0xff00_0000), Some("STAT")));
            }
            other => panic!("not a CreateActor: {other:?}"),
        }
    }

    /// ADR-068 rung 3 (the script record): the ScriptState and
    /// ScriptStateApply fixtures are the contract's shapes and one refusal,
    /// as the ChangeForm ones are. 76-0 is the Temple pillar 0xaa8cb's
    /// record as its host reads it after a turn to position02, its
    /// defaultPuzzlePillarScript with the census's five variables (raw
    /// types 3, a class), the class
    /// one the puzzle lever 0xaa8c3's plain form handle (kind 0, mid
    /// 0xFFFF); 76-1 the same record with the handle's kind 3, which no
    /// handle has (E_VAL_RANGE); 77-0 the pillar's record served with its
    /// view, Trigger01, at the object's sequence 2, in position01; 77-1 the
    /// lever's own defaultPillarPuzzleLever (state Waiting) served with no
    /// view and sequence 0, since no animation native runs on the lever, its
    /// handles the puzzle
    /// door's marker 0x3e728, the portcullis 0x3b9f1 and a failure dart
    /// 0x3720f (its script's properties).
    #[test]
    fn script_state_fixtures_validate_as_named() {
        use wire_validate::{validate_server, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        let verdicts: [(&str, Result<(), Reject>); 4] = [
            ("76-ScriptState-0.json", Ok(())),
            ("76-ScriptState-1.json", Err(Reject::Range)),
            ("77-ScriptStateApply-0.json", Ok(())),
            ("77-ScriptStateApply-1.json", Ok(())),
        ];
        for (name, want) in verdicts {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert!(matches!(m, Message::ScriptState(_) | Message::ScriptStateApply(_)), "{name}");
            assert_eq!(validate_server(&m), want, "{name}");
        }
        // the record's names as the wire spells them: formId, type, k, o
        match recognize(&read("76-ScriptState-0.json")) {
            Ok(Message::ScriptState(r)) => {
                assert_eq!((r.epoch, r.form_id, r.scripts.len()), (1, 0xaa8cb, 1));
                let pillar = r.scripts.first();
                assert_eq!(pillar.map(|p| (p.cls.as_str(), p.state.as_str(), p.flags, p.vars.len())), Some(("defaultPuzzlePillarScript", "position02", 11, 5)));
                let handle = pillar.and_then(|p| p.vars.get(3)).and_then(|v| v.o.as_ref());
                assert_eq!(handle.map(|h| (h.kind, h.mid, h.form, h.cls.as_str())), Some((0, 0xffff, 0xaa8c3, "defaultPillarPuzzleLever")));
            }
            other => panic!("{other:?}"),
        }
        // the served pillar's sequence and view; the lever's no view, which
        // renders no key
        match recognize(&read("77-ScriptStateApply-0.json")) {
            Ok(Message::ScriptStateApply(a)) => {
                assert_eq!((a.form_id, a.seq, a.event.as_ref().map(|e| e.as_str())), (0xaa8cb, 2, Some("Trigger01")));
            }
            other => panic!("{other:?}"),
        }
        let lever = recognize(&read("77-ScriptStateApply-1.json"));
        match &lever {
            Ok(Message::ScriptStateApply(a)) => {
                assert_eq!((a.form_id, a.seq, a.event.is_none(), a.scripts.first().map(|s| s.vars.len())), (0xaa8c3, 0, true, Some(6)));
            }
            other => panic!("{other:?}"),
        }
        let rendered = lever.as_ref().map(render).ok().and_then(Result::ok).unwrap_or_default();
        assert!(!rendered.is_empty() && !rendered.contains("\"event\""), "{rendered}");
        // a null view reads as none, the client's spelling of no view
        let null = read("77-ScriptStateApply-1.json").replacen("\"fnv1a\"", "\"event\": null, \"fnv1a\"", 1);
        assert!(matches!(recognize(&null), Ok(Message::ScriptStateApply(a)) if a.event.is_none()));
    }

    /// a record's `graph`, the
    /// reference's animation graph as its owner's engine saved it, in the
    /// engine's frame (a version byte, the size as its variable-width value,
    /// the data) as lowercase hex. 76-2 is 76-0 with the pillar's graph
    /// state, 76-3 the same with its last byte cut (the frame's size names a
    /// byte that is not there, E_VAL_RANGE), 77-4 is 77-0 served with that
    /// graph state. The bytes are illustrative, the frame the engine's: the
    /// data is the leading flag, the graph count and the project name as
    /// TESObjectREFR::SaveAnimation (20098) writes them, then its 0x2a and
    /// the two biped flags; a capture carries the graph's own lists between
    /// them. The fixtures with no graph render
    /// no key.
    #[test]
    fn graph_state_fixtures_validate_as_named() {
        use wire_validate::{graph_state_frame, validate_server, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        let verdicts: [(&str, Result<(), Reject>); 3] = [("76-ScriptState-2.json", Ok(())), ("76-ScriptState-3.json", Err(Reject::Range)), ("77-ScriptStateApply-4.json", Ok(()))];
        for (name, want) in verdicts {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), want, "{name}");
        }
        let graph = "4e80010100000013005275696e7350757a7a6c6550696c6c617230312a0000000000";
        match recognize(&read("76-ScriptState-2.json")) {
            Ok(Message::ScriptState(r)) => assert_eq!((r.form_id, r.graph.as_ref().map(|g| g.as_str())), (0xaa8cb, Some(graph))),
            other => panic!("{other:?}"),
        }
        match recognize(&read("77-ScriptStateApply-4.json")) {
            Ok(Message::ScriptStateApply(a)) => {
                assert_eq!((a.form_id, a.seq, a.graph.as_ref().map(|g| g.as_str())), (0xaa8cb, 2, Some(graph)));
                let bytes = a.graph.as_ref().map(|g| wire_validate::decode_record_hex(g.as_str())).and_then(Result::ok).unwrap_or_default();
                assert_eq!(graph_state_frame(&bytes), Some(32));
            }
            other => panic!("{other:?}"),
        }
        for name in ["76-ScriptState-0.json", "77-ScriptStateApply-0.json", "77-ScriptStateApply-1.json", "77-ScriptStateApply-2.json"] {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert!(matches!(&m, Message::ScriptState(r) if r.graph.is_none()) || matches!(&m, Message::ScriptStateApply(a) if a.graph.is_none()), "{name}");
            assert!(!render(&m).unwrap_or_default().contains("\"graph\""), "{name}: no graph state, no key");
        }
    }

    /// SCHEMA_VERSION 79: a heard animation event's fixtures. 71-2 is a
    /// guest's game reporting "AddToInventory" from its own player's graph,
    /// which Bleak Falls Temple's mining furniture 0x10d4bf's script
    /// registered for; 71-3 the mark as false, which is no mark. 70-9 is the
    /// server's send of it to the furniture's owner as OnAnimationEvent with
    /// its name; 70-10 that event with no name; 70-11 a name on OnActivate.
    #[test]
    fn heard_animation_event_fixtures_validate_as_named() {
        use wire_validate::{validate, validate_server, ClientGuard, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        let verdicts: [(&str, Result<(), Reject>); 6] = [
            ("71-ObjectAnimation-2.json", Ok(())),
            ("71-ObjectAnimation-3.json", Err(Reject::Range)),
            ("70-RelayedActivation-9.json", Ok(())),
            ("70-RelayedActivation-10.json", Err(Reject::Range)),
            ("70-RelayedActivation-11.json", Err(Reject::Range)),
            ("70-RelayedActivation-12.json", Err(Reject::Range)),
        ];
        for (name, want) in verdicts {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), want, "{name}");
        }
        let heard = recognize(&read("71-ObjectAnimation-2.json"));
        assert!(matches!(&heard, Ok(Message::ObjectAnimation(a)) if (a.refr, a.event.as_str(), a.heard) == (0x10d4bf, "AddToInventory", Some(true))), "{heard:?}");
        // a client may send it
        assert_eq!(heard.as_ref().map(|m| validate(m, &mut ClientGuard::default(), 0)), Ok(Ok(())));
        let relayed = recognize(&read("70-RelayedActivation-9.json"));
        assert!(matches!(&relayed, Ok(Message::RelayedActivation(r)) if (r.target, r.event, r.name.as_ref().map(|n| n.as_str())) == (0x10d4bf, Some(skymp::SCRIPT_EVENT_ANIMATION), Some("AddToInventory"))), "{relayed:?}");
        // an animation with no mark and a relayed event with no name carry no key
        for name in ["71-ObjectAnimation-0.json", "70-RelayedActivation-6.json"] {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            let text = render(&m).unwrap_or_default();
            assert!(!text.contains("\"heard\"") && !text.contains("\"name\""), "{name}: {text}");
        }
    }

    /// SCHEMA_VERSION 80: a shown frame's fixtures. 75-13 is a guest's game
    /// reporting the turn its own copy of Bleak Falls Temple's first pillar
    /// (0xaa8cb) played, with the copy's graph state after it; 75-14 the
    /// same beside `forward`, which is a call of the sender's own script and
    /// carries no frame; 75-15 a frame cut short of the engine's size. 30-6
    /// is the server's send of that frame to the pillar's owner at the
    /// pillar's sequence; 30-7 the same with no sequence.
    #[test]
    fn shown_frame_fixtures_validate_as_named() {
        use wire_validate::{validate_server, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        let verdicts: [(&str, Result<(), Reject>); 5] = [
            ("75-ScriptCall-13.json", Ok(())),
            ("75-ScriptCall-14.json", Err(Reject::Range)),
            ("75-ScriptCall-15.json", Err(Reject::Range)),
            ("30-SpSnippet-6.json", Ok(())),
            ("30-SpSnippet-7.json", Err(Reject::Range)),
        ];
        for (name, want) in verdicts {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), want, "{name}");
        }
        let graph = "4e80010100000013005275696e7350757a7a6c6550696c6c617230312a0000000000";
        let call = recognize(&read("75-ScriptCall-13.json"));
        assert!(matches!(&call, Ok(Message::ScriptCall(c)) if (c.self_id, c.func.as_str(), c.graph.as_ref().map(|g| g.as_str())) == (0xaa8cb, "PlayAnimation", Some(graph))), "{call:?}");
        let snippet = recognize(&read("30-SpSnippet-6.json"));
        assert!(matches!(&snippet, Ok(Message::SpSnippet(s)) if (s.self_id, s.seq, s.graph.as_ref().map(|g| g.as_str())) == (0xaa8cb, Some(7), Some(graph))), "{snippet:?}");
        // a call and a snippet with no frame carry no key
        for name in ["75-ScriptCall-9.json", "30-SpSnippet-5.json"] {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert!(!render(&m).unwrap_or_default().contains("\"graph\""), "{name}: no frame, no key");
        }
    }

    /// SCHEMA_VERSION 40: the trigger entry's
    /// fixtures, shapes and refusals. 06-2 is c2's own player (0x14)
    /// entering Bleak Falls Temple's web 0x37281 (FXtriggerAmbFX on
    /// FXcobwebRoundWall01ACT), its report to the server; 06-3
    /// the same entry flagged a second activation, refused; 70-2 that entry
    /// relayed to the cell's host with the guest's figure 0xff000001 as the
    /// presser; 70-3 a relay naming event 3, which is none, refused. The
    /// activation fixtures 06-0, 06-1, 70-0 and 70-1 carry no entry and
    /// render none.
    #[test]
    fn trigger_entry_fixtures_validate_as_named() {
        use wire_validate::{validate, validate_server, ClientGuard, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        // the shape's verdict, and a client's (the relay is the server's,
        // which the transport refuses from a client by direction)
        type Verdict = (&'static str, Result<(), Reject>, Option<Result<(), Reject>>);
        let verdicts: [Verdict; 9] = [
            ("06-Activate-2.json", Ok(()), Some(Ok(()))),
            ("06-Activate-3.json", Err(Reject::Range), Some(Err(Reject::Range))),
            ("70-RelayedActivation-2.json", Ok(()), None),
            ("70-RelayedActivation-3.json", Err(Reject::Range), None),
            // SCHEMA_VERSION 60: a player's press of the
            // Sanctum keyhole 0x4e2b9 relayed to its host with the presser's record
            // (the claw 0x39647, one stack), and the same record on an entry
            ("70-RelayedActivation-4.json", Ok(()), None),
            ("70-RelayedActivation-5.json", Err(Reject::Range), None),
            // the one script channel's events (SCHEMA_VERSION 69): the
            // guest's sneak arrow (Iron Arrow 0x1397d, projectile 0x3be11)
            // hitting a training dummy 0x7f817 the host owns, sent to the
            // host as OnHit; two lockpicks 0xa the guest put in the chest
            // 0x371e9, OnItemAdded; and an OnHit carrying a count
            ("70-RelayedActivation-6.json", Ok(()), None),
            ("70-RelayedActivation-7.json", Ok(()), None),
            ("70-RelayedActivation-8.json", Err(Reject::Range), None),
        ];
        for (name, shape, from_client) in verdicts {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), shape, "{name}");
            if let Some(want) = from_client {
                assert_eq!(validate(&m, &mut ClientGuard::default(), 0), want, "{name}");
            }
        }
        match recognize(&read("06-Activate-2.json")) {
            Ok(Message::Activate(a)) => {
                assert_eq!((a.data.caster, a.data.target, a.data.is_second_activation, a.data.entry), (0x14, 0x37281, false, Some(skymp::ENTRY_ENTER)));
            }
            other => panic!("{other:?}"),
        }
        match recognize(&read("70-RelayedActivation-2.json")) {
            Ok(Message::RelayedActivation(r)) => assert_eq!((r.target, r.caster, r.entry), (0x37281, 0xff00_0001, Some(skymp::ENTRY_ENTER))),
            other => panic!("{other:?}"),
        }
        match recognize(&read("70-RelayedActivation-4.json")) {
            Ok(Message::RelayedActivation(r)) => {
                assert_eq!((r.target, r.caster, r.entry), (0x4e2b9, 0xff00_0001, None));
                let stacks: std::vec::Vec<(u32, u32)> =
                    r.presser_inventory.iter().flat_map(|i| i.entries.iter().map(|e| (e.base_id, e.count))).collect();
                assert_eq!(stacks, [(0x39647, 1)]);
            }
            other => panic!("{other:?}"),
        }
        for name in ["06-Activate-0.json", "06-Activate-1.json", "70-RelayedActivation-0.json", "70-RelayedActivation-1.json"] {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert!(matches!(&m, Message::Activate(a) if a.data.entry.is_none()) || matches!(&m, Message::RelayedActivation(r) if r.entry.is_none()), "{name}");
            assert!(!render(&m).unwrap_or_default().contains("\"entry\""), "{name}: an absent entry is no key");
        }
    }

    /// SCHEMA_VERSION 40: the serve's graph
    /// variables. 77-2 is Bleak Falls Temple's web 0x3758c served after its
    /// tear (its record at the web's first sequence, no view: the tear sets
    /// a variable and plays no event), its FXtriggerAmbFX with the two
    /// variables the pex declares (broken 2, myFX None; the properties'
    /// backing variables left out and the hash illustrative, since the
    /// server stores a record's values unread) and fToggleBlend 1.0 at
    /// sequence 1, the call's (49's server.log read, trigger-entry-static.md
    /// section 6); 77-3 the same serve naming fToggleBlend twice, refused.
    /// The record fixtures 77-0 and 77-1 carry no variables and render none.
    #[test]
    fn graph_var_fixtures_validate_as_named() {
        use wire_validate::{validate_server, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        let verdicts: [(&str, Result<(), Reject>); 2] = [("77-ScriptStateApply-2.json", Ok(())), ("77-ScriptStateApply-3.json", Err(Reject::Range))];
        for (name, want) in verdicts {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), want, "{name}");
        }
        match recognize(&read("77-ScriptStateApply-2.json")) {
            Ok(Message::ScriptStateApply(a)) => {
                assert_eq!((a.form_id, a.seq, a.event.is_none(), a.scripts.len()), (0x3758c, 1, true, 1));
                let vars = a.graph_vars.as_deref().unwrap_or_default();
                assert_eq!(vars.iter().map(|v| (v.name.as_str(), v.k, v.i, v.f, v.b, v.seq)).collect::<Vec<_>>(), vec![("fToggleBlend", 4, None, Some(1.0), None, 1)]);
            }
            other => panic!("{other:?}"),
        }
        for name in ["77-ScriptStateApply-0.json", "77-ScriptStateApply-1.json"] {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert!(matches!(&m, Message::ScriptStateApply(a) if a.graph_vars.is_none()), "{name}");
            assert!(!render(&m).unwrap_or_default().contains("\"graphVars\""), "{name}: no variables, no key");
        }
    }

    /// CraftReport 84 and the created forms (SCHEMA_VERSION 61). The ids are
    /// illustrative, none read from the files: 84-0 is a brew (two
    /// ingredients lost, a created potion gained under its template), 84-1 an
    /// enchant (a plain weapon and a filled soul gem lost, the weapon gained
    /// with its made enchantment, its charge and its name), 84-2 a disenchant
    /// (an enchanted weapon lost, its enchantment learned), 84-3 a report that
    /// names a session's own id as a gained base, refused at the wire.
    /// 28-SetInventory-2 is the record's answer to a brew and an enchant, the
    /// rows the C++ core writes back; 08-PutItem-2 puts a created potion in a
    /// container; 11-OnEquip-2 drinks one. Since SCHEMA_VERSION 62 each report
    /// carries its seq (84-n's is n + 1), and 28-SetInventory-3 is 28-2 as the
    /// answer to report 1 (its craftAck). Since SCHEMA_VERSION 63,
    /// 19-DropItem-2 to -4 are drops. Since SCHEMA_VERSION 66,
    /// 19-DropItem-5 is a drop of a stolen stack, its owner beside it.
    #[test]
    fn craft_fixtures_validate_as_named() {
        use wire_validate::{validate, validate_server, ClientGuard, Reject};
        let read = |name: &str| std::fs::read_to_string(fixtures_dir().join(name)).unwrap_or_default();
        type Verdict = (&'static str, Result<(), Reject>);
        let verdicts: [Verdict; 12] = [
            ("84-CraftReport-0.json", Ok(())),
            ("84-CraftReport-1.json", Ok(())),
            ("84-CraftReport-2.json", Ok(())),
            ("84-CraftReport-3.json", Err(Reject::Range)),
            ("28-SetInventory-2.json", Ok(())),
            ("28-SetInventory-3.json", Ok(())),
            ("08-PutItem-2.json", Ok(())),
            ("11-OnEquip-2.json", Ok(())),
            // SCHEMA_VERSION 63: a dropped brew by its template and definition, a
            // dropped weapon with its made enchantment, its charge and its name,
            // and a drop naming a session's own id as its base, refused at the wire
            ("19-DropItem-2.json", Ok(())),
            ("19-DropItem-3.json", Ok(())),
            ("19-DropItem-4.json", Err(Reject::Range)),
            // SCHEMA_VERSION 66: a dropped stack of 0x1397e whose owner is
            // the faction 0x28170
            ("19-DropItem-5.json", Ok(())),
        ];
        for (name, verdict) in verdicts {
            let m = recognize(&read(name)).unwrap_or_else(|e| panic!("{name}: {e}"));
            assert_eq!(validate_server(&m), verdict, "{name}");
            assert_eq!(validate(&m, &mut ClientGuard::default(), 0), verdict, "{name}");
        }
        match recognize(&read("84-CraftReport-0.json")) {
            Ok(Message::CraftReport(c)) => {
                assert_eq!((c.workbench, c.seq, c.lost.len(), c.gained.len()), (0xbe9a1, 1, 2, 1));
                let potion = c.gained.first().and_then(|e| e.created_base.clone()).unwrap_or_default();
                assert_eq!(potion.kind, skymp::CREATED_POTION);
                assert_eq!(potion.effects.iter().map(|e| (e.mgef, e.magnitude, e.duration)).collect::<Vec<_>>(), vec![(0x3eb15, 25.0, 0), (0x3eb01, 2.5, 30)]);
            }
            other => panic!("{other:?}"),
        }
        match recognize(&read("28-SetInventory-3.json")) {
            Ok(Message::SetInventory(s)) => assert_eq!((s.craft_ack, s.inventory.entries.len()), (Some(1), 4)),
            other => panic!("{other:?}"),
        }
        match recognize(&read("84-CraftReport-2.json")) {
            Ok(Message::CraftReport(c)) => assert_eq!((c.gained.len(), c.learned_enchantments.to_vec()), (0, vec![0x4605a])),
            other => panic!("{other:?}"),
        }
        // a stack without the created keys (a 60 peer's, every recorded
        // session's) reads them as none, and renders none back
        let older = r#"{"t":28,"inventory":{"entries":[{"baseId":77495,"count":1,"health":1.5}]}}"#;
        match recognize(older) {
            Ok(Message::SetInventory(s)) => {
                let e = s.inventory.entries.first().cloned().unwrap_or_default();
                assert!(e.created_base.is_none() && e.created_enchantment.is_none() && e.created_poison.is_none());
                assert!(s.craft_ack.is_none());
            }
            other => panic!("{other:?}"),
        }
        assert!(!render(&recognize(older).unwrap_or_else(|e| panic!("{e}"))).unwrap_or_default().contains("created"));
    }

    #[test]
    fn every_skymp_type_has_a_json_form() {
        macro_rules! each {
            ($($t:literal $name:ident),*) => {
                $(
                    let m = Message::$name(skymp::$name::default());
                    let text = render(&m).unwrap_or_default();
                    assert_eq!(recognize(&text).as_ref().map(Message::msg_type), Ok(Some($t)), "{}", stringify!($name));
                )*
            };
        }
        skymp_family!(each);
    }
}
