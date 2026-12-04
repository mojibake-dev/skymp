import { ObjectReference, Actor, Game, FormType, TextureSet, NetImmerse, getActivateParents } from "skyrimPlatform";
import { ApplyInventoryReport, Inventory, applyInventory } from "../sync/inventory";
import { FormTypeEx } from "../extensions/formTypeEx";
import { logError, logLab, logTrace } from "../logging";
import { bookHeld } from "../sync/bookHold";
import { ownMoveHolds } from "../sync/ownMoves";
import { activateParentsOf, firstForState, parentToOpenWith } from "../sync/parentOnly";
import { SetNodeScaleEntry, SetNodeTextureSetEntry } from "src/services/messages/createActorMessage";

// For 0xff000000+ used from FormView
// For objects from master files used directly from remoteServer.ts
export class ModelApplyUtils {
  // A container's record lands on that reference alone. Every placement of a
  // base shares its base's list, and the engine counts a reference as that
  // list plus its own changes (TESObjectCONT::GetActivateText's "Empty" is
  // that count at 0), so the base is left as the game files hold it and the
  // record is laid as a diff against the engine's count there, each stack
  // this game reported moving in or out left as the engine holds it until the
  // record has it (sync/ownMoves.ts). An apply that wrote something is read
  // back and laid once more: a container's first write may make the engine
  // lay its own leveled roll into the reference, which the second pass takes
  // off (assumed). TESModPlatform.addItemEx queues its change for the game
  // thread (PapyrusTESModPlatform.cpp AddItemEx), so the second pass reads
  // the container only after this one's changes land: ContainerApplyQueue
  // lays it (readBack) once the container holds still
  static applyModelInventory(refr: ObjectReference, inventory: Inventory, readBackOwed = true) {
    const report: ApplyInventoryReport = { changed: new Set<number>() };
    applyInventory(refr, inventory, false, true, false, report, ownMoveHolds.kept(refr.getFormID(), Date.now()));
    if (readBackOwed && report.changed.size > 0 && !report.pending) {
      ModelApplyUtils.readBack?.(refr.getFormID(), inventory);
    }
  }

  // the read-back pass's queue, which ContainerApplyQueue sets at its load
  static readBack?: (refrId: number, inventory: Inventory) => void;

  static applyModelIsOpen(refr: ObjectReference, isOpen: boolean) {
    refr.setOpen(isOpen);

    // M4's row, "the open animation and sound
    // for observers": the server's isOpen is a container's state from its
    // first open to its last close, and SetOpen moves a door, not a
    // chest's lid; the lid takes the engine's own Open and Close animation
    // events (the activation plays them in the opener's game). Played only
    // when the state this game last applied changes, and at the first apply
    // only for an open chest: a cell's load creates hundreds of closed
    // containers and formView re-applies its references every 133 ms.
    // Assumed: the
    // opener's own game hears the same property and plays Open on a lid
    // already open, which the graph is expected to ignore. The sound is the
    // activation's, not the animation's: a later slice.
    if (refr.getBaseObject()?.getType() === FormType.Container) {
      const id = refr.getFormID();
      const last = ModelApplyUtils.lidState.get(id);
      if (last !== isOpen) {
        if (ModelApplyUtils.lidState.size > ModelApplyUtils.lidStateMax) {
          ModelApplyUtils.lidState.clear();
        }
        ModelApplyUtils.lidState.set(id, isOpen);
        if (last !== undefined || isOpen) {
          refr.playAnimation(isOpen ? "Open" : "Close");
          logTrace("ModelApplyUtils", `container ${id.toString(16)} lid ${isOpen ? "Open" : "Close"} played for the server's isOpen`);
        }
      }
    }

    // ADR-062: a door the engine lets only its activation parents activate
    // (src/sync/parentOnly.ts) is not moved by SetOpen above, which activates
    // it with no activator. It is activated with one of its own parents, as
    // this game's engine holds them, for default processing only: the engine's
    // own open of it, with no OnActivate and no activation event, so this
    // game reports nothing back for the server's own state
    // A door's alone: the activators that carry the flag (a portcullis, a
    // trap's body) are their parents' to activate, never this apply's
    if (refr.getBaseObject()?.getType() !== FormType.Door) {
      return;
    }
    const refrId = refr.getFormID();
    const link = activateParentsOf(refrId, getActivateParents, (line) => logError("ModelApplyUtils", line));
    const parent = parentToOpenWith(link, refr.getOpenState(), isOpen);
    if (parent !== null) {
      const activator = ObjectReference.from(Game.getFormEx(parent));
      if (activator) {
        refr.activate(activator, true);
        if (firstForState(ModelApplyUtils.parentOpenSaid, refrId, isOpen, ModelApplyUtils.lidStateMax)) {
          logLab("verb:traps", `door ${refrId.toString(16)}: parent-only, activated with its parent ${parent.toString(16)} for the server's isOpen ${isOpen}`);
        }
      }
    }
  }

  // the server's lock on this game's reference
  // (the `lock` prop at creation and the property at a change). The engine
  // then runs its own lockpicking when the server prompts it.
  static applyModelLock(refr: ObjectReference, lock: { level: number; key: number; locked: boolean } | undefined): void {
    if (!lock) {
      if (refr.isLocked()) {
        ModelApplyUtils.noteLockApplied(refr.getFormID(), false, refr.getLockLevel());
        refr.lock(false, false);
      }
      return;
    }
    ModelApplyUtils.noteLockApplied(refr.getFormID(), lock.locked, lock.level);
    refr.setLockLevel(lock.level);
    refr.lock(lock.locked, false);
    logTrace("ModelApplyUtils", `lock ${refr.getFormID().toString(16)} applied: ${lock.locked ? "locked" : "unlocked"}, level ${lock.level}, key ${lock.key.toString(16)}`);
  }

  // ADR-073 step 3: the lock this game last wrote from the server's
  // record, per local reference, so LockService tells the engine's echo of
  // that write (its lockChanged) from the engine's own write (a script, an
  // owner's door walk), which it reports; bounded as lidState is
  private static appliedLocks = new Map<number, { locked: boolean; level: number }>();
  private static readonly appliedLocksMax = 4096;

  // ADR-073 step 3: a reference bound with no recorded lock; LockService
  // registers the report of its standing lock (outcome 3)
  static onUnrecordedLock: ((refr: ObjectReference) => void) | undefined;

  static unrecordedLock(refr: ObjectReference): void {
    if (ModelApplyUtils.onUnrecordedLock) {
      ModelApplyUtils.onUnrecordedLock(refr);
    }
  }

  static noteLockApplied(localId: number, locked: boolean, level: number): void {
    if (ModelApplyUtils.appliedLocks.size >= ModelApplyUtils.appliedLocksMax && !ModelApplyUtils.appliedLocks.has(localId)) {
      const oldest = ModelApplyUtils.appliedLocks.keys().next().value;
      if (oldest !== undefined) {
        ModelApplyUtils.appliedLocks.delete(oldest);
      }
    }
    ModelApplyUtils.appliedLocks.set(localId, { locked, level });
  }

  // true when the engine's lock on the reference is the one this game last
  // applied from the record (its own write's echo, nothing to report)
  static isAppliedLock(localId: number, locked: boolean, level: number): boolean {
    const a = ModelApplyUtils.appliedLocks.get(localId);
    return !!a && a.locked === locked && (!locked || a.level === level);
  }

  // the isOpen last applied per container reference (the lid's animation
  // plays on a change alone)
  private static lidState = new Map<number, boolean>();
  // the server's isOpen each parent-only door was last activated for, bounded as lidState is
  private static parentOpenSaid = new Map<number, boolean>();
  private static readonly lidStateMax = 4096;

  static applyModelIsHarvested(refr: ObjectReference, isHarvested: boolean, isDisabled = false) {
    const base = refr.getBaseObject();
    if (base) {
      const t = base.getType();
      if (t == FormType.Tree || t == FormType.Flora) {
        const wasHarvested = refr.isHarvested();
        if (isHarvested != wasHarvested) {
          let ac: Actor | null = null;
          if (isHarvested) {
            for (let i = 0; i < 20; ++i) {
              ac = Game.findRandomActor(
                refr.getPositionX(),
                refr.getPositionY(),
                refr.getPositionZ(),
                10000,
              );
              if (ac && ac.getFormID() !== 0x14) {
                break;
              }
            }
          }
          if (isHarvested && ac && ac.getFormID() !== 0x14) {
            refr.activate(ac, true);
          } else {
            refr.setHarvested(isHarvested);
            const id = refr.getFormID();
            refr.disable(false).then(() => {
              const restoredRefr = ObjectReference.from(Game.getFormEx(id));
              if (restoredRefr) {
                restoredRefr.enable(false);
              }
            });
          }
        }
      } else if (FormTypeEx.isItem(t)) {
        // an item's harvested flag is its pick-up: taken is disabled and
        // deleted here, back (a respawn) enabled. Items alone (ADR-068
        // amendment B, rung 4): for any other kind
        // this read isDisabled as "harvested" and called enable(true) on a
        // reference the engine holds disabled, at every create word and every
        // 666 ms on a form view (formView.ts), undoing a host's scripted
        // Disable of a door or an activator; a reference's engine state is
        // the server's DestructionStage word (RefStateService)
        // an item this game's engine took is in a container, its player's
        // inventory, so it has no parent cell (the book close's "gone" test,
        // remoteServer.ts): its world copy is gone already, and the reference
        // itself, a persistent one such as a quest item, is never disabled
        // or deleted in there
        if (isHarvested && !refr.getParentCell()) {
          return;
        }
        const wasHarvested = refr.isDisabled();
        if (isHarvested != wasHarvested) {
          if (isHarvested) {
            const id = refr.getFormID();
            refr.disable(false).then(() => {
              const restoredRefr = ObjectReference.from(Game.getFormEx(id));
              if (restoredRefr && !restoredRefr.isDisabled()) {
                restoredRefr.delete();
                // Deletion takes time, so in practice this would be called a lot of times
              }
            });
          } else if (!isDisabled) {
            // a host's scripted Disable recorded for this item (the record's
            // isDisabled) is never undone here: RefStateService holds its
            // word, and this enable could land after it
            //
            // The books client half (
            // sync/bookHold.ts): a world book this game holds open, or holds
            // through its Take's echo, is never enabled here, so the reference
            // the Book Menu took is still gone at the close that reads it (an
            // enable would make the Take read as a close); the record's
            // harvested word (another reader's Take, or this one's echo) still
            // lands above. Asked here, past the record's isDisabled, so the
            // line names only an enable this branch would have made
            const book = bookHeld(refr.getFormID(), Date.now());
            if (book !== undefined) {
              if (!book.viewLogged) {
                book.viewLogged = true;
                logLab("verb:books", `book ${refr.getFormID().toString(16)}: the view's enable held ${book.why} (the reference reads disabled, the record not harvested)`);
              }
            } else {
              refr.enable(true);
            }
          }
        }
      }
    }
  }

  static applyModelNodeTextureSet(refr: ObjectReference, setNodeTextureSet?: SetNodeTextureSetEntry[]) {
    if (setNodeTextureSet) {
      setNodeTextureSet.forEach(element => {
        const firstPerson = false;

        const textureSet = TextureSet.from(Game.getFormEx(element.textureSetId));
        if (textureSet !== null) {
          NetImmerse.setNodeTextureSet(refr, element.nodeName, textureSet, firstPerson);
          logTrace("ModelApplyUtils", refr.getFormID().toString(16), `Applied texture set`, element.textureSetId.toString(16), `to`, element.nodeName);
        } else {
          logError("ModelApplyUtils", refr.getFormID().toString(16), `Failed to apply texture set`, element.textureSetId.toString(16), `to`, element.nodeName);
        }
      });
    }
  }

  static applyModelNodeScale(refr: ObjectReference, setNodeScale?: SetNodeScaleEntry[]) {
    if (setNodeScale) {
      setNodeScale.forEach(element => {
        const firstPerson = false;
        NetImmerse.setNodeScale(refr, element.nodeName, element.scale, firstPerson);
        logTrace("ModelApplyUtils", refr.getFormID().toString(16), `Applied node scale`, element.scale, `to`, element.nodeName);
      });
    }
  }
}
