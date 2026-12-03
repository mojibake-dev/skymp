import { NiPoint3 } from "./point";

export { NiPoint3 };

export interface Transform {
  worldOrCell: number;
  pos: NiPoint3;
  rot: NiPoint3;
}

export type RunMode = "Standing" | "Walking" | "Running" | "Sprinting";

export interface AnimationVariables {
  runMode: RunMode;
  direction: number;
  isInJumpState: boolean;
  isSneaking: boolean;
  isBlocking: boolean;
  isWeapDrawn: boolean;
  isDead: boolean;
  healthPercentage: number;
  lookAt?: NiPoint3;
  speed: number;
  // degrees per second as the sender's engine stepped the actor (the
  // graph's TurnDelta); absent without a movement-step sample (puppetTurn.ts)
  turnRate?: number;
  // set while the actor's engine has its collisions disabled (tcl's noclip),
  // absent otherwise (sync/collisionHold.ts)
  collisionsDisabled?: boolean;
}

// `placed`, this game's own mark, never on the wire: the server vouched for
// the jump this report is (ActorJump), so
// the figure is placed at it, not glided
export type Movement = Transform & AnimationVariables & { placed?: boolean };

// // This doesn't work in SkyrimPlatform 0.5.0:
// export * from './movementApply';
// export * from './movementGet';

// Temporary workaround:
import * as movementApply from "./movementApply";
export const applyMovement = movementApply.applyMovement;
import * as movementGet from "./movementGet";
export const getMovement = movementGet.getMovement;
