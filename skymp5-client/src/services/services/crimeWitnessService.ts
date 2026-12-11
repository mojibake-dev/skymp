import { Actor, Game, Ui } from "skyrimPlatform";
import { logLab } from "../../logging";
import { localIdToRemoteId } from "../../view/worldViewMisc";
import { ClientListener, CombinedController, Sp } from "./clientListener";
import { CLAIM_CRIME, claimMessage, claimOutbox } from "./claimRules";
import { CrimeWitnessClaims } from "../../sync/crimeWitness";

const TAG = "verb:guest-witness";
// the scan's pace: the platform scans on the game thread and answers the
// last scan at the next call, so a witness is claimed within two polls
const POLL_MS = 250;

const hex = (n: number) => n.toString(16);

// A crime's witnesses (ADR-063; ActorClaim purpose 4). The engine's alarm on
// this game hands this
// player's crime to every high-process actor it asks, and each reacts only on
// the game whose engine runs it, so a copy here that saw the crime would
// never react. At each poll the platform answers the copies to claim
// (takeCrimeWitnesses, CrimeClaim.h): each one this game's alarm handed this
// player's crime to (claimed at the alarm, the interrupt package it put there
// held until the promote), or a guard whose arrest-on-sight test of this
// wanted player answers yes and whose host last relayed seeing this player;
// each is claimed once through the claims' outbox, the server grants it, and
// the word promotes it here, where its engine runs the package the alarm put
// on it against this player (a copy running an interrupt package is not
// placed at its promote, hostPuppet.ts): the owner's warning, a guard's
// approach and the crime's dialogue. A witness is released when it holds no
// crime, runs no warning or alarm package, fights nothing and is in no
// dialogue with this player for 10 s (CrimeWitnessClaims.quietMs). A new connection forgets the claims (the
// server ended them at the departure).
export class CrimeWitnessService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        this.controller.on("update", () => this.onUpdate());
        this.controller.emitter.on("connectionAccepted", () => this.onConnectionAccepted());
    }

    private onUpdate() {
        const now = Date.now();
        if (now - this.lastPoll < POLL_MS) {
            return;
        }
        this.lastPoll = now;
        const api = this.sp as unknown as Record<string, unknown>;
        const take = api["takeCrimeWitnesses"];
        if (typeof take !== "function") {
            return;
        }
        // the copies in high process, and every held witness at any process
        // level: one walking after this player out of its loaded cells leaves
        // high process here, and is read still
        const held = this.claims.held();
        const candidates = [...this.sp.getHighProcessActors().filter((id) => this.sp.isPuppet(id) && !held.includes(id)), ...held];
        const scan = (take as (ids: number[]) => { claim: number[]; holding: number[] })(candidates);
        for (const localId of this.claims.claim(scan.claim, now)) {
            const remoteId = localIdToRemoteId(localId);
            if (!remoteId) {
                continue;
            }
            claimOutbox.push(claimMessage(remoteId, true, { purpose: CLAIM_CRIME }), `crime witness ${hex(remoteId)} (local ${hex(localId)}) claimed: this game's alarm handed it this player's crime`);
        }
        const holding = new Set(scan.holding);
        for (const localId of this.claims.release(now, (id) => holding.has(id) || this.fightsOrTalks(id))) {
            const remoteId = localIdToRemoteId(localId);
            if (!remoteId) {
                continue;
            }
            claimOutbox.push(claimMessage(remoteId, false, { purpose: CLAIM_CRIME }), `crime witness ${hex(remoteId)} (local ${hex(localId)}) released: its reaction is over (no crime held, no fight, no dialogue with this player for ${CrimeWitnessClaims.quietMs / 1000} s)`);
        }
        for (const { message, line } of claimOutbox.drain(now)) {
            this.controller.emitter.emit("sendMessageWithRefrId", { message, reliability: "reliable" });
            logLab(TAG, line);
        }
    }

    // a claimed witness still reacting: in combat, or this player's
    // Dialogue Menu open with it as the crosshair's actor
    private fightsOrTalks(localId: number): boolean {
        const actor = Actor.from(Game.getFormEx(localId));
        if (!actor) {
            return false;
        }
        if (actor.isInCombat()) {
            return true;
        }
        if (!Ui.isMenuOpen("Dialogue Menu")) {
            return false;
        }
        const ref = Game.getCurrentCrosshairRef();
        return !!ref && ref.getFormID() === localId;
    }

    // a new connection: the server holds none of this seat's claims
    private onConnectionAccepted(): void {
        this.claims = new CrimeWitnessClaims();
    }

    private claims = new CrimeWitnessClaims();
    private lastPoll = 0;
}
