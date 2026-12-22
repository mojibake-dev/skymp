import { Actor, Art, CellAttachDetachEvent, CombatEvent, DeathEvent, EffectShader, ObjectReference } from "skyrimPlatform";
import { logError, logLab, logTrace } from "../../logging";
import { ConnectionMessage } from "../events/connectionMessage";
import { HostedActorStateMessage } from "../messages/hostedActorStateMessage";
import { SpSnippetMessage } from "../messages/spSnippetMessage";
import { Movement } from "../../sync/movement";
import { ObjectReferenceEx } from "../../extensions/objectReferenceEx";
import { localIdToRemoteId, remoteIdToLocalId, snippetIdToLocalId } from "../../view/worldViewMisc";
import { ClientListener, CombinedController, Sp } from "./clientListener";
import { HostService } from "./hostService";
import { PropService } from "./propService";
import { placesAtPromote, runsActorHere } from "../../sync/hostPuppet";
import { isRiddenCopy, riderOf } from "../../sync/mountPose";
import { SEAT_WAIT_MS, seatVerdict, seated } from "../../sync/seatWait";
import { RemoteServer } from "./remoteServer";
import { levelFor } from "../../sync/detectionRelay";
import { SceneClaimService } from "./sceneClaimService";
import { CrimeWitnessService } from "./crimeWitnessService";

// ADR-045: every NPC this game does not host
// is a puppet, the engine's own placed reference (or a server-made copy) with
// its AI off, moved and animated from the host's relay; one it hosts is live
// under the engine. The switch is the fork's Skyrim Platform export
// setPuppet: Q4's demote and promote in one native call on the game thread,
// and the flag the two detours read (Puppets::Is, the one truth about an
// actor's brain on this seat).
//
// ADR-050 decision 3: the state is computed in ONE place,
// reconcile(), from (the server's word, loaded here, dead, kind) and applied
// idempotently from every event that could change an input (the view's
// update, a cell attach or detach, the loss of a form, a resurrect, the
// combat sink) and from one two-second poll. "Loaded here" is the cell's
// attach or the 3D in a cell the engine has attached (ADR-051: an actor this
// engine does not load is released to its schedule after a grace, so a 3D
// the late fate dropped for a moment does not flip a loaded actor live,
// and a 3D kept in the buffer of a
// detached cell is no load). The
// deferred kill is this service's too: every NPC this game shows holds at
// zero until the server's word (the host's own die by its engine instead).
//
// A dead body is no puppet on any seat: a
// flagged one is released once its ragdoll has settled. Its loot is the
// server's container, and since ADR-067 decision 6 (the exclusive container
// hold) a body is
// activation-blocked like a CONT on every seat: E sends Activate, the server
// admits one looter and answers OpenContainer, and the ContainerMenu opens
// through remoteServer's handler alone; a refused looter sees the server's
// notification and no menu. The block is this service's (blockDeadBody): the
// state function below asserts it on every dead body loaded here, and
// re-asserts it on a later tick after each native lift (the promote, the
// release, the fate's resurrect), since those land on the game thread after
// the JavaScript tick (skyrim-platform main.cpp OnUpdate: JsTick, then
// gameThrQ->Update) and would undo a block issued in the lift's own tick.

// Ownership, ADR-063, ADR-073 decision 1:
// the looks this seat plays on an actor another seat hosts: the record's
// effect set they came from (the very array, so a new record is a new
// reference) and the hit shaders and hit effect arts playing, by form id
type EffectLooks = { from: number[]; shaders: Set<number>; arts: Set<number> };

export class PuppetService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        this.enabled = this.sp.settings["skymp5-client"]["npcPuppet"] !== false;
        // ADR-050 decision 2: with the server's number arriving as a cause,
        // the engine of the game that simulates an NPC dies by itself; the
        // deferred kill holds puppets alone. Off (npcEngineDamage false, the
        // bisect), every NPC holds at zero for the server's word as before
        this.engineDeaths = this.sp.settings["skymp5-client"]["npcEngineDamage"] !== false;
        // Ownership: the looks of the effects
        // the host's engine runs on its actor, as the server records them, are
        // played on this seat's puppet of it (an atronach's, a sunlit
        // vampire's); off, a puppet stands bare (a bisect
        // switch, its old name kept)
        this.effectLooksOn = this.sp.settings["skymp5-client"]["npcCloakLook"] !== false;
        if (!this.enabled) {
            logTrace(this, "npcPuppet is off in settings: no actor's AI is switched (a bisect switch, not a play mode)");
        }
        this.controller.on("cellAttach", (e) => this.onCellAttach(e));
        this.controller.on("cellDetach", (e) => this.onCellDetach(e));
        this.controller.on("combatState", (e) => this.onCombatState(e));
        // ADR-067 decision 6: the engine's own death of an actor this
        // seat simulates (ADR-050 decision 2) reaches no kill of deathService's,
        // and formView's dead check skips a body already dead, so the block is
        // laid at the death's start; the poll below is its backstop
        this.controller.on("deathStart", (e) => this.onDeathStart(e));
        this.controller.on("update", () => this.onUpdate());
        this.controller.emitter.on("hostedActorStateMessage", (e) => this.onHostedState(e));
        // the server's end of a fight between this seat's
        // player and an NPC another game hosts (reconcileFight)
        this.controller.emitter.on("spSnippetMessage", (e) => this.onStopCombatAlarm(e));
        // a create word starts the actor's record over here: the server
        // serves its recorded effects right behind it when it holds any
        // (MpActor::SendHostedEffectsTo), so a set kept from an earlier sight
        // of the actor never outlives an empty record
        this.controller.emitter.on("createActorMessage", (e) => {
            if (e.message.refrId !== undefined) {
                this.recordedEffects.delete(e.message.refrId);
                // and its host's combat target with it: the
                // host's next state names it again
                this.relayedTargets.delete(e.message.refrId);
                this.fightHeldUntil.delete(e.message.refrId);
            }
        });
    }

    // The one function. `mine` is the server's word as the caller read it
    // (HostService.isMine over the actor's model); undefined asks here.
    // `last` is the record's last sample, placed at a promote (the relay
    // stops at the grant).
    reconcile(localId: number, mine?: boolean, last?: Movement): void {
        if (!this.enabled || localId === 0x14) {
            return;
        }
        const refr = this.sp.ObjectReference.from(this.sp.Game.getFormEx(localId));
        const ac = refr ? this.sp.Actor.from(refr) : null;
        if (!ac) {
            this.forget(localId);
            return;
        }
        if (this.isFigure(localId)) {
            // a player's
            // own game reports the effects with a look its engine runs on its
            // player (HostedStateService.reportOwnEffects), the server records
            // and relays them, and the figure plays exactly that set, as a
            // puppet plays its host's (Ownership; R-V4's rule: only what the
            // owner's engine holds active, so a burn its conditions keep off
            // indoors shows nowhere). The figure is no puppet otherwise
            if (ac.is3DLoaded()) {
                this.showEffectLooks(localId, ac);
            } else {
                this.effectLooks.delete(localId);
            }
            return;
        }
        // the fate's resurrect runs on the main thread, unordered against this
        // tick: while one is in flight for this actor
        // (deathService's RESURRECT_INFLIGHT_MS, mirrored here) no demote,
        // release or block of ours races its AI and activation writes
        const inFlightUntil = this.resurrectInFlightUntil.get(localId);
        if (inFlightUntil !== undefined) {
            if (Date.now() < inFlightUntil) {
                return;
            }
            this.resurrectInFlightUntil.delete(localId);
        }
        const host = this.controller.lookupListener(HostService);
        const hostedHere = mine ?? host.isMineLocal(localId);
        // an actor this seat hosts whose knocked body another seat's stream
        // owns (a grip's or a throw's row) is held as every other seat's copy
        // is, its AI off until the follow ends (sync/hostPuppet.ts)
        const bodyOwnedElsewhere = hostedHere && this.controller.lookupListener(PropService).bodyOwnedElsewhere(localId);
        const word = runsActorHere({ hostedHere, bodyOwnedElsewhere });
        if (bodyOwnedElsewhere && !this.heldForBody.has(localId)) {
            this.heldForBody.add(localId);
            logLab("verb:npc-handoff", `hold ${localId.toString(16)}: another seat's stream owns its body, this hosted copy held as a puppet until the follow ends`);
        }
        const has3D = ac.is3DLoaded();
        // ADR-051 decision 1's "its cell unattached", the critic's release
        // rule: a 3D the engine keeps in its buffer for
        // a cell it has detached is no load, so the copy is released to its
        // schedule after the grace below instead of standing as a puppet
        // with its AI off: a seat standing in the inn would otherwise have
        // held
        // Gorm 0x1aa69 in Highmoon Hall 0x138cc with aiEnabled false and
        // is3DLoaded true, so its engine never walked him; were that seat the inn's
        // host, nobody would have taken him through the door. The cell's
        // attachment is HostService's read (cellAttachedFor); where it cannot
        // say (the player's own worldspace), the 3D decides as before
        const loadedHere = this.attached.has(localId) || (has3D && host.cellAttachedFor(ac) !== false);
        const flagged = this.sp.isPuppet(localId);
        const now = Date.now();
        if (!has3D) {
            // a shader or an art played on an actor ends with the 3D it was
            // attached to (Papyrus's OnLoad re-play idiom), so the record's
            // looks are played again on the next 3D
            this.effectLooks.delete(localId);
        }

        // the deferred kill (re-armed after a resurrect): a puppet never dies
        // by this game's hand, the server's word kills it; an actor this game
        // simulates dies by its own engine from the server's cause (ADR-050
        // decision 2), or holds at zero too while npcEngineDamage is off.
        // The hold is never armed again on a seat that holds at zero
        // over a body the server's word killed. The record is "ended" once
        // deathService.killActor has ended the hold for that word
        // (deferredKillEnded, before its Kill or KillSilent), and stays so
        // until the word stands the actor up (onResurrected) or a pass finds
        // this seat simulating it (the clear below, where the old record's
        // stale "armed" cleared: a raise this seat's engine took, or a
        // host's own Resurrect, never pass through onResurrected), so a
        // later loss of the hosting arms the hold again as before. The record
        // used to keep "armed" past the kill, which held a re-arm back only
        // for an actor armed before its kill; one with no record at its kill
        // would be armed by the same pass right after its queued kill
        // (a copy killed at
        // its bind in the pass that also demoted it), if no earlier pass had.
        // Assumed: that no earlier pass (a cell attach's) had
        // armed that copy, and that the arm is what swallowed its kill
        // (formView's dead check reads the kill back)
        const holdAtZero = !word || !loadedHere || !this.engineDeaths;
        const held = this.deferredKill.get(localId);
        if (holdAtZero && held === undefined) {
            ac.startDeferredKill();
            this.deferredKill.set(localId, "armed");
        } else if (!holdAtZero && held !== undefined) {
            if (held === "armed") {
                ac.endDeferredKill();
            }
            this.deferredKill.delete(localId);
        }

        // ADR-073 decision 6: this game's copy of a horse another game's
        // player rides stays live while the word names that rider: lifted
        // here if the pass made it a puppet, demoted by no later pass, and
        // hosted by nobody (the rider's stream still places it, as a
        // puppet's); a copy this game still hosts by the server's word is
        // left to that word. This seat's own ride is no such copy
        // (sync/mountPose.ts)
        if (!hostedHere && isRiddenCopy(localId)) {
          if (flagged) {
            ac.clearLookAt();
            ac.setHeadTracking(true);
            ac.clearExpressionOverride();
            this.sp.setPuppet(localId, false);
            this.puppets.delete(localId);
            this.markLifted(localId);
            logTrace(this, `live ${localId.toString(16)}: ridden by ${(riderOf(localId) ?? 0).toString(16)}, its rider's game simulates it`);
          }
          host.markHosted(localId, false);
          return;
        }
        if (!loadedHere) {
            // ADR-051: an actor this engine no longer loads
            // is simulated by
            // nobody here and sighted by nobody while its AI is off; after
            // the grace (a 3D dropped by the late fate comes back within it)
            // it is released: the flag off, the AI and the
            // activation back on, left to its own schedule. The next pass
            // makes it a puppet again when it loads on a seat that does not
            // host it, and the host's roster sights it.
            host.markHosted(localId, false);
            const since = this.unloadedSince.get(localId);
            if (since === undefined) {
                this.unloadedSince.set(localId, now);
                return;
            }
            if (flagged && now - since >= PuppetService.releaseGraceMs) {
                // a release can keep its 3D (a cell this engine detached and
                // buffers), so the reason names which
                if (has3D) {
                    // a release that keeps its 3D (a cell this
                    // engine detached and buffers) undoes the puppet's imposed
                    // state as the promote below does (movementApply.ts holds
                    // the relay's look-at and head tracking off on a puppet;
                    // PuppetApi.cpp ReleasePuppet clears the block and the AI
                    // alone), so a copy this seat later hosts from the buffer
                    // carries none of it. Before the release rule every
                    // release came with the 3D gone
                    ac.clearLookAt();
                    ac.setHeadTracking(true);
                    ac.clearExpressionOverride();
                }
                this.sp.releasePuppet(localId);
                this.puppets.delete(localId);
                // the release lifts the block natively (PuppetApi.cpp
                // ReleasePuppet: AI on, flag and block off), for a live actor's
                // schedule; a body comes back under the block at its next load
                // here (ADR-067 decision 6)
                this.markLifted(localId);
                const why = has3D ? "its cell detached here, its 3D in the buffer" : "no 3D here";
                logTrace(this, `released ${localId.toString(16)}: ${why}, left to its schedule`);
            }
            return;
        }
        this.unloadedSince.delete(localId);

        if (word) {
            // ADR-063: an actor this game hosts fights under its own engine,
            // and a promote carries the fight its host's engine had on this
            // seat's player (carryFight), read before the relay is forgotten
            if (flagged && this.fightsThisPlayer(localId)) {
                this.fightCarry.set(localId, this.tick);
            }
            // the server relays its state to every listener but its host,
            // so the last one this seat heard is no truth any more: a later
            // demote waits for the next host's first state
            this.forgetRelay(localId);
            // ADR-050: the word says this
            // game simulates the actor: its actions stream from here (the
            // hosted set the action hook reads)
            host.markHosted(localId, true);
            // and this engine runs its effects and draws their looks itself
            // (Ownership): any look of the record this seat played on it while
            // it was another's, a puppet's or a released body's, is stopped
            this.stopEffectLooks(localId, ac);
            // ADR-067 decision 6: a body this seat hosts is blocked
            // like a CONT. The dead read (a native) runs on the poll's pass and
            // on the first pass two tick counts after a native lift, not on
            // the view's per-frame call: the death's start lays the block at
            // once (onDeathStart), the poll re-asserts it within pollMs (a
            // body the engine's own Resurrect, a reanimation or a failed fate
            // resurrect left unblocked), and a stood-up actor this seat hosts
            // gets its activation back, as the promote gives a live one
            const lifted = this.liftedAt.get(localId);
            if (mine === undefined || (lifted !== undefined && this.tick >= lifted + 2)) {
                if (ac.isDead()) {
                    this.blockDeadBody(localId, ac, "hosted here");
                } else {
                    this.standsAgain(localId, ac, true);
                }
            }
            this.carryFight(localId, ac);
            if (!flagged) {
                return;
            }
            // the promote's placement, read
            // before the code changes it (the instrumented run on the parent):
            // where the engine had the copy, what it is placed from, and the
            // cell the record (the last sample this seat holds) names
            // an actor the engine holds in a furniture is placed by it, never by
            // the record (HostService.seatedBy, Arvel thrown out
            // of his web at the promote)
            const seat = HostService.seatedBy(ac);
            const interrupted = this.sp.holdsInterruptPackage(localId);
            {
                const eCell = refr ? ObjectReferenceEx.getWorldOrCell(refr) : 0;
                const at = `(${ac.getPositionX().toFixed(0)}, ${ac.getPositionY().toFixed(0)}, ${ac.getPositionZ().toFixed(0)}) in ${eCell.toString(16)}`;
                const from = seat
                    ? `seated here (${seat}), its furniture places it`
                    : this.heldForBody.has(localId)
                    ? "held for another seat's stream of its body: the follow's end placed it at the owner's rest"
                    : interrupted
                    ? "left where its relay put it: its engine runs an interrupt package, which a placement would end"
                    : last
                    ? `placed from the last sample at (${last.pos[0].toFixed(0)}, ${last.pos[1].toFixed(0)}, ${last.pos[2].toFixed(0)}) in ${last.worldOrCell.toString(16)}`
                    : "no sample to place from, the engine's own stands";
                logLab("verb:npc-handoff", `promote ${localId.toString(16)}: ${from}; the engine had it at ${at}`);
            }
            if (last && placesAtPromote({ heldForBody: this.heldForBody.has(localId), hasSample: true, seated: !!seat, interrupted })) {
                // the record's last point and heading first: the relay stops
                // at the grant (the native promote leaves the transform alone)
                ac.setPosition(last.pos[0], last.pos[1], last.pos[2]);
                ac.setAngle(last.rot[0], last.rot[1], last.rot[2]);
            }
            this.heldForBody.delete(localId);
            // the puppet's imposed state undone, the inverse of the apply's
            // (movementApply.ts: head tracking on the relayed look-at point);
            // the activation block is the native demote's and the native
            // promote lifts it (PuppetApi.cpp: without the lift a Talk prompt stays dead
            // after a handoff, and dialogue sticks on an unblocked
            // puppet)
            ac.clearLookAt();
            ac.setHeadTracking(true);
            // and the expression override the puppet period may have left
            // (the engine never sets it
            // itself, and while set it blocks the line's own expression on
            // the live NPC)
            ac.clearExpressionOverride();
            this.sp.setPuppet(localId, false);
            // ADR-068: an owner gained here (the flag is off from this
            // call on, PuppetApi.cpp), so the platform's held trigger entries
            // are asked at the next update (HostService.ownerFlips)
            host.noteOwnerFlip();
            // the native promote lifts the block for a live actor and a dead
            // one alike (PuppetApi.cpp Promote; its dead branch leaves the AI
            // off, H-54e). A body promoted here comes back under the block on
            // a later pass (ADR-067 decision 6), never in this tick:
            // a re-block issued here in the same
            // tick as the promote, whose task lands after the tick (main.cpp
            // OnUpdate), would undo it (a reading of the source,
            // no trace); that, with a dead actor's AI-off refusal of activation,
            // is how a blocked body can refuse the server's activation.
            this.markLifted(localId);
            this.puppets.delete(localId);
            logTrace(this, `live ${localId.toString(16)}`);
            return;
        }

        // not this game's to simulate: a puppet, once it has a 3D (an actor
        // still loading is left alone until it has one; the view asks again
        // every update: the gate's hang at a landing, under
        // reading: the demote must not race the loader on a half-made actor)
        host.markHosted(localId, false);
        // Ownership: the looks of the effects
        // its host's engine runs on it, as recorded, alive or a body (the
        // host's engine dispels what a death dispels, and its next report
        // says so)
        if (has3D) {
            this.showEffectLooks(localId, ac);
        }
        if (ac.isDead()) {
            // the host's target from before its death is forgotten
            // (seesDeath)
            this.seesDeath(localId);
            // a dead NPC body is never a puppet, on
            // any seat. A body that died flagged (the server's word killed a
            // puppet) is released through the promote's dead branch
            // (PuppetApi.cpp Promote: the block lifted, the AI left off, the
            // flag cleared) and never demoted again; the deferred kill above
            // keeps holding it for the server's word, and the fate's resurrect
            // (FateApi.cpp, the AI on for the call) stands it up as a live
            // actor, which the next pass makes a puppet as before.
            // ADR-067 decision 6:
            // the loot is the server's container and the body is
            // activation-blocked like a CONT: E sends Activate (the hook
            // reports a blocked reference's activation as it does a chest's),
            // the server admits one looter and answers OpenContainer, and
            // remoteServer's handler opens the ContainerMenu (openBodyOnTimers
            // for a released body: the AI on for the open alone). A body
            // that did not open on the server's activation met
            // the AI-off refusal (engine model E25: a dead actor with no
            // AIProcess refuses the activation) and, by the source, a re-block
            // lost to the same tick as a promote; that the engine's
            // activate(player, true) opens the loot menu on a blocked dead
            // actor as it opens a blocked CONT is assumed.
            // The view lays the server's
            // list under the menu as before. The block lands two
            // tick counts after the release below, never in its tick (the
            // release's task runs after that tick's JavaScript).
            if (flagged) {
                // a body
                // released at the instant of its death has its AI off and
                // its flag cleared, so neither the engine (its kProcessMe
                // gate skips AI-off actors) nor the puppet detour (flagged
                // actors alone) ticks its animation graph, and the death
                // ragdoll never runs: the mesh freezes mid-pose and sinks.
                // The flag stays through the ragdoll's settle, the detour
                // keeps the graph ticking, then the release as before
                // (assumed: the detour's job
                // drives the ragdoll; the settle fits ragdollSettleMs)
                const since = this.deadFlaggedSince.get(localId);
                if (since === undefined) {
                    this.deadFlaggedSince.set(localId, now);
                    return;
                }
                if (now - since < PuppetService.ragdollSettleMs) {
                    return;
                }
                this.deadFlaggedSince.delete(localId);
                this.sp.setPuppet(localId, false);
                this.puppets.delete(localId);
                this.markLifted(localId);
                logTrace(this, `body ${localId.toString(16)}: released from the puppet state after the ragdoll's ${((now - since) / 1000).toFixed(1)} s, its activation the engine's`);
                return;
            }
            // released, or never flagged here (a body that died under this
            // seat's own engine before the host flipped, a body loaded dead):
            // blocked like a CONT, once per load (the mark), two tick counts
            // after any native lift (ADR-067 decision 6)
            this.blockDeadBody(localId, ac, "on a seat that does not host it");
            return;
        }
        // the body is alive here: a stand-up that took (the fate's resurrect
        // lands on the game thread after the JS tick, so the clear cannot sit
        // in onResurrected: the same tick's reconcile still saw the body dead
        // and restamped it). The ragdoll settle
        // clock forgets the death that was undone, so a later death gets its
        // whole settle (the release came
        // 0.75 to 1.0 s into the second fall and froze the skeleton, and would
        // still have come 1.0 to 1.85 s into it with the clear in onResurrected)
        this.deadFlaggedSince.delete(localId);
        this.deadSeen.delete(localId);
        // a body that stood up on a seat that does not host it: the demote
        // below blocks it as a puppet, so the dead block's mark is dropped
        // (a later death lays it again)
        this.standsAgain(localId, ac, false);
        if (!has3D) {
            return;
        }
        // ADR-035 point 8: the
        // destination's host owns the arrival. An
        // actor no game's word holds, whose running package heads for a cell
        // this game hosts, keeps its AI on its way there across cells nobody
        // hosts. Nothing reports it on the way (it is in no hosted cell of
        // this game's, so neither the roster nor the hosted set names it,
        // and a frozen cell stays unreported); once its engine has it in this
        // game's cell the roster sights it, and the server takes the sighting
        // from that cell's host (PartOne's rule: a record in a cell nobody
        // hosts yields to the host of the cell the engine has it in): an
        // engine walking Gorm 0x1aa69 out of a frozen Highmoon
        // Hall at his supper hour is not stopped at its door by
        // this demote.
        // Bounded: another game's word, or a package
        // that names no cell this game hosts, demotes as before
        if (!flagged && !bodyOwnedElsewhere && this.headsForHostedCell(localId, host)) {
            return;
        }
        if (!flagged && this.waitsForSeat(localId, refr, ac, now)) {
            return;
        }
        if (!flagged) {
            if (!this.sp.setPuppet(localId, true)) {
                logError(this, `setPuppet(${localId.toString(16)}, true) found no actor`);
                return;
            }
            this.puppets.add(localId);
            this.fightCarry.delete(localId);
            // the demote's side of the same read (the engine's place against the record's)
            {
                const eCell = refr ? ObjectReferenceEx.getWorldOrCell(refr) : 0;
                logLab("verb:npc-handoff", `demote ${localId.toString(16)}: the engine had it at (${ac.getPositionX().toFixed(0)}, ${ac.getPositionY().toFixed(0)}, ${ac.getPositionZ().toFixed(0)}) in ${eCell.toString(16)}; the record's cell ${last ? last.worldOrCell.toString(16) : "unknown here"}`);
            }
            // the engine's activation (Talk, trade, pickpocket) is the host's
            // alone: the native demote blocks it, so nothing Papyrus-backed runs
            // here, at the load's first attaches (a Papyrus call from this demote
            // can run into a mod's quest start-up, Intuitive Dragon Ride
            // Control's for one, on the same game
            // thread)
            logTrace(this, `puppet ${localId.toString(16)}`);
        }
        this.stopLocalScene(localId, ac);
        this.reconcileFight(localId, host);
    }

    // ADR-063: the fight's target owns the fight, as a crime's owns its
    // witnesses. An NPC another game hosts whose host's engine fights this
    // seat's player is this game's to run: an engine yields, accepts a yield
    // and walks the alarm's walk-up after it for its own player alone, so a
    // guard another game runs fights on through this player's sheathe. The
    // host's combat target is R2: the host's engine reads it
    // (HostedStateService), the server records it (SetHostedState) and
    // relays the state to the actor's other listeners
    // (ActionListener::OnHostedActorState). When that target is this seat's
    // own player, by its server id (RemoteServer.getMyRemoteRefrId: a seat
    // holds no view of its own player, so the view's id map never answers
    // 0x14 for it), the seat asks for the actor as a crime's witness is asked
    // for (CrimeWitnessService.claimFight, ActorClaim purpose 4), and the
    // server grants it on that recorded target, from another player's
    // witness as well (wire-rules Cells::claim_fought). The puppet here never
    // fights: a non-owner renders, and the combat it is drafted into is
    // undone (onCombatState). No ask while no other game's state of it
    // reaches this seat, or for fightHoldMs after the server's end of the
    // pair's fight (PartOne::TickFights' StopCombatAlarm, onStopCombatAlarm),
    // whose host's next state says whether the NPC fights on. The relay is
    // unreliable unless it carries effects, and every state carries the
    // target, so a lost change waits for the host's next state
    private reconcileFight(localId: number, host: HostService): void {
        if (this.relayedTargets.size === 0) {
            return;
        }
        const refrId = localIdToRemoteId(localId);
        if (!refrId || !this.fightsThisPlayer(localId)) {
            return;
        }
        if (!host.isOthersLocal(localId)) {
            // no game's state of it reaches this seat now, so the last one is
            // forgotten: the next host's first state names the target again
            this.forgetRelay(localId);
            return;
        }
        if (this.isFightHeld(refrId)) {
            return;
        }
        this.controller.lookupListener(CrimeWitnessService).claimFight(localId);
    }

    // whether the actor's host's last relayed combat target is this seat's
    // player
    private fightsThisPlayer(localId: number): boolean {
        if (this.relayedTargets.size === 0) {
            return false;
        }
        const refrId = localIdToRemoteId(localId);
        const target = refrId ? this.relayedTargets.get(refrId) ?? 0 : 0;
        return target !== 0 && target === this.controller.lookupListener(RemoteServer).getMyRemoteRefrId();
    }

    // the fight a promote carries (ADR-063): the actor's host's engine fought
    // this seat's player, so this engine starts that combat on its own
    // player, as the host's engine had it, once the native promote has
    // landed (two tick counts: its task runs after the tick that issued it,
    // the dead block's rule, blockDeadBody); its yield, its walk-up and its
    // end are this engine's from there. Assumed: Papyrus StartCombat on an
    // actor whose AI runs makes the engine's own combat, whose group the
    // sheathe's yield reads
    private carryFight(localId: number, ac: Actor): void {
        if (this.fightCarry.size === 0) {
            return;
        }
        const promoted = this.fightCarry.get(localId);
        if (promoted === undefined || this.tick < promoted + 2) {
            return;
        }
        this.fightCarry.delete(localId);
        const player = this.sp.Game.getPlayer();
        if (!player || ac.isDead()) {
            return;
        }
        ac.startCombat(player);
        logLab("verb:hostility-sync", `fight: ${localId.toString(16)} carried over its promote: its host's engine fought this seat's player, and this engine starts that combat`);
    }

    // whether a new ask for the actor (by server id) is held
    // after the server's end; a hold past its time is dropped
    private isFightHeld(refrId: number): boolean {
        const until = this.fightHeldUntil.get(refrId);
        if (until === undefined) {
            return false;
        }
        if (Date.now() < until) {
            return true;
        }
        this.fightHeldUntil.delete(refrId);
        return false;
    }

    // the relay of the actor's state to this seat has ended
    // (this game hosts it, no game does, its record died), so its host's
    // last target here is forgotten, and a hold with it
    private forgetRelay(localId: number): void {
        if (this.relayedTargets.size === 0 && this.fightHeldUntil.size === 0) {
            return;
        }
        const refrId = localIdToRemoteId(localId);
        if (refrId) {
            this.relayedTargets.delete(refrId);
            this.fightHeldUntil.delete(refrId);
        }
    }

    // a death's first sight on this seat (its start here, or a
    // pass that finds a body). The server relays no state of a dead record
    // (ActionListener::OnHostedActorState's dead verdict), so the host's
    // target from before the death is forgotten, once per death: a state
    // that arrives while the body still lies here (the host's first after a
    // stand-up) is kept for the body's stand-up on this seat
    private seesDeath(localId: number): void {
        if (this.deadSeen.has(localId)) {
            return;
        }
        this.deadSeen.add(localId);
        this.forgetRelay(localId);
    }

    // the server's end of the fight between this seat's player
    // and an actor (PartOne::TickFights: Actor.StopCombatAlarm on the actor,
    // sent to each player of the pair; the snippet itself runs through
    // SpSnippetService). While the host's target still names this player a
    // new ask for the actor is held for fightHoldMs (this is the message's
    // context, no natives here)
    private onStopCombatAlarm(event: ConnectionMessage<SpSnippetMessage>) {
        const msg = event.message;
        if (msg.class.toLowerCase() !== "actor" || msg.function.toLowerCase() !== "stopcombatalarm") {
            return;
        }
        const localId = snippetIdToLocalId(msg.selfId);
        if (!localId || localId === 0x14) {
            return;
        }
        const refrId = localIdToRemoteId(localId);
        const me = this.controller.lookupListener(RemoteServer).getMyRemoteRefrId();
        if (refrId && me !== 0 && this.relayedTargets.get(refrId) === me) {
            this.fightHeldUntil.set(refrId, Date.now() + PuppetService.fightHoldMs);
        }
    }

    // The poll: every actor in the engine's high-process list (a named
    // resident the engine runs is found here within pollMs of its appearance,
    // the cellAttach events naming temporary references alone) and every
    // actor this service has touched, through reconcile. A 0xff actor the
    // server does not describe (a summon, the engine's own temporaries) is
    // nobody's and left alone; a copy with a view goes through the view's
    // own call as well.
    private onUpdate() {
        // the JavaScript tick's count, the clock the dead block's re-assert
        // reads (blockDeadBody): a native lift queued in tick N lands after
        // tick N's JavaScript, so a block is safe once the count has moved
        // twice since the lift (a call later in tick N may already see N + 1)
        this.tick += 1;
        if (!this.enabled) {
            return;
        }
        const now = Date.now();
        // a copy waiting for its seat is frozen at the bound every frame, whether or not anything reconciles it
        // again: reconcile runs on a copy's events and the poll, and a quiet copy's wait outlasted SEAT_WAIT_MS by
        // tens of seconds with its AI on
        for (const [localId, since] of Array.from(this.seatWaitSince)) {
            if (now - since >= SEAT_WAIT_MS) {
                this.reconcile(localId);
            }
        }
        if (now - this.lastPoll < PuppetService.pollMs) {
            return;
        }
        this.lastPoll = now;
        const ids = new Set<number>(this.sp.getHighProcessActors());
        this.puppets.forEach((id) => ids.add(id));
        this.attached.forEach((id) => ids.add(id));
        ids.forEach((id) => {
            if (id === 0x14) {
                return;
            }
            if (id >= 0xff000000 && !localIdToRemoteId(id)) {
                return;
            }
            this.reconcile(id);
        });
    }

    // a scene such as DialogueRiverwoodIntroScene (quest 0x954d9) can start
    // on BOTH
    // engines when each player arrives; the host's
    // runs its phases over its live actors and relays their lines, faces and
    // idles, while this seat's own copy drives the same actors as puppets with
    // no AI, holds their behavior against the relayed idles, and restarts at
    // the walk-up. Scenes are the host's (no engine system a host client
    // runs is reimplemented here; a guest renders the relay), so a scene
    // the engine plays here on a puppet is stopped (Papyrus Scene.Stop), once
    // per scene and actor until the engine starts it again (the poll re-stops
    // it). A live actor's scene (this seat hosts it) is left alone.
    // ADR-073 step 5a: a scene this seat
    // started is its own, and its claim of the actor promotes the actor here;
    // while that claim is unsent or unanswered the scene plays on
    // (SceneClaimService.holdsScene) and the poll asks again after it.
    // Whether an actor no other game's word holds is walking
    // to a cell this game hosts, by its running package's location (the
    // platform's game-thread snapshot, getPackageDestinationCells), said once
    // per actor and destination. An older platform without the export
    // answers no, and the demote runs as before
    private headsForHostedCell(localId: number, host: HostService): boolean {
        if (host.isOthersLocal(localId) || typeof this.sp.getPackageDestinationCells !== "function") {
            return false;
        }
        const cell = this.sp.getPackageDestinationCells(localId).find((c) => host.hostsCell(c));
        if (cell === undefined) {
            this.walkingHere.delete(localId);
            return false;
        }
        if (this.walkingHere.get(localId) !== cell) {
            this.walkingHere.set(localId, cell);
            logLab("verb:npc-handoff", `keep ${localId.toString(16)} live: its package heads for cell ${cell.toString(16)}, which this game hosts; nothing reported until it stands there`);
        }
        return true;
    }

    // the actors kept live on their way here, by destination
    private readonly walkingHere = new Map<number, number>();

    // A copy the game file ties to a furniture is its engine's to seat at the
    // load (sync/seatWait.ts): while one stands near its linked furniture
    // unseated, within SEAT_WAIT_MS of its first 3D here, the demote waits
    // and its AI runs to seat it; then it is frozen as every copy is, seated
    // or where it stands. One line when the wait starts and one at its end
    private waitsForSeat(localId: number, refr: ObjectReference | null, ac: Actor, now: number): boolean {
        const linked = refr ? refr.getLinkedRef(null) : null;
        const furniture = linked && this.sp.Furniture.from(linked.getBaseObject()) ? linked : null;
        if (!furniture) {
            this.seatWaitSince.delete(localId);
            return false;
        }
        const dx = ac.getPositionX() - furniture.getPositionX();
        const dy = ac.getPositionY() - furniture.getPositionY();
        const dz = ac.getPositionZ() - furniture.getPositionZ();
        const units = Math.sqrt(dx * dx + dy * dy + dz * dz);
        const held = ac.getFurnitureReference();
        const sitState = ac.getSitState();
        const sleepState = ac.getSleepState();
        const isSeated = seated({ sitState, sleepState, furnitureIsLinked: !!held && held.getFormID() === furniture.getFormID(), unitsFromFurniture: units });
        const since = this.seatWaitSince.get(localId);
        const verdict = seatVerdict({ linkedFurniture: true, seated: isSeated, unitsFromFurniture: units, sinceMs: since === undefined ? 0 : now - since });
        // the engine's own furniture and its sleep state beside the sit state: a lying user (a sarcophagus, a bed) reads
        // sit state 0 while its engine holds the furniture, off its origin by more than SEATED_UNITS
        const at = `${units.toFixed(0)} units from furniture ${furniture.getFormID().toString(16)}, sit state ${sitState}, sleep state ${sleepState}, the engine's furniture ${held ? held.getFormID().toString(16) : "none"}`;
        if (verdict === "wait") {
            if (since === undefined) {
                this.seatWaitSince.set(localId, now);
                logLab("verb:npc-handoff", `seat wait ${localId.toString(16)}: its engine seats it at the load (${at}); not frozen until seated or ${SEAT_WAIT_MS} ms`);
            }
            return true;
        }
        if (since !== undefined) {
            this.seatWaitSince.delete(localId);
            logLab("verb:npc-handoff", `seat wait ${localId.toString(16)}: ${isSeated ? `seated after ${now - since} ms` : `not seated within ${SEAT_WAIT_MS} ms`} (${at}); frozen ${isSeated ? "seated" : "where it stands"}`);
        }
        return false;
    }

    // the first 3D here of each copy waiting for its seat
    private readonly seatWaitSince = new Map<number, number>();

    private stopLocalScene(localId: number, ac: Actor): void {
        const scene = ac.getCurrentScene();
        if (!scene || !scene.isPlaying()) {
            this.scenesStopped.delete(localId);
            return;
        }
        const sceneId = scene.getFormID();
        if (this.scenesStopped.get(localId) === sceneId) {
            return;
        }
        if (this.controller.lookupListener(SceneClaimService).holdsScene(localId, sceneId)) {
            return;
        }
        this.scenesStopped.set(localId, sceneId);
        const quest = scene.getOwningQuest();
        const questId = quest ? quest.getFormID() : 0;
        scene.stop();
        logTrace(this, `scene ${sceneId.toString(16)} of quest ${questId ? questId.toString(16) : "none"} stopped on this seat: ${localId.toString(16)} is the host's puppet`);
        // the engine then stops the
        // scene's quest here, a stop that is this seat's own and never the
        // world's, so QuestStageService is told the quest (JS state alone)
        if (questId !== 0) {
            this.controller.emitter.emit("puppetSceneStopped", { quest: questId, scene: sceneId });
        }
    }

    // Whether this game switched the actor's AI off (by its local form id):
    // the native flag, the detours' truth.
    isPuppet(localId: number): boolean {
        return this.sp.isPuppet(localId);
    }

    // Whether the actor is a player's figure or the player's own clone: a
    // server actor whose model carries no NPC base (the server omits base
    // 0x7, PartOne.cpp) or is the clone. A figure is never a puppet: its
    // own game's reports hold it, and its hold (the keep-offset on itself)
    // is an AI package, so a demote leaves it standing where it spawned
    // (a figure demoted at its attach is absent from where the server
    // has its player). Also
    // RelayedActivationService's (rung 5: a relayed entry's presser is
    // another player when it is a figure)
    isFigure(localId: number): boolean {
        // the engine's own answer first: a figure is placed from the player
        // base 0x7 or from a runtime base the appearance made (0xff and
        // above); a server-made copy of a game-file NPC carries that NPC's
        // base. The view's id map below can lag a copy's cellAttach by a
        // tick, and a figure read as a copy would be demoted (and move oddly
        // for the other
        // seat)
        const ac = this.sp.Actor.from(this.sp.Game.getFormEx(localId));
        const base = ac ? ac.getBaseObject() : null;
        if (base) {
            const baseId = base.getFormID();
            if (baseId === 0x7 || baseId >= 0xff000000) {
                return true;
            }
        }
        const remoteId = localIdToRemoteId(localId);
        if (!remoteId) {
            return false;
        }
        const world = this.controller.lookupListener(RemoteServer).getWorldModel();
        const form = world.forms.find((f) => f !== undefined && f.refrId === remoteId);
        if (!form) {
            return false;
        }
        // a player's figure: no base, the player base, or the message's
        // default 0 (every player's CreateActor carries baseId 0)
        return form.isMyClone === true || !form.baseId || form.baseId === 0x7;
    }

    // After a hot reload, once the outgoing client's teardown has run its
    // demotes: each actor the restored hosted set holds that the platform's
    // set lost is set again (HostService.setLostHostedAgain) and reconciled,
    // so a puppet flag the outgoing client put on it is lifted now rather
    // than at the next poll
    afterReload(): void {
        const lost = this.controller.lookupListener(HostService).setLostHostedAgain();
        lost.forEach((id) => this.reconcile(id));
    }

    // The view's two words of before, kept for their callers: a puppet
    // unless the word says otherwise, live by the word.
    ensurePuppet(refr: ObjectReference): void {
        this.reconcile(refr.getFormID(), false);
    }

    ensureLive(refr: ObjectReference, last?: Movement): void {
        this.reconcile(refr.getFormID(), true, last);
    }

    hostedCount(): number {
        return this.puppets.size;
    }

    // An actor whose form the server took back while it was live here (this
    // game left its reach; a disconnect): no word, so not this game's; a
    // puppet if loaded, released to its schedule after the grace if not.
    demoteOnLoss(localId: number): void {
        this.reconcile(localId, false);
    }

    // A stood-up actor (deathService's resurrect) holds at zero again for
    // the server's word: the deferred kill is re-armed on the next pass. The
    // ragdoll settle clock is cleared in reconcile's live path, not here: the
    // resurrect is queued to the main thread and this tick's reconcile still
    // sees the body dead (the guest's
    // body half-up: the release came into the SECOND fall with the clock
    // counting from the first death).
    onResurrected(localId: number): void {
        this.deferredKill.delete(localId);
        // the fate's resurrect runs on the game's main thread at its next UI
        // drain, unordered against this tick (FateApi.cpp
        // resurrectActor: a puppet blocked, a live actor that stood up
        // unblocked, a body the call left dead kept blocked): the dead
        // block's mark is dropped, a later pass reads the body again, and
        // reconcile stands aside while the resurrect is in flight
        this.markLifted(localId);
        this.resurrectInFlightUntil.set(localId, Date.now() + PuppetService.resurrectInFlightMs);
    }

    // deathService.killActor ended the actor's deferred
    // kill for the server's word (endDeferredKill, then Kill or KillSilent),
    // so the record says so ("ended", never "armed" past it) and no pass on
    // a seat that holds at zero arms the hold again over the queued kill or
    // on the body; the word's stand-up (onResurrected) or a pass that finds
    // this seat simulating it clears it, and a later pass arms it as before.
    // Never a player's figure: reconcile leaves a figure before the arm, so
    // the record holds none (killActor's branch for an actor other than the
    // local player reaches figures too)
    deferredKillEnded(localId: number): void {
        if (this.isFigure(localId)) {
            return;
        }
        this.deferredKill.set(localId, "ended");
    }

    // ADR-067 decision 6 (the exclusive container hold): a dead NPC body
    // is the server's
    // container and is activation-blocked like a CONT, on every seat, so its E
    // sends Activate and its loot menu opens on the server's OpenContainer
    // alone (remoteServer's handler). Once per body per load (the mark);
    // never a player's figure (no corpse to the server: IsCorpse excludes an
    // actor created as a player, and a figure is blocked at its spawn anyway,
    // spawnProcess's dealWithRef); never in the tick of a native lift
    // (markLifted: a lift queued in this tick lands after it, on the VM
    // thread's drain for the puppet natives or on the main thread's next UI
    // drain for the fate's resurrect, and would undo the block; two counts
    // of the tick clock rule that tick out, and the resurrect's in-flight
    // window keeps reconcile away). Called at the death's start here, at the server's kill
    // (deathService.killActor) and from reconcile's passes.
    blockDeadBody(localId: number, ac: Actor, why: string): void {
        if (localId === 0x14 || this.deadBlocked.has(localId)) {
            return;
        }
        const lifted = this.liftedAt.get(localId);
        if (lifted !== undefined && this.tick < lifted + 2) {
            return;
        }
        if (this.isFigure(localId)) {
            return;
        }
        ac.blockActivation(true);
        this.deadBlocked.add(localId);
        this.liftedAt.delete(localId);
        logLab("verb:containers", `body ${localId.toString(16)}: activation blocked, the loot is the server's container (${why}; ADR-067 decision 6)`);
    }

    // a native lift of the block in this tick (the promote, the release, the
    // fate's resurrect): the mark comes off and a pass two tick counts on
    // reads the body again
    private markLifted(localId: number): void {
        this.deadBlocked.delete(localId);
        this.liftedAt.set(localId, this.tick);
    }

    // the body is alive: the dead block's mark is dropped; on the seat that
    // hosts it the block itself comes off when this service laid it (the
    // engine's own Resurrect, a necromancer's reanimation: Hooks.cpp
    // HostedResurrect sets the AI alone), as the promote gives a live actor;
    // elsewhere the demote blocks it as a puppet
    private standsAgain(localId: number, ac: Actor, hostedHere: boolean): void {
        this.liftedAt.delete(localId);
        if (!this.deadBlocked.delete(localId)) {
            return;
        }
        if (hostedHere) {
            ac.blockActivation(false);
            logLab("verb:containers", `body ${localId.toString(16)}: stood up on its host's seat, its activation the engine's again`);
        }
    }

    private onDeathStart(e: DeathEvent) {
        const dying = e.actorDying ? this.sp.Actor.from(e.actorDying) : null;
        if (!dying) {
            return;
        }
        const localId = dying.getFormID();
        if (localId === 0x14) {
            return;
        }
        this.seesDeath(localId);
        this.blockDeadBody(localId, dying, "its death started here");
    }

    // Ownership, ADR-063, ADR-073 decision
    // 1: the actor's effects are its host's engine's, which runs them and
    // draws their looks; the host reports the effects whose look its engine
    // keeps (HostedStateService, the platform's ReadEffectLooks: active,
    // neither inactive nor dispelled, a hit shader or a hit effect art, a
    // constant effect or FX Persist), the server records the set on the
    // actor (R2) and relays it with the hosted state, and serves the record
    // to a seat that subscribes later. The last set per actor, by server id;
    // the actor's next pass (the view's update, the poll) plays it
    private onHostedState(event: ConnectionMessage<HostedActorStateMessage>) {
        const remote = this.controller.lookupListener(RemoteServer);
        const i = remote.getIdManager().getId(event.message.idx);
        const form = i >= 0 ? remote.getWorldModel().forms[i] : undefined;
        const refrId = form ? form.refrId : undefined;
        if (refrId) {
            this.noteRelayedTarget(refrId, event.message.combatTarget, remote.getMyRemoteRefrId());
            this.noteRelayedDetection(refrId, event.message.detects, remote.getMyRemoteRefrId());
        }
        const effects = event.message.effects;
        if (!Array.isArray(effects)) {
            return;
        }
        if (!refrId) {
            logTrace(this, `effects: no form here for idx ${event.message.idx}, the record's ${effects.length} effect(s) not kept`);
            return;
        }
        this.recordedEffects.set(refrId, effects.slice());
    }

    // the host's detection of this seat's
    // player by an actor it simulates, handed to the platform's registry, so
    // the engine's RequestDetectionLevel answers it for the puppet and a theft
    // in its view finds a witness in this game's StealAlarm (registry only, so
    // the message's context serves); said when the actor comes to see this
    // player or stops
    private noteRelayedDetection(refrId: number, detects: HostedActorStateMessage["detects"], me: number): void {
        if (!me || !Array.isArray(detects)) {
            return;
        }
        const level = levelFor(detects, me);
        const localId = remoteIdToLocalId(refrId);
        if (level === undefined || !localId) {
            return;
        }
        const api = this.sp as unknown as { setPuppetDetection?: (actorFormId: number, level: number | null) => boolean };
        if (typeof api.setPuppetDetection !== "function") {
            return;
        }
        api.setPuppetDetection(localId, level);
        const saw = (this.relayedDetection.get(refrId) ?? -1000) > 0;
        this.relayedDetection.set(refrId, level);
        if (saw !== level > 0) {
            logLab("verb:guest-witness", `${refrId.toString(16)} ${level > 0 ? "sees" : "no longer sees"} this game's player by its host: level ${level}`);
        }
    }
    private readonly relayedDetection = new Map<number, number>();

    // the host's combat target per actor, by server id, kept
    // while it names anyone (pure JavaScript: this is the message's
    // context). Any change of it lifts a hold; a change to or from this
    // seat's player asks the actor's pass on the next update (the view's
    // update and the poll ask too), which asks for the actor
    // (reconcileFight)
    private noteRelayedTarget(refrId: number, combatTarget: unknown, me: number): void {
        const target = typeof combatTarget === "number" && Number.isFinite(combatTarget) ? combatTarget : 0;
        const before = this.relayedTargets.get(refrId) ?? 0;
        if (target === before) {
            return;
        }
        if (target) {
            this.relayedTargets.set(refrId, target);
        } else {
            this.relayedTargets.delete(refrId);
        }
        this.fightHeldUntil.delete(refrId);
        if (me === 0 || (target !== me && before !== me)) {
            return;
        }
        const localId = remoteIdToLocalId(refrId);
        if (localId) {
            this.controller.once("update", () => this.reconcile(localId));
        }
    }

    // The record's looks on an actor this seat does not host: for each
    // recorded effect, its record's hit shader (MagicEffect.getHitShader,
    // EffectShader.play until stopped) and its hit effect art
    // (MagicEffect.getHitEffectArt, played through TESModPlatform.
    // ApplyArtObject, the engine's own TESObjectREFR::ApplyArtObject, until
    // stopped), each form once; a look whose effects all left the record is
    // stopped (EffectShader.stop, TESModPlatform.StopArtObject). Exactly the
    // record: an actor with none recorded shows none, so an effect the host's
    // engine holds inactive (SunAffectsNPCVampires' burn in a cave, R-V4)
    // shows nowhere. Played again on a new record or a new 3D only.
    private showEffectLooks(localId: number, ac: Actor): void {
        if (!this.effectLooksOn) {
            return;
        }
        const refrId = localIdToRemoteId(localId);
        const want = (refrId ? this.recordedEffects.get(refrId) : undefined) ?? PuppetService.noEffects;
        const shown = this.effectLooks.get(localId);
        if (shown && shown.from === want) {
            return;
        }
        const shaders = new Map<number, EffectShader>();
        const arts = new Map<number, Art>();
        for (const effectId of want) {
            const mgef = this.sp.MagicEffect.from(this.sp.Game.getFormEx(effectId));
            if (!mgef) {
                // ADR-073 decision 7: said once per kind, then counted
                const n = ++this.unresolvedEffects;
                if (n === 1 || (n & (n - 1)) === 0) {
                    logLab("verb:npc-puppet", `effects: ${effectId.toString(16)} on ${localId.toString(16)} is no magic effect in this load order (${n} so far): its look falls through`);
                }
                continue;
            }
            // a
            // hit shader stays only on an effect flagged FX Persist, SKSE's
            // FXPersist 0x00001000 (MagicEffect.psc). Brain Rot's
            // TrapDisDamageMagicka (0x10a251) is a constant effect whose one
            // look is the HealFXS shader without that flag, played here until
            // stopped (-1) while its owner's engine ran it once (assumed,
            // unread: nothing reads a shader on a reference). A constant
            // effect's hit art stays as before
            const shader = mgef.isEffectFlagSet(PuppetService.fxPersist) ? mgef.getHitShader() : null;
            if (shader) {
                shaders.set(shader.getFormID(), shader);
            }
            const art = mgef.getHitEffectArt();
            if (art) {
                arts.set(art.getFormID(), art);
            }
        }
        const id = localId.toString(16);
        const before = shown ?? { from: PuppetService.noEffects, shaders: new Set<number>(), arts: new Set<number>() };
        const now: EffectLooks = { from: want, shaders: new Set<number>(), arts: new Set<number>() };
        let played = 0;
        let stopped = 0;
        try {
            shaders.forEach((shader, shaderId) => {
                now.shaders.add(shaderId);
                if (before.shaders.has(shaderId)) {
                    return;
                }
                // a copy the engine kept across a 3D's reload would stack a
                // second one; a stop of a look not playing does nothing
                shader.stop(ac);
                shader.play(ac, -1);
                ++played;
                logTrace(this, `effects: ${id} plays shader ${shaderId.toString(16)}`);
            });
            arts.forEach((art, artId) => {
                if (before.arts.has(artId)) {
                    now.arts.add(artId);
                    return;
                }
                // a second play of the art replaces this native's first
                // (PapyrusTESModPlatform.cpp ApplyArtObject); false without a 3D
                if (this.sp.callNative("TESModPlatform", "ApplyArtObject", undefined, ac, art, -1) === true) {
                    now.arts.add(artId);
                    ++played;
                    logTrace(this, `effects: ${id} plays art ${artId.toString(16)}`);
                } else {
                    logTrace(this, `effects: ${id} took no art ${artId.toString(16)} (no 3D yet)`);
                }
            });
            before.shaders.forEach((shaderId) => {
                if (!now.shaders.has(shaderId)) {
                    this.sp.EffectShader.from(this.sp.Game.getFormEx(shaderId))?.stop(ac);
                    ++stopped;
                }
            });
            before.arts.forEach((artId) => {
                if (now.arts.has(artId)) {
                    return;
                }
                const art = this.sp.Art.from(this.sp.Game.getFormEx(artId));
                if (art) {
                    this.sp.callNative("TESModPlatform", "StopArtObject", undefined, ac, art);
                    ++stopped;
                }
            });
        } catch (err) {
            logError(this, `effects: the looks on ${id} failed`, err);
        }
        this.effectLooks.set(localId, now);
        if (played > 0 || stopped > 0) {
            logLab("verb:npc-puppet", `effects: ${id} shows the record's ${want.length} effect(s) (${want.length ? want.map((e) => e.toString(16)).join(", ") : "none"}): ${played} look(s) played, ${stopped} stopped, ${now.shaders.size} shader(s) and ${now.arts.size} art(s) on`);
        }
    }

    // every look this seat played on the actor, stopped: its engine draws
    // them from the promote on (the live actor's own effects), or it is gone
    private stopEffectLooks(localId: number, ac: Actor): void {
        const shown = this.effectLooks.get(localId);
        this.effectLooks.delete(localId);
        if (!shown) {
            return;
        }
        try {
            shown.shaders.forEach((shaderId) => {
                this.sp.EffectShader.from(this.sp.Game.getFormEx(shaderId))?.stop(ac);
            });
            shown.arts.forEach((artId) => {
                const art = this.sp.Art.from(this.sp.Game.getFormEx(artId));
                if (art) {
                    this.sp.callNative("TESModPlatform", "StopArtObject", undefined, ac, art);
                }
            });
        } catch (err) {
            logError(this, `effects: stopping the looks on ${localId.toString(16)} failed`, err);
        }
        if (shown.shaders.size > 0 || shown.arts.size > 0) {
            logLab("verb:npc-puppet", `effects: ${localId.toString(16)} is this seat's to run: ${shown.shaders.size} shader(s) and ${shown.arts.size} art(s) of the record stopped, its engine draws its own`);
        }
    }

    private forget(localId: number) {
        this.fightCarry.delete(localId);
        this.deadSeen.delete(localId);
        this.puppets.delete(localId);
        this.effectLooks.delete(localId);
        this.attached.delete(localId);
        this.deferredKill.delete(localId);
        this.unloadedSince.delete(localId);
        this.scenesStopped.delete(localId);
        this.deadFlaggedSince.delete(localId);
        this.deadBlocked.delete(localId);
        this.liftedAt.delete(localId);
    }

    // An actor attaching to a cell is loaded here from this moment, whatever
    // its 3D says (ADR-050 decision 3's "loaded here from the attach"); its
    // state follows from the word.
    private onCellAttach(e: CellAttachDetachEvent) {
        if (!this.enabled || !e.refr) {
            return;
        }
        const ac = this.sp.Actor.from(e.refr);
        if (!ac || ac.getFormID() === 0x14) {
            return;
        }
        const id = ac.getFormID();
        this.attached.add(id);
        this.reconcile(id);
    }

    // A detached reference unloads; its reload is a fresh attach. The flag
    // stays until the grace releases it (an unloaded actor streams nothing
    // from here either way).
    private onCellDetach(e: CellAttachDetachEvent) {
        if (!e.refr) {
            return;
        }
        const id = e.refr.getFormID();
        this.attached.delete(id);
        this.controller.lookupListener(HostService).markHosted(id, false);
        this.reconcile(id);
    }

    // A puppet drafted into combat (a hit, a script's StartCombat; the AI bit
    // gates neither): undone at the first event
    // by the demote again, which is idempotent and stops the combat natively.
    // A puppet never fights (ADR-063): one that fights this seat's player is
    // asked for and runs here (reconcileFight)
    private onCombatState(e: CombatEvent) {
        if (!e.actor || !(e.isCombat || e.isSearching)) {
            return;
        }
        const id = e.actor.getFormID();
        if (!this.sp.isPuppet(id)) {
            return;
        }
        this.sp.setPuppet(id, true);
    }

    // A grant or a release reaches every actor as the server's word per actor
    // (isHostedByOther flipped under its id); each view's update runs
    // reconcile with it, persistent references included. The cell walk that
    // stood here (Cell.getNthRef over the cell's own references) missed them
    // and ran at the message's tick, outside the update
    // (5 promoted of 23, "Game.getFormEx can't
    // be called in this context" 27 times).

    private readonly puppets = new Set<number>();
    // hosted actors held as puppets while another seat's stream owns their body
    // (reconcile): their promote places nothing (sync/hostPuppet.ts)
    private readonly heldForBody = new Set<number>();
    // the host's combat target per actor (by server id, none
    // kept for none); the moment a held ask is free again (by server id);
    // the tick of each promote that carries a fight on this seat's player
    // (carryFight, by local id); the deaths this seat has seen (seesDeath)
    private readonly relayedTargets = new Map<number, number>();
    private readonly fightHeldUntil = new Map<number, number>();
    private readonly fightCarry = new Map<number, number>();
    private readonly deadSeen = new Set<number>();
    // Ownership: the host's recorded effect set per actor, by server id, and
    // the looks playing on each actor this seat does not host, by local id
    private readonly recordedEffects = new Map<number, number[]>();
    private readonly effectLooks = new Map<number, EffectLooks>();
    private static readonly noEffects: number[] = [];
    // MagicEffect.IsEffectFlagSet's FX Persist, SKSE's MagicEffect.psc
    private static readonly fxPersist = 0x00001000;
    // ADR-073 decision 7: recorded effects that are no MGEF here, counted
    private unresolvedEffects = 0;
    private readonly attached = new Set<number>();
    // the deferred kill's state per NPC, by local id, one record agreeing
    // with the engine's: "armed" by reconcile, "ended" by the server's kill
    // (deferredKillEnded), absent never armed, stood up by the word, or
    // simulated here since
    private readonly deferredKill = new Map<number, "armed" | "ended">();
    // the moment a dead puppet was first seen dead here (the flag's settle)
    private readonly deadFlaggedSince = new Map<number, number>();
    private static readonly ragdollSettleMs = 4_000;
    // ADR-067 decision 6: the dead bodies this service has blocked (once per
    // load), the tick of each body's last native lift, and the tick count
    private readonly deadBlocked = new Set<number>();
    private readonly liftedAt = new Map<number, number>();
    private tick = 0;
    private readonly unloadedSince = new Map<number, number>();
    // the scene this seat last stopped on each puppet
    private readonly scenesStopped = new Map<number, number>();
    private lastPoll = 0;
    private static readonly pollMs = 2000;
    // deathService's RESURRECT_INFLIGHT_MS, the window a queued resurrect owns the actor's AI and block
    private static readonly resurrectInFlightMs = 2000;
    private readonly resurrectInFlightUntil = new Map<number, number>();
    // two polls: a 3D the late fate dropped comes back within it (train-47b
    // reloads it), and a walk out of reach is a release either way
    private static readonly releaseGraceMs = 4000;
    // a policy of this client's, not an engine number: an ask after the
    // server's end waits one host poll (HostedStateService's 500 ms) and a
    // second more for the host's own end to run and its state to come back
    private static readonly fightHoldMs = 1500;
    private readonly enabled: boolean;
    private readonly engineDeaths: boolean;
    private readonly effectLooksOn: boolean;
}
