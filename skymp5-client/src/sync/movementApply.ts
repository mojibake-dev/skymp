import { ObjectReference, Actor, Game, TESModPlatform, Debug, setPuppetLocomotion, printConsole, settings, getBodyClass, readBodies, once, setCollision, setFigureSneaking } from "skyrimPlatform";
import { CollisionHolds } from "./collisionHold";
import { figureStops, STOP_HOLD_MS } from "./figureStop";
import { puppetGazeHeld } from "./puppetGaze";
import { RespawnNeededError } from "../lib/errors";
import { Movement, RunMode, AnimationVariables, Transform, NiPoint3 } from "./movement";
import { ObjectReferenceEx } from "../extensions/objectReferenceEx";
import { SpApiInteractor } from "../services/spApiInteractor";
import { isFollowedDown, isKnockedDown } from "./knockState";
import { recordDown } from "./recordDown";
import { tailProbeLogs } from "./tailProbeRule";
import { logLab } from "../logging";
import { puppetTurn } from "./puppetTurn";
import { puppetStaleMs } from "./puppetFresh";
import { farMovementMs } from "./movementSettings";
import { lookDraws } from "./lookDraw";
import { clearLanding, mountHeld, riddenHorses, MOUNT_CLEAR_RADIUS } from "./mountPose";

const sqr = (x: number) => x * x;

// the copies whose collisions their records disabled (sync/collisionHold.ts)
const collisionHolds = new CollisionHolds();

// `settle`: the view's periodic re-apply of an unchanged record (no new sample
// from the actor's game), which brings a standing figure or puppet back to
// the record from one unit; a fresh sample keeps the eight-unit deadband
export const applyMovement = (refr: ObjectReference, m: Movement, isMyClone?: boolean, puppet?: boolean, settle?: boolean): void => {
  // ADR-073 decision 6: a rider's figure this game has asked the engine to
  // mount takes no move of ours while the word names it the rider (not a
  // sample, a settle, a landing, a turn, a respawn or an activation block):
  // the engine's mount poses and carries it (sync/mountPose.ts)
  if (isMyClone !== true && puppet !== true && mountHeld(refr.getFormID())) {
    return;
  }
  if (teleportIfNeed(refr, m)) {
    return;
  }
  // Z axis isn't useful here
  const acX = refr.getPositionX();
  const acY = refr.getPositionY();
  const lagUnitsNoZ = Math.round(Math.sqrt(sqr(m.pos[0] - acX) + sqr(m.pos[1] - acY)));

  if (isMyClone === true) {
    SpApiInteractor.getControllerInstance().emitter.emit("newLocalLagValueCalculated", { lagUnitsNoZ });
  }

  // another player's figure: neither this seat's clone nor a puppet, a
  // server-made actor this seat does not host (the view applies no record to
  // a hosted one)
  const figure = isMyClone !== true && puppet !== true && refr.getFormID() >= 0xff000000;
  translateTo(refr, m, settle === true, figure);
  // a figure's own movement held still from its player's stop through its
  // braking, and released first when anything else moves it
  if (figure) {
    const figureActor = Actor.from(refr);
    const figureId = refr.getFormID();
    const free = !!figureActor && !m.isDead && !m.isInJumpState && !isKnockedDown(figureId) && !isFollowedDown(figureId) &&
      !figureActor.isDead() && !figureActor.isOnMount() && figureActor.getSitState() === 0 &&
      figureActor.getActorValue("Variable10") >= -999;
    figureStops.apply(figureId, { moving: m.runMode !== "Standing", free, now: Date.now() }, movementKnobs().stopHoldMs,
      (hold) => figureActor?.setDontMove(hold));
  }
  // a copy of another game's actor holds that engine's collisions-disabled
  // flag while its record carries it, so its own step holds it where the
  // record put it (this seat's clone is its own player's, untouched)
  if (isMyClone !== true) {
    collisionHolds.apply(refr.getFormID(), m.collisionsDisabled === true, setCollision);
  }

  const ac = Actor.from(refr);
  if (!ac) {
    return;
  }

  let lookAt = null;
  // slice 5: a puppet whose gaze the host's state names keeps that target
  // (PuppetFaceService); the point heuristic is for the rest
  if (puppet && puppetGazeHeld.has(ac.getFormID())) {
    // the gaze is set by the state's handler
  } else if (m.lookAt) {
    try {
      lookAt = Game.findClosestActor(
        m.lookAt[0],
        m.lookAt[1],
        m.lookAt[2],
        128
      );
    } catch (e) {
      lookAt = null;
    }
  }

  if (lookAt) {
    ac.setHeadTracking(true);
    ac.setLookAt(lookAt, false);
    localGaze.delete(ac.getFormID());
  } else if (!(puppet && puppetGazeHeld.has(ac.getFormID()))) {
    // the host's engine tracks heads near ITS player only
    // (H-54d), so a resident far from its host stood stiff on the guest's
    // screen while a live one turned to meet the guest. A puppet with no
    // relayed target looks at the LOCAL player when it is near, as a live
    // NPC's own head tracking would; the radius is a knob
    // (movement.localGazeRadius, 450 units, 0 off) with a hysteresis of a
    // hundred units so the head does not flicker at the edge. A relayed
    // target (above) still wins.
    const id = ac.getFormID();
    const radius = movementKnobs().localGazeRadius;
    const held = localGaze.has(id);
    const player = puppet && radius > 0 ? Game.getPlayer() : null;
    if (player) {
      const d = ObjectReferenceEx.getDistanceNoZ(ObjectReferenceEx.getPos(player), ObjectReferenceEx.getPos(refr));
      if (d < (held ? radius + 100 : radius)) {
        if (!held) {
          ac.setHeadTracking(true);
          ac.setLookAt(player, false);
          localGaze.add(id);
        }
      } else {
        if (held) {
          localGaze.delete(id);
          ac.clearLookAt();
        }
        ac.setHeadTracking(false);
      }
    } else {
      if (held) {
        localGaze.delete(id);
        ac.clearLookAt();
      }
      ac.setHeadTracking(false);
    }
  }

  // ac.stopCombat();
  // a figure's activation is blocked here, per sample as upstream had it; a
  // puppet's is the native demote's (PuppetApi.cpp: no
  // Papyrus-backed call per sample for the village's puppets)
  if (!puppet) {
    ac.blockActivation(true);
  }

  if (puppet) {
    // ADR-067 by ADR-065's path (ChangeFormService): a dead puppet is laid
    // by the owner's change-form
    // record through the engine's own load; nothing here moves a body (the
    // one-shot setPosition to the host's sample that stood here is gone)
    if (!ac.isDead()) {
      if (!isFollowedDown(ac.getFormID())) {
        applyPuppetPose(ac, m);
      }
    }
  } else {
    keepOffsetFromActor(ac, m);
  }

  applySprinting(ac, m.runMode === "Sprinting");
  applyBlocking(ac, m);
  applySneaking(ac, m.isSneaking, figure);
  applyWeapDrawn(ac, m.isWeapDrawn);
  applyHealthPercentage(ac, m.healthPercentage);

  // ADR-048's seam:
  // a game-file actor (an engine reference) dies by the server's word alone,
  // the isDead property the server broadcasts at a death or a respawn, never
  // by the host's relayed sample, which no record stood behind; a
  // figure or a 0xff copy keeps the sample's word as before
  if (ac.getFormID() >= 0xff000000) {
    SpApiInteractor.getControllerInstance().emitter.emit("applyDeathStateEvent", { actor: ac, isDead: m.isDead });
  }
};


// the shortest signed turn from heading b to heading a, in (-180, 180]
const angleDelta = (a: number, b: number): number => ((((a - b + 180) % 360) + 360) % 360) - 180;

// A puppet's heading is the host's sample's, and its engine turns it there:
// the sample's heading and turn rate go to the movement-step detour, which
// turns the puppet toward the heading at that rate every frame and writes the
// rate where the graph's TurnDelta reads it (puppetTurn.ts), so it turns as
// the host's actor did; a heading set once per sample jumped at each one. A
// keep-offset on the actor itself with a nonzero angle is no way to turn it:
// the planner's goal is the actor's own angle plus the offset, a turn that
// renews itself every frame. The graph is fed the host's Speed and Direction
// too, so the walk cycle plays on the re-admitted animation job (the AI that
// wrote them is off on a puppet).
const applyPuppetPose = (ac: Actor, m: Movement) => {
  // the graph's Speed and
  // Direction are data channels the engine refreshes every tick from the
  // movement step's fields, so a SetAnimationVariableFloat here lived less
  // than a frame (every input read 0 under
  // per-sample writes). The sample goes to the native side, which writes
  // the fields every frame in the movement-step detour; the engine's own
  // moveStart, moveStop and direction actions follow from them (assumed)
  // the host's Speed as reported, whatever the run mode: getRunMode answers
  // "Standing" for any actor holding a furniture reference (movementGet.ts),
  // which Alvor keeps between the forge's and the tanning rack's markers, so
  // a Standing gate here fed his puppet 0 while the record walked him
  // between them (Speed 0 through two walks at
  // 51 to 86 units/s, every event taken); the host's Speed channel is 0
  // when an actor truly stands
  // the fed speed is bounded by what the record itself moved since the
  // previous sample: a talker's small turns report a Speed of 10 to 20 with
  // no displacement, and a puppet fed that walks in place (Embry's
  // conversation pair). A record that moved at the
  // host's walk feeds the host's Speed; a still record feeds 0
  const id = ac.getFormID();
  const now = Date.now();
  const prev = puppetTrack.get(id);
  puppetTrack.set(id, { x: m.pos[0], y: m.pos[1], t: now });
  let fed = m.speed;
  // the sample stays fresh for twice this copy's own gap between samples
  // (puppetFresh.ts), so a far copy's 500 ms samples keep it fed between them
  const staleMs = puppetStaleMs(prev ? now - prev.t : undefined, farMovementMs());
  if (prev) {
    const dt = Math.max(0.05, (now - prev.t) / 1000);
    const moved = Math.sqrt(sqr(m.pos[0] - prev.x) + sqr(m.pos[1] - prev.y));
    const trackSpeed = moved / dt;
    fed = Math.min(m.speed, trackSpeed * 1.5);
    if (moved < 2) {
      fed = 0;
    }
  }
  // A copy its engine holds in a furniture (a draugr lying in its coffin, a
  // resident on a bench) is its furniture's to place, and leaves it when its
  // host's actor turns: by the absolute turn, whose body is the engine's
  // MoveTo (TESObjectREFR::MoveTo_Impl 56626), which takes it out of the
  // furniture. It is fed no turn of its own:
  // the movement step's turn and TurnDelta are for a copy no furniture holds.
  // Assumed: that MoveTo is what takes the
  // copy out of the furniture
  if (ac.getFurnitureReference() !== null) {
    if (Math.abs(angleDelta(m.rot[2], ac.getAngleZ())) >= 1) {
      ac.setAngle(m.rot[0], m.rot[1], m.rot[2]);
    }
    setPuppetLocomotion(id, fed, m.direction, 0, undefined, staleMs);
    return;
  }
  const turn = puppetTurn(m);
  setPuppetLocomotion(id, fed, m.direction, turn.turnRateDeg, turn.headingDeg, staleMs);
};

// a puppet's record at the previous sample, for the fed speed's bound
const puppetTrack = new Map<number, { x: number; y: number; t: number }>();

const keepOffsetFromActor = (ac: Actor, m: Movement) => {
  // the turn the short way round: an unwrapped difference in (-360, 360)
  // sent a figure the long way
  let offsetAngle = angleDelta(m.rot[2], ac.getAngleZ());
  if (Math.abs(offsetAngle) < 5) {
    offsetAngle = 0;
  }
  // a keep-offset's angle is a turn that renews itself every
  // frame (the planner's goal is the actor's own heading plus the offset,
  // the read above), so a figure created or re-entering with a large
  // difference to its record turned round and round until a re-apply found
  // it near. A large difference is written as the puppet path writes its
  // heading, absolutely, and the planner gets no angle to renew; the small
  // ones stay the planner's smooth turn. Assumed:
  // that the entrance spin is this turn
  if (Math.abs(offsetAngle) >= 30) {
    // By a trace and a static read of knockState's writers: a
    // figure's copy following its player's knocked body takes no absolute
    // turn. Papyrus SetAngle's body is TESObjectREFR::MoveTo_Impl (Address
    // Library 56626), which for an actor calls 37313 and through it 39897,
    // the knock's end: the ragdoll ended and knockState written 0, CONFIRMED
    // BY STATIC READ. A shouted player's copy can go 1 to 0 thirteen
    // times in 5 s between knock steps, each knocked in place again by the
    // follow (the flop), a setAngle answer 23 ms before the
    // first. Assumed: each was this turn on a
    // tumbling body's heading. The keep-offset below still runs, with no
    // angle, so no stale offset outlives the get-up
    if (!isFollowedDown(ac.getFormID())) {
      ac.setAngle(m.rot[0], m.rot[1], m.rot[2]);
    }
    offsetAngle = 0;
  }

  if (m.runMode === "Standing") {
    return ac.keepOffsetFromActor(ac, 0, 0, 0, 0, 0, offsetAngle, 1, 1);
  }
  const offset = [
    3 * Math.sin((m.direction / 180) * Math.PI),
    3 * Math.cos((m.direction / 180) * Math.PI),
    getOffsetZ(m.runMode),
  ];

  ac.keepOffsetFromActor(
    ac,
    offset[0],
    offset[1],
    offset[2],
    0,
    0,
    offsetAngle,
    m.runMode === "Walking" ? 2048 : 1,
    1,
  );
};

const getOffsetZ = (runMode: RunMode) => {
  switch (runMode) {
    case "Walking":
      return -512;
    case "Running":
      return -1024;
  }
  return 0;
};

const applySprinting = (ac: Actor, isSprinting: boolean) => {
  if (ac.isSprinting() != isSprinting) {
    Debug.sendAnimationEvent(ac, isSprinting ? "SprintStart" : "SprintStop");
  }
};

const applyBlocking = (ac: Actor, m: AnimationVariables) => {
  if (ac.getAnimationVariableBool("IsBlocking") != m.isBlocking) {
    Debug.sendAnimationEvent(ac, m.isBlocking ? "BlockStart" : "BlockStop");
    Debug.sendAnimationEvent(ac, m.isSneaking ? "SneakStart" : "SneakStop");
  }
};

// With magic readied the graph's IsSneaking
// stays false and a figure's isSneaking() never turns true, so reading them
// could not tell the figure still crouched and SneakStop was never sent: the
// figure stood only when its hands were sheathed. The last state sent to each
// figure is kept, so a change of the report sends its event whatever the
// graph says. A graph that disagrees with an unchanged report (a figure whose
// 3D reloaded) is told again at most once a second: with magic readied it
// never agrees, and resending every update sent a crouched figure SneakStart
// every 100 to 130 ms.
//
// Another player's figure crouches with its player for this game's engine
// too (ADR-094): the engine's own sneaking test, detection's among its
// callers, reads the actor's ActorState1 sneaking bit (CommonLibSSE-NG
// include/RE/A/ActorState.h:109, IsSneaking :184), never the graph, so a
// figure told SneakStart alone counts as standing there. The figure takes
// its player's crouch through the platform's setFigureSneaking, its
// forceSneak (:126), which the engine's actor update turns into the sneak
// action and so into that bit, wherever its graph is told, the resend
// included: a figure made anew under its old id has a fresh graph and its
// bits off, and is told both again. Whether its graph took the crouch is
// read from the graph alone, since its isSneaking() may read that bit back
// (assumed: Papyrus IsSneaking's body unread). This seat's clone and a
// puppet keep their engine's own bit.
const sneakSent = new Map<number, { isSneaking: boolean; at: number }>();
const sneakResendMs = 1000;
let figureSneakingMissingSaid = false;

const applySneaking = (ac: Actor, isSneaking: boolean, figure: boolean) => {
  const id = ac.getFormID();
  const sent = sneakSent.get(id);
  const now = Date.now();
  if (sent && sent.isSneaking === isSneaking) {
    const currentIsSneaking =
      (!figure && ac.isSneaking()) || ac.getAnimationVariableBool("IsSneaking");
    if (currentIsSneaking === isSneaking || now - sent.at < sneakResendMs) {
      return;
    }
  }
  Debug.sendAnimationEvent(ac, isSneaking ? "SneakStart" : "SneakStop");
  sneakSent.set(id, { isSneaking, at: now });
  if (figure) {
    giveFigureSneaking(id, isSneaking);
  }
};

const giveFigureSneaking = (id: number, isSneaking: boolean): void => {
  // the platform's export, absent on an older dist
  if (typeof setFigureSneaking !== "function") {
    if (!figureSneakingMissingSaid) {
      figureSneakingMissingSaid = true;
      logLab("verb:the-player", "this platform has no setFigureSneaking (an older dist): a figure crouches by its graph alone, and this game's detection counts it standing");
    }
    return;
  }
  try {
    setFigureSneaking(id, isSneaking);
  } catch (e) {
    logLab("verb:the-player", `figure ${id.toString(16)}: setFigureSneaking threw: ${e}`);
  }
};

// the draw state last asked of each actor and when: the latent native is
// asked again only when the wanted state changes or a second has passed with
// the actor still not in it (a figure whose state never
// matched its movement had the native called on every movement message, 20 a
// second, once the relayed drawn flag began to expire)
const weapDrawnAsked = new Map<number, { drawn: boolean; at: number }>();

// and the draugr re-entered sheathed while
// fighting, no line on file read the drawn state: each change of the wanted
// state per actor is said once, the ask included or not, and the asks for one
// state at the first and each power of two after (ADR-073 decision 7), so the
// read tells the three cases apart: the check skipped it (the engine already
// reports the state), the engine ignored it (the asks repeat), or the sample
// said sheathed
const weapDrawnSaid = new Map<number, { drawn: boolean; asks: number }>();

const sayWeapDrawn = (ac: Actor, id: number, wanted: boolean, before: boolean, how: "skipped" | "asked" | "event" | "redraw"): void => {
  const said = weapDrawnSaid.get(id);
  const fresh = !said || said.drawn !== wanted;
  const asks = (fresh || !said ? 0 : said.asks) + (how === "skipped" ? 0 : 1);
  weapDrawnSaid.set(id, { drawn: wanted, asks });
  if (!fresh && (how === "skipped" || (asks & (asks - 1)) !== 0)) {
    return;
  }
  const state = (drawn: boolean) => (drawn ? "drawn" : "sheathed");
  const what = how === "skipped" ? "not asked, the engine reports it already"
    : how === "event" ? `asked as the graph event WeapEquip (${asks} for this state)`
      : how === "redraw" ? "its look's rebuild found it drawn: asked sheathed through setWeaponDrawnMode, then drawn again"
        : `asked through setWeaponDrawnMode (${asks} for this state)`;
  logLab("verb:movement", `weap-drawn ${id.toString(16)}: wanted ${state(wanted)}, the engine before ${state(before)}, 3D ${ac.is3DLoaded()}: ${what}`);
};

export const applyWeapDrawn = (ac: Actor, isWeapDrawn: boolean): void => {
  const before = ac.isWeaponDrawn();
  const id = ac.getFormID();
  // a figure's look and its 3D rebuild (sync/lookDraw.ts): nothing while its
  // look is due or the rebuild settles; a figure the rebuild found drawn is
  // asked sheathed through the native, so a later apply, the engine then
  // reporting sheathed, draws it again; never WeapEquip, which a drawn
  // figure's graph does not take
  const afterLook = lookDraws.after(id, isWeapDrawn, Date.now(), before);
  if (afterLook === "wait") {
    return;
  }
  if (afterLook === "redraw") {
    weapDrawnAsked.set(id, { drawn: false, at: Date.now() });
    weapDrawnSaid.delete(id);
    sayWeapDrawn(ac, id, true, before, "redraw");
    TESModPlatform.setWeaponDrawnMode(ac, 0);
    return;
  }
  if (before === isWeapDrawn) {
    sayWeapDrawn(ac, id, isWeapDrawn, before, "skipped");
    return;
  }
  const last = weapDrawnAsked.get(id);
  const now = Date.now();
  if (last && last.drawn === isWeapDrawn && now - last.at < 1000) {
    return;
  }
  weapDrawnAsked.set(id, { drawn: isWeapDrawn, at: now });
  sayWeapDrawn(ac, id, isWeapDrawn, before, "asked");
  TESModPlatform.setWeaponDrawnMode(ac, isWeapDrawn ? 1 : 0);
};

// a figure's or a puppet's first 3D load forgets what was
// asked of it and asks the record's state again, since an ask that reached
// the engine before the 3D and its graph ran may have left the engine
// reporting a state nothing shows (assumed; the log above names
// it). A puppet's draw goes as the graph event its host's action sends,
// WeapEquip (the action stream's event names), the
// route the action stream already plays a puppet's actions by, since a draw
// through the native may never complete on an actor whose AI is off
// (assumed); its native ask then waits the usual second
export const reaskWeapDrawn = (ac: Actor, isWeapDrawn: boolean, puppet: boolean): void => {
  const id = ac.getFormID();
  weapDrawnAsked.delete(id);
  weapDrawnSaid.delete(id);
  if (puppet && isWeapDrawn) {
    const before = ac.isWeaponDrawn();
    weapDrawnAsked.set(id, { drawn: true, at: Date.now() });
    sayWeapDrawn(ac, id, true, before, "event");
    Debug.sendAnimationEvent(ac, "WeapEquip");
    return;
  }
  applyWeapDrawn(ac, isWeapDrawn);
};

// the step
// never takes a figure or a puppet to zero. The server's death state is the
// only death; a host's actor floored below zero under the engine's deferred
// kill stood on its host while its puppet, under the same deferred kill with
// its AI off, died of the relayed number applied here
const kHealthFloor = 0.01;

const applyHealthPercentage = (ac: Actor, healthPercentage: number) => {
  const target = Math.min(1, Math.max(kHealthFloor, healthPercentage));
  const currentPercentage = ac.getActorValuePercentage('health');
  if (currentPercentage === target) {
    return;
  }

  const currentMax = ac.getBaseActorValue('health');
  const deltaPercentage = target - currentPercentage;
  const k = 0.25;
  if (deltaPercentage > 0) {
    ac.restoreActorValue('health', deltaPercentage * currentMax * k);
  } else if (deltaPercentage < 0) {
    ac.damageActorValue('health', deltaPercentage * currentMax * k);
  }
};

// Use global temp var to avoid allocation of an array on each translateTo
const gTempTargetPos: NiPoint3 = [0, 0, 0];

// A teleporting player
// slid across the other screen: a figure further from its report than any
// run covers between two reports (130 ms apart; Whirlwind Sprint's three
// words spread 2140 units over several) moved
// by a jump, and is put there instead of glided across in 0.2 s

// a teleport's slide:
// a cast teleport's look pops the
// figure to the landing by the server's SetPosition, which rides the
// reliable channel, while a movement report its caster sent before the
// landing rides the unreliable one and can arrive after the pop: glided to,
// it pulls the figure back toward the start, then the next reports glide it
// forward again (about 40 to 85 units back
// inside 250 ms, then a glide of about 80). A figure that jumped further than
// popDistance since the last report, to somewhere this code did not send it,
// was placed by something else: a pop. For popWindowMs after it, a report
// nearer the figure's place before the pop than the pop itself is such a
// stale report and is left unapplied
// The feel numbers as settings knobs
// (skymp5-client.movement in the settings file, read once; a plugin reload
// re-reads them), so a motion change is a settings line and a reload, not a
// build. The defaults are the values this file carried.
// on the other player's figure, frames
// go missing at leadSeconds 0.1 and the figure yoyos at 0.2: the glide has two
// shapes, chosen by the mode knob; the reasons are at translateTo's head
type MovementMode = "lead" | "follow";
type MovementKnobs = {
  mode: MovementMode;       // "follow" (the default): the figure glides to the sample itself, timed by the measured sample spacing; "lead": upstream's shape, led speed x leadSeconds ahead of the record
  leadSeconds: number;      // the running lead, speed x this ahead of the record (lead mode; the standing glide's time in both modes)
  leadDecay: number;        // the lead's run-out per standing sample (half)
  followMargin: number;     // follow mode: the glide's time as a multiple of the smoothed sample spacing, over one so the glide outlasts the wait for the next sample
  deadbandMoving: number;   // units a figure may stand off a fresh sample
  deadbandStill: number;    // units it settles from when the record is still
  popDistance: number;      // a jump this far, to a place not sent, is a pop
  popWindowMs: number;      // how long after a pop a stale report is ignored
  jumpDistance: number;     // a report this far from the figure places, never translates
  localGazeRadius: number;  // a puppet with no relayed gaze looks at the local player within this (0 off)
  stopHoldMs: number;       // how long a figure's own movement is held from its player's stop (sync/figureStop.ts)
};
let knobsCache: MovementKnobs | undefined;
// the puppets looking at the local player right now (the local gaze, below)
const localGaze = new Set<number>();
const movementKnobs = (): MovementKnobs => {
  if (knobsCache) return knobsCache;
  const defaults: MovementKnobs = { mode: "follow", leadSeconds: 0.2, leadDecay: 0.5, followMargin: 1.15, deadbandMoving: 8, deadbandStill: 4, popDistance: 256, popWindowMs: 600, jumpDistance: 1024, localGazeRadius: 450, stopHoldMs: STOP_HOLD_MS };
  const s = settings["skymp5-client"] as Record<string, unknown> | undefined;
  const given = (s && typeof s["movement"] === "object" && s["movement"]) ? s["movement"] as Record<string, unknown> : {};
  const out = { ...defaults } as Record<string, unknown>;
  for (const key of Object.keys(defaults)) {
    const v = given[key];
    if (typeof out[key] === "number" && typeof v === "number" && Number.isFinite(v)) out[key] = v;
  }
  // the one string knob: a known mode name overrides, anything else keeps the default, as a number knob's fallback does
  const mode = given["mode"];
  if (mode === "lead" || mode === "follow") out["mode"] = mode;
  knobsCache = out as MovementKnobs;
  return knobsCache;
};
const lastSent = new Map<number, NiPoint3>();
const lastReal = new Map<number, NiPoint3>();
// the record's target at the previous apply, per actor (its stillness)
const lastTarget = new Map<number, NiPoint3>();
// the running lead still to run out, per actor (c1 wrote 108 settle lines on
// Prisoner's figure, mean 6.7 units,
// max 36.8): a running figure is led speed x 0.2 s ahead of its record, and
// at the first Standing sample the lead vanished, so the settle pulled the
// figure back onto the record. The lead now runs out over the standing
// samples (halved each, gone under one unit) and the deadband stays at eight
// until it is gone
const leads = new Map<number, [number, number]>();
// the samples' arrival clock, per actor, follow mode's time base: when the
// last fresh sample was applied and the smoothed spacing between fresh
// samples, an exponential moving average (alpha 0.3) of each measured gap
// clamped to 0.08 to 0.4 s, so a frame hitch or a figure re-entering after
// seconds away moves it a step and not a leap; it starts at 0.14 s, the
// sender's 130 ms plus a frame. A settle (the view's re-apply of an unchanged
// record) is no arrival and leaves it alone. It is cleared where the lead's
// run-out clears the lead, lead mode's end of a run; follow mode sets no lead
// and keeps its clock for the session
const arrivals = new Map<number, { at: number; interval: number }>();
const kArrivalInitial = 0.14;
const kArrivalAlpha = 0.3;
const kArrivalMin = 0.08;
const kArrivalMax = 0.4;
const trackArrival = (refrId: number, settle: boolean): number => {
  const prev = arrivals.get(refrId);
  if (settle) {
    return prev ? prev.interval : kArrivalInitial;
  }
  const now = Date.now();
  let interval = kArrivalInitial;
  if (prev) {
    const gap = Math.min(kArrivalMax, Math.max(kArrivalMin, (now - prev.at) / 1000));
    interval = prev.interval + kArrivalAlpha * (gap - prev.interval);
  }
  arrivals.set(refrId, { at: now, interval });
  return interval;
};
const pops = new Map<number, { at: number; pos: NiPoint3; from: NiPoint3 }>();

const isStaleAfterPop = (refrId: number, real: NiPoint3, target: NiPoint3): boolean => {
  const now = Date.now();
  const sent = lastSent.get(refrId);
  const before = lastReal.get(refrId);
  lastReal.set(refrId, [real[0], real[1], real[2]]);
  if (
    sent && before &&
    ObjectReferenceEx.getDistance(real, before) > movementKnobs().popDistance &&
    ObjectReferenceEx.getDistance(real, sent) > movementKnobs().popDistance
  ) {
    pops.set(refrId, { at: now, pos: [real[0], real[1], real[2]], from: [before[0], before[1], before[2]] });
  }
  const pop = pops.get(refrId);
  if (!pop) {
    return false;
  }
  if (now - pop.at > movementKnobs().popWindowMs) {
    pops.delete(refrId);
    return false;
  }
  return ObjectReferenceEx.getDistance(target, pop.from) < ObjectReferenceEx.getDistance(target, pop.pos);
};

const translateTo = (refr: ObjectReference, m: Movement, settle = false, figure = false) => {
  // a copy that follows another seat's live body is the stream's until its
  // own knock ends (sync/knockState.ts): no sample moves
  // or turns it, while its health and death words still apply
  if (isFollowedDown(refr.getFormID())) {
    return;
  }
  const knobs = movementKnobs();
  const leadId = refr.getFormID();
  const interval = trackArrival(leadId, settle);
  // On the other player's figure, at
  // leadSeconds 0.1 the yoyo is less but frames go
  // missing; at the default 0.2 the figure overshoots the sender's stop and
  // walks back. Samples land about every 130 ms plus a frame, 140 to 155 ms
  // apart in practice, and a lead glide is given leadSeconds whatever that
  // spacing is. Longer than the spacing, the figure is still running when the
  // sender has stopped and learns of the stop a sample late: the yoyo.
  // Shorter, the glide finishes before the next sample lands and the figure
  // stands until it does, then runs at distance over the lead: the missing
  // frames. Follow mode gives up the lead: the target is the sample itself and
  // the glide is timed by the measured spacing times the margin, so the engine
  // is still gliding when the next sample lands and the next glide starts from
  // wherever the figure is. In the steady state the figure runs at the
  // sender's speed about one margin of spacing behind the newest sample: one
  // interval of delay, bought for continuous motion and a target the sender
  // really stood at, so no overshoot. It is the trade Skyrim Together makes
  // when it plays snapshots back on a delayed clock; upstream never
  // interpolated between samples. A standing sample is handled as in lead
  // mode: no lead was set, so none runs out, and the figure glides the rest
  // of the way to the stop under the deadbands below. Assumed:
  // that the follow
  // figure reads as continuous, and that its last glide into the stop in the
  // idle pose reads better than lead mode's walk back
  const follow = knobs.mode === "follow" && m.runMode !== "Standing";
  const time = follow ? interval * knobs.followMargin : knobs.leadSeconds;

  gTempTargetPos[0] = m.pos[0];
  gTempTargetPos[1] = m.pos[1];
  gTempTargetPos[2] = m.pos[2];

  // We do not want to add pos in case of standing-jumping
  if (m.runMode !== "Standing") {
    // the follow target is the sample's own position; lead mode adds the lead
    if (!follow) {
      // Local lag compensation
      // TODO: Remove "|| 0" hack (added to support old MpClientPlugin)
      const distanceAdd = (m.speed || 0) * time;
      const direction = m.rot[2] + m.direction;
      const lead: [number, number] = [Math.sin(direction / 180 * Math.PI) * distanceAdd, Math.cos(direction / 180 * Math.PI) * distanceAdd];
      leads.set(leadId, lead);
      gTempTargetPos[0] += lead[0];
      gTempTargetPos[1] += lead[1];
    }
  } else {
    // the lead's run-out: half of what was left, until it is under one unit
    const left = leads.get(leadId);
    if (left) {
      const lead: [number, number] = [left[0] * knobs.leadDecay, left[1] * knobs.leadDecay];
      if (Math.hypot(lead[0], lead[1]) < 1) {
        leads.delete(leadId);
        arrivals.delete(leadId);
      } else {
        leads.set(leadId, lead);
        gTempTargetPos[0] += lead[0];
        gTempTargetPos[1] += lead[1];
      }
    }
  }

  const refrRealPos = ObjectReferenceEx.getPos(refr);
  const distance = ObjectReferenceEx.getDistance(refrRealPos, gTempTargetPos);

  const speed = distance / time;

  const angleDiff = Math.abs(m.rot[2] - refr.getAngleZ());
  // a stagger's push can leave a figure 6
  // to 7.6 units from the record on the caster's screen, under the 8-unit
  // deadband a standing figure keeps against a fresh sample's jitter, and
  // with its player standing still no sample ever moved it back: the 2 s re-apply
  // ran the same gate, and the Flames stream aimed at the record missed
  // half its ticks. The periodic re-apply settles from one unit instead
  // The re-apply's `settle` never comes for a player's figure: its game
  // reports movement at every tick while it stands, so every apply is a
  // fresh sample (a figure can stand 6.9
  // units off for ten seconds). So the record's own stillness decides: a
  // target equal to the last one this code sent (the player stands where it
  // stood) has no jitter to guard against, and a standing figure settles
  // onto it from one unit; a moving target keeps the eight
  // The record's stillness is read from consecutive records, not from the
  // last translation sent: a figure placed by a teleport that never walked
  // has no translation behind it and would never settle (4.4
  // and 4.9 units off, no
  // settle fired)
  const refrId0 = refr.getFormID();
  const prevTarget = lastTarget.get(refrId0);
  lastTarget.set(refrId0, [gTempTargetPos[0], gTempTargetPos[1], gTempTargetPos[2]]);
  const recordStill = prevTarget !== undefined && ObjectReferenceEx.getDistance(prevTarget, gTempTargetPos) < 0.5;
  const deadband = settle || (recordStill && !leads.has(refrId0)) ? knobs.deadbandStill : knobs.deadbandMoving;
  const offBy = ObjectReferenceEx.getDistanceNoZ(refrRealPos, gTempTargetPos);
  if (
    m.runMode !== "Standing" ||
    m.isInJumpState ||
    offBy > deadband ||
    angleDiff > 80 ||
    Actor.from(refr)?.getSitState() === 3
  ) {
    const actor = Actor.from(refr);
    // a dead body is never settled (the move
    // below already skipped it), and it never logs the settle either; c1
    // printed "settle 39fe4: 45.7 units" 4,583 times in ten minutes, once per
    // host sample, for a body at rest 45 units off its record (under
    // restBody's 64). The ragdoll's rest is the body's position from here on
    if (actor && actor.isDead()) {
      return;
    }
    // down: by its player's relayed Ragdoll (Variable10), by this game's own
    // knock until its get-up (sync/knockState.ts, the push's flight), or, for
    // another player's figure, by any ragdoll its engine holds here (a grab's
    // or a throw's, no knock marked): its stream or its rest places it, and
    // the record resumes after its get-up (sync/recordDown.ts). Read before
    // the settle line, so a down copy logs none
    if (actor) {
      const relayedRagdoll = actor.getActorValue("Variable10") < -999;
      const knockedDown = isKnockedDown(refrId0);
      const ragdollHere = figure && !relayedRagdoll && !knockedDown && getBodyClass(refrId0)?.ragdoll === true;
      if (recordDown({ relayedRagdoll, knockedDown, figure, ragdollHere })) {
        return;
      }
    }
    if (m.runMode === "Standing" && offBy > deadband && deadband === knobs.deadbandStill) {
      // the settle, on the in-game console (rare: a standing figure or puppet
      // found off its still record); the watch's track is the lab's read
      printConsole(`settle ${refrId0.toString(16)}: ${offBy.toFixed(1)} units from (${refrRealPos[0].toFixed(0)}, ${refrRealPos[1].toFixed(0)}) to (${gTempTargetPos[0].toFixed(0)}, ${gTempTargetPos[1].toFixed(0)})`);
    }

    if (!actor || !actor.isDead()) {
      const refrId = refr.getFormID();
      if (isStaleAfterPop(refrId, refrRealPos, gTempTargetPos)) {
        return;
      }
      lastSent.set(refrId, [gTempTargetPos[0], gTempTargetPos[1], gTempTargetPos[2]]);
      // the teleport snap: a report the
      // server vouched for as a jump (ActorJump) places at any distance
      const teleport = distance > knobs.jumpDistance || m.placed;
      // ADR-073 decision 6: a settle or a landing (a teleport, a copy's
      // first place) never puts a figure inside a horse that is ridden in
      // this game; a move between landings is the record's, as before
      if (figure && (settle || teleport)) {
        const horses: { id: number; place: [number, number, number] }[] = [];
        for (const horse of riddenHorses()) {
          if (horse === refrId0) {
            continue;
          }
          const copy = ObjectReference.from(Game.getFormEx(horse));
          if (copy) {
            horses.push({ id: horse, place: ObjectReferenceEx.getPos(copy) });
          }
        }
        const cleared = clearLanding(gTempTargetPos as [number, number, number], horses, MOUNT_CLEAR_RADIUS);
        gTempTargetPos[0] = cleared[0];
        gTempTargetPos[1] = cleared[1];
        gTempTargetPos[2] = cleared[2];
      }
      if (figure) {
        probeTail(refrId0, teleport ? "setPosition" : "translateTo", distance);
      }
      if (teleport) {
        refr.setPosition(gTempTargetPos[0], gTempTargetPos[1], gTempTargetPos[2]);
        refr.setAngle(m.rot[0], m.rot[1], m.rot[2]);
        return;
      }
      refr.translateTo(
        gTempTargetPos[0],
        gTempTargetPos[1],
        gTempTargetPos[2],
        m.rot[0],
        m.rot[1],
        m.rot[2],
        speed,
        0
      );
    }
  }
};

// The tail probe: for a figure whose body has a tail (a part named
// TailBone01), its tail bone's distance from the figure's reference (the
// actor's own place), and its COM body's, read right before a record move and
// two frames after, the lines sync/tailProbeRule.ts picks ("[verb:movement]
// tail <id> <kind> <d> units: tail <before> to <after>, COM <before> to
// <after> from its reference"). A read: nothing moves for it
const tailIndex = new Map<number, number>();
const tailMoves = new Map<number, number>();
const tailFromRef = (refrId: number): { tail: number; com: number } | undefined => {
  let index = tailIndex.get(refrId);
  if (index === undefined) {
    const c = getBodyClass(refrId);
    if (c === null) {
      return undefined;
    }
    index = c.parts.findIndex((p) => p.node.indexOf("TailBone01") >= 0);
    tailIndex.set(refrId, index);
  }
  if (index < 0) {
    return undefined;
  }
  const body = readBodies([refrId], true)[0];
  const bone = body && body.bones ? body.bones[index] : undefined;
  const ref = ObjectReference.from(Game.getFormEx(refrId));
  if (!body || !bone || !ref) {
    return undefined;
  }
  const at: NiPoint3 = [ref.getPositionX(), ref.getPositionY(), ref.getPositionZ()];
  const from = (p: number[]) => Math.hypot(p[0] - at[0], p[1] - at[1], p[2] - at[2]);
  return { tail: from(bone.pos), com: from(body.pos) };
};
const probeTail = (refrId: number, kind: "setPosition" | "translateTo", distance: number): void => {
  const before = tailFromRef(refrId);
  if (before === undefined) {
    return;
  }
  const moves = tailMoves.get(refrId) ?? 0;
  tailMoves.set(refrId, moves + 1);
  once("update", () => once("update", () => {
    const after = tailFromRef(refrId);
    if (after !== undefined && tailProbeLogs({ kind, before: before.tail, after: after.tail, moves })) {
      logLab("verb:movement", `tail ${refrId.toString(16)} ${kind} ${distance.toFixed(0)} units: tail ${before.tail.toFixed(0)} to ${after.tail.toFixed(0)}, COM ${before.com.toFixed(0)} to ${after.com.toFixed(0)} from its reference`);
    }
  }));
};

const teleportIfNeed = (refr: ObjectReference, m: Transform) => {
  if (
    isInDifferentWorldOrCell(refr, m.worldOrCell) ||
    (!refr.is3DLoaded() && isInDifferentExteriorCell(refr, m.pos))
  ) {
    throw new RespawnNeededError("needs to be respawned");
  }
  return false;
};

const cellWidth = 4096;

const isInDifferentExteriorCell = (refr: ObjectReference, pos: NiPoint3) => {
  const currentPos = ObjectReferenceEx.getPos(refr);
  const playerPos = ObjectReferenceEx.getPos(Game.getPlayer() as Actor);
  const targetDistanceToPlayer = ObjectReferenceEx.getDistance(playerPos, pos);
  const currentDistanceToPlayer = ObjectReferenceEx.getDistance(playerPos, currentPos);
  return currentDistanceToPlayer > cellWidth && targetDistanceToPlayer <= cellWidth;
};

const isInDifferentWorldOrCell = (
  refr: ObjectReference,
  worldOrCell: number
) => {
  return worldOrCell !== ObjectReferenceEx.getWorldOrCell(refr);
};
