import { ActivateEvent, Actor, ObjectReference, TriggerEntryEvent } from "skyrimPlatform";
import { ObjectReferenceEx } from "../../extensions/objectReferenceEx";
import { ClientListener, CombinedController, Sp } from "./clientListener";
import { MsgType } from "../../messages";
import { getInventory } from "../../sync/inventory";
import { pressActivation } from "../../sync/barter";
import { setPresserRule } from "../../sync/trapGrace";
import { TOUCH_TRIGGER, touchOfTell, touchesOfAnswer, wordOf } from "../../sync/triggerToucher";
import { PropOwnerMessage } from "../messages/propOwnerMessage";
import { RemoteServer } from "./remoteServer";
import { toWireInventory } from "../../sync/createdForms";
import { ConnectionMessage } from "../events/connectionMessage";
import { SpSnippetMessage } from "../messages/spSnippetMessage";

// TODO: refactor this out
import { isSyncedActorId, localIdToRemoteId, snippetIdToLocalId } from "../../view/worldViewMisc";

import { LastInvService } from "./lastInvService";
import { HostService } from "./hostService";
import { FIRED_MS, RelayedActivationService } from "./relayedActivationService";
import { logError, logLab, logTrace } from "../../logging";
import { notePickupAsked } from "../../sync/bookHold";
import { notePress } from "../../sync/shownFrame";
import { asksEscapeAtPress } from "../../sync/doorEscape";
import { FormTypeEx } from "../../extensions/formTypeEx";

// a reference as the lab's lines name it: its server id (a game-file
// reference's own), else this engine's
const idOf = (localId: number): string => (localIdToRemoteId(localId) || localId).toString(16);

const TAG = "verb:traps";
const PLAYER_ID = 0x14;
// game-file references end where the server's copies begin; the validator
// refuses an entry whose trigger is at 0xff000000 or up
const LAST_GAME_FILE_ID = 0xfeffffff;
// the presser rule's marks, at most (past it they start over)
const FIRED_MAX = 256;
// the trigger entries waiting for the update, at most, and the ones relayed a
// second (the plan's 1(d): a window of their own beside the linked one,
// inside the validator's entry_budget of 8 at once then 4 a second,
// UNMEASURED)
const ENTRIES_MAX = 64;
// the server's words on family triggers waiting for the update (ADR-063's toucher)
const TRIGGER_WORDS_MAX = 64;
const ENTRIES_PER_S = 4;
// the platform's held entries are asked again this long after an
// answer that still holds some (the platform's 60 s expiry and a second), so
// the expired go with their lines and a pair whose owner came by no counted
// flip is read once more
const HELD_AGAIN_MS = 61_000;
// the arrival's window per walker and door: one report
// in the first, the roster's tick (HostService.sightingsMs), so the
// snippet's own activation and the engine's blocked package retrying the
// door land inside it; doubled after each report the server answered with no
// snippet (a refusal sends nothing back), up to the last, and back to the
// first at a snippet, which starts the window again (UNMEASURED: the blocked
// package's period is unread). Crossing (iii) keeps its windows in the same
// map, doubled the same way each time the walker is back at the door
const ARRIVAL_FIRST_MS = 2_000;
const ARRIVAL_MAX_MS = 32_000;
// past this since its window began, a walker and door's window is forgotten
const ARRIVAL_STALE_MS = 2 * ARRIVAL_MAX_MS;
// the walkers and doors with a window, at most (past it they start over)
const ARRIVALS_MAX = 256;

export class ActivationService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        this.controller.on("activate", (e) => this.onActivate(e));
        // the server's answer to an arrival report, read
        // off the snippet as it lands (JS state alone, a message's context)
        this.controller.emitter.on("spSnippetMessage", (e) => this.onArrivalSnippet(e));
        this.presserRule = this.startPresserRule();
        setPresserRule(this.presserRule);
        this.startTriggerLook(this.presserRule);
        if (this.presserRule) {
            this.controller.on("update", () => this.replayHeldEntries());
            this.controller.on("update", () => this.sendEntries());
            this.toucher = this.startToucher();
            if (this.toucher) {
                this.controller.emitter.on("propOwnerMessage", (e) => this.onTriggerWord(e));
                this.controller.on("update", () => this.sendTriggerWords());
            }
        }
    }

    private onActivate(e: ActivateEvent) {
        let caster = e.caster ? e.caster.getFormID() : 0;
        let target = e.target ? e.target.getFormID() : 0;

        // the live chest's second test: the baseline the container diff runs
        // against
        // (containersService: a take or put is the engine's player inventory
        // against this) was taken at EVERY activation in the game, any
        // actor's (a resident's door, a puppet's replayed activation, a
        // trap's firing of itself), so an activation landing between the
        // player's take and the containerChanged event's delivery re-read the
        // inventory with the taken item already in it and the diff came out
        // empty: a take never left as a TakeItem while a put, with no activation in
        // its window, did. The baseline is the player's own activation's alone.
        // Assumed to hold for a take under a busy cell's activations.
        // In the wire's shape, as containersService compares it (a created
        // potion by its template and definition, never the engine's session
        // id)
        if (caster === 0x14) {
            const lastInvService = this.controller.lookupListener(LastInvService);
            lastInvService.lastInv = toWireInventory(getInventory(this.sp.Game.getPlayer() as Actor));
        }

        if (!target || !caster) {
          return;
        }

        // the destination's host takes the
        // arrival: an NPC this engine walked to a load door whose far side
        // is a cell this game hosts, with no game's word holding it here
        // (reportArrival), or one at a door whose two sides and own place
        // this game neither hosts nor has attached (crossUnwatched, ADR-051
        // decision 1's dark schedule); a hosted walker keeps its door report
        // below
        if (caster !== PLAYER_ID && this.reportArrival(e, caster, target)) {
          return;
        }

        // the player, or a server actor (a 0xff copy or figure, or an actor
        // from the game files the server sent);
        // any other engine actor's activation is nobody's
        if (caster !== 0x14 && !isSyncedActorId(caster)) {
          // with the presser rule on, the
          // root rule (judgeByPresser); the branches below are its A/B's off
          // arm (triggerPresser false, or a platform without the rule) as the trap
          // rule left them, to be retired with the switch
          if (this.presserRule) {
            this.judgeByPresser(e, caster, target);
            return;
          }
          // ADR-048's B, the hazard evidence: a
          // reference's activation of itself is a trap trigger's firing
          // (TrapTriggerBase, PressurePlate and Tripwire all activate(self),
          // and the engine forwards it to the trap with the plate as the
          // activator, never the stepping actor, so no activation names the
          // victim). The game that hosts the trigger's cell reports it as a
          // record: the server notes where and when, activates nothing, and
          // checks a hazard death against it. Every seat's engine runs the
          // trap for itself (a puppet steps on the plate too), so only the
          // host's word travels.
          const hostedHere = this.controller.lookupListener(HostService).isHostedHere(e.target);
          if (caster !== target) {
            // ADR-068's trap rule (traps follow the
            // interaction), read
            // on every seat, since every seat's engine fires the trap family
            // itself (point 1). Phase 2 first: a trigger that answers its own
            // player alone
            // (TrapTriggerBase's playerOnlyTrigger: the trigger boxes 0x86018
            // in the Temple and 0x4e42b in the Sanctum, as the platform reads
            // it) fires on the seat whose player entered it and
            // on no other, so its pair is reported from whichever seat it
            // fired on, and the server admits it from a reporter with the cell
            // loaded. The relay's own play of such a pair here comes back
            // through this event and is not reported again (else the two seats
            // would relay it to each other)
            const trigger = ObjectReferenceEx.trapRole(caster);
            if (trigger !== null && trigger.playerOnly) {
              if (this.controller.lookupListener(RelayedActivationService).wasPlayedHere(target, caster)) {
                logLab("verb:traps", `trap ${idOf(target)} fired here by ${idOf(caster)}: the relay's own play, not reported again`);
                return;
              }
              logLab("verb:traps", `trap ${idOf(target)} fired here by ${idOf(caster)}: a player-only trigger, reported from this seat`);
              this.reportLinked(caster, target);
              return;
            }
            // point 5 (the relay): a pair whose trigger AND target are both in
            // the family fires on every seat by itself, so it travels nowhere;
            // a pair with a mechanism on either side (a pull chain's blades,
            // the puzzle lever's darts: the design's F3) is the host's to
            // report and the server's to relay, as before
            if (trigger !== null && trigger.family && ObjectReferenceEx.isTrapFamily(target)) {
              logLab("verb:traps", `trap ${idOf(target)} fired here by ${idOf(caster)}: every seat fires the trap family itself, not reported`);
              return;
            }
            if (!hostedHere) {
              return;
            }
            this.reportLinked(caster, target);
            return;
          }
          if (!hostedHere) {
            return;
          }
          this.sendOwnActivation(target);
          return;
        }

        // ADR-062 decision 1: the player's own press on
        // an activator or movable static in a cell this game hosts is the
        // engine's to process (its block is lifted there: the script hears
        // OnActivate, the activation parents fire), so no Activate goes to the
        // server for it; the consequences travel as the host's reports (the
        // linked activations above, the object animations, the natives'
        // hooks). Everything else (doors, containers, items, furniture, any
        // cell this game does not host) goes to the server as before
        if (caster === 0x14 && e.target) {
            const base = e.target.getBaseObject();
            const kind = base ? base.getType() : -1;
            if (ObjectReferenceEx.liftsInHostedCell(kind) && ObjectReferenceEx.hostedHere(e.target)) {
                logTrace(this, `the engine's own activation of ${target.toString(16)} in a hosted cell; its consequences travel as the host's reports (ADR-062)`);
                return;
            }
        }

        // a hosted actor's activation is
        // its host's report, so an actor this game does not simulate (a
        // puppet: its engine's furniture use before the demote, a relayed
        // sit) sends nothing from here; the server would refuse its report
        // ("Bad hoster is attached to caster"),
        // a message for nothing
        if (caster !== 0x14 && !this.controller.lookupListener(HostService).isMineLocal(caster)) {
            logTrace(this, `a puppet's own activation is its host's to report: `, caster.toString(16));
            return;
        }

        target = localIdToRemoteId(target);
        if (!target) {
            logError(this, 'localIdToRemoteId returned 0 (target) in on(\'activate\')');
            return;
        }

        caster = localIdToRemoteId(caster);
        if (!caster) {
            logError(this, 'localIdToRemoteId returned 0 (caster) in on(\'activate\')');
            return;
        }

        const openState = e.target.getOpenState();

        // TODO: add this to skyrimPlatform.ts
        const enum OpenState {
            None,
            Open,
            Opening,
            Closed,
            Closing,
        }

        // a press on a door still swinging would toggle it back, so the
        // player's own press and a plain door's toggle wait for the swing. A
        // hosted NPC's load door is its crossing, his host's report,
        // which the server's door walk answers: the bound door's block keeps
        // the engine from crossing him itself, so a report dropped for the
        // swing of the walker ahead of him leaves him at the door
        if (openState === OpenState.Opening || openState === OpenState.Closing) {
            const local = e.target.getFormID();
            if (e.caster.getFormID() === PLAYER_ID || !this.isLoadDoor(local)) {
                logTrace(this, `Ignoring activation of door ${target.toString(16)} by ${caster.toString(16)} because it's already opening or closing (state ${openState})`);
                return;
            }
            logLab("verb:npc-handoff", `door ${target.toString(16)}: ${caster.toString(16)}'s crossing reported while the door is ${openState === OpenState.Opening ? "opening" : "closing"} (his host's report)`);
        }

        // the player's own activation of a game-file item asks the server for
        // its pickup, which this game's engine runs on the server's grant: the
        // reference and its base are noted here, in the activation's game
        // context, and become a hold when the grant arrives
        // (containersService), so a refused activation never holds
        const targetBase = e.target.getBaseObject();
        const localTarget = e.target.getFormID();
        if (e.caster && e.caster.getFormID() === 0x14 && targetBase && FormTypeEx.isItem(targetBase.getType()) && localTarget < 0xff000000) {
            notePickupAsked(localTarget, targetBase.getFormID(), Date.now());
        }
        // the player's own press of a game-file reference is noted: an
        // animation of it relayed back within a moment answers this press,
        // and this game's copy's graph state after it is sent for the
        // object's owner (shownFrame.ts)
        if (e.caster && e.caster.getFormID() === 0x14 && localTarget < 0xff000000) {
            notePress(localTarget, Date.now());
        }

        // a jailed player's escape at a load door, or its escaping mark at a
        // door that teleports nowhere, which the door's own activation makes
        // and the server's teleport or open never does (sync/doorEscape.ts):
        // asked before the press goes to the server
        if (asksEscapeAtPress(e.caster ? e.caster.getFormID() : 0, !!targetBase && targetBase.getType() === this.sp.FormType.Door)) {
            try {
                if (this.sp.callNative("TESModPlatform", "EscapeAtDoor", undefined, e.target, e.caster) === true) {
                    if (this.isLoadDoor(localTarget)) {
                        logLab("verb:jail", `escape asked at load door ${localTarget.toString(16)}: this game's player pressed it holding a sentence (the engine's own SetEscaping, as the door's activation runs it)`);
                    } else {
                        logLab("verb:jail", `escaping mark asked at door ${localTarget.toString(16)}: this game's player pressed it unlocked holding a sentence (the engine's own SetEscaping(true, false), as the door's activation sets it)`);
                    }
                }
            } catch (err) {
                logError(this, `TESModPlatform.EscapeAtDoor threw at door ${localTarget.toString(16)}: ${err}`);
            }
        }

        // ADR-063, the opener owns the container: the player's press of a
        // container carries its engine's contents of it (pressActivation),
        // the record of one the server holds none of
        const pressedTarget = e.target;
        this.controller.emitter.emit("sendMessage", {
            message: pressActivation(caster, target, targetBase ? targetBase.getType() : undefined, () => {
                try {
                    return getInventory(pressedTarget).entries;
                } catch (err) {
                    return undefined;
                }
            }),
            reliability: "reliable"
        });

        logTrace(this, `Sent activation for caster=`, caster.toString(16), `and target=`, target.toString(16));
    }

  // The arrival report (ADR-035 point 8's
  // design B, the destination's host takes the arrival). Gorm 0x1aa69's
  // record stood frozen in Highmoon Hall 0x138cc, which nobody hosted, while
  // c2 hosted the Moorside Inn 0x138ce and its engine walked him in the dark
  // (ADR-051 decision 1) to the inn's street door 0x177af. The engine's
  // ActivateRef 19796 (from the ActivateDoor handler 37878) refused him there
  // on the block every bound door carries (ObjectReferenceEx.dealWithRef's
  // kBlockActivate, with him held in kMovementBlocked after it; the
  // hall's door 0x173c6 carried no block and he crossed it), and this seat
  // said nothing: no form held him, so
  // the event went to the presser rule, which reports a door in a hosted
  // cell alone. Now such a walker is reported as a hosted one is,
  // and the server's one door walk judges the report for this game
  // (MpObjectReference::WalkThroughDoor, the Rust cells judge): it accepts
  // only while no game simulates him and the far side is this game's own
  // cell, and then its snippet runs ObjectReference.Activate(walker, true)
  // here, the engine's own transit through the block (Papyrus's
  // BlockActivation idiom, the hosted walker's proven reply). The code assumes that call crosses
  // a walker no seat runs at high process, as it crossed the loaded ones.
  //
  // The walker: an actor from the game files, alive, no puppet (a puppet's
  // activations are its host's), and no game's word here: a word for this
  // game is the hosted walker's report below, and a word "hosted by other" sends nothing
  // (the critic's rate rule). That word does not tell another game from
  // nobody: the server sends isHostedByOther true to every listener of an
  // actor no game simulates (MpObjectReference::UpdateHoster, PartOne's
  // CreateActor props), so a seat that holds a form for a frozen walker never
  // reports his arrival. Rare by the grid: the far side's host stands in the
  // far cell, across the load door from the record, and so is no listener of
  // it.
  // The door: a Door whose activation is blocked, its load door link read
  // (pollLinkedDoors; a first meeting asks and lets the event go, and the
  // walker tries the door again after the engine's blocked package). The far
  // side's host is read as LockService reads it (HostService.hostsRef, by
  // grid square for a persistent exterior door; the server judges the XTEL
  // landing's cell instead, so for an exterior far side whose door stands at
  // a cell's edge the two can name different cells: a refused report, backed
  // off, or a walker never reported, a known edge the inn's interior is
  // clear of). One report per walker and
  // door per window (ARRIVAL_FIRST_MS, doubled after a report that brought no
  // snippet, up to ARRIVAL_MAX_MS); an event inside the window is taken and
  // dropped, so the branches below never report the same door for him. A
  // door whose far side this game does not host is crossed here unreported
  // when none of the walker's place and the door's two sides is watched here
  // (crossUnwatched, crossing (iii)), and goes to those branches as before
  // otherwise. True when this branch took the event; an activate event's
  // context, so the game reads are legal here
  // whether a door is a load door, by the platform's read of its link: a door
  // not read yet is asked for (pollLinkedDoors) and answers no this time, and
  // the walker tries the door again after the engine's blocked package
  private isLoadDoor(localId: number): boolean {
    if (typeof this.sp.linkedDoorOf !== "function") {
      return false;
    }
    const pair = this.sp.linkedDoorOf(localId);
    if (pair === null) {
      if (typeof this.sp.pollLinkedDoors === "function") {
        this.sp.pollLinkedDoors([localId]);
      }
      return false;
    }
    return pair !== 0;
  }

  private reportArrival(e: ActivateEvent, caster: number, target: number): boolean {
    if (caster > LAST_GAME_FILE_ID || target > LAST_GAME_FILE_ID || typeof this.sp.linkedDoorOf !== "function") {
      return false;
    }
    // the door first: most of an NPC's activations (a chair, a container)
    // leave here, before the world model is searched for its word
    const base = e.target.getBaseObject();
    if (!base || base.getType() !== this.sp.FormType.Door || !e.target.isActivationBlocked()) {
      return false;
    }
    const walker = this.sp.Actor.from(e.caster);
    if (!walker || walker.isDead()) {
      return false;
    }
    const host = this.controller.lookupListener(HostService);
    if (host.isMineLocal(caster) || host.isOthersLocal(caster) || this.sp.isPuppet(caster)) {
      return false;
    }
    const pair = this.sp.linkedDoorOf(target);
    if (pair === null) {
      if (typeof this.sp.pollLinkedDoors === "function") {
        this.sp.pollLinkedDoors([target]);
      }
      return false;
    }
    if (pair === 0) {
      return false;
    }
    const far = this.sp.ObjectReference.from(this.sp.Game.getFormEx(pair));
    if (!far) {
      return false;
    }
    if (!host.hostsRef(far)) {
      return this.crossUnwatched(e, caster, target, walker, far, host);
    }
    const now = Date.now();
    const key = `${caster}:${target}`;
    // an entry older than two of the last windows is of another visit, so
    // the window starts again at the first (one old refusal costs no 32 s)
    const kept = this.arrivals.get(key);
    const last = kept !== undefined && now - kept.sentAt <= ARRIVAL_STALE_MS ? kept : undefined;
    // a crossing's window (crossUnwatched's, doubled while he comes back)
    // holds a report back for the first window alone, enough for the
    // crossing's own event: a far side this game hosts now is reported
    const windowMs = last === undefined ? 0 : last.crossing ? Math.min(last.waitMs, ARRIVAL_FIRST_MS) : last.waitMs;
    if (last !== undefined && now - last.sentAt < windowMs) {
      return true;
    }
    const waitMs = last === undefined || last.answered ? ARRIVAL_FIRST_MS : Math.min(last.waitMs * 2, ARRIVAL_MAX_MS);
    if (last !== undefined && !last.answered) {
      logLab("verb:npc-handoff", `door ${idOf(target)}: ${idOf(caster)}'s last arrival report brought no snippet; reported again, the next after ${waitMs / 1000} s`);
    }
    if (this.arrivals.size >= ARRIVALS_MAX && !this.arrivals.has(key)) {
      this.arrivals.clear();
    }
    this.arrivals.set(key, { sentAt: now, waitMs, answered: false, crossing: false });
    this.controller.emitter.emit("sendMessage", {
        message: {
            t: MsgType.Activate,
            data: { caster, target, isSecondActivation: false }
        },
        reliability: "reliable"
    });
    const cell = ObjectReferenceEx.getWorldOrCell(far);
    logLab("verb:npc-handoff", `door ${idOf(target)}: ${idOf(caster)} walks into ${cell.toString(16)}, which this game hosts; its arrival reported`);
    return true;
  }

  // Crossing (iii) (ADR-051 decision 1: an actor no game
  // simulates walks his schedule in each engine's dark, and nothing of it is
  // reported; here that schedule reaches its doors). The case it is for,
  // assumed: when the inn's host stood in the hall first, its
  // client bound the hall's own door 0x173c6 with the block every bound Door
  // carries (ObjectReferenceEx.dealWithRef; a Door is no kind
  // liftsInHostedCell lifts), the block outlives the leave, and the door's
  // far side is the street, which nobody hosts, so reportArrival does not
  // cover it. Once the release rule (PuppetService) frees that seat's copy in the
  // hall's buffer, its engine walks him to that door and the block would
  // refuse him there.
  //
  // The walker has passed reportArrival's admission (from the game files,
  // alive, no game's word held here, this game's or another's, no puppet, a
  // blocked Door with its link read) and the far side is no cell this game
  // hosts. When this game watches none of the walker's own place, the door's
  // and the far side's (HostService.watchesRef: hosts the cell, or has it
  // attached as the release rule reads it, an exterior reference in the
  // player's worldspace by its grid square among the loaded set's), nobody
  // here sees the crossing and our block refusing it is our accident, so the
  // engine's own transit runs here: the door's Activate with the walker and
  // default processing only (Papyrus's BlockActivation idiom,
  // https://ck.uesp.net/wiki/Activate_-_ObjectReference; the arrival's reply, run on
  // this seat). Anything this game watches keeps the block, and the branches
  // below run as before. A known edge: the far side is read at its door's
  // square, while the walker lands at the door's XTEL landing, which at a
  // loaded grid's edge can stand in a square this game renders; the same
  // edge reportArrival names for hostsRef, beside an attached cell the
  // loaded set lacks (the design's risk 6).
  //
  // The window: at most one call per walker and door per ARRIVAL_FIRST_MS,
  // in the arrival's map, marked before the call. A walker back at the same
  // door inside ARRIVAL_STALE_MS did not cross (a crossing that worked puts
  // him on the far side, and a false return leaves him at the door), so the
  // window doubles each time, up to ARRIVAL_MAX_MS, as an unanswered report's
  // does; a crossing of this walker and door after a stale window starts at
  // the first again. The crossing line is written only when the call returns
  // true, so its count is the calls that took; a false return writes the
  // "returned false" line alone.
  //
  // The census: the call is the platform's own direct call (SkyrimPlatform.cpp's
  // worker under PlatformCall::Scope), so the ADR-062 census counts it as
  // "(platform)" (ScriptNatives::CountPlatformCall) and never raises it as a
  // script's consequence, as for the arrival's snippet call; slice 1b leaves
  // ObjectReference.Activate census-only, and the seam's
  // step for the platform's own comes before any verdict. No second
  // crossing: a hosted walker and one with another game's word held
  // here (isOthersLocal) are refused at the admission; an arrival's snippet
  // starts its entry's window again as it lands (onArrivalSnippet), so its
  // own Activate lands inside a window whichever branch it reaches; and this
  // call's own event, if it raises one, lands in this window. Assumed (ActivateRef
  // 19796): default processing only skips the
  // TESActivateEvent, so
  // this call raises no event here at all. Assumed, as for the arrival:
  // the call crosses a walker no seat runs at high process. True when this
  // branch took the event, false for the branches below; the activate event
  // is the platform's update task, so the call is legal here and never
  // inside the engine's own ActivateRef
  private crossUnwatched(e: ActivateEvent, caster: number, target: number, walker: Actor, far: ObjectReference, host: HostService): boolean {
    if (host.watchesRef(walker) || host.watchesRef(e.target) || host.watchesRef(far)) {
      return false;
    }
    const now = Date.now();
    const key = `${caster}:${target}`;
    const kept = this.arrivals.get(key);
    const last = kept !== undefined && now - kept.sentAt <= ARRIVAL_STALE_MS ? kept : undefined;
    if (last !== undefined && now - last.sentAt < last.waitMs) {
      return true;
    }
    // the last crossing of this walker and door, inside the stale window
    const again = last !== undefined && last.crossing ? last : undefined;
    const waitMs = again !== undefined ? Math.min(again.waitMs * 2, ARRIVAL_MAX_MS) : ARRIVAL_FIRST_MS;
    if (again !== undefined) {
      logLab("verb:npc-handoff", `door ${idOf(target)}: ${idOf(caster)} is back at it ${Math.round((now - again.sentAt) / 1000)} s after the last crossing; tried again, the next after ${waitMs / 1000} s`);
    }
    if (this.arrivals.size >= ARRIVALS_MAX && !this.arrivals.has(key)) {
      this.arrivals.clear();
    }
    // answered: no snippet is awaited for a crossing, so a later arrival
    // report of this walker and door starts at the first window
    this.arrivals.set(key, { sentAt: now, waitMs, answered: true, crossing: true });
    const crossed = e.target.activate(e.caster, true);
    if (crossed) {
      logLab("verb:npc-handoff", `door ${idOf(target)}: ${idOf(caster)}'s schedule crosses here unreported (ADR-051 decision 1)`);
    } else {
      logLab("verb:npc-handoff", `door ${idOf(target)}: its Activate for ${idOf(caster)} returned false`);
    }
    return true;
  }

  // the server's answer to an arrival report: its snippet
  // (ObjectReference.Activate on the door, the walker and true as its
  // arguments) marks the window answered, so the next report waits the first
  // window again, and starts that window as it lands (sentAt now, waitMs the
  // first): the snippet's own Activate, if it raises an event, lands inside
  // a window in reportArrival and crossUnwatched alike, however late the
  // snippet came. A message's context: JS state
  // alone, no game call
  private onArrivalSnippet(event: ConnectionMessage<SpSnippetMessage>): void {
    const msg = event.message;
    if (this.arrivals.size === 0 || msg.class.toLowerCase() !== "objectreference" || msg.function.toLowerCase() !== "activate") {
      return;
    }
    const arg = Array.isArray(msg.arguments) ? msg.arguments[0] : undefined;
    const walkerId = arg !== null && typeof arg === "object" && typeof arg.formId === "number" ? snippetIdToLocalId(arg.formId) : 0;
    const doorId = snippetIdToLocalId(msg.selfId);
    if (!walkerId || !doorId) {
      return;
    }
    const arrival = this.arrivals.get(`${walkerId}:${doorId}`);
    if (arrival !== undefined && !arrival.answered) {
      const now = Date.now();
      logTrace(this, `door ${doorId.toString(16)}: the server walks ${walkerId.toString(16)} through here, its snippet in ${now - arrival.sentAt} ms`);
      arrival.answered = true;
      arrival.sentAt = now;
      arrival.waitMs = ARRIVAL_FIRST_MS;
    }
  }

  // The presser rule (a trigger volume's entry is its presser's
  // owner's, the root rule).
  // With the presser rule on, the platform's gate passes a trigger's
  // OnTriggerEnter only on the seat that owns its presser (its own player, an
  // NPC it simulates, a body in a cell it hosts), so a trap family trigger
  // fires on that seat alone. That seat reports the firing's first links (the
  // root), the server relays them to the cell's other games, and each of
  // their engines plays the root (RelayedActivationService) and propagates
  // the rest itself (a linker's nine children, the rocks): the cause crosses,
  // each engine computes the consequences (the plan's read 5). The marks: the
  // gate's triggerEntry on a family trigger (pressed here) and the trigger's
  // own activation (fired here), each for FIRED_MS. A trigger's own
  // activation (caster the target): a family trigger's is marked and
  // reported from this seat, whichever seat it is (the server admits a seat
  // with the cell loaded and an actor in reach); any other trigger's by the
  // cell's host, as before. A linked pair, in order: (1) the relay's own play
  // is not reported again; (2) a pair whose caster is a family trigger
  // pressed or fired here within FIRED_MS, and not itself played here by a
  // relay in that window, is the root, reported whatever its target; (3) a
  // pair whose caster and target are both in the family (the trap rule's
  // test) is a later link, each seat's own: a family caster's script runs on
  // every seat (the linker 0xb6d3e is TrapTriggerBase, so the rocks stay
  // later links); (4) anything else is the cell's host's, as before, a
  // mechanism activating a family target among them (the puzzle lever
  // 0xaa8c3's darts, the pull chains 0xfda45 and 0xfda43's blades: no family
  // trigger, so its pair is the host's to report). An exempt trigger (the
  // fallback, getTrapRole's exempt: every seat's engine fires it) is
  // never a root and its own activation is the cell host's report, so its
  // pairs take steps (3) and (4) as the trap rule's test did and no seat fires it
  // twice. The code assumes that
  // the press mark or the trigger's own activation reaches
  // this service before the pair it causes (the lines' order reads it). An
  // activate event's context: the game reads are legal here
  private judgeByPresser(e: ActivateEvent, caster: number, target: number): void {
    const now = Date.now();
    const relays = this.controller.lookupListener(RelayedActivationService);
    if (caster === target) {
      const own = ObjectReferenceEx.trapRole(caster);
      if (own !== null && own.family && own.trigger === true && own.exempt !== true) {
        this.markFired(caster, now);
        logLab(TAG, `trap ${idOf(target)} fired here by ${idOf(caster)}: its own activation, reported`);
        this.sendOwnActivation(target);
        return;
      }
      if (this.controller.lookupListener(HostService).isHostedHere(e.target)) {
        this.sendOwnActivation(target);
      }
      return;
    }
    if (relays.wasPlayedHere(target, caster)) {
      logLab(TAG, `trap ${idOf(target)} fired here by ${idOf(caster)}: the relay's own play, not reported again`);
      return;
    }
    const role = ObjectReferenceEx.trapRole(caster);
    if (role !== null && role.family && role.trigger === true && role.exempt !== true && this.firedHere(caster, now) && !relays.wasRelayPlayed(caster, now)) {
      logLab(TAG, `trap ${idOf(target)} fired here by ${idOf(caster)}: the presser's owner's firing, reported`);
      this.reportLinked(caster, target);
      return;
    }
    if (role !== null && role.family && ObjectReferenceEx.isTrapFamily(target)) {
      logLab(TAG, role.exempt === true
        ? `trap ${idOf(target)} fired here by ${idOf(caster)}: every seat fires the trap family itself, not reported`
        : `trap ${idOf(target)} fired here by ${idOf(caster)}: a later link of a firing, each seat's own`);
      return;
    }
    if (this.controller.lookupListener(HostService).isHostedHere(e.target)) {
      this.reportLinked(caster, target);
    }
  }

  // a trigger's own activation (a reference activating itself: TrapTriggerBase,
  // PressurePlate and Tripwire all activate(self)) as a record for the server,
  // which notes where and when, activates nothing and checks a hazard death
  // against it (ADR-048's B)
  private sendOwnActivation(target: number) {
    const remoteTrigger = localIdToRemoteId(target);
    if (!remoteTrigger) {
      return;
    }
    this.controller.emitter.emit("sendMessage", {
        message: {
            t: MsgType.Activate,
            data: { caster: remoteTrigger, target: remoteTrigger, isSecondActivation: false }
        },
        reliability: "reliable"
    });
    logTrace(this, `Sent a trigger's own activation for `, remoteTrigger.toString(16));
  }

  // a family trigger pressed (the gate's triggerEntry) or fired (its own
  // activation) here, a mark held for FIRED_MS; JS state alone
  private markFired(localId: number, now: number) {
    if (this.firedAt.size >= FIRED_MAX && !this.firedAt.has(localId)) {
      this.firedAt.clear();
    }
    this.firedAt.set(localId, now);
  }

  private firedHere(localId: number, now: number): boolean {
    const at = this.firedAt.get(localId);
    return at !== undefined && now - at <= FIRED_MS;
  }

  // the platform's triggerEntry (a tick task from the gate's presser rule; no
  // game call in its handler, JS state alone): an owned presser's entry into
  // a family trigger marks it pressed here; one into a world trigger in a
  // cell this seat does not host (family false) waits for the update, which
  // relays it to the cell's host. A leave of a family trigger marks
  // nothing
  private onTriggerEntry(e: TriggerEntryEvent) {
    if (!this.presserRule) {
      return;
    }
    const { refrId, presserId } = e;
    if (typeof refrId !== "number" || typeof presserId !== "number" || refrId === 0 || presserId === 0) {
      return;
    }
    // ADR-063's toucher: the gate's claim (this game's player entered a
    // family trigger it does not hold, its enter held for the word) and its
    // release (the last body left one this game holds)
    const touch = this.toucher ? touchOfTell(e) : null;
    if (touch !== null) {
      this.sendTriggerTouch(refrId, touch);
      return;
    }
    const enter = e.enter === true;
    if (e.family === true) {
      if (enter) {
        this.markFired(refrId, Date.now());
        logLab(TAG, `trigger entry ${idOf(refrId)} by ${idOf(presserId)} (enter): a family trigger, pressed here`);
      }
      return;
    }
    if (this.entries.length >= ENTRIES_MAX) {
      logTrace(this, `trigger entry ${idOf(refrId)} by ${idOf(presserId)} dropped: ${ENTRIES_MAX} entries already wait for the update`);
      return;
    }
    this.entries.push({ refrId, presserId, enter });
  }

  // The trigger-entry relay, the update's half: each entry into a world trigger in a cell this
  // seat does not host goes to the server as an Activate with its entry (1
  // OnTriggerEnter, 2 OnTriggerLeave), the trigger as its target and the
  // presser as the caster the wire names (the plan's 1(a): 0x14 for this
  // seat's own player, else an actor it simulates, by its server id; any
  // other presser is none of this seat's to report), at most ENTRIES_PER_S a
  // second. The server relays it to the cell's host alone, whose engine runs
  // the script with the presser's figure as akActionRef
  // (RelayedActivationService.playEntry)
  private sendEntries() {
    if (this.entries.length === 0) {
      return;
    }
    const entries = this.entries;
    this.entries = [];
    const host = this.controller.lookupListener(HostService);
    for (const { refrId, presserId, enter } of entries) {
      const head = `trigger entry ${idOf(refrId)} by ${idOf(presserId)} (${enter ? "enter" : "leave"})`;
      const caster = presserId === PLAYER_ID ? PLAYER_ID : host.isMineLocal(presserId) ? localIdToRemoteId(presserId) : 0;
      const target = localIdToRemoteId(refrId);
      if (!caster || !target || target > LAST_GAME_FILE_ID) {
        logTrace(this, `${head}: not relayed, ${!caster ? "the presser is none of this seat's" : "the trigger has no game-file id"}`);
        continue;
      }
      if (!this.entryBudget.take()) {
        logTrace(this, `${head}: not relayed, past ${ENTRIES_PER_S} entries a second`);
        continue;
      }
      this.controller.emitter.emit("sendMessage", {
          message: {
              t: MsgType.Activate,
              data: { caster, target, isSecondActivation: false, entry: enter ? 1 : 2 }
          },
          reliability: "reliable"
      });
      logLab(TAG, `${head}: relayed to the cell's host`);
    }
  }

  // ADR-068's held entries: an NPC standing
  // inside a world trigger at this seat's own load enters it before the
  // grant, its owner undecided here, so the platform's gate blanks the enter
  // and holds it (FridaHooks.cpp, the held entries; the engine raises
  // no second enter after the grant). The platform replays a held enter once
  // through SendTriggerEvent's body when its presser is this seat's by the
  // gate's own owner test and its trigger stands in a cell this seat hosts;
  // it is asked through TESModPlatform.ReplayHeldEntries at the update after
  // the one that saw this seat's own hosting state change (HostService.
  // ownerFlips: a cell's gate opened, an actor marked hosted or promoted),
  // so never inside the change (the read's puppet flag cleared after
  // setHosted, in the same pass), once an update at most while changes keep
  // coming, and again HELD_AGAIN_MS after an answer that still holds some;
  // not while nothing changed. A platform without the native says so once
  // and is asked no more
  private replayHeldEntries() {
    if (this.replayHeldMissing) {
      return;
    }
    this.heldUpdates += 1;
    const flips = this.controller.lookupListener(HostService).ownerFlips();
    if (flips !== this.ownerFlipsSeen) {
      this.ownerFlipsSeen = flips;
      if (this.heldAskAt === 0) {
        this.heldAskAt = this.heldUpdates + 1;
      }
    }
    const now = Date.now();
    if (this.heldAgainAtMs !== 0 && now >= this.heldAgainAtMs) {
      this.heldAgainAtMs = 0;
      if (this.heldAskAt === 0) {
        this.heldAskAt = this.heldUpdates;
      }
    }
    if (this.heldAskAt === 0 || this.heldUpdates < this.heldAskAt) {
      return;
    }
    this.heldAskAt = 0;
    let raw: unknown;
    try {
      raw = this.sp.callNative("TESModPlatform", "ReplayHeldEntries", undefined);
    } catch (e) {
      const text = String(e);
      if (text.indexOf("Native function not found") !== -1) {
        this.replayHeldMissing = true;
        logLab(TAG, `ReplayHeldEntries unavailable on this platform (${text}); an entry held at a load is not replayed`);
        return;
      }
      logError(this, `ReplayHeldEntries threw (${text.slice(0, 64)})`);
      return;
    }
    let answer: Record<string, unknown> = {};
    try {
      const parsed: unknown = typeof raw === "string" && raw !== "" ? JSON.parse(raw) : {};
      if (parsed !== null && typeof parsed === "object") {
        answer = parsed as Record<string, unknown>;
      }
    } catch (e) {
      logError(this, `ReplayHeldEntries answered no JSON (${String(raw).slice(0, 64)})`);
      return;
    }
    const count = (key: string): number => (typeof answer[key] === "number" ? (answer[key] as number) : 0);
    const replayed = count("replayed");
    const refused = count("refused");
    const expired = count("expired");
    const held = count("held");
    if (replayed + refused + expired > 0) {
      logLab(TAG, `held trigger entries: ${replayed} replayed, ${refused} refused, ${expired} expired, ${held} still held`);
    }
    this.heldAgainAtMs = held > 0 ? now + HELD_AGAIN_MS : 0;
  }

  // ADR-063's toucher over the presser rule's triggers: the client setting
  // triggerToucher, on unless false, told to the platform's gate through
  // setTriggerToucher (off by default there); on only with the presser rule
  // on and the platform taking it
  private startToucher(): boolean {
    const settings = this.sp.settings["skymp5-client"] as Record<string, unknown> | undefined;
    const on = !(settings && settings["triggerToucher"] === false);
    try {
      if (this.sp.setTriggerToucher(on) === false || !on) {
        logTrace(this, on ? "setTriggerToucher(true) refused: a trigger runs on each presser's own game" : "triggerToucher is off in settings: a trigger runs on each presser's own game");
        return false;
      }
    } catch (e) {
      logLab(TAG, `setTriggerToucher unavailable on this platform (${e}); a trigger runs on each presser's own game`);
      return false;
    }
    logTrace(this, "the toucher is on: a trigger is the game's whose player entered it first, until its last body leaves");
    return true;
  }

  // a trigger's claim (touch 4) or release (touch 5), PropClaim's list of one
  private sendTriggerTouch(refrId: number, touch: number) {
    this.controller.emitter.emit("sendMessage", {
      message: { t: MsgType.PropClaim, refrs: [refrId], touch },
      reliability: "reliable",
    });
    logLab(TAG, `trigger ${idOf(refrId)} ${touch === TOUCH_TRIGGER ? "claimed (touch 4): its enter held for the word" : "emptied here, released (touch 5)"}`);
  }

  // the server's word on a family trigger, read off the message as it lands
  // (JS state alone, a message's context) and given to the platform at the
  // update (TESModPlatform.TriggerWord), at most TRIGGER_WORDS_MAX waiting
  private onTriggerWord(e: ConnectionMessage<PropOwnerMessage>) {
    const m = e.message;
    if (typeof m.refr !== "number" || m.refr === 0 || m.refr >= 0xff000000) {
      return;
    }
    if (this.triggerWords.length >= TRIGGER_WORDS_MAX) {
      logTrace(this, `trigger word for ${idOf(m.refr)} dropped: ${TRIGGER_WORDS_MAX} words already wait for the update`);
      return;
    }
    const myId = this.controller.lookupListener(RemoteServer).getMyRemoteRefrId();
    this.triggerWords.push({ refr: m.refr, word: wordOf(m.player, myId) });
  }

  // the update's half: each waiting word on a family trigger goes to the
  // platform, which replays a grant's held enters; its answer may ask a claim
  // again or the release
  private sendTriggerWords() {
    if (this.triggerWords.length === 0) {
      return;
    }
    const words = this.triggerWords;
    this.triggerWords = [];
    for (const { refr, word } of words) {
      if (ObjectReferenceEx.trapRole(refr)?.trigger !== true) {
        continue;
      }
      const target = ObjectReference.from(this.sp.Game.getFormEx(refr));
      if (!target) {
        continue;
      }
      let raw: unknown;
      try {
        raw = this.sp.callNative("TESModPlatform", "TriggerWord", undefined, target, word);
      } catch (e) {
        logLab(TAG, `TriggerWord unavailable on this platform (${String(e).slice(0, 64)}); the word on ${idOf(refr)} reaches no trigger`);
        continue;
      }
      for (const touch of touchesOfAnswer(raw)) {
        this.sendTriggerTouch(refr, touch);
      }
      logTrace(this, `trigger word ${word} on ${idOf(refr)}: ${String(raw).slice(0, 120)}`);
    }
  }

  // the presser rule's A/B switch: the client
  // setting triggerPresser, on unless false (ScriptStateService's read of
  // scriptRecord), told to the platform's gate through setTriggerPresserRule
  // (off by default in the platform, so an older client keeps the per-seat trap firing). The rule
  // is on here only when the platform took it: a platform without the event
  // or the export keeps the trap rule's branches on both sides, said once
  private startPresserRule(): boolean {
    const settings = this.sp.settings["skymp5-client"] as Record<string, unknown> | undefined;
    if (settings && settings["triggerPresser"] === false) {
      logTrace(this, "triggerPresser is off in settings: the trap family's own branches stand, no trigger entry is relayed");
      try {
        this.sp.setTriggerPresserRule(false);
      } catch (e) {
        // an older platform: its gate has no presser rule to turn off
      }
      return false;
    }
    try {
      this.controller.on("triggerEntry", (e) => this.onTriggerEntry(e));
    } catch (e) {
      logLab(TAG, `triggerEntry unavailable on this platform (${e}); the trap family's own branches stand`);
      return false;
    }
    try {
      if (this.sp.setTriggerPresserRule(true) === false) {
        logError(this, "setTriggerPresserRule(true) refused; the trap family's own branches stand");
        return false;
      }
    } catch (e) {
      logLab(TAG, `setTriggerPresserRule unavailable on this platform (${e}); the trap family's own branches stand`);
      return false;
    }
    logTrace(this, "the presser rule is on: a trigger's entry is its presser's owner's");
    return true;
  }

  // the trigger's own calls from its firing
  // seat: the look's
  // A/B switch, the client setting triggerLook (on unless false), told to the
  // platform's gate through setTriggerLook the way the presser rule is (off
  // by default there); the look acts only with the presser rule on, so it is
  // told off whenever that rule is off here. Beside it the fallback lever,
  // triggerPresserExempt (the script classes whose non-owned presses the
  // presser rule passes, the trap rule's per-seat firing for them; empty by default,
  // a fallback list), told through
  // setTriggerPresserExempt. A platform without an export says so once
  private startTriggerLook(presserOn: boolean): void {
    const settings = this.sp.settings["skymp5-client"] as Record<string, unknown> | undefined;
    const off = settings !== undefined && settings["triggerLook"] === false;
    const look = presserOn && !off;
    if (off) {
      logTrace(this, "triggerLook is off in settings: a trigger's own calls stay each seat's");
    }
    try {
      if (this.sp.setTriggerLook(look) === false && look) {
        logError(this, "setTriggerLook(true) refused; a trigger's own calls stay each seat's");
      } else if (look) {
        logTrace(this, "the trigger look is on: a firing's own calls cross from its firing seat");
      }
    } catch (e) {
      if (look) {
        logLab(TAG, `setTriggerLook unavailable on this platform (${e}); a trigger's own calls stay each seat's`);
      }
    }
    if (!presserOn) {
      return;
    }
    const listed: unknown = settings !== undefined ? settings["triggerPresserExempt"] : undefined;
    const exempt = Array.isArray(listed) ? listed.filter((x): x is string => typeof x === "string" && x !== "") : [];
    if (listed !== undefined && (!Array.isArray(listed) || exempt.length !== listed.length)) {
      logError(this, "triggerPresserExempt is not a list of script class names; its other entries are ignored");
    }
    try {
      if (this.sp.setTriggerPresserExempt(exempt) === false) {
        logError(this, `setTriggerPresserExempt refused ${exempt.length} class(es)`);
      } else if (exempt.length > 0) {
        logLab(TAG, `presser rule exempt (each seat's own trap family): ${exempt.join(", ")}`);
      }
    } catch (e) {
      if (exempt.length > 0) {
        logLab(TAG, `setTriggerPresserExempt unavailable on this platform (${e}); no class is exempt`);
      }
    }
  }

  // M4: a linked activation this game's engine
  // ran (a plate firing its spike wall, a lever opening its portcullis)
  // reported for the server to judge against the game files' activation
  // parents and relay to the cell's other games; at most eight a second leave
  // this game (the server's own bound), the rest are dropped here, a bound
  // on how many engine-internal activations a dungeon cell
  // raises.
  private reportLinked(caster: number, target: number) {
    if (!this.linkedBudget.take()) {
      return;
    }
    const remoteCaster = localIdToRemoteId(caster);
    const remoteTarget = localIdToRemoteId(target);
    if (!remoteCaster || !remoteTarget) {
      return;
    }
    this.controller.emitter.emit("sendMessage", {
        message: {
            t: MsgType.Activate,
            data: { caster: remoteCaster, target: remoteTarget, isSecondActivation: false }
        },
        reliability: "reliable"
    });
    logTrace(this, `Sent a linked activation of `, remoteTarget.toString(16), `by`, remoteCaster.toString(16));
  }

  // eight linked activations a second from this game
  private readonly linkedBudget = new SecondWindow(8);

  // whether the presser rule is on here (the setting and the
  // platform's answer), the family triggers pressed or fired here by when,
  // the entries waiting for the update, and their own window
  private readonly presserRule: boolean;
  private readonly firedAt = new Map<number, number>();
  private entries: { refrId: number; presserId: number; enter: boolean }[] = [];
  // ADR-063's toucher: on with the presser rule unless triggerToucher is false, and the server's words on family triggers for the update
  private toucher = false;
  private triggerWords: { refr: number; word: 0 | 1 | 2 }[] = [];
  private readonly entryBudget = new SecondWindow(ENTRIES_PER_S);
  // the owner flips seen (HostService.ownerFlips), this service's
  // update count, the update at which the platform's held entries are asked
  // (0 for none due), when they are asked again, and an older platform
  // without the native
  private ownerFlipsSeen = 0;
  private heldUpdates = 0;
  private heldAskAt = 0;
  private heldAgainAtMs = 0;
  private replayHeldMissing = false;
  // the arrival reports and crossings by walker and door
  // ("<walker>:<door>", local ids), each with its window (from sentAt: the
  // report's or the crossing's time, or the snippet's once one answers),
  // whether a snippet answered it, and whether it is a crossing (iii)'s
  private readonly arrivals = new Map<string, { sentAt: number; waitMs: number; answered: boolean; crossing: boolean }>();

};

// a count within a rolling one-second window
class SecondWindow {
  constructor(private readonly most: number) {}
  take(): boolean {
    const now = Date.now();
    if (now - this.startMs >= 1000) {
      this.startMs = now;
      this.count = 0;
    }
    if (this.count >= this.most) {
      return false;
    }
    this.count += 1;
    return true;
  }
  private startMs = 0;
  private count = 0;
}
