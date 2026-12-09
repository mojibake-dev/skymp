// TODO: refactor this out
import { localIdToRemoteId } from "../../view/worldViewMisc";

// @ts-expect-error (TODO: Remove in 2.10.0)
import { SpellCastEvent, Actor, printConsole, Game, getAnimationVariablesFromActor, ActorAnimationVariables, SpellType, SlotType, EquippedItemType } from 'skyrimPlatform'
import { Spell, MagicEffect } from 'skyrimPlatform';
import { ClientListener, CombinedController, Sp } from './clientListener';
import { HostService } from './hostService';
import { logLab, logTrace } from '../../logging';
import { landsOnItsTarget } from "../../sync/spellDelivery";

import { MsgType } from "../../messages";
import { noSpellLaunch, SpellCastMsgData, SpellCastMessage } from "../messages/spellCastMessage";
import { UpdateAnimVariablesMessageMsgData } from "../messages/updateAnimVariablesMessage";

// a hosted actor's spell launch waiting for its cast event (onHostedSpellLaunch)
interface PendingHostedLaunch {
    casterLocal: number;
    spell: number;
    castingSource: number;
    originX: number;
    originY: number;
    originZ: number;
    angleX: number;
    angleZ: number;
    at: number;
    waited: number;
    // the launch against the stream its caster's cast event reported in the
    // launch's hand (noteStreamLaunch), as it came: how long that stream had
    // been silent, or null when that hand holds no reported stream of the
    // spell (none ever opened, an end closed it, or the cast there is no
    // stream: fire-and-forget, or another spell)
    streamSilentMs: number | null;
}

// a hosted caster's cast its cast event reported, by hand (onSpellCast): the
// event's message, whether the cast is a stream (a concentration spell, whose
// engine relaunches its beam while the hand holds it), when the stream
// last gave news here (its event, then each launch of it in that hand), and
// whether a launch of it has come (a stream that launches falls silent when
// it ends; one that never launches, a self stream, gives no news after its
// event)
interface ReportedHandCast {
    msg: SpellCastMsgData;
    stream: boolean;
    newsAt: number;
    launched: boolean;
}

// a hosted caster's projectile cast event held for its launch (onSpellCast):
// the event's message as built in its handler, and when the event came
interface HeldHostedCast {
    casterLocal: number;
    msg: SpellCastMsgData;
    at: number;
}

export class MagicSyncService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        this.controller.on("update", () => this.onUpdate());
        this.controller.on("spellCast", (e) => this.onSpellCast(e));
        // the engine's own launch of the
        // player's spell projectiles (the fork's projectileLaunched event:
        // Projectile::Launch's LaunchData), kept for the target-location cast
        // that goes with one. A target-location effect is launched at the
        // point the caster's game picked along its aim (assumed), and a figure in
        // another game has no aim to pick one with, so the cast carries it,
        // as a bow shot carries its arrow's launch (playerBowShotService)
        this.controller.on("projectileLaunched", (e) => this.onProjectileLaunched(e));
        this.controller.on("projectileFlight", (e) => this.onProjectileFlight(e));
        // the rune's glyph on the observer:
        // the engine's decal placement for the player's own target-location
        // launch (the fork's runeDecal: the projectile's base, the pick's
        // unit normal, the surface's material), kept beside the launch so
        // the cast carries the surface and each observer's game places the
        // same glyph after its relayed launch
        this.controller.on("runeDecal", (e) => this.onRuneDecal(e));
        // and the point a target-location cast with no projectile placed its
        // explosion at (the fork's areaEffectPlaced, the engine's placer
        // 34413): carried as
        // the cast's launch too, angles zero, so the observer places the
        // same explosion there (remoteServer placeAreaEffect)
        this.controller.on("areaEffectPlaced", (e) => this.onAreaEffectPlaced(e));
        this.controller.on("update", () => this.onUpdateCasts());
        this.controller.on("actionPerformed", (e) => this.onHostedAction(e));

        const self = this;


        this.sp.hooks.sendAnimationEvent.add({
            enter: (ctx) => { },
            leave: (ctx) => {
                self.onSendAnimationEventLeave(ctx);
            }
        }, this.playerId, this.playerId);
    }

    private onUpdate() {
        if (this.isAnyMagicStuffEquiped() === false) {
            return;
        }

        if (Date.now() - this.lastSendUpdateAnimationVariables <= this.sendUpdateAnimationVariablesRateMs) {
            return;
        }

        this.lastSendUpdateAnimationVariables = Date.now();

        this.controller.once('update', () => {
            const ac = Game.getPlayer();

            if (!ac) {
                return;
            }

            const animVariables = this.getAnimationVariablesFromActorConverted(ac.getFormID());

            this.controller.emitter.emit("sendMessage", {
                message: { t: MsgType.UpdateAnimVariables, data: this.getUpdateAnimVariablesEventData(ac, animVariables) },
                reliability: "reliable"
            });
        });

    }

    private onSpellCast(event: SpellCastEvent) {
        // a figure's cast in this game (the
        // relay's castSpellImmediate) raises this event too, and the server
        // refused each as a cast this player may not make; only the player's
        // own and its hosted actors' go out
        const casterId = event.caster.getFormID();
        if (casterId !== this.playerId && !this.isHostedByMe(casterId)) {
            return;
        }
        const isInterruptCast = false;

        const msg: SpellCastMsgData = this.getSpellCastEventData(event, isInterruptCast);

        // the player's own target-location
        // cast waits a few updates for its launch when the engine's launch
        // event has not come yet (both come at the release; their order is
        // not relied on), then goes with the launch or without; a
        // fire-and-forget projectile aimed or at an actor waits
        // the same way, and for the projectile's flight after its launch, so
        // the other games' figures launch it from the caster's own origin
        // with the projectile's own angles, as arrows fly (the aim parity
        // row); every other cast goes at once, as before
        if (casterId === this.playerId && (MagicSyncService.launchesAtTargetLocation(event.spell) || MagicSyncService.launchesAProjectile(event.spell))) {
            this.pendingCasts.push({ msg, waited: 0 });
            this.flushCasts(false);
        } else {
            // a hosted caster's cast its launch reported moments ago (the
            // creature path below): the event's report would double it
            const key = casterId !== this.playerId ? MagicSyncService.castKey(casterId, msg.spell) : null;
            const launchAt = key ? this.hostedLaunchCasts.get(key) : undefined;
            if (key && launchAt !== undefined && Date.now() - launchAt <= MagicSyncService.launchMatchMs) {
                logTrace(this, `hosted cast ${msg.spell.toString(16)} by ${casterId.toString(16)}: reported from its launch already`);
            } else if (key && (MagicSyncService.launchesAtTargetLocation(event.spell) || MagicSyncService.launchesAProjectile(event.spell))) {
                // the 3i lay: "yes 1 firebolt, but they dont land in
                // the same place. our marksman bug of old". The event came
                // first at every cast, so this branch sent the cast with no
                // launch and the launch a tick later was dropped as reported
                // (flushHostedLaunches); the watcher's puppet then launched
                // from its own pose. A hosted caster's projectile cast is held
                // for its launch up to launchMatchMs instead, as the player's
                // own waits (pendingCasts above), and goes as one message with
                // the launch's geometry (mergeHeldHostedCasts); with no launch
                // by then it goes as before. Self and touch casts keep the
                // immediate send below
                this.heldHostedCasts.push({ casterLocal: casterId, msg, at: Date.now() });
                this.mergeHeldHostedCasts();
            } else {
                this.sendCast(msg);
            }
            if (key) {
                this.hostedEventCasts.set(key, Date.now());
            }
            // a hosted caster's
            // end comes through its action stream (the hand's equipped event,
            // actionPerformed), not the player's own graph hook below; a
            // stream's launches in that hand are withheld while it is open
            // (streamDrop's "open")
            if (casterId !== this.playerId) {
                let byHand = this.lastHostedCastByHand.get(casterId);
                if (!byHand) {
                    byHand = new Map<number, ReportedHandCast>();
                    this.lastHostedCastByHand.set(casterId, byHand);
                }
                byHand.set(msg.castingSource, { msg, stream: MagicSyncService.isConcentration(event.spell), newsAt: Date.now(), launched: false });
            }
        }

        // the stop below hooks the player's
        // own graph only, so only the player's own casts wait for one, a hand
        // each (MagicSystem::CastingSource, CommonLibSSE-NG
        // include/RE/M/MagicSystem.h:23-29: 0 left, 1 right). One slot for
        // every caster let a figure's cast in this game (castSpellImmediate)
        // or the other hand's take the player's stop.
        if (event.caster.getFormID() === this.playerId) {
            this.lastCastByHand.set(msg.castingSource, msg);
        }
    }

    private onSendAnimationEventLeave(ctx: { animEventName: string, animationSucceeded: boolean }) {
        const hand = this.handOfEquippedAnim(ctx.animEventName);
        if (hand === null) {
            return;
        }

        // the hand's cast is read on the next update,
        // not here. The platform now serves a hook's leave inside a script
        // function's wait, partway through an update (events.md), where it
        // used to wait for the update's end; onSpellCast runs in the update's
        // tasks and sets lastCastByHand only after its own natives, so an end
        // that landed in that window would find no cast and send no end (a
        // figure that keeps casting on the other seats;
        // assumed: a tapped cast's report and its end can
        // share one update, as AnimationSource's note says a start and a
        // release share a frame). The next update's read comes after every
        // write of the update the leave landed in, as the old order's did,
        // and the end goes on that same update, as before
        this.controller.once('update', () => {
            const cast = this.lastCastByHand.get(hand);
            if (!cast) {
                return;
            }
            this.lastCastByHand.delete(hand);
            // a cast goes before its end: one still waiting for its launch
            // goes now, with the launch or without
            this.flushCasts(true);
            // the player's own graph: its server id has no figure in its own
            // game, so remoteIdToLocalId(caster) answered 0 and the stop died
            // reading 0's variables
            const msg: SpellCastMsgData = {
                ...cast,
                // an end launches nothing
                ...noSpellLaunch,
                interruptCast: true,
                actorAnimationVariables: this.getAnimationVariablesFromActorConverted(this.playerId),
            };

            this.sendCast(msg);
        });

    }

    private sendCast(msg: SpellCastMsgData) {
        this.controller.emitter.emit("sendMessage", {
            message: { t: MsgType.SpellCast, data: msg },
            reliability: "reliable"
        });
    }

    private onProjectileLaunched(e: { shooter: number; projectile: number; ammo: number; spell: number; castingSource: number; originX: number; originY: number; originZ: number; angleX: number; angleZ: number }) {
        if (e.shooter !== this.playerId && e.spell && !e.ammo) {
            // a hosted actor's spell launch (the native hook admits the hosted
            // set): its natives wait for the update tick, the launch event's
            // context refusing them (playerBowShotService's hosted
            // branch). The puppet count below reads the native flag, so it
            // waits with them
            this.controller.once("update", () => {
                this.countPuppetLaunch(e.shooter, e.spell);
                this.onHostedSpellLaunch(e);
            });
            return;
        }
        if (e.shooter !== this.playerId || !e.spell || e.ammo) {
            return; // not the player's own spell (an arrow has its ammo)
        }
        this.noteLaunch(e.spell, e.originX, e.originY, e.originZ, e.angleX, e.angleZ, e.projectile);
    }

    // a flame atronach's case: the
    // host's engine launched a hosted creature's bolt and
    // no spellCast event reported the cast (which engine event a creature's
    // graph raises is the Dynamic plan's read), so nothing reached the
    // server, the watcher's puppet cast nothing and the bolt's hits were
    // refused. The launch itself names the caster, the spell, the hand and
    // the bolt's origin and angles (Projectile::Launch's LaunchData, the
    // fork's projectileLaunched), so a hosted caster's cast is reported from
    // its launch when no cast event claims it within the match window: the
    // bow relay's shape (playerBowShotService.onHostedLaunch). An event that
    // comes first makes the launch's report redundant; one that comes after
    // is dropped the same way (onSpellCast). A creature's end never comes
    // (creatures ride the event relay, not the action stream), and a bolt
    // needs none
    private onHostedSpellLaunch(e: { shooter: number; spell: number; castingSource: number; originX: number; originY: number; originZ: number; angleX: number; angleZ: number }) {
        if (!this.isHostedByMe(e.shooter)) {
            return;
        }
        const at = Date.now();
        this.pendingHostedLaunches.push({
            casterLocal: e.shooter, spell: e.spell, castingSource: e.castingSource,
            originX: e.originX, originY: e.originY, originZ: e.originZ, angleX: e.angleX, angleZ: e.angleZ,
            at, waited: 0,
            streamSilentMs: this.noteStreamLaunch(e.shooter, e.spell, MagicSyncService.launchHand(e.castingSource), at),
        });
        this.flushHostedLaunches();
    }

    // a launch of the stream its
    // caster's cast event reported in that hand (the same spell, a
    // concentration cast) is that stream's news; answers how long the stream
    // had been silent before it, and makes the launch its latest news. null:
    // the hand holds no such stream, so the launch is no re-report of one
    private noteStreamLaunch(casterLocal: number, spell: number, hand: number, at: number): number | null {
        const reported = this.lastHostedCastByHand.get(casterLocal)?.get(hand);
        if (!reported || !reported.stream || reported.msg.spell !== spell) {
            return null;
        }
        const silentMs = at - reported.newsAt;
        reported.newsAt = at;
        reported.launched = true;
        return silentMs;
    }

    // the hosted launches waiting for a cast event: one held for this launch
    // takes its geometry and goes (mergeHeldHostedCasts); one that came
    // within the match window makes the launch's report redundant; a launch
    // that has waited launchWaitUpdates updates goes as the cast, unless its
    // caster's event cast of the spell ended after the launch or within
    // launchMatchMs before it, or the launch came while that cast's stream
    // in its hand was open (streamDrop). A held cast whose window closed
    // with no launch goes as the event reported it
    private flushHostedLaunches() {
        const now = Date.now();
        [this.hostedEventCasts, this.hostedLaunchCasts, this.hostedCastEnds].forEach((kept) => {
            const stale: string[] = [];
            kept.forEach((at, key) => {
                if (now - at > MagicSyncService.hostedCastsKeptMs) {
                    stale.push(key);
                }
            });
            stale.forEach((key) => kept.delete(key));
        });
        this.mergeHeldHostedCasts();
        const keep: PendingHostedLaunch[] = [];
        for (const pending of this.pendingHostedLaunches) {
            const key = MagicSyncService.castKey(pending.casterLocal, pending.spell);
            const eventAt = this.hostedEventCasts.get(key);
            if (eventAt !== undefined && Math.abs(eventAt - pending.at) <= MagicSyncService.launchMatchMs) {
                logTrace(this, `hosted launch of ${pending.spell.toString(16)} by ${pending.casterLocal.toString(16)}: its cast event reported it`);
                continue;
            }
            if (pending.waited < MagicSyncService.launchWaitUpdates) {
                pending.waited++;
                keep.push(pending);
                continue;
            }
            const drop = this.streamDrop(pending, key);
            if (drop !== null) {
                this.sayHostedLaunch(drop, pending);
                continue;
            }
            this.sendHostedLaunchCast(pending);
        }
        this.pendingHostedLaunches = keep;
        const stillHeld: HeldHostedCast[] = [];
        for (const held of this.heldHostedCasts) {
            if (now - held.at > MagicSyncService.launchMatchMs) {
                this.sendCast(held.msg);
                logTrace(this, `hosted cast ${held.msg.spell.toString(16)} by ${held.casterLocal.toString(16)}: no launch within the window, sent from its event`);
            } else {
                stillHeld.push(held);
            }
        }
        this.heldHostedCasts = stillHeld;
    }

    // the held cast events paired with the pending launches of the same
    // caster and spell within launchMatchMs: each pair goes as one message,
    // the event's cast with the launch's geometry (the shape the player's own
    // flushCasts sends), so the watcher launches the bolt where the host's
    // engine did. Called from both sides, so either order pairs: the event's
    // handler holds and pairs at once with a launch already waiting (its data
    // read on its own update tick), and a launch pairs on that tick
    // with an event held before it. The merged message needs no native: the
    // event's message was built in its handler and the launch is numbers
    private mergeHeldHostedCasts() {
        if (this.heldHostedCasts.length === 0 || this.pendingHostedLaunches.length === 0) {
            return;
        }
        const launchesLeft: PendingHostedLaunch[] = [];
        for (const pending of this.pendingHostedLaunches) {
            const i = this.heldHostedCasts.findIndex((held) => held.casterLocal === pending.casterLocal
                && held.msg.spell === pending.spell && Math.abs(held.at - pending.at) <= MagicSyncService.launchMatchMs);
            if (i < 0) {
                launchesLeft.push(pending);
                continue;
            }
            this.sendHeldHostedCast(this.heldHostedCasts.splice(i, 1)[0], pending);
        }
        this.pendingHostedLaunches = launchesLeft;
    }

    // a hosted caster's spell hit goes behind its cast,
    // as the player's own does (HitService.sendSpellHit, two updates behind).
    // A cast event held for its launch (onSpellCast's projectile branch, up
    // to launchMatchMs) whose own hit comes first goes now, ahead of the hit
    // on the one reliable channel: with the launch's geometry when a launch
    // of it is waiting (mergeHeldHostedCasts), else as its event reported
    // it. A necromancer's Reanimate Corpse
    // (0xcab65) at a body 315 units away hit in its cast's frame and
    // launched nothing this game saw, so its hit
    // reached the server 438 ms ahead of its cast and was refused
    // (E_SPELL_NO_CAST), and no command, no
    // thrall, was recorded. HitService calls this two updates after the hit
    // (its due queue, the player's sendSpellHit delay), since the engine can
    // raise the hit ahead of the cast event in one frame, so the event's cast
    // is held by then
    flushHeldHostedCastBeforeHit(casterLocal: number, spell: number) {
        this.mergeHeldHostedCasts();
        const i = this.heldHostedCasts.findIndex((held) => held.casterLocal === casterLocal && held.msg.spell === spell);
        if (i >= 0) {
            const held = this.heldHostedCasts.splice(i, 1)[0];
            this.sendCast(held.msg);
            logTrace(this, `hosted cast ${spell.toString(16)} by ${casterLocal.toString(16)}: its hit came within the launch's window, sent from its event ahead of the hit`);
            return;
        }
        this.flushPendingLaunchBeforeHit(casterLocal, spell);
    }

    // A cast that comes as its launch alone (a hosted creature's shout raises
    // the projectile's launch and no cast event) waits launchWaitUpdates
    // updates for its cast event, longer than its hit waits
    // (HitService.spellHitDelayUpdates), so its hit reached the server first
    // and was refused (E_SPELL_NO_CAST). At the hit's turn the launch takes
    // the outcome flushHostedLaunches would give it, without the rest of its
    // wait: a cast event of it already sent leaves nothing to send, a stream's
    // open or ended hand withholds it, else it goes now as its cast, ahead of
    // the hit on the one ordered channel
    private flushPendingLaunchBeforeHit(casterLocal: number, spell: number) {
        const j = this.pendingHostedLaunches.findIndex((pending) => pending.casterLocal === casterLocal && pending.spell === spell);
        if (j < 0) {
            return;
        }
        const pending = this.pendingHostedLaunches[j];
        const key = MagicSyncService.castKey(casterLocal, spell);
        const eventAt = this.hostedEventCasts.get(key);
        if (eventAt !== undefined && Math.abs(eventAt - pending.at) <= MagicSyncService.launchMatchMs) {
            return;
        }
        this.pendingHostedLaunches.splice(j, 1);
        const drop = this.streamDrop(pending, key);
        if (drop !== null) {
            this.sayHostedLaunch(drop, pending);
            return;
        }
        this.sendHostedLaunchCast(pending);
        logTrace(this, `hosted launch of ${spell.toString(16)} by ${casterLocal.toString(16)}: its hit came before its wait for a cast event ended, sent as its cast ahead of the hit`);
    }

    private sendHeldHostedCast(held: HeldHostedCast, launch: PendingHostedLaunch) {
        const launchOk = [launch.originX, launch.originY, launch.originZ, launch.angleX, launch.angleZ].every((v) => Number.isFinite(v));
        if (!launchOk) {
            // a launch the wire would refuse (E_VAL_NONFINITE) attaches
            // nothing; the event's cast goes as before
            this.sendCast(held.msg);
            logTrace(this, `hosted cast ${held.msg.spell.toString(16)} by ${held.casterLocal.toString(16)}: its launch not finite, sent from its event`);
            return;
        }
        this.sendCast({
            ...held.msg,
            hasLaunch: true,
            originX: launch.originX,
            originY: launch.originY,
            originZ: launch.originZ,
            launchAngleX: MagicSyncService.pitch(launch.angleX),
            launchAngleZ: launch.angleZ,
        });
        logTrace(this, `hosted cast ${held.msg.spell.toString(16)} by ${held.casterLocal.toString(16)}: the launch's geometry attached`);
    }

    // A drain beam lingering on the watcher: a
    // hosted caster's stream is reported by its cast event, and a launch held
    // for launchWaitUpdates that went out after the stream's end (target 0)
    // read on the server as a new cast (casts::continues: a new stream always
    // follows an end), which no end ever followed, since a launch-sourced cast
    // never enters lastHostedCastByHand: the watcher's puppet kept launching
    // past the host's last launch.
    // have an end sent after the launch, or within launchMatchMs before it
    // ("ended": the stream's last launch, held past its end), is dropped. Only
    // a launch whose hold spans the end reaches the test, so the bound is one
    // sided: a hitch over 400 ms, or a rate under 15 fps, between the launch
    // and the end no longer lets it out as a new cast
    // (launchWaitUpdates counts flushes, not time).
    //
    // stream 5: a launch that came
    // while its caster's reported stream in that hand was open ("open") is
    // withheld too. Its report only re-reported the stream (canon's
    // casts::continues folds it, R-V5's read: 88 reports, 16 relayed), about
    // 6.5 a second against the cast budget's refill of 4, and one stream's
    // re-reports spent the budget the stream's end needed (the edge's
    // E_VAL_RATE, the likely loss of 032536's one end). The stream was
    // reported once by its cast event and is ended once by the hand's
    // equipped event (onHostedAction), the shape of the player's own stream,
    // which sends no re-report. Open means, as the launch came: its hand holds
    // the cast its event reported (lastHostedCastByHand), of the launch's
    // spell, a concentration cast, with no end since, and the stream's last
    // news (its event, or its last launch in that hand) within
    // streamHoleMs, the server's own stream hole (casts::HOLE_MS). The
    // hole closes a stream no event ends: a creature's, which raises no
    // equipped event, and a weapon-and-drain NPC's that its power attack
    // cut (7 of 032536's 8 streams), so a launch after the hole ("lapsed",
    // its line at the send) reports a new stream as before, and its next
    // launches are that stream's news. A fire-and-forget cast is no stream
    // (every launch is a cast of its own), so the flame atronach's Firebolt
    // after one event cast is never withheld (an open
    // test without the hole and the cast's
    // kind would withhold it). A caster with no stream reported in that hand (a
    // creature whose cast event never comes, a launch-sourced cast) has its
    // launches go as before, and so does every launch after an end
    private streamDrop(pending: PendingHostedLaunch, key: string): "ended" | "open" | null {
        const endedAt = this.hostedCastEnds.get(key);
        if (endedAt !== undefined && pending.at <= endedAt + MagicSyncService.launchMatchMs) {
            return "ended";
        }
        if (pending.streamSilentMs !== null && pending.streamSilentMs <= MagicSyncService.streamHoleMs) {
            return "open";
        }
        return null;
    }

    // a held launch's line, said in full at its kind's first and then as the
    // kind's count at the 2nd, 4th, 8th and so on (ADR-073 decision 7):
    // "ended" and "open" not sent, "lapsed" sent as a new stream's cast
    private sayHostedLaunch(kind: "ended" | "open" | "lapsed", pending: PendingHostedLaunch) {
        const n = (this.launchNotes.get(kind) ?? 0) + 1;
        this.launchNotes.set(kind, n);
        if ((n & (n - 1)) !== 0) {
            return;
        }
        const of = `hosted launch of ${pending.spell.toString(16)} by ${pending.casterLocal.toString(16)}`;
        const hand = MagicSyncService.launchHand(pending.castingSource);
        const hole = MagicSyncService.streamHoleMs;
        if (kind === "ended") {
            const head = `${of} dropped (ended)`;
            const why = `its caster's event cast of the spell ended after the launch or within ${MagicSyncService.launchMatchMs} ms before it, a late launch of the ended stream`;
            logTrace(this, n === 1 ? `${head}: ${why}` : `${head}: ${n} launch(es) dropped as ended so far`);
        } else if (kind === "open") {
            const head = `${of} hand ${hand} withheld (open)`;
            const why = `the stream its cast event reported in that hand was open (no end sent, its last news ${pending.streamSilentMs} ms before, within the ${hole} ms hole), so the launch would only re-report it`;
            logTrace(this, n === 1 ? `${head}: ${why}` : `${head}: ${n} launch(es) withheld as open so far`);
        } else {
            const head = `${of} hand ${hand} sent (lapsed)`;
            const why = `the stream its cast event reported in that hand was silent ${pending.streamSilentMs} ms, past the ${hole} ms hole, with no end sent, so it is taken as closed and the launch reports a new stream`;
            logTrace(this, n === 1 ? `${head}: ${why}` : `${head}: ${n} launch(es) sent as lapsed so far`);
        }
    }

    // a launch's hand: its casting source (MagicSystem::CastingSource, 0 left
    // to 3 instant, the validator's range); the right hand when it names none
    private static launchHand(castingSource: number): number {
        return castingSource >= 0 && castingSource <= 3 ? castingSource : 1;
    }

    private sendHostedLaunchCast(pending: PendingHostedLaunch) {
        const remoteId = localIdToRemoteId(pending.casterLocal, true);
        if (!remoteId) {
            logTrace(this, `hosted launch of ${pending.spell.toString(16)} by ${pending.casterLocal.toString(16)} dropped: no remote id`);
            return;
        }
        const hand = MagicSyncService.launchHand(pending.castingSource);
        const launchOk = [pending.originX, pending.originY, pending.originZ, pending.angleX, pending.angleZ].every((v) => Number.isFinite(v));
        const msg: SpellCastMsgData = {
            caster: remoteId,
            target: 0,
            spell: pending.spell,
            interruptCast: false,
            isDualCasting: false,
            castingSource: hand,
            aimAngle: MagicSyncService.pitch(pending.angleX),
            aimHeading: Number.isFinite(pending.angleZ) ? pending.angleZ : 0,
            hasLaunch: launchOk,
            originX: launchOk ? pending.originX : 0,
            originY: launchOk ? pending.originY : 0,
            originZ: launchOk ? pending.originZ : 0,
            launchAngleX: launchOk ? MagicSyncService.pitch(pending.angleX) : 0,
            launchAngleZ: launchOk ? pending.angleZ : 0,
            // a creature's graph gives none (the master behaviour's alone are
            // read); the other games' puppets cast with their own set
            actorAnimationVariables: this.getAnimationVariablesFromActorConverted(pending.casterLocal),
        };
        this.sendCast(msg);
        this.hostedLaunchCasts.set(MagicSyncService.castKey(pending.casterLocal, pending.spell), Date.now());
        logTrace(this, `hosted cast from its launch: ${remoteId.toString(16)} casts ${pending.spell.toString(16)} hand ${hand}${launchOk ? "" : ", no launch"}`);
        if (pending.streamSilentMs !== null) {
            // its hand's reported stream fell silent past the hole with no
            // end: closed, and this launch's cast is a new stream's
            // (streamDrop)
            this.sayHostedLaunch("lapsed", pending);
        }
    }

    private static castKey(casterLocal: number, spell: number): string {
        return `${casterLocal}:${spell}`;
    }

    // the projectile's flight as it starts (the fork's projectileFlight,
    // raised for a spell's projectiles too): its angles after the
    // engine's first update, which the bow service prefers for an arrow
    // (playerBowShotService); kept for the cast that waits on it
    private onProjectileFlight(e: { shooter: number; ammo: number; spell: number; x: number; y: number; z: number; angleX: number; angleZ: number }) {
        if (e.shooter !== this.playerId || !e.spell || e.ammo) {
            return;
        }
        const now = Date.now();
        this.flights = this.flights.filter((f) => now - f.at <= MagicSyncService.launchMatchMs);
        this.flights.push({ at: now, spell: e.spell, x: e.x, y: e.y, z: e.z, angleX: e.angleX, angleZ: e.angleZ });
        if (this.flights.length > MagicSyncService.launchesKept) {
            this.flights.shift();
        }
        this.flushCasts(false);
    }

    private onAreaEffectPlaced(e: { spell: number; x: number; y: number; z: number }) {
        if (!e.spell) {
            return;
        }
        this.noteLaunch(e.spell, e.x, e.y, e.z, 0, 0);
    }

    private onRuneDecal(e: { projectile: number; originX: number; originY: number; originZ: number; normalX: number; normalY: number; normalZ: number; materialId: number }) {
        const now = Date.now();
        this.decals = this.decals.filter((d) => now - d.at <= MagicSyncService.launchMatchMs);
        this.decals.push({ at: now, projectile: e.projectile, normalX: e.normalX, normalY: e.normalY, normalZ: e.normalZ, materialId: e.materialId });
        if (this.decals.length > MagicSyncService.launchesKept) {
            this.decals.shift();
        }
        this.flushCasts(false);
    }

    private noteLaunch(spell: number, originX: number, originY: number, originZ: number, angleX: number, angleZ: number, projectile = 0) {
        const now = Date.now();
        this.launches = this.launches.filter((l) => now - l.at <= MagicSyncService.launchMatchMs);
        this.launches.push({ at: now, spell, originX, originY, originZ, angleX, angleZ, projectile });
        if (this.launches.length > MagicSyncService.launchesKept) {
            this.launches.shift();
        }
        this.flushCasts(false);
    }

    private onUpdateCasts() {
        for (const pending of this.pendingCasts) {
            pending.waited++;
        }
        this.flushCasts(false);
        if (this.pendingHostedLaunches.length > 0 || this.heldHostedCasts.length > 0 || this.hostedEventCasts.size > 0 || this.hostedLaunchCasts.size > 0) {
            this.flushHostedLaunches();
        }
        if (this.lastHostedCastByHand.size > 0) {
            this.endSilentHostedStreams(Date.now());
        }
    }

    // A hosted stream no equipped event ends: a creature's, whose graph is
    // not the master behaviour's, so its actions never reach the action
    // stream (onHostedAction), and a stream a power attack cut. Its launches
    // stop when the host's engine ends it, so once a stream that launched has
    // been silent past streamHoleMs, the server's own stream hole
    // (casts::HOLE_MS, which already counts it closed for its hits), its end
    // goes as an equipped event's would, so the other games' copies stop the
    // beam the host's engine stopped. A stream that never launched (a self
    // stream) gives no news to fall silent, so it is left to its equipped
    // event
    private endSilentHostedStreams(now: number) {
        this.lastHostedCastByHand.forEach((byHand, actorId) => {
            byHand.forEach((reported, hand) => {
                const silentMs = now - reported.newsAt;
                if (!reported.stream || !reported.launched || silentMs <= MagicSyncService.streamHoleMs) {
                    return;
                }
                byHand.delete(hand);
                this.sendHostedCastEnd(actorId, hand, reported.msg, `its launches silent ${silentMs} ms, past the ${MagicSyncService.streamHoleMs} ms hole`);
            });
            if (byHand.size === 0) {
                this.lastHostedCastByHand.delete(actorId);
            }
        });
    }

    // Sends the waiting casts in the order they were made: each with the
    // first launch of its spell seen within launchMatchMs (and, for a launch
    // with a projectile, that projectile's flight: the origin is the
    // launch's, the angles the flight's, the bow service's rule), or without
    // once it has waited launchWaitUpdates updates, or at once when `force`
    // (its end is going). A cast that still waits holds the ones after it
    private flushCasts(force: boolean) {
        const now = Date.now();
        while (this.pendingCasts.length > 0) {
            const pending = this.pendingCasts[0];
            const i = this.launches.findIndex((l) => l.spell === pending.msg.spell && now - l.at <= MagicSyncService.launchMatchMs);
            const f = this.flights.findIndex((l) => l.spell === pending.msg.spell && now - l.at <= MagicSyncService.launchMatchMs);
            const flightWanted = i >= 0 && this.launches[i].projectile !== 0 && f < 0;
            if ((i < 0 || flightWanted) && !force && pending.waited < MagicSyncService.launchWaitUpdates) {
                return;
            }
            this.pendingCasts.shift();
            const launch = i < 0 ? null : this.launches.splice(i, 1)[0];
            const flight = f < 0 ? null : this.flights.splice(f, 1)[0];
            // the flight's position and angles when seen, the launch's otherwise:
            // a spell's bolt sits 2.5 to 34 units from the Launch call's origin
            // at its first update in the caster's own game (up in first person,
            // right and forward in third), where an arrow sits on its origin
            // exactly,
            // so the figure that launched from the Launch origin flew a parallel
            // path that far off; the bolt's own first position is where it is
            const origin = flight ? { x: flight.x, y: flight.y, z: flight.z }
                : launch ? { x: launch.originX, y: launch.originY, z: launch.originZ } : null;
            const angles = flight ? { x: flight.angleX, z: flight.angleZ }
                : launch ? { x: launch.angleX, z: launch.angleZ } : null;
            const withLaunch = !!origin && !!angles && Number.isFinite(origin.x) && Number.isFinite(origin.y) && Number.isFinite(origin.z)
                && Number.isFinite(angles.x) && Number.isFinite(angles.z);
            if (withLaunch && origin && angles) {
                // the launch's surface: the decal the engine placed for this
                // projectile within the match window (a target-location cast's
                // glyph), unitized by the hook; none for a bolt
                const d = launch && launch.projectile !== 0
                    ? this.decals.findIndex((x) => x.projectile === launch.projectile && now - x.at <= MagicSyncService.launchMatchMs)
                    : -1;
                const decal = d < 0 ? undefined : this.decals.splice(d, 1)[0];
                this.sendCast({
                    ...pending.msg,
                    hasLaunch: true,
                    originX: origin.x,
                    originY: origin.y,
                    originZ: origin.z,
                    launchAngleX: MagicSyncService.pitch(angles.x),
                    launchAngleZ: angles.z,
                    ...(decal ? { decal: { normalX: decal.normalX, normalY: decal.normalY, normalZ: decal.normalZ, materialId: decal.materialId } } : {}),
                });
                if (decal) {
                    logTrace(this, "cast sent with its launch's surface", "spell", pending.msg.spell.toString(16), "material", decal.materialId.toString(16));
                }
                if (!flight && launch && launch.projectile !== 0) {
                    logTrace(this, "cast sent with its launch's angles (no flight seen)", "spell", pending.msg.spell.toString(16));
                }
            } else {
                this.sendCast(pending.msg);
                logTrace(this, "cast sent without its launch:", launch || flight ? "launch not finite" : "no launch seen", "spell", pending.msg.spell.toString(16), "after", pending.waited, "updates");
            }
        }
    }

    // A spell the engine launches at a target location: one of its effects
    // is delivered there (MagicEffect.GetDeliveryType, SKSE: 4 is the
    // engine's MagicSystem::Delivery::kTargetLocation, CommonLibSSE-NG
    // include/RE/M/MagicSystem.h:45; Papyrus reads no spell's own delivery)
    // and has a projectile, which the engine launches through
    // Projectile::Launch at the picked point (a static read). A
    // target-location spell without one but with an area places its
    // explosion at the point instead (34413, raised as areaEffectPlaced), so
    // it waits too. One with
    // neither raises nothing to wait for and goes at once, as before: Lost
    // Grimoire's Teleportation, whose landing must not overtake its cast's
    // permit
    // aim parity: a
    // fire-and-forget spell with a projectile, aimed or at a target actor
    // (Firebolt, Electrosphere, Hailstone), waits for its launch and the
    // projectile's flight as a target-location cast waits for its launch, so
    // the other games' figures launch it from the caster's own origin with
    // the projectile's angles, as arrows fly. CommonLibSSE-NG
    // include/RE/M/MagicSystem.h: CastingType kFireAndForget 1, Delivery
    // kAimed 2 and kTargetActor 3
    private static launchesAProjectile(spell: Spell | null): boolean {
        if (!spell) {
            return false;
        }
        const n = spell.getNumEffects();
        for (let i = 0; i < n; ++i) {
            const effect = spell.getNthEffectMagicEffect(i);
            if (!effect) {
                continue;
            }
            const delivery = effect.getDeliveryType();
            if (effect.getCastingType() === MagicSyncService.kFireAndForget
                && (delivery === MagicSyncService.kAimed || delivery === MagicSyncService.kTargetActor)
                && MagicSyncService.hasProjectile(effect, spell.getFormID())) {
                return true;
            }
        }
        return false;
    }

    // A stream: an effect cast as concentration (the record's casting type,
    // MagicEffect.GetCastingType, SKSE), whose beam the engine relaunches
    // while the hand holds it (streamDrop's "open")
    private static isConcentration(spell: Spell | null): boolean {
        if (!spell) {
            return false;
        }
        const n = spell.getNumEffects();
        for (let i = 0; i < n; ++i) {
            const effect = spell.getNthEffectMagicEffect(i);
            if (effect && effect.getCastingType() === MagicSyncService.kConcentration) {
                return true;
            }
        }
        return false;
    }

    private static launchesAtTargetLocation(spell: Spell | null): boolean {
        if (!spell) {
            return false;
        }
        const n = spell.getNumEffects();
        for (let i = 0; i < n; ++i) {
            const effect = spell.getNthEffectMagicEffect(i);
            if (effect && effect.getDeliveryType() === MagicSyncService.kTargetLocation
                && (MagicSyncService.hasProjectile(effect, spell.getFormID()) || spell.getNthEffectArea(i) > 0)) {
                return true;
            }
        }
        return false;
    }

    // MagicEffect.getProjectile threw in the caster's game at
    // every rune cast ("Cannot read properties of undefined (reading
    // 'prototype')": Skyrim Platform wraps the returned form by its VM
    // class name, PROJECTILE, which its class list may not carry), and the
    // throw ended the spellCast handler, so no cast reached the server and
    // the rune's hits were refused. A throw counts as a projectile (the
    // engine launches one for every rune), so the cast waits for its launch
    // as it should; the throw is logged once per spell
    private static readonly projectileThrows = new Set<number>();
    private static hasProjectile(effect: MagicEffect, spellId: number): boolean {
        try {
            return !!effect.getProjectile();
        } catch (err) {
            if (!MagicSyncService.projectileThrows.has(spellId)) {
                MagicSyncService.projectileThrows.add(spellId);
                logTrace(`magicSyncService: getProjectile threw for spell ${spellId.toString(16)}: ${String(err)}`);
            }
            return true;
        }
    }

    // A pitch within the quarter turn the server's validator allows
    // (playerBowShotService's)
    private static pitch(radians: number): number {
        return Number.isFinite(radians) ? Math.max(-Math.PI / 2, Math.min(Math.PI / 2, radians)) : 0;
    }

    // an actor this game hosts (its cell
    // granted here, the server marking it nobody else's)
    private isHostedByMe(localId: number): boolean {
        const host = this.controller.lookupListener(HostService);
        const reportable = host.isReportable(localId);
        if (!reportable && host.isHeld(localId)) {
            // a cast from the stale copy's place cannot be deferred, so the
            // drop is said (review item 4)
            logLab("verb:npc-handoff", `hold ${localIdToRemoteId(localId).toString(16)}: a cast by the held actor not reported`);
        }
        return reportable;
    }

    // H-53b: a hosted caster's cast
    // ends when its graph plays the hand's equipped event, which the host's
    // action stream carries (ActionSyncService's actionPerformed, filtered to
    // the hosted set in native); the end goes under the caster's own id, as
    // the player's does from its own graph hook (onSendAnimationEventLeave)
    private onHostedAction(e: { actorId: number; eventName: string }) {
        if (e.actorId === this.playerId) {
            return;
        }
        const hand = this.handOfEquippedAnim(e.eventName);
        if (hand === null) {
            return;
        }
        const byHand = this.lastHostedCastByHand.get(e.actorId);
        const cast = byHand?.get(hand)?.msg;
        if (!byHand || !cast) {
            this.sayNoCastToEnd(!byHand ? "no cast recorded for this caster" : "no cast recorded in this hand", e.actorId, hand);
            return;
        }
        byHand.delete(hand);
        this.sendHostedCastEnd(e.actorId, hand, cast, e.eventName);
    }

    // a hosted caster's end in a hand, under the caster's own id: the cast as
    // its event reported it, as an interrupt with no launch
    private sendHostedCastEnd(actorId: number, hand: number, cast: SpellCastMsgData, why: string) {
        const msg: SpellCastMsgData = {
            ...cast,
            ...noSpellLaunch,
            interruptCast: true,
            actorAnimationVariables: this.getAnimationVariablesFromActorConverted(actorId),
        };
        this.sendCast(msg);
        this.hostedCastEnds.set(MagicSyncService.castKey(actorId, cast.spell), Date.now());
        // the end was sent (its launch drop
        // says so) and never reached the watcher, and no line said it left
        logTrace(this, `hosted cast end ${cast.spell.toString(16)} by ${actorId.toString(16)} hand ${hand} sent (${why})`);
    }

    // a hosted caster's equipped event with no cast of that hand recorded
    // here: a weapon's or a spell's draw, or the end of a cast whose report
    // never entered lastHostedCastByHand (a cast reported from its launch
    // never does, nor one whose cast event never came), so either kind can
    // hide a lost end. No end goes. Said in full at a kind's first, naming
    // that event's caster, and then as the kind's count at its 2nd, 4th, 8th
    // and so on (ADR-073 decision 7: once per kind with one subject,
    // then counted); a count, not
    // an alarm
    private sayNoCastToEnd(kind: "no cast recorded for this caster" | "no cast recorded in this hand", actorId: number, hand: number) {
        const n = (this.noCastToEnd.get(kind) ?? 0) + 1;
        this.noCastToEnd.set(kind, n);
        if ((n & (n - 1)) !== 0) {
            return;
        }
        const head = `equipped event on ${actorId.toString(16)} hand ${hand}, ${kind}`;
        logTrace(this, n === 1 ? `${head}: no end sent` : `${head}: ${n} such event(s) so far`);
    }

    private noCastToEnd = new Map<string, number>();
    private lastHostedCastByHand = new Map<number, Map<number, ReportedHandCast>>();
    // R-V5: when each hosted caster's event cast of a spell last ended here
    // (onHostedAction), by caster and spell, and the held launches' lines'
    // counts by kind (sayHostedLaunch)
    private hostedCastEnds = new Map<string, number>();
    private launchNotes = new Map<string, number>();
    // the hosted casts' reports by caster and spell: the cast event's and the
    // launch's, each the other's dedupe within launchMatchMs
    private hostedEventCasts = new Map<string, number>();
    private hostedLaunchCasts = new Map<string, number>();
    private pendingHostedLaunches: PendingHostedLaunch[] = [];
    // the hosted casters' projectile cast events held for their launches, up
    // to launchMatchMs each (onSpellCast, mergeHeldHostedCasts)
    private heldHostedCasts: HeldHostedCast[] = [];
    private static readonly hostedCastsKeptMs = 5000;

    // the spell launches of the puppets
    // on this seat, counted per shooter in the console log. The read found
    // the host's extra bolts (one per relayed copy) and left the watcher's
    // own second bolt undetermined; with this line a run counts a puppet's
    // launches against its relayed casts (remoteServer's "cast ... on
    // puppet" line). A count only: the launch itself is left as it was
    private puppetLaunchCounts = new Map<number, number>();

    private countPuppetLaunch(shooter: number, spell: number): void {
        if (!this.sp.isPuppet(shooter)) {
            return;
        }
        const n = (this.puppetLaunchCounts.get(shooter) ?? 0) + 1;
        this.puppetLaunchCounts.set(shooter, n);
        logTrace(this, `spell launch ${spell.toString(16)} by puppet ${shooter.toString(16)}, launch ${n} of this puppet's on this seat`);
    }

    private getSpellCastEventData(e: SpellCastEvent, isInterruptCast: boolean): SpellCastMsgData {
        const spellCastData: SpellCastMsgData = {
            caster: localIdToRemoteId(e.caster.getFormID(), true),
            target: this.castTarget(e),
            spell: e.spell ? e.spell.getFormID() : 0,
            interruptCast: isInterruptCast,
            // @ts-expect-error (TODO: Remove in 2.10.0)
            isDualCasting: e.isDualCasting,
            // @ts-expect-error (TODO: Remove in 2.10.0)
            castingSource: e.castingSource,
            // @ts-expect-error (TODO: Remove in 2.10.0)
            aimAngle: e.aimAngle,
            // @ts-expect-error (TODO: Remove in 2.10.0)
            aimHeading: e.aimHeading,
            ...noSpellLaunch,
            actorAnimationVariables: this.getAnimationVariablesFromActorConverted(e.caster.getFormID()),
        }
        return spellCastData;
    }

    // A static read: Skyrim Platform fills the spellCast event's
    // target from the caster's own MagicTarget (EventHandler.cpp, the
    // actor's GetTargetStatsObject is the actor itself), so every cast
    // named its caster and a relayed target-actor spell landed on the
    // figure that cast it (Azure Reconstruction healed the figure). For the
    // player's own cast of a spell delivered to its target (touch, target
    // actor), the target is the actor under the crosshair at the cast, by
    // its server id (a figure's through the view, an NPC's as is), or none;
    // every other cast keeps the event's word, as before. Client-reported
    // and untrusted: the server records it and relays it; a reach check at the
    // cast is the follow-up, the numbers coming only through validated hits
    private castTarget(e: SpellCastEvent): number {
        if (e.caster.getFormID() === this.playerId && e.spell && landsOnItsTarget(e.spell)) {
            const picked = Game.getCurrentCrosshairRef();
            return picked ? localIdToRemoteId(picked.getFormID(), true) : 0;
        }
        // @ts-expect-error (TODO: Remove in 2.10.0)
        return e.target ? localIdToRemoteId(e.target.getFormID(), true) : 0;
    }

    private getAnimationVariablesFromActorConverted(actorId: number) {
        const animVars = getAnimationVariablesFromActor(actorId);
        const booleans: ArrayBuffer = animVars.booleans;
        const floats: ArrayBuffer = animVars.floats;
        const integers: ArrayBuffer = animVars.integers;
        return {
            booleans: Array.from(new Uint8Array(booleans)),
            floats: Array.from(new Uint8Array(floats)),
            integers: Array.from(new Uint8Array(integers)),
        }
    }

    private getUpdateAnimVariablesEventData(ac: Actor, animVariables: ActorAnimationVariables): UpdateAnimVariablesMessageMsgData {
        const animVarsData: UpdateAnimVariablesMessageMsgData = {
            actorRemoteId: localIdToRemoteId(ac.getFormID(), true),
            actorAnimationVariables: animVariables,
        }
        return animVarsData;
    }

    // the hand a cast's end returns to its equipped state, or null
    private handOfEquippedAnim(animEventName: string): number | null {
        const eventName = animEventName.toLowerCase();
        if (eventName === "mlh_equipped_event") {
            return 0;
        }
        if (eventName === "mrh_equipped_event") {
            return 1;
        }
        return null;
    };

    private isSpellCastAnim(animEventName: string): boolean {
        const eventName = animEventName.toLowerCase();

        const isSpellCastAnimForLeftHand = eventName === "mlh_spellaimedconcentrationstart" || eventName === "mlh_spellaimedstart" || eventName === "mlh_spellready_event" ||
            eventName === "mlh_spellrelease_event" || eventName === "mlh_equipped_event";

        const isSpellCastAnimForRightHand = eventName === "mrh_spellaimedconcentrationstart" || eventName === "mrh_spellaimedstart" || eventName === "mrh_spellready_event" ||
            eventName === "mrh_spellrelease_event" || eventName === "mrh_equipped_event";

        return isSpellCastAnimForLeftHand || isSpellCastAnimForRightHand;
    };

    private isAnyMagicStuffEquiped(): boolean {
        const ac = Game.getPlayer();

        if (!ac) {
            return false;
        }

        if (ac.getEquippedSpell(SpellType.Left) || ac.getEquippedSpell(SpellType.Right)) {
            return true;
        }

        if (ac.getEquippedSpell(SpellType.Voise) || ac.getEquippedSpell(SpellType.Instant)) {
            return true;
        }

        const leftHandEquipmentType = ac.getEquippedItemType(SlotType.Left);
        const rightHandEquipmentType = ac.getEquippedItemType(SlotType.Right);

        if (leftHandEquipmentType === 9 || leftHandEquipmentType === EquippedItemType.Staff ||
            rightHandEquipmentType === 9 || rightHandEquipmentType === EquippedItemType.Staff) {
            return true;
        }

        return false;
    }

    private playerId = 0x14;
    private sendUpdateAnimationVariablesRateMs = 500;
    private lastCastByHand = new Map<number, SpellCastMsgData>();
    private lastSendUpdateAnimationVariables: number = 0;
    private pendingCasts: { msg: SpellCastMsgData; waited: number }[] = [];
    private launches: { at: number; spell: number; originX: number; originY: number; originZ: number; angleX: number; angleZ: number; projectile: number }[] = [];
    // the engine's decal placements for the player's own launches (runeDecal), by projectile base
    private decals: { at: number; projectile: number; normalX: number; normalY: number; normalZ: number; materialId: number }[] = [];
    private flights: { at: number; spell: number; x: number; y: number; z: number; angleX: number; angleZ: number }[] = [];
    // a launch this close to its cast is the cast's, and a cast waits this
    // many updates for one: the bow shot's numbers (playerBowShotService)
    private static readonly launchMatchMs = 400;
    private static readonly launchWaitUpdates = 6;
    // the launches kept: a cast of several projectile effects launches each
    private static readonly launchesKept = 8;
    // a reported stream silent this long is closed (streamDrop):
    // the server's own stream hole, wire-rules casts.rs:43 HOLE_MS, past which
    // its casts::continues takes a report as a new stream
    private static readonly streamHoleMs = 1000;
    private static readonly kTargetLocation = 4;
    private static readonly kFireAndForget = 1;
    // CommonLibSSE-NG include/RE/M/MagicSystem.h:35, CastingType
    private static readonly kConcentration = 2;
    private static readonly kAimed = 2;
    private static readonly kTargetActor = 3;
}
