//! difftest: the C++ core is the oracle for behavior we are not changing
//! (ADR-010). In M1 the comparison is between two whole stacks, run from the
//! same world (ADR-019):
//!
//! - legacy: the last RakNet server image and the C++ fakeclient;
//! - wire: the bridged server and the Rust fakeclient.
//!
//! A session (YAML under `sessions/`) is a list of timed steps per client,
//! each a fakeclient script line: `move` (an UpdateMovement at the spawn
//! plus an offset) or `send` (SkyMP JSON as the client's networking service
//! would send it). Each stack runs one fakeclient process per client, in
//! declared order, a fixed gap apart (or at a client's own `start_ms` after
//! the first client's start), and the clients' event lines are
//! normalized and diffed: whether each logged in and where it spawned, its
//! exit code, what it sent, and the multiset of messages it received, with
//! every form index renamed to the id of the form it names (the client's
//! CreateActor pairs them): an index is allocation order, not identity, and
//! the legacy image allocates its own. The
//! relays whose count depends on timing (UpdateMovement, UpdateAnimation,
//! UpdateAnimVariables by default) compare as "received at least one".
//! A session may declare divergences: the messages one client receives
//! that match a pattern (every field the pattern names, equal; the rest
//! free), counted on each stack, with the reason. Declarations apply legacy
//! against wire only and are reviewed like validator changes; one that
//! stops occurring as declared is itself a difference, so it cannot outlive
//! its cause. Divergences every client of every session shows are declared
//! A declaration may name per-field tolerances (`within: {"data.health": 0.001}`)
//! for the numbers the server takes from its own clock, which no replay
//! reproduces to the digit; every other field matches exactly.
//! once, in `divergences.yaml` (compiled in), and apply to each client.
//!
//! Environment: `DIFFTEST_LEGACY_FAKECLIENT` (or the older
//! `DIFFTEST_FAKECLIENT`) and `DIFFTEST_LEGACY_ADDR` (default
//! 127.0.0.1:7777) name the legacy stack; `DIFFTEST_WIRE_FAKECLIENT` and
//! `DIFFTEST_WIRE_ADDR` (default 127.0.0.1:7778) the wire stack;
//! `DIFFTEST_PASSWORD` and `DIFFTEST_CLIENT_GAP_MS` (default 1500) apply to
//! both. With one stack named, it runs twice and diffs against itself, which
//! proves the session is deterministic; that is only meaningful if the
//! server's world is restored between the runs. Exit 0 identical, 1
//! different, 2 a driver failed.

use std::collections::{BTreeMap, BTreeSet};
use std::io::Read;
use std::path::{Path, PathBuf};
use std::process::{ChildStdout, Command, Stdio};
use std::thread::JoinHandle;
use std::time::{Duration, Instant};

use serde::Deserialize;
use serde_json::{json, Value};

/// One session.
#[derive(Debug, Deserialize)]
struct Session {
    id: String,
    /// Client name to its options, in run order.
    clients: indexmap::IndexMap<String, ClientOpts>,
    /// MsgTypes compared as presence only.
    #[serde(default = "default_volatile")]
    volatile: Vec<u8>,
    steps: Vec<Step>,
    /// Expected differences between the legacy and the wire stack.
    #[serde(default)]
    divergences: Vec<Divergence>,
    /// Sends the wire client's own transport refuses before they leave.
    #[serde(default)]
    refusals: Vec<Refusal>,
}

/// A send the wire client's own transport refuses before it leaves (a
/// server-to-client type sent from a client, E_TX_DIRECTION), which the
/// legacy client sends: on the legacy stack `client` sent MsgType `t` once
/// more than on the wire stack, and on the wire stack it reported `error`
/// once, for `reason`. Set aside only when both hold; a declared refusal
/// that did not occur so is a difference.
#[derive(Debug, Clone, Deserialize)]
struct Refusal {
    client: String,
    t: i64,
    error: String,
    reason: String,
}

impl Refusal {
    /// Sets this refusal aside in one client's two summaries: the legacy
    /// send counted one lower and the wire's error taken out, when the
    /// legacy count is the wire's plus one and the wire reported the error.
    fn set_aside(&self, legacy: &mut Value, wire: &mut Value) -> bool {
        let t = self.t.to_string();
        let sent = |v: &Value| v.get("sent").and_then(|s| s.get(&t)).and_then(Value::as_u64).unwrap_or(0);
        let (n, m) = (sent(legacy), sent(wire));
        let at = wire
            .get("errors")
            .and_then(Value::as_array)
            .and_then(|errors| errors.iter().position(|e| e.as_str() == Some(self.error.as_str())));
        let Some(at) = at else { return false };
        if n != m.saturating_add(1) {
            return false;
        }
        if let Some(errors) = wire.get_mut("errors").and_then(Value::as_array_mut) {
            errors.remove(at);
        }
        if let Some(counts) = legacy.get_mut("sent").and_then(Value::as_object_mut) {
            if m == 0 {
                counts.remove(&t);
            } else {
                counts.insert(t, json!(m));
            }
        }
        true
    }
}

/// Messages one client receives that match `msg`, `legacy` times on the
/// legacy stack and `wire` times on the wire stack in all, for `reason`.
#[derive(Debug, Clone, Deserialize)]
struct Divergence {
    client: String,
    /// A pattern: every field it names must be equal (recursively for
    /// objects, in canonical form); fields it leaves out are free.
    msg: Value,
    legacy: i64,
    wire: i64,
    reason: String,
    /// Tolerances by dotted field path (`"data.health": 0.001`): a number the
    /// pattern names at such a path matches a received one within that
    /// bound. For the numbers the server takes from its own clock (a
    /// stream's counted gap between two reports), which no replay
    /// reproduces to the digit: a T2 run on a loaded host read
    /// 0.94792 where a quiet one had read 0.94784.
    #[serde(default)]
    within: BTreeMap<String, f64>,
}

impl Divergence {
    fn key(&self) -> String {
        canonical(&self.msg).to_string()
    }

    /// The received messages (canonical JSON text, as `normalize` lists
    /// them) this declaration covers, its `"{{created:<baseId>}}"` strings
    /// resolved through that client's `created` table first (the id the
    /// stack's generator gave a drop or a placement, which the fakeclient
    /// resolved the same way when it sent).
    fn matching<'a>(&self, received: &'a BTreeMap<String, i64>, created: Option<&Value>) -> Vec<&'a String> {
        let want = canonical(&resolve_created(&self.msg, created));
        received
            .keys()
            .filter(|text| serde_json::from_str::<Value>(text).is_ok_and(|got| covers_within(&want, &got, "", &self.within)))
            .collect()
    }
}

/// Every string `"{{created:<baseId>}}"` in `v` replaced by the number the
/// client's `created` table (base id as a decimal string to form id) holds
/// for it; a base the table lacks keeps the string, so the declaration then
/// matches nothing and reads "did not occur as declared".
fn resolve_created(v: &Value, created: Option<&Value>) -> Value {
    match v {
        Value::Array(a) => Value::Array(a.iter().map(|x| resolve_created(x, created)).collect()),
        Value::Object(o) => Value::Object(o.iter().map(|(k, x)| (k.clone(), resolve_created(x, created))).collect()),
        Value::String(text) => text
            .strip_prefix("{{created:")
            .and_then(|rest| rest.strip_suffix("}}"))
            .and_then(|base| created.and_then(|c| c.get(base.trim())).cloned())
            .unwrap_or_else(|| v.clone()),
        other => other.clone(),
    }
}

/// True when every field of `want` is in `got` with an equal value (objects
/// recursively), and every element of a `want` array is covered by some
/// element of the `got` array ("an inventory holding this item"); scalars
/// compare whole. The tests' shape; the matcher itself goes through
/// [`covers_within`] with a declaration's tolerances.
#[cfg(test)]
fn covers(want: &Value, got: &Value) -> bool {
    covers_within(want, got, "", &BTreeMap::new())
}

/// [`covers`] with tolerances: a numeric leaf at a dotted `path` named in
/// `within` matches when the two numbers lie within the bound (an array's
/// elements share their array's path); every other scalar compares whole.
fn covers_within(want: &Value, got: &Value, path: &str, within: &BTreeMap<String, f64>) -> bool {
    match (want, got) {
        (Value::Object(w), Value::Object(g)) => w.iter().all(|(k, v)| {
            let child = if path.is_empty() { k.clone() } else { format!("{path}.{k}") };
            g.get(k).is_some_and(|gv| covers_within(v, gv, &child, within))
        }),
        (Value::Array(w), Value::Array(g)) => w.iter().all(|wv| g.iter().any(|gv| covers_within(wv, gv, path, within))),
        (Value::Number(w), Value::Number(g)) => match within.get(path) {
            Some(eps) => match (w.as_f64(), g.as_f64()) {
                (Some(a), Some(b)) => (a - b).abs() <= *eps,
                _ => want == got,
            },
            None => want == got,
        },
        _ => want == got,
    }
}

/// The divergences every client of every session shows: `divergences.yaml`.
const COMMON_DIVERGENCES: &str = include_str!("../divergences.yaml");

/// A common divergence: a [`Divergence`] for every client. `wire_per_other_client`
/// adds that many on the wire for each other client of the session: a word each
/// client hears once for every other player it sees (a figure's own globals at
/// sight, MpActor::SendFigureGlobalsTo).
#[derive(Debug, Deserialize)]
struct CommonDivergence {
    msg: Value,
    legacy: i64,
    wire: i64,
    #[serde(default)]
    wire_per_other_client: i64,
    reason: String,
}

#[derive(Debug, Deserialize)]
struct CommonFile {
    divergences: Vec<CommonDivergence>,
}

/// The session's own declarations and the common ones, one per client. A
/// session's own declaration of a message for a client stands in for the
/// common one of that message (a client that saw fewer of the others than the
/// common count names: one logged in after another left).
fn declarations(s: &Session) -> Result<Vec<Divergence>, DiffError> {
    let common: CommonFile =
        serde_saphyr::from_str(COMMON_DIVERGENCES).map_err(|e| DiffError::Session(format!("divergences.yaml: {e}")))?;
    let mut all = s.divergences.clone();
    let names: Vec<String> = clients(s)?.into_iter().map(|(client, _)| client).collect();
    let others = i64::try_from(names.len().saturating_sub(1)).unwrap_or(i64::MAX);
    for client in names {
        for c in common.divergences.iter().filter(|c| !s.divergences.iter().any(|d| d.client == client && d.msg == c.msg)) {
            let wire = others.checked_mul(c.wire_per_other_client).and_then(|n| n.checked_add(c.wire));
            let Some(wire) = wire.filter(|w| {
                *w != c.legacy && c.legacy >= 0 && c.wire >= 0 && c.wire_per_other_client >= 0 && !c.reason.trim().is_empty()
            }) else {
                return Err(DiffError::Session(format!("divergences.yaml: {} needs differing counts >= 0 and a reason", canonical(&c.msg))));
            };
            all.push(Divergence {
                client: client.clone(),
                msg: c.msg.clone(),
                legacy: c.legacy,
                wire,
                reason: c.reason.clone(),
                within: BTreeMap::new(),
            });
        }
    }
    Ok(all)
}

fn default_volatile() -> Vec<u8> {
    vec![2, 3, 24]
}

#[derive(Debug, Clone, Deserialize)]
struct ClientOpts {
    profile_id: i64,
    /// When the client starts, ms after the session's first client started
    /// (a character's return after its own
    /// departure is its profile again in a later client, once the first has
    /// left); absent, the stack's gap after the client before it. Clients
    /// still start in declared order, so at load a start before an earlier
    /// client's own, a first client's other than 0 and one past
    /// `MAX_START_MS` are refused.
    #[serde(default)]
    start_ms: Option<u64>,
}

/// The latest a client may start, ms after the first: a session runs in
/// minutes, not hours.
const MAX_START_MS: u64 = 600_000;

/// One script line for one client.
#[derive(Debug, Deserialize)]
struct Step {
    client: String,
    #[serde(default)]
    at_ms: u64,
    #[serde(default)]
    r#move: Option<Value>,
    #[serde(default)]
    send: Option<Value>,
    #[serde(default)]
    reliable: Option<bool>,
}

#[derive(Debug, thiserror::Error)]
enum DiffError {
    #[error("session: {0}")]
    Session(String),
    #[error("io: {0}")]
    Io(String),
    #[error("{0} stack: {1}")]
    Driver(&'static str, String),
}

/// A stack: a fakeclient binary and the server it talks to.
#[derive(Debug, Clone)]
struct Stack {
    name: &'static str,
    fakeclient: PathBuf,
    host: String,
    port: u16,
    password: Option<String>,
    gap: Duration,
}

fn env_stack(name: &'static str, bin_vars: &[&str], addr_var: &str, default_addr: &str) -> Result<Option<Stack>, DiffError> {
    let Some(bin) = bin_vars.iter().find_map(std::env::var_os) else {
        return Ok(None);
    };
    let addr = std::env::var(addr_var).unwrap_or_else(|_| default_addr.to_string());
    let (host, port) = addr
        .rsplit_once(':')
        .and_then(|(h, p)| p.parse::<u16>().ok().map(|p| (h.to_string(), p)))
        .ok_or_else(|| DiffError::Session(format!("{addr_var}={addr} is not host:port")))?;
    let gap = std::env::var("DIFFTEST_CLIENT_GAP_MS")
        .ok()
        .and_then(|v| v.parse::<u64>().ok())
        .unwrap_or(1500);
    Ok(Some(Stack {
        name,
        fakeclient: PathBuf::from(bin),
        host,
        port,
        password: std::env::var("DIFFTEST_PASSWORD").ok().filter(|p| !p.is_empty()),
        gap: Duration::from_millis(gap),
    }))
}

fn load_session(path: &Path) -> Result<Session, DiffError> {
    let text = std::fs::read_to_string(path).map_err(|e| DiffError::Io(format!("{}: {e}", path.display())))?;
    let s: Session = serde_saphyr::from_str(&text).map_err(|e| DiffError::Session(e.to_string()))?;
    for st in &s.steps {
        if !s.clients.contains_key(st.client.as_str()) {
            return Err(DiffError::Session(format!("step for unknown client {}", st.client)));
        }
        if st.r#move.is_some() == st.send.is_some() {
            return Err(DiffError::Session(format!("a step for {} needs exactly one of move, send", st.client)));
        }
    }
    let mut latest: u64 = 0;
    for (i, (name, opts)) in s.clients.iter().enumerate() {
        let Some(at) = opts.start_ms else { continue };
        if i == 0 && at != 0 {
            return Err(DiffError::Session(format!("{name}'s start_ms {at}: the first client starts at 0")));
        }
        if at > MAX_START_MS {
            return Err(DiffError::Session(format!("{name}'s start_ms {at} is past ten minutes ({MAX_START_MS})")));
        }
        if at < latest {
            return Err(DiffError::Session(format!("{name}'s start_ms {at} is before an earlier client's {latest}: clients start in declared order")));
        }
        latest = at;
    }
    for d in &s.divergences {
        if !s.clients.contains_key(d.client.as_str()) {
            return Err(DiffError::Session(format!("divergence for unknown client {}", d.client)));
        }
        if d.legacy == d.wire || d.legacy < 0 || d.wire < 0 {
            return Err(DiffError::Session(format!("divergence {} for {}: counts must differ and be >= 0", d.key(), d.client)));
        }
        if d.reason.trim().is_empty() {
            return Err(DiffError::Session(format!("divergence {} for {} has no reason", d.key(), d.client)));
        }
    }
    for r in &s.refusals {
        if !s.clients.contains_key(r.client.as_str()) {
            return Err(DiffError::Session(format!("refusal for unknown client {}", r.client)));
        }
        if !(0..=255).contains(&r.t) || r.error.trim().is_empty() || r.reason.trim().is_empty() {
            return Err(DiffError::Session(format!("refusal of MsgType {} for {} needs a MsgType 0 to 255, its error and a reason", r.t, r.client)));
        }
    }
    Ok(s)
}

fn clients(s: &Session) -> Result<Vec<(String, ClientOpts)>, DiffError> {
    Ok(s.clients.iter().map(|(name, opts)| (name.clone(), opts.clone())).collect())
}

fn script(s: &Session, client: &str) -> String {
    let mut out = String::new();
    for st in s.steps.iter().filter(|st| st.client == client) {
        let mut line = serde_json::Map::new();
        line.insert("at_ms".into(), json!(st.at_ms));
        if let Some(m) = &st.r#move {
            line.insert("move".into(), m.clone());
        }
        if let Some(m) = &st.send {
            line.insert("send".into(), m.clone());
        }
        if let Some(r) = st.reliable {
            line.insert("reliable".into(), Value::Bool(r));
        }
        out.push_str(&Value::Object(line).to_string());
        out.push('\n');
    }
    out
}

/// Run every client of the session on one stack; event lines per client.
/// A client prints its event lines from the thread that runs its script, and
/// a write to a full pipe blocks (Linux's holds 65,536 bytes, pipe(7)), so
/// each client's stdout is read on a thread of its own from its spawn on.
/// Read one after the other, as they once were, rung 5's logins
/// of about 91 KB stalled c1 for the rest of the gap and c2 until c1 had
/// exited, so c2 acted only after c1 had left (seen in one
/// branch's T2). The clients' stderr goes to /dev/null: stdout is each
/// one's only pipe.
fn run_stack(stack: &Stack, s: &Session, tag: &str) -> Result<BTreeMap<String, (i32, Vec<Value>)>, DiffError> {
    let dir = std::env::temp_dir().join(format!("difftest-{}-{}-{tag}", std::process::id(), stack.name));
    std::fs::create_dir_all(&dir).map_err(|e| DiffError::Io(e.to_string()))?;
    let mut children = Vec::new();
    let first = Instant::now();
    for (i, (name, opts)) in clients(s)?.into_iter().enumerate() {
        if let Some(at) = opts.start_ms {
            // its own start after the first client's
            if let Some(due) = first.checked_add(Duration::from_millis(at)) {
                std::thread::sleep(due.saturating_duration_since(Instant::now()));
            }
        } else if i > 0 {
            std::thread::sleep(stack.gap);
        }
        let path = dir.join(format!("{name}.jsonl"));
        std::fs::write(&path, script(s, &name)).map_err(|e| DiffError::Io(e.to_string()))?;
        let mut cmd = Command::new(&stack.fakeclient);
        cmd.args(["--host", &stack.host, "--port", &stack.port.to_string(), "--profile-id", &opts.profile_id.to_string(), "--settle-ms", "2000"])
            .arg("--script")
            .arg(&path)
            .stdout(Stdio::piped())
            .stderr(Stdio::null());
        if let Some(p) = &stack.password {
            cmd.args(["--password", p]);
        }
        let mut child = cmd
            .spawn()
            .map_err(|e| DiffError::Driver(stack.name, format!("spawn {}: {e}", stack.fakeclient.display())))?;
        let stdout = drain(child.stdout.take()).map_err(|e| DiffError::Driver(stack.name, format!("{name}'s stdout reader: {e}")))?;
        children.push((name, child, stdout));
    }
    let mut out = BTreeMap::new();
    for (name, mut child, stdout) in children {
        let stdout = stdout
            .join()
            .map_err(|_| DiffError::Driver(stack.name, format!("{name}'s stdout reader panicked")))?
            .map_err(|e| DiffError::Driver(stack.name, e.to_string()))?;
        let status = child.wait().map_err(|e| DiffError::Driver(stack.name, e.to_string()))?;
        let events = String::from_utf8_lossy(&stdout)
            .lines()
            .filter_map(|l| serde_json::from_str(l).ok())
            .collect();
        out.insert(name, (status.code().unwrap_or(-1), events));
    }
    Ok(out)
}

/// Everything a client prints until its stdout closes, read on a thread of
/// its own so the client never waits on a full pipe; a client without a
/// stdout pipe reads as empty, as it did through `wait_with_output`.
fn drain(stdout: Option<ChildStdout>) -> std::io::Result<JoinHandle<std::io::Result<Vec<u8>>>> {
    std::thread::Builder::new().name("difftest-stdout".into()).spawn(move || {
        let mut bytes = Vec::new();
        if let Some(mut pipe) = stdout {
            pipe.read_to_end(&mut bytes)?;
        }
        Ok(bytes)
    })
}

/// Floats compare at the precision the game keeps (f32); everything else
/// as is, objects with sorted keys (serde_json's map is ordered).
fn canonical(v: &Value) -> Value {
    match v {
        Value::Number(n) if n.is_f64() => {
            let f = n.as_f64().unwrap_or(0.0);
            #[allow(clippy::as_conversions)] // the precision the engine keeps
            let f32v = f as f32;
            if f32v.fract() == 0.0 && f32v.abs() < 1.0e15 {
                #[allow(clippy::as_conversions)] // integral and in range
                let i = f32v as i64;
                json!(i)
            } else {
                serde_json::Number::from_f64(f64::from(f32v)).map_or(Value::Null, Value::Number)
            }
        }
        Value::Array(a) => Value::Array(a.iter().map(canonical).collect()),
        Value::Object(o) => Value::Object(o.iter().map(|(k, v)| (k.clone(), canonical(v))).collect()),
        other => other.clone(),
    }
}

/// A form index names a form only within one server's run: each stack
/// allocates indices by its own form count, and a server that loads records
/// ahead of the engine (the fate pass) shifts every index
/// against the legacy image while the messages stay the same. A client's
/// CreateActor (MsgType 33) pairs an index with the form's id; every index in
/// that client's stream is renamed to the id before the diff, so the
/// comparison reads identity, not allocation order. An index no CreateActor
/// named stays a number and differs as before.
fn idx_names(events: &[Value]) -> BTreeMap<i64, String> {
    let mut names = BTreeMap::new();
    for e in events {
        let Some(m) = e.get("msg") else { continue };
        if m.get("t").and_then(Value::as_i64) != Some(33) {
            continue;
        }
        if let (Some(idx), Some(refr)) = (m.get("idx").and_then(Value::as_i64), m.get("refrId").and_then(Value::as_u64)) {
            names.insert(idx, format!("refr:{refr:x}"));
        }
    }
    names
}

/// Every `idx` field, at any depth, renamed through `names`.
fn rename_idx(v: &Value, names: &BTreeMap<i64, String>) -> Value {
    match v {
        Value::Array(a) => Value::Array(a.iter().map(|x| rename_idx(x, names)).collect()),
        Value::Object(o) => Value::Object(
            o.iter()
                .map(|(k, x)| {
                    if k == "idx" {
                        if let Some(name) = x.as_i64().and_then(|i| names.get(&i)) {
                            return (k.clone(), Value::String(name.clone()));
                        }
                    }
                    (k.clone(), rename_idx(x, names))
                })
                .collect(),
        ),
        other => other.clone(),
    }
}

/// What one client saw, in comparable form.
fn normalize(rc: i32, events: &[Value], volatile: &BTreeSet<i64>) -> Value {
    let kind = |e: &Value| e.get("event").and_then(Value::as_str).unwrap_or("").to_string();
    let names = idx_names(events);
    // the forms this client was told of, by base id: what a session's
    // "{{created:<baseId>}}" names on this stack (the fakeclient resolved its
    // sends the same way)
    let mut created = serde_json::Map::new();
    for e in events {
        let Some(m) = e.get("msg") else { continue };
        if m.get("t").and_then(Value::as_i64) != Some(33) {
            continue;
        }
        if let (Some(base), Some(refr)) = (m.get("baseId").and_then(Value::as_u64), m.get("refrId").and_then(Value::as_u64)) {
            created.insert(base.to_string(), json!(refr));
        }
    }
    let actor = events
        .iter()
        .find(|e| kind(e) == "actor")
        .map(|e| canonical(&json!({"worldOrCell": e.get("worldOrCell"), "pos": e.get("pos")})));
    let mut received: Vec<String> = Vec::new();
    let mut relays: BTreeSet<i64> = BTreeSet::new();
    let mut sent: BTreeMap<i64, u64> = BTreeMap::new();
    let mut errors: Vec<String> = Vec::new();
    for e in events {
        let msg = e.get("msg").cloned().unwrap_or(Value::Null);
        let t = msg.get("t").and_then(Value::as_i64).unwrap_or(-1);
        match kind(e).as_str() {
            "message" if volatile.contains(&t) => {
                relays.insert(t);
            }
            "message" => received.push(canonical(&rename_idx(&msg, &names)).to_string()),
            "sent" => {
                let n = sent.entry(t).or_insert(0);
                *n = n.saturating_add(1);
            }
            "error" => errors.push(e.get("error").and_then(Value::as_str).unwrap_or("").to_string()),
            _ => {}
        }
    }
    received.sort();
    json!({
        "rc": rc,
        "actor": actor,
        "sent": sent.iter().map(|(t, n)| (t.to_string(), json!(n))).collect::<serde_json::Map<String, Value>>(),
        "errors": errors,
        "relays_seen": relays.into_iter().collect::<Vec<_>>(),
        "received": received,
        "created": Value::Object(created),
    })
}

fn normalized(stack: &Stack, s: &Session, tag: &str) -> Result<BTreeMap<String, Value>, DiffError> {
    let volatile: BTreeSet<i64> = s.volatile.iter().map(|t| i64::from(*t)).collect();
    Ok(run_stack(stack, s, tag)?
        .into_iter()
        .map(|(name, (rc, events))| (name, normalize(rc, &events, &volatile)))
        .collect())
}

/// What a comparison found: differences, and the declared divergences that
/// occurred as declared.
#[derive(Debug, Default)]
struct Outcome {
    differences: Vec<String>,
    declared: Vec<String>,
}

/// Every difference between two runs; `declared` and `refused` (legacy
/// against wire only, `a` legacy and `b` wire) move the expected ones aside.
fn diff(
    a_name: &str,
    a: &BTreeMap<String, Value>,
    b_name: &str,
    b: &BTreeMap<String, Value>,
    declared: &[Divergence],
    refused: &[Refusal],
) -> Outcome {
    let mut out = Vec::new();
    let mut expected = Vec::new();
    let mut used = vec![false; declared.len()];
    let mut refusals_used = vec![false; refused.len()];
    let names: BTreeSet<&String> = a.keys().chain(b.keys()).collect();
    for name in names {
        let (mut xr, mut yr) = (a.get(name).cloned().unwrap_or(Value::Null), b.get(name).cloned().unwrap_or(Value::Null));
        for (r, u) in refused.iter().zip(refusals_used.iter_mut()) {
            if r.client == *name && r.set_aside(&mut xr, &mut yr) {
                *u = true;
                expected.push(format!(
                    "{name}: MsgType {} sent on {a_name}, refused by the client on {b_name} with \"{}\" (declared: {})",
                    r.t,
                    r.error,
                    r.reason.trim()
                ));
            }
        }
        let (x, y) = (&xr, &yr);
        for key in ["rc", "actor", "sent", "errors", "relays_seen"] {
            if x.get(key) != y.get(key) {
                out.push(format!("{name}.{key}: {a_name} {} | {b_name} {}", x.get(key).unwrap_or(&Value::Null), y.get(key).unwrap_or(&Value::Null)));
            }
        }
        let list = |v: &Value| -> BTreeMap<String, i64> {
            let mut m: BTreeMap<String, i64> = BTreeMap::new();
            for s in v.get("received").and_then(Value::as_array).into_iter().flatten().filter_map(Value::as_str) {
                let n = m.entry(s.to_string()).or_insert(0);
                *n = n.saturating_add(1);
            }
            m
        };
        let (mut lx, mut ly) = (list(x), list(y));
        // Declared divergences first: what a declaration covers, counted on
        // each side, must be exactly the declared counts; then it is set
        // aside and the rest compares message by message.
        for (d, u) in declared.iter().zip(used.iter_mut()) {
            if d.client != *name {
                continue;
            }
            let (mx, my): (Vec<String>, Vec<String>) = (
                d.matching(&lx, x.get("created")).into_iter().cloned().collect(),
                d.matching(&ly, y.get("created")).into_iter().cloned().collect(),
            );
            let n: i64 = mx.iter().filter_map(|k| lx.get(k)).sum();
            let m: i64 = my.iter().filter_map(|k| ly.get(k)).sum();
            if n == d.legacy && m == d.wire {
                *u = true;
                expected.push(format!(
                    "{name}: {} x{n} on {a_name}, x{m} on {b_name} (declared: {})",
                    d.key(),
                    d.reason.trim()
                ));
                for k in mx {
                    lx.remove(&k);
                }
                for k in my {
                    ly.remove(&k);
                }
            }
        }
        let msgs: BTreeSet<&String> = lx.keys().chain(ly.keys()).collect();
        for msg in msgs {
            let (n, m) = (lx.get(msg).copied().unwrap_or(0), ly.get(msg).copied().unwrap_or(0));
            if n != m {
                out.push(format!("{name}: {msg} x{n} on {a_name}, x{m} on {b_name}"));
            }
        }
    }
    for (r, u) in refused.iter().zip(&refusals_used) {
        if !u {
            out.push(format!(
                "{}: declared refusal of MsgType {} (\"{}\") did not occur as declared",
                r.client, r.t, r.error
            ));
        }
    }
    for (d, u) in declared.iter().zip(&used) {
        if !u {
            out.push(format!(
                "{}: declared divergence {} (x{} on {a_name}, x{} on {b_name}) did not occur as declared",
                d.client,
                d.key(),
                d.legacy,
                d.wire
            ));
        }
    }
    Outcome { differences: out, declared: expected }
}

fn run(path: &Path) -> Result<(bool, String), DiffError> {
    let s = load_session(path)?;
    let legacy = env_stack("legacy", &["DIFFTEST_LEGACY_FAKECLIENT", "DIFFTEST_FAKECLIENT"], "DIFFTEST_LEGACY_ADDR", "127.0.0.1:7777")?;
    let wire = env_stack("wire", &["DIFFTEST_WIRE_FAKECLIENT"], "DIFFTEST_WIRE_ADDR", "127.0.0.1:7778")?;
    let (a, b, what, names, declared, refused) = match (legacy, wire) {
        (Some(l), Some(w)) => (
            normalized(&l, &s, "a")?,
            normalized(&w, &s, "a")?,
            "legacy against wire".to_string(),
            ("legacy", "wire"),
            declarations(&s)?,
            s.refusals.clone(),
        ),
        (Some(one), None) | (None, Some(one)) => (
            normalized(&one, &s, "a")?,
            normalized(&one, &s, "b")?,
            format!("{} against itself (determinism)", one.name),
            ("first", "second"),
            Vec::new(),
            Vec::new(),
        ),
        (None, None) => {
            return Err(DiffError::Session(
                "no stack: set DIFFTEST_LEGACY_FAKECLIENT and/or DIFFTEST_WIRE_FAKECLIENT".into(),
            ))
        }
    };
    let o = diff(names.0, &a, names.1, &b, &declared, &refused);
    let mut verdict = if o.differences.is_empty() {
        format!("session {}: {what}: identical ({} clients, {} declared divergences)", s.id, a.len(), o.declared.len())
    } else {
        format!("session {}: {what}: {} differences\n{}", s.id, o.differences.len(), o.differences.join("\n"))
    };
    for line in &o.declared {
        verdict.push('\n');
        verdict.push_str(line);
    }
    Ok((o.differences.is_empty(), verdict))
}

fn main() -> std::process::ExitCode {
    let Some(path) = std::env::args().nth(1) else {
        eprintln!("usage: difftest <session.yaml>");
        return std::process::ExitCode::from(2);
    };
    match run(Path::new(&path)) {
        Ok((same, verdict)) => {
            println!("{verdict}");
            std::process::ExitCode::from(if same { 0 } else { 1 })
        }
        Err(e) => {
            eprintln!("difftest: {e}");
            std::process::ExitCode::from(2)
        }
    }
}

#[cfg(test)]
#[allow(clippy::panic, clippy::expect_used, clippy::indexing_slicing)]
mod tests {
    #[test]
    fn a_created_placeholder_resolves_per_stack() {
        let created = json!({"80254": 4278190085_u64});
        let want = json!({"t": 60, "refr": "{{created:80254}}", "epoch": 1});
        let resolved = resolve_created(&want, Some(&created));
        assert_eq!(resolved, json!({"t": 60, "refr": 4278190085_u64, "epoch": 1}));
        assert!(covers(&canonical(&resolved), &canonical(&json!({"t": 60, "refr": 4278190085_u64, "epoch": 1, "player": 7}))));
        // an unknown base keeps the string: the declaration matches nothing
        let kept = resolve_created(&json!({"refr": "{{created:9}}"}), Some(&created));
        assert_eq!(kept, json!({"refr": "{{created:9}}"}));
        assert_eq!(resolve_created(&want, None), want);
    }

    use super::*;

    #[test]
    fn a_form_index_compares_as_the_form_it_names() {
        // the same session on two servers whose form counts differ: the
        // player's actor is form 64 on one and 293 on the other
        let legacy = vec![
            json!({"event": "message", "msg": {"t": 33, "idx": 64, "refrId": 0xff00_0000_u64, "baseId": 7}}),
            json!({"event": "message", "msg": {"t": 16, "idx": 64, "data": {"health": 0.5}}}),
            json!({"event": "message", "msg": {"t": 18, "tIsDead": {"idx": 64, "propName": "isDead"}}}),
        ];
        let wire = vec![
            json!({"event": "message", "msg": {"t": 33, "idx": 293, "refrId": 0xff00_0000_u64, "baseId": 7}}),
            json!({"event": "message", "msg": {"t": 16, "idx": 293, "data": {"health": 0.5}}}),
            json!({"event": "message", "msg": {"t": 18, "tIsDead": {"idx": 293, "propName": "isDead"}}}),
        ];
        let none = BTreeSet::new();
        assert_eq!(normalize(0, &legacy, &none), normalize(0, &wire, &none));
        // an index no CreateActor named keeps its number and still differs
        let stray_a = vec![json!({"event": "message", "msg": {"t": 16, "idx": 5}})];
        let stray_b = vec![json!({"event": "message", "msg": {"t": 16, "idx": 6}})];
        assert_ne!(normalize(0, &stray_a, &none), normalize(0, &stray_b, &none));
    }

    fn smoke_path() -> PathBuf {
        PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("sessions/smoke.yaml")
    }

    fn stub() -> PathBuf {
        PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("tools/fakeclient-stub.py")
    }

    fn flood() -> PathBuf {
        PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("tools/fakeclient-flood.py")
    }

    fn stub_available() -> bool {
        Command::new("python3").arg("--version").output().map(|o| o.status.success()).unwrap_or(false)
    }

    fn stack(bin: PathBuf) -> Stack {
        Stack { name: "stub", fakeclient: bin, host: "127.0.0.1".into(), port: 1, password: None, gap: Duration::from_millis(10) }
    }

    #[test]
    fn every_session_parses() {
        // a session T2 would refuse fails here first
        let dir = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("sessions");
        let mut n = 0;
        for entry in std::fs::read_dir(&dir).expect("sessions") {
            let path = entry.expect("entry").path();
            if path.extension().and_then(|e| e.to_str()) != Some("yaml") {
                continue;
            }
            let s = load_session(&path).unwrap_or_else(|e| panic!("{}: {e}", path.display()));
            clients(&s).unwrap_or_else(|e| panic!("{}: {e}", path.display()));
            n += 1;
        }
        assert!(n >= 16, "{n} sessions");
    }

    #[test]
    fn smoke_session_parses_and_scripts() {
        let s = load_session(&smoke_path()).expect("parse");
        assert_eq!(s.id, "smoke");
        let names: Vec<String> = clients(&s).expect("clients").into_iter().map(|(n, _)| n).collect();
        assert_eq!(names, vec!["c1".to_string(), "c2".to_string()]);
        let text = script(&s, "c1");
        assert!(text.lines().count() >= 3, "{text}");
        for line in text.lines() {
            let v: Value = serde_json::from_str(line).expect("json line");
            assert!(v.get("move").is_some() || v.get("send").is_some());
        }
    }

    #[test]
    fn floats_compare_at_f32_precision() {
        assert_eq!(canonical(&json!(0.1)), canonical(&json!(0.100_000_001_490_116_12)));
        assert_eq!(canonical(&json!(133_857.0)), json!(133_857));
        assert_ne!(canonical(&json!(0.1)), canonical(&json!(0.2)));
    }

    #[test]
    fn stub_stacks_agree_and_a_changed_stub_does_not() {
        if !stub_available() {
            return;
        }
        let s = load_session(&smoke_path()).expect("parse");
        let a = normalized(&stack(stub()), &s, "t1").expect("run");
        let b = normalized(&stack(stub()), &s, "t2").expect("run");
        let same = diff("a", &a, "b", &b, &[], &[]);
        assert!(same.differences.is_empty(), "{:?}", same.differences);
        assert_eq!(a["c1"]["rc"], 0);
        assert!(a["c1"]["actor"].is_object());
        // a stack that relays nothing and answers AddItem with an extra message
        std::env::set_var("FAKECLIENT_STUB_VARIANT", "1");
        let c = normalized(&stack(stub()), &s, "t3").expect("run");
        std::env::remove_var("FAKECLIENT_STUB_VARIANT");
        let lines = diff("a", &a, "c", &c, &[], &[]).differences;
        assert!(!lines.is_empty());
        assert!(lines.iter().any(|l| l.contains("relays_seen")), "{lines:?}");
    }

    #[test]
    fn every_client_is_read_while_the_others_run() {
        // rung 5's login printed about 91 KB from the thread that runs the
        // client's script, more than a pipe holds; the flood stub prints
        // 292 KB, and its c1 cannot finish until c2 has printed all of its
        // own. Read one after the other, c2 blocks on its full pipe and c1
        // gives up after twenty seconds with rc 1.
        if !stub_available() {
            return;
        }
        let s: Session = serde_saphyr::from_str("id: drain\nclients:\n  c1: {profile_id: 1}\n  c2: {profile_id: 2}\nsteps: []\n").expect("session");
        let run = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).expect("clock").as_nanos();
        let out = run_stack(&stack(flood()), &s, &format!("drain{run}")).expect("run");
        let login: Vec<i64> = (0..2048).collect();
        for name in ["c1", "c2"] {
            let (rc, events) = &out[name];
            let errors: Vec<&Value> = events.iter().filter(|e| e["event"] == "error").collect();
            assert_eq!((*rc, errors.len()), (0, 0), "{name}: {errors:?}");
            // every line, in the client's own order: connected, actor, the login's 2,048, done
            assert_eq!(events.len(), 2051, "{name}");
            let seq: Vec<i64> = events.iter().filter_map(|e| e["msg"]["seq"].as_i64()).collect();
            assert_eq!(seq, login, "{name}");
            assert_eq!(events.last().and_then(|e| e["event"].as_str()), Some("done"), "{name}");
        }
    }

    fn one_client(received: &[&str]) -> BTreeMap<String, Value> {
        let mut m = BTreeMap::new();
        m.insert("c2".to_string(), json!({"rc": 0, "received": received}));
        m
    }

    fn destroy_c1(legacy: i64, wire: i64) -> Divergence {
        Divergence { client: "c2".into(), msg: json!({"t": 25, "idx": 2}), legacy, wire, reason: "departure detection".into(), within: BTreeMap::new() }
    }

    #[test]
    fn a_declared_number_matches_within_its_tolerance() {
        // A stream's counted gap is the server's clock's: 400 ms nominal, a millisecond or two of replay jitter
        let d = Divergence {
            client: "c2".into(),
            msg: json!({"t": 16, "idx": "refr:ff000003", "data": {"health": 0.948}}),
            legacy: 0,
            wire: 1,
            reason: "the stream's second hit by its gap".into(),
            within: BTreeMap::from([("data.health".to_string(), 0.001)]),
        };
        let mut received: BTreeMap<String, i64> = BTreeMap::new();
        received.insert(canonical(&json!({"t": 16, "idx": "refr:ff000003", "data": {"health": 0.947920024394989}})).to_string(), 1);
        received.insert(canonical(&json!({"t": 16, "idx": "refr:ff000003", "data": {"health": 0.95}})).to_string(), 1);
        received.insert(canonical(&json!({"t": 16, "idx": "refr:ff000003", "data": {"health": 0.9478399753570557}})).to_string(), 1);
        let hits = d.matching(&received, None);
        assert_eq!(hits.len(), 2, "{hits:?}");
        assert!(hits.iter().all(|k| !k.contains("0.95")), "{hits:?}");
        // without the tolerance the digit decides, as before
        let exact = Divergence { within: BTreeMap::new(), ..d };
        assert_eq!(exact.matching(&received, None).len(), 0);
    }

    #[test]
    fn a_declared_divergence_is_set_aside_and_must_occur() {
        let legacy = one_client(&[]);
        let wire = one_client(&[r#"{"idx":2,"t":25}"#]);
        // undeclared: a difference
        let o = diff("legacy", &legacy, "wire", &wire, &[], &[]);
        assert_eq!(o.differences.len(), 1, "{:?}", o.differences);
        // declared with the observed counts: set aside, with its reason
        let o = diff("legacy", &legacy, "wire", &wire, &[destroy_c1(0, 1)], &[]);
        assert!(o.differences.is_empty(), "{:?}", o.differences);
        assert_eq!(o.declared.len(), 1);
        assert!(o.declared[0].contains("departure detection"), "{:?}", o.declared);
        // declared, but the stacks agree now: the stale declaration fails
        let o = diff("legacy", &wire, "wire", &wire, &[destroy_c1(0, 1)], &[]);
        assert_eq!(o.differences.len(), 1, "{:?}", o.differences);
        assert!(o.differences[0].contains("did not occur"), "{:?}", o.differences);
        // declared with other counts: both the difference and the stale declaration
        let o = diff("legacy", &legacy, "wire", &wire, &[destroy_c1(0, 2)], &[]);
        assert_eq!(o.differences.len(), 2, "{:?}", o.differences);
    }

    #[test]
    fn a_declared_refusal_is_set_aside_and_must_occur() {
        let error = "E_CLIENT_RECOGNIZE: E_TX_DIRECTION: a client does not send ScriptStateOverride";
        let summary = |sent: Value, errors: &[&str]| {
            let mut m = BTreeMap::new();
            m.insert("c1".to_string(), json!({"rc": 0, "sent": sent, "errors": errors, "received": []}));
            m
        };
        let legacy = summary(json!({"1": 1, "89": 1}), &[]);
        let wire = summary(json!({"1": 1}), &[error]);
        let refusal = Refusal { client: "c1".into(), t: 89, error: error.into(), reason: "a server-to-client type".into() };
        // undeclared: the send count and the error both differ
        let o = diff("legacy", &legacy, "wire", &wire, &[], &[]);
        assert_eq!(o.differences.len(), 2, "{:?}", o.differences);
        // declared: both set aside, with its reason
        let o = diff("legacy", &legacy, "wire", &wire, &[], std::slice::from_ref(&refusal));
        assert!(o.differences.is_empty(), "{:?}", o.differences);
        assert_eq!(o.declared.len(), 1);
        assert!(o.declared[0].contains("refused by the client"), "{:?}", o.declared);
        // the wire client sent it after all: the stale declaration fails
        let sent = summary(json!({"1": 1, "89": 1}), &[]);
        let o = diff("legacy", &legacy, "wire", &sent, &[], std::slice::from_ref(&refusal));
        assert_eq!(o.differences.len(), 1, "{:?}", o.differences);
        assert!(o.differences[0].contains("did not occur"), "{:?}", o.differences);
        // another error: the declaration fails and the error stays a difference
        let other = summary(json!({"1": 1}), &["E_CLIENT_RECOGNIZE: something else"]);
        let o = diff("legacy", &legacy, "wire", &other, &[], std::slice::from_ref(&refusal));
        assert_eq!(o.differences.len(), 3, "{:?}", o.differences);
        // two sends refused, one declared: the second is still a difference
        let twice_legacy = summary(json!({"1": 1, "89": 2}), &[]);
        let twice_wire = summary(json!({"1": 1}), &[error, error]);
        let o = diff("legacy", &twice_legacy, "wire", &twice_wire, &[], std::slice::from_ref(&refusal));
        assert!(!o.differences.is_empty(), "{:?}", o.differences);
    }

    #[test]
    fn a_declaration_is_a_pattern_and_counts_every_match() {
        // two different relayed moves of idx 2 on legacy, none on the wire
        let legacy = one_client(&[r#"{"data":{"pos":[1,2,3]},"idx":2,"t":2}"#, r#"{"data":{"pos":[5001,2,3]},"idx":2,"t":2}"#, r#"{"idx":3,"t":2}"#]);
        let wire = one_client(&[r#"{"idx":3,"t":2}"#]);
        let relayed = Divergence { client: "c2".into(), msg: json!({"t": 2, "idx": 2}), legacy: 2, wire: 0, reason: "validate before relay".into(), within: BTreeMap::new() };
        let o = diff("legacy", &legacy, "wire", &wire, &[relayed], &[]);
        assert!(o.differences.is_empty(), "{:?}", o.differences);
        assert_eq!(o.declared.len(), 1, "{:?}", o.declared);
        // a nested field narrows the pattern to one of them
        let one = Divergence { client: "c2".into(), msg: json!({"t": 2, "data": {"pos": [5001, 2, 3]}}), legacy: 1, wire: 0, reason: "the rejected jump".into(), within: BTreeMap::new() };
        let o = diff("legacy", &legacy, "wire", &wire, &[one], &[]);
        assert_eq!(o.differences.len(), 1, "the other idx 2 move still differs: {:?}", o.differences);
    }

    #[test]
    fn a_pattern_array_needs_each_element_somewhere() {
        let inv = json!({"t": 28, "inventory": {"entries": [{"baseId": 15, "count": 140}, {"baseId": 437195, "count": 1}]}});
        assert!(covers(&json!({"t": 28, "inventory": {"entries": [{"baseId": 437195}]}}), &inv));
        assert!(!covers(&json!({"t": 28, "inventory": {"entries": [{"baseId": 437196}]}}), &inv));
        assert!(covers(&json!({"t": 28}), &inv));
    }

    #[test]
    fn divergence_declarations_are_checked_at_load() {
        let dir = std::env::temp_dir().join(format!("difftest-load-{}", std::process::id()));
        std::fs::create_dir_all(&dir).expect("dir");
        let base = "id: t\nclients:\n  c1: {profile_id: 1}\nsteps:\n  - {client: c1, move: {dx: 1}}\n";
        for (bad, why) in [
            ("divergences:\n  - {client: c9, msg: {t: 25}, legacy: 0, wire: 1, reason: r}\n", "unknown client"),
            ("divergences:\n  - {client: c1, msg: {t: 25}, legacy: 1, wire: 1, reason: r}\n", "counts must differ"),
            ("divergences:\n  - {client: c1, msg: {t: 25}, legacy: 0, wire: 1, reason: ' '}\n", "no reason"),
        ] {
            let path = dir.join("s.yaml");
            std::fs::write(&path, format!("{base}{bad}")).expect("write");
            let err = load_session(&path).expect_err(why).to_string();
            assert!(err.contains(why), "{err}");
        }
    }

    // a client may start at a time of its
    // own after the first client did, so a character's return is the same
    // profile again once its first client has left; a start before an
    // earlier client's, a first client's other than 0 and one past ten
    // minutes are refused at load
    #[test]
    fn a_clients_own_start_is_read_and_checked_at_load() {
        let dir = std::env::temp_dir().join(format!("difftest-start-{}", std::process::id()));
        std::fs::create_dir_all(&dir).expect("dir");
        let path = dir.join("s.yaml");
        let session = |clients: &str| format!("id: t\nclients:\n{clients}steps:\n  - {{client: c1, move: {{dx: 1}}}}\n");
        std::fs::write(&path, session("  c1: {profile_id: 9}\n  c2: {profile_id: 10}\n  c3: {profile_id: 9, start_ms: 12000}\n")).expect("write");
        let s = load_session(&path).expect("parse");
        let starts: Vec<Option<u64>> = s.clients.values().map(|o| o.start_ms).collect();
        assert_eq!(starts, vec![None, None, Some(12_000)]);
        assert_eq!(s.clients.get("c3").map(|o| o.profile_id), Some(9));
        for (clients, why) in [
            ("  c1: {profile_id: 1, start_ms: 5}\n", "the first client starts at 0"),
            ("  c1: {profile_id: 1}\n  c2: {profile_id: 2, start_ms: 9000}\n  c3: {profile_id: 1, start_ms: 4000}\n", "clients start in declared order"),
            ("  c1: {profile_id: 1}\n  c2: {profile_id: 2, start_ms: 600001}\n", "past ten minutes"),
        ] {
            std::fs::write(&path, session(clients)).expect("write");
            let err = load_session(&path).expect_err(why).to_string();
            assert!(err.contains(why), "{err}");
        }
    }

    #[test]
    fn a_common_divergence_counts_once_more_for_each_other_client() {
        // the player's own globals at login, and one word for each other
        // player's figure (MpActor::SendFigureGlobalsTo at sight): one per
        // client alone, three per client beside two others
        let dir = std::env::temp_dir().join(format!("difftest-per-other-{}", std::process::id()));
        std::fs::create_dir_all(&dir).expect("dir");
        let path = dir.join("s.yaml");
        let session = |clients: &str| format!("id: t\nclients:\n{clients}steps:\n  - {{client: c1, move: {{dx: 1}}}}\n");
        let globals_at = |clients: &str| -> Vec<(String, i64)> {
            std::fs::write(&path, session(clients)).expect("write");
            let s = load_session(&path).expect("parse");
            declarations(&s)
                .expect("declarations")
                .into_iter()
                .filter(|d| d.msg == json!({"t": 45}))
                .map(|d| (d.client, d.wire))
                .collect()
        };
        assert_eq!(globals_at("  c1: {profile_id: 1}\n"), vec![("c1".to_string(), 1)]);
        assert_eq!(
            globals_at("  c1: {profile_id: 1}\n  c2: {profile_id: 2}\n  c3: {profile_id: 3}\n"),
            vec![("c1".to_string(), 3), ("c2".to_string(), 3), ("c3".to_string(), 3)]
        );
    }

    #[test]
    fn a_sessions_own_declaration_stands_in_for_the_common_one() {
        // c3 is c1's character again after c1 left: each heard its own globals
        // and c2's figure's, two, where the common count names every other
        // client, three; c2 heard both of the others' and keeps the common count
        let dir = std::env::temp_dir().join(format!("difftest-own-stands-in-{}", std::process::id()));
        std::fs::create_dir_all(&dir).expect("dir");
        let path = dir.join("s.yaml");
        let own = |client: &str| format!("  - {{client: {client}, msg: {{t: 45}}, legacy: 0, wire: 2, reason: one other player online at its login}}\n");
        std::fs::write(
            &path,
            format!(
                "id: t\nclients:\n  c1: {{profile_id: 9}}\n  c2: {{profile_id: 10}}\n  c3: {{profile_id: 9, start_ms: 14000}}\nsteps:\n  - {{client: c1, move: {{dx: 1}}}}\ndivergences:\n{}{}",
                own("c1"),
                own("c3")
            ),
        )
        .expect("write");
        let s = load_session(&path).expect("parse");
        let mut globals: Vec<(String, i64)> =
            declarations(&s).expect("declarations").into_iter().filter(|d| d.msg == json!({"t": 45})).map(|d| (d.client, d.wire)).collect();
        globals.sort();
        assert_eq!(globals, vec![("c1".to_string(), 2), ("c2".to_string(), 3), ("c3".to_string(), 2)]);
    }

    #[test]
    fn common_divergences_apply_to_every_client() {
        let s = load_session(&smoke_path()).expect("smoke");
        let all = declarations(&s).expect("declarations");
        let own = s.divergences.len();
        let common: CommonFile = serde_saphyr::from_str(COMMON_DIVERGENCES).expect("divergences.yaml");
        assert!(!common.divergences.is_empty());
        assert_eq!(all.len(), own + 2 * common.divergences.len(), "two clients in smoke");
        let clock: Vec<&Divergence> = all.iter().filter(|d| d.msg == json!({"t": 34})).collect();
        assert_eq!(clock.iter().map(|d| d.client.as_str()).collect::<Vec<_>>(), ["c1", "c2"]);
        // a client that heard the clock once on the wire and never on legacy
        // matches; heard twice, it is a difference
        let a = BTreeMap::from([("c1".to_string(), json!({"received": []}))]);
        let once = BTreeMap::from([("c1".to_string(), json!({"received": [r#"{"day":1,"t":34}"#]}))]);
        let twice = BTreeMap::from([("c1".to_string(), json!({"received": [r#"{"day":1,"t":34}"#, r#"{"day":1,"t":34}"#]}))]);
        let mine: Vec<Divergence> = clock.iter().filter(|d| d.client == "c1").map(|d| (*d).clone()).collect();
        assert!(diff("legacy", &a, "wire", &once, &mine, &[]).differences.is_empty());
        assert!(!diff("legacy", &a, "wire", &twice, &mine, &[]).differences.is_empty());
    }
}
