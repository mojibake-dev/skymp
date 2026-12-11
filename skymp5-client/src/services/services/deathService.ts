import { asksAgain } from "../../sync/dyingCompletion";
import { logLab, logTrace } from "../../logging";
import { Actor } from "skyrimPlatform";
import { ApplyDeathStateEvent } from "../events/applyDeathStateEvent";
import { ClientListener, CombinedController, Sp } from "./clientListener";
import { RespawnNeededError } from "../../lib/errors";
import { AnimationEventName, takeRelayedStagger } from "../../sync/animation";
import { RagdollService } from "./ragdollService";
import { PuppetService } from "./puppetService";
import { ChangeFormService } from "./changeFormService";
import { RemoteServer } from "./remoteServer";
import { HostService } from "./hostService";
import { localIdToRemoteId } from "../../view/worldViewMisc";
import { playerDeathStep } from "../../sync/playerDeath";
import { clearFigureKilled, markFigureKilled } from "../../sync/knockState";
import { isFigureForm } from "../../sync/figureForm";
import { FormModel } from "../../view/model";

export class DeathService extends ClientListener {
  constructor(private sp: Sp, private controller: CombinedController) {
    super();
    controller.once("update", () => this.onceUpdate());
    controller.on("update", () => this.onUpdate());
    controller.emitter.on("applyDeathStateEvent", (e) => this.onApplyDeathState(e));
    this.hookDisableKillMoves();
    this.hookDisableStagger();
    this.hookDisableBlockedAnims();
  }

  public isBusy() {
    return this.playerDead || this.busyForOtherReasonsCounter > 0;
  }

  // whether this game's own player is dead by the server's word: its engine
  // reads it alive (applyPlayerDeath holds it in place and pushes it, never
  // killing it), so this is the one fact of the death on this seat
  public isPlayerDead(): boolean {
    return this.playerDead;
  }

  // a death word that came during an engine killmove on the player, applied
  // once the killmove ends (sync/playerDeath.ts)
  private onUpdate() {
    if (this.playerDeathSince === undefined) {
      return;
    }
    const player = this.sp.Game.getPlayer();
    if (!player) {
      return;
    }
    const waitedMs = Date.now() - this.playerDeathSince;
    if (playerDeathStep({ inKillMove: player.isInKillMove(), waitedMs, maxWaitMs: DeathService.killMoveWaitMs }) === "wait") {
      return;
    }
    this.playerDeathSince = undefined;
    logLab("verb:death", `own death applied ${waitedMs} ms after its word, once the engine's killmove on the player ended`);
    this.applyPlayerDeath(player);
  }

  // the client's own death of its player: every animation event on the player
  // blocked but Ragdoll, the player held in place and pushed into a ragdoll
  private applyPlayerDeath(actor: Actor): void {
    this.busyForOtherReasonsCounter++;
    this.sp.Utility.wait(7.5).then(() => this.busyForOtherReasonsCounter--);
    this.allowedPlayerAnimations = [];
    actor.setDontMove(true);
    this.killWithPush(actor);
  }

  private onceUpdate() {
    const player = this.sp.Game.getPlayer();
    player?.startDeferredKill();
  }

  private onApplyDeathState(e: ApplyDeathStateEvent) {
    this.applyDeathState(e.actor, e.isDead, e.silent === true);
  }

  private hookDisableKillMoves() {
    this.sp.hooks.sendAnimationEvent.add(
      {
        enter(ctx) {
          ctx.animEventName = "";
        },
        leave() { },
      },
      0xff000000,
      0xffffffff,
      "KillMove*"
    );
    // the guest's half-up body: a
    // puppet's death is the server's word (ADR-050 decision 2), so a kill
    // move's victim half never reaches a puppet's graph, whichever mouth it
    // comes by (the action replay, dropped in formView.replayActions, or the
    // event relay, which a creature's events and a humanoid event outside the
    // PerformAction entry ride): the figures' blank widened to the game-file
    // range with the puppet read inside the hook, the animation.ts idiom; the
    // id range and the patterns filter in native, the puppet read
    // costs one native per matching event. The names are the idles' ENAMs
    // less "pa_" (Skyrim.esm and Update.esm):
    // KillMove1HMStabUpFace and KillMoveD seen in the lab; KillingBlow (three
    // bleed-out idles), 2HWKillMoveA and KillWerewolfPaired* in the tree,
    // assumed beyond the two seen
    // the whole id range: a server-made NPC's copy (0xff000000 and up) is a
    // puppet on the seats that do not host it and takes the replay and the
    // event relay like any NPC model; the puppet read keeps figures out (a
    // figure is never flagged), and a KillMove* the figures' handler already
    // blanked reaches these as "" and matches nothing
    const sp = this.sp;
    for (const pattern of ["KillMove*", "KillingBlow*", "2HWKillMove*", "KillWerewolf*"]) {
      this.sp.hooks.sendAnimationEvent.add(
        {
          enter(ctx) {
            if (sp.isPuppet(ctx.selfId)) {
              ctx.animEventName = "";
            }
          },
          leave() { },
        },
        0,
        0xffffffff,
        pattern
      );
    }
  }

  // A figure staggers only by its own player's relayed stagger, which the
  // server imposed there; this game's engine's
  // own stagger of a figure is its verdict on a hit, refused
  private hookDisableStagger() {
    this.sp.hooks.sendAnimationEvent.add(
      {
        enter(ctx) {
          if (takeRelayedStagger(ctx.selfId)) {
            return;
          }
          ctx.animEventName = "";
        },
        leave() { },
      },
      0xff000000,
      0xffffffff,
      "staggerStart"
    );
  }

  private hookDisableBlockedAnims() {
    this.sp.hooks.sendAnimationEvent.add(
      {
        enter: (ctx) => {
          if (this.allowedPlayerAnimations === null) {
            return;
          }
          if (!this.allowedPlayerAnimations.includes(ctx.animEventName)) {
            ctx.animEventName = "";
          }
        },
        leave() { },
      },
      this.playerActorId,
      this.playerActorId
    );
  }

  private applyDeathState = (actor: Actor, isDead: boolean, silent = false) => {
    if (isDead === true) {
      // ADR-038: the server's word confirms
      // a death this game played ahead; the real kill goes over the ragdoll
      this.predicted.delete(actor.getFormID());
      // the server's word on a death this host reported: the dead check's
      // hold on a stand-up ends
      this.ownDeaths.delete(actor.getFormID());
    }
    if (actor.isDead() === isDead && this.isPlayer(actor) === false) {
      // the word and the engine agree: a queued stand-up has landed
      this.resurrectQueuedAt.delete(actor.getFormID());
      return;
    }
    // another player's figure the server's word holds dead (its model's
    // isDead, set by the death word and cleared by the respawn's live word
    // ahead of any live sample after it): a live sample its player sent
    // before its game heard its own death comes after the word, and would
    // stand the body up as a new figure (the respawn's throw below) only for
    // the next dead sample to kill it again
    if (isDead === false && this.figureModel(actor)?.isDead === true) {
      return;
    }
    if (isDead === true) {
      this.killActor(actor, null, silent);
    } else {
      this.resurrectActor(actor);
    }
  };

  // ADR-038: a figure's death this
  // game plays ahead of the server's word, the way the local player's own
  // death is played (the ragdoll, nothing killed: the figure's million and
  // startDeferredKill stand), and takes back if the word never comes. The
  // kill itself stays the server's (ADR-028); this is its playback.
  private readonly predicted = new Map<number, number>();

  public predictFigureDeath(actor: Actor): boolean {
    if (this.isPlayer(actor) || actor.isDead()) {
      return false;
    }
    const id = actor.getFormID();
    if (this.predicted.has(id)) {
      return false;
    }
    this.predicted.set(id, Date.now());
    actor.pushActorAway(actor, 0);
    return true;
  }

  public hasPredictedDeath(actorId: number): boolean {
    return this.predicted.has(actorId);
  }

  // ADR-048's B: whether `actorId`'s death
  // the engine just played was the server's own word (killActor above);
  // consumed by the report that asks, so a later death of the same actor
  // (after its respawn) is reported again. A mark the engine never answered
  // (a kill on a body already dead raises no deathStart) expires after
  // serverKillMarkMs, so it cannot swallow a real death after the respawn
  public takeServerKill(actorId: number): boolean {
    const markedAt = this.serverKills.get(actorId);
    if (markedAt === undefined) {
      return false;
    }
    this.serverKills.delete(actorId);
    return Date.now() - markedAt <= DeathService.serverKillMarkMs;
  }

  private readonly serverKills = new Map<number, number>();
  private static readonly serverKillMarkMs = 10_000;

  // a death this game's engine dealt to an actor it simulates and reported
  // (DeathReportService), by the engine's id, from the report until the
  // server's word on it: until then the actor's model still holds the alive
  // word from before the death, and the view's dead check must not stand
  // the body up by it (sync/deadCheck.ts)
  public markOwnDeath(actorId: number): void {
    this.ownDeaths.set(actorId, Date.now());
  }

  public ownDeathMsAgo(actorId: number, now: number): number | undefined {
    const at = this.ownDeaths.get(actorId);
    return at === undefined ? undefined : now - at;
  }

  private readonly ownDeaths = new Map<number, number>();

  // the puppet to the host's last sample of its actor (the world model's
  // movement for the form), when it stands more than 64 units from it
  private restPuppetAtHost(actor: Actor): void {
    const localId = actor.getFormID();
    if (!this.controller.lookupListener(PuppetService).isPuppet(localId)) {
      return;
    }
    const remoteId = localIdToRemoteId(localId);
    const world = this.controller.lookupListener(RemoteServer).getWorldModel();
    const form = world.forms.find((f) => f !== undefined && f.refrId === remoteId);
    const pos = form?.movement?.pos;
    if (!pos || pos.length < 3) {
      return;
    }
    const dx = pos[0] - actor.getPositionX();
    const dy = pos[1] - actor.getPositionY();
    const dz = pos[2] - actor.getPositionZ();
    const apart = Math.sqrt(dx * dx + dy * dy + dz * dz);
    if (!Number.isFinite(apart) || apart < 64) {
      return;
    }
    actor.setPosition(pos[0], pos[1], pos[2]);
    logTrace(this, `npc-fate: puppet ${localId.toString(16)} placed at the host's spot before its death, ${apart.toFixed(0)} units away`);
  }

  // the word never came: the figure stands back up where it fell
  public revertPredictedDeath(actor: Actor): void {
    const id = actor.getFormID();
    if (!this.predicted.delete(id) || actor.isDead()) {
      return;
    }
    const ragdollService = this.controller.lookupListener(RagdollService);
    ragdollService.safeRemoveRagdollFromWorld(actor, () => {
      const again = Actor.from(this.sp.Game.getFormEx(id));
      if (!again || again.isDead()) {
        return;
      }
      again.setAnimationVariableInt("iGetUpType", 1);
      this.sp.Debug.sendAnimationEvent(again, AnimationEventName.GetUpBegin);
    });
  }

  // `silent`: the bind kill's word (formView's dead check, 3i
  // lay): an actor
  // the game files spawned alive while the record holds it dead has no death
  // to play, so it dies by KillSilent, the Papyrus native that sends no death
  // events, instead of Kill's full death (the sound, the push). The server's
  // kill mark, the puppet's rest and the loot block stay as for any kill; the
  // player's own death never comes this way (the dead check skips 0x14), so
  // the flag means nothing on that branch
  // asks the platform to complete a killed copy's dying death now and on
  // each update for the engine's dying timer (sync/dyingCompletion.ts); an
  // ask on a copy not yet dying or dead already changes nothing
  private completeDyingCopy(formId: number): void {
    const firstAt = Date.now();
    const ask = () => {
      this.sp.completeDying(formId);
      if (asksAgain(Date.now() - firstAt)) {
        this.controller.once("update", ask);
      }
    };
    ask();
  }

  private killActor = (actor: Actor, killer: Actor | null = null, silent = false): void => {
    if (this.isPlayer(actor) === true) {
      this.playerDead = true;
      // an engine killmove on the player plays whole: its paired animation's
      // events would be blocked and its body pushed mid-pose (onUpdate
      // applies the death once it ends)
      if (playerDeathStep({ inKillMove: actor.isInKillMove(), waitedMs: 0, maxWaitMs: DeathService.killMoveWaitMs }) === "wait") {
        if (this.playerDeathSince === undefined) {
          this.playerDeathSince = Date.now();
          logLab("verb:death", "own death word during the engine's killmove on the player: held until it ends");
        }
        return;
      }
      this.applyPlayerDeath(actor);
    } else {
      if (actor.getFormID() < 0xff000000) {
        // ADR-048's B: the kill below fires
        // the engine's death events; DeathReportService must not report a
        // death that is the server's own word
        this.serverKills.set(actor.getFormID(), Date.now());
      }
      // ADR-050 decision 2: a
      // puppet's body lies where its host's does. The host's last sample
      // places the puppet BEFORE the kill, while it can still be moved: a
      // dead ragdoll takes no setPosition (the rest after the death was
      // logged, 329 units,
      // and the body stayed; the bodies lay 326 units apart)
      this.restPuppetAtHost(actor);
      actor.endDeferredKill();
      // the reconciler's record of the hold agrees with
      // the engine's: ended for the server's word, so no pass on a seat that
      // holds at zero arms it again over the kill queued below
      // (the copy 0xff000df4 was killed
      // at its bind, the same pass's reconcile could arm it right after, and
      // it stood alive; whichever call swallowed the kill,
      // formView's dead check reads it back). A figure is kept out of the
      // record (deferredKillEnded)
      this.controller.lookupListener(PuppetService).deferredKillEnded(actor.getFormID());
      // a figure's death ragdoll is its own engine's from here: its player's
      // relayed knock neither pushes it nor holds it (sync/knockState.ts)
      if (this.figureModel(actor) !== undefined) {
        markFigureKilled(actor.getFormID());
      }
      if (silent) {
        actor.killSilent(killer);
        // "essentially t posing half stuck in
        // the ground": a body moved to its record's spot and killed silently
        // plays no fall, so it keeps its standing pose with its root at the
        // record's ground point. The engine's push with no force ragdolls it
        // where it stands, and the ragdoll settles on the floor as a fallen
        // body does (assumed).
        // By id after the wait, as revertPredictedDeath above: the wrapper
        // captured here may be stale once the tick has passed (the reference
        // deleted or replaced), and a body no longer there or no longer dead
        // gets no push
        const id = actor.getFormID();
        this.sp.Utility.wait(0.1).then(() => {
          const again = Actor.from(this.sp.Game.getFormEx(id));
          if (!again || !again.isDead()) {
            return;
          }
          // ADR-067 by ADR-065's path (ChangeFormService): a body with
          // a change-form record held for this kill or laid on it is not
          // pushed; the push's ragdoll would undo the record's pose and start
          // the corpse's slide again (the kill above is deferred and the
          // apply lands with it, a frame or two in, so the record is still
          // "held" at this wait's end)
          if (this.controller.lookupListener(ChangeFormService).hasRecord(localIdToRemoteId(id) || id)) {
            logLab("verb:npc-fate", `body ${id.toString(16)}: no push, the change-form record laid it`);
            return;
          }
          again.pushActorAway(again, 0);
        });
      } else {
        actor.kill(killer);
      }
      // ADR-067 by ADR-065's path (ChangeFormService): a change-form record of
      // the body the server served
      // (the owner's own save of its corpse) and held for this kill is
      // applied as the kill lands (the kill above is deferred: Kill and
      // KillSilent queue a type-10 task and the actor is alive at the
      // native's return;
      // the service tries every update until the copy reads dead), the
      // engine's own load laying the body in the owner's pose at the owner's
      // place; a record that comes later is applied at its arrival, the body
      // dead already. The bind (silent) applies on any seat; a kill by the
      // word never takes a held record over this seat's own engine's death
      // of an actor it simulates
      this.controller.lookupListener(ChangeFormService).onKilledHere(actor.getFormID(), silent);
      // ADR-050 decision 2 (ChangeForm.cpp's read 5): a puppet's engine, its
      // AI off, never completes the death this kill starts (the dying timer
      // ticks in the AI update alone), so a copy whose owner's body falls
      // walks dying until the record lands; the platform completes it on the
      // game thread, asked each update while the kill's queued task lands
      if (this.sp.isPuppet(actor.getFormID())) {
        this.completeDyingCopy(actor.getFormID());
      }
      // ADR-067 decision 6 (the exclusive container hold): the body is the
      // server's container, its activation blocked as a CONT's is
      // (dealWithRef's shape), so the engine's own loot menu never opens
      // ahead of the server's word: E sends Activate, the server admits one
      // looter and answers OpenContainer, remoteServer's handler opens the
      // ContainerMenu, and a refused looter sees the notification and no
      // menu. The block is PuppetService's (blockDeadBody: once per body, a
      // figure never, re-asserted a tick or two after each native lift);
      // laid here at the server's word and at the bind's silent kill, at the
      // death's start for this seat's own engine deaths, and from the
      // reconciler's passes. An earlier block here kept the server's activation
      // from opening a blocked body; the refusal was the released
      // body's AI off (engine model E25), which openBodyOnTimers switches on
      // for the open, and the promote's re-block went out in the promote's
      // own tick, which its task would have undone (a source reading, no
      // trace). That the engine's activate(player, true) opens the loot menu
      // on a blocked dead actor as it opens a blocked CONT is assumed
      // here.
      // formView lays the server's list under the menu as before.
      this.controller.lookupListener(PuppetService).blockDeadBody(actor.getFormID(), actor, silent ? "the bind's silent kill" : "the server's word");
    }
  };

  private resurrectActor = (actor: Actor): void => {
    if (this.isPlayer(actor) === true) {
      // a death held for a killmove is over with the stand-up
      this.playerDeathSince = undefined;
      this.playerDead = false;
      this.busyForOtherReasonsCounter++;
      this.sp.Utility.wait(7.5).then(() => this.busyForOtherReasonsCounter--);
      this.allowedPlayerAnimations = null;
      actor.setDontMove(false);
      this.ressurectWithPushKill(actor);
    } else if (actor.getFormID() < 0xff000000 || this.isNpcCopy(actor)) {
      // the deaths: a game-file actor stands
      // again by the engine's own Resurrect (inventory and AI reset, the
      // cell reset's shape); the server's fresh
      // roll follows through ActorFate's late path and its placement through
      // the death container's teleport; never the copy's delete. A puppet
      // keeps its block; the host's own actor gets its engine behavior back
      // one main-thread task (FateApi.cpp resurrectActor, SKSE's UI task
      // queue): AI on for the
      // call, a puppet demoted again after it, a live actor unblocked;
      // Papyrus's Resurrect on a just-demoted corpse did not stand it up. A
      // server-made NPC's copy (a reanimated bandit's puppet stayed a body)
      // takes the
      // same path: the server's live word stands its puppet up as a
      // game-file actor's, never the delete and re-placement a player's
      // figure takes (the throw below)
      const id = actor.getFormID();
      // the live
      // word is applied by every view update, movement and property message
      // while the engine still reads the copy dead, and the native's task
      // lands a frame or more later, so each tick queued another stand-up.
      // One in flight per actor: a second ask within RESURRECT_INFLIGHT_MS
      // is dropped, the mark cleared when the word and the engine agree
      const now = Date.now();
      const queuedAt = this.resurrectQueuedAt.get(id);
      if (queuedAt !== undefined && now - queuedAt < DeathService.RESURRECT_INFLIGHT_MS) {
        return;
      }
      this.resurrectQueuedAt.set(id, now);
      // ADR-065's path (ChangeFormService): a dead record held for this
      // body is stale once the live word stands it up
      this.controller.lookupListener(ChangeFormService).onStoodUp(id);
      // a seat that does
      // not simulate the actor (the server's word, HostService) stands it up
      // as a puppet, never for a frame with its AI on
      const simulatedHere = this.controller.lookupListener(HostService).isMineLocal(id);
      const queued = this.sp.resurrectActor(id, simulatedHere);
      // the reconciler arms the deferred kill again on its next pass
      // (ADR-050 decision 3: the stood-up actor holds at zero for the
      // server's word as before its death)
      this.controller.lookupListener(PuppetService).onResurrected(id);
      logLab("verb:npc-fate", `resurrect ${id.toString(16)} (puppet ${this.sp.isPuppet(id)}, simulated here ${simulatedHere}) ${queued ? "queued" : "refused"}`);
    } else {
      // a player's figure: deleted and placed again by its view (formView's
      // and remoteServer's RespawnNeededError), a new figure
      clearFigureKilled(actor.getFormID());
      throw new RespawnNeededError("needs to be respawned");
    }
  };

  // a body's
  // owner raises it through its engine's get-up, the default action
  // ActionGetUp (Skyrim.esm 1.6.1170: AACT 0xd1fdd, its idle
  // NPCGetUp 0xfdc61 sending GetUpBegin), and its sampler reads the body dead
  // until that get-up ends, 6.4 to 8.3 s after the hit (the reanimation
  // proper runs at the get-up's end,
  // assumed). A seat that does not
  // own the body played none of it and stood its copy in one frame at the
  // live word (resurrectActor above, the engine's Resurrect(true, true)). The
  // owner's get-up, relayed as its action, is played here on the copy while
  // it is still dead, as the owner's engine plays it, so the live word finds
  // it up.
  //
  // The rise's kind is iGetUpType, which the owner's engine sets before its
  // get-up: ReanimateEffect::Start (34750) writes 0 and performs ActionGetUp
  // (a static read), and the idle that answers, NPCGetUp
  // 0xfdc61, carries no condition (its ENAM GetUpBegin, ANAM
  // 0xd1fdd, no CTDA), so the variable alone picks the clip. A 1 here, the
  // value this client's other get-ups use, plays the wrong standing
  // animation (someone standing of their own accord, not the floating
  // chest first into the air). So the copy takes the owner's 0,
  // and keeps it through the whole rise, as the owner's body does: the
  // graph reads the variable live, so a 1 set again mid-rise swaps the
  // float for the plain get-up (assumed).
  // At the get-up's end the GetUpEnd handler (42880) runs the reanimation
  // proper (38820) for the 0 on this copy too, as on the owner's body: its
  // SetLifeState(kReanimate) stands the copy on this engine, where the live
  // word's Resurrect cannot stand a placed corpse (Actor::Resurrect returns
  // early on a Starts Dead reference, the copy still dead after 120 retries).
  // Assumed:
  // that 38820 guards the commanding actor it
  // reads (it needs an AIProcess with a commanding actor)
  // and does nothing worse on a copy with none than leave it standing for the
  // live word. A raise whose effect ends before its get-up does (no live
  // word) leaves the copy standing (assumed)
  public playOwnerRise(actor: Actor): boolean {
    const id = actor.getFormID();
    if (this.isPlayer(actor) || !actor.isDead() || this.controller.lookupListener(HostService).isMineLocal(id)) {
      return false;
    }
    actor.setAnimationVariableInt("iGetUpType", DeathService.RISE_KIND_REANIMATE);
    this.sp.Debug.sendAnimationEvent(actor, AnimationEventName.GetUpBegin);
    logLab("verb:npc-fate", `rise ${id.toString(16)}: its owner's get-up played on this seat's dead copy (iGetUpType ${DeathService.RISE_KIND_REANIMATE}, kept through the rise); the live word stands it after`);
    return true;
  }

  // ReanimateEffect::Start's value (34750 writes 0)
  private static readonly RISE_KIND_REANIMATE = 0;

  // another player's figure's world model form, as remoteServer.ts reads a
  // figure: a server-made id with no base or the players' 0x7, not this
  // player's own clone; undefined for any other actor
  private figureModel(actor: Actor): FormModel | undefined {
    const localId = actor.getFormID();
    if (localId < 0xff000000 || this.isPlayer(actor)) {
      return undefined;
    }
    // an id with no server id maps to 0, which no figure's form carries
    const remoteId = localIdToRemoteId(localId);
    const world = this.controller.lookupListener(RemoteServer).getWorldModel();
    const form = world.forms.find((f) => f !== undefined && f.refrId === remoteId);
    return form && isFigureForm(form) ? form : undefined;
  }

  // a server-made NPC's copy, as remoteServer.ts's npcCopy reads the world
  // model: a form with an NPC base (never the players' 0x7) that is not this
  // player's own clone; a player's figure is not one
  private isNpcCopy(actor: Actor): boolean {
    const remoteId = localIdToRemoteId(actor.getFormID());
    if (!remoteId) {
      return false;
    }
    const world = this.controller.lookupListener(RemoteServer).getWorldModel();
    const form = world.forms.find((f) => f !== undefined && f.refrId === remoteId);
    return !!form && !!form.baseId && form.baseId !== 0x7 && form.isMyClone !== true;
  }

  private killWithPush = (actor: Actor): void => {
    this.allowedPlayerAnimations?.push(AnimationEventName.Ragdoll);
    actor.pushActorAway(actor, 0);
  };

  private ressurectWithPushKill = (act: Actor): void => {
    const formId = act.getFormID();
    const ragdollService = this.controller.lookupListener(RagdollService);
    ragdollService.safeRemoveRagdollFromWorld(act, () => {
      const actor = Actor.from(this.sp.Game.getFormEx(formId));
      if (!actor) {
        return;
      }
      // TODO: should use actor variable instead of getPlayer?
      // TODO: use different iGetUpType if ressurecting under water
      this.sp.Game.getPlayer()!.setAnimationVariableInt("iGetUpType", 1);
      this.sp.Debug.sendAnimationEvent(actor, AnimationEventName.GetUpBegin);
    });
  };

  private isPlayer = (actor: Actor): boolean => {
    return actor.getFormID() === this.playerActorId;
  };

  // Null to allow all animations. Empty array to disallow all
  private allowedPlayerAnimations: string[] | null = null;

  private readonly playerActorId = 0x14;

  private playerDead = false;
  // when a death word held for an engine killmove on the player came
  private playerDeathSince: number | undefined = undefined;
  private static readonly killMoveWaitMs = 10000;
  // the stand-ups queued to the game thread and not yet seen landed, by actor
  private resurrectQueuedAt = new Map<number, number>();
  private static readonly RESURRECT_INFLIGHT_MS = 2000;

  private busyForOtherReasonsCounter = 0;
}
