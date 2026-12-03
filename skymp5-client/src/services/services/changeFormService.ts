import { Actor, ContainerChangedEvent, DeathEvent } from "skyrimPlatform";
import { MsgType } from "../../messages";
import { logLab, logTrace } from "../../logging";
import { corpseCopyWait } from "../../sync/corpseCopy";
import { NiPoint3 } from "../../sync/movement";
import { CorpseFacts, HOLD_MS, corpsePass, outlivesHold } from "../../sync/corpseLay";
import { ObjectReferenceEx } from "../../extensions/objectReferenceEx";
import { ClientListener, CombinedController, Sp } from "./clientListener";
import { ConnectionMessage } from "../events/connectionMessage";
import { ChangeFormMessage, ChangeFormRemapRow } from "../messages/changeFormMessage";
import { ChangeFormAckMessage } from "../messages/changeFormAckMessage";
import { ChangeFormApplyMessage } from "../messages/changeFormApplyMessage";
import { HostService } from "./hostService";
import { PropService } from "./propService";
import { recordContentsNow } from "../../sync/contentsRecord";
import { RagdollService } from "./ragdollService";

// ADR-065 for system 1 (the save is the
// state), the TypeScript of the pipeline over the natives of
// the change form. The FIRST TRIGGER is ADR-067's corpse (ADR-067
// decision 4: a dead record applied on a dead copy
// through the engine's own LoadGame moves the copy to the owner's place
// in one call and lays it in the owner's pose): the owner serializes
// its dead hosted actor's own change form when the body is at rest, the
// server records and serves it, and a watcher applies it through its engine
// after its own kill of the copy (the death word's kill, or the bind kill at a
// late load, both kept), so the apply is always dead-on-dead. No SetPosition,
// no SetMotionType, no second kill: the record's life state lays the body and
// its position and cell place the copy (the verb doc's Impose). R2: the owner
// computes, the server records and validates the header, the hash, the
// ownership at the epoch and the remap rows; the watcher renders.
//
// The natives are TESModPlatform Papyrus statics answering JSON strings,
// called by name through callNative in the update's context (synchronous,
// Skyrim Platform's OnUpdate thread), so no typing of the client's own:
// SerializeChangeForm(refr) answers "" on a refusal (the reason in the
// platform log, "[verb:change-form] SerializeChangeForm refused <id>:
// <reason>") or a JSON object whose keys recordType (the wire's formType), flags, version, bodyHex
// (the WHOLE record's bytes, lowercase hex), fnv1a (over those bytes) and
// remap ([{offset, formId, index}], offset a RECORD offset with the header's
// width, the convention the wire's validator shares) make the message, the
// rest diagnostics; ApplyChangeForm(refr, bodyHex, flags, version,
// "offset:formId:index,...") answers a JSON object {applied, reason ("" when
// applied, else "at <step>: ..."), fnvPatched, ...diagnostics}. Papyrus Int
// is signed: the u32 flags go in as `flags | 0` and come back `>>> 0`.
//
// The owner's half: sendInputsService keeps sampling a dead hosted actor at
// its cadence until its samples hold within CORPSE_REST_UNITS and
// CORPSE_REST_DEGREES of the dwell's anchor for CORPSE_REST_DWELL_MS, no
// sooner than CORPSE_REST_MIN_MS after the first dead sample, or
// CORPSE_SETTLE_MS pass (the server's own rest rule, with a margin above
// its numbers), then stops for that body and calls onBodyAtRest here, which
// serializes and sends ONE reliable ChangeForm with the contract's fields
// when its fnv1a differs from the last ChangeFormAck's for the form. The
// epoch is the cell's host epoch this client holds (HostService.
// epochForActor); with none (0) the message is HELD and sent at the next
// grant or the five-second pass, and an unacked message is re-sent with a
// fresh epoch every five seconds up to three tries, then given up (never per
// tick). The watcher's half: ChangeFormApply (served with the actor's
// CreateActor word, at a cell's load and after an owner's record is acked)
// is held until the copy is dead here, then applied once per received record
// (keyed by the body's FNV-1a, computed here: the apply message carries no
// hash). The kill is DEFERRED: Actor.Kill and KillSilent queue a type-10 task
// and the actor is alive at the native's return (deathService's own
// 0.1 s wait before the
// push agrees), so deathService's kill marks the record and the apply runs
// as the kill lands, tried every update for killLandsMs with no attempt
// counted while the copy is alive; the bind's record applies on the owner's
// own seat too (a host relaunch must not re-record every corpse in its cells
// at the spawn point). Game-file actors alone in this slice (a server-made
// copy's id is seat-local; its record is read 4's).
//
// The owner's
// reference position follows its ragdoll's root, but not at once. It held
// the death point for the first samples ("at rest on this engine after 133
// ms ... 0 units from the first dead sample"), so two agreeing samples called
// a rest there while the body slid 430 to 710 units on, hence the dwell and
// its floor. The code assumes that CORPSE_REST_MIN_MS covers that
// hold; that the record applied as the kill
// lands lays the body with no fall; that a
// record whose cell is not the copy's moves it.
export const CORPSE_REST_UNITS = 2;
export const CORPSE_REST_DEGREES = 2;
export const CORPSE_REST_DWELL_MS = 1_000;
export const CORPSE_REST_MIN_MS = 3_000;
export const CORPSE_SETTLE_MS = 15_000;

// the shortest signed turn from heading b to heading a, in (-180, 180]
// (movementApply.ts's angleDelta)
const angleDelta = (a: number, b: number): number => ((((a - b + 180) % 360) + 360) % 360) - 180;

// two samples one rest: within CORPSE_REST_UNITS and, on every axis, within
// CORPSE_REST_DEGREES
export const corpseSamplesAgree = (a: { pos: NiPoint3; rot: NiPoint3 }, b: { pos: NiPoint3; rot: NiPoint3 }): boolean => {
    if (ObjectReferenceEx.getDistance(a.pos, b.pos) > CORPSE_REST_UNITS) {
        return false;
    }
    for (let i = 0; i < 3; ++i) {
        if (Math.abs(angleDelta(a.rot[i], b.rot[i])) > CORPSE_REST_DEGREES) {
            return false;
        }
    }
    return true;
};

// FNV-1a, 32 bits, over the bytes a hex string spells (two characters per
// byte): the owner's fnv1a over the same bytes, the receiver's key for a
// record
export const fnv1a32Hex = (hex: string): number => {
    let h = 0x811c9dc5;
    for (let i = 0; i + 1 < hex.length; i += 2) {
        h ^= parseInt(hex.slice(i, i + 2), 16);
        h = Math.imul(h, 0x01000193) >>> 0;
    }
    return h >>> 0;
};

// SerializeChangeForm's answer as the message carries it
export type ChangeFormRecord = { formType: number; flags: number; version: number; bodyHex: string; fnv1a: number; remap: ChangeFormRemapRow[]; remapTruncated: boolean; censusDropped: number };
// ApplyChangeForm's answer: the three the service reads, the rest of the
// JSON kept as text for the lab line
export type ChangeFormApplyResult = { applied: boolean; reason: string; fnvPatched: number; detail: string };

const asNumber = (v: unknown): number | undefined => (typeof v === "number" && Number.isFinite(v) ? v : undefined);

// the serialize JSON into the record: the u32 flags and hash read back
// unsigned, the census rows' three numbers (a fourth key, formType, is the
// native's diagnostic), the two completeness flags (remapTruncated: the
// native's row cap; census.dropped: id writes past its census cap);
// undefined for an answer without the record's keys
const parseRecord = (raw: string): ChangeFormRecord | undefined => {
    const o = JSON.parse(raw) as Record<string, unknown> | null;
    if (!o || typeof o !== "object") {
        return undefined;
    }
    // the wire's formType is the RECORD's save-type index (0 REFR, 1 ACHR: the header byte's low six bits, what the
    // validator compares the header against), which the native answers as recordType; the native's formType key is the
    // engine's form type (0x3E for an ACHR) and does not travel (every send refused
    // E_CHANGEFORM_HEADER, 62 against the header's 1)
    const formType = asNumber(o["recordType"]);
    const flags = asNumber(o["flags"]);
    const version = asNumber(o["version"]);
    const fnv1a = asNumber(o["fnv1a"]);
    const bodyHex = o["bodyHex"];
    if (formType === undefined || flags === undefined || version === undefined || fnv1a === undefined || typeof bodyHex !== "string") {
        return undefined;
    }
    const rows: ChangeFormRemapRow[] = [];
    const remap = o["remap"];
    if (Array.isArray(remap)) {
        for (const r of remap) {
            const row = (r && typeof r === "object" ? r : {}) as Record<string, unknown>;
            const offset = asNumber(row["offset"]);
            const formId = asNumber(row["formId"]);
            const index = asNumber(row["index"]);
            if (offset !== undefined && formId !== undefined && index !== undefined) {
                rows.push({ offset, formId: formId >>> 0, index });
            }
        }
    }
    const census = (o["census"] && typeof o["census"] === "object" ? o["census"] : {}) as Record<string, unknown>;
    const censusDropped = asNumber(census["dropped"]);
    return { formType, flags: flags >>> 0, version, bodyHex, fnv1a: fnv1a >>> 0, remap: rows, remapTruncated: o["remapTruncated"] === true, censusDropped: censusDropped === undefined ? 0 : censusDropped };
};

// ApplyChangeForm's own answer: {queued: true} when the main thread's task
// took the apply (the result comes through ApplyChangeFormResult), else a
// refusal at the queue or an older platform's whole result
const parseQueuedAnswer = (raw: string): { queued: boolean } | undefined => {
    try {
        const o = JSON.parse(raw) as Record<string, unknown> | null;
        if (!o || typeof o !== "object") {
            return undefined;
        }
        return { queued: o["queued"] === true };
    } catch (e) {
        return undefined;
    }
};

const parseApplyResult = (raw: string): ChangeFormApplyResult | undefined => {
    const o = JSON.parse(raw) as Record<string, unknown> | null;
    if (!o || typeof o !== "object") {
        return undefined;
    }
    const { applied, reason, fnvPatched, ...rest } = o;
    return { applied: applied === true, reason: typeof reason === "string" ? reason : "", fnvPatched: (asNumber(fnvPatched) ?? 0) >>> 0, detail: JSON.stringify(rest) };
};

// a served record on this seat: the message's fields, its hash, and the
// apply's state
type HeldRecord = {
    formId: number;
    formType: number;
    flags: number;
    version: number;
    body: string;
    remap: ChangeFormRemapRow[];
    fnv: number;
    receivedAt: number;
    applied: boolean;      // the apply is over: the native took it (laid) or this gave up on it
    laid: boolean;         // the native laid the body (applied true alone can be a give-up)
    reconcileOwed: boolean; // laid, and the laid body's inventory reconcile has not run yet
    attempts: number;
    lastAttemptAt: number;
    heldLogged: boolean;
    followLogged?: boolean; // physics rung 5: "held until this seat's follow of its stream rests" said
    menuHeld?: boolean;    // the last attempt waited for this seat's open ContainerMenu (said once; holdMs paused)
    loadHeld?: boolean;    // the last attempt waited for the dead copy's 3D here (said once; holdMs paused)
    killedHereAt: number;  // deathService's kill of the copy, in flight (the task queue) or landed
    bindKill: boolean;     // that kill was the bind's (applies on the owner's own seat too)
    queuedAt: number;      // the apply queued to the main thread's task (ApplyChangeForm answered {queued}); 0 when none
    queuedWhen: string;    // that attempt's "when", for the answer's line
};

// the owner's message waiting for an epoch or an ack
type PendingSend = { message: ChangeFormMessage; at: string; heldAt: number; sentAt: number; tries: number };

export class ChangeFormService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        this.controller.emitter.on("changeFormAckMessage", (e) => this.onAck(e));
        this.controller.emitter.on("changeFormApplyMessage", (e) => this.onApply(e));
        // a grant: a held or unacked record goes out with the fresh epoch on
        // the next update (the grant's handler runs in the message context,
        // where the epoch's reads are refused)
        this.controller.emitter.on("cellHostChanged", (e) => {
            if (e.hosted) {
                this.controller.once("update", () => this.resendPending(Date.now()));
            }
        });
        this.controller.on("update", () => this.onUpdate());
        // a body's record is its
        // owner's engine's save (ADR-065), so a change to its contents on that
        // engine (a take through its container menu, the server's inventory
        // applied after another seat's take, the fate's reconcile) is a new
        // record. Only the at-rest moment recorded a body before, so after a
        // take its record kept the armor the take removed: every later lay put
        // it back on, and the fate's pass stripped it again from the freshly
        // laid corpse on every seat, the last act before each of the run's
        // crashes. The event's context allows no game call: the body is noted
        // here and recorded on the next update, sent only when it differs
        // from the acked record and only with an epoch this seat holds
        this.controller.on("containerChanged", (e) => this.onContainerChanged(e));
        // the engine's kill starts the body's fall here a send before the
        // sender's first dead sample, and the kill changes the body's contents
        // in that gap: the kill's moment is noted so that change waits for the
        // rest's record too (dyingHere)
        this.controller.on("deathStart", (e) => this.onDeathStart(e));
    }

    private onDeathStart(e: DeathEvent): void {
        const id = e.actorDying ? e.actorDying.getFormID() : 0;
        if (id === 0 || id >= 0xff000000 || id === 0x14) {
            return;
        }
        const now = Date.now();
        this.diedHereAt.forEach((at, other) => {
            if (now - at >= CORPSE_REST_MIN_MS) {
                this.diedHereAt.delete(other);
            }
        });
        this.diedHereAt.set(id, now);
    }

    // whether this engine's kill of the body came under CORPSE_REST_MIN_MS
    // ago: its fall runs here from the kill, before the sender's first dead
    // sample can say so (PropService.bodyFalling), and the sender's rest, the
    // record that carries the contents, comes no sooner than that floor after
    // the kill
    private dyingHere(id: number, now: number): boolean {
        const at = this.diedHereAt.get(id);
        if (at === undefined) {
            return false;
        }
        if (now - at < CORPSE_REST_MIN_MS) {
            return true;
        }
        this.diedHereAt.delete(id);
        return false;
    }

    private onContainerChanged(e: ContainerChangedEvent): void {
        for (const ref of [e.oldContainer, e.newContainer]) {
            const id = ref ? ref.getFormID() : 0;
            if (id !== 0 && id < 0xff000000 && id !== 0x14) {
                this.contentsChanged.add(id);
            }
        }
    }

    // the bodies whose contents changed on this engine since the last update,
    // recorded again there when they are dead game-file actors
    private recordChangedBodies(): void {
        if (this.contentsChanged.size === 0) {
            return;
        }
        const ids = Array.from(this.contentsChanged);
        this.contentsChanged.clear();
        const props = this.controller.lookupListener(PropService);
        const now = Date.now();
        for (const id of ids) {
            const body = Actor.from(this.sp.Game.getFormEx(id));
            if (!body) {
                continue;
            }
            const dead = body.isDead();
            const falling = dead && (this.dyingHere(id, now) || props.bodyFalling(id));
            if (!recordContentsNow({ dead, loaded3D: body.is3DLoaded(), falling })) {
                if (falling) {
                    logTrace(this, `changeform ${id.toString(16)}: its contents changed while its fall runs here; its rest's record carries them`);
                }
                continue;
            }
            this.onBodyAtRest(id, body, [body.getPositionX(), body.getPositionY(), body.getPositionZ()], "its contents changed");
        }
    }

    // the owner's trigger (sendInputsService, the at-rest moment of a dead
    // hosted actor): the body's own change form, serialized by the engine's
    // recipe and sent when it differs from the acked record. Runs in the
    // update's context (the sender's tick), where the native is allowed.
    // propEpoch: physics rung 5's (PropService.recordBodyRest), the prop
    // epoch of the body's row this seat streams, which the server takes from
    // the row's owner in place of the cell's (ADR-071 decision 6); 0 for the
    // cell's host epoch as before
    onBodyAtRest(remoteId: number, body: Actor, pos: NiPoint3, why: string = "at rest", propEpoch: number = 0): void {
        const hex = remoteId.toString(16);
        if (remoteId >= 0xff000000) {
            logTrace(this, `changeform ${hex}: a server-made copy's record is not this slice's (game-file actors alone)`);
            return;
        }
        // a platform without the native (an older dist) throws: one line, the
        // sender's tick goes on (hostService.tellPlatform's shape)
        let rec: ChangeFormRecord | undefined;
        try {
            const raw = this.sp.callNative("TESModPlatform", "SerializeChangeForm", undefined, body);
            if (typeof raw !== "string") {
                logLab("verb:npc-fate", `changeform ${hex} not serialized: the native answered no string (${typeof raw})`);
                return;
            }
            if (raw === "") {
                logLab("verb:npc-fate", `changeform ${hex} not serialized: the native refused (the platform log has the reason: "[verb:change-form] SerializeChangeForm refused ${hex}: ...")`);
                return;
            }
            rec = parseRecord(raw);
        } catch (e) {
            logLab("verb:npc-fate", `changeform ${hex} not serialized: the native is missing on this platform or answered no JSON (${e})`);
            return;
        }
        if (!rec) {
            logLab("verb:npc-fate", `changeform ${hex} not serialized: the native's answer has not the record's keys`);
            return;
        }
        // an incomplete remap list (the native's 256-row cap, or id writes
        // past its census cap) means a seat-local id the receiver cannot
        // remap: the record would land with a foreign id or be refused
        // (E_CHANGEFORM_REMAP), so it does not travel (the native layer's
        // review, note 7)
        if (rec.remapTruncated || rec.censusDropped > 0) {
            logLab("verb:npc-fate", `changeform ${hex} not sent: the remap list is incomplete (truncated ${rec.remapTruncated}, census dropped ${rec.censusDropped} id writes); a record with an unmapped seat-local id never travels`);
            return;
        }
        const acked = this.acked.get(remoteId);
        if (acked === rec.fnv1a) {
            this.pending.delete(remoteId);
            logTrace(this, `changeform ${hex}: fnv ${rec.fnv1a.toString(16)} is the acked record, nothing sent`);
            return;
        }
        const now = Date.now();
        const at = `${why} (${pos[0].toFixed(0)}, ${pos[1].toFixed(0)}, ${pos[2].toFixed(0)})`;
        const message: ChangeFormMessage = {
            t: MsgType.ChangeForm,
            epoch: 0,
            formId: remoteId,
            formType: rec.formType,
            flags: rec.flags,
            version: rec.version,
            body: rec.bodyHex,
            fnv1a: rec.fnv1a,
            remap: rec.remap,
        };
        // the cell's host epoch this client holds for the actor's cell
        // (ADR-066's stamp; the verb doc's Ownership); none names it: held
        const epoch = propEpoch > 0 ? propEpoch : this.controller.lookupListener(HostService).epochForActor(body);
        if (epoch === 0) {
            this.pending.set(remoteId, { message, at, heldAt: now, sentAt: 0, tries: 0 });
            logLab("verb:npc-fate", `changeform ${hex} held: no hosted cell names the actor's; sent at the next grant (${rec.bodyHex.length / 2} bytes, fnv ${rec.fnv1a.toString(16)}, ${rec.remap.length} remap rows, ${at})`);
            return;
        }
        this.send({ message, at, heldAt: now, sentAt: 0, tries: 0 }, epoch, now);
    }

    // one send of a pending message with the epoch of the moment; the entry
    // stays until the ack (onAck) or the tries run out (resendPending)
    private send(p: PendingSend, epoch: number, now: number): void {
        const message: ChangeFormMessage = { ...p.message, epoch };
        const tries = p.tries + 1;
        this.pending.set(message.formId, { message, at: p.at, heldAt: p.heldAt, sentAt: now, tries });
        this.controller.emitter.emit("sendMessage", { message, reliability: "reliable" });
        logLab("verb:npc-fate", `changeform ${message.formId.toString(16)} sent: ${message.body.length / 2} bytes, fnv ${message.fnv1a.toString(16)}, ${message.remap.length} remap rows, ${p.at}; epoch ${epoch}${tries > 1 ? `, try ${tries}` : ""}`);
    }

    // the held and the unacked, on a grant and every resendMs: a fresh epoch
    // and another send, up to maxTries; a message held with no hosted cell
    // for holdMs is dropped. Runs in the update's context
    private resendPending(now: number): void {
        if (this.pending.size === 0) {
            return;
        }
        this.pending.forEach((p, formId) => {
            const hex = formId.toString(16);
            if (p.sentAt !== 0 && now - p.sentAt < ChangeFormService.resendMs) {
                // sent lately: the ack may still come
                return;
            }
            if (p.tries >= ChangeFormService.maxTries) {
                this.pending.delete(formId);
                logLab("verb:npc-fate", `changeform ${hex} unacked after ${p.tries} tries, given up`);
                return;
            }
            const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(formId));
            const epoch = refr ? this.controller.lookupListener(HostService).epochForActor(refr) : 0;
            if (epoch === 0) {
                if (now - p.heldAt >= ChangeFormService.holdMs) {
                    this.pending.delete(formId);
                    logLab("verb:npc-fate", `changeform ${hex} unsent: no hosted cell named the actor's for ${now - p.heldAt} ms; dropped`);
                }
                return;
            }
            this.send(p, epoch, now);
        });
    }

    // deathService.killActor's NPC branch, as the kill is asked: the kill is
    // deferred, so the record is marked and
    // the apply runs as the kill lands (onUpdate's pass). The bind (`bind`,
    // the silent kill of a copy the game files spawned alive while the record
    // is dead) applies on any seat, the owner's own copy included (the record
    // is the previous owner's final state, this seat's truth to start from);
    // a kill by the word on a seat that simulates the actor never takes a
    // held record over its own engine's death (its sender serializes the new
    // one)
    onKilledHere(localId: number, bind: boolean): void {
        const rec = this.records.get(localId);
        if (!rec || rec.applied) {
            return;
        }
        if (!bind && this.controller.lookupListener(HostService).isMineLocal(localId)) {
            this.records.delete(localId);
            logTrace(this, `changeform ${localId.toString(16)}: the held record dropped, this seat's own engine killed the body`);
            return;
        }
        rec.killedHereAt = Date.now();
        rec.bindKill = rec.bindKill || bind;
        this.tryApply(rec, "right after the kill here", true);
    }

    // deathService.resurrectActor: the live word stands the body up; a held
    // dead record is stale with it, and so is this seat's unsent one
    onStoodUp(localId: number): void {
        if (this.records.delete(localId)) {
            logTrace(this, `changeform ${localId.toString(16)}: the record dropped, the live word stands the body up`);
        }
        this.pending.delete(localId);
    }

    // a record stands for the form here: held for the kill, or laid on the
    // body (a given-up apply stands for nothing: deathService's push runs as
    // before and the body falls where it is)
    hasRecord(formId: number): boolean {
        const rec = this.records.get(formId);
        return !!rec && (!rec.applied || rec.laid);
    }

    // the native laid the body from the record
    hasAppliedRecord(formId: number): boolean {
        const rec = this.records.get(formId);
        return !!rec && rec.laid;
    }

    private onAck(e: ConnectionMessage<ChangeFormAckMessage>): void {
        const { formId, fnv1a } = e.message;
        this.acked.set(formId, fnv1a);
        this.pending.delete(formId);
        logTrace(this, `changeform ${formId.toString(16)}: acked fnv ${fnv1a.toString(16)}`);
    }

    // a message handler: no native here; the record is held and its apply
    // queued to the next update
    private onApply(e: ConnectionMessage<ChangeFormApplyMessage>): void {
        const m = e.message;
        const hex = m.formId.toString(16);
        if (m.formId >= 0xff000000) {
            logTrace(this, `changeform ${hex}: a server-made copy's record is not this slice's, dropped`);
            return;
        }
        const fnv = fnv1a32Hex(m.body);
        const live = this.records.get(m.formId);
        if (live && live.fnv === fnv) {
            if (!live.applied) {
                // the same record served twice (with the word and at the
                // cell's load): one apply
                return;
            }
            if (live.laid) {
                // re-served for a body laid here (a cell's load): no re-apply
                // while the copy still reads dead; a copy alive again (a fresh
                // load of the actor) takes it as a new record
                this.controller.once("update", () => {
                    const again = this.records.get(m.formId);
                    if (!again || again.fnv !== fnv || !again.laid) {
                        return;
                    }
                    const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(m.formId));
                    const ac = refr ? this.sp.Actor.from(refr) : null;
                    if (ac && ac.isDead()) {
                        logTrace(this, `changeform ${hex}: the same record re-served for the laid body, no re-apply`);
                        return;
                    }
                    this.hold(m, fnv);
                });
                return;
            }
            // applied but not laid (given up): a fresh serve is a fresh chance
        }
        this.hold(m, fnv);
    }

    // the record held, the apply queued to the next update
    private hold(m: ChangeFormApplyMessage, fnv: number): void {
        if (this.records.size >= ChangeFormService.maxRecords && !this.records.has(m.formId)) {
            // Map iteration is insertion order: the oldest applied record goes,
            // never one whose reconcile is still owed
            for (const [id, old] of Array.from(this.records.entries())) {
                if (old.applied && !old.reconcileOwed) {
                    this.records.delete(id);
                    break;
                }
            }
        }
        this.records.set(m.formId, { formId: m.formId, formType: m.formType, flags: m.flags, version: m.version, body: m.body, remap: m.remap, fnv, receivedAt: Date.now(), applied: false, laid: false, reconcileOwed: false, queuedAt: 0, queuedWhen: "", attempts: 0, lastAttemptAt: 0, heldLogged: false, killedHereAt: 0, bindKill: false });
        this.controller.once("update", () => {
            const rec = this.records.get(m.formId);
            if (rec && !rec.applied && rec.fnv === fnv) {
                this.tryApply(rec, "at its arrival", false);
            }
        });
    }

    // The watcher's apply switch. ApplyChangeForm called off the main thread
    // froze a seat at a server restart on a DEAD copy (H1); since then the
    // native queues the engine steps
    // to the main thread (an SKSE task) and this seat reads the answer at its
    // updates (pollQueued), so the switch is false; it stays as the emergency
    // lever (true: a served record is held here and never laid, said once).
    private static readonly watcherApplyOff = false;

    // the apply, in the update's context: the copy must be dead here (else
    // the record is held for the kill, said once, and said not at all while
    // deathService's kill is in flight); `bind` is the kill's own call or
    // the pass for a bind kill, which applies on the owner's seat too
    private tryApply(rec: HeldRecord, when: string, bind: boolean): void {
        const hex = rec.formId.toString(16);
        const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(rec.formId));
        const ac = refr ? this.sp.Actor.from(refr) : null;
        // the choice is corpsePass's (src/sync/corpseLay.ts); this logs it
        // and lays the record
        const pass = corpsePass(this.factsOf(rec, ac, bind));
        if (pass === "off") {
            if (!rec.heldLogged) {
                rec.heldLogged = true;
                logLab("verb:npc-fate", `corpse ${hex} record held, the watcher apply is off on this build`);
            }
            return;
        }
        if (pass === "queued") {
            // an apply is in flight on the main thread (onKilledHere's call,
            // the poll): its answer decides, no second attempt meanwhile
            return;
        }
        if (pass === "menu") {
            // the poll's clock does not run the hold out meanwhile
            // (outlivesHold); the native refuses a lay whose task finds the
            // body's own loot menu opened after this check (ChangeForm.cpp,
            // ItemMenuRefresh::Shows)
            if (!rec.menuHeld) {
                rec.menuHeld = true;
                logLab("verb:npc-fate", `corpse ${hex} record held while this seat's ContainerMenu is open`);
            }
            return;
        }
        rec.menuHeld = false;
        if (pass === "no-actor") {
            // a game-file actor's form is always here; nothing else is this
            // slice's
            logTrace(this, `changeform ${hex}: no actor form here, the record waits`);
            return;
        }
        if (pass === "kill") {
            if (!rec.heldLogged && rec.killedHereAt === 0) {
                rec.heldLogged = true;
                logLab("verb:npc-fate", `corpse ${hex} record held until the kill`);
            }
            return;
        }
        if (pass === "simulated") {
            // this seat's engine's state stands; its own record goes out from
            // the rest
            this.records.delete(rec.formId);
            logTrace(this, `changeform ${hex}: the record dropped, this seat simulates the body`);
            return;
        }
        if (pass === "follow") {
            // the poll tries it again
            if (!rec.followLogged) {
                rec.followLogged = true;
                logLab("verb:npc-fate", `corpse ${hex} record held until this seat's follow of its stream rests`);
            }
            return;
        }
        // the native lays a record only on a copy with its 3D: a dead copy
        // out of range waits for its 3D rather than spend a try the native
        // refuses (five refused tries gave a record up until its next serve)
        if (pass === "lay" && refr && ac && corpseCopyWait({ dead: ac.isDead(), loaded3D: refr.is3DLoaded() }) === "3d") {
            if (!rec.loadHeld) {
                rec.loadHeld = true;
                logLab("verb:npc-fate", `corpse ${hex} record held until its copy's 3D loads here`);
            }
            return;
        }
        rec.loadHeld = false;
        if (pass !== "lay" || !refr) {
            return;
        }
        const now = Date.now();
        rec.attempts += 1;
        rec.lastAttemptAt = now;
        let raw: unknown;
        try {
            const rows = rec.remap.map((r) => `${r.offset}:${r.formId}:${r.index}`).join(",");
            raw = this.sp.callNative("TESModPlatform", "ApplyChangeForm", undefined, refr, rec.body, rec.flags | 0, rec.version, rows);
        } catch (e) {
            rec.applied = true;
            logLab("verb:npc-fate", `corpse ${hex} not applied: the native is missing on this platform (${e})`);
            return;
        }
        if (typeof raw !== "string" || raw === "") {
            rec.applied = true;
            logLab("verb:npc-fate", `corpse ${hex} not applied: the native answered ${typeof raw === "string" ? "an empty string" : `no string (${typeof raw})`}`);
            return;
        }
        const queued = parseQueuedAnswer(raw);
        if (queued === undefined) {
            rec.applied = true;
            logLab("verb:npc-fate", `corpse ${hex} not applied: the native's answer is no object`);
            return;
        }
        if (queued.queued) {
            // the engine steps run as the main thread's task; the answer is
            // read by onUpdate's pollQueued through ApplyChangeFormResult
            rec.queuedAt = now;
            rec.queuedWhen = when;
            logTrace(this, `changeform ${hex}: apply queued to the main thread (${when})`);
            return;
        }
        // answered at once: a refusal at the queue (an apply in flight, no
        // task interface) or an older platform's whole result
        let result: ChangeFormApplyResult | undefined;
        try {
            result = parseApplyResult(raw);
        } catch (e) {
            result = undefined;
        }
        this.onApplyResult(rec, result, when);
    }

    // the apply's answer, from the main thread's task or the queue's refusal
    private onApplyResult(rec: HeldRecord, result: ChangeFormApplyResult | undefined, when: string): void {
        const hex = rec.formId.toString(16);
        const now = Date.now();
        if (!result) {
            rec.applied = true;
            logLab("verb:npc-fate", `corpse ${hex} not applied: the native's answer is no object`);
            return;
        }
        if (!result.applied) {
            if (rec.attempts >= ChangeFormService.maxAttempts) {
                rec.applied = true;
            }
            logLab("verb:npc-fate", `corpse ${hex} not applied: ${result.reason} (attempt ${rec.attempts} of ${ChangeFormService.maxAttempts}, ${when}); ${result.detail}`);
            return;
        }
        rec.applied = true;
        rec.laid = true;
        // the lay finished the body's death (the platform's KillImmediate
        // after the lay) and nothing puts its ragdoll back, so without this
        // the corpse takes no hit or aimed spell on this seat
        this.controller.lookupListener(RagdollService).restoreCorpseRagdoll(rec.formId, "laid from its record");
        logLab("verb:npc-fate", `corpse ${hex} applied from the record: fnv ${rec.fnv.toString(16)}, ${rec.remap.length} rows remapped; patched fnv ${result.fnvPatched.toString(16)}, ${when}, ${now - rec.receivedAt} ms after the record came; ${result.detail}`);
        rec.reconcileOwed = true;
        this.tryReconcile(rec);
    }

    // the record carries the owner's at-rest inventory (kInventory) and the
    // lay imposed it, over the server's rows for the body's contents (R0), so
    // the fate's native runs once more after the lay: on a dead copy it
    // reconciles the inventory alone and leaves the laid body as it is
    // (FateApi.cpp, RerollOnGameThread). Tried at the lay's answer and on
    // every update until it runs
    private tryReconcile(rec: HeldRecord): void {
        const hex = rec.formId.toString(16);
        const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(rec.formId));
        const ac = refr ? this.sp.Actor.from(refr) : null;
        const pass = corpsePass(this.factsOf(rec, ac, rec.bindKill));
        if (pass === "menu") {
            if (!rec.menuHeld) {
                rec.menuHeld = true;
                logLab("verb:npc-fate", `corpse ${hex}: the reconcile after the lay held while this seat's ContainerMenu is open`);
            }
            return;
        }
        rec.menuHeld = false;
        if (pass !== "reconcile") {
            return;
        }
        rec.reconcileOwed = false;
        try {
            const reconciled = this.sp.rerollActor(rec.formId);
            logLab("verb:npc-fate", `corpse ${hex}: the record's inventory reconciled after the lay (${reconciled ? "queued" : "refused: no fate here"})`);
        } catch (e) {
            logLab("verb:npc-fate", `corpse ${hex}: no reconcile after the lay, the native is missing on this platform (${e})`);
        }
    }

    // what corpsePass reads, from the engine and the services
    private factsOf(rec: HeldRecord, ac: Actor | null, bind: boolean): CorpseFacts {
        return {
            applyOff: ChangeFormService.watcherApplyOff,
            queued: rec.queuedAt > 0,
            reconcileOwed: rec.reconcileOwed,
            menuOpen: this.sp.Ui.isMenuOpen("ContainerMenu"),
            actor: !!ac,
            dead: !!ac && ac.isDead(),
            bind: bind || rec.bindKill,
            simulatesHere: this.controller.lookupListener(HostService).isMineLocal(rec.formId),
            followed: this.controller.lookupListener(PropService).followsBody(rec.formId),
        };
    }

    // every update while an apply is queued: the main thread's answer, read
    // once through ApplyChangeFormResult; a task that never answers gives the
    // record up after queueWaitMs
    private pollQueued(rec: HeldRecord, now: number): void {
        const hex = rec.formId.toString(16);
        const late = now - rec.queuedAt >= ChangeFormService.queueWaitMs;
        const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(rec.formId));
        if (!refr) {
            if (late) {
                rec.queuedAt = 0;
                rec.applied = true;
                logLab("verb:npc-fate", `corpse ${hex} not applied: no actor form here to read the main thread's answer for ${ChangeFormService.queueWaitMs} ms`);
            }
            return;
        }
        let raw: unknown;
        try {
            raw = this.sp.callNative("TESModPlatform", "ApplyChangeFormResult", undefined, refr);
        } catch (e) {
            rec.queuedAt = 0;
            rec.applied = true;
            logLab("verb:npc-fate", `corpse ${hex} not applied: ApplyChangeFormResult is missing on this platform (${e})`);
            return;
        }
        if (typeof raw !== "string" || raw === "") {
            if (late) {
                rec.queuedAt = 0;
                rec.applied = true;
                logLab("verb:npc-fate", `corpse ${hex} not applied: no answer from the main thread's task in ${ChangeFormService.queueWaitMs} ms`);
            }
            return;
        }
        rec.queuedAt = 0;
        let result: ChangeFormApplyResult | undefined;
        try {
            result = parseApplyResult(raw);
        } catch (e) {
            result = undefined;
        }
        this.onApplyResult(rec, result, rec.queuedWhen);
    }

    // every update: the kill in flight (deferred)
    // lands within a frame or two, and the record whose body deathService
    // just killed is tried until it does, for killLandsMs, the first attempt
    // alone (a refusal's retries are the poll's). Every pollMs: a held record
    // is tried again (a kill the hook did not see, a refused apply retried)
    // and dropped after holdMs. Every resendMs: the owner's held and unacked
    // messages
    private onUpdate(): void {
        const now = Date.now();
        this.recordChangedBodies();
        if (this.records.size > 0) {
            this.records.forEach((rec) => {
                if (rec.queuedAt > 0) {
                    this.pollQueued(rec, now);
                }
            });
            this.records.forEach((rec) => {
                if (rec.reconcileOwed) {
                    this.tryReconcile(rec);
                }
            });
            this.records.forEach((rec) => {
                if (!rec.applied && rec.attempts === 0 && rec.killedHereAt > 0 && now - rec.killedHereAt < ChangeFormService.killLandsMs) {
                    this.tryApply(rec, "as the kill landed", rec.bindKill);
                }
            });
        }
        if (now - this.lastPoll >= ChangeFormService.pollMs) {
            this.lastPoll = now;
            this.records.forEach((rec, formId) => {
                if (rec.applied || rec.queuedAt > 0) {
                    return;
                }
                if (outlivesHold(now - rec.receivedAt, rec.menuHeld === true || rec.loadHeld === true)) {
                    this.records.delete(formId);
                    logLab("verb:npc-fate", `corpse ${formId.toString(16)} record dropped: held ${now - rec.receivedAt} ms, the copy never died here`);
                    return;
                }
                if (rec.attempts === 0 || now - rec.lastAttemptAt >= ChangeFormService.pollMs) {
                    this.tryApply(rec, "at the poll", rec.bindKill);
                }
            });
        }
        if (now - this.lastResend >= ChangeFormService.resendMs) {
            this.lastResend = now;
            this.resendPending(now);
        }
    }

    // the last acked hash per form (the owner's compare baseline)
    private readonly acked = new Map<number, number>();
    // the containers whose contents changed on this engine since
    // the last update (onContainerChanged)
    private readonly contentsChanged = new Set<number>();
    // this engine's kills by form id, the moment of each deathStart, kept for
    // CORPSE_REST_MIN_MS (dyingHere)
    private readonly diedHereAt = new Map<number, number>();
    // the owner's messages waiting for an epoch or an ack, by form id
    private readonly pending = new Map<number, PendingSend>();
    // the served records by form id (a game-file actor's id is the same on
    // every seat)
    private readonly records = new Map<number, HeldRecord>();
    private lastPoll = 0;
    private lastResend = 0;
    private static readonly pollMs = 2000;
    private static readonly holdMs = HOLD_MS;
    private static readonly maxAttempts = 5;
    private static readonly maxRecords = 128;
    private static readonly killLandsMs = 3000;
    private static readonly queueWaitMs = 15_000;
    private static readonly resendMs = 5000;
    private static readonly maxTries = 3;
}
