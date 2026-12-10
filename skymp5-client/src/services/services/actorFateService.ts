import { logLab, logTrace } from "../../logging";
import { ActorFateMessage, flatInvRows } from "../messages/actorFateMessage";
import { lateFateRoute } from "../../sync/fateRoute";
import { ConnectionMessage } from "../events/connectionMessage";
import { ClientListener, CombinedController, Sp } from "./clientListener";

// ADR-046 decision 1, ADR-049: the server's
// roll is the one roll. ActorFate names, for every game-file actor in the
// squares this game is about to attach, the NPC_ the server's leveled roll
// chose and the worn list its outfit roll chose; the fates go into the fork's
// Skyrim Platform table (setActorFate), where two native detours make the
// engine roll them: the leveled roll wrapper under the resolver (the
// reference's load and the attach-time re-roll alike) and the outfit
// resolver under every inventory init. A fate
// for a reference the engine already holds (a login's neighbours, loaded by
// the save before the connect; an interior's actors, loaded at the door
// before the fate arrives; a respawn's new fate) takes the late path: the
// engine's own re-roll (rerollActor) when the engine cloned a leveled pick
// (its base is a runtime form), else the redress (redressActor: the outfit
// stripped, the server's list added tagged, worn again); one pop, accepted
// by ADR-049. The switch npcFate (settings skymp5-client.npcFate) arms the
// detours; on unless the file says false since ADR-046 decision 1 held at
// T3 (both seats show
// the server's species, each pinned at the roll); off, the fates are kept
// and the detours pass every roll through (the bisect switch).
// A placed leveled item's fate (ADR-049: a reference that is no actor, the
// item the server rolled for its leveled item list) rides the same table: the
// leveled detour pins the engine's roll of the item at its load, and the late
// path sets the reference's base to the item (applyLeveledItemFate) as soon
// as the engine holds it, with no wait for its 3D.
export class ActorFateService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        // the late fate's wait for a load: the attach of
        // the reference's cell and a slow poll
        this.controller.on("cellAttach", (e) => this.onCellAttach(e));
        this.controller.on("update", () => this.onUpdate());
        // the engine's load's end: the actors it left bare wear their own outfits
        this.controller.on("loadGame", () => this.onLoadGame());
        const setting = this.sp.settings["skymp5-client"]["npcFate"];
        this.enabled = setting !== false;
        this.sp.setActorFateEnabled(this.enabled);
        logTrace(this, this.enabled
            ? "npcFate is on (the default): the engine rolls what the server rolled (the two detours armed)"
            : "npcFate is off by the settings file: fates are kept, the detours pass every roll through");
        this.controller.emitter.on("actorFateMessage", (e) => this.onActorFate(e));
    }

    // A game's load can leave an engine actor bare: its inventory first
    // initialized inside the load, its own default outfit held tagged and none
    // of it worn, since the load's biped pass ran the engine's outfit equipper
    // only for the actors whose inventories were built before it. A fate's
    // redress is its only other dresser, and an actor whose record this game
    // is not served (it stands in a cell another game hosts) gets no fate. So
    // at each load's end the platform wears every such actor's own outfit
    // through the engine's AddWornOutfit (wearOwnOutfits). The outfit is the
    // actor's own, so the npcFate switch does not gate it
    private onLoadGame() {
        if (typeof this.sp.wearOwnOutfits !== "function") {
            if (!this.wearOwnMissingSaid) {
                this.wearOwnMissingSaid = true;
                logLab("verb:npc-fate", "this platform has no wearOwnOutfits (an older dist): an actor a load leaves bare stays bare until a fate's redress");
            }
            return;
        }
        const queued = this.sp.wearOwnOutfits();
        logLab("verb:npc-fate", `the load's end: the own outfit's wear of each actor the load left bare ${queued ? "queued" : "refused"}`);
    }

    private wearOwnMissingSaid = false;

    private onActorFate(event: ConnectionMessage<ActorFateMessage>) {
        // the table write is the handler's own work and stays here: Fates is a
        // mutex-guarded table the detours read on the engine's threads, and the
        // fate has to sit in it before the attach it runs ahead of (a loading
        // screen attaches the cell before the next update tick fires)
        const late: number[] = [];
        for (const fate of event.message.fates) {
            if (fate.refrId >= 0xff000000) {
                // ADR-050 decision 3: a server-made NPC's
                // fate, sent ahead of its create word; kept by its remote id
                // until the view arms it for the copy's spawn (armActorFate),
                // where the detours bind it to the copy's own id. No native
                // table entry under the remote id and no late path: the copy
                // is this game's to place
                this.copyFates.set(fate.refrId, { baseId: fate.baseId, worn: fate.worn.slice(), inv: flatInvRows(fate.inv) });
                continue;
            }
            const inv = flatInvRows(fate.inv);
            this.sp.setActorFate(fate.refrId, fate.baseId, fate.worn, inv);
            const key = `${fate.baseId}:${fate.worn.join(",")}:${inv.join(",")}`;
            const before = this.applied.get(fate.refrId);
            this.applied.set(fate.refrId, key);
            if (this.enabled && before !== key) {
                late.push(fate.refrId);
            }
        }
        if (late.length === 0) {
            return;
        }
        // the late path asks the engine (Game.getFormEx, Actor.from, the base),
        // so it runs inside the update tick, never in the message handler's
        // context: a native there broke every teleport;
        // the two exports queue their own game-thread tasks
        this.controller.once("update", () => {
            for (const refrId of late) {
                this.lateFate(refrId);
            }
        });
    }

    // c1 crashed in the redress of
    // Sven right after the host set emptied, EXCEPTION_ACCESS_VIOLATION at
    // SkyrimSE.exe+070DB20 on a null read, the platform's last lines two
    // redresses "3D loaded false" and "rerollActor(13491): not a leveled
    // clone, redress instead". The assumed cause: the redress's AddWornOutfit on an
    // actor with no 3D reads the model it has not got. So the late fate
    // runs on a LOADED actor alone: an unloaded one waits in `pending` and
    // is dressed at its load (the cellAttach of its reference, and a poll
    // every PENDING_POLL_MS for a load no attach names), since a
    // reloading engine renders at load. A reference the engine no longer
    // has is forgotten.
    private lateFate(refrId: number) {
        // the engine has the reference already (the save around the player
        // at a login, a cell attached ahead of the fate, a respawn's new
        // roll): its own re-roll goes through the detour
        const refr = this.sp.Game.getFormEx(refrId);
        const actor = refr ? this.sp.Actor.from(refr) : null;
        const route = lateFateRoute({ inEngine: !!refr, isActor: !!actor });
        if (route === "item") {
            // a placed leveled item: its base set on the game thread, nothing
            // when the detour pinned it at its load already
            this.pending.delete(refrId);
            const queued = this.sp.applyLeveledItemFate(refrId);
            logLab("verb:npc-fate", `late fate for placed leveled item ${refrId.toString(16)}: its base set ${queued ? "queued" : "refused"}`);
            return;
        }
        if (route === "wait" || !actor) {
            // (an early path's copy held items no detoured call passed, two
            // HuntingBows): a fate
            // for a reference the engine does not hold yet (an interior's actors
            // before the cell attaches) waits in `pending` for its load like a late
            // one, so every loaded copy passes rerollActor once (the record's dress
            // and inventory, idempotent over the detours' own work); one path for
            // early and late. Forgotten after PENDING_MAX_MS, as before
            if (!this.pending.has(refrId)) {
                this.pending.set(refrId, Date.now());
                logLab("verb:npc-fate", `late fate for ${refrId.toString(16)}: not in the engine yet, the redress waits for its load`);
            }
            return;
        }
        if (!actor.is3DLoaded()) {
            if (!this.pending.has(refrId)) {
                this.pending.set(refrId, Date.now());
                logLab("verb:npc-fate", `late fate for ${refrId.toString(16)}: its 3D is not loaded, the redress waits for the load`);
            }
            return;
        }
        this.pending.delete(refrId);
        // the export decides on the main thread by the engine's own mark
        // (ExtraLeveledCreature): a clone is re-rolled through the detours, a
        // plain base is redressed. The Papyrus getBaseObject read before
        // answered a clone's placed base, so no re-roll ever ran
        const queued = this.sp.rerollActor(refrId);
        logLab("verb:npc-fate", `late fate for ${refrId.toString(16)}: engine re-roll or redress ${queued ? "queued" : "refused"}`);
    }

    private onCellAttach(e: { refr?: { getFormID(): number } | null }) {
        if (!e.refr) {
            return;
        }
        const id = e.refr.getFormID();
        if (this.pending.has(id)) {
            this.lateFate(id);
        }
    }

    private onUpdate() {
        if (this.pending.size === 0) {
            return;
        }
        const now = Date.now();
        if (now - this.lastPendingPoll < ActorFateService.PENDING_POLL_MS) {
            return;
        }
        this.lastPendingPoll = now;
        for (const [refrId, since] of Array.from(this.pending.entries())) {
            if (now - since > ActorFateService.PENDING_MAX_MS) {
                this.pending.delete(refrId);
                logTrace(this, `late fate for ${refrId.toString(16)}: no load within ${ActorFateService.PENDING_MAX_MS / 1000} s, forgotten (the next fate asks again)`);
                continue;
            }
            this.lateFate(refrId);
        }
    }

    // the fates waiting for their actor's 3D, with the time they began to wait
    private readonly pending = new Map<number, number>();
    private lastPendingPoll = 0;
    private static readonly PENDING_POLL_MS = 1000;
    private static readonly PENDING_MAX_MS = 120_000;

    // The server's fate for a server-made NPC by its remote id (ADR-050
    // decision 3), read by the view at the copy's spawn.
    fateForCopy(remoteId: number): { baseId: number; worn: number[]; inv: number[] } | undefined {
        return this.copyFates.get(remoteId);
    }

    // the last fate applied per reference (base and worn), so a repeated fate
    // for the same roll re-rolls nothing
    private applied = new Map<number, string>();
    private copyFates = new Map<number, { baseId: number; worn: number[]; inv: number[] }>();
    private enabled: boolean;
}
