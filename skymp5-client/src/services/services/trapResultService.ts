import { ObjectReference, SendPapyrusEventHook } from 'skyrimPlatform';

import { ObjectReferenceEx } from '../../extensions/objectReferenceEx';
import { logError, logLab, logTrace } from '../../logging';
import { MsgType } from '../../messages';
import { afterWrite, servedPlan } from '../../sync/destructionRecord';
import { destroyedWaitsForOwnCopy, presserRule } from '../../sync/trapGrace';
import { localIdToRemoteId, remoteIdToLocalId } from '../../view/worldViewMisc';
import { ConnectionMessage } from '../events/connectionMessage';
import { CreateActorMessage } from '../messages/createActorMessage';
import { DestructionStageMessage } from '../messages/destructionStageMessage';
import { ClientListener, CombinedController, Sp } from './clientListener';

const TAG = 'verb:traps';
// game-file references end where the server's copies begin; the validator
// refuses a refr at 0xff000000 and up (a copy carries no game-file result)
const LAST_GAME_FILE_ID = 0xfeffffff;
// the validator's rate (a burst of 8, then 2 a second), mirrored as a bucket
// so a burst of reports waits here a moment instead of being refused there
const REPORT_BURST = 8;
const REPORT_PER_S = 2;
// a record waits this long for its reference's 3D (the create word's
// onceLoad comes first; UNMEASURED), then is tried on the reference as it is
const APPLY_WAIT_MS = 10_000;
// the apply's damage through the engine's own DamageObject, in health points
// a call: DAMAGE_FIRST, doubled after a call that leaves the stage where it
// was and back to DAMAGE_FIRST after a rise, at most DAMAGE_MAX a call and
// DAMAGE_CALLS calls a record. A stage is a share of the base's destruction
// health (DSTD's health and each stage's healthPercentage, CommonLibSSE-NG
// include/RE/B/BGSDestructibleObjectForm.h), which no export reads.
// UNMEASURED: a step that crosses two stages' shares at once lands a stage
// past the record, and a stage that caps damage stops the climb (said)
const DAMAGE_FIRST = 1;
const DAMAGE_MAX = 32;
const DAMAGE_CALLS = 64;
// a reference stays this seat's own apply this long after its last call, so
// a stage change of a live relay's apply (which no blank covers) is not
// reported back (UNMEASURED); a served record's blank is lifted one update
// after the last call (the platform's blank runs before the event hook), not
// in the same turn: DamageObject is latent, and the engine may raise the
// stage's events inside the calls or after their promises resolve
// (each one blanked is logged, the platform's
// "blanked: raised while the
// server's record is applied to it" line). The engine's own stage effects
// (a destructible's stage explosion placed by its stage data, script or
// not) are no Papyrus event, so no blank covers them: a declared limit
const SETTLE_MS = 500;
// a LIVE record's destroyed flag (a relay, not a served record) waits this
// long before this seat sets it, so this seat's own copy, already firing for
// the figure it saw, fires its children first (every seat fires
// the family itself, the trap fires in both games). In
// Embershard's three rockfall runs the
// record of tripwire 0xb6d3f was applied on the non-tripping seat 133, 150 and
// 140 ms before that seat's own SetDestroyed (Tripwire.onBeginState's, whose
// Activate(self) comes earlier in the same state, unlogged), and that seat's
// wire forwarded nothing to its linker 0xb6d3e: no "fired here" line there in
// any run against 9 or 10 on the tripper, the rigged platform 0xb6d47 never
// broken and its dust never raised. The assumed cause: a destroyed reference's
// activation forwards nothing to its activate children (the tripper's own
// forward came 450 ms after its script's SetDestroyed, which follows the
// Activate call, so the flag is read before that). Its own script's
// SetDestroyed (Tripwire's DoNothing state) ends a firing here, so the wait
// lets the copy fire at most once and the record deafens it after the wait
// when it never fired (UNMEASURED: the runs needed about 150 ms). A served
// record (a late joiner, a restart) is applied at once, as before, and so are
// a record that waited for its reference's 3D (a copy with no 3D saw no
// figure: the spent blank's own case) and one that climbed a stage here (the
// climb's own stage handler is that copy's firing). Under the presser rule a
// trigger fires only on the game whose player set it off, so this seat's copy
// of a trigger never fires and its live record applies at once too
// (src/sync/trapGrace.ts); the wait stands where this seat's copy may still fire
const FIRE_GRACE_MS = 3000;
const KNOWN_MAX = 4096;

type PendingRecord = {
  remote: number;
  stage: number;
  destroyed: boolean;
  served: boolean;
  // a served record's: this seat knew the reference destroyed before the
  // word (a flag the copy may hold that no read of a plain reference shows)
  knewDestroyed: boolean;
  // it waited for its reference (no reference, or no 3D, on an update)
  late: boolean;
  since: number;
};

// ADR-068 (traps follow the interaction:
// a single-use result recorded once).
// The reporter: a trap family reference's SetDestroyed(true) from the
// scriptCalls batch (ScriptCallService hands it over; the platform batches
// that state row for a family reference, which every seat runs), and a
// destruction stage's rise heard through Skyrim Platform's Papyrus event hook,
// filtered in native to game-file references and OnDestructionStageChanged
// alone and read on the next update (GetCurrentDestructionStage):
// reported as DestructionStage by every seat whose engine reached the step,
// the cell's host or a guest alike, a family reference or any other
// destructible ("reported by the seat that
// caused it or saw it first"; the server's OnDestructionStage takes a report
// from any game with the reference's cell loaded and keeps the first report of
// each step, so the host's and a guest's reports of one step do not double),
// and only past what this seat knows (its own reports and the server's
// records). A guest's report of a reference in a cell another seat hosts
// reaches that host as a live relay, applied there by the receiver below
// (a guest's break of Arvel's web 1fc43 waited for the
// host's engine, which never saw it). Assumed: the host's own
// scripts answer the relay's climb (1fc43's MS13WebDestructibleSCRIPT); its
// stage 15 came from the host's own break, not a relay. The read that settles
// it compares both seats: the guest's "trap result 1fc43: stage 1 ...
// reported", then the host's "applied from the record" and its MS13 stage 15
// within a second. UNMEASURED for 1fc43 (its destruction data is unread): a
// climb step that crosses two stages (0 to 2, the web's destroyed stage per
// a host's report, where the host's script can skip stage 15), or a hit from
// the guest's figure landing during the climb, leaves the host a stage past
// the record and the guest, and nothing reports it: a rise heard while this
// seat applies or settles is dropped (report()), and an event raised inside
// the platform's call never reaches JavaScript (FridaHooks.cpp
// OnSendEventEnter's platform pass returns before
// EventsApi::SendPapyrusEventEnter). The applied line names the stage reached
// and an overshoot logs an error; whether an overshoot is reported, so the
// world follows the host, is a later design call, not made here. The
// receiver: a record ahead of this engine's copy applied with the engine's own
// calls, DamageObject until the record's stage then SetDestroyed, which are
// the platform's own calls (the seam tallies them "(platform)" and batches
// none, so nothing applied here is reported back); a served record (a late
// subscriber, a restart) under the platform's apply blank (setRecordApplying:
// the gate blanks every Papyrus event to the reference meanwhile), so a late
// joiner's oil lamp never replays its fall, a live relay without it, so the
// reference's own scripts answer the step as the reporter's did (the
// assumption above, for a live relay's climb too), its destroyed
// flag after FIRE_GRACE_MS so this seat's own copy fires first. Every form is
// taken again by id after a wait (a wrapper lives one Papyrus update).
//
// The record moves back by its owner's script alone (wire-rules destruction's
// write: ClearDestruction, SetDestroyed(false); sync/destructionRecord). Such
// a write, this seat's own script's or one the server relayed and this seat
// ran, lowers what this seat knows of the reference (noteWrite), so its next
// rise is reported again. And a served record is the record as it stands, in
// both directions: a game keeps its copy of a reference while it runs, so a
// copy spent when this seat left can be behind its owner's reset when it
// comes back; the apply clears such a copy (ClearDestruction) and lifts a
// destroyed flag the record lacks before any climb.
//
// Lines for the lab: "trap result <refr>: stage <n>, destroyed <b> reported",
// "trap result <refr> applied from the record: stage <n>, destroyed <b> (here
// stage <m>)", "trap result <refr> from the record: here already", "trap result
// <refr>: the record's destroyed waits <ms> ms for this seat's own copy",
// "trap result <refr>: destroyed here before the record's wait ended", "trap
// result <refr>: the record's destroyed applied after <ms> ms, this seat's own
// copy unfired"; the applied line's parenthesis goes on ", reached <k> after
// <c> call(s))", the stage the climb reached and its DamageObject calls.
export class TrapResultService extends ClientListener {
  constructor(
    private sp: Sp,
    private controller: CombinedController,
  ) {
    super();
    const self = this;
    // Skyrim Platform's Handler takes enter AND leave (Handler.cpp wraps both
    // unconditionally: without leave the add throws "Invalid argument" at the
    // plugin's start): a variable, not a literal, under the published typing
    // that declares enter alone
    const handler = {
      enter(ctx: SendPapyrusEventHook.Context) {
        self.heard.add(ctx.selfId);
      },
      leave() {},
    };
    // the hook's patterns are case-exact (Handler.cpp) while the engine's
    // events are case-blind, and a vanilla script may intern another casing
    // (the whale's cause): both spellings
    // registered, as the pillars' patterns are
    this.sp.hooks.sendPapyrusEvent.add(
      handler,
      1,
      LAST_GAME_FILE_ID,
      'OnDestructionStageChanged',
    );
    this.sp.hooks.sendPapyrusEvent.add(
      handler,
      1,
      LAST_GAME_FILE_ID,
      'onDestructionStageChanged',
    );
    this.controller.emitter.on('destructionStageMessage', (e) =>
      this.onRecord(e),
    );
    this.controller.emitter.on('createActorMessage', (e) =>
      this.onCreateActor(e),
    );
    this.controller.on('update', () => this.onUpdate());
  }

  // ScriptCallService's: the batch's SetDestroyed on a family reference. JS
  // state alone (the batch's context allows no game call); read on the update
  noteSetDestroyed(localId: number, destroyed: boolean) {
    if (!destroyed || localId === 0) {
      return;
    }
    this.toReport.set(localId, true);
  }

  // an owner's write to a reference's destruction: this seat's own script's
  // (ScriptCallService's record row) or one the server relayed and this seat
  // ran (SpSnippetService). What this seat knows follows it, so the
  // reference's next rise is reported again; a rise still waiting here for
  // the reference came before the write and follows it too (a record to
  // apply, a destroyed flag's wait, a flag to report). JS state alone
  noteWrite(localId: number, fn: string, on: boolean) {
    if (localId === 0 || localId > LAST_GAME_FILE_ID) {
      return;
    }
    const remote = localIdToRemoteId(localId);
    const known = remote ? this.known.get(remote) : undefined;
    if (remote && known !== undefined) {
      this.known.set(remote, afterWrite(known, fn, on));
    }
    const copy = remote ? this.copies.get(remote) : undefined;
    if (remote && copy !== undefined) {
      this.copies.set(remote, afterWrite(copy, fn, on));
    }
    const queued = this.records.get(localId);
    if (queued !== undefined) {
      const after = afterWrite(queued, fn, on);
      if (after.stage === 0 && !after.destroyed && !queued.served) {
        this.records.delete(localId);
      } else {
        queued.stage = after.stage;
        queued.destroyed = after.destroyed;
      }
    }
    if (!afterWrite({ stage: 0, destroyed: true }, fn, on).destroyed) {
      this.destroyLater.delete(localId);
      if (this.toReport.get(localId) === true) {
        this.toReport.set(localId, false);
      }
    }
    logLab(
      TAG,
      `trap result ${localId.toString(16)}: its owner's ${fn}${fn.toLowerCase() === 'setdestroyed' ? `(${on})` : ''} noted, known ${known ? `stage ${known.stage}, destroyed ${known.destroyed}` : 'nothing'} before`,
    );
  }

  // a record from the server, relayed or served: JS state alone here (a
  // message handler may call no native), applied on the update. What this
  // seat knows rises to it at once, so a report of the same step is not sent
  private onRecord(e: ConnectionMessage<DestructionStageMessage>) {
    const m = e.message;
    // what this seat's copy was last brought to (it outlives a reconnect,
    // which empties `known`)
    const knew = this.copies.get(m.refr);
    const stale =
      m.served &&
      knew !== undefined &&
      (knew.stage > m.stage || (knew.destroyed && !m.destroyed));
    // ADR-068 amendment B (rung 4): the word also
    // carries a reference's ref state now; one with no destruction step
    // (stage 0, not destroyed) is RefStateService's alone, and every word
    // with a step takes the path below as before. A served word behind what
    // this seat knows is the record after its owner's write: it takes the
    // path below too, step or none
    if (
      (m.disabled !== undefined || m.deleted !== undefined) &&
      m.stage === 0 &&
      !m.destroyed &&
      !stale
    ) {
      return;
    }
    const localId = remoteIdToLocalId(m.refr);
    if (!localId) {
      return;
    }
    if (stale) {
      // the record as it stands: what this seat knows goes back to it, and
      // a rise queued before the word is behind it
      this.known.set(m.refr, { stage: m.stage, destroyed: m.destroyed });
      this.copies.set(m.refr, { stage: m.stage, destroyed: m.destroyed });
      const before = this.records.get(localId);
      this.records.set(localId, {
        remote: m.refr,
        stage: m.stage,
        destroyed: m.destroyed,
        served: true,
        knewDestroyed: knew.destroyed,
        late: before ? before.late : false,
        since: before ? before.since : Date.now(),
      });
      this.destroyLater.delete(localId);
      return;
    }
    this.know(m.refr, m.stage, m.destroyed);
    const queued = this.records.get(localId);
    this.records.set(localId, {
      remote: m.refr,
      stage: Math.max(m.stage, queued ? queued.stage : 0),
      destroyed: m.destroyed || (queued ? queued.destroyed : false),
      served: m.served || (queued ? queued.served : false),
      knewDestroyed: queued ? queued.knewDestroyed : false,
      late: queued ? queued.late : false,
      since: queued ? queued.since : Date.now(),
    });
  }

  // the player's own actor is created: a fresh table on the server's side (a
  // login, a reconnect, a restart), which serves its records again
  private onCreateActor(e: ConnectionMessage<CreateActorMessage>) {
    if (e.message.isMe) {
      this.known.clear();
    }
  }

  private onUpdate() {
    const now = Date.now();
    if (this.settling.size > 0) {
      this.settle(now);
    }
    if (this.heard.size > 0) {
      this.heard.forEach((localId) => {
        if (!this.toReport.has(localId)) {
          this.toReport.set(localId, false);
        }
      });
      this.heard.clear();
    }
    if (this.toReport.size > 0) {
      this.report(now);
    }
    if (this.records.size > 0) {
      this.applyRecords(now);
    }
    if (this.destroyLater.size > 0) {
      this.destroyDue(now);
    }
  }

  private report(now: number) {
    this.refill(now);
    for (const [localId, setDestroyed] of Array.from(this.toReport.entries())) {
      // this seat's own apply of a record: the record's step, known already
      // (a climb past it is dropped too, the class comment's UNMEASURED
      // limit)
      if (this.applying.has(localId) || this.settling.has(localId)) {
        this.toReport.delete(localId);
        continue;
      }
      const refr = ObjectReference.from(this.sp.Game.getFormEx(localId));
      const remote = localIdToRemoteId(localId);
      if (!refr || !remote || remote > LAST_GAME_FILE_ID) {
        this.toReport.delete(localId);
        continue;
      }
      const role = ObjectReferenceEx.trapRole(localId);

      // no host test here: a guest reports its engine's rise just as the
      // cell's host does (the server takes
      // either)

      // a reference with no destruction data reads as stage 0, the game
      // files' state
      const stage = Math.max(0, refr.getCurrentDestructionStage());
      const destroyed = setDestroyed || (role !== null && role.destroyed);
      const known = this.known.get(remote);
      const rises =
        stage > (known ? known.stage : 0) ||
        (destroyed && !(known ? known.destroyed : false));
      if (!rises) {
        this.toReport.delete(localId);
        continue;
      }
      if (stage > 127) {
        logError(
          this,
          `trap result ${remote.toString(16)}: stage ${stage} is past the wire's 127, not reported`,
        );
        this.toReport.delete(localId);
        continue;
      }
      if (this.tokens < 1) {
        // the rest wait in toReport for the bucket
        return;
      }
      this.tokens -= 1;
      this.toReport.delete(localId);
      this.know(remote, stage, destroyed);
      // seq 0: a report carries no object seq (the widened word's field,
      // rung 4), and no ref state
      const message: DestructionStageMessage = {
        t: MsgType.DestructionStage,
        refr: remote,
        stage,
        destroyed,
        served: false,
        seq: 0,
      };
      this.controller.emitter.emit('sendMessage', {
        message,
        reliability: 'reliable',
      });
      logLab(
        TAG,
        `trap result ${remote.toString(16)}: stage ${stage}, destroyed ${destroyed} reported`,
      );
    }
  }

  private applyRecords(now: number) {
    for (const [localId, rec] of Array.from(this.records.entries())) {
      // one apply at a time per reference; a newer record waits for it
      // (records only rise, and the queued one merged them)
      if (this.applying.has(localId)) {
        continue;
      }
      const refr = ObjectReference.from(this.sp.Game.getFormEx(localId));
      const waited = now - rec.since;
      if (!refr) {
        if (waited >= APPLY_WAIT_MS) {
          this.records.delete(localId);
          logError(
            this,
            `trap result ${rec.remote.toString(16)}: no reference here for the record (stage ${rec.stage}, destroyed ${rec.destroyed}) in ${APPLY_WAIT_MS} ms`,
          );
        }
        rec.late = true;
        continue;
      }
      if (!refr.is3DLoaded() && waited < APPLY_WAIT_MS) {
        rec.late = true;
        continue;
      }
      this.records.delete(localId);
      this.apply(localId, rec).catch((err) =>
        logError(
          this,
          `trap result ${rec.remote.toString(16)}: the record's apply failed`,
          err,
        ),
      );
    }
  }

  private async apply(localId: number, rec: PendingRecord): Promise<void> {
    const id = rec.remote.toString(16);
    const first = ObjectReference.from(this.sp.Game.getFormEx(localId));
    if (!first) {
      return;
    }
    const here = Math.max(0, first.getCurrentDestructionStage());
    const role = ObjectReferenceEx.trapRole(localId);
    const hereDestroyed = role !== null && role.destroyed;
    // a served record is the record as it stands: a copy past it is cleared
    // and a destroyed flag it lacks is lifted (sync/destructionRecord)
    const undo = rec.served
      ? servedPlan(
          { stage: here, destroyed: hereDestroyed || rec.knewDestroyed },
          { stage: rec.stage, destroyed: rec.destroyed },
        )
      : { clear: false, lift: false };
    if (
      !undo.clear &&
      !undo.lift &&
      here >= rec.stage &&
      (!rec.destroyed || hereDestroyed)
    ) {
      logLab(TAG, `trap result ${id} from the record: here already`);
      return;
    }
    this.applying.add(localId);
    if (rec.served) {
      this.setApplying(localId, true);
    }
    let stage = here;
    let calls = 0;
    try {
      if (undo.clear) {
        first.clearDestruction();
        const cleared = ObjectReference.from(this.sp.Game.getFormEx(localId));
        stage = cleared ? Math.max(0, cleared.getCurrentDestructionStage()) : 0;
      }
      if (undo.lift) {
        const ref = ObjectReference.from(this.sp.Game.getFormEx(localId));
        if (ref) {
          ref.setDestroyed(false);
        }
      }
      if (undo.clear || undo.lift) {
        logLab(
          TAG,
          `trap result ${id}: this copy stood past the served record (here stage ${here}, record stage ${rec.stage}, destroyed ${rec.destroyed}): ${undo.clear ? `destruction cleared, stage ${stage} now` : 'stage kept'}${undo.lift ? ', destroyed flag lifted' : ''}`,
        );
      }
      let step = DAMAGE_FIRST;
      while (stage < rec.stage && calls < DAMAGE_CALLS) {
        const ref = ObjectReference.from(this.sp.Game.getFormEx(localId));
        if (!ref) {
          break;
        }
        await ref.damageObject(step);
        calls++;
        const again = ObjectReference.from(this.sp.Game.getFormEx(localId));
        if (!again) {
          break;
        }
        const now = again.getCurrentDestructionStage();
        step = now > stage ? DAMAGE_FIRST : Math.min(step * 2, DAMAGE_MAX);
        stage = Math.max(stage, now);
      }
      // read after the climb: a climb into a destroying stage raises the flag
      // itself (an oil lamp's stage 2 reports destroyed with no
      // SetDestroyed native)
      const destroyedNow =
        ObjectReferenceEx.trapRole(localId)?.destroyed === true;
      if (rec.destroyed && !destroyedNow) {
        const ownCopyFires = destroyedWaitsForOwnCopy(
          presserRule(),
          ObjectReferenceEx.trapRole(localId),
        );
        if (rec.served || rec.late || here < rec.stage || !ownCopyFires) {
          const ref = ObjectReference.from(this.sp.Game.getFormEx(localId));
          if (ref) {
            ref.setDestroyed(true);
          }
        } else {
          // a later record keeps the first record's due
          this.destroyLater.set(localId, {
            remote: rec.remote,
            due:
              this.destroyLater.get(localId)?.due ?? Date.now() + FIRE_GRACE_MS,
          });
          logLab(
            TAG,
            `trap result ${id}: the record's destroyed waits ${FIRE_GRACE_MS} ms for this seat's own copy`,
          );
        }
      }
      logLab(
        TAG,
        `trap result ${id} applied from the record: stage ${rec.stage}, destroyed ${rec.destroyed} (here stage ${here}, reached ${stage} after ${calls} call(s))`,
      );
      if (stage < rec.stage) {
        logError(
          this,
          `trap result ${id}: the record's stage ${rec.stage} not reached, stage ${stage} after ${calls} DamageObject call(s)`,
        );
      } else if (calls > 0 && stage > rec.stage) {
        // a step that crossed two stages, or a hit that landed during the
        // climb (the class comment's UNMEASURED limit):
        // this seat stands past the record and reports nothing; whether it
        // should is a later design call
        logError(
          this,
          `trap result ${id}: the climb passed the record's stage ${rec.stage}: stage ${stage} after ${calls} DamageObject call(s)`,
        );
      }
    } finally {
      // the last DamageObject has resolved and SetDestroyed returned; the
      // blank stays up one more update for any stage event raised after the calls
      if (rec.served) {
        this.controller.once('update', () => this.setApplying(localId, false));
      }
      this.applying.delete(localId);
      this.settling.set(localId, Date.now() + SETTLE_MS);
    }
  }

  // a live record's destroyed flag at the end of its wait: set here unless
  // this seat's own copy fired meanwhile (its script's SetDestroyed)
  private destroyDue(now: number) {
    for (const [localId, wait] of Array.from(this.destroyLater.entries())) {
      if (now < wait.due || this.applying.has(localId)) {
        continue;
      }
      this.destroyLater.delete(localId);
      const id = wait.remote.toString(16);
      const role = ObjectReferenceEx.trapRole(localId);
      if (role !== null && role.destroyed) {
        logLab(
          TAG,
          `trap result ${id}: destroyed here before the record's wait ended`,
        );
        continue;
      }
      const ref = ObjectReference.from(this.sp.Game.getFormEx(localId));
      if (!ref) {
        logError(
          this,
          `trap result ${id}: no reference here for the record's destroyed at the end of its wait`,
        );
        continue;
      }
      ref.setDestroyed(true);
      logLab(
        TAG,
        `trap result ${id}: the record's destroyed applied after ${FIRE_GRACE_MS} ms, this seat's own copy unfired`,
      );
    }
  }

  // the applies' tails: a reference's own stage changes count as reports
  // again
  private settle(now: number) {
    for (const [localId, until] of Array.from(this.settling.entries())) {
      if (now >= until) {
        this.settling.delete(localId);
      }
    }
  }

  private setApplying(localId: number, applying: boolean) {
    try {
      if (!this.sp.setRecordApplying(localId, applying)) {
        logError(
          this,
          `setRecordApplying(${localId.toString(16)}, ${applying}) refused`,
        );
      }
    } catch (e) {
      if (!this.applyingMissingSaid) {
        this.applyingMissingSaid = true;
        logError(this, `setRecordApplying unavailable on this platform: ${e}`);
      }
    }
  }

  private know(remote: number, stage: number, destroyed: boolean) {
    if (this.known.size >= KNOWN_MAX && !this.known.has(remote)) {
      logTrace(this, `${this.known.size} results known; the table starts over`);
      this.known.clear();
    }
    const known = this.known.get(remote);
    this.known.set(remote, {
      stage: Math.max(stage, known ? known.stage : 0),
      destroyed: destroyed || (known ? known.destroyed : false),
    });
    if (this.copies.size >= KNOWN_MAX && !this.copies.has(remote)) {
      this.copies.clear();
    }
    const copy = this.copies.get(remote);
    this.copies.set(remote, {
      stage: Math.max(stage, copy ? copy.stage : 0),
      destroyed: destroyed || (copy ? copy.destroyed : false),
    });
  }

  private refill(now: number) {
    this.tokens = Math.min(
      REPORT_BURST,
      this.tokens + ((now - this.refilledAt) / 1000) * REPORT_PER_S,
    );
    this.refilledAt = now;
  }

  // the references the hook heard, by local id, read on the next update
  private readonly heard = new Set<number>();
  // to report on the update: true for the batch's SetDestroyed(true), false
  // for a stage change heard
  private readonly toReport = new Map<number, boolean>();
  // the records to apply, by local id (the newest step merged in)
  private readonly records = new Map<number, PendingRecord>();
  // the highest step this seat knows for each reference, by the server's id:
  // its own reports and the server's records
  private readonly known = new Map<
    number,
    { stage: number; destroyed: boolean }
  >();
  // the step this seat's own copy of each reference stands at, as far as
  // its reports and the records it took say: `known`'s twin that a reconnect
  // leaves alone (the engine keeps its copies while the game runs), read for
  // a served record that lies behind the copy
  private readonly copies = new Map<
    number,
    { stage: number; destroyed: boolean }
  >();
  private readonly applying = new Set<number>();
  // the applies' tails, until when (Date.now())
  private readonly settling = new Map<number, number>();
  // live records' destroyed flags waiting for this seat's own copy, by local
  // id, until when (Date.now())
  private readonly destroyLater = new Map<
    number,
    { remote: number; due: number }
  >();
  private tokens = REPORT_BURST;
  private refilledAt = Date.now();
  private applyingMissingSaid = false;
}
