import { ObjectReference, Game, Actor, MotionType, once } from "skyrimPlatform";
import * as sp from "skyrimPlatform";
import { Appearance, applyTints } from "../sync/appearance";
import { NiPoint3 } from "../sync/movement";
import { ObjectReferenceEx } from "../extensions/objectReferenceEx";
import { logTrace } from "../logging";

export class SpawnProcess {
  // whether this spawn laid its dress
  private dressed = false;

  // isCurrent: whether the view still holds this reference (FormView's spawn
  // generation); once it does not, the chain stops before its next step, so
  // a copy its view's destroy() is disabling is never enabled or resurrected
  // again (the assumed source of the stray duplicate a superseded chain left).
  // dress: a player's figure's first dress (sync/equipment.ts
  // dressBeforeEnable), laid while the copy is still disabled so it is never
  // shown bare; true when it was laid
  constructor(
    appearance: Appearance | null,
    pos: NiPoint3,
    refrId: number,
    private callback: () => void,
    private isCurrent: () => boolean,
    private dress: ((ac: Actor) => boolean) | null = null,
  ) {
    const refr = ObjectReference.from(Game.getFormEx(refrId));
    if (!refr || refr.getFormID() !== refrId) {
      return;
    }
    // the copy is the server's: the cell reset pass leaves it to the record
    // (the platform's ResetVisit.h), until its view's destroy lets it go
    sp.setServerMirror(refrId, true);

    refr.setPosition(...pos).then(() => this.dressThenEnable(appearance, refrId));
  }

  // The dress's adds and equips queue for the game thread, which drains after
  // the JS tick (skyrim_platform main.cpp OnUpdate), so the enable waits for
  // the next update and the copy's first load finds it dressed
  private dressThenEnable(appearance: Appearance | null, refrId: number) {
    const ac = this.dress ? Actor.from(Game.getFormEx(refrId)) : null;
    if (!ac || ac.getFormID() !== refrId) {
      this.enable(appearance, refrId);
      return;
    }
    if (this.superseded(refrId, "the dress")) {
      return;
    }
    this.dressed = (this.dress as (ac: Actor) => boolean)(ac);
    if (!this.dressed) {
      this.enable(appearance, refrId);
      return;
    }
    once("update", () => this.enable(appearance, refrId));
  }

  private superseded(refrId: number, step: string): boolean {
    if (this.isCurrent()) {
      return false;
    }
    logTrace("SpawnProcess", `spawn of ${refrId.toString(16)} stopped before ${step}: its view let it go`);
    return true;
  }

  private enable(appearance: Appearance | null, refrId: number) {
    const refr = ObjectReference.from(Game.getFormEx(refrId));
    if (!refr || refr.getFormID() !== refrId) {
      return;
    }
    if (this.superseded(refrId, "applyTints and enable")) {
      return;
    }

    const ac = Actor.from(refr);
    if (ac && appearance) {
      applyTints(ac, appearance);
    }
    refr.enable(false).then(() => this.resurrect(refrId));
  }

  private resurrect(refrId: number) {
    const refr = ObjectReference.from(Game.getFormEx(refrId));
    if (!refr || refr.getFormID() !== refrId) {
      return;
    }
    if (this.superseded(refrId, "resurrect")) {
      return;
    }

    const ac = Actor.from(refr);
    // Papyrus Actor.Resurrect resets the whole inventory (Actor::Resurrect
    // 37321 with its reset flag set), which would throw the dress away: a
    // figure the dress laid, alive (the dress refuses a dead one), is not
    // resurrected
    if (ac && this.dressed) {
      this.callback();
      return;
    }
    if (ac) {
      return ac.resurrect().then(() => {
        this.callback();
      });
    }

    ObjectReferenceEx.dealWithRef(refr, refr.getBaseObject()!);

    return refr.setMotionType(MotionType.Keyframed, true).then(this.callback);
  }
}
