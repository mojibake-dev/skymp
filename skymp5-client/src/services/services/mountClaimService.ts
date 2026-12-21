import { Actor, Game } from "skyrimPlatform";
import { ObjectReferenceEx } from "../../extensions/objectReferenceEx";
import { localIdToRemoteId } from "../../view/worldViewMisc";
import { logLab } from "../../logging";
import { setRidden } from "../../sync/mountPose";
import { ClientListener, CombinedController, Sp } from "./clientListener";
import { CLAIM_MOUNT, claimMessage, claimOutbox } from "./claimRules";

const TAG = "verb:npc-mount";
// the movement cadence: a flip of the engine's mount flag is read within one
const POLL_MS = 130;
// a claim the server has not answered with its word is asked again
const REASK_MS = 2000;
// the horse is the nearest body under the rider at the flip, within these
const HORSE_REACH_XY = 250;
const HORSE_REACH_Z = 350;
// a player's base record (the figures of other players, this seat's clone)
const PLAYER_BASE = 0x7;

const hex = (n: number) => n.toString(16);

// A mount (ADR-073 decision 6; ActorClaim purpose 5). This game's engine
// mounted the player on a horse: the flip of its mount flag is the report,
// the claim names the horse to the server, which writes the rider as the
// horse's owner for the ride and tells every game that hears the horse who
// rides it (mountPose seats the rider's figure on each game's copy). The
// rider's own game holds the pair in its table too, so no figure is placed
// inside the horse it rides. The dismount's flip releases the horse. The
// platform has no GetMount, so the horse is read as the nearest body under
// the rider at the flip, a player's figure excluded.
export class MountClaimService extends ClientListener {
    private horse = 0;
    private claimed = false;
    private acked = false;
    private lastAsk = 0;
    private lastPoll = 0;

    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        this.controller.on("update", () => this.onUpdate());
        this.controller.emitter.on("connectionAccepted", () => this.onConnectionAccepted());
    }

    // the server's word on `horseId` names this player its rider
    ack(horseId: number): void {
        if (horseId === this.horse) {
            this.acked = true;
        }
    }

    private onUpdate(): void {
        const now = Date.now();
        if (now - this.lastPoll < POLL_MS) {
            return;
        }
        this.lastPoll = now;
        const playerRef = Game.getPlayer();
        const player = playerRef ? Actor.from(playerRef) : null;
        if (!player) {
            return;
        }
        if (player.isOnMount()) {
            if (this.horse === 0) {
                const horse = this.horseUnder(player);
                if (horse === 0) {
                    return;
                }
                this.horse = horse;
                setRidden(horse, 0x14);
                this.claimed = false;
                this.acked = false;
                logLab(TAG, `mounted ${hex(horse)}: this game holds the pair`);
            }
            if (!this.claimed || (!this.acked && now - this.lastAsk > REASK_MS)) {
                const remoteId = localIdToRemoteId(this.horse);
                if (remoteId !== 0) {
                    this.claimed = true;
                    this.lastAsk = now;
                    claimOutbox.push(claimMessage(remoteId, true, { purpose: CLAIM_MOUNT }), `mount ${hex(remoteId)}`);
                }
            }
            return;
        }
        if (this.horse !== 0) {
            const horse = this.horse;
            this.horse = 0;
            setRidden(horse, 0);
            logLab(TAG, `dismounted ${hex(horse)}: the pair is free`);
            if (this.claimed) {
                const remoteId = localIdToRemoteId(horse);
                this.claimed = false;
                this.acked = false;
                if (remoteId !== 0) {
                    claimOutbox.push(claimMessage(remoteId, false, { purpose: CLAIM_MOUNT }), `dismount ${hex(remoteId)}`);
                }
            }
        }
    }

    // the nearest body under the rider, a player's figure excluded
    private horseUnder(player: Actor): number {
        const at = ObjectReferenceEx.getPos(player);
        let best = 0;
        let bestD = HORSE_REACH_XY;
        for (const id of this.sp.getHighProcessActors()) {
            const actor = Actor.from(Game.getFormEx(id));
            if (!actor) {
                continue;
            }
            const base = actor.getBaseObject();
            if (base && base.getFormID() === PLAYER_BASE) {
                continue;
            }
            const p = ObjectReferenceEx.getPos(actor);
            if (Math.abs(p[2] - at[2]) > HORSE_REACH_Z) {
                continue;
            }
            const d = Math.hypot(p[0] - at[0], p[1] - at[1]);
            if (d < bestD) {
                bestD = d;
                best = id;
            }
        }
        return best;
    }

    // a new connection: the server ended the ride at the departure, and
    // an engine that still sits its player on the horse claims it again at
    // the next poll
    private onConnectionAccepted(): void {
        if (this.horse !== 0) {
            setRidden(this.horse, 0);
        }
        this.horse = 0;
        this.claimed = false;
        this.acked = false;
    }
}
