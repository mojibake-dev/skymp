//! The script shapes a world object is known by (ADR-063: a content-specific
//! case is a missing rule, so no script's or property's name sits in code).
//! One table holds them, the server's `scriptShapes` setting: each row names
//! the properties and states one attached script's class chain carries, and
//! a row may say what a script of that shape goes back to when the object
//! has done its one-time work for one player and another, whose record says
//! it lacks what the object gives, needs it again (a word wall's word script
//! back to its empty state with its learned flag cleared, its listener back
//! to listening). The server matches a script of an object's record by the
//! property names its record (the VMAD) gives it: a row naming properties
//! matches a script carrying every one of them, the row naming the most
//! winning; a row naming none matches a script whose record names no
//! property, when one of its states is the script's recorded state. The row's put-back applies to
//! a script standing in the state it leaves (`from`).

use serde::Deserialize;

use crate::clock::SettingsError;

/// The most variables one script's put-back sets (ScriptStateOverride's
/// bound on a script's `vars`).
pub const MAX_PUT_BACK_VARS: usize = 16;

/// One variable a put-back sets, by the name the script's chain declares,
/// with exactly one value.
#[derive(Debug, Clone, PartialEq, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Var {
    /// The variable's name as the chain declares it (an auto property's
    /// backing variable is `::<name>_var`).
    pub name: String,
    /// A bool's value.
    #[serde(default)]
    pub bool: Option<bool>,
    /// An int's value.
    #[serde(default)]
    pub int: Option<i32>,
    /// A float's value.
    #[serde(default)]
    pub float: Option<f32>,
}

/// The value a put-back's variable takes, by the override's kinds (3 int, 4
/// float, 5 bool).
#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Value {
    /// Kind 3.
    Int(i32),
    /// Kind 4.
    Float(f32),
    /// Kind 5.
    Bool(bool),
}

impl Var {
    /// Its one value; none when it names none or more than one.
    #[must_use]
    pub fn value(&self) -> Option<Value> {
        match (self.bool, self.int, self.float) {
            (Some(b), None, None) => Some(Value::Bool(b)),
            (None, Some(i), None) => Some(Value::Int(i)),
            (None, None, Some(f)) => Some(Value::Float(f)),
            _ => None,
        }
    }
}

/// What a script of a row's shape goes back to: from the state `from` to the
/// state `to` ("" the empty state), with `vars` set.
#[derive(Debug, Clone, PartialEq, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct PutBack {
    /// The state the script leaves.
    pub from: String,
    /// The state it goes to.
    pub to: String,
    /// The variables it sets.
    #[serde(default)]
    pub vars: Vec<Var>,
}

#[derive(Debug, Clone, PartialEq, Deserialize)]
#[serde(rename_all = "camelCase", deny_unknown_fields)]
struct Row {
    shape: String,
    #[serde(default)]
    properties: Vec<String>,
    #[serde(default)]
    states: Vec<String>,
    #[serde(default)]
    put_back: Option<PutBack>,
}

/// The table, as the setting gives it.
#[derive(Debug, Clone, Default, PartialEq)]
pub struct ScriptShapes {
    rows: Vec<Row>,
}

impl ScriptShapes {
    /// The `scriptShapes` setting: an array of rows. A row's shape is named,
    /// its properties and states each named once, and a put-back's variables
    /// each named once with exactly one value, at most
    /// [`MAX_PUT_BACK_VARS`].
    pub fn from_json(text: &str) -> Result<Self, SettingsError> {
        let rows: Vec<Row> = serde_json::from_str(text).map_err(|e| SettingsError(format!("scriptShapes: {e}")))?;
        for row in &rows {
            if row.shape.is_empty() {
                return Err(SettingsError("scriptShapes: a row with no shape".to_owned()));
            }
            if row.properties.iter().chain(&row.states).any(String::is_empty) {
                return Err(SettingsError(format!("scriptShapes: {}: an empty property or state", row.shape)));
            }
            let Some(back) = &row.put_back else { continue };
            if back.vars.len() > MAX_PUT_BACK_VARS {
                return Err(SettingsError(format!("scriptShapes: {}: {} variables, at most {MAX_PUT_BACK_VARS}", row.shape, back.vars.len())));
            }
            for (i, var) in back.vars.iter().enumerate() {
                if var.name.is_empty() || var.name.contains('\0') || var.value().is_none() {
                    return Err(SettingsError(format!("scriptShapes: {}: variable {i} needs a name and exactly one of bool, int, float", row.shape)));
                }
                if back.vars.iter().take(i).any(|v| v.name.eq_ignore_ascii_case(&var.name)) {
                    return Err(SettingsError(format!("scriptShapes: {}: variable {} twice", row.shape, var.name)));
                }
            }
        }
        Ok(Self { rows })
    }

    /// The put-back of one script of an object's record, by the property
    /// names its record gives it and its recorded state: its row's, when
    /// the script stands in the state the row's put-back leaves; none when
    /// no row with a put-back matches, or the script stands elsewhere.
    #[must_use]
    pub fn put_back(&self, properties: &[String], state: &str) -> Option<&PutBack> {
        let carries = |name: &String| properties.iter().any(|p| p.eq_ignore_ascii_case(name));
        let by_properties = self
            .rows
            .iter()
            .filter(|r| !r.properties.is_empty() && r.properties.iter().all(carries))
            .max_by_key(|r| r.properties.len());
        let row = by_properties.or_else(|| {
            self.rows.iter().find(|r| {
                properties.is_empty() && r.properties.is_empty() && r.put_back.is_some() && r.states.iter().any(|s| s.eq_ignore_ascii_case(state))
            })
        })?;
        row.put_back.as_ref().filter(|b| b.from.eq_ignore_ascii_case(state))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const SHAPES: &str = r#"[
      {"shape": "pillar", "properties": ["initialState", "solveState"],
       "states": ["busy", "position01", "position02", "position03"]},
      {"shape": "wordwall", "properties": ["myWord01", "wordWall01", "lookTargetWord01"],
       "states": ["done"],
       "putBack": {"from": "done", "to": "",
                   "vars": [{"name": "::wordLearned_var", "bool": false}, {"name": "iInTrigger", "int": 0}]}},
      {"shape": "wordwall-listener", "properties": [], "states": ["listening", "done"],
       "putBack": {"from": "done", "to": "listening", "vars": []}}
    ]"#;

    fn names(list: &[&str]) -> Vec<String> {
        list.iter().map(|s| (*s).to_owned()).collect()
    }

    #[test]
    fn a_word_script_in_done_goes_back_to_the_empty_state_with_its_variables() {
        let shapes = ScriptShapes::from_json(SHAPES).unwrap_or_default();
        // a word script's record: its words, its walls, its look targets
        let word_script = names(&["myWord01", "myWord02", "WORDWALL01", "lookTargetWord01", "shoutGlobal"]);
        let back = shapes.put_back(&word_script, "Done");
        assert_eq!(back.map(|b| b.to.as_str()), Some(""));
        assert_eq!(
            back.map(|b| b.vars.iter().map(|v| (v.name.as_str(), v.value())).collect::<Vec<_>>()),
            Some(vec![("::wordLearned_var", Some(Value::Bool(false))), ("iInTrigger", Some(Value::Int(0)))])
        );
        // not fired: standing elsewhere, nothing
        assert_eq!(shapes.put_back(&word_script, ""), None);
    }

    #[test]
    fn a_script_no_property_row_matches_goes_by_its_recorded_state() {
        let shapes = ScriptShapes::from_json(SHAPES).unwrap_or_default();
        // a listener's record names no property
        assert_eq!(shapes.put_back(&[], "done").map(|b| b.to.as_str()), Some("listening"));
        // a DLC listener has no done state: still listening, nothing
        assert_eq!(shapes.put_back(&[], "listening"), None);
        // a state no row names
        assert_eq!(shapes.put_back(&[], "busy"), None);
        // a pillar matches its row, which puts nothing back
        assert_eq!(shapes.put_back(&names(&["initialState", "solveState"]), "busy"), None);
        // a script carrying a part of a row's properties is neither that
        // row's nor a listener's
        assert_eq!(shapes.put_back(&names(&["myWord01"]), "done"), None);
    }

    #[test]
    fn a_malformed_table_is_refused_by_what_it_lacks() {
        let refused = |text: &str| ScriptShapes::from_json(text).err().map(|e| e.0);
        assert_eq!(ScriptShapes::from_json("[]"), Ok(ScriptShapes::default()));
        assert_eq!(refused(r#"[{"shape": ""}]"#), Some("scriptShapes: a row with no shape".to_owned()));
        assert_eq!(refused(r#"[{"shape": "a", "states": [""]}]"#), Some("scriptShapes: a: an empty property or state".to_owned()));
        assert_eq!(
            refused(r#"[{"shape": "a", "putBack": {"from": "x", "to": "", "vars": [{"name": "v", "bool": true, "int": 1}]}}]"#),
            Some("scriptShapes: a: variable 0 needs a name and exactly one of bool, int, float".to_owned())
        );
        assert_eq!(
            refused(r#"[{"shape": "a", "putBack": {"from": "x", "to": "", "vars": [{"name": "v", "int": 1}, {"name": "V", "int": 2}]}}]"#),
            Some("scriptShapes: a: variable V twice".to_owned())
        );
        let seventeen: Vec<String> = (0..17).map(|i| format!(r#"{{"name": "v{i}", "int": 0}}"#)).collect();
        assert_eq!(
            refused(&format!(r#"[{{"shape": "a", "putBack": {{"from": "x", "to": "", "vars": [{}]}}}}]"#, seventeen.join(","))),
            Some("scriptShapes: a: 17 variables, at most 16".to_owned())
        );
        assert!(refused(r#"[{"shape": "a", "colour": 1}]"#).is_some());
        assert!(refused("{}").is_some());
    }
}
