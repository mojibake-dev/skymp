import { Flora, Form, FormType, MotionType, ObjectReference, getActivateParents, getTrapRole } from "skyrimPlatform";
import { ModelApplyUtils } from "../view/modelApplyUtils";
import { SpApiInteractor } from "../services/spApiInteractor";
import { HostService } from "../services/services/hostService";
import { NiPoint3 } from "../sync/movement";
import { FormTypeEx } from "./formTypeEx";
import { logError, logTrace } from "../logging";
import { activateParentsOf, isParentOnly } from "../sync/parentOnly";

export class ObjectReferenceEx {
  static getWorldOrCell(self: ObjectReference): number {
    let world = self.getWorldSpace();
    if (world) {
      return world.getFormID();
    }

    let cell = self.getParentCell();
    if (cell) {
      return cell.getFormID();
    }

    return 0;
  }

  static getPos(self: ObjectReference): NiPoint3 {
    return [self.getPositionX(), self.getPositionY(), self.getPositionZ()];
  };

  static getDistance(a: NiPoint3, b: NiPoint3) {
    const deltaX = a[0] - b[0];
    const deltaY = a[1] - b[1];
    const deltaZ = a[2] - b[2];
    return Math.sqrt(deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ);
  };

  static getDistanceNoZ(a: NiPoint3, b: NiPoint3) {
    const deltaX = a[0] - b[0];
    const deltaY = a[1] - b[1];
    return Math.sqrt(deltaX * deltaX + deltaY * deltaY);
  };

  // ADR-062 decision 1: a world object in a cell this game
  // HOSTS keeps the engine's own activation processing, so its script hears
  // OnActivate and its activation parents fire (the plate's spike wall, the
  // lever's portcullis); every other seat keeps the block and renders the
  // relays. The lifted kinds are the activators and the movable statics,
  // the world's scripted objects; doors, containers, furniture and items keep
  // the server's own flows (their activations travel to the server as
  // before). Read through HostService at the reference's creation and at
  // every grant and release (HostService.liftCellActivation).
  static liftsInHostedCell(t: number): boolean {
    return t === FormType.Activator || t === FormType.MovableStatic;
  }

  static hostedHere(self: ObjectReference): boolean {
    try {
      const cell = self.getParentCell();
      if (!cell) {
        return false;
      }
      return SpApiInteractor.getControllerInstance().lookupListener(HostService).hostsCell(cell.getFormID());
    } catch (e) {
      return false;
    }
  }

  // ADR-068's trap rule (traps follow the interaction): a reference's trap role as
  // the fork's Skyrim Platform reads it (getTrapRole, through the gate's own
  // walk of the attached scripts): family when every script attached to the
  // reference is a trap class (TrapFamily.cpp's roots, or the class's own
  // trap prefix) and its base no inventory object, playerOnly a trigger's
  // playerOnlyTrigger (as the platform reads the
  // flag), destroyed its destroyed flag, trigger whether a script on it
  // reaches TrapTriggerBase (a trap's trigger, never a trap body:
  // PropService.trapBodyRole), undefined from a platform older
  // than the field; null with no form or no attached
  // script. The client's one read of it, so every rule that asks (the
  // activation block, the linked relay, the record's replay, the trap bodies,
  // the trap results) asks the same way. A game read: an update's or a game
  // event's context, never a network message handler's. A platform without
  // the export (an older dist) answers null, said once
  static trapRole(formId: number): ReturnType<typeof getTrapRole> {
    try {
      return getTrapRole(formId);
    } catch (e) {
      if (!ObjectReferenceEx.trapRoleMissingSaid) {
        ObjectReferenceEx.trapRoleMissingSaid = true;
        logError("ObjectReferenceEx", `getTrapRole unavailable on this platform: ${e}`);
      }
      return null;
    }
  }

  static isTrapFamily(formId: number): boolean {
    return ObjectReferenceEx.trapRole(formId)?.family === true;
  }

  private static trapRoleMissingSaid = false;

  // ADR-062: a door the engine lets only its activation parents activate
  // (src/sync/parentOnly.ts) keeps the engine's own activation: no player's
  // press reaches it, so the block guards nothing, and its parent's activation
  // on the game that runs the parent opens it there; the server's isOpen
  // reaches every other game through ModelApplyUtils.applyModelIsOpen
  static isParentOnlyDoor(self: ObjectReference): boolean {
    return isParentOnly(activateParentsOf(self.getFormID(), getActivateParents, (line) => logError("ObjectReferenceEx", line)));
  }

  static dealWithRef(self: ObjectReference, base: Form, lock?: { level: number; key: number; locked: boolean }): void {
    const t = base.getType();
    const isItem = FormTypeEx.isItem(t);

    // You can also block for t === FormType.Flora || t === FormType.Tree, but I don't think it's necessary.
    // ADR-062 decision 1 (the flip of ADR-059's first
    // read): a scripted world object keeps the engine's own
    // activation processing in a cell this game hosts and nowhere else, so its
    // Papyrus script hears OnActivate and its activation parents fire on the
    // hosting seat; no list of bases chooses (the settings list that was the
    // lab's lever is gone: rules, not rows).
    // a movable static joins the blocked kinds (ADR-062 slice 1b's review: the
    // host's release re-blocks ACTI and MSTT alike, hostService.liftCellActivation,
    // so a seat that never hosted and a former host must agree)
    // ADR-068's trap rule, point 1 (every seat fires the trap
    // family itself): a family reference (trapRole above) keeps the engine's
    // own activation processing on every seat, so a plate fires its spike wall
    // on whichever seat a body steps on it; the client never sets the block on
    // one, in either direction (here at its creation, and
    // HostService.liftCellActivation at a grant and a release), and a block
    // its own script sets stands. The code assumes the reference's scripts are
    // bound when onceLoad answers, so this read sees them (one read too early
    // keeps the kind's rule below)
    if (ObjectReferenceEx.isTrapFamily(self.getFormID())) {
      logTrace("ObjectReferenceEx", `trap ${self.getFormID().toString(16)}: the engine's own activation, never blocked here`);
    } else if (t === FormType.Furniture
      || t === FormType.Activator
      || t === FormType.MovableStatic
      || t === FormType.Container
      || isItem
      || t === FormType.NPC
      || (t === FormType.Door && !ObjectReferenceEx.isParentOnlyDoor(self))) {
      // ADR-062: lifted in a cell this game hosts for the scripted world
      // kinds (liftsInHostedCell), blocked everywhere else; the cell's host
      // state alone chooses
      const lifted = ObjectReferenceEx.liftsInHostedCell(t) && ObjectReferenceEx.hostedHere(self);
      self.blockActivation(!lifted);
    } else {
      self.blockActivation(false);
    }

    // the server's lock stands on this game's
    // reference when it sends one (the engine's own lockpicking runs at the
    // server's prompt); a reference the server sends no lock for is unlocked
    // here as before. The line logs the lock at its creation
    // (not the property change's line, which
    // no creation writes); a change later logs "lock <id> applied" instead.
    if (lock) {
      ModelApplyUtils.noteLockApplied(self.getFormID(), lock.locked, lock.level);
      self.setLockLevel(lock.level);
      self.lock(lock.locked, false);
      logTrace("ObjectReferenceEx", `lock ${self.getFormID().toString(16)} set at creation: ${lock.locked ? "locked" : "unlocked"}, level ${lock.level}, key ${lock.key.toString(16)}`);
    } else {
      // ADR-073 step 3 (ADR-065: the save is the state): the record holds
      // no lock an owner wrote, so this engine's own lock stands (an XLOC seed
      // is the load default the owner's schedule may have moved past, a shop's
      // door unlocked by day), and its standing lock goes to the server as the
      // owner's report, which the server keeps from the cell's host alone
      ModelApplyUtils.unrecordedLock(self);
    }

    // ADR-071 rung 3: an
    // item rests Dynamic as the game files make it (for every item, not
    // only a tracked one). Its Keyframing on arrival was the remote blast's
    // shield (a watcher's cabbages beyond
    // TRACK_RADIUS were spared only by it); another seat's cause is zeroed at
    // the impulse site instead (the platform's setImpulseCauseRule)

    // https://github.com/skyrim-multiplayer/issue-tracker/issues/36
    if (t === FormType.Flora && Flora.from(base)?.getIngredient()) {
      self.setMotionType(MotionType.Keyframed, false);
    }
  }
}
