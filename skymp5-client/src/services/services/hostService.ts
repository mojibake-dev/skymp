import { Actor, Cell, CellAttachDetachEvent, CellFullyLoadedEvent, Game, ObjectReference, TESModPlatform, WorldSpace } from "skyrimPlatform";
import { lostAtReload } from "../../sync/reloadHandover";
import { MsgType } from "../../messages";
import { logError, logLab, logTrace } from "../../logging";
import { ConnectionMessage } from "../events/connectionMessage";
import { CreateActorMessage } from "../messages/createActorMessage";
import { HostGrantMessage } from "../messages/hostGrantMessage";
import { HostReleaseMessage } from "../messages/hostReleaseMessage";
import { ActorSighting, ActorSightingsMessage } from "../messages/actorSightingsMessage";
import { FormModel } from "../../view/model";
import { Movement } from "../../sync/movement";
import { ObjectReferenceEx } from "../../extensions/objectReferenceEx";
import { localIdToRemoteId, remoteIdToLocalId } from "../../view/worldViewMisc";
import { ClientListener, CombinedController, Sp } from "./clientListener";
import { LoginCellService } from "./loginCellService";
import { RefStateService } from "./refStateService";
import { RemoteServer } from "./remoteServer";
import { ScriptStateService } from "./scriptStateService";
import { doorLinkBatches } from "../../sync/doorLinks";
import { leftHourOf } from "../../sync/cellReset";

// one actor's hold: the record to stand at, the word's arrival, the asks made
// (the gate's move counts as the first), the checks run and the reports
// deferred past it
type PendingPlacement = { since: number; record: Movement; asks: number; askedAt: number; checks: number; deferred: Array<() => void>; dead: boolean; loadedAt: number };
// deferred reports released by a hold run on the next update, never inline
// (a release from the tick thread)
type Released = { remoteId: number; deferred: Array<() => void> };

// The storage key of the state a plugin reload must not lose (sp.storage
// survives one, ADR-041)
const HOST_STORAGE_KEY = "hostServiceState";

// ADR-035: one player's game runs a cell's
// NPCs and the server decides which. This game reports its loaded set, one
// CellLoaded per cell as the engine fully loads it (cellFullyLoaded, or the
// once-a-second read of a recently detached cell standing attached again,
// since a re-attach from the engine's buffer fires no event) and as
// it leaves the loaded set (Cell.isAttached read once a second); the server
// elects from those reports and its own grid, and tells this game with
// HostGrant and HostRelease, each carrying the cell's epoch. The hosted set
// here is what the other services ask: isHostedHere(refr), and isMine(form,
// refr) for an actor this game simulates and reports, where the grant and
// the server's own word on the actor (isHostedByOther false, flipped at the
// grant) agree. A grant whose epoch is not above the last seen for the cell
// in this connection is ignored (a late grant after a release); a release
// for a grant this game does not hold is ignored too; both clear when the
// player's own actor is created again (a reconnect, a restarted server
// counting from 1), when the loaded set is reported anew. The per-actor
// claim of old (Host 14, tryHost) is gone: the server ignores it.
export class HostService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        this.enabled = this.sp.settings["skymp5-client"]["cellHost"] !== false;
        if (!this.enabled) {
            logTrace(this, "cellHost is off in settings: no loaded set is reported, the server grants nothing");
        }
        // ADR-050: the stream's switch (a
        // bisect switch, not a play mode): off, the hosted set stays empty,
        // the hook reports the player alone and the host sends movement and
        // animation as before
        this.streamEnabled = this.sp.settings["skymp5-client"]["npcStream"] !== false;
        if (!this.streamEnabled) {
            logTrace(this, "npcStream is off in settings: no hosted actor's actions are streamed");
        }
        this.controller.on("cellFullyLoaded", (e) => this.onCellFullyLoaded(e));
        // the player's place is read again in each tick (cellAttachedFor; JS
        // state alone here, so a reconcile earlier in the same tick has read
        // the last tick's, a frame late at a cell change)
        this.controller.on("update", () => { this.placeRead = undefined; });
        this.controller.on("update", () => this.onUpdate());
        this.controller.emitter.on("hostGrantMessage", (e) => this.onHostGrant(e));
        this.controller.emitter.on("hostReleaseMessage", (e) => this.onHostRelease(e));
        this.controller.emitter.on("createActorMessage", (e) => this.onCreateActor(e));
        // the engine's actors in reach, for the roster (ActorSightings): an actor
        // the server does not hold is reported to it
        // while this game hosts the cell the actor stands in
        this.controller.on("update", () => this.checkPlacements());
        this.controller.on("cellAttach", (e) => this.onActorAttach(e));
        this.controller.on("cellDetach", (e) => this.onActorDetach(e));
        this.restore();
    }

    // Whether this game hosts the cell the reference stands in.
    isHostedHere(refr: ObjectReference | null | undefined): boolean {
        if (!refr) {
            return false;
        }
        const cell = refr.getParentCell();
        return cell !== null && this.hosted.has(cell.getFormID());
    }

    // Whether the actor behind `form` is this game's to simulate and report.
    // The server's word per actor (ADR-045
    // point 2 as revised): isHostedByOther false names the one
    // game that simulates the actor, a server-made 0xff copy and an actor
    // from the game files under its own id alike; the server derives it from
    // the cell's grant. The cell is not asked here: for a persistent
    // reference getParentCell is the worldspace's persistent cell, so
    // Riverwood's named residents never counted as their host's. A player's
    // figure is never false, and
    // the player's own actor is nobody's puppet.
    isMine(form: FormModel | undefined, refr: ObjectReference | null | undefined): boolean {
        if (!form || !refr) {
            return false;
        }
        if (refr.getFormID() === 0x14) {
            return false;
        }
        return form.isHostedByOther === false;
    }

    // The same for an actor by its local form id (a hit's aggressor, a
    // cast's caster): its form in the world model and its reference.
    isMineLocal(localId: number): boolean {
        const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(localId));
        const remoteId = localIdToRemoteId(localId);
        const world = this.controller.lookupListener(RemoteServer).getWorldModel();
        const form = world.forms.find((f) => f !== undefined && f.refrId === remoteId);
        return this.isMine(form, refr);
    }

    // Whether another game's word holds the actor: its form in the world
    // model with isHostedByOther true. False for an actor this game hosts,
    // and for one the server took back from this game's reach (no form, no
    // word at all: PuppetService.demoteOnLoss's case)
    isOthersLocal(localId: number): boolean {
        const remoteId = localIdToRemoteId(localId);
        const world = this.controller.lookupListener(RemoteServer).getWorldModel();
        const form = world.forms.find((f) => f !== undefined && f.refrId === remoteId);
        return !!form && form.isHostedByOther === true;
    }

    // The remote ids of the actors this game simulates, for the input
    // stream (sendInputsService): isMine's rule over the world model, the
    // player's own aside (an actor from the game files travels under its
    // own id, so remote and local ids agree for it).
    hostedActorRemoteIds(): number[] {
        const world = this.controller.lookupListener(RemoteServer).getWorldModel();
        const out: number[] = [];
        const seen = new Set<number>();
        world.forms.forEach((form, i) => {
            if (form === undefined || i === world.playerCharacterFormIdx) {
                return;
            }
            const remoteId = form.refrId;
            if (remoteId === undefined) {
                return;
            }
            // a promoted actor's reports
            // wait until its copy STANDS at the record (checkPlacements), so
            // the first report never carries the engine's stale position
            // (065955, 070357: the day copy at the mill reported 88 ms after
            // the gate's decision and before its move landed)
            if (this.pendingPlacement.has(remoteId)) {
                return;
            }
            const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(remoteIdToLocalId(remoteId)));
            if (refr && this.sp.Actor.from(refr) && this.isMine(form, refr)) {
                seen.add(remoteId);
                if (this.keepsReporting(remoteId, refr)) {
                    out.push(remoteId);
                }
            }
        });
        for (const id of Array.from(this.unwatchedFirst.keys())) {
            if (!seen.has(id)) {
                this.unwatchedFirst.delete(id);
                this.unwatchedLeft.delete(id);
            }
        }
        return out;
    }

    // Whether the report list keeps an actor this game's word names. Where
    // the engine says its cell is not attached here (another worldspace than
    // the player's, an exterior while the player stands in an interior, a
    // detached interior) and this game does not host it, only while it
    // stands in the first square it stood in there: the door's far side,
    // whose report carries its record through the door and in which the
    // server's follow takes its moves. Past that square the server refuses
    // every move of it (a follow vouches for a square its follower has
    // loaded), so it is not reported and its record stays where the server
    // has it until a game that loads its cell takes it. In the player's own
    // worldspace the engine cannot say (cellAttachedFor), and every square
    // is reported as before: a crossing into another host's square passes
    // on that report
    private keepsReporting(remoteId: number, refr: ObjectReference): boolean {
        // its place read once for the three questions (PlaceRead)
        const place = new PlaceRead(refr);
        if (this.hostsPlace(place) || this.cellAttachedAt(place) !== false) {
            if (this.unwatchedLeft.has(remoteId)) {
                logLab("verb:npc-handoff", `report list: ${remoteId.toString(16)} stands in a cell this game hosts or has loaded again; its reports resume`);
            }
            this.unwatchedFirst.delete(remoteId);
            this.unwatchedLeft.delete(remoteId);
            return true;
        }
        const here = HostService.squareKey(place);
        const first = this.unwatchedFirst.get(remoteId);
        if (first === undefined) {
            this.unwatchedFirst.set(remoteId, here);
            return true;
        }
        if (first === here) {
            return true;
        }
        if (!this.unwatchedLeft.has(remoteId)) {
            this.unwatchedLeft.add(remoteId);
            logLab("verb:npc-handoff", `report list: ${remoteId.toString(16)} walked on from ${first} to ${here}, where this game neither hosts nor has loaded a cell; not reported, its record stays where the server has it`);
        }
        return false;
    }

    // the square a reference stands in: an interior by its cell, an exterior
    // by its worldspace and 4096-unit grid square
    private static squareKey(place: PlaceRead): string {
        if (place.interior()) {
            return `interior ${place.cellId().toString(16)}`;
        }
        const world = place.worldId();
        const w = world !== null ? world.toString(16) : "0";
        return `${w} (${Math.floor(place.x() / 4096)}, ${Math.floor(place.y() / 4096)})`;
    }

    // the report list's first square for each actor standing where its cell
    // is not attached here, and those it has left out since walking on from it
    private unwatchedFirst = new Map<number, string>();
    private unwatchedLeft = new Set<number>();

    // ADR-050: the hosted set in the fork's
    // Skyrim Platform mirrors the word per actor (setHosted), so the hook on
    // the engine's action entry reports a hosted actor's actions beside the
    // player's; PuppetService calls this at every flip (live, puppet, lost,
    // unloaded). Idempotent: a native call on a change alone, and on a split.
    //
    // this set and the platform's can part at a hot reload: a reloaded
    // client resumes with its streamed actors, the platform's set
    // loses them, and they never come back while this set keeps them
    // (a host pass at a stand makes no native call after it), so the
    // actors stream no action and the platform refuses their scripts
    // as another seat's. What
    // made the split is assumed to be the reload's two instances (the stored
    // view's and the new services'); the platform's own answer (isHosted) is
    // read at most every nativeCheckMs per actor, and a split is set again
    private nativeChecked = new Map<number, number>();
    private static readonly nativeCheckMs = 2000;

    private nativeSplit(localId: number, hosted: boolean): boolean {
        const now = Date.now();
        if (now - (this.nativeChecked.get(localId) ?? 0) < HostService.nativeCheckMs || typeof this.sp.isHosted !== "function") {
            return false;
        }
        this.nativeChecked.set(localId, now);
        if (this.sp.isHosted(localId) === hosted) {
            return false;
        }
        logLab("verb:npc-stream", `${localId.toString(16)}: ${hosted ? "streamed" : "not streamed"} here by this client, the platform's set said otherwise; set again`);
        return true;
    }

    markHosted(localId: number, hosted: boolean): void {
        if (!this.streamEnabled || localId === 0x14) {
            return;
        }
        if (hosted === this.hostedActors.has(localId) && !this.nativeSplit(localId, hosted)) {
            return;
        }
        if (hosted) {
            this.hostedActors.add(localId);
        } else {
            this.hostedActors.delete(localId);
        }
        if (!this.sp.setHosted(localId, hosted)) {
            logError(this, `setHosted(${localId.toString(16)}, ${hosted}) refused`);
        } else if (hosted) {
            this.noteOwnerFlip();
        }
    }

    // The incoming half of a reload's hand-over (reloadHandover.ts): each
    // actor the restored set holds that the platform's set lost (the outgoing
    // client's teardown demoting through its own services) is set again; the
    // ids, for PuppetService to take live again
    setLostHostedAgain(): number[] {
        if (!this.streamEnabled || typeof this.sp.isHosted !== "function") {
            return [];
        }
        const lost = lostAtReload(this.hostedActors, (id) => this.sp.isHosted(id));
        const now = Date.now();
        for (const id of lost) {
            if (!this.sp.setHosted(id, true)) {
                logError(this, `setHosted(${id.toString(16)}, true) refused`);
            }
            this.nativeChecked.set(id, now);
        }
        if (lost.length > 0) {
            this.noteOwnerFlip();
            logLab("verb:npc-stream", `after the reload: ${lost.length} of ${this.hostedActors.size} hosted actor(s) the outgoing client's teardown let go, set again`);
        }
        return lost;
    }

    // Whether the actor's actions stream from here (markHosted's set): the
    // native action entry reports its actions. JS state alone, so a hook's
    // handler may ask (ActionSyncService's get-up hook)
    isStreamedHere(localId: number): boolean {
        return this.hostedActors.has(localId);
    }

    isStreamEnabled(): boolean {
        return this.streamEnabled;
    }

    // ADR-068's held entries: a count of this
    // seat's own hosting state gaining an owner here, as the platform was told
    // it (a cell's gate opened, an actor marked hosted, PuppetService's
    // promote, a reload's restore), read by ActivationService, which asks the
    // platform to replay its held trigger entries at the first update after a
    // change (the platform's gate held them while their presser's owner was
    // undecided here); compared, never read as a total
    ownerFlips(): number {
        return this.ownerFlipCount;
    }

    noteOwnerFlip(): void {
        this.ownerFlipCount += 1;
    }

    // ADR-059 decision 1: the platform's event block
    // admits a host-scoped script's events only to references in a cell this
    // game hosts; the hosted set is told to it at every grant, release, clear
    // and restore, on the next update (a message handler may call no native).
    // A platform without the native (an older dist) throws: harmless, logged
    // once. `now` from an update's own context (a grant's gate, openGate)
    private tellPlatform(cell: number, hosted: boolean, now = false) {
        const tell = () => {
            try {
                this.sp.callNative("TESModPlatform", "SetCellHosted", undefined, cell, hosted);
            } catch (e) {
                if (!this.platformToldOnce) {
                    this.platformToldOnce = true;
                    logTrace(this, `SetCellHosted unavailable on this platform: ${e}`);
                }
            }
        };
        if (now) {
            tell();
        } else {
            this.controller.once("update", tell);
        }
    }
    private platformToldOnce = false;

    // ADR-062 decision 1: the engine's own activation
    // of the cell's scripted world objects (activators and movable statics) is
    // lifted on the host at the grant and blocked again at the release, so a
    // plate's activation parents fire its spike wall and a lever's its
    // portcullis on the hosting seat alone (objectReferenceEx.dealWithRef
    // reads the same rule at a reference's creation). The pass walks the
    // cell's references by kind (Cell.getNumRefs and getNthRef, Papyrus's
    // own), on the next update (natives need the game thread). A trap family
    // reference is passed over both ways (ADR-068's trap rule, point 1: every seat
    // fires the family itself, so its activation is never lifted here nor
    // blocked again; objectReferenceEx.dealWithRef keeps the same rule).
    // `now` from an update's own context, as tellPlatform's
    private liftCellActivation(cell: number, hosted: boolean, now = false) {
        const lift = () => {
            const form = this.sp.Game.getFormEx(cell);
            const cellForm = form ? this.sp.Cell.from(form) : null;
            if (!cellForm) {
                return;
            }
            let touched = 0;
            let traps = 0;
            for (const kind of [this.sp.FormType.Activator, this.sp.FormType.MovableStatic]) {
                const n = cellForm.getNumRefs(kind);
                for (let i = 0; i < n; i++) {
                    const ref = cellForm.getNthRef(i, kind);
                    if (!ref) {
                        continue;
                    }
                    if (ObjectReferenceEx.isTrapFamily(ref.getFormID())) {
                        traps++;
                        continue;
                    }
                    ref.blockActivation(!hosted);
                    touched++;
                }
            }
            logTrace(this, `cell ${cell.toString(16)}: the engine's activation ${hosted ? "lifted" : "blocked"} on ${touched} scripted world object(s) (ADR-062)${traps > 0 ? `, ${traps} trap reference(s) left to the engine (D-S3)` : ""}`);
        };
        if (now) {
            lift();
        } else {
            this.controller.once("update", lift);
        }
    }

    // a granted cell's load doors' links, asked at the gate in the same walk's
    // shape (Cell.getNumRefs and getNthRef for doors; PuppetApi::
    // PollLinkedDoors reads each link on the game thread and answers it by
    // the next update), so a resident's first try at one of its doors finds
    // the link read: a door asked cold answers "no load door" once, and a
    // walker's activation of it mid-swing is dropped
    // (ActivationService.isLoadDoor). Game-file doors alone, LINK_POLL_MOST a
    // call
    private askDoorLinks(cell: number) {
        if (typeof this.sp.pollLinkedDoors !== "function") {
            return;
        }
        const form = this.sp.Game.getFormEx(cell);
        const cellForm = form ? this.sp.Cell.from(form) : null;
        if (!cellForm) {
            return;
        }
        const kind = this.sp.FormType.Door;
        const n = cellForm.getNumRefs(kind);
        const batches = doorLinkBatches(n, (i) => cellForm.getNthRef(i, kind)?.getFormID() ?? 0);
        for (const batch of batches) {
            this.sp.pollLinkedDoors(batch);
        }
        logTrace(this, `cell ${cell.toString(16)}: the links of ${batches.reduce((sum, b) => sum + b.length, 0)} door(s) asked at the grant`);
    }

    // a grant's gate, from ScriptStateService's pass in an update's context
    // (ADR-068 rung 3, the script record): the platform's hosted set
    // and the activation lift at once, after the cell's script records are
    // applied; a grant released or replaced meanwhile opens nothing (its
    // release told the platform already). Rung 4 (amendment B): the cell's
    // held ref state words go on first, inside the same pass, so the new
    // host's engine starts from the record (RefStateService)
    private openGate(cell: number, epoch: number) {
        if (this.hosted.get(cell) !== epoch) {
            logTrace(this, `cell ${cell.toString(16)}: the gate of the grant at epoch ${epoch} stays shut, the grant is gone`);
            return;
        }
        this.controller.lookupListener(RefStateService).applyAtGrant(cell);
        this.tellPlatform(cell, true, true);
        this.liftCellActivation(cell, true, true);
        this.askDoorLinks(cell);
        this.noteOwnerFlip();
        this.resetIfDue(cell);
    }

    // A cell's reset is its host's engine's (ADR-063; sync/cellReset): the
    // hour the cell's last host left it, carried once by this grant, goes to
    // the platform now that the gate is open and the platform knows the cell
    // is hosted here, so each reset object's script makes its calls as the
    // owner's. The platform gives the engine the hour and runs the engine's
    // own reset pass; the engine decides. An older platform has no such
    // call, said once
    private resetIfDue(cell: number) {
        const hour = this.leftHours.get(cell);
        if (hour === undefined) {
            return;
        }
        this.leftHours.delete(cell);
        if (typeof this.sp.resetCellIfDue !== "function") {
            if (!this.resetExportMissing) {
                this.resetExportMissing = true;
                logTrace(this, "resetCellIfDue unavailable on this platform; no cell this game hosts is reset by the hour it was left");
            }
            return;
        }
        try {
            const taken = this.sp.resetCellIfDue(cell, hour) === true;
            logTrace(this, `[verb:cell-reset] cell ${cell.toString(16)} was left at hour ${hour}: ${taken ? "handed to the engine's own reset pass" : "the platform took no hour"}`);
        } catch (e) {
            logError(this, "resetCellIfDue threw for cell", cell.toString(16), e);
        }
    }

    // The cells this game hosts, with their epochs.
    hostedCells(): ReadonlyMap<number, number> {
        return this.hosted;
    }

    // Whether this game hosts the cell, by its id (a prop nobody's word
    // names is the cell's host's)
    hostsCell(cellId: number): boolean {
        return cellId !== 0 && this.hosted.has(cellId);
    }

    // whether this game hosts the cell a reference stands
    // in. A persistent exterior reference (a load door) reports its
    // worldspace's persistent cell as its parent, so it is found by its
    // position against each hosted exterior cell's grid square (the
    // platform's cellGridOf, read on the game thread at the grant; a square
    // not read yet is asked for and counts as not hosted until it answers)
    hostsRef(ref: ObjectReference): boolean {
        return this.hostsPlace(new PlaceRead(ref));
    }

    private hostsPlace(place: PlaceRead): boolean {
        if (place.cell() && this.hostsCell(place.cellId())) {
            return true;
        }
        const world = place.worldId();
        return world !== null && this.hostsPosition(world, place.x(), place.y());
    }

    hostsPosition(world: number, x: number, y: number): boolean {
        return this.squareAmong(this.hosted.keys(), world, x, y, false);
    }

    // Whether the grid square of (x, y) in the worldspace is one of the
    // cells' squares (the platform's cellGridOf); a cell whose square is not
    // read yet is asked for (gridAskDue) and counts as `unread` says until it
    // answers, and so does every cell without the platform's two natives
    private squareAmong(cells: Iterable<number>, world: number, x: number, y: number, unread: boolean): boolean {
        if (typeof this.sp.cellGridOf !== "function" || typeof this.sp.pollCellGrids !== "function") {
            return unread;
        }
        const gx = Math.floor(x / 4096);
        const gy = Math.floor(y / 4096);
        const now = Date.now();
        const asks: number[] = [];
        let found = false;
        let unknown = false;
        for (const cell of Array.from(cells)) {
            const grid = this.sp.cellGridOf(cell);
            if (grid === null) {
                unknown = true;
                if (asks.length < HostService.gridAsksMax && this.gridAskDue(cell, now)) {
                    asks.push(cell);
                }
                continue;
            }
            if (grid.world === world && grid.x === gx && grid.y === gy) {
                found = true;
            }
        }
        if (asks.length > 0) {
            this.sp.pollCellGrids(asks);
        }
        return found || (unknown && unread);
    }

    // Whether a cell's grid square is due an ask, marked asked when it is:
    // never asked, or asked gridAskAgainMs ago. The platform's map of read
    // squares starts over whole past its kCellGridsMax (PuppetApi.cpp's
    // PollCellGrids), so a square read once can read null again; asked once
    // only, it stayed unread for the rest of the sitting, hostsPosition then
    // reading a hosted persistent door as not hosted and watchesRef reading
    // every exterior door in the player's worldspace as watched). A square still unread is asked
    // again each gridAskAgainMs, no oftener; the asked map starts over at
    // the platform's size
    private gridAskDue(cell: number, now: number): boolean {
        const askedAt = this.gridAsked.get(cell);
        if (askedAt !== undefined && now - askedAt < HostService.gridAskAgainMs) {
            return false;
        }
        if (askedAt === undefined && this.gridAsked.size >= HostService.gridAskedMax) {
            this.gridAsked.clear();
        }
        this.gridAsked.set(cell, now);
        return true;
    }

    // the cells whose grid square was asked for, with when (squareAmong: the
    // hosted set's for hostsPosition, the loaded set's for watchesRef; a
    // grant, onHostGrant)
    private gridAsked = new Map<number, number>();
    // pollCellGrids' ids per call, at most (its typing's 256)
    private static readonly gridAsksMax = 256;
    // an unread square's next ask, this long after its last at the soonest
    private static readonly gridAskAgainMs = 5_000;
    // the asked map's size, at most: the platform's kCellGridsMax
    // (PuppetApi.cpp), past which its own map starts over
    private static readonly gridAskedMax = 4096;

    // Crossing (iii) (ActivationService.crossUnwatched):
    // whether this game watches the cell a reference stands in, so a walker
    // crossing there is seen here. True when it hosts that cell (hostsRef)
    // or has it attached, read as the release rule reads it (cellAttachedFor:
    // the player's own interior, another interior's Cell.isAttached, an
    // exterior reference while the player stands in an interior or another
    // worldspace in no attached cell). In the player's own worldspace an
    // exterior reference is found by its grid square among the loaded set's,
    // the cells this engine reports attached (a persistent reference's parent
    // is the worldspace's persistent cell, so the square is read as hostsRef
    // reads it); a loaded cell whose square is not read yet counts as
    // watched until it answers. Where nothing can say, true: the block holds
    watchesRef(ref: ObjectReference): boolean {
        if (this.hostsRef(ref)) {
            return true;
        }
        const attached = this.cellAttachedFor(ref);
        if (attached !== undefined) {
            return attached;
        }
        const world = ref.getWorldSpace();
        if (!world || this.playerPlace() === null) {
            return true;
        }
        return this.squareAmong(this.loaded, world.getFormID(), ref.getPositionX(), ref.getPositionY(), true);
    }

    // ADR-051 decision 1: an actor whose cell is not
    // attached is simulated by nobody here and released to its schedule:
    // whether this engine has the cell a reference stands in attached, by the
    // engine's own reads: true or false where they say, undefined where they
    // cannot. An interior reference's parent is its own cell, read through
    // Cell.isAttached, the read the loaded set polls each second (here at
    // once, without the poll's second). An exterior reference while the
    // player stands in an interior or in another worldspace is in no attached
    // cell: the engine detaches the exterior grid at an interior's load and
    // keeps its 3D in the buffer (a warm exit from an interior re-attaches the
    // exterior with no event).
    // In the player's own worldspace the attached grid is the ini's
    // (uGridsToLoad) and a persistent reference's parent is the worldspace's
    // persistent cell, so the answer there is undefined and the caller keeps
    // its own read. The code assumes an interior's
    // buffered cell answers isAttached false while the player stands in
    // another interior.
    // The player's own interior counts as attached without the read: while it
    // loads, its actors can have their 3D before the cell answers isAttached
    // true, and a copy another seat hosts is demoted at its first 3D there as
    // before. The player's place is read once per
    // tick (playerPlace), since reconcile asks this for every NPC with a 3D
    // on every view update
    cellAttachedFor(ref: ObjectReference): boolean | undefined {
        return this.cellAttachedAt(new PlaceRead(ref));
    }

    private cellAttachedAt(place: PlaceRead): boolean | undefined {
        const player = this.playerPlace();
        if (player === null) {
            return undefined;
        }
        if (place.interior()) {
            return place.cellId() === player.cell || place.cell()!.isAttached();
        }
        const world = place.worldId();
        if (world === null) {
            return undefined;
        }
        return player.world !== 0 && player.world === world ? undefined : false;
    }

    // the player's parent cell and worldspace (0 for none, as in an
    // interior), read at the first ask of each tick; null with no player
    private playerPlace(): { cell: number; world: number } | null {
        if (this.placeRead === undefined) {
            const player = this.sp.Game.getPlayer();
            if (!player) {
                this.placeRead = null;
            } else {
                const cell = player.getParentCell();
                const world = player.getWorldSpace();
                this.placeRead = { cell: cell ? cell.getFormID() : 0, world: world ? world.getFormID() : 0 };
            }
        }
        return this.placeRead;
    }

    // the tick's read of the player's place (playerPlace), cleared at each
    // update; undefined until the tick's first ask
    private placeRead: { cell: number; world: number } | null | undefined = undefined;

    // ADR-065, Ownership: the epoch a
    // report of an actor's record carries, the host epoch this client holds
    // for the actor's cell (ADR-066's stamp): its parent cell's grant; for a
    // persistent reference, whose parent cell is the worldspace's persistent
    // cell (isMine's note above), the player's own cell's grant when both
    // stand in one worldspace and one 4096-unit grid square (the exterior
    // cell's size, movementApply's cellWidth); 0 when neither names a hosted
    // cell, which the server refuses (E_CHANGEFORM_EPOCH) and the sender's
    // line says
    epochForActor(refr: ObjectReference): number {
        const cell = refr.getParentCell();
        const own = cell ? this.hosted.get(cell.getFormID()) : undefined;
        if (own !== undefined) {
            return own;
        }
        const player = this.sp.Game.getPlayer();
        const playerCell = player ? player.getParentCell() : null;
        const world = refr.getWorldSpace();
        const playerWorld = player ? player.getWorldSpace() : null;
        if (!player || !playerCell || !world || !playerWorld || world.getFormID() !== playerWorld.getFormID()) {
            return 0;
        }
        const sameSquare = Math.floor(refr.getPositionX() / 4096) === Math.floor(player.getPositionX() / 4096)
            && Math.floor(refr.getPositionY() / 4096) === Math.floor(player.getPositionY() / 4096);
        return sameSquare ? (this.hosted.get(playerCell.getFormID()) ?? 0) : 0;
    }

    // the word named this
    // seat for `remoteId`, and its reports hold until the engine's copy
    // STANDS at the record (the engine's cell the record's and the position
    // within placedWithinUnits), checked each update. One mover per
    // promotion: the hold (the view's gate defers to a standing hold,
    // formView); the hold asks the move on its second check and asks again
    // every reaskAfterMs while an ask has not landed, up to maxAsks (the last
    // at about 6 s, past a cold login's load block, where MoveRefrToPosition
    // is a no-op for 50 Papyrus updates of 80 ms or more, LoadGame.cpp: at
    // least 4 s, 5 by its own comment); the timeout counts from the last ask,
    // so a late landing is waited for and a stuck one is released with a
    // line naming both positions. A body is never moved: a dead record is not
    // held and a copy found dead is released unmoved (item 2). A missing form
    // or record releases at once, so no actor is held for good. Reports
    // deferred past the hold (a death) run at its release (item 4).
    holdUntilPlaced(remoteId: number, record: Movement | undefined, deadByTheWord = false): void {
        if (!record) {
            logTrace(this, `hold for ${remoteId.toString(16)}: no record held, nothing to place at`);
            return;
        }
        const live = this.pendingPlacement.get(remoteId);
        // the word's own dead flag (the create word's isDead, the model's), not
        // the movement's, which the create word builds false (review item 2); a
        // dead word ends a live hold unmoved, its deferred reports dropped (the
        // server's word stands)
        if (deadByTheWord || record.isDead) {
            // a dead word: no move ever, but the reports hold until the
            // engine's copy IS dead here (formView's bind kill at its first
            // check with 3D) or deadBindTimeoutMs pass, so a fresh process whose
            // engine loaded the body alive never sends an alive sample of a dead
            // record (the server
            // took such a sample as a resurrection by the host's engine)
            if (live) {
                live.record = record;
                live.dead = true;
                logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: dead at the word, a body is never moved; the hold waits for the body to be dead here${live.deferred.length > 0 ? `, ${live.deferred.length} deferred report(s) dropped (the server's word stands)` : ""}`);
                live.deferred = [];
            } else {
                this.pendingPlacement.set(remoteId, { since: Date.now(), record, asks: 0, askedAt: 0, checks: 0, deferred: [], dead: true, loadedAt: 0 });
                logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: dead at the word, a body is never moved; the reports wait for the body to be dead here`);
            }
            return;
        }
        if (live) {
            // a re-sent word mid-hold refreshes the record and keeps the hold's
            // deferred reports and its asks (review item 7); a live word on a
            // dead hold turns it back into a placing hold (round six's
            // review, item 6)
            live.record = record;
            if (live.dead) {
                live.dead = false;
                live.since = Date.now();
                live.asks = 0;
                live.askedAt = 0;
                live.checks = 0;
                logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: the word is live again, the hold places`);
            }
            return;
        }
        this.pendingPlacement.set(remoteId, { since: Date.now(), record, asks: 0, askedAt: 0, checks: 0, deferred: [], dead: false, loadedAt: 0 });
    }

    // a demote (the word names another game) or any other end of the
    // reason to hold: the hold ends with its deferred reports run
    releaseHold(remoteId: number, why: string): void {
        const hold = this.pendingPlacement.get(remoteId);
        if (!hold) {
            return;
        }
        this.pendingPlacement.delete(remoteId);
        // a demote: this seat is no longer the actor's reporter, so a death it
        // deferred cannot be reported by it (the server would refuse it,
        // E_DEATH_NOT_HOST); the new host's engine or the server's word carries
        // it, and the drop is said (review item 1)
        logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: released after ${Date.now() - hold.since} ms, ${why}${hold.deferred.length > 0 ? `; ${hold.deferred.length} deferred report(s) dropped with it (not this seat's to send)` : ""}`);
    }

    // the live word (isDead false, the RespawnEvent): a dead hold turns back
    // into a placing hold with the record refreshed, never a bare release (a
    // teleporting respawn lands frames later behind the ragdoll's removal)
    reviveHold(remoteId: number, record: Movement | undefined): void {
        const live = this.pendingPlacement.get(remoteId);
        if (!live || !live.dead) {
            return;
        }
        if (record) {
            live.record = record;
        }
        live.dead = false;
        live.since = Date.now();
        live.asks = 0;
        live.askedAt = 0;
        live.checks = 0;
        logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: the record is alive again (the live word), the hold places`);
    }

    // the senders of a report that carries a position (a death, a shot's or a
    // cast's origin): the word and the placement
    isReportable(localId: number): boolean {
        return this.isMineLocal(localId) && !this.pendingPlacement.has(localIdToRemoteId(localId));
    }

    isHeld(localId: number): boolean {
        return this.pendingPlacement.has(localIdToRemoteId(localId));
    }

    // a report that can wait (a death: the engine's kill stands on this seat
    // and the server's word is late, never lost) runs when the hold ends,
    // placed or not; true when deferred, false when there is no hold
    deferPastHold(localId: number, what: string, run: () => void): boolean {
        const remoteId = localIdToRemoteId(localId);
        const hold = this.pendingPlacement.get(remoteId);
        if (!hold) {
            return false;
        }
        hold.deferred.push(run);
        logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: ${what} deferred past the hold`);
        return true;
    }

    // queued for the next update (never run inline: a release can come from
    // the tick thread, where natives are refused)
    private runDeferred(remoteId: number, deferred: Array<() => void>): void {
        if (deferred.length > 0) {
            this.released.push({ remoteId, deferred });
        }
    }

    private runReleased(): void {
        if (this.released.length === 0) {
            return;
        }
        const batch = this.released;
        this.released = [];
        for (const r of batch) {
            for (const run of r.deferred) {
                try {
                    run();
                } catch (e) {
                    logError(this, `hold ${r.remoteId.toString(16)}: a deferred report threw: ${e}`);
                }
            }
        }
    }

    private checkPlacements(): void {
        this.runReleased();
        if (this.pendingPlacement.size === 0) {
            return;
        }
        const now = Date.now();
        this.pendingPlacement.forEach((hold, remoteId) => {
            // a throw inside one hold's check must not stop the others' or
            // hold this actor for good (item 8)
            try {
                this.checkPlacement(hold, remoteId, now);
            } catch (e) {
                this.pendingPlacement.delete(remoteId);
                logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: the check threw (${e}); released`);
                this.runDeferred(remoteId, hold.deferred);
            }
        });
    }

    private checkPlacement(hold: PendingPlacement, remoteId: number, now: number): void {
        hold.checks += 1;
        const refr = ObjectReference.from(Game.getFormEx(remoteIdToLocalId(remoteId)));
        if (!refr) {
            // a server-made copy's form follows its create word by frames (the
            // client places it); the hold waits for it and releases only when
            // none appears within the whole budget (review item 7)
            if (now - hold.since >= HostService.noFormTimeoutMs) {
                this.pendingPlacement.delete(remoteId);
                logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: no form here after ${now - hold.since} ms, released`);
                this.runDeferred(remoteId, hold.deferred);
            }
            return;
        }
        if (hold.dead) {
            // the bind needs the copy's 3D, so the budget counts from the 3D
            // load, not the word (round six's review, item 5), under a far cap
            const body = Actor.from(refr);
            if (hold.loadedAt === 0 && refr.is3DLoaded()) {
                hold.loadedAt = now;
            }
            if (body && body.isDead()) {
                this.pendingPlacement.delete(remoteId);
                logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: the body is dead here after ${now - hold.since} ms; released`);
                this.runDeferred(remoteId, hold.deferred);
            } else if ((hold.loadedAt !== 0 && now - hold.loadedAt >= HostService.deadBindTimeoutMs) || now - hold.since >= HostService.deadHoldCapMs) {
                this.pendingPlacement.delete(remoteId);
                logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: dead at the word but alive here after ${now - hold.since} ms${hold.loadedAt !== 0 ? ` (${now - hold.loadedAt} ms since its 3D loaded)` : " (its 3D never loaded)"}; released, the server's rules decide`);
                this.runDeferred(remoteId, hold.deferred);
            }
            return;
        }
        const r = hold.record;
        const engineCell = ObjectReferenceEx.getWorldOrCell(refr);
        const ex = refr.getPositionX(), ey = refr.getPositionY(), ez = refr.getPositionZ();
        const dist = Math.sqrt((ex - r.pos[0]) ** 2 + (ey - r.pos[1]) ** 2 + (ez - r.pos[2]) ** 2);
        const engineAt = `(${ex.toFixed(0)}, ${ey.toFixed(0)}, ${ez.toFixed(0)}) in ${engineCell.toString(16)}`;
        const recordAt = `(${r.pos[0].toFixed(0)}, ${r.pos[1].toFixed(0)}, ${r.pos[2].toFixed(0)}) in ${r.worldOrCell.toString(16)}`;
        const asked = hold.asks === 0 ? "never asked" : `asked ${hold.asks} time(s), the last at +${hold.askedAt - hold.since} ms`;
        if (engineCell === r.worldOrCell && dist <= HostService.placedWithinUnits) {
            this.pendingPlacement.delete(remoteId);
            logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: placed at the record after ${now - hold.since} ms (${asked}), the engine at ${engineAt}, the record at ${recordAt}; released`);
            this.runDeferred(remoteId, hold.deferred);
            return;
        }
        const actor = Actor.from(refr);
        if (actor && actor.isDead()) {
            this.pendingPlacement.delete(remoteId);
            logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: dead on this seat after ${now - hold.since} ms, a body is never moved, the engine at ${engineAt}, the record at ${recordAt}; released unmoved`);
            this.runDeferred(remoteId, hold.deferred);
            return;
        }
        // an actor this engine holds in a furniture is placed by it (seatedBy)
        const seat = actor ? HostService.seatedBy(actor) : undefined;
        if (seat) {
            this.pendingPlacement.delete(remoteId);
            logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: seated here after ${now - hold.since} ms (${seat}), the engine at ${engineAt}, the record at ${recordAt}; released unmoved, its furniture places it`);
            this.runDeferred(remoteId, hold.deferred);
            return;
        }
        // the hold is the one mover while it stands (the view's gate defers to
        // it, formView): the first check leaves a frame for the word's apply,
        // the second asks, and an ask that did not land is repeated every
        // reaskAfterMs up to maxAsks (a cold login's first 50 Papyrus updates
        // make the move a no-op, LoadGame.cpp, 4 to 5 s: the load block)
        const askNow = (hold.asks === 0 && hold.checks >= 2) ||
            (hold.asks >= 1 && hold.asks < HostService.maxAsks && now - hold.askedAt >= HostService.reaskAfterMs);
        if (askNow) {
            hold.asks += 1;
            hold.askedAt = now;
            const target = Game.getFormEx(r.worldOrCell);
            if (target) {
                TESModPlatform.moveRefrToPosition(refr, Cell.from(target), WorldSpace.from(target), r.pos[0], r.pos[1], r.pos[2],
                    r.rot[0] * Math.PI / 180, r.rot[1] * Math.PI / 180, r.rot[2] * Math.PI / 180);
            }
            logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: ${hold.asks === 1 ? "asked" : "re-asked"} the move at +${now - hold.since} ms${target ? "" : " (the record's cell is not a form here)"}, the engine at ${engineAt}`);
            return;
        }
        if (hold.asks >= HostService.maxAsks && now - hold.askedAt >= HostService.placementTimeoutMs) {
            this.pendingPlacement.delete(remoteId);
            logLab("verb:npc-handoff", `hold ${remoteId.toString(16)}: not placed after ${now - hold.since} ms (${asked}), the engine at ${engineAt}, the record at ${recordAt}; released on the timeout`);
            this.runDeferred(remoteId, hold.deferred);
        }
    }

    // the furniture this engine
    // holds `actor` in, said for the line (its reference, the sit state;
    // Papyrus GetFurnitureReference, SKSE, and GetSitState: 2 wants to sit,
    // 3 sitting), or undefined when it holds none. A furniture's actor is
    // its furniture's to place: the package seats it at the cell's load, and
    // the record's place, a point the engine never had it at, throws it out.
    // Arvel 0x39655 loaded into his web, WebFurnitureMarker 0x46e90 at
    // (3918, -3313, -1779) (Skyrim.esm, cell 0x371de), on
    // both seats;
    // the promote's setPosition and the hold's move took him 98 units off,
    // to the record, which held his ACHR's own place (3822, -3336, -1779),
    // and in the move's frame the engine performed ActionActivate 0x13009 with
    // IdleForceDefaultState 0x86840 on him.
    // Out of the furniture, the web's idles (IdleWebThrashShort, the
    // trigger's SpiderWebAnimationsSCRIPT) and its exit (WebIdleExit,
    // conditioned on Variable03 5, which MS13WebDestructibleSCRIPT sets at the
    // web's destruction) had no web state to play in: isInFurniture read 0
    // on both seats through his death. A record a previous host sampled elsewhere
    // loses to the seat as well: this engine's package seated the actor at
    // the load and would seat it again (assumed), so
    // the furniture is this engine's own answer. Assumed: a demoted
    // actor keeps its furniture reference until the promote reads it
    static seatedBy(actor: Actor): string | undefined {
        const furniture = actor.getFurnitureReference();
        const sit = actor.getSitState();
        if (!furniture && sit !== 2 && sit !== 3) {
            return undefined;
        }
        return `in furniture ${furniture ? furniture.getFormID().toString(16) : "none yet"}, sit state ${sit}`;
    }

    private readonly pendingPlacement = new Map<number, PendingPlacement>();
    private released: Released[] = [];
    private static readonly placedWithinUnits = 64;
    // another ask every 1.5 s while the last did not land, up to five asks
    // (the last at about 6 s, past a cold login's load block of at least 4 s,
    // 5 by LoadGame.cpp's own comment); the release two seconds after the
    // last ask, so a stuck placement holds the actor for about 8 s at most; a
    // copy whose form never appears is released at noFormTimeoutMs. Known
    // limit (review item 6): a death deferred that long carries the engine's
    // position at the hold's end and may miss the server's hit window or its
    // 2048-unit bound, where the server's refusal line says so. The view's
    // gate asks a move on the same cadence (formView's moveAskDue).
    static readonly reaskAfterMs = 1500;
    static readonly maxAsks = 5;
    private static readonly placementTimeoutMs = 2000;
    private static readonly noFormTimeoutMs = 5000;
    // a dead word's hold: the bind kill runs within formView's 2 s check once
    // the 3D loads; past this the server's host stamp holds the death anyway
    private static readonly deadBindTimeoutMs = 8000;
    // a dead hold whose copy never loads 3D is released at this cap
    private static readonly deadHoldCapMs = 120000;

    private onCellFullyLoaded(e: CellFullyLoadedEvent) {
        const id = e.cell.getFormID();
        this.detached.delete(id);
        if (this.loaded.has(id)) {
            return;
        }
        this.loaded.add(id);
        this.report(id, true);
    }

    // Once a second: a cell the engine detached since (or whose form is gone)
    // leaves the loaded set and is reported so. Every refreshMs the whole
    // loaded set is reported again: a report is a bit the server sets, so a
    // repeat costs nothing there, and it heals a report the server never
    // took (a teleport's burst ran past the
    // budget and the landing cell's own report was refused, never retried,
    // and the cell went unhosted for the run; the budget is sized for the
    // burst since, and this is the second line).
    private onUpdate() {
        const now = Date.now();
        if (now - this.lastPoll < HostService.pollMs) {
            return;
        }
        this.lastPoll = now;
        this.reportSightings(now);
        for (const id of Array.from(this.loaded)) {
            const cell = this.sp.Cell.from(this.sp.Game.getFormEx(id));
            if (cell === null || !cell.isAttached()) {
                this.loaded.delete(id);
                this.detached.set(id, now);
                this.report(id, false);
            }
        }
        while (this.detached.size > HostService.reattachMaxCells) {
            // Map iteration is insertion order: the oldest detach goes first
            const oldest = this.detached.keys().next().value;
            if (oldest === undefined) {
                break;
            }
            this.detached.delete(oldest);
        }
        // the player's own cell, without waiting for an event: at a teleport
        // the engine's cellFullyLoaded for the destination cell itself can go
        // missing while its neighbours' arrive (c1 reported 9752, 9733, 9712
        // and 9731 and never 9732, the landing's
        // own, so Riverwood's centre went unhosted for the run; the 30 s
        // refresh re-reports only what this set holds). The player's parent
        // cell is the engine's answer for the player, interior or exterior
        const player = this.sp.Game.getPlayer();
        const own = player ? player.getParentCell() : null;
        if (own && own.isAttached() && !this.loaded.has(own.getFormID())) {
            const id = own.getFormID();
            this.loaded.add(id);
            this.report(id, true);
            logTrace(this, `own cell ${id.toString(16)} reported without its load event`);
            // a login inside a cell (a save
            // load) gets no load event for it, so its entry events are sent
            // once after the grant and the records' apply (LoginCellService)
            this.controller.lookupListener(LoginCellService).noteWithoutLoadEvent(id);
        }
        // a cell the engine re-attaches from its buffer fires no cellFullyLoaded
        // either (a warm exit
        // from an interior re-attaches the exterior with no event, so only
        // its own cell is re-reported and the rest stay unhosted,
        // while a cold exit fires them),
        // so a cell detached within the window is read again
        // each second and reported when it stands attached again
        for (const [id, at] of Array.from(this.detached.entries())) {
            if (now - at > HostService.reattachWindowMs || this.loaded.has(id)) {
                this.detached.delete(id);
                continue;
            }
            if (at === now) {
                // detached in this very poll: read again next second
                continue;
            }
            const cell = this.sp.Cell.from(this.sp.Game.getFormEx(id));
            if (cell !== null && cell.isAttached()) {
                this.detached.delete(id);
                this.loaded.add(id);
                this.report(id, true);
                logLab("verb:cell-host", `cell ${id.toString(16)} re-attached without its load event, reported ${now - at} ms after its detach`);
            }
        }
        if (now - this.lastRefresh >= HostService.refreshMs) {
            this.lastRefresh = now;
            for (const id of Array.from(this.loaded)) {
                this.report(id, true);
            }
        }
        this.persist();
    }

    private onHostGrant(e: ConnectionMessage<HostGrantMessage>) {
        const { cell, epoch } = e.message;
        const last = this.lastEpoch.get(cell) ?? 0;
        if (epoch <= last) {
            logTrace(this, `grant for cell ${cell.toString(16)} at epoch ${epoch} ignored: epoch ${last} seen`);
            return;
        }
        this.lastEpoch.set(cell, epoch);
        this.hosted.set(cell, epoch);
        // the hour the cell's last host left it rides the first grant after
        // the cell stood unhosted, and waits here for the gate (resetIfDue);
        // a grant without one forgets an older grant's
        const leftHour = leftHourOf(e.message);
        if (leftHour === undefined) {
            this.leftHours.delete(cell);
        } else {
            this.leftHours.set(cell, leftHour);
        }
        // ADR-068 decision 5 and amendment A (the script record): the gate (the
        // platform's hosted set, the activation lift)
        // opens once the cell's script records are applied, ScriptStateService's
        // pass on the next update, so this seat's scripts start from the
        // record and its graphs from the record's view before an event or an
        // activation of the cell reaches them; with no record held, the switch
        // scriptRecord off or an older platform, the pass opens it on the next
        // update, as tellPlatform and liftCellActivation did here. The cell's
        // ref state words wait for the same gate (rung 4, RefStateService)
        this.controller.lookupListener(RefStateService).holdForGrant(cell);
        this.controller.lookupListener(ScriptStateService).beforeHosting(cell, () => this.openGate(cell, epoch));
        this.persist();
        logTrace(this, `hosting cell ${cell.toString(16)} at epoch ${epoch}`);
        // the roster that raced this grant was
        // dropped as nobody's and the next came seconds later; the server now
        // replays what it held, and this seat reports at
        // its next poll instead of waiting out sightingsMs
        this.lastSightings = 0;
        // the cell's puppets go live (PuppetService)
        this.controller.emitter.emit("cellHostChanged", { cell, hosted: true });
        // the cell's grid square, for the references that
        // stand in it by position (hostsRef), read before LockService's
        // re-check at the grant asks (gridAskDue: again at a later grant, so
        // a square the platform's map dropped is read again)
        if (typeof this.sp.pollCellGrids === "function" && this.gridAskDue(cell, Date.now())) {
            this.sp.pollCellGrids([cell]);
        }
    }

    private onHostRelease(e: ConnectionMessage<HostReleaseMessage>) {
        const { cell, epoch } = e.message;
        const held = this.hosted.get(cell);
        if (held === undefined || held !== epoch) {
            logTrace(this, `release for cell ${cell.toString(16)} at epoch ${epoch} ignored: ${held === undefined ? "not hosted here" : `epoch ${held} held`}`);
            return;
        }
        this.hosted.delete(cell);
        // a grant released before its gate opened hands its hour to nobody
        this.leftHours.delete(cell);
        this.tellPlatform(cell, false);
        this.liftCellActivation(cell, false);
        // the cell's known references read once more under the released
        // epoch, the server's release read while the cell is unhosted
        // (ScriptStateService, rung 3)
        this.controller.lookupListener(ScriptStateService).onRelease(cell, epoch);
        if (epoch > (this.lastEpoch.get(cell) ?? 0)) {
            this.lastEpoch.set(cell, epoch);
        }
        this.persist();
        logTrace(this, `released cell ${cell.toString(16)} (epoch ${epoch})`);
        // the cell's actors become puppets (PuppetService)
        this.controller.emitter.emit("cellHostChanged", { cell, hosted: false });
    }

    // The player's own actor is created: a fresh table on the server's side
    // of this connection (a login, a reconnect, a restart), so the epochs
    // clear and the loaded set is reported anew, in its own order
    private onCreateActor(e: ConnectionMessage<CreateActorMessage>) {
        if (!e.message.isMe) {
            return;
        }
        for (const cell of Array.from(this.hosted.keys())) {
            this.controller.emitter.emit("cellHostChanged", { cell, hosted: false });
            this.tellPlatform(cell, false);
            this.liftCellActivation(cell, false);
        }
        this.hosted.clear();
        this.lastEpoch.clear();
        this.persist();
        this.lastRefresh = Date.now();
        for (const id of Array.from(this.loaded)) {
            this.report(id, true);
        }
    }

    private onActorAttach(e: CellAttachDetachEvent) {
        if (!e.refr) {
            return;
        }
        const id = e.refr.getFormID();
        if (id === 0x14 || id >= 0xff000000 || !this.sp.Actor.from(e.refr)) {
            return;
        }
        this.attached.set(id, true);
    }

    private onActorDetach(e: CellAttachDetachEvent) {
        if (e.refr) {
            this.attached.delete(e.refr.getFormID());
        }
    }

    // The roster (ADR-045 as revised;
    // TES3MP's actor list): every sightingsMs, the game-file
    // actors in the engine's high-process list (getHighProcessActors, the
    // game thread's snapshot; the cellAttach events named temporary
    // references alone, never a named resident)
    // that the server holds no record of (no form model), with where the
    // engine has them. The server loads
    // the record on demand (a village's residents are placed in their
    // houses and walked outside by their schedules, so their placement is
    // not where they stand) and places it there, if this game hosts the
    // cell of that position; its CreateActor and word follow, and from
    // then on the actor is the host's to run and report. A sighting in a
    // cell another game hosts tells this game's own copy to move to the
    // record (PartOne::OnActorSighting), so a game that hosts nothing sends
    // it too: its engine places the actors around its player by their own
    // schedules, and a resident whose record another seat's engine walked
    // through a city's gate would stand outside here, wordless and frozen.
    // Only while unknown actors remain.
    private reportSightings(now: number) {
        if (!this.enabled || now - this.lastSightings < HostService.sightingsMs) {
            return;
        }
        this.lastSightings = now;
        const world = this.controller.lookupListener(RemoteServer).getWorldModel();
        const known = new Set<number>();
        for (const form of world.forms) {
            if (form && form.refrId !== undefined && form.refrId < 0xff000000) {
                known.add(form.refrId);
            }
        }
        const sightings: ActorSightingsMessage["sightings"] = [];
        const gone: number[] = [];
        let unknown = 0;
        const high = this.sp.getHighProcessActors();
        high.forEach((id) => {
            if (id === 0x14 || id >= 0xff000000 || known.has(id)) {
                return;
            }
            unknown += 1;
            if (sightings.length >= HostService.sightingsMax) {
                return;
            }
            // the reference is looked up afresh: an event's wrapper is not
            // kept across ticks
            const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(id));
            if (!refr) {
                gone.push(id);
                return;
            }
            const sighting = this.sightingOf(refr);
            if (sighting) {
                sightings.push(sighting);
            }
        });
        for (const id of gone) {
            this.attached.delete(id);
        }
        if (sightings.length === 0) {
            return;
        }
        logTrace(this, `roster: ${sightings.length} sighting(s) sent, ${unknown} unknown of ${high.length} high-process, ${this.hosted.size} cell(s) hosted; first ${sightings[0].refrId.toString(16)} in ${sightings[0].worldOrCell.toString(16)}`);
        this.controller.emitter.emit("sendMessage", {
            message: { t: MsgType.ActorSightings, sightings },
            reliability: "reliable",
        });
    }

    // One sighting of a copy the server gave a word on, sent alone when the
    // view's gate finds this engine holding it in another world space or
    // cell than its record (formView's gate, at its own cadence): the
    // server's sighting rules (PartOne::OnActorSighting) decide, as for the
    // roster's, whether the copy goes to a record another game runs, the
    // record comes to the engine's spot in a cell this game hosts, or the
    // sighting waits for that cell's grant. False when nothing was sent
    sightCopy(refr: ObjectReference): boolean {
        const sighting = this.enabled ? this.sightingOf(refr) : undefined;
        if (!sighting) {
            return false;
        }
        this.controller.emitter.emit("sendMessage", {
            message: { t: MsgType.ActorSightings, sightings: [sighting] },
            reliability: "reliable",
        });
        return true;
    }

    // where this engine has `refr`, as a sighting names it: its world space,
    // else its interior cell. None for a reference the engine holds disabled,
    // which stands nowhere (the server would refuse an initially disabled
    // placement anyway, WorldState::AttachEspmRecord; a runtime disable is
    // this game's), or one in neither
    private sightingOf(refr: ObjectReference): ActorSighting | undefined {
        if (refr.isDisabled()) {
            return undefined;
        }
        const worldSpace = refr.getWorldSpace();
        const worldOrCell = worldSpace ? worldSpace.getFormID() : (refr.getParentCell()?.getFormID() ?? 0);
        if (!worldOrCell) {
            return undefined;
        }
        return {
            refrId: refr.getFormID(),
            worldOrCell,
            pos: [refr.getPositionX(), refr.getPositionY(), refr.getPositionZ()],
            rot: [refr.getAngleX(), refr.getAngleY(), refr.getAngleZ()],
        };
    }

    private report(cell: number, loaded: boolean) {
        if (!this.enabled) {
            return;
        }
        if (cell === 0) {
            logError(this, "a cell of 0 is nothing to report");
            return;
        }
        this.controller.emitter.emit("sendMessage", {
            message: { t: MsgType.CellLoaded, cell, loaded },
            reliability: "reliable",
        });
        // the grace read: an unload report of a cell
        // this seat hosts starts the cell's grace on the server, and the grant
        // stands through it, so the cell's script records are read now at this
        // seat's own epoch, ahead of the release (ScriptStateService.onUnloaded)
        if (!loaded && this.hosted.has(cell)) {
            this.controller.lookupListener(ScriptStateService).onUnloaded(cell);
        }
    }

    private static readonly pollMs = 1000;
    // The state a plugin reload must not lose, as plain arrays in the
    // platform's storage (ADR-041's survivor): a hot-reloaded client (lab
    // client-hot, ADR-054) keeps its connection, so no grant, release or
    // load event comes again. Without it a reloaded host held no cell: the
    // roster stopped (hosted.size 0), isHostedHere said no, a release for
    // a cell it hosts was ignored, and the native hosted mirror
    // (setHosted) could not be cleared. Written at every grant, release
    // and reset and once a second from the poll; read once at construction.
    private persist() {
        this.sp.storage[HOST_STORAGE_KEY] = {
            hosted: Array.from(this.hosted.entries()),
            lastEpoch: Array.from(this.lastEpoch.entries()),
            loaded: Array.from(this.loaded),
            detached: Array.from(this.detached.entries()),
            hostedActors: Array.from(this.hostedActors),
            attached: Array.from(this.attached.keys()),
        };
    }

    private restore() {
        const raw: unknown = this.sp.storage[HOST_STORAGE_KEY];
        if (!raw || typeof raw !== "object") {
            return;
        }
        const stored = raw as Partial<Record<"hosted" | "lastEpoch" | "loaded" | "detached" | "hostedActors" | "attached", unknown>>;
        const pairs = (v: unknown): Array<[number, number]> => Array.isArray(v)
            ? v.filter((x): x is [number, number] => Array.isArray(x) && x.length === 2 && typeof x[0] === "number" && typeof x[1] === "number")
            : [];
        const ids = (v: unknown): number[] => Array.isArray(v) ? v.filter((x): x is number => typeof x === "number") : [];
        for (const [cell, epoch] of pairs(stored.hosted)) {
            this.hosted.set(cell, epoch);
            this.tellPlatform(cell, true);
            this.noteOwnerFlip();
        }
        for (const [cell, epoch] of pairs(stored.lastEpoch)) {
            this.lastEpoch.set(cell, epoch);
        }
        for (const id of ids(stored.loaded)) {
            this.loaded.add(id);
        }
        for (const [cell, at] of pairs(stored.detached)) {
            this.detached.set(cell, at);
        }
        for (const id of ids(stored.hostedActors)) {
            this.hostedActors.add(id);
        }
        for (const id of ids(stored.attached)) {
            this.attached.set(id, true);
        }
        if (this.hosted.size > 0 || this.loaded.size > 0) {
            logTrace(this, `resumed after a reload: ${this.hosted.size} hosted cell(s), ${this.loaded.size} loaded, ${this.hostedActors.size} streamed actor(s)`);
        }
    }

    private static readonly refreshMs = 30_000;
    // how many detached cells are watched for a silent re-attach: the engine's
    // exterior cell buffer is count-bound (uExterior Cell Buffer, 36 by
    // default; the eviction order assumed), so the newest cells are the
    // ones that can come back without an event; 64 covers an ini above the
    // default. The time window is a backstop for a cell the buffer must have
    // dropped long ago
    private static readonly reattachMaxCells = 64;
    private static readonly reattachWindowMs = 60 * 60_000;
    private static readonly sightingsMs = 2000;
    private static readonly sightingsMax = 64;
    private readonly enabled: boolean;
    private readonly loaded = new Set<number>();
    // the cells that left the loaded set, by the poll's time of the detach
    private readonly detached = new Map<number, number>();
    private readonly hosted = new Map<number, number>();
    // the hour a cell's last host left it, by cell, from its grant until the
    // grant's gate opens
    private readonly leftHours = new Map<number, number>();
    // an older platform without resetCellIfDue
    private resetExportMissing = false;
    // the actors whose actions stream from here (npc-stream), by local id
    private readonly hostedActors = new Set<number>();
    private readonly streamEnabled: boolean;
    private readonly lastEpoch = new Map<number, number>();
    private lastPoll = 0;
    private lastRefresh = 0;
    private lastSightings = 0;
    private readonly attached = new Map<number, true>();
    // the held entries' count (ownerFlips)
    private ownerFlipCount = 0;
}

// One reference's place as several of HostService's questions read it in one
// pass (keepsReporting asks hostsRef's, cellAttachedFor's and the first
// square's): each engine read is made once, and only when a question needs
// it, so a reference in a hosted cell still costs its cell alone. Each read is
// a call through the platform to the game's thread, and the report list asks
// these of every actor this game's word names, each frame.
class PlaceRead {
    private cellRead: Cell | null | undefined = undefined;
    private cellIdRead: number | undefined = undefined;
    private interiorRead: boolean | undefined = undefined;
    private worldIdRead: number | null | undefined = undefined;
    private xRead: number | undefined = undefined;
    private yRead: number | undefined = undefined;

    constructor(private readonly ref: ObjectReference) {}

    // its parent cell, null for none
    cell(): Cell | null {
        if (this.cellRead === undefined) {
            this.cellRead = this.ref.getParentCell() ?? null;
        }
        return this.cellRead;
    }

    // the parent cell's form id, asked only of a reference with one
    cellId(): number {
        if (this.cellIdRead === undefined) {
            this.cellIdRead = this.cell()!.getFormID();
        }
        return this.cellIdRead;
    }

    // whether its parent cell is an interior, false with none
    interior(): boolean {
        if (this.interiorRead === undefined) {
            const cell = this.cell();
            this.interiorRead = !!cell && cell.isInterior();
        }
        return this.interiorRead;
    }

    // its worldspace's form id, null for none
    worldId(): number | null {
        if (this.worldIdRead === undefined) {
            const world = this.ref.getWorldSpace();
            this.worldIdRead = world ? world.getFormID() : null;
        }
        return this.worldIdRead;
    }

    x(): number {
        if (this.xRead === undefined) {
            this.xRead = this.ref.getPositionX();
        }
        return this.xRead;
    }

    y(): number {
        if (this.yRead === undefined) {
            this.yRead = this.ref.getPositionY();
        }
        return this.yRead;
    }
}
