import { ObjectReference } from "skyrimPlatform";
import { logError, logLab, logTrace } from "../../logging";
import { MsgType } from "../../messages";
import { ObjectReferenceEx } from "../../extensions/objectReferenceEx";
import { ConnectionMessage } from "../events/connectionMessage";
import { CreateActorMessage } from "../messages/createActorMessage";
import { GraphVar, ScriptStateApplyMessage } from "../messages/scriptStateApplyMessage";
import { ScriptStateMessage } from "../messages/scriptStateMessage";
import { ScriptStateOverrideMessage } from "../messages/scriptStateOverrideMessage";
import { ScriptHandle, ScriptObjectState, ScriptValue, ScriptVar } from "../messages/scriptStateTypes";
import { ClientListener, CombinedController, Sp } from "./clientListener";
import { HostService } from "./hostService";
import { ObjectAnimationService } from "./objectAnimationService";
import { SpSnippetService } from "./spSnippetService";
import { graphRestore } from "../../sync/graphRestore";
import { overrideByName } from "../../sync/scriptOverride";
import { ObjectRead, OneTimeBook, StackStart, Step, setImage } from "../../sync/oneTime";
import { presserRule } from "../../sync/trapGrace";
import { RemoteServer } from "./remoteServer";

// ADR-068 decision 5 and amendment A (the
// script record): a
// world object's scripts run on its owner (its cell's host) and the record of
// their state travels, so a new host continues the room where the last one
// left it and a late joiner sees it as it stands. R2: the owner computes, the
// server records (wire-rules script_state.rs judges the sender the cell's host
// at the epoch), the receiver applies the owner's bytes.
//
// The owner's half. A reference is due for a read when a call in the seam's
// batch names it as the call's self or as its caller's self (ScriptCallService
// hands every scriptCalls entry over: an owned self's action rows, and its
// state rows as kind "touch"); when a record read here names it through an
// object variable of kind 0 as a non-actor in the same cell (one hop: a
// pillar's myLinkedRef names the lever, whose numPillarsSolved the pillars set
// with no native on the lever); when this seat reports a cell it hosts
// unloaded (the grace read, the cell's known references read at once
// at this seat's own epoch, while the grant stands through the grace its
// report starts); when this seat's grant of its cell is released (the cell's
// known references read once more under the released epoch, which the server
// takes while the cell is unhosted); and every 30 s (the known set swept:
// there is no digest cadence). A due reference is read on the update
// through TESModPlatform.SerializeScriptState at most once a second; a busy
// object (a stack on it, its lock held, not initialized) is asked again
// every 250 ms for 10 s, then the last record stands; a read whose FNV-1a is
// the last this seat sent is not sent; the epoch is HostService.epochForActor's.
// There is no ack: a refusal means this seat is not the owner, and after an
// apply the platform's fnvAfter is the baseline.
//
// The receiver's half. A ScriptStateApply is held by form id at its arrival
// (a message handler: no native there but the platform's pending mark, a table
// write the gate reads, set for a record that carries a view, so the gate
// holds the reference's OnLoad and OnCellLoad until the apply; a record with
// no view lets the load handlers run). At a grant HostService calls
// beforeHosting(cell, open): on the next update every held record whose
// reference stands in the cell is applied (a new owner always applies), then
// the gate opens (open: the platform's hosted set and the activation lift); a
// record not applied 3 s after the grant is given up and the gate opens
// anyway, said. A record for a cell this seat does not host is a guest's,
// applied when this seat has no seq for the form or one not above the
// record's, and given up 10 s after a try first found its reference (a
// login's save load outlasts a window counted from the arrival); a record for
// a cell this seat already hosts with no grant of it pending is dropped. The
// apply: ApplyScriptState (the platform clears the mark and answers the load
// events the gate held; a refusal with retry false is final), each held event
// re-sent once through SendScriptEvent, the record's view replayed through
// ObjectAnimationService.playRelayed where this seat's seq for the form is
// another than the record's (a new owner's always, past a newer relay too, the
// plan's mid-turn hand-off: a Trigger02 or Trigger03 view jumps to its side
// first and brings the graph to its script's; a Trigger01 view has no jump, no
// StartState01 exists, and a graph off Side01 refuses it, the plan's declared
// risk until rung 4; a guest's unless a newer relay played), then the
// seq raised to the record's. An equal seq is current only while the 3D now
// loaded has shown the object's last animation: ObjectAnimationService keeps
// it, drops that mark when the 3D unloads and plays it again at each 3D load
// on a seat that does not host the cell (a teleport out and back).
// A record given up or dropped lowers its mark through
// releaseScriptRecordPending, which answers the load events the gate held, and
// each is re-sent once while the reference stands in a loaded cell (its next
// load raises them anew otherwise). remoteServer leaves its lastAnimation
// replay to a record with a view, and ObjectAnimationService's re-sync at a
// grant to a pillar whose record was not applied there with its view
// played (F6 deletes the re-sync). A new connection (connectionAccepted, ahead
// of all its messages) starts it all over: a login's create words come in the
// server's own order, so a record can come before the player's own
// CreateActor; that CreateActor clears the send baselines
// and the due reads once more, where HostService drops its old epochs.
//
// Known limits: a persistent exterior reference's parent cell is its
// worldspace's persistent cell (hostService's isMine note), so a grant's pass
// does not take its record (it is applied as a guest's) and neither the grace
// read nor the release read finds it; the grace read starts at an unload
// report alone, so a grace the server's grid starts (a hosted exterior cell
// left the grid while this engine still loads it) has none until that report,
// and behind a successor its release read is refused (the grid case,
// still uncovered); a gate that opens with a view unplayed (no 3D) hands the
// pillar's graph to ObjectAnimationService, which puts it on the record's
// side once its 3D comes (10 s at most) and feeds its script no turn (the
// script is there already).
//
// The natives are TESModPlatform Papyrus statics called by name through
// callNative in the update's context (changeFormService's shape), answering
// JSON strings; the platform's exports setScriptRecordPending,
// releaseScriptRecordPending and setScriptRecordTouches (the switch told to
// the platform's touch hook at construction) are table writes, safe from a
// message handler. An older platform without them throws: said once, and
// this seat goes on as before (a grant's gate opens on the next update). The
// setting scriptRecord false in skymp5-client-settings.txt turns all of it
// off.
//
// Lines for the lab (verb:scripts; the console tee cuts a line near 128
// bytes, so what a probe reads comes first): "script state <id> sent: <n>
// script(s), <v> variable(s), fnv <x>, epoch <e>[ (the release read) | (the
// grace read)]",
// "script state <id>: the last record stands, busy for <ms> ms (<what>)",
// "script state <id> applied at the grant of <cell>: stacks <n>, hold <us> us;
// <n> resolved, <n> none, <n> seat-local" ("applied as a guest" for a guest's;
// the probes count "<id> applied at the grant of <cell>") and after it
// "script state <id>: blanked <event> re-sent; view <event> to play (...),
// +<ms> ms", "script records applied at the grant of <cell>: <n> of <n> in
// <ms> ms, the gate open" (once a grant whose records all applied; the
// per-reference line above names its id before the same words), "the gate of
// <cell> opened after <ms> ms: <n> of <m> script record(s) applied, left:
// ..." (the timeout), "script state <id> from the record: dropped, ..." or
// ": not applied, ..." (with "; blanked <event> re-sent" when the gate held
// one), and the 30 s summary "script state in 30 s: ...".
const TAG = "verb:scripts";
const PLAYER_ID = 0x14;
// game-file references end where the server's copies begin (the validator
// refuses a formId at 0xff000000 and up)
const LAST_GAME_FILE_ID = 0xfeffffff;
// the wire's caps (wire-schema skymp.rs, SCRIPT_OBJECTS and SCRIPT_VARS): a
// read past them is not sent, the decoder would refuse it whole
const SCRIPT_OBJECTS = 16;
const SCRIPT_VARS = 512;
// the owner's cadence (the plan's 1(d)): one read a second per reference at
// most, a busy one asked again every 250 ms for 10 s, the known set swept
// every 30 s
const READ_EVERY_MS = 1000;
const BUSY_RETRY_MS = 250;
const BUSY_WINDOW_MS = 10_000;
const SWEEP_MS = 30_000;
// the validator's budget (wire-validate's script_state_budget: 64 at once,
// then 8 a second, UNMEASURED), mirrored as a bucket so a burst of reads waits
// here instead of being refused there (TrapResultService's shape): a refused
// send would stand as sent here and its state never be sent again unchanged
const SEND_BURST = 64;
const SEND_PER_S = 8;
// per update, so a sweep of a big cell spreads over frames (UNMEASURED): the
// due references looked at, and of those the native reads
const CHECKS_PER_UPDATE = 64;
const READS_PER_UPDATE = 8;
// a read's object handles turned into due references, at most (the one hop)
const HOPS_PER_READ = 16;
// a refused read (no attached script, past a cap, an answer that does not fit
// the wire) is not asked again for this long
const REFUSED_BACKOFF_MS = 60_000;
const KNOWN_MAX = 1024;
const DUE_MAX = 1024;
const LAST_SENT_MAX = 4096;
// the receiver: an apply the platform refused (busy, not initialized) is
// tried again every 250 ms, unless the refusal says retry false; a grant's
// gate opens GATE_TIMEOUT_MS after the grant whatever is left (the plan's 3
// s); a guest's record is given up GUEST_WINDOW_MS after a try first found its
// reference (UNMEASURED: a late joiner's cell load; counted from the arrival
// it ran out inside a login's save load, the rung's review), or HOLD_MAX_MS
// after its arrival when no try ever found it (changeFormService's holdMs)
const APPLY_RETRY_MS = 250;
const GATE_TIMEOUT_MS = 3000;
const GUEST_WINDOW_MS = 10_000;
const HOLD_MAX_MS = 120_000;
// a guest's first try waits this long after its record came, so a HostGrant
// that follows its records in a later tick (the server sends a grant's
// records right before it; a big record's fragments can straddle a tick)
// still finds them held and applies them as the new owner's (UNMEASURED)
const GRANT_GRACE_MS = 250;
// a guest's view waits for the reference's 3D, then is played up to
// VIEW_TRIES times a second apart until the graph takes it (remoteServer's
// replay found the graph often not ready at the load); a new owner plays it
// once, before its gate opens, never after (a late play would move the graph
// off a script that has turned since)
const VIEW_WAIT_MS = 250;
const VIEW_RETRY_MS = 1000;
const VIEW_TRIES = 3;
// a per-reference line at most this often
const LINE_EVERY_MS = 10_000;
// ADR-097 decision 2: a raised walk-out's stack has ended once a quiet read
// comes at least this many updates after it (UNMEASURED: SendTriggerEvent
// queues the event, which the VM runs on its next update; a listener's leave
// calls no latent native unless its "done" state's Disable)
const WALK_OUT_UPDATES = 2;
// the owner's budget for a visit's pre-image, its JSON's length beside the
// record (wire-schema's ScriptState row holds the record and 48 KiB more)
const PRE_IMAGE_BUDGET = 48 * 1024;
// the references whose pending mark this plugin set, kept over a plugin
// reload (sp.storage survives one, ADR-041) so a reloaded client lifts them
// instead of leaving their load events held for the session
const MARKS_STORAGE_KEY = "scriptStateMarks";

// a reference due for a read on this seat
type Due = {
    notBefore: number;  // the read at the earliest (the 1 s rule, a busy retry's 250 ms)
    hop: boolean;       // named by another record's object handle: its own handles are not followed
    epoch: number;      // a release's epoch for the cell just released; 0 reads epochForActor at the read
    grace: boolean;     // due at its hosted cell's unload report (the grace read): its send line says so
    busySince: number;  // the first busy answer of this round, 0 for none
    busy: string;       // the last busy answer's text
};

// a record served to this seat
type Held = {
    m: ScriptStateApplyMessage;
    scripts: string;    // the record's scripts as ApplyScriptState takes them: the wire's keys, an absent optional for None
    view: string;       // the record's view, its last animation event; "" for none
    receivedAt: number;
    foundAt: number;    // the first try that found its reference, 0 before (a guest's window counts from it)
    marked: boolean;    // the platform's pending mark is up for it
    carried: string[];  // load events a replaced record's lowered mark had held, re-sent with this one's apply or give-up
    claim: number;      // the cell of the grant's pass that applies it, 0 for none (a guest's look decides)
    phase: "apply" | "view";
    nextTryAt: number;
    appliedAt: number;
    reason: string;     // the platform's last refusal, for the give-up line
    viewTries: number;
    vars: GraphVar[];   // the record's graph variables, each by its own seq
    graph: string;      // the record's served graph state (lowercase hex), "" for none or once restored or dropped
};

// a grant waiting for its cell's records
type Pass = {
    since: number;
    open: () => void;           // HostService's gate for the grant
    after: Array<() => void>;   // what waits for the gate (ObjectAnimationService's re-sync)
    applied: number;
    taken: Set<number>;
    failed: string[];           // the records it gave up before the gate (a final refusal, a throw), for the gate's line
};

// a script override from the server, held until this game's copy takes it
// (the state of a world object's scripts a player's own record decides, put
// back on the owner's copy by name), with the relayed entries
// that wait for it (afterOverride)
type HeldOverride = {
    m: ScriptStateOverrideMessage;
    receivedAt: number;
    nextTryAt: number;
    busy: string;       // the last busy read's text, or the last refusal's, for the give-up line
    waiting: Array<() => void>;
};

// ADR-097 decision 2: a player's stack held until its apply lands (a relayed
// walk-up, walk-out or press, or this game's own player's walk-up or
// walk-out the gate held), its steps once a quiet read planned them
type OneTimeApply = {
    object: number;
    player: number;
    start: StackStart;
    release: () => void;
    raiseWalkOut: (() => void) | undefined;
    receivedAt: number;
    nextTryAt: number;
    steps: Step[] | undefined;
    at: number;          // the next step
    read: ObjectRead | undefined;  // the copy as the last quiet read had it
    raisedUpdates: number;  // updates since the raised walk-out, the wait's floor
    busy: string;
};

type ReadAnswer =
    | { kind: "record"; fnv: number; scripts: ScriptObjectState[]; vars: number; names: string[][] }
    | { kind: "busy"; busy: string }
    | { kind: "bad"; why: string };

// ApplyScriptState's answer as this service reads it; a count the platform
// did not answer is undefined and printed "?" (so a missing stacksOnObject is
// never read as a 0)
type ApplyAnswer = {
    applied: boolean;
    reason: string;
    retry: boolean;     // a refusal worth another try (busy, not initialized); false when the platform will never take it
    scripts: number;
    refusedScripts: number;
    resolved: number | undefined;
    none: number | undefined;
    seatLocal: number | undefined;
    stacksOnObject: number | undefined;
    holdUs: number | undefined;
    blanked: string[];
    fnvAfter: number | undefined;
};

const asNumber = (v: unknown): number | undefined => (typeof v === "number" && Number.isFinite(v) ? v : undefined);
// names once each, in their first order
const unique = (names: string[]): string[] => names.filter((name, i) => names.indexOf(name) === i);
const show = (n: number | undefined): string => (n === undefined ? "?" : String(n));
// FNV-1a 32 over a string's UTF-16 code units: the graph state's send
// baseline (its hex, ASCII alone), compared, never sent
const fnvOfText = (text: string): number => {
    let h = 0x811c9dc5;
    for (let i = 0; i < text.length; i++) {
        h ^= text.charCodeAt(i);
        h = Math.imul(h, 0x01000193) >>> 0;
    }
    return h >>> 0;
};

// the platform's JSON into the wire's shapes, the wire's keys alone (the
// read's lab-only names left out, an absent or null optional left absent);
// undefined for a value that does not have them
const pickHandle = (v: unknown): ScriptHandle | undefined => {
    if (!v || typeof v !== "object") {
        return undefined;
    }
    const r = v as Record<string, unknown>;
    const kind = asNumber(r["kind"]);
    const mid = asNumber(r["mid"]);
    const form = asNumber(r["form"]);
    const type = r["type"];
    if (kind === undefined || mid === undefined || form === undefined || typeof type !== "string") {
        return undefined;
    }
    return { kind, mid, form: form >>> 0, type };
};

const pickValue = (v: unknown): ScriptValue | undefined => {
    if (!v || typeof v !== "object") {
        return undefined;
    }
    const r = v as Record<string, unknown>;
    const k = asNumber(r["k"]);
    if (k === undefined) {
        return undefined;
    }
    const out: ScriptValue = { k };
    const i = asNumber(r["i"]);
    if (i !== undefined) {
        out.i = i;
    }
    const f = asNumber(r["f"]);
    if (f !== undefined) {
        out.f = f;
    }
    const b = r["b"];
    if (typeof b === "boolean") {
        out.b = b;
    }
    const s = r["s"];
    if (typeof s === "string") {
        out.s = s;
    }
    if (r["o"] !== undefined && r["o"] !== null) {
        const o = pickHandle(r["o"]);
        if (!o) {
            return undefined;
        }
        out.o = o;
    }
    return out;
};

const pickVar = (v: unknown): ScriptVar | undefined => {
    const out: ScriptVar | undefined = pickValue(v);
    if (!out) {
        return undefined;
    }
    const r = v as Record<string, unknown>;
    const elem = r["elem"];
    if (typeof elem === "string") {
        out.elem = elem;
    }
    const a = r["a"];
    if (a !== undefined && a !== null) {
        if (!Array.isArray(a)) {
            return undefined;
        }
        const values: ScriptValue[] = [];
        for (const e of a) {
            const value = pickValue(e);
            if (!value) {
                return undefined;
            }
            values.push(value);
        }
        out.a = values;
    }
    return out;
};

// the scripts of a read or of a served record; the reason as a string when
// they do not fit the wire (a variable that does not parse breaks its
// positions, so the record goes whole or not at all)
const pickScripts = (v: unknown): ScriptObjectState[] | string => {
    if (!Array.isArray(v)) {
        return "no scripts array";
    }
    if (v.length < 1 || v.length > SCRIPT_OBJECTS) {
        return `${v.length} script(s), the wire takes 1 to ${SCRIPT_OBJECTS}`;
    }
    const out: ScriptObjectState[] = [];
    for (const s of v) {
        const r = (s && typeof s === "object" ? s : {}) as Record<string, unknown>;
        const type = r["type"];
        const state = r["state"];
        const flags = asNumber(r["flags"]);
        const vars = r["vars"];
        if (typeof type !== "string" || type === "" || typeof state !== "string" || flags === undefined || !Array.isArray(vars)) {
            return "a script without its type, state, flags or vars";
        }
        if (vars.length > SCRIPT_VARS) {
            return `${type} has ${vars.length} variables, the wire takes ${SCRIPT_VARS}`;
        }
        const picked: ScriptVar[] = [];
        for (const x of vars) {
            const pv = pickVar(x);
            if (!pv) {
                return `${type}'s variable ${picked.length} does not parse`;
            }
            picked.push(pv);
        }
        out.push({ type, state, flags, vars: picked });
    }
    return out;
};

// SerializeScriptState's answer: {formId, quiescent: true, fnv1a, scripts:
// [{type, state, flags, names, vars}]}, or {quiescent: false, busy: "<what>"}
const parseRead = (raw: string): ReadAnswer => {
    let o: unknown;
    try {
        o = JSON.parse(raw);
    } catch (e) {
        return { kind: "bad", why: `the native answered no JSON (${raw.slice(0, 60)})` };
    }
    if (!o || typeof o !== "object") {
        return { kind: "bad", why: "the native answered no JSON object" };
    }
    const r = o as Record<string, unknown>;
    if (r["quiescent"] === false) {
        const busy = r["busy"];
        return { kind: "busy", busy: typeof busy === "string" && busy !== "" ? busy : "busy" };
    }
    const fnv = asNumber(r["fnv1a"]);
    if (r["quiescent"] !== true || fnv === undefined) {
        return { kind: "bad", why: "the native's answer has no quiescent flag or no fnv1a" };
    }
    const scripts = pickScripts(r["scripts"]);
    if (typeof scripts === "string") {
        return { kind: "bad", why: `the read does not fit the wire: ${scripts}` };
    }
    let vars = 0;
    for (const s of scripts) {
        vars += s.vars.length;
    }
    return { kind: "record", fnv: fnv >>> 0, scripts, vars, names: namesOf(r["scripts"]) };
};

// the read's lab-only names, each script's declared variable names in its
// vars' positions ([] for a script whose names are absent or not strings)
const namesOf = (v: unknown): string[][] => {
    if (!Array.isArray(v)) {
        return [];
    }
    return v.map((s) => {
        const names = s && typeof s === "object" ? (s as Record<string, unknown>)["names"] : undefined;
        return Array.isArray(names) && names.every((n) => typeof n === "string") ? (names as string[]) : [];
    });
};

// ApplyScriptState's answer: {applied, scripts[], resolved, none, seatLocal,
// stacksOnObject, holdUs, blanked[], fnvAfter}, or {applied: false, reason,
// retry} (retry absent reads true)
const parseApply = (raw: string): ApplyAnswer | undefined => {
    let o: unknown;
    try {
        o = JSON.parse(raw);
    } catch (e) {
        return undefined;
    }
    if (!o || typeof o !== "object") {
        return undefined;
    }
    const r = o as Record<string, unknown>;
    const scripts: unknown[] = Array.isArray(r["scripts"]) ? r["scripts"] : [];
    const blanked: unknown[] = Array.isArray(r["blanked"]) ? r["blanked"] : [];
    const reason = r["reason"];
    const fnvAfter = asNumber(r["fnvAfter"]);
    return {
        applied: r["applied"] === true,
        reason: typeof reason === "string" ? reason : "",
        retry: r["retry"] !== false,
        scripts: scripts.length,
        refusedScripts: scripts.filter((s) => !!s && typeof s === "object" && (s as Record<string, unknown>)["applied"] === false).length,
        resolved: asNumber(r["resolved"]),
        none: asNumber(r["none"]),
        seatLocal: asNumber(r["seatLocal"]),
        stacksOnObject: asNumber(r["stacksOnObject"]),
        holdUs: asNumber(r["holdUs"]),
        // the gate holds OnLoad and OnCellLoad alone; a longer list is cut
        blanked: blanked.filter((x): x is string => typeof x === "string" && x !== "").slice(0, 8),
        fnvAfter: fnvAfter === undefined ? undefined : fnvAfter >>> 0,
    };
};

// a
// served record's graph variables, the ones whose fields are the wire's (a
// name without NUL, k 3 int, 4 float or 5 bool with that payload alone and
// finite, a seq of 1 or more), at most the wire's 16, one name once ignoring
// case (the server's and ObjectAnimationService's key); and how many did not
// fit
const GRAPH_VARS = 16;
const pickGraphVars = (v: unknown): { vars: GraphVar[]; bad: number } => {
    const out: { vars: GraphVar[]; bad: number } = { vars: [], bad: 0 };
    if (!Array.isArray(v)) {
        return out;
    }
    for (const x of v) {
        const r = (x && typeof x === "object" ? x : {}) as Record<string, unknown>;
        const name = r["name"];
        const k = r["k"];
        const seq = r["seq"];
        const i = r["i"];
        const f = r["f"];
        const b = r["b"];
        const shaped = typeof name === "string" && name !== "" && name.indexOf("\u0000") < 0
            && typeof seq === "number" && Number.isInteger(seq) && seq >= 1
            && ((k === 3 && typeof i === "number" && Number.isInteger(i))
                || (k === 4 && typeof f === "number" && Number.isFinite(f))
                || (k === 5 && typeof b === "boolean"));
        if (!shaped || out.vars.length >= GRAPH_VARS || out.vars.some((g) => g.name.toLowerCase() === (name as string).toLowerCase())) {
            out.bad++;
            continue;
        }
        out.vars.push({ name: name as string, k: k as number, i: k === 3 ? (i as number) : undefined, f: k === 4 ? (f as number) : undefined, b: k === 5 ? (b as boolean) : undefined, seq: seq as number });
    }
    return out;
};

// SendScriptEvent's answer, for the line: {sent: true}, or {sent: false,
// reason}; anything else is shown as it came
const describeSend = (raw: unknown): string => {
    if (typeof raw !== "string") {
        return `answered no string (${typeof raw})`;
    }
    try {
        const o = JSON.parse(raw) as Record<string, unknown> | null;
        if (o && typeof o === "object" && typeof o["sent"] === "boolean") {
            const reason = o["reason"];
            return o["sent"] ? "re-sent" : `not re-sent (${typeof reason === "string" ? reason : "refused"})`;
        }
    } catch (e) {
        // the raw answer below
    }
    return `answered ${raw.slice(0, 40)}`;
};

export class ScriptStateService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        // on unless the client setting scriptRecord is false (propService's
        // guarded read: no settings object reads as on)
        const settings = this.sp.settings["skymp5-client"] as Record<string, unknown> | undefined;
        this.enabled = !settings || settings["scriptRecord"] !== false;
        if (!this.enabled) {
            logTrace(this, "scriptRecord is off in settings: no script record is read, sent or applied; a grant opens its gate as before");
        }
        this.liftStaleMarks();
        // the switch told to the platform's touch hook too, so off stops the
        // "touch" rows where they are made
        this.setTouches(this.enabled);
        this.controller.emitter.on("scriptStateApplyMessage", (e) => this.onRecord(e));
        this.controller.emitter.on("scriptStateOverrideMessage", (e) => this.onOverride(e));
        // ADR-097 decision 2: this game's own player's walk-up and walk-out, as
        // the engine raises them (the platform's sinks of the same
        // TESTriggerEnterEvent and TESTriggerLeaveEvent the VM sends the script
        // events from), each kept for the next update
        this.controller.on("triggerEnter", (e) => this.onOwnTrigger(e.cause, e.target, true));
        this.controller.on("triggerLeave", (e) => this.onOwnTrigger(e.cause, e.target, false));
        this.controller.emitter.on("connectionAccepted", () => this.onConnectionAccepted());
        this.controller.emitter.on("createActorMessage", (e) => this.onOwnActor(e));
        this.controller.on("update", () => this.onUpdate());
    }

    // ScriptCallService's, for every call in the scriptCalls batch: its self
    // and its caller's self are due for a read (the batch names selves this
    // seat owns; a caller's self is judged at its read). JS state alone (the
    // batch's context allows no game call)
    noteCall(self: number, callerSelf: number): void {
        if (!this.enabled) {
            return;
        }
        this.noteDue(self, false, 0);
        if (callerSelf !== self) {
            this.noteDue(callerSelf, false, 0);
        }
    }

    // HostService's, at the release of a grant this seat held (a message
    // handler: JS state alone): the cell's known references are read once
    // more under the released epoch, which the server takes while the cell is
    // unhosted and refuses once another seat is granted (StaleEpoch, ADR-066);
    // a pass still waiting for the cell's records is over, its records left
    // to a guest's look
    onRelease(cell: number, epoch: number): void {
        if (!this.enabled) {
            return;
        }
        let due = 0;
        this.known.forEach((knownCell, id) => {
            if (knownCell === cell) {
                this.noteDue(id, false, epoch);
                due++;
            }
        });
        if (due > 0) {
            logTrace(this, `cell ${cell.toString(16)} released at epoch ${epoch}: ${due} known reference(s) due for the release read`);
        }
        const pass = this.passes.get(cell);
        if (pass) {
            this.passes.delete(cell);
            this.held.forEach((h) => {
                if (h.claim === cell) {
                    h.claim = 0;
                }
            });
            logLab(TAG, `the grant of ${cell.toString(16)} was released before its gate opened: ${pass.applied} of ${pass.taken.size} script record(s) applied, the rest left to a guest's look`);
        }
    }

    // HostService's, when this seat reports a cell it hosts unloaded (its
    // poll, an update's context; JS state alone here): the grace read.
    // The report starts the cell's grace on the server
    // (wire-rules cells.rs GRACE_MS) and the grant stands through it, so the
    // cell's known references are read now at this seat's own epoch
    // (epochForActor at the read) and recorded as the owner's. Behind a
    // successor the release read is refused (the grace's end sends the
    // release and the successor's grant in one tick, and script_state.rs
    // takes a release read only while nobody hosts the cell): an
    // E_SCRIPTSTATE_EPOCH after each hand-off, a change only it carried lost
    // to the record (unless the successor's own
    // records covered it). After this read the release read finds the bytes
    // already sent and sends nothing, unless the grace changed them.
    // Assumed: the cell's references stay readable after its detach
    // for the grace's reads; one the engine freed is not read, and its record
    // stays the last sent
    onUnloaded(cell: number): void {
        if (!this.enabled) {
            return;
        }
        let due = 0;
        this.known.forEach((knownCell, id) => {
            if (knownCell === cell) {
                this.noteDue(id, false, 0, true);
                due++;
            }
        });
        if (due > 0) {
            logTrace(this, `cell ${cell.toString(16)} reported unloaded while hosted here: ${due} known reference(s) due for the grace read`);
        }
    }

    // HostService's, at a grant (a message handler): the cell's gate waits for
    // the pass on the next update (runPasses), which applies the cell's held
    // records and then calls `open`; with the switch off or ApplyScriptState
    // gone, `open` runs on the next update as the grant's two calls did. A
    // second grant of the cell before the first's gate opened replaces it
    // (the first's `open` would find its epoch gone anyway)
    beforeHosting(cell: number, open: () => void): void {
        if (!this.enabled || this.applyMissing) {
            this.controller.once("update", open);
            return;
        }
        this.grantApplied.forEach((applied, id) => {
            if (applied === cell) {
                this.grantApplied.delete(id);
            }
        });
        this.unplayed.forEach((u, id) => {
            if (u.cell === cell) {
                this.unplayed.delete(id);
            }
        });
        const live = this.passes.get(cell);
        this.passes.set(cell, { since: Date.now(), open, after: live ? live.after : [], applied: 0, taken: new Set<number>(), failed: [] });
    }

    // ObjectAnimationService's: `run` after the cell's gate opened (in the
    // same update), or on the next update when no pass waits
    afterHosting(cell: number, run: () => void): void {
        const pass = this.passes.get(cell);
        if (pass) {
            pass.after.push(run);
            return;
        }
        this.controller.once("update", run);
    }

    // RelayedActivationService's, for a relayed entry: `run` at once, or, while
    // a script override of the reference is held here, once it is applied or
    // given up, so the entry runs the scripts in the state the override sets
    afterOverride(localId: number, run: () => void): void {
        const o = this.overrides.get(localId);
        if (o) {
            o.waiting.push(run);
            return;
        }
        run();
    }

    // a script override from the server (a message handler: JS state alone,
    // the read and the apply wait for the update): the state of a world
    // object's scripts a player's own record decides, put back by name
    // on this game's copy, which this game runs as the object's owner. A newer
    // override replaces a held one; the entries waiting for it wait on
    private onOverride(e: ConnectionMessage<ScriptStateOverrideMessage>): void {
        const m = e.message;
        const hex = m.refrId.toString(16);
        if (!this.enabled || this.applyMissing || this.serializeMissing) {
            logTrace(this, `script override ${hex} not applied here (${this.enabled ? "a script-state native is unavailable on this platform" : "scriptRecord is off"})`);
            return;
        }
        if (m.refrId === 0 || m.refrId > LAST_GAME_FILE_ID || !Array.isArray(m.scripts) || m.scripts.length === 0) {
            logError(this, `script override ${hex}: dropped, not a game-file reference's id or no script`);
            return;
        }
        const old = this.overrides.get(m.refrId);
        this.overrides.set(m.refrId, { m, receivedAt: Date.now(), nextTryAt: 0, busy: "", waiting: old ? old.waiting : [] });
    }

    // each held override, once its cell's grant pass (if any) is done: this
    // game's own read of the reference, the override set over it by name,
    // then the result applied as the record's scripts are (ApplyScriptState,
    // under the VM's locks). A busy read or apply tries
    // again after BUSY_RETRY_MS, within BUSY_WINDOW_MS of the override; at the
    // apply, the give-up or a final refusal its waiting entries run
    private applyOverrides(now: number): void {
        for (const [id, o] of Array.from(this.overrides)) {
            if (now < o.nextTryAt) {
                continue;
            }
            const hex = id.toString(16);
            const done = (line: string, error: boolean) => {
                this.overrides.delete(id);
                if (error) {
                    logError(this, `script override ${hex}: ${line}`);
                } else {
                    logLab(TAG, `script override ${hex}: ${line}`);
                }
                for (const run of o.waiting) {
                    run();
                }
            };
            const wait = (why: string) => {
                if (now - o.receivedAt >= BUSY_WINDOW_MS) {
                    done(`given up after ${now - o.receivedAt} ms (${why}); its ${o.waiting.length} waiting entry(ies) run on the copy as it stands`, true);
                    return;
                }
                o.busy = why;
                o.nextTryAt = now + BUSY_RETRY_MS;
            };
            const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(id));
            if (!refr) {
                wait("no reference here");
                continue;
            }
            // the reference's cell's grant pass still applying its served
            // records: the override waits for the pass, so it goes over them
            const parent = refr.getParentCell();
            if (parent && this.passes.has(parent.getFormID())) {
                continue;
            }
            let raw: unknown;
            try {
                raw = this.sp.callNative("TESModPlatform", "SerializeScriptState", undefined, refr);
            } catch (e) {
                done(`not applied, SerializeScriptState threw (${String(e).slice(0, 60)})`, true);
                continue;
            }
            const read = typeof raw === "string" && raw !== "" ? parseRead(raw) : ({ kind: "bad", why: "the native refused the read (the platform log has the reason)" } as ReadAnswer);
            if (read.kind === "busy") {
                wait(`busy: ${read.busy}`);
                continue;
            }
            if (read.kind === "bad") {
                done(`not applied, ${read.why}`, true);
                continue;
            }
            const merged = overrideByName(read.scripts, read.names, o.m.scripts);
            let applied: unknown;
            try {
                applied = this.sp.callNative("TESModPlatform", "ApplyScriptState", undefined, refr, JSON.stringify(merged.scripts));
            } catch (e) {
                this.applyGone(e);
                done("not applied, ApplyScriptState is unavailable on this platform", true);
                continue;
            }
            const answer = typeof applied === "string" ? parseApply(applied) : undefined;
            if (!answer) {
                done(`not applied, the native answered ${typeof applied === "string" ? `no JSON object (${applied.slice(0, 60)})` : `no string (${typeof applied})`}`, true);
                continue;
            }
            if (!answer.applied) {
                if (answer.retry) {
                    wait(answer.reason !== "" ? answer.reason : "refused");
                } else {
                    done(`not applied, final: ${answer.reason !== "" ? answer.reason : "refused"}`, true);
                }
                continue;
            }
            const named = o.m.scripts.map((p) => `${p.type} to "${p.state}"${p.vars.length > 0 ? ` with ${p.vars.map((v) => v.name).join(", ")}` : ""}`).join("; ");
            done(`put back by name (${named})${merged.left.length > 0 ? `, left: ${merged.left.join(", ")}` : ""}${answer.reason !== "" ? ` (${answer.reason})` : ""}; ${o.waiting.length} waiting entry(ies) run`, false);
        }
    }

    // ADR-097 decision 2, RelayedActivationService's and this service's own:
    // a player's stack on a world object this game runs, held until the
    // apply of that player's image lands. `player` is the player's server id;
    // `release` lets the stack through (the relayed entry or press played,
    // this game's own player's held event sent again); `raiseWalkOut` raises
    // that player's walk-out on this copy, for a walk-up at an object with
    // trigger events. The apply waits for the object's cell's grant pass and
    // for a quiet read; an object that needs none (no record, no visit of it
    // taught) is let through at once, its visit's pre-image the read now or,
    // the object busy, the next quiet one
    beforeStack(localId: number, player: number, start: StackStart, release: () => void, raiseWalkOut?: () => void): void {
        if (!this.enabled || this.serializeMissing || this.applyMissing || localId === 0 || localId > LAST_GAME_FILE_ID) {
            release();
            return;
        }
        const queue = this.applies.get(localId) ?? [];
        queue.push({ object: localId, player: player >>> 0, start, release, raiseWalkOut, receivedAt: Date.now(), nextTryAt: 0, steps: undefined, at: 0, read: undefined, raisedUpdates: 0, busy: "" });
        this.applies.set(localId, queue);
    }

    // ScriptCallService's: a call of the seam's batch that taught `player`
    // something it keeps, its calling object `object` (JS state alone)
    noteTeach(object: number, player: number): void {
        if (!this.enabled) {
            return;
        }
        if (this.oneTime.teach(object, player >>> 0)) {
            this.markHold(object);
            if (this.say(object, "taught", Date.now())) {
                logLab("verb:one-time", `${(player >>> 0).toString(16)}'s visit at ${object.toString(16)} taught: its read at the visit's end names it`);
            }
        } else if (this.say(object, "taught-none", Date.now())) {
            logLab("verb:one-time", `${(player >>> 0).toString(16)} taught at ${object.toString(16)} with no visit of it open here: nothing marked`);
        }
    }

    // the engine's own trigger event of this game's own player, kept for the
    // next update (the sink's task: no game call in its handler)
    private onOwnTrigger(cause: ObjectReference | null | undefined, target: ObjectReference | null | undefined, enter: boolean): void {
        if (!this.enabled || !cause || !target || cause.getFormID() !== PLAYER_ID) {
            return;
        }
        const object = target.getFormID();
        if (object === 0 || object > LAST_GAME_FILE_ID || this.ownTriggers.length >= KNOWN_MAX) {
            return;
        }
        this.ownTriggers.push({ object, enter });
    }

    // this game's own player's walk-ups and walk-outs at triggers in cells it
    // hosts: at a trigger the gate holds (marked, the presser rule on, the
    // platform's switch there) the held event waits for its apply and is
    // sent again through SendTriggerEvent; elsewhere it ran as the engine's
    // own, and its visit opens (its pre-image the next quiet read) or ends
    private takeOwnTriggers(now: number): void {
        const own = this.controller.lookupListener(RemoteServer).getMyRemoteRefrId() % 0x100000000;
        const taken = this.ownTriggers;
        this.ownTriggers = [];
        if (own <= 0) {
            return;
        }
        for (const t of taken) {
            const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(t.object));
            if (!refr || this.controller.lookupListener(HostService).epochForActor(refr) === 0) {
                continue;
            }
            const start: StackStart = t.enter ? "walk-up" : "walk-out";
            const held = this.oneTime.marked(t.object) && presserRule() && !this.holdMissing;
            if (!held) {
                this.oneTime.released(t.object, own, start, undefined, now);
                this.noteDue(t.object, false, 0);
                continue;
            }
            const send = (event: string) => () => {
                const trigger = this.sp.ObjectReference.from(this.sp.Game.getFormEx(t.object));
                const player = this.sp.Game.getPlayer();
                if (!trigger || !player) {
                    return;
                }
                try {
                    this.sp.callNative("TESModPlatform", "SendTriggerEvent", undefined, trigger, event, player);
                } catch (e) {
                    logError(this, `one-time ${t.object.toString(16)}: SendTriggerEvent threw (${String(e).slice(0, 60)}); this game's own player's held ${event} is lost`);
                }
            };
            this.beforeStack(t.object, own, start, send(t.enter ? "OnTriggerEnter" : "OnTriggerLeave"), send("OnTriggerLeave"));
        }
    }

    // the platform's gate holds this game's own player's events at the object
    // (setOneTimeHold); an older platform without the switch holds none, said
    // once, and its own player's events run as the engine's own
    private markHold(object: number): void {
        if (this.holdMissing) {
            return;
        }
        try {
            if (this.sp.setOneTimeHold(object, true) === false) {
                logError(this, `one-time ${object.toString(16)}: setOneTimeHold refused it; this game's own player's events there run unheld`);
            }
        } catch (e) {
            this.holdMissing = true;
            logLab("verb:one-time", `setOneTimeHold unavailable on this platform (${e}); this game's own player's events run unheld`);
        }
    }

    // the object as a quiet read has it (its scripts and its own disabled
    // flag), its busy text, or undefined for a read the native refused
    private readObject(refr: ObjectReference): ObjectRead | string | undefined {
        let raw: unknown;
        try {
            raw = this.sp.callNative("TESModPlatform", "SerializeScriptState", undefined, refr);
        } catch (e) {
            return undefined;
        }
        if (typeof raw !== "string" || raw === "") {
            return undefined;
        }
        const read = parseRead(raw);
        if (read.kind === "busy") {
            return read.busy;
        }
        if (read.kind === "bad") {
            return undefined;
        }
        return { scripts: read.scripts, disabled: refr.isDisabled() };
    }

    // each object's first held stack: its steps planned from a quiet read
    // (ADR-097 decision 2's order: an image set, a raised walk-out, a wait
    // for that stack's end, the image set again, the stack let through), each
    // carried out as far as the update allows. The give-up (HOLD_MAX_MS after
    // its arrival, a final refusal of the apply) lets the stack through on
    // the copy as it stands, said
    private runApplies(now: number): void {
        for (const [object, queue] of Array.from(this.applies)) {
            const a = queue[0];
            if (!a) {
                this.applies.delete(object);
                continue;
            }
            if (now < a.nextTryAt) {
                continue;
            }
            try {
                if (this.stepApply(a, now)) {
                    queue.shift();
                    if (queue.length === 0) {
                        this.applies.delete(object);
                    }
                }
            } catch (e) {
                queue.shift();
                logError(this, `one-time ${object.toString(16)}: its apply threw`, e);
                a.release();
            }
        }
    }

    // one held stack's steps, as far as this update allows; true once it is
    // let through
    private stepApply(a: OneTimeApply, now: number): boolean {
        const hex = a.object.toString(16);
        const who = a.player.toString(16);
        const letThrough = (pre: ObjectRead | undefined, line: string) => {
            this.oneTime.released(a.object, a.player, a.start, pre, now);
            a.release();
            this.noteDue(a.object, false, 0);
            if (this.oneTime.marked(a.object)) {
                this.markHold(a.object);
            }
            if (line !== "") {
                logLab("verb:one-time", `${hex} ${a.start} by ${who}: ${line}`);
            }
            return true;
        };
        const wait = (why: string) => {
            if (now - a.receivedAt >= HOLD_MAX_MS) {
                logError(this, `one-time ${hex} ${a.start} by ${who}: given up after ${now - a.receivedAt} ms (${why}); let through on the copy as it stands`);
                return letThrough(undefined, "");
            }
            a.busy = why;
            a.nextTryAt = now + BUSY_RETRY_MS;
            return false;
        };
        const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(a.object));
        if (!refr) {
            return letThrough(undefined, "no reference here, let through");
        }
        const parent = refr.getParentCell();
        if (parent && this.passes.has(parent.getFormID())) {
            return false;
        }
        if (!a.steps) {
            const read = this.readObject(refr);
            if (read === undefined) {
                // no record of this object is read here (no script, the trap
                // family): nothing to apply, no visit
                a.release();
                return true;
            }
            const needs = this.oneTime.marked(a.object);
            if (typeof read === "string") {
                return needs ? wait(`busy: ${read}`) : letThrough(undefined, "");
            }
            a.read = read;
            a.steps = this.oneTime.plan(a.object, a.player, a.start, read);
        }
        while (a.at < a.steps.length) {
            const step = a.steps[a.at];
            if (step.do === "set") {
                if (!a.read) {
                    const read = this.readObject(refr);
                    if (typeof read !== "object") {
                        return wait(typeof read === "string" ? `busy: ${read}` : "the read refused");
                    }
                    a.read = read;
                }
                const merged = setImage(a.read.scripts, step.image);
                let applied: unknown;
                try {
                    applied = this.sp.callNative("TESModPlatform", "ApplyScriptState", undefined, refr, JSON.stringify(merged.scripts));
                } catch (e) {
                    this.applyGone(e);
                    return letThrough(undefined, "ApplyScriptState is unavailable on this platform, let through as it stands");
                }
                const answer = typeof applied === "string" ? parseApply(applied) : undefined;
                if (!answer || !answer.applied) {
                    if (answer && answer.retry) {
                        a.read = undefined;
                        return wait(answer.reason !== "" ? answer.reason : "refused");
                    }
                    return letThrough(undefined, `its image not applied (${answer ? answer.reason : "no answer"}), let through as it stands`);
                }
                if (merged.left.length > 0) {
                    logLab("verb:one-time", `${hex} ${a.start} by ${who}: its image set, left: ${merged.left.join(", ")}`);
                }
                a.read = undefined;
                a.at++;
            } else if (step.do === "raise-walk-out") {
                if (a.raiseWalkOut) {
                    a.raiseWalkOut();
                }
                a.raisedUpdates = 0;
                a.at++;
                // the raised stack runs on the VM's next updates
                return false;
            } else if (step.do === "wait-quiet") {
                a.raisedUpdates++;
                if (a.raisedUpdates < WALK_OUT_UPDATES) {
                    return false;
                }
                const read = this.readObject(refr);
                if (typeof read !== "object") {
                    return wait(typeof read === "string" ? `busy after its walk-out: ${read}` : "the read refused");
                }
                a.read = read;
                a.at++;
            } else {
                // the copy as the stack is let through: the visit's pre-image,
                // the plan's own read when no image was set since
                const pre = a.read ?? this.readObject(refr);
                if (typeof pre === "string") {
                    return wait(`busy: ${pre}`);
                }
                const did = a.steps.filter((x) => x.do !== "release").map((x) => (x.do === "set" ? "image set" : x.do === "raise-walk-out" ? "walk-out raised" : "its stack ended")).join(", ");
                return letThrough(pre, did !== "" ? `${did}, let through` : "");
            }
        }
        return false;
    }

    // a record of the reference was applied by the cell's last grant's pass
    // with its view played, current here, or none to play (the rung's review:
    // a view the gate gave up leaves the graph unset)
    appliedAtGrant(localId: number): boolean {
        return this.grantApplied.has(localId);
    }

    // the view of a record the cell's last grant's pass applied without
    // playing it (no 3D before the gate opened): its script stands on that
    // view's side already, so ObjectAnimationService puts the graph there once
    // its 3D comes (placeOnSide) and feeds the script no turn
    unplayedViewAtGrant(localId: number): string | undefined {
        const u = this.unplayed.get(localId);
        return u !== undefined ? u.view : undefined;
    }

    // remoteServer's: whether a record with a view stands for the reference,
    // still being applied ("pending") or applied ("applied", its view played or
    // current here); "none" leaves the record's lastAnimation replay as it was
    viewOf(localId: number): "none" | "pending" | "applied" {
        return this.views.get(localId) ?? "none";
    }

    private noteDue(localId: number, hop: boolean, epoch: number, grace = false): void {
        if (this.serializeMissing || localId === 0 || localId === PLAYER_ID || localId > LAST_GAME_FILE_ID) {
            return;
        }
        const live = this.due.get(localId);
        if (live) {
            // a direct reason outranks a hop, a release's epoch outranks none,
            // and a grace read's mark stays
            live.hop = live.hop && hop;
            if (epoch !== 0) {
                live.epoch = epoch;
            }
            live.grace = live.grace || grace;
            return;
        }
        const now = Date.now();
        const refusedUntil = this.refused.get(localId);
        if (refusedUntil !== undefined && now < refusedUntil) {
            return;
        }
        if (this.due.size >= DUE_MAX) {
            this.dueDropped++;
            return;
        }
        const lastRead = this.lastRead.get(localId);
        this.due.set(localId, {
            notBefore: lastRead === undefined ? now : Math.max(now, lastRead + READ_EVERY_MS),
            hop,
            epoch,
            grace,
            busySince: 0,
            busy: "",
        });
    }

    // a record from the server (a message handler: JS state and the pending
    // mark alone, the apply waits for the update). The newer record replaces
    // a held one. The mark is set for a record with a view that a guest would
    // apply (this seat's seq for the form, SpSnippetService's JS state, not
    // above the record's): one a guest would drop holds no load event, and a
    // new owner applies it in a cell whose load is over
    private onRecord(e: ConnectionMessage<ScriptStateApplyMessage>): void {
        const m = e.message;
        const hex = m.formId.toString(16);
        if (!this.enabled || this.applyMissing) {
            if (!this.recordsIgnoredSaid) {
                this.recordsIgnoredSaid = true;
                logTrace(this, `script records are not applied here (${this.enabled ? "ApplyScriptState is unavailable on this platform" : "scriptRecord is off"}): ${hex}'s and every later one ignored`);
            }
            return;
        }
        if (m.formId === 0 || m.formId > LAST_GAME_FILE_ID) {
            logError(this, `script state ${hex} from the record: dropped, not a game-file reference's id`);
            return;
        }
        const scripts = pickScripts(m.scripts);
        if (typeof scripts === "string") {
            logError(this, `script state ${hex} from the record: dropped, it does not parse (${scripts})`);
            return;
        }
        // ADR-097 decision 2: the object's one-time record as the server keeps
        // it, for this game's applies should it run the object's scripts
        if (m.pre && m.made && Array.isArray(m.doneFor)) {
            this.oneTime.setRecord(m.formId, { pre: m.pre, made: m.made, doneFor: m.doneFor.map((p) => p >>> 0) });
            this.markHold(m.formId);
        }
        const view = typeof m.event === "string" ? m.event : "";
        const graph = pickGraphVars(m.graphVars);
        if (graph.bad > 0) {
            logError(this, `script state ${hex} from the record: ${graph.bad} graph variable(s) dropped, not the wire's shape`);
        }
        const last = this.controller.lookupListener(SpSnippetService).seqOf(m.formId);
        const mark = view !== "" && (last === undefined || last <= m.seq);
        const old = this.held.get(m.formId);
        // a kept mark keeps the events its gate held at the platform (the
        // apply answers them); a lowered one hands them to this record, re-sent
        // after its apply or its give-up
        let carried = old !== undefined ? old.carried : [];
        let marked = false;
        if (mark) {
            marked = (old !== undefined && old.marked) || this.setPending(m.formId, true);
        } else if (old !== undefined && old.marked) {
            carried = carried.concat(this.release(m.formId));
        }
        this.held.set(m.formId, {
            m,
            scripts: JSON.stringify(scripts),
            view,
            receivedAt: Date.now(),
            foundAt: 0,
            marked,
            carried,
            claim: old !== undefined ? old.claim : 0,
            phase: "apply",
            nextTryAt: 0,
            appliedAt: 0,
            reason: "",
            viewTries: 0,
            vars: graph.vars,
            graph: typeof m.graph === "string" ? m.graph : "",
        });
        if (view !== "") {
            this.views.set(m.formId, "pending");
        } else {
            this.views.delete(m.formId);
        }
        this.persistMarks();
    }

    // a new connection (NetworkingService's connectionAccepted, ahead of all
    // its messages; questStageService's and magicEffectsService's reset): a
    // fresh table on the server's side (a login, a reconnect, a restart), which
    // serves its records again. Not the player's own CreateActor: the login's
    // subscription pass sends the create words in the order of its set of
    // emitters (MpObjectReference.cpp, a std::set of pointers), so a record can
    // come before it and was wiped (the rung's review). A message handler: the
    // marks are lowered here (a table write), the load events they held are
    // re-sent on the next update
    private onConnectionAccepted(): void {
        this.held.forEach((h, id) => {
            this.queueResend(id, h.marked ? h.carried.concat(this.release(id)) : h.carried);
        });
        this.held.clear();
        this.overrides.clear();
        this.oneTime.clear();
        this.ownTriggers = [];
        this.applies.forEach((queue) => queue.forEach((a) => a.release()));
        this.applies.clear();
        this.views.clear();
        this.passes.clear();
        this.grantApplied.clear();
        this.unplayed.clear();
        this.due.clear();
        this.lastSent.clear();
        this.lastGraph.clear();
        this.known.clear();
        this.lastRead.clear();
        this.refused.clear();
        this.persistMarks();
    }

    // the player's own actor: HostService drops the last connection's grants
    // and epochs only here (hostService.ts's onCreateActor), so a read between
    // the new connection and this word went out under an old epoch, refused,
    // while its FNV stood here as sent (the rung's delta review, N4): the send
    // baselines and the due reads start over again; the held records are this
    // connection's and stay
    private onOwnActor(e: ConnectionMessage<CreateActorMessage>): void {
        if (!e.message.isMe) {
            return;
        }
        this.lastSent.clear();
        this.lastGraph.clear();
        this.due.clear();
    }

    private onUpdate(): void {
        // a reload's stale marks are lowered whatever the switch says, and
        // their held events go back to the engine's scripts
        if (this.resends.size > 0) {
            this.resendQueued();
        }
        if (!this.enabled) {
            return;
        }
        const now = Date.now();
        // a grant's pass first: the cell's served records land, then an
        // override goes back over them
        if (this.passes.size > 0) {
            this.runPasses(now);
        }
        if (this.overrides.size > 0) {
            this.applyOverrides(now);
        }
        if (this.ownTriggers.length > 0) {
            this.takeOwnTriggers(now);
        }
        if (this.applies.size > 0) {
            this.runApplies(now);
        }
        if (this.held.size > 0) {
            this.lookHeld(now);
        }
        if (this.due.size > 0 && !this.serializeMissing) {
            this.readDue(now);
        }
        if (now - this.lastSweep >= SWEEP_MS) {
            this.lastSweep = now;
            this.sweep(now);
        }
    }

    // the grants' passes: each takes the held records whose reference stands
    // in its cell and applies them as the new owner's, then opens the gate,
    // or opens it GATE_TIMEOUT_MS after the grant whatever is left. A record
    // whose step throws is given up there and the pass goes on (the rung's
    // review: one throw kept a gate shut past its timeout)
    private runPasses(now: number): void {
        const host = this.controller.lookupListener(HostService);
        for (const [cell, pass] of Array.from(this.passes.entries())) {
            if (this.passes.get(cell) !== pass) {
                continue;
            }
            if (!host.hostsCell(cell)) {
                // the grant is gone without its release (the connection's reset)
                this.passes.delete(cell);
                continue;
            }
            let waiting = 0;
            this.held.forEach((h, id) => {
                if (h.claim !== 0 && h.claim !== cell) {
                    return;
                }
                try {
                    const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(id));
                    if (h.claim === 0) {
                        const parent = refr ? refr.getParentCell() : null;
                        if (!parent || parent.getFormID() !== cell) {
                            return;
                        }
                        h.claim = cell;
                    }
                    pass.taken.add(id);
                    if (!this.step(id, h, refr, now, cell, pass)) {
                        waiting++;
                    }
                } catch (e) {
                    logError(this, `script state ${id.toString(16)} at the grant of ${cell.toString(16)} threw, given up`, e);
                    pass.failed.push(`${id.toString(16)} (threw)`);
                    // thrown after its apply: the script holds the record's
                    // state, so its graph goes on the record's side (its view
                    // unplayed) or the re-sync stands aside (no view), never
                    // fed from this seat's stale side (the delta review, N3)
                    if (h.phase === "view") {
                        if (h.view !== "") {
                            this.unplayed.set(id, { cell, view: h.view });
                        } else {
                            this.grantApplied.set(id, cell);
                        }
                    }
                    this.safeGiveUp(id, h);
                }
            });
            if (this.passes.get(cell) !== pass) {
                // closed inside a step (ApplyScriptState gone)
                continue;
            }
            if (waiting > 0 && now - pass.since < GATE_TIMEOUT_MS) {
                continue;
            }
            this.closePass(cell, pass, now);
        }
    }

    // the gate opens: what is left of the pass is given up (its marks
    // lifted), HostService's `open` runs, then what waited for the gate
    private closePass(cell: number, pass: Pass, now: number): void {
        const cellHex = cell.toString(16);
        this.passes.delete(cell);
        const left: string[] = pass.failed.slice();
        this.held.forEach((h, id) => {
            if (h.claim !== cell) {
                return;
            }
            const hex = id.toString(16);
            left.push(h.phase === "apply" ? `${hex} (${h.reason !== "" ? h.reason : "not tried"})` : `${hex} (view ${h.view}: no 3D)`);
            if (h.phase === "view") {
                // applied, its view not played: ObjectAnimationService puts
                // the graph on the record's side once its 3D comes
                // (appliedAtGrant stays false)
                this.unplayed.set(id, { cell, view: h.view });
            }
            this.safeGiveUp(id, h);
        });
        try {
            pass.open();
        } catch (e) {
            logError(this, `the gate of ${cellHex} threw at its opening`, e);
        }
        const taken = pass.taken.size;
        if (left.length === 0 && pass.applied === taken) {
            if (taken > 0) {
                logLab(TAG, `script records applied at the grant of ${cellHex}: ${pass.applied} of ${taken} in ${now - pass.since} ms, the gate open`);
            }
        } else {
            logLab(TAG, `the gate of ${cellHex} opened after ${now - pass.since} ms: ${pass.applied} of ${taken} script record(s) applied${left.length > 0 ? `, left: ${left.join(", ")}` : ""}`);
        }
        for (const run of pass.after) {
            try {
                run();
            } catch (e) {
                logError(this, `after the gate of ${cellHex}: a hosting step threw`, e);
            }
        }
    }

    // the records no pass takes: a guest's, or one for a cell this seat
    // already hosts (dropped). Who applies is judged at each try, after
    // GRANT_GRACE_MS (a grant may still follow its records)
    private lookHeld(now: number): void {
        const host = this.controller.lookupListener(HostService);
        const snippets = this.controller.lookupListener(SpSnippetService);
        this.held.forEach((h, id) => {
            if (h.claim !== 0) {
                if (this.passes.has(h.claim)) {
                    return;
                }
                h.claim = 0;
            }
            if (now < h.nextTryAt || now - h.receivedAt < GRANT_GRACE_MS) {
                return;
            }
            try {
                this.lookOne(id, h, now, host, snippets);
            } catch (e) {
                logError(this, `script state ${id.toString(16)} from the record threw, given up`, e);
                this.safeGiveUp(id, h);
            }
        });
    }

    // one held record's look: its window counts from the first try that
    // found its reference (the rung's review: from the arrival it ran out
    // inside a login's save load), a backstop from the arrival when none did
    private lookOne(id: number, h: Held, now: number, host: HostService, snippets: SpSnippetService): void {
        const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(id));
        if (!refr) {
            if (now - h.receivedAt >= HOLD_MAX_MS) {
                this.giveUp(id, h, `not applied, no reference here in ${now - h.receivedAt} ms`);
                return;
            }
            h.reason = "no reference here";
            h.nextTryAt = now + APPLY_RETRY_MS;
            return;
        }
        if (h.foundAt === 0) {
            h.foundAt = now;
        }
        if (h.phase === "apply" && now - h.foundAt >= GUEST_WINDOW_MS) {
            this.giveUp(id, h, `not applied in ${now - h.foundAt} ms from its reference (${h.reason !== "" ? h.reason : "not tried"})`);
            return;
        }
        if (h.phase === "view" && now - h.appliedAt >= GUEST_WINDOW_MS) {
            // the view stays kept (ObjectAnimationService.keepView at the
            // apply): it plays at the reference's next 3D load
            this.giveUp(id, h, `its view ${h.view} not played, no 3D in ${now - h.appliedAt} ms`);
            return;
        }
        const parent = refr.getParentCell();
        const cellId = parent ? parent.getFormID() : 0;
        if (cellId !== 0 && host.hostsCell(cellId)) {
            if (this.passes.has(cellId)) {
                h.claim = cellId;
                return;
            }
            if (h.phase === "view") {
                // a guest's view not played before this seat took the cell:
                // the graph is this seat's script's now, a late play would
                // move it off a script that may have turned since
                logTrace(this, `script state ${id.toString(16)}: the record's view ${h.view} not played, cell ${cellId.toString(16)} is hosted here now`);
                this.finish(id, h);
                return;
            }
            this.giveUp(id, h, `dropped, cell ${cellId.toString(16)} is hosted here and no grant of it is pending`);
            return;
        }
        if (h.phase === "apply") {
            if (this.sp.Actor.from(refr)) {
                this.giveUp(id, h, "dropped, an actor's record (its simulator's state is a later rung)");
                return;
            }
            const last = snippets.seqOf(id);
            if (last !== undefined && last > h.m.seq) {
                this.giveUp(id, h, `dropped, this seat's view is newer (seq ${last} above the record's ${h.m.seq})`);
                return;
            }
        }
        this.step(id, h, refr, now, 0, undefined);
    }

    // one record's next step on this update; true when it is over (applied
    // and its view played or current, or given up). `pass` is the grant's
    // whose cell is `cell`, undefined (cell 0) for a guest's
    private step(id: number, h: Held, refr: ObjectReference | null, now: number, cell: number, pass: Pass | undefined): boolean {
        if (now < h.nextTryAt) {
            return false;
        }
        if (!refr) {
            h.reason = "no reference here";
            h.nextTryAt = now + APPLY_RETRY_MS;
            return false;
        }
        if (h.phase === "apply") {
            const next = this.apply(id, h, refr, now, cell, pass);
            if (next !== "view") {
                return next === "over";
            }
        }
        return this.playView(id, h, refr, now, cell);
    }

    // ApplyScriptState, then the held load events re-sent, the seq raised;
    // "view" when the record's view is still to play here
    private apply(id: number, h: Held, refr: ObjectReference, now: number, cell: number, pass: Pass | undefined): "retry" | "view" | "over" {
        const hex = id.toString(16);
        let raw: unknown;
        try {
            raw = this.sp.callNative("TESModPlatform", "ApplyScriptState", undefined, refr, h.scripts);
        } catch (e) {
            this.applyGone(e);
            return "over";
        }
        const answer = typeof raw === "string" ? parseApply(raw) : undefined;
        if (!answer) {
            this.giveUp(id, h, `not applied, the native answered ${typeof raw === "string" ? `no JSON object (${raw.slice(0, 60)})` : `no string (${typeof raw})`}`);
            return "over";
        }
        if (!answer.applied) {
            h.reason = answer.reason !== "" ? answer.reason : "refused";
            if (!answer.retry) {
                // the platform will never take it (a type or count that does
                // not match): given up now, no 250 ms retries (the rung's review)
                if (pass) {
                    pass.failed.push(`${hex} (${h.reason})`);
                }
                this.giveUp(id, h, `not applied, final: ${h.reason}`);
                return "over";
            }
            h.nextTryAt = now + APPLY_RETRY_MS;
            return "retry";
        }
        // applied: the platform lifted the pending mark itself
        h.marked = false;
        h.phase = "view";
        h.appliedAt = now;
        this.persistMarks();
        if (answer.fnvAfter !== undefined) {
            this.setLastSent(id, answer.fnvAfter);
        }
        const parent = refr.getParentCell();
        this.rememberKnown(id, parent ? parent.getFormID() : 0);
        const resent = this.resend(refr, unique(answer.blanked.concat(h.carried)));
        h.carried = [];
        const snippets = this.controller.lookupListener(SpSnippetService);
        const animations = this.controller.lookupListener(ObjectAnimationService);
        // the script holds the record's state from here: a pillar's script
        // side is its view's, and a grant feeds it no turn
        animations.noteRecordApplied(id, h.view);
        const last = snippets.seqOf(id);
        // current: this seat's seq is the record's and the 3D now loaded has
        // shown the object's last animation ("view Trigger01
        // current (seq 4)" was judged from a play before a teleport out and
        // back, the pillars at their default faces)
        const viewReplay = h.view !== "" && (last !== h.m.seq || !animations.shownHere(refr));
        // a served graph state is
        // restored through the engine's own 3D-load restore in place of the
        // view's replay (ApplyGraphState); one that waits for this 3D's graph
        // is tried again at the view's turn, and one refused (or older than a
        // relay this seat took) leaves the view to play as before
        let graphText = "";
        let graphRestored = false;
        const restore = h.graph !== "" ? graphRestore({ last, seq: h.m.seq, tookHere: animations.tookHere(refr) }) : undefined;
        if (restore?.why === "past") {
            graphText = `; graph state not restored, a relay past its seq ${h.m.seq} came (seq ${last})`;
            h.graph = "";
        } else if (restore?.why === "played") {
            graphText = `; graph state not restored, the relay of its seq ${h.m.seq} played here`;
            h.graph = "";
        } else if (h.graph !== "") {
            const g = this.applyGraph(refr, h.graph);
            if (g.applied) {
                graphRestored = true;
                graphText = `; graph state ${g.how} (${g.bytes} bytes)`;
                this.setLastGraph(id, fnvOfText(h.graph));
                h.graph = "";
                if (restore?.dropHeld && animations.dropHeldPlay(id)) {
                    graphText += ", its held play dropped";
                }
            } else if (g.retry) {
                graphText = `; graph state waits (${g.reason})`;
            } else {
                graphText = `; graph state not restored (${g.reason})${h.view !== "" ? ", the view plays" : ""}`;
                h.graph = "";
            }
        }
        const replay = !graphRestored && (h.graph !== "" || viewReplay);
        snippets.raiseSeq(id, h.m.seq);
        // the record's graph variables, each by its own
        // seq against the one kept here, set before the view plays (one with
        // no 3D here is kept and set at its load: a graph variable lives on
        // the 3D's graph)
        const graph = h.vars.length > 0 ? animations.applyRecordVariables(refr, h.vars) : undefined;
        if (replay && viewReplay) {
            // kept before it plays: a view that finds no 3D in its window
            // still plays at the reference's next 3D load
            animations.keepView(refr, h.view, h.m.seq);
        }
        if (pass) {
            pass.applied++;
            // the re-sync steps aside once the graph is settled too: here when
            // there is no view to play, else when it plays (playView)
            if (!replay) {
                this.grantApplied.set(id, cell);
            }
        }
        // two lines, the fields a probe reads first: the console tee cuts a
        // line near 128 bytes (InGameConsolePrinter.cpp, ScriptCallService's
        // census note); the first reads stacks and hold, the second the resolved and
        // seat-local counts
        const here = last === undefined ? "none here" : last === h.m.seq ? `${last} here, not on this 3D` : `${last} here`;
        const viewText = (h.view === "" ? "no view" : graphRestored ? `view ${h.view} not replayed, the graph state stands for it` : viewReplay ? `view ${h.view} to play (seq ${h.m.seq}, ${here})` : `view ${h.view} current (seq ${h.m.seq})`) + graphText;
        logLab(TAG, `script state ${hex} applied ${pass ? `at the grant of ${cell.toString(16)}` : "as a guest"}: stacks ${show(answer.stacksOnObject)}, hold ${show(answer.holdUs)} us; ${show(answer.resolved)} resolved, ${show(answer.none)} none, ${show(answer.seatLocal)} seat-local`);
        logLab(TAG, `script state ${hex}: ${resent}; ${viewText}${answer.refusedScripts > 0 ? `; ${answer.refusedScripts} of ${answer.scripts} script(s) refused` : ""}, +${now - h.receivedAt} ms`);
        if (graph !== undefined) {
            logLab(TAG, `script state ${hex}: ${h.vars.length} graph variable(s), ${graph.set} set, ${graph.waiting} kept for its 3D, ${graph.current} current`);
        }
        if (!replay) {
            this.finish(id, h);
            return "over";
        }
        h.nextTryAt = now;
        return "view";
    }

    // the record's view through the relay's own play (the side jump first,
    // ObjectAnimationService.playRelayed), once the reference's 3D is here. A
    // new owner plays it once, whatever relay came meanwhile: its script holds
    // the record's state, and a Trigger02 or Trigger03 view's jump brings the
    // graph to that state's side (the plan's mid-turn hand-off; the rung's
    // review); a Trigger01 view has no jump (no StartState01) and a graph off
    // Side01 refuses it, the plan's declared risk until rung 4. A guest
    // skips the view when a relay past the record's seq was taken meanwhile
    // (its play is the newer view), and plays up to VIEW_TRIES times
    private playView(id: number, h: Held, refr: ObjectReference, now: number, cell: number): boolean {
        const last = this.controller.lookupListener(SpSnippetService).seqOf(id);
        if (cell === 0 && last !== undefined && last > h.m.seq) {
            logTrace(this, `script state ${id.toString(16)}: the record's view ${h.view} not played, a relay past its seq ${h.m.seq} came (seq ${last})`);
            this.finish(id, h);
            return true;
        }
        if (!refr.is3DLoaded()) {
            h.nextTryAt = now + VIEW_WAIT_MS;
            return false;
        }
        // a graph state that
        // waited for this 3D's graph, tried again before the view
        if (h.graph !== "") {
            const g = this.applyGraph(refr, h.graph);
            h.viewTries++;
            if (g.applied) {
                logLab(TAG, `script state ${id.toString(16)}: graph state ${g.how} (${g.bytes} bytes) at try ${h.viewTries}${h.view !== "" ? `, view ${h.view} not replayed` : ""}`);
                this.setLastGraph(id, fnvOfText(h.graph));
                h.graph = "";
                if (cell !== 0) {
                    this.grantApplied.set(id, cell);
                }
                this.finish(id, h);
                return true;
            }
            if (g.retry && h.viewTries < VIEW_TRIES) {
                h.nextTryAt = now + VIEW_RETRY_MS;
                return false;
            }
            logLab(TAG, `script state ${id.toString(16)}: graph state not restored after ${h.viewTries} try(s) (${g.reason})${h.view !== "" ? `, view ${h.view} plays` : ""}`);
            h.graph = "";
            h.viewTries = 0;
            if (h.view === "") {
                if (cell !== 0) {
                    this.grantApplied.set(id, cell);
                }
                this.finish(id, h);
                return true;
            }
            this.controller.lookupListener(ObjectAnimationService).keepView(refr, h.view, h.m.seq);
        }
        h.viewTries++;
        // the kept graph variables this 3D has not had go first
        this.controller.lookupListener(ObjectAnimationService).showVariables(refr);
        const taken = this.controller.lookupListener(ObjectAnimationService).playRelayed(refr, h.view, "the script record", undefined, true, h.m.seq);
        if (cell !== 0) {
            this.grantApplied.set(id, cell);
        }
        if (taken || cell !== 0 || h.viewTries >= VIEW_TRIES) {
            this.finish(id, h);
            return true;
        }
        h.nextTryAt = now + VIEW_RETRY_MS;
        return false;
    }

    // the load events the gate held while the record was pending, each sent
    // once to the reference's scripts (SendScriptEvent, unseenOnly false: the
    // engine raised them and the gate held them), for the apply's line
    private resend(refr: ObjectReference, names: string[]): string {
        if (names.length === 0) {
            return "nothing blanked";
        }
        if (this.sendEventMissing) {
            return `blanked ${names.join(" and ")}, not re-sent (SendScriptEvent unavailable)`;
        }
        const out: string[] = [];
        for (const name of names) {
            try {
                out.push(`${name} ${describeSend(this.sp.callNative("TESModPlatform", "SendScriptEvent", undefined, refr, name, false))}`);
            } catch (e) {
                this.sendEventMissing = true;
                logLab(TAG, `SendScriptEvent unavailable on this platform (${e}); held load events are not re-sent`);
                out.push(`${name} not re-sent`);
                break;
            }
        }
        if (out.length === names.length && out.every((o, i) => o === `${names[i]} re-sent`)) {
            return `blanked ${names.join(" and ")} re-sent`;
        }
        return `blanked ${out.join(", ")}`;
    }

    // the held load events of a lowered mark (a give-up), re-sent once each
    // while the reference stands in a loaded cell (the gate held them from that
    // load; a reference gone or out of the loaded cells has its next load
    // raise them anew, with the mark down); "" when there were none
    private resendLoaded(id: number, names: string[]): string {
        const once = unique(names);
        if (once.length === 0) {
            return "";
        }
        const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(id));
        const parent = refr ? refr.getParentCell() : null;
        if (!refr || !parent || !parent.isAttached()) {
            return `blanked ${once.join(" and ")} not re-sent, not loaded here (its next load raises them)`;
        }
        return this.resend(refr, once);
    }

    // a message handler's give-ups (a new connection): the held events wait
    // for the update, where a record held for the form by then takes them to
    // its own apply or give-up
    private queueResend(id: number, names: string[]): void {
        if (names.length === 0) {
            return;
        }
        const queued = this.resends.get(id) ?? [];
        this.resends.set(id, queued.concat(names));
    }

    private resendQueued(): void {
        const queued = Array.from(this.resends.entries());
        this.resends.clear();
        for (const [id, names] of queued) {
            const h = this.held.get(id);
            if (h) {
                h.carried = h.carried.concat(names);
                continue;
            }
            try {
                const resent = this.resendLoaded(id, names);
                if (resent !== "") {
                    logLab(TAG, `script state ${id.toString(16)} given up: ${resent}`);
                }
            } catch (e) {
                logError(this, `script state ${id.toString(16)}: a re-send threw`, e);
            }
        }
    }

    private finish(id: number, h: Held): void {
        this.held.delete(id);
        if (h.view !== "") {
            this.views.set(id, "applied");
        }
    }

    // a record given up or dropped (an update's context): its mark lowered
    // through releaseScriptRecordPending, the load events the gate held re-sent
    // once each while the reference stands in a loaded cell (the rung's
    // review: lowered with setScriptRecordPending they were lost), its view no
    // longer standing for remoteServer's replay; `what` its line ("" for none:
    // the gate's own line names it, a re-send is said apart)
    private giveUp(id: number, h: Held, what: string): void {
        this.held.delete(id);
        this.views.delete(id);
        let names = h.carried;
        if (h.marked) {
            h.marked = false;
            names = names.concat(this.release(id));
        }
        this.persistMarks();
        const resent = this.resendLoaded(id, names);
        if (what !== "") {
            logLab(TAG, `script state ${id.toString(16)} from the record: ${what}`);
        }
        if (resent !== "") {
            logLab(TAG, `script state ${id.toString(16)} given up: ${resent}`);
        }
    }

    // a give-up inside a guard: the record leaves the table whatever throws
    private safeGiveUp(id: number, h: Held): void {
        try {
            this.giveUp(id, h, "");
        } catch (e) {
            this.held.delete(id);
            this.views.delete(id);
            logError(this, `script state ${id.toString(16)}: its give-up threw`, e);
        }
    }

    // ApplyScriptState threw (an older platform): said once, every held
    // record given up, every grant's gate opened now; from here a grant opens
    // its gate on the next update and a record is ignored at its arrival
    private applyGone(e: unknown): void {
        this.applyMissing = true;
        logLab(TAG, `ApplyScriptState unavailable on this platform (${e}); grants open their gates as before`);
        const held = Array.from(this.held.entries());
        this.held.clear();
        this.views.clear();
        for (const [id, h] of held) {
            this.safeGiveUp(id, h);
        }
        this.persistMarks();
        const now = Date.now();
        for (const [cell, pass] of Array.from(this.passes.entries())) {
            this.closePass(cell, pass, now);
        }
    }

    // the due references whose time has come, a bounded number an update
    private readDue(now: number): void {
        let checks = 0;
        let reads = 0;
        for (const [id, d] of Array.from(this.due.entries())) {
            if (checks >= CHECKS_PER_UPDATE || reads >= READS_PER_UPDATE || this.serializeMissing) {
                return;
            }
            if (now < d.notBefore) {
                continue;
            }
            checks++;
            try {
                if (this.read(id, d, now)) {
                    reads++;
                }
            } catch (e) {
                this.due.delete(id);
                logError(this, `script state ${id.toString(16)}: its read threw`, e);
            }
        }
    }

    // one read of a due reference this seat owns; true when the native was
    // asked
    private read(id: number, d: Due, now: number): boolean {
        const hex = id.toString(16);
        // a record held for it is the server's newer word: this seat's state
        // is read after its apply, whose fnvAfter is the baseline
        if (this.held.has(id)) {
            this.due.delete(id);
            return false;
        }
        const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(id));
        // no reference here; an actor (its simulator's state is a later rung);
        // a trap family reference (every seat runs the family, and the native
        // refuses it)
        if (!refr || this.sp.Actor.from(refr) || ObjectReferenceEx.isTrapFamily(id)) {
            this.due.delete(id);
            this.known.delete(id);
            return false;
        }
        const parent = refr.getParentCell();
        const cell = parent ? parent.getFormID() : 0;
        if (cell !== 0 && this.passes.has(cell)) {
            // the grant's records first; the calls after the gate opens read it
            this.due.delete(id);
            return false;
        }
        const epoch = d.epoch !== 0 ? d.epoch : this.controller.lookupListener(HostService).epochForActor(refr);
        if (epoch === 0) {
            // no cell this seat hosts names it: not this seat's to record
            this.due.delete(id);
            return false;
        }
        this.refill(now);
        if (this.tokens < 1) {
            // the budget is spent: read again when a send can go
            d.notBefore = now + 1000 / SEND_PER_S;
            return false;
        }
        this.lastRead.set(id, now);
        this.reads++;
        let raw: unknown;
        try {
            raw = this.sp.callNative("TESModPlatform", "SerializeScriptState", undefined, refr);
        } catch (e) {
            this.serializeMissing = true;
            this.due.clear();
            this.setTouches(false);
            logLab(TAG, `SerializeScriptState unavailable on this platform (${e}); no record is read here`);
            return true;
        }
        if (typeof raw !== "string" || raw === "") {
            // the platform's refusal (no attached script, an actor, the trap
            // family, a non-finite float, a cap, an answer past 160 KiB) is in
            // its log: "[verb:scripts] SerializeScriptState ..."
            this.refuse(id, now);
            if (this.say(id, "refused", now)) {
                logTrace(this, `script state ${hex} not read: the native ${typeof raw === "string" ? "refused (the platform log has the reason)" : `answered no string (${typeof raw})`}; not asked again for ${REFUSED_BACKOFF_MS / 1000} s`);
            }
            return true;
        }
        const answer = parseRead(raw);
        if (answer.kind === "bad") {
            this.refuse(id, now);
            if (this.say(id, "bad", now)) {
                logError(this, `script state ${hex} not read: ${answer.why}`);
            }
            return true;
        }
        if (answer.kind === "busy") {
            this.busyAnswers++;
            if (d.busySince === 0) {
                d.busySince = now;
            }
            d.busy = answer.busy;
            if (now - d.busySince >= BUSY_WINDOW_MS) {
                this.due.delete(id);
                logLab(TAG, `script state ${hex}: the last record stands, busy for ${now - d.busySince} ms (${d.busy})`);
            } else {
                d.notBefore = now + BUSY_RETRY_MS;
            }
            return true;
        }
        this.due.delete(id);
        this.rememberKnown(id, cell);
        if (!d.hop) {
            this.followHops(id, answer.scripts, cell, d.epoch, d.grace);
        }
        // ADR-097 decision 2: this quiet read closes the object's visits whose
        // end is due; a taught one's read names its player and carries the
        // pre-image's values of the fields it changed
        const closed = this.oneTime.close(id, { scripts: answer.scripts, disabled: refr.isDisabled() }, now);
        if (closed.again !== undefined) {
            this.noteDue(id, false, 0);
            const again = this.due.get(id);
            if (again) {
                again.notBefore = Math.max(again.notBefore, closed.again);
            }
        }
        let mark = closed.mark;
        if (mark && JSON.stringify(mark.pre).length > PRE_IMAGE_BUDGET) {
            logError(this, `script state ${hex}: ${mark.madeFor.toString(16)}'s visit changed fields past the pre-image's ${PRE_IMAGE_BUDGET} bytes; recorded as the world's`);
            mark = undefined;
        }
        if (mark) {
            this.markHold(id);
        }
        // the reference's
        // animation graph as its engine saves it, beside the scripts; a graph
        // that moved under unchanged scripts is a record to send too (its own
        // baseline), and one the engine gave none for leaves the server's kept
        // one standing
        const graph = this.readGraph(refr);
        const graphKey = graph !== undefined ? fnvOfText(graph) : undefined;
        const graphMoved = graphKey !== undefined && graphKey !== this.lastGraph.get(id);
        if (answer.fnv === this.lastSent.get(id) && !graphMoved && !mark) {
            this.unchanged++;
            return true;
        }
        // the form id is the game file's, the same on every seat (read() takes
        // nothing at 0xff000000 and up)
        const message: ScriptStateMessage = {
            t: MsgType.ScriptState,
            epoch,
            formId: id,
            fnv1a: answer.fnv,
            scripts: answer.scripts,
            ...(graph !== undefined ? { graph } : {}),
            ...(mark ? { madeFor: mark.madeFor, pre: mark.pre } : {}),
        };
        this.controller.emitter.emit("sendMessage", { message, reliability: "reliable" });
        this.tokens -= 1;
        this.setLastSent(id, answer.fnv);
        if (graphKey !== undefined) {
            this.setLastGraph(id, graphKey);
        }
        this.sent++;
        if (d.epoch !== 0 || d.grace || this.say(id, "sent", now)) {
            logLab(TAG, `script state ${hex} sent: ${answer.scripts.length} script(s), ${answer.vars} variable(s), fnv ${answer.fnv.toString(16)}, epoch ${epoch}${graph !== undefined ? `, graph state ${graph.length / 2} bytes${graphMoved ? " (moved)" : ""}` : ""}${d.epoch !== 0 ? " (the release read)" : d.grace ? " (the grace read)" : ""}${d.hop ? " (named by another record)" : ""}`);
        }
        if (mark) {
            logLab("verb:one-time", `script state ${hex}: ${mark.madeFor.toString(16)}'s teaching visit closed, its pre-image of ${mark.pre.scripts.length} script(s)${typeof mark.pre.disabled === "boolean" ? " and the object's own on and off" : ""} sent`);
        }
        return true;
    }

    // the one hop: each object variable of kind 0 (a plain form's handle,
    // portable between seats) that names a non-actor reference in the read's
    // own cell is due too, its own handles not followed; a release read's
    // hops carry its epoch, a grace read's its mark
    private followHops(self: number, scripts: ScriptObjectState[], cell: number, epoch: number, grace: boolean): void {
        if (cell === 0) {
            return;
        }
        let hops = 0;
        const visit = (o: ScriptHandle | undefined): boolean => {
            if (!o || o.kind !== 0 || o.form === self || o.form === 0 || o.form === PLAYER_ID || o.form > LAST_GAME_FILE_ID || this.due.has(o.form)) {
                return true;
            }
            if (hops >= HOPS_PER_READ) {
                return false;
            }
            const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(o.form));
            if (!refr || this.sp.Actor.from(refr)) {
                return true;
            }
            const parent = refr.getParentCell();
            if (!parent || parent.getFormID() !== cell) {
                return true;
            }
            hops++;
            this.noteDue(o.form, true, epoch, grace);
            return true;
        };
        for (const s of scripts) {
            for (const v of s.vars) {
                if (!visit(v.o)) {
                    return;
                }
                for (const e of v.a ?? []) {
                    if (!visit(e.o)) {
                        return;
                    }
                }
            }
        }
    }

    // every SWEEP_MS: the known references of the cells this seat hosts are
    // due (an unchanged FNV sends nothing), the tables' tails pruned, and the
    // window's counts said
    private sweep(now: number): void {
        const host = this.controller.lookupListener(HostService);
        this.known.forEach((cell, id) => {
            if (host.hostsCell(cell)) {
                this.noteDue(id, false, 0);
            }
        });
        this.lastRead.forEach((at, id) => {
            if (now - at >= READ_EVERY_MS) {
                this.lastRead.delete(id);
            }
        });
        this.refused.forEach((until, id) => {
            if (now >= until) {
                this.refused.delete(id);
            }
        });
        if (this.reads > 0 || this.busyAnswers > 0 || this.refusals > 0 || this.dueDropped > 0) {
            logLab(TAG, `script state in ${SWEEP_MS / 1000} s: ${this.reads} read, ${this.sent} sent, ${this.unchanged} unchanged, ${this.busyAnswers} busy, ${this.refusals} refused; ${this.known.size} known, ${this.held.size} held${this.dueDropped > 0 ? `; ${this.dueDropped} due dropped past ${DUE_MAX}` : ""}`);
        }
        this.reads = 0;
        this.sent = 0;
        this.unchanged = 0;
        this.busyAnswers = 0;
        this.refusals = 0;
        this.dueDropped = 0;
    }

    private refill(now: number): void {
        this.tokens = Math.min(SEND_BURST, this.tokens + ((now - this.refilledAt) / 1000) * SEND_PER_S);
        this.refilledAt = now;
    }

    private refuse(id: number, now: number): void {
        this.due.delete(id);
        this.known.delete(id);
        this.refused.set(id, now + REFUSED_BACKOFF_MS);
        this.refusals++;
    }

    private rememberKnown(id: number, cell: number): void {
        this.known.delete(id);
        this.known.set(id, cell);
        if (this.known.size > KNOWN_MAX) {
            // Map iteration is insertion order: the longest unread goes
            const oldest = this.known.keys().next().value;
            if (oldest !== undefined) {
                this.known.delete(oldest);
            }
        }
    }

    private setLastSent(id: number, fnv: number): void {
        if (this.lastSent.size >= LAST_SENT_MAX && !this.lastSent.has(id)) {
            // the baselines start over: a resend of an unchanged record is all it costs
            this.lastSent.clear();
        }
        this.lastSent.set(id, fnv);
    }

    private setLastGraph(id: number, key: number): void {
        if (this.lastGraph.size >= LAST_SENT_MAX && !this.lastGraph.has(id)) {
            this.lastGraph.clear();
        }
        this.lastGraph.set(id, key);
    }

    // the reference's graph state
    // as its engine saves it for a 3D unload (TESModPlatform.SerializeGraphState,
    // GraphState.cpp), lowercase hex of the engine's frame; undefined for a
    // refusal (no 3D, nothing animated, a frame past the wire's cap: the
    // platform logs each reason's first) or a platform without the native
    readGraph(refr: ObjectReference): string | undefined {
        if (this.graphSerializeMissing) {
            return undefined;
        }
        let raw: unknown;
        try {
            raw = this.sp.callNative("TESModPlatform", "SerializeGraphState", undefined, refr);
        } catch (e) {
            this.graphSerializeMissing = true;
            logLab(TAG, `SerializeGraphState unavailable on this platform (${e}); records go without a graph state`);
            return undefined;
        }
        if (typeof raw !== "string" || raw === "") {
            return undefined;
        }
        try {
            const o = JSON.parse(raw) as { graph?: unknown };
            return typeof o.graph === "string" && o.graph !== "" ? o.graph : undefined;
        } catch {
            return undefined;
        }
    }

    // a served graph state restored on this seat's copy (TESModPlatform.
    // ApplyGraphState: with its 3D through the engine's own 3D-load restore,
    // with none held for its next load); retry for a moment's refusal (a 3D
    // whose behavior graph is not built yet)
    applyGraph(refr: ObjectReference, hex: string): { applied: boolean; retry: boolean; how: string; bytes: number; reason: string } {
        const no = (reason: string) => ({ applied: false, retry: false, how: "", bytes: 0, reason });
        if (this.graphApplyMissing) {
            return no("ApplyGraphState unavailable on this platform");
        }
        let raw: unknown;
        try {
            raw = this.sp.callNative("TESModPlatform", "ApplyGraphState", undefined, refr, hex);
        } catch (e) {
            this.graphApplyMissing = true;
            logLab(TAG, `ApplyGraphState unavailable on this platform (${e}); served graph states leave the view to play`);
            return no("ApplyGraphState unavailable on this platform");
        }
        if (typeof raw !== "string" || raw === "") {
            return no("the native answered nothing (its throw is in the platform log)");
        }
        try {
            const o = JSON.parse(raw) as { applied?: unknown; retry?: unknown; how?: unknown; bytes?: unknown; reason?: unknown };
            return {
                applied: o.applied === true,
                retry: o.retry === true,
                how: typeof o.how === "string" ? o.how : "",
                bytes: typeof o.bytes === "number" ? o.bytes : 0,
                reason: typeof o.reason === "string" ? o.reason : "",
            };
        } catch {
            return no(`no JSON object (${raw.slice(0, 60)})`);
        }
    }

    // a per-reference line at most once in LINE_EVERY_MS for its kind
    private say(id: number, kind: string, now: number): boolean {
        const key = `${kind}:${id}`;
        const at = this.saidAt.get(key);
        if (at !== undefined && now - at < LINE_EVERY_MS) {
            return false;
        }
        if (this.saidAt.size >= 4096) {
            this.saidAt.clear();
        }
        this.saidAt.set(key, now);
        return true;
    }

    // the platform's pending mark (a Napi export writing the gate's table:
    // safe from any context); false when refused or unavailable (an older
    // platform: said once, no load event waits for a record from then)
    private setPending(id: number, pending: boolean): boolean {
        if (this.pendingMissing) {
            return false;
        }
        try {
            if (this.sp.setScriptRecordPending(id, pending)) {
                return true;
            }
            if (this.say(id, "mark", Date.now())) {
                logError(this, `setScriptRecordPending(${id.toString(16)}, ${pending}) refused`);
            }
        } catch (e) {
            this.pendingMissing = true;
            logLab(TAG, `setScriptRecordPending unavailable on this platform (${e}); no load event waits for a record`);
        }
        return false;
    }

    // the mark lowered without an apply, answering the load events its gate
    // held for the reference (releaseScriptRecordPending: a table write, a
    // JSON array of names, "[]" for none); an older platform without it lowers
    // the mark through setScriptRecordPending, the held events lost as before
    // (said once)
    private release(id: number): string[] {
        if (!this.releaseMissing) {
            let raw: unknown;
            try {
                raw = this.sp.releaseScriptRecordPending(id);
            } catch (e) {
                this.releaseMissing = true;
                logLab(TAG, `releaseScriptRecordPending unavailable on this platform (${e}); given-up records' held events are lost`);
            }
            if (!this.releaseMissing) {
                try {
                    const names: unknown = JSON.parse(typeof raw === "string" && raw !== "" ? raw : "[]");
                    if (Array.isArray(names)) {
                        return names.filter((x): x is string => typeof x === "string" && x !== "").slice(0, 8);
                    }
                } catch (e) {
                    // the line below
                }
                if (this.say(id, "release", Date.now())) {
                    logError(this, `releaseScriptRecordPending(${id.toString(16)}) answered no array of names: ${String(raw).slice(0, 60)}`);
                }
                return [];
            }
        }
        this.setPending(id, false);
        return [];
    }

    // the scriptRecord switch told to the platform's touch hook (an owned
    // state row batched as "touch" only while it is on); an older platform
    // without the export batches none: said, nothing else changes
    private setTouches(enabled: boolean): void {
        try {
            if (!this.sp.setScriptRecordTouches(enabled)) {
                logError(this, `setScriptRecordTouches(${enabled}) refused`);
            }
        } catch (e) {
            logTrace(this, `setScriptRecordTouches unavailable on this platform: ${e}`);
        }
    }

    private persistMarks(): void {
        const ids: number[] = [];
        this.held.forEach((h, id) => {
            if (h.marked) {
                ids.push(id);
            }
        });
        this.sp.storage[MARKS_STORAGE_KEY] = ids;
    }

    // a reloaded plugin (lab client-hot, ADR-054) lowers the marks the last
    // one left set, whose records died with it; the load events they held are
    // re-sent on the first update (the constructor's tick allows no native)
    private liftStaleMarks(): void {
        const stored: unknown = this.sp.storage[MARKS_STORAGE_KEY];
        if (Array.isArray(stored)) {
            const ids = stored.filter((x): x is number => typeof x === "number");
            for (const id of ids) {
                this.queueResend(id, this.release(id));
            }
            if (ids.length > 0) {
                logTrace(this, `resumed after a reload: ${ids.length} script record mark(s) the last plugin left set, lifted`);
            }
        }
        this.sp.storage[MARKS_STORAGE_KEY] = [];
    }

    private readonly enabled: boolean;
    // the owner's: due references, the last read and the last sent FNV per
    // reference, the known set by cell (insertion order, refreshed at each
    // read), the refused ones until when
    private readonly due = new Map<number, Due>();
    private readonly lastRead = new Map<number, number>();
    private readonly lastSent = new Map<number, number>();
    // the graph state's send baseline beside the scripts' (fnvOfText of its hex)
    private readonly lastGraph = new Map<number, number>();
    private graphSerializeMissing = false;
    private graphApplyMissing = false;
    private readonly known = new Map<number, number>();
    private readonly refused = new Map<number, number>();
    // the receiver's: the held records, the views standing for remoteServer,
    // the grants' passes by cell, the references the last pass of their cell
    // applied
    private readonly held = new Map<number, Held>();
    private readonly views = new Map<number, "pending" | "applied">();
    private readonly passes = new Map<number, Pass>();
    private readonly grantApplied = new Map<number, number>();
    // the records the last pass of their cell applied with the view unplayed
    private readonly unplayed = new Map<number, { cell: number; view: string }>();
    // load events a message handler's give-ups left for the next update
    private readonly resends = new Map<number, string[]>();
    private readonly saidAt = new Map<string, number>();
    private lastSweep = Date.now();
    private tokens = SEND_BURST;
    private refilledAt = Date.now();
    private reads = 0;
    private sent = 0;
    private unchanged = 0;
    private busyAnswers = 0;
    private refusals = 0;
    private dueDropped = 0;
    private serializeMissing = false;
    private overrides = new Map<number, HeldOverride>();
    // ADR-097 decision 2: the owner's book of one-time work, the stacks held
    // for their applies by object, this game's own player's trigger events
    // for the next update, and the platform's hold switch's absence
    private readonly oneTime = new OneTimeBook();
    private readonly applies = new Map<number, OneTimeApply[]>();
    private ownTriggers: { object: number; enter: boolean }[] = [];
    private holdMissing = false;
    private applyMissing = false;
    private sendEventMissing = false;
    private pendingMissing = false;
    private releaseMissing = false;
    private recordsIgnoredSaid = false;
}
