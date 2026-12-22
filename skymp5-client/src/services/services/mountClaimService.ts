import { Actor, Game } from "skyrimPlatform";
import { localIdToRemoteId } from "../../view/worldViewMisc";
import { logLab } from "../../logging";
import {
  askMount,
  endMountAsk,
  figureMountAction,
  isPoseable,
  MOUNT_TRIES,
  riderOf,
  riddenHorses,
  setRidden,
  wantsHorse,
} from "../../sync/mountPose";
import { ClientListener, CombinedController, Sp } from "./clientListener";
import { CLAIM_MOUNT, claimMessage, claimOutbox } from "./claimRules";
import { figureStops } from "../../sync/figureStop";

const TAG = "verb:npc-mount";
// the movement cadence: a flip of the engine's mount flag is read within two
const POLL_MS = 130;
// a claim the server has not answered with its word is asked again
const REASK_MS = 2000;
// this seat's own player, as the engine ids it
const LOCAL_PLAYER = 0x14;
const hex = (n: number) => n.toString(16);

// A mount (ADR-073 decision 6; ActorClaim purpose 5).
//
// This seat's player: the flip of its mount flag is the report, the horse is
// read from the engine (the platform's mountOf, Actor::GetMount), and the
// claim names it to the server, which writes the rider as the horse's owner
// for the ride and tells every game that hears the horse who rides it; the
// seat asks again until that word names it, and releases the horse at the
// dismount's flip.
//
// Another player's ride, in a game that does not simulate the horse: the
// word names the rider's figure, and this game mounts that figure on its
// copy of the horse through the engine's own mount (the platform's
// mountActor), which poses and carries it; when the word says nobody rides
// it, the figure dismounts. A figure the engine mounted takes no record
// (sync/movementApply).
export class MountClaimService extends ClientListener {
    private horse = 0;
    private claimed = false;
    private acked = false;
    private lastAsk = 0;
    private lastPoll = 0;
    private asked = false;
    private readonly posed = new Set<number>();
    private readonly tries = new Map<string, number>();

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
        this.poseFigures();
        const api = this.sp as unknown as Record<string, unknown>;
        const askMountOf = api["askMountOf"];
        const mountOf = api["mountOf"];
        if (typeof askMountOf !== "function" || typeof mountOf !== "function") {
            return;
        }
        const playerRef = Game.getPlayer();
        const player = playerRef ? Actor.from(playerRef) : null;
        if (!player) {
            return;
        }
        if (player.isOnMount()) {
            if (this.horse === 0) {
                // the engine's own answer to which horse, read on the game
                // thread: asked at one poll, read at the next
                if (this.asked) {
                    this.asked = false;
                    const horse = (mountOf as (id: number) => number | null)(LOCAL_PLAYER);
                    if (typeof horse === "number" && horse > 0 && horse !== LOCAL_PLAYER) {
                        this.horse = horse;
                        setRidden(horse, LOCAL_PLAYER);
                        this.claimed = false;
                        this.acked = false;
                        logLab(TAG, `mounted ${hex(horse)}: this game holds the pair`);
                    }
                } else {
                    this.asked = true;
                    (askMountOf as (id: number) => void)(LOCAL_PLAYER);
                }
                return;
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
        this.asked = false;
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

    // the figures the word has riding a horse in this game: mounted on this
    // game's copy by the engine, or taken off when the word ends the ride
    private poseFigures(): void {
        const api = this.sp as unknown as Record<string, unknown>;
        const mountActor = api["mountActor"];
        if (typeof mountActor !== "function") {
            return;
        }
        const riders = new Set<number>(this.posed);
        for (const horse of riddenHorses()) {
            const rider = riderOf(horse);
            if (rider !== undefined && isPoseable(rider)) {
                riders.add(rider);
            }
        }
        riders.forEach((rider) => {
            const wants = wantsHorse(rider);
            const figure = Actor.from(Game.getFormEx(rider));
            if (!figure) {
                return;
            }
            const mountedHere = figure.isOnMount();
            if (wants === 0 && !mountedHere) {
                this.posed.delete(rider);
                return;
            }
            const key = `${hex(rider)}:${hex(wants)}`;
            const tries = this.tries.get(key) || 0;
            const action = figureMountAction(wants, mountedHere, tries);
            if (action === "none") {
              // ADR-073 decision 6: the engine was asked the mount's limit
              // of times and never took the figure: the hold that kept this
              // client's moves off the figure ends, and the record moves it
              // again (sync/mountPose.ts)
              if (wants !== 0 && !mountedHere && tries >= MOUNT_TRIES && endMountAsk(rider)) {
                logLab(TAG, `figure ${hex(rider)}: the engine did not mount it on ${hex(wants)} in ${tries} asks; the record moves it again`);
              }
              return;
            }
            this.tries.set(key, tries + 1);
            if (action === "mount") {
              this.posed.add(rider);
              // the hold from this ask: no move of this client's touches
              // the figure while the word names it the rider, and a stop's
              // hold on the figure (sync/figureStop.ts) ends first: the
              // engine's mount moves it
              askMount(rider, wants);
              figureStops.release(rider, (hold) => figure.setDontMove(hold));
              (mountActor as (riderId: number, horseId: number) => void)(rider, wants);
              logLab(TAG, `the engine is asked to mount figure ${hex(rider)} on ${hex(wants)} (ask ${tries + 1})`);
              return;
            }
            figure.dismount();
            logLab(TAG, `figure ${hex(rider)} is asked off its horse: nobody rides it now (ask ${tries + 1})`);
        });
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
        this.asked = false;
        this.posed.clear();
        this.tries.clear();
    }
}
