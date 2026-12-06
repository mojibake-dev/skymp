import { Actor, DxScanCode, Game, MenuCloseEvent, Ui, ButtonEvent } from "skyrimPlatform";
import { logLab, logTrace } from "../../logging";
import { MsgType } from "../../messages";
import { ActorClaimMessage } from "../messages/actorClaimMessage";
import { MessageWithRefrId } from "../events/sendMessageWithRefrIdEvent";
import { localIdToRemoteId, remoteIdToLocalId } from "../../view/worldViewMisc";
import { ClientListener, CombinedController, Sp } from "./clientListener";
import { HostService } from "./hostService";
import { VoiceService } from "./voiceService";
import { PuppetService } from "./puppetService";
import { missLine } from "../../sync/talkMiss";
import { servedHere } from "./claimRules";
import { ForceGreetApproaches } from "../../sync/forceGreet";
import { HostedActorStateMessage } from "../messages/hostedActorStateMessage";
import { ConnectionMessage } from "../events/connectionMessage";
import { RemoteServer } from "./remoteServer";

// ADR-052: a guest opens dialogue with an NPC
// another game simulates. The Activate key on a puppet NPC under the
// crosshair sends ActorClaim (the engine's activate event never fires for a
// blocked activation, so the key is the trigger); when the server's word
// names this game (the reconciler promotes the actor: AI on, activation
// unblocked), one update later the player's own activation of its crosshair
// pick, while that pick is the claimed actor, runs through the fork's
// activatePickRef (PlayerCharacter::ActivatePickRef), which opens the
// dialogue as the player's E would; at the
// Dialogue Menu's close the claim is released and the cell's rule names the
// host again. A claim the word never answers is forgotten after 3 s (the
// server's refusal is its log line). The setting npcTalk switches it; the
// key is talkKey (DxScanCode, 18 by default, E).
// a guest's granted claim was never released (the
// claimed resident walked across a cell border, the server's follow rule
// ended the claim with no word, and the menu's close event never came), and
// every later E on another puppet returned silently behind the held claim.
// So the held claim is watched every update: the word ending it (the lease,
// a pass, a release) forgets it, the Dialogue Menu seen open and then closed
// releases it (the close event or not), a menu that never opens within ten
// seconds releases it, and E on another puppet releases it first; every
// decline of an E leaves a trace.
// A force-greet runs on the game that simulates the
// actor, for that game's player: the force-greet hook refuses it on any
// other game. A force-greet that starts on this game's engine claims the
// actor for this player (ActorClaim, purpose 3, with its running package);
// and when another game's actor runs a ForceGreet package, as its host
// reports, and this player walks within its reach (forceGreetReach), this
// game claims it, and after the grant the actor's own engine here walks up
// and opens the dialogue, with no activation.
export class TalkService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        const settings = this.sp.settings["skymp5-client"];
        this.enabled = settings["npcTalk"] !== false;
        const key = settings["talkKey"];
        this.key = typeof key === "number" ? key : 18;
        if (!this.enabled) {
            logTrace(this, "npcTalk is off in settings: no claim goes out, a guest's E on a puppet does nothing");
            return;
        }
        this.controller.on("buttonEvent", (e) => this.onButton(e));
        this.controller.on("menuClose", (e) => this.onMenuClose(e));
        this.controller.on("update", () => this.onUpdate());
        this.controller.emitter.on("hostedActorStateMessage", (e) => this.onHostedState(e));
    }

    private onButton(e: ButtonEvent) {
        if (e.code !== (this.key as DxScanCode) || !e.isPressed || e.heldDuration > 0) {
            return;
        }
        // an E typed into the open console (or any menu) is the menu's, not a
        // talk (four "nothing or no actor"
        // lines for "player.placeatme 12fe7", one per e typed)
        if (Ui.isMenuOpen("Console") || Ui.isMenuOpen("InventoryMenu") || Ui.isMenuOpen("ContainerMenu") || Ui.isMenuOpen("Dialogue Menu")) {
            return;
        }
        if (this.pending) {
            logTrace(this, `E: claim ${this.pending.remoteId.toString(16)} still pending, ignored`);
            return;
        }
        const refr = Game.getCurrentCrosshairRef();
        const actor = refr ? Actor.from(refr) : null;
        if (!actor) {
            // what the crosshair held, so a miss at an actor tells an empty
            // pick from one that found another reference (a seated actor's
            // furniture, a door, a static)
            const base = refr ? refr.getBaseObject() : null;
            logTrace(this, missLine(refr ? {
                formId: refr.getFormID(),
                formType: refr.getType(),
                baseId: base ? base.getFormID() : 0,
                baseType: base ? base.getType() : 0,
                distance: refr.getDistance(Game.getPlayer()),
            } : null));
            return;
        }
        const localId = actor.getFormID();
        if (localId === 0x14) {
            return;
        }
        if (this.claimed && this.claimed.localId === localId) {
            // E on the claimed actor: the engine's own activation, the dialogue
            return;
        }
        if (!this.controller.lookupListener(PuppetService).isPuppet(localId)) {
            // the host's own dialogue with an NPC it simulates is the
            // engine's, and until now nothing marked it on the server, so a
            // guest's E claimed the actor out from under the open menu. The host
            // sends the same claim at its E (the server grants a claim to the
            // actor's own simulator with no pass, and refuses others while it is
            // held) and releases it at the menu's close as a guest does; the
            // engine's own activation opens the dialogue, so nothing is
            // activated here (retries spent). A figure or an actor another seat
            // simulates stays the engine's own activation.
            const host = this.controller.lookupListener(HostService);
            const liveMine = host.isMineLocal(localId) && !actor.isDead();
            if (!liveMine) {
                logTrace(this, `E: ${localId.toString(16)} is no puppet here (live or a figure), the engine's own activation`);
                return;
            }
            const base = actor.getBaseObject();
            const baseId = base ? base.getFormID() : 0;
            if (!baseId || baseId === 0x7 || baseId >= 0xff000000) {
                return;
            }
            const remoteId = localIdToRemoteId(localId);
            if (!remoteId) {
                return;
            }
            if (this.claimed) {
                this.release("a new target under E");
            }
            this.send(remoteId, true);
            const now = Date.now();
            this.claimed = { localId, remoteId, since: now, renewedAt: now, menuSeen: false, retries: TalkService.activateRetries };
            logLab("verb:npc-talk", `claim ${remoteId.toString(16)} (local ${localId.toString(16)}) sent on E for the host's own dialogue`);
            return;
        }
        if (actor.isDead()) {
            // a body is looted, never talked to: the engine's own activation
            // (E on a corpse sent a claim the server refused,
            // E_CLAIM_DEAD, and the seat waited 3 s on it)
            logTrace(this, `E: ${localId.toString(16)} is dead, the engine's own activation (a loot)`);
            return;
        }
        const base = actor.getBaseObject();
        const baseId = base ? base.getFormID() : 0;
        if (!baseId || baseId === 0x7 || baseId >= 0xff000000) {
            logTrace(this, `E: ${localId.toString(16)} base ${baseId.toString(16)} is not a claimable NPC`);
            return;
        }
        const remoteId = localIdToRemoteId(localId);
        if (!remoteId) {
            logTrace(this, `E: ${localId.toString(16)} has no remote id`);
            return;
        }
        // a copy the server no longer serves this game has no form in the
        // world model, so a claim has no idx to go under and the send would
        // drop it: nothing is sent, the line says so, and the press stays the
        // engine's
        if (!servedHere(this.controller.lookupListener(RemoteServer).getWorldModel().forms, remoteId)) {
            logLab("verb:npc-talk", `claim ${remoteId.toString(16)} (local ${localId.toString(16)}) not sent on E: the server serves this game no record of it`);
            return;
        }
        if (this.claimed) {
            this.release("a new target under E");
        }
        this.send(remoteId, true);
        // one activation per claim: the engine's own release of this press lands
        // after the
        // promote lifts the block and activates the actor a second time, which
        // clears its talking-to-player state; the press is consumed on the
        // platform, and activatePickRef after the grant is the one activation
        // (absent on an older dist: nothing to consume there)
        const api = this.sp as unknown as Record<string, unknown>;
        const consume = api["consumeActivatePress"];
        const consumed = typeof consume === "function" ? !!(consume as () => boolean)() : false;
        this.pending = { localId, remoteId, since: Date.now() };
        logLab("verb:npc-talk", `claim ${remoteId.toString(16)} (local ${localId.toString(16)}) sent on E${consumed ? ", the press consumed" : ""}`);
    }

    private onUpdate() {
        this.takeForceGreetStarts();
        this.watchApproaches();
        if (this.claimed) {
            this.watchClaim();
        }
        if (!this.pending) {
            return;
        }
        const { localId, remoteId, since } = this.pending;
        const host = this.controller.lookupListener(HostService);
        if (host.isMineLocal(localId) && this.pending.forceGreet) {
            // the actor's own engine runs its ForceGreet package here for this
            // player and opens the dialogue itself: nothing is activated
            logLab("verb:npc-talk", `claim ${remoteId.toString(16)} granted for a force-greet: its engine greets this player`);
            this.claimed = { localId, remoteId, since: Date.now(), renewedAt: Date.now(), menuSeen: false, retries: TalkService.activateRetries, held: false };
            this.pending = undefined;
            return;
        }
        if (host.isMineLocal(localId)) {
            // the word has named this game and the reconciler promoted the
            // actor on this update; its AI ticks once before the activation
            if (this.promotedAt === 0) {
                this.promotedAt = Date.now();
                return;
            }
            if (Date.now() - this.promotedAt < 100) {
                return;
            }
            const activation = this.activateClaimed(localId);
            // the promoted actor's package went on steering
            // under the claimed dialogue (NPC_TurnToWalkLeft180 1 s after the
            // promote, 80 units of drift in 20 s on the record, the watcher's
            // puppet settling 4 to 6 units behind it); open, see below
            // The hold (Actor.setDontMove) is withdrawn: a held actor
            // cannot turn to face its partner, so the dialogue's head track
            // reads as gone; the wiggle it answered was unreproducible. The
            // engine's own in-dialogue word is still logged at the menu's open
            logLab("verb:npc-talk", `claim ${remoteId.toString(16)} granted: ${activation.ran ? `activatePickRef ${activation.queued ? "queued" : "refused"}` : "no activation"} (crosshair ${activation.under.toString(16)})`);
            this.claimed = { localId, remoteId, since: Date.now(), renewedAt: Date.now(), menuSeen: false, retries: 0, held: false, activated: activation.ran && activation.queued };
            this.pending = undefined;
            this.promotedAt = 0;
            return;
        }
        if (Date.now() - since > 3000) {
            logLab("verb:npc-talk", `claim ${remoteId.toString(16)} unanswered after 3 s, forgotten (the server's refusal is its line)`);
            this.pending = undefined;
            this.promotedAt = 0;
        }
    }

    // the held claim's end, read every update: the word ending it (the lease,
    // a pass, a release the server made) forgets it; the Dialogue Menu seen
    // open and then closed releases it whether or not the close event came
    // (it did not); a menu that never opens releases it after
    // menuWaitMs
    private watchClaim() {
        const held = this.claimed;
        if (!held) {
            return;
        }
        if (!this.controller.lookupListener(HostService).isMineLocal(held.localId)) {
            logLab("verb:npc-talk", `claim ${held.remoteId.toString(16)} ended by the word (the lease, a pass or a release): forgotten`);
            this.unhold(held);
            this.claimed = undefined;
            return;
        }
        if (Ui.isMenuOpen("Dialogue Menu")) {
            if (!held.menuSeen) {
                // the engine's own word on the partner, for the wiggle's read
                const actor = Actor.from(Game.getFormEx(held.localId));
                logLab("verb:npc-talk", `claim ${held.remoteId.toString(16)}: the Dialogue Menu is open, the actor ${actor ? (actor.isInDialogueWithPlayer() ? "is" : "is NOT") : "cannot be"} in dialogue with the player by the engine`);
            }
            held.menuSeen = true;
            // a dialogue of 175 s
            // outlived the claim's 120 s lease (wire-rules CLAIM_LEASE_MS); the
            // server renews a claim its holder sends again (ClaimVerdict
            // Reclaimed), so the held claim is sent again every renewMs while
            // the menu stays open, and the lease is the safety net alone
            const now = Date.now();
            if (now - held.renewedAt >= TalkService.renewMs) {
                held.renewedAt = now;
                this.send(held.remoteId, true);
                logLab("verb:npc-talk", `claim ${held.remoteId.toString(16)} renewed, the Dialogue Menu open ${((now - held.since) / 1000).toFixed(0)} s`);
            }
            return;
        }
        if (held.menuSeen) {
            // the exit line is spoken
            // on this engine right after the menu closes, and a release sent
            // at the close reaches the server first, so the line's report
            // finds this game no longer the simulator and is dropped. The
            // release waits the exit line's grace; the lease is the safety net
            const now = Date.now();
            held.closedAt = held.closedAt ?? now;
            // a resident's post-dialogue line can begin after the
            // graced release and be
            // dropped as a non-simulator's. So the release also waits until
            // the actor's last line on this engine is speechSettleMs old, up
            // to releaseCapMs after the close (a chatty resident cannot hold
            // the claim; the lease is the net beyond that)
            const sinceClose = now - held.closedAt;
            const sinceSpoke = now - this.controller.lookupListener(VoiceService).lastSpoke(held.localId);
            if (sinceClose >= TalkService.goodbyeMs && (sinceSpoke >= TalkService.speechSettleMs || sinceClose >= TalkService.releaseCapMs)) {
                this.release(`the Dialogue Menu's close, ${(sinceClose / 1000).toFixed(1)} s on (the exit line's grace, last line ${(sinceSpoke / 1000).toFixed(1)} s ago)`);
            }
            return;
        }
        // An activation that ran is not asked again: the engine answers it
        // with the dialogue, or, when the MenuTopicManager's start refuses an
        // actor with no topics for the player, with the actor's Hello alone,
        // and each further activation would be another Hello. One that did not
        // run (another actor the crosshair's pick, or the export refused) is
        // asked at one and two seconds after the grant; the ten-second release
        // stands after that
        const waited = Date.now() - held.since;
        if (!held.activated && held.retries < TalkService.activateRetries && waited > 1000 * (held.retries + 1)) {
            held.retries += 1;
            const activation = this.activateClaimed(held.localId);
            held.activated = activation.ran && activation.queued;
            const asked = activation.ran
                ? `activatePickRef again (${activation.queued ? "queued" : "refused"}, try ${held.retries})`
                : `no activation, the crosshair's pick is ${activation.under.toString(16)} (try ${held.retries})`;
            logLab("verb:npc-talk", `claim ${held.remoteId.toString(16)}: no Dialogue Menu ${(waited / 1000).toFixed(1)} s after the grant, ${asked}`);
            return;
        }
        if (waited > TalkService.menuWaitMs) {
            this.release(`no Dialogue Menu within ${TalkService.menuWaitMs} ms`);
        }
    }

    // PlayerCharacter::ActivatePickRef activates whatever the crosshair
    // holds, so a claim's activation runs only while the claimed actor is the
    // pick: another actor under the crosshair (a guard walking past) would
    // have its own dialogue opened instead
    private activateClaimed(localId: number): { ran: boolean; queued: boolean; under: number } {
        const ref = Game.getCurrentCrosshairRef();
        const under = ref ? ref.getFormID() : 0;
        if (under !== localId) {
            return { ran: false, queued: false, under };
        }
        return { ran: true, queued: !!this.sp.activatePickRef(), under };
    }

    private onMenuClose(e: MenuCloseEvent) {
        if (e.name !== "Dialogue Menu" || !this.claimed) {
            return;
        }
        // the close marks the time; watchClaim releases after the exit line's grace
        this.claimed.menuSeen = true;
        this.claimed.closedAt = this.claimed.closedAt ?? Date.now();
    }

    private unhold(held: { localId: number; held?: boolean }) {
        if (!held.held) {
            return;
        }
        const actor = Actor.from(Game.getFormEx(held.localId));
        if (actor) {
            actor.setDontMove(false);
        }
    }

    private release(why: string) {
        const held = this.claimed;
        if (!held) {
            return;
        }
        this.unhold(held);
        this.send(held.remoteId, false);
        logLab("verb:npc-talk", `claim ${held.remoteId.toString(16)} released at ${why}`);
        this.claimed = undefined;
    }

    // the host's relayed state of each actor: the package its engine runs,
    // by the actor's server id, kept while it names one
    private onHostedState(event: ConnectionMessage<HostedActorStateMessage>) {
        const remote = this.controller.lookupListener(RemoteServer);
        const i = remote.getIdManager().getId(event.message.idx);
        const form = i >= 0 ? remote.getWorldModel().forms[i] : undefined;
        const refrId = form ? form.refrId : undefined;
        if (!refrId) {
            return;
        }
        const pkg = event.message.package;
        if (typeof pkg === "number" && pkg > 0) {
            this.reportedPackages.set(refrId, pkg);
        } else {
            this.reportedPackages.delete(refrId);
        }
    }

    // a force-greet that started on this game's engine (the force-greet
    // hook's queue): an actor this game simulates and no claim of this game
    // holds yet is claimed for this player, with the package it runs
    private takeForceGreetStarts() {
        const api = this.sp as unknown as Record<string, unknown>;
        const take = api["takeForceGreetStarts"];
        if (typeof take !== "function") {
            return;
        }
        const starts = (take as () => number[])();
        const host = this.controller.lookupListener(HostService);
        for (const localId of starts) {
            if ((this.claimed && this.claimed.localId === localId) || (this.pending && this.pending.localId === localId)) {
                continue;
            }
            const actor = Actor.from(Game.getFormEx(localId));
            const remoteId = localIdToRemoteId(localId);
            if (!actor || !remoteId || !host.isMineLocal(localId)) {
                continue;
            }
            const running = actor.getCurrentPackage();
            const pkg = running ? running.getFormID() : 0;
            if (this.claimed) {
                this.release("a force-greet by another actor");
            }
            this.send(remoteId, true, TalkService.forceGreetPurpose, pkg);
            const now = Date.now();
            this.claimed = { localId, remoteId, since: now, renewedAt: now, menuSeen: false, retries: TalkService.activateRetries };
            logLab("verb:npc-talk", `claim ${remoteId.toString(16)} (local ${localId.toString(16)}) sent at its force-greet's start for this player (package ${pkg.toString(16)})`);
        }
    }

    // another game's actor running a ForceGreet package, as its host
    // reports: this player within the package's reach claims it, once per
    // approach (sync/forceGreet.ts)
    private watchApproaches() {
        const now = Date.now();
        if (now - this.lastApproachCheck < TalkService.approachCheckMs) {
            return;
        }
        this.lastApproachCheck = now;
        const puppets = this.controller.lookupListener(PuppetService);
        const player = Game.getPlayer();
        const busy = !!this.pending || !!this.claimed || Ui.isMenuOpen("Dialogue Menu");
        this.reportedPackages.forEach((pkg, remoteId) => {
            const reach = this.reachOf(pkg);
            const localId = remoteIdToLocalId(remoteId);
            const actor = localId && puppets.isPuppet(localId) ? Actor.from(Game.getFormEx(localId)) : null;
            if (!actor || !player || actor.isDead()) {
                return;
            }
            if (this.approaches.claim(localId, reach, actor.getDistance(player), busy || !!this.pending)) {
                this.send(remoteId, true, TalkService.forceGreetPurpose, pkg);
                this.pending = { localId, remoteId, since: now, forceGreet: true };
                logLab("verb:npc-talk", `claim ${remoteId.toString(16)} (local ${localId.toString(16)}) sent for a force-greet: this player within ${reach} units of it, its host running package ${pkg.toString(16)}`);
            }
        });
    }

    // a package's force-greet reach, read once per package (forceGreetReach)
    private reachOf(pkg: number): number {
        const known = this.reaches.get(pkg);
        if (known !== undefined) {
            return known;
        }
        const api = this.sp as unknown as Record<string, unknown>;
        const read = api["forceGreetReach"];
        const reach = typeof read === "function" ? Number((read as (id: number) => number)(pkg)) || 0 : 0;
        this.reaches.set(pkg, reach);
        return reach;
    }

    private send(remoteId: number, claim: boolean, purpose?: number, pkg?: number) {
        const message: MessageWithRefrId<ActorClaimMessage> = {
            t: MsgType.ActorClaim,
            claim,
            _refrId: remoteId,
        };
        if (purpose !== undefined) {
            message.purpose = purpose;
            message.package = pkg;
        }
        this.controller.emitter.emit("sendMessageWithRefrId", { message, reliability: "reliable" });
    }

    private pending?: { localId: number; remoteId: number; since: number; forceGreet?: boolean };
    private claimed?: { localId: number; remoteId: number; since: number; renewedAt: number; menuSeen: boolean; retries: number; closedAt?: number; held?: boolean; activated?: boolean };
    private promotedAt = 0;
    private readonly reportedPackages = new Map<number, number>();
    private readonly reaches = new Map<number, number>();
    private readonly approaches = new ForceGreetApproaches();
    private lastApproachCheck = 0;
    private static readonly approachCheckMs = 250;
    // ActorClaim's purpose for a force-greet (wire-schema CLAIM_FORCE_GREET)
    private static readonly forceGreetPurpose = 3;
    private static readonly menuWaitMs = 10000;
    // half the server's lease (wire-rules cells.rs CLAIM_LEASE_MS, 120 s)
    private static readonly renewMs = 60000;
    private static readonly activateRetries = 2;
    // the exit line's grace after the Dialogue Menu's close before the release
    private static readonly goodbyeMs = 3000;
    // and the quiet the actor's last line must have had, within a cap
    private static readonly speechSettleMs = 2500;
    private static readonly releaseCapMs = 10000;
    private readonly enabled: boolean;
    private readonly key: number;
}
