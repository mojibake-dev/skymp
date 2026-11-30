//! An NPC's AI variables (ADR-062's SetAV row as amended; ADR-068
//! rung 4's state rows). ADR-062 left an NPC's actor values to the game that
//! simulates it ("hosted state (NPCs, R2): covered for NPCs"), which holds
//! while one game does. The ten AI variables, Variable01 to Variable10, are
//! the values its packages' and idles' conditions test (a webbed actor's sit
//! runs while GetActorValue(Variable03) != 5; WebIdleExit plays only while
//! it is 5), and a script on the simulating game sets them. When another
//! game comes to simulate the NPC (a scene's claim, a cell's new host) its
//! engine held none of them, so its conditions read another state.
//!
//! So Actor.SetActorValue is a state row kept as the NPC's record (wire-rules
//! natives `Keep::Record(RecordKind::AiVariables)`, the owner step judging
//! the reporter its simulator): this rule takes one reported call, records
//! an AI variable's value on the NPC's change form and names the applier the
//! other seats run, SetActorValue with the variable's own spelling, so every
//! copy holds the value and the next simulator's conditions read it. Any
//! other actor value the call names is not recorded: it ran on the
//! simulator, as before. A value equal to the record's is folded: nothing is
//! written or relayed. Refusal, logged by name: E_AIVAR_VALUE, a value that
//! is not finite or outside the engine's float. R2: the simulator's engine
//! set the value; it is bounded, never judged.

/// The AI variables, by their index: Variable01 is 1, Variable10 is 10.
pub const NAMES: [&str; 10] = [
    "Variable01", "Variable02", "Variable03", "Variable04", "Variable05", "Variable06", "Variable07", "Variable08", "Variable09", "Variable10",
];

/// One AI variable's value on the record.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Value {
    /// The variable, 1 to 10.
    pub index: u8,
    /// Its value, the engine's float.
    pub value: f32,
}

/// The rule's word on one reported SetActorValue.
#[derive(Debug, Clone, PartialEq)]
pub enum Verdict {
    /// The record's value of the variable now: write it, relay it.
    Recorded(Value),
    /// The record holds that value already.
    Folded,
    /// The actor value is no AI variable: nothing is recorded.
    NotAiVariable,
    /// E_AIVAR_VALUE, and why.
    Refuse(String),
}

/// The AI variable an actor value's name names, 1 to 10; None for any other
/// actor value. Papyrus compares the names without case.
#[must_use]
pub fn index_of(name: &str) -> Option<u8> {
    NAMES.iter().position(|n| n.eq_ignore_ascii_case(name)).and_then(|i| i.checked_add(1)).and_then(|i| u8::try_from(i).ok())
}

/// The variable's own spelling, the applier's argument; None outside 1 to 10.
#[must_use]
pub fn name_of(index: u8) -> Option<&'static str> {
    usize::from(index).checked_sub(1).and_then(|i| NAMES.get(i)).copied()
}

/// One reported SetActorValue(asValueName, afValue) against the NPC's
/// recorded AI variables.
#[must_use]
pub fn judge(record: &[Value], name: &str, value: f64) -> Verdict {
    let Some(index) = index_of(name) else {
        return Verdict::NotAiVariable;
    };
    if !value.is_finite() || value.abs() > f64::from(f32::MAX) {
        return Verdict::Refuse(format!("{name} set to {value}, outside the engine's float"));
    }
    #[allow(clippy::as_conversions, clippy::cast_possible_truncation)] // within f32's range, checked above
    let value = value as f32;
    if record.iter().any(|v| v.index == index && v.value.to_bits() == value.to_bits()) {
        return Verdict::Folded;
    }
    Verdict::Recorded(Value { index, value })
}

/// The record after a recorded value: the variable's value replaced or
/// added, the variables in their order.
#[must_use]
pub fn merge(record: &[Value], recorded: Value) -> Vec<Value> {
    let mut out: Vec<Value> = record.iter().copied().filter(|v| v.index != recorded.index).collect();
    out.push(recorded);
    out.sort_by_key(|v| v.index);
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_ten_variables_are_named_without_case_and_nothing_else_is() {
        assert_eq!(index_of("Variable03"), Some(3));
        assert_eq!(index_of("variable10"), Some(10));
        assert_eq!(index_of("VARIABLE01"), Some(1));
        for other in ["Variable00", "Variable11", "Variable3", "Health", "Aggression", "", "Variable03 "] {
            assert_eq!(index_of(other), None, "{other}");
        }
        assert_eq!((name_of(3), name_of(10), name_of(0), name_of(11)), (Some("Variable03"), Some("Variable10"), None, None));
    }

    // a web's destroyed branch: SetAV("Variable03", 5) on the actor it held,
    // the value WebIdleExit's condition reads on whichever game runs the exit
    #[test]
    fn a_variable_is_recorded_and_an_equal_value_folded() {
        assert_eq!(judge(&[], "Variable03", 5.0), Verdict::Recorded(Value { index: 3, value: 5.0 }));
        let record = [Value { index: 3, value: 5.0 }];
        assert_eq!(judge(&record, "variable03", 5.0), Verdict::Folded);
        assert_eq!(judge(&record, "Variable03", 1.0), Verdict::Recorded(Value { index: 3, value: 1.0 }));
        assert_eq!(judge(&record, "Variable01", 1.0), Verdict::Recorded(Value { index: 1, value: 1.0 }));
    }

    #[test]
    fn any_other_actor_value_is_not_recorded() {
        assert_eq!(judge(&[], "Aggression", 0.0), Verdict::NotAiVariable);
        assert_eq!(judge(&[], "Health", f64::NAN), Verdict::NotAiVariable);
    }

    #[test]
    fn a_value_outside_the_engines_float_is_refused() {
        for bad in [f64::NAN, f64::INFINITY, f64::NEG_INFINITY, f64::MAX] {
            assert!(matches!(judge(&[], "Variable03", bad), Verdict::Refuse(_)), "{bad}");
        }
    }

    #[test]
    fn a_merge_replaces_the_variable_and_keeps_the_order() {
        let record = [Value { index: 1, value: 1.0 }, Value { index: 3, value: 2.0 }];
        assert_eq!(
            merge(&record, Value { index: 3, value: 5.0 }),
            [Value { index: 1, value: 1.0 }, Value { index: 3, value: 5.0 }]
        );
        assert_eq!(
            merge(&record, Value { index: 2, value: 7.0 }),
            [Value { index: 1, value: 1.0 }, Value { index: 2, value: 7.0 }, Value { index: 3, value: 2.0 }]
        );
    }
}
