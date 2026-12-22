// @ts-expect-error (TODO: Remove in 2.10.0)
import { callNative, settings, Actor, Form, FormType, MagicEffect, Menu, interruptCast, castSpellImmediate, applyHitEnchantment, placeAreaEffect, printConsole, applyAnimationVariablesToActor, getAnimationVariablesFromActor, ActorAnimationVariables } from 'skyrimPlatform';
import { contactHand, toldCastRoute } from "../../sync/hitEnchantment";
import * as sp from 'skyrimPlatform';
import { holdFigureAimOffset, releaseFigureAimOffset } from "../../sync/figureAim";
import { landsOnItsTarget } from "../../sync/spellDelivery";
import { RIDDEN_BY, riderIndexFromWord, setRidden } from "../../sync/mountPose";
import { MountClaimService } from "./mountClaimService";
import { localIdOf } from "../../sync/createdForms";
import {
  Cell,
  Game,
  ObjectReference,
  TESModPlatform,
  Ui,
  Utility,
  WorldSpace,
  on, // TODO: use this.controller.on instead
  once, // TODO: use this.controller.once instead
  Spell,
  Enchantment,
  storage, // TODO: use this.sp.storage instead
  MenuOpenEvent,
  MenuCloseEvent,
} from 'skyrimPlatform';

import * as messages from '../../messages';

/* eslint-disable @typescript-eslint/no-empty-function */
import { ObjectReferenceEx } from '../../extensions/objectReferenceEx';
import { IdManager } from '../../lib/idManager';
import { nameof } from '../../lib/nameof';
import { setActorValuePercentage } from '../../sync/actorvalues';
import { applyAppearanceToPlayer } from '../../sync/appearance';
import { withOverlayRace } from '../../sync/raceOverlay';
import { applyEquipment, isBadMenuShown, applyPlayerHands, Equipment, equippedAmmoAmong, handsTouchedBy, wearLoginDress } from '../../sync/equipment';
import { Inventory, applyInventory, ApplyInventoryReport, getInventory, keepSurplus } from '../../sync/inventory';
import { ownMoveHolds, stillReads } from '../../sync/ownMoves';
import { holdBook, releaseBook, heldBookBases } from '../../sync/bookHold';
import { LatestPerKey } from '../../sync/latestPerKey';
import { ContainerApplyQueue } from '../../view/containerApplyQueue';
import { Movement } from '../../sync/movement';
import { resetSpellsAddedSinceLogin, syncSpells } from '../../sync/spell';
import { layRecordedDay } from '../../sync/barter';
import { ModelApplyUtils } from '../../view/modelApplyUtils';
import { FormModel, WorldModel } from '../../view/model';
import { LoadGameService } from './loadGameService';
import { TimersService } from './timersService';
import { UpdateMovementMessage } from '../messages/updateMovementMessage';
import { ChangeValuesMessage } from '../messages/changeValuesMessage';
import { UpdateAnimationMessage } from '../messages/updateAnimationMessage';
import { UpdateEquipmentMessage } from '../messages/updateEquipmentMessage';
import { RagdollService } from './ragdollService';
import { UpdateAppearanceMessage } from '../messages/updateAppearanceMessage';
import { TeleportMessage } from '../messages/teleportMessage';
import { DeathStateContainerMessage } from '../messages/deathStateContainerMessage';
import { RespawnNeededError } from '../../lib/errors';
import { isFigureForm } from '../../sync/figureForm';
import { OpenContainerMessage } from '../messages/openContainerMessage';
import { ActivateMessage } from '../messages/activateMessage';
import { ClientListener, CombinedController, Sp } from './clientListener';
import { ConnectionMessage } from '../events/connectionMessage';
import { SetInventoryMessage } from '../messages/setInventoryMessage';
import { CreateActorMessage, CreateActorMessageAdditionalProps, SetNodeScaleEntry, SetNodeTextureSetEntry } from '../messages/createActorMessage';
import { DestroyActorMessage } from '../messages/destroyActorMessage';
import { SetRaceMenuOpenMessage } from '../messages/setRaceMenuOpenMessage';
import { UpdatePropertyMessage } from '../messages/updatePropertyMessage';
import { TeleportMessage2 } from '../messages/teleportMessage2';

// TODO: refactor worldViewMisc into service
import {
  getObjectReference,
  getViewFromStorage,
  remoteIdToLocalId,
  getLocalRefrIdOfIndex,
  localIdToRemoteId,
  carriedActions,
} from '../../view/worldViewMisc';
import { TimeService } from './timeService';
import { HostService } from './hostService';
import { ObjectAnimationService } from './objectAnimationService';
import { ScriptStateService } from './scriptStateService';
import { PuppetService } from "./puppetService";
import { RaceMenuService } from "./raceMenuService";
import { logTrace, logError, logLab } from '../../logging';

import { SpellCastMessage } from '../messages/spellCastMessage';
import { ActorJumpMessage } from '../messages/actorJumpMessage';
import { UpdateAnimVariablesMessage } from '../messages/updateAnimVariablesMessage';
import { UpdateActionMessage } from '../messages/updateActionMessage';
import { MsgType } from '../../messages';

export const getPcInventory = (): Inventory | undefined => {
  const res = storage['pcInv'];
  if (typeof res === 'object' && (res as any)['entries']) {
    return res as Inventory;
  }
  return undefined;
};

const setPcInventory = (inv: Inventory): void => {
  storage['pcInv'] = inv;
};

// a script's AddItem or
// RemoveItem on this seat's own player is the player's own record, which
// ScriptCallService reports (ScriptCall 75) and the server records as
// reported, its SetInventory then carrying it into pcInv. Until then the
// apply below would undo it (a fragment's 25
// gold gone about 2.4 s after the grant, on the next apply). So the report
// holds its base from the call's arrival in JS (the batch the dispatch
// queued, ahead of the latent body that moves the item) until a while past
// its send: the apply leaves the engine's surplus of a held add
// (inventory.ts keepSurplus) and its deficit of a held removal
// (keepDeficit), and once the hold lapses the record, the server's echo in
// it by then, lands as before. A grant the server refused (a leveled list,
// E_SCRIPTCALL_LEVELED) is the record's again at the lapse. The holds are
// this game's own moves of every reference (sync/ownMoves.ts), the player's
// among them; containersService holds each stack a container event reported
// the same way. JS state alone, read by the update's apply
export const holdPcInventoryBase = (baseId: number, sides: number, until: number): void => {
  ownMoveHolds.hold(0x14, baseId, sides, until);
};

// the player's holds still running at `now`; undefined when none runs
const pcInvKept = (now: number): Map<number, number> | undefined => {
  let kept = ownMoveHolds.kept(0x14, now);
  // sync/bookHold.ts: an open world book's base
  // keeps the engine's surplus while its Book Menu decides and through a
  // Take's echo, so the close still reads the Take's copy
  heldBookBases(now).forEach((baseId) => {
    kept = kept ?? new Map<number, number>();
    kept.set(baseId, (kept.get(baseId) ?? 0) | keepSurplus);
  });
  return kept;
};

let pcInvLastApply = 0;
// A crafting sitting changes this engine's inventory ahead of the record, so
// the loop below lays nothing from the sitting's start to the server's
// answer. The sitting's hold is set at the Crafting Menu's open
// (CraftService.onMenuOpen) and kept past its close: Skyrim Platform sends
// `update` before it runs the frame's queued tasks
// (SkyrimPlatform.cpp:165-171, :482), and the menu's close is one of them
// (EventHandler.cpp:2353), so the first update after the close would apply
// the record from before the sitting before CraftService read the sitting's
// end. The close turns it into the reply's hold, which only the answer to
// the sitting's last report ends (SetInventory's craftAck; an inventory the
// server sent before it read the report names none), or its time; a
// sitting that reported nothing just ends it. A sitting whose
// close never reached CraftService ends on its own sittingCloseGraceMs after
// the first update that found the menu shut. JS state alone
let pcInvSitting: { closedSeenMs?: number } | undefined;
let pcInvReply: { awaitSeq: number; until: number } | undefined;
const sittingCloseGraceMs = 2000;
export const holdPcInventoryForSitting = (): void => {
  pcInvSitting = {};
};
export const holdPcInventoryForReply = (seq: number, ms: number): void => {
  pcInvSitting = undefined;
  pcInvReply = { awaitSeq: seq, until: Date.now() + ms };
};
export const releasePcInventorySitting = (): void => {
  pcInvSitting = undefined;
};
const craftHoldsApply = (now: number): boolean => {
  if (pcInvSitting) {
    if (Ui.isMenuOpen('Crafting Menu')) {
      pcInvSitting.closedSeenMs = undefined;
      return true;
    }
    if (pcInvSitting.closedSeenMs === undefined) {
      pcInvSitting.closedSeenMs = now;
    }
    if (now - pcInvSitting.closedSeenMs < sittingCloseGraceMs) {
      return true;
    }
    logLab('verb:craft', 'a crafting sitting whose close was never read; the record applies');
    pcInvSitting = undefined;
  }
  if (pcInvReply) {
    if (now < pcInvReply.until) {
      return true;
    }
    logLab('verb:craft', `no answer to crafting report ${pcInvReply.awaitSeq} in time; the record applies`);
    pcInvReply = undefined;
  }
  return false;
};
// the equipment a login's wipe dressed the player
// from (applyPcInv below), left for the hands pass after this loop's next
// apply, the one that lands the record's plain rows after that wipe. Kept
// until `until`, the loop's period twice past the wipe: a menu held open
// longer at the login holds the apply back (isBadMenuShown), and a weapon
// the player swapped in it then stays the player's
let loginHands: { eq: Equipment; until: number } | undefined;
const loginHandsMs = 10000;
on('update', () => {
  if (craftHoldsApply(Date.now())) {
    return;
  }
  if (isBadMenuShown()) {
    return;
  }
  if (Date.now() - pcInvLastApply > 5000) {
    const pcInv = getPcInventory();
    const player = pcInv ? Game.getPlayer() : null;
    // the record lands only on an update whose read of the player's
    // inventory equals the read of the update before it, so the container
    // events of the engine's moves before it (an arrest's strip and outfit
    // under its load screen) are reported and held first (sync/ownMoves.ts);
    // until then the apply stays due
    if (player && !stillReads.ready(0x14, JSON.stringify(getInventory(player).entries))) {
      return;
    }
    pcInvLastApply = Date.now();
    if (pcInv && player) {
      const report: ApplyInventoryReport = { changed: new Set<number>() };
      applyInventory(player, pcInv, false, true, true, report, pcInvKept(Date.now()));
      // a created form the record names was still being made by this
      // engine's creator; the next apply comes in half a second
      if (report.pending) {
        pcInvLastApply = Date.now() - 4500;
      }
      // the first draw after
      // a relaunch's login nocked no arrow: a login wipes the player's
      // inventory and lays the equipment's worn rows (applyEquipment, twice:
      // applyPcInv below), and this loop's next apply lands the record's
      // plain rows after each wipe (the 40 arrows of a quiver the record
      // splits into one worn arrow and the rest, 38's console; the bow
      // itself), the last word on the hands. The pass
      // after it read the worn flags of the server's rows, which a player's
      // rows never carry (inventory.ts ApplyInventoryReport), so it equipped
      // nothing. Now the apply's report names every base id it added or
      // removed, and the hands pass runs when one of them is a hand's item:
      // after the first apply that follows a login's wipe, with that login's
      // equipment (consumed here) and the fresh equip a wipe needs
      // (sync/equipment.ts applyPlayerHands); after any other apply, with
      // the ammo this engine had equipped among the changed ids (an arrow
      // count drift from shooting re-adds the ammo), read
      // in this tick before the apply's adds land, its isEquipped check
      // kept. Never with the login's equipment in play: the player may have
      // put that bow away since. The apply's own report is the one check
      // this loop pays per five seconds
      const login = loginHands !== undefined && Date.now() <= loginHands.until ? loginHands.eq : undefined;
      loginHands = undefined;
      // the login's worn rows this apply laid plain, put on once its adds
      // have landed (sync/equipment.ts wearLoginDress)
      if (login) {
        Utility.wait(0.1).then(() => {
          const again = Game.getPlayer();
          if (again) {
            wearLoginDress(again, login);
          }
        });
      }
      const hands = login ?? equippedAmmoAmong(player, report.changed);
      if (hands && handsTouchedBy(hands, report.changed)) {
        Utility.wait(0.1).then(() => {
          const again = Game.getPlayer();
          if (again) {
            applyPlayerHands(again, hands, login !== undefined);
          }
        });
      }
    }
  }
});

// SkyMP's rotations are degrees (the client sends ObjectReference.GetAngleX,
// Y and Z); TESModPlatform.moveRefrToPosition hands them to the engine's
// TESObjectREFR::MoveTo_Impl, which stores radians (CommonLibSSE-NG
// TESObjectREFR.cpp: GetAngleZ returns data.angle.z unconverted). A
// teleport to 180 unconverted faces 233.24 degrees (180 radians).
const degreesToRadians = (degrees: number) => degrees * Math.PI / 180;

// a burst longer than this keeps its newest events: a sender's burst, and
// what arrives while the view holds a hand's spell start for up to a second
// (view/formView.ts)
const maxQueuedAnimations = 32;
// a cast is three actions; a burst from two
// hands stays under this
const maxQueuedActions = 16;
// the casting booleans in Skyrim Platform's master behavior list, by index
// (the fork's skyrim-platform/src/platform_se/skyrim_platform/Magic/
// AnimVariableMasterGraphIndexes.cpp, CreateDefault: IsCastingDual 5,
// IsCastingRight 7, IsCastingLeft 8, bWantCastLeft 14, bWantCastRight 15,
// bCastReady 20, NotCasting 59), packed one byte each
const figureCastingBooleanIndexes = [5, 7, 8, 14, 15, 20, 59];

// a world book's open on this seat, from the server's open reply to its Book
// Menu's close (RemoteServer's book branch)
interface BookOpen {
  remoteId: number;
  localId: number;
  baseId: number;
  // the reference's parent cell before the engine's activation (0 for none)
  cellId: number;
  // the player's count of the base before the engine's activation
  heldBefore: number;
  menuOpened: boolean;
  // the open deadline's timer (TimersService), 0 when none runs
  deadline: number;
}

export class RemoteServer extends ClientListener {
  constructor(private sp: Sp, private controller: CombinedController) {
    super();

    this.controller.emitter.on("setInventoryMessage", (e) => this.onSetInventoryMessage(e));
    this.controller.emitter.on("openContainerMessage", (e) => this.onOpenContainerMessage(e));
    this.controller.emitter.on("updateMovementMessage", (e) => this.onUpdateMovementMessage(e));
    this.controller.emitter.on("updateAnimationMessage", (e) => this.onUpdateAnimationMessage(e));
    this.controller.emitter.on("updateEquipmentMessage", (e) => this.onUpdateEquipmentMessage(e));
    this.controller.emitter.on("changeValuesMessage", (e) => this.onChangeValuesMessage(e));
    this.controller.emitter.on("updateAppearanceMessage", (e) => this.onUpdateAppearanceMessage(e));
    this.controller.emitter.on("teleportMessage", (e) => this.onTeleportMessage(e));
    this.controller.emitter.on("teleportMessage2", (e) => this.onTeleportMessage(e));
    this.controller.emitter.on("createActorMessage", (e) => this.onCreateActorMessage(e));
    this.controller.emitter.on("destroyActorMessage", (e) => this.onDestroyActorMessage(e));
    // the references whose props wait for the engine to load them (onceLoad):
    // swept every PENDING_LOAD_SWEEP_MS on the update thread (natives live
    // there), at once after a cell loads or attaches
    this.controller.on("update", () => this.sweepPendingLoads());
    this.controller.on("cellFullyLoaded", () => { this.pendingLoadSweepAt = 0; });
    this.controller.on("cellAttach", () => { this.pendingLoadSweepAt = 0; });
    this.controller.emitter.on("setRaceMenuOpenMessage", (e) => this.onSetRaceMenuOpenMessage(e));
    this.controller.emitter.on("updatePropertyMessage", (e) => this.onUpdatePropertyMessage(e));
    this.controller.emitter.on("deathStateContainerMessage", (e) => this.onDeathStateContainerMessage(e));

    this.controller.emitter.on("connectionAccepted", () => this.handleConnectionAccepted());

    this.controller.emitter.on("spellCastMessage", (e) => this.onSpellCastMessage(e));
    this.controller.emitter.on("actorJumpMessage", (e) => this.onActorJumpMessage(e));
    this.controller.emitter.on("updateAnimVariablesMessage", (e) => this.onUpdateAnimVariablesMessage(e));
    this.controller.emitter.on("updateActionMessage", (e) => this.onUpdateActionMessage(e));
    // the books client half: a world book's Book Menu, opened on the
    // server's reply, is decided at its close (onBookMenuClose)
    this.controller.on("menuOpen", (e) => this.onBookMenuOpen(e));
    this.controller.on("menuClose", (e) => this.onBookMenuClose(e));

  }

  private onSetInventoryMessage(event: ConnectionMessage<SetInventoryMessage>): void {
    this.numSetInventory++;

    const msg = event.message;
    once('update', () => {
      setPcInventory(msg.inventory);
      // the answer to the sitting's last report ends the reply's hold; any
      // other inventory waits under it
      if (pcInvReply && msg.craftAck !== undefined && msg.craftAck >= pcInvReply.awaitSeq) {
        pcInvReply = undefined;
      }

      let blocked = false;

      this.controller.emitter.emit('queryBlockSetInventoryEvent', {
        block: () => blocked = true
      });

      if (!blocked) {
        pcInvLastApply = 0;
      }
    });
  }

  private onOpenContainerMessage(event: ConnectionMessage<OpenContainerMessage>): void {
    once('update', async () => {
      // the host's own open: on the
      // seat whose engine opens the menu itself (a host looting a body, a
      // container's native activation) the game is paused in that menu by
      // the time this runs, and Utility.wait is game time, so it stalled
      // until the menu closed: the "waiting ... to be true" line printed
      // after the close, the checker then found the menu closed, waited its
      // 15 s deadline and gave up, and the closing activation released the
      // occupancy 15 s late.
      // waitMenuMode runs while paused (Papyrus's own rule), so the checker
      // sees the open menu at once and the close sends the second activation.
      await Utility.waitMenuMode(0.1); // Give a chance to update inventory

      const remoteId = event.message.target;
      const localId = remoteIdToLocalId(remoteId);
      const refr = ObjectReference.from(Game.getFormEx(localId));

      if (refr === null) {
        logError(this, 'onOpenContainerMessage - refr not found', 'remoteId', remoteId.toString(16), 'localId', localId.toString(16));
        return;
      }

      const baseObject = refr.getBaseObject();
      const baseType = baseObject?.getType();

      // a body
      // released from the puppet state at its death keeps its AI off (the
      // promote's dead branch, H-54e: a corpse with its AI on walks), and the
      // engine refuses every activation of it in that state, the player's E
      // and this handler's alike; with the AI on it takes one. So the AI
      // goes on for the open alone and off again at the first sight of the
      // menu, or after kCorpseAiMs if none comes: the game pauses in the
      // menu, so nothing walks while it is open.
      // a body
      // released from the puppet state at its death keeps its AI off (the
      // promote's dead branch, H-54e: a corpse with its AI on walks), and the
      // engine refuses every activation of it in that state; with the AI on it
      // takes one. The open of such a body runs on the timers service with no
      // await after the switch:
      // the handler's next await after enableAI(true) never resumed, whatever
      // it awaited, while the plugin ran on. The timers' callbacks run inside
      // the game's update (TimersService processes them on 'update' when the
      // player exists), so the natives are legal there.
      // ADR-067 decision 6 (the exclusive container hold): a dead body is
      // activation-blocked like a CONT on every seat (PuppetService.
      // blockDeadBody), so this handler is the one way its loot menu opens,
      // for the one looter the server admitted. The activate(player, true)
      // below and openBodyOnTimers' run with default processing only
      // (TESObjectREFR::ActivateRef's a_defaultProcessingOnly, CommonLibSSE-NG
      // include/RE/T/TESObjectREFR.h:367; the block is ExtraFlags
      // kBlockActivate, src/RE/T/TESObjectREFR.cpp:843), the call that opens
      // a blocked chest in every container scenario. That it opens the loot
      // ContainerMenu on a blocked dead actor too (the NPC base's Activate
      // and OpenContainer(kLoot)) is assumed;
      // the block's state is logged
      // at each open.
      if (baseType === FormType.NPC) {
        const ac = Actor.from(refr);
        if (ac && ac.isDead()) {
          if (!ac.isAIEnabled()) {
            this.openBodyOnTimers(localId, event.message.target, ac);
            return;
          }
          logLab("verb:containers", `body ${localId.toString(16)}: the server's open on ${refr.isActivationBlocked() ? "a blocked" : "an unblocked"} body with its AI on`);
        }
      }

      // the books client half (onBookMenuClose): the facts a world book's
      // close is decided by, read before the engine's activation
      const book = baseType === FormType.Book && baseObject ? this.bookOpenAt(refr, remoteId, baseObject) : undefined;

      refr.activate(Game.getPlayer(), true);

      if (book !== undefined) {
        this.awaitBookMenu(book);
        return;
      }

      let functionChecker: (() => boolean) | null = null;
      // a bed's own open fact, set on the furniture path alone (F2 below)
      let openedAsBed: (() => boolean) | null = null;
      // a use that seats nobody, its end, set on the furniture path alone
      // (below)
      let usedSeatless: (() => boolean) | null = null;
      let factName = "";
      let delaySeconds = -1.0;
      if (baseType === FormType.Container) {
        functionChecker = () => Ui.isMenuOpen("ContainerMenu");
        factName = "'ContainerMenu open'";
        delaySeconds = 0.0;
      } else if (baseType === FormType.Furniture) {
        functionChecker = () => !!Game.getPlayer()?.getFurnitureReference();
        factName = "'getFurnitureReference not null'";
        delaySeconds = 1.0;
        // F2: a vanilla bed opens the Sleep/Wait Menu and never seats the
        // player, which is why the server's bed branch sets no occupant
        // (MpObjectReference::ProcessActivateNormal, IsSleepFurniture). So
        // getFurnitureReference stayed null through every sleep, this wait
        // ran its 15 s out while the rest was already granted, and the "gave
        // up waiting ... releasing the occupant" line was noise for a bed
        // with no occupant. The open menu is the bed's open fact; the flow
        // ends there, with no second activation to send (the server's second
        // activation of a FURN only clears an occupant, ProcessActivateSecond).
        // A chair's path is unchanged: its menu never opens.
        // RE::SleepWaitMenu::MENU_NAME (CommonLibSSE-NG include/RE/S/SleepWaitMenu.h:16).
        openedAsBed = () => Ui.isMenuOpen("Sleep/Wait Menu");
        // a furniture that seats nobody (the puzzle lever 0xaa8c3, FURN
        // LeverPushAnimatingNoPlayer): the engine's use is the one graph
        // event it sends the furniture, and its user neither sits nor waits
        // to sit (SIT_SLEEP_STATE kNormal, CommonLibSSE-NG
        // include/RE/A/ActorState.h:67), so the use ends at that event.
        // Waiting for a seat would run the deadline out while the server
        // holds the occupant and refuses every other pull, which then plays
        // on no screen. A seated furniture's own events come with its user
        // sitting or waiting to sit, so its path is unchanged
        const objectAnimation = this.controller.lookupListener(ObjectAnimationService);
        usedSeatless = () => objectAnimation.useRaised(localId) && Game.getPlayer()?.getSitState() === 0;
      } else if (baseType === FormType.NPC && Actor.from(refr)?.isDead()) {
        // the deaths: a corpse is a container
        functionChecker = () => Ui.isMenuOpen("ContainerMenu");
        factName = "'ContainerMenu open' (a corpse)";
        delaySeconds = 0.0;
      }

      if (functionChecker === null) {
        logTrace(this, "onOpenContainerMesage - not a container or furniture", baseType);
        return;
      }

      // In SkyMP containers have 2-nd, closing activation under the hood.
      // This differs from Skyrim's behavior, where it's just one activation.

      (async () => {
        // the first wait has a
        // deadline. This loop once spun for
        // minutes (2000 Utility.wait calls, five a second) after Shadowbond's
        // swap moved the player away from a container it had just activated:
        // the menu never opened, and the server kept the player as the
        // object's occupant (MpObjectReference::occupant) until a destroy.
        // On giving up the second activation is still sent, which the server
        // takes without the reach check, so the occupant is released.
        const kOpenDeadlineMs = 15000;
        const openDeadline = Date.now() + kOpenDeadlineMs;
        let opened = true;
        let seatless = false;
        logTrace(this, "onOpenContainerMesage - waiting for", factName, "to be true");
        while (!functionChecker()) {
          if (openedAsBed !== null && openedAsBed()) {
            logTrace(this, "onOpenContainerMesage - the Sleep/Wait Menu opened: a bed, which seats nobody; no second activation");
            return;
          }
          if (usedSeatless !== null && usedSeatless()) {
            seatless = true;
            break;
          }
          if (Date.now() > openDeadline) {
            opened = false;
            break;
          }
          // Utility.wait is suspended in menu mode, so a wait begun before
          // the menu opened resumed only at its close, the open was never
          // seen, and the occupant left by the give-up path at the deadline
          // (15 s late for a short open; every open since the seats run
          // Skyrim Souls RE, whose unpaused menus keep the VM's menu mode).
          // waitMenuMode runs through a menu, as the closing delay below
          // already does, so the open is seen and the close is timely
          await Utility.waitMenuMode(0.1);
        }

        if (seatless) {
          logTrace(this, "onOpenContainerMesage - the use raised its event and seats nobody: it ends there");
        } else if (opened) {
          logTrace(this, "onOpenContainerMesage - waiting for", factName, "to be false");
          while (functionChecker()) await Utility.waitMenuMode(0.1);
          logTrace(this, "onOpenContainerMesage - menu closed", factName);
        } else {
          logTrace(this, "onOpenContainerMesage - gave up waiting for", factName, "after", kOpenDeadlineMs, "ms; releasing the occupant");
        }

        const message: ActivateMessage = {
          t: messages.MsgType.Activate,
          data: {
            caster: 0x14, target: event.message.target, isSecondActivation: true
          }
        };

        logTrace(this, "onOpenContainerMesage - waiting", delaySeconds, "seconds before sending ActivateMessage");

        Utility.waitMenuMode(delaySeconds).then(() => {
          this.controller.emitter.emit("sendMessage", {
            message: message,
            reliability: "reliable"
          });

          logTrace(this, "onOpenContainerMesage - sent ActivateMessage", message);
        });
      })().catch((err) => logError(this, "onOpenContainerMesage - the open's chain threw", err));
    });
  }

  // The books client half. The
  // server half (the fork's MpObjectReference::
  // ProcessActivateNormal book branch, ProcessActivateSecond's, and
  // ActionListener::OnActivate's pickup rule) answers a
  // player's activation of a world book that teaches no spell with this open
  // reply and takes nothing, keeping the book open for that player; the
  // activate above runs the engine's own activation of the book, which opens
  // this game's Book Menu (R3; read open from the same default
  // processing only call, its kShow 183 ms after the
  // activate). The menu's close is decided by outcome, never by mechanism:
  // the reference gone from the world (not found, deleted, disabled, or out
  // of the cell it stood in) and the player holding more of its base than
  // before the open is a Take, sent first as the one Activate the server's
  // book branch takes as the pickup; anything else is a close, sent as the
  // closing activation (isSecondActivation true), which forgets the open.
  // Exactly one of the two per open, each with its line; a refused case (no
  // menu within bookMenuDeadlineMs, the reference gone with no copy held, a
  // copy held with the reference still placed) sends the closing activation
  // and logs its own; an open replaced by the server's next before its close
  // sends nothing (the server forgets an open at the player's activation of
  // anything else that reaches ProcessActivateNormal). No scan and no new
  // crossing into JS: the menu's own events decide, Skyrim Platform's
  // menuOpen and menuClose, which already reach JS for LockService and the
  // other menu listeners (raised on the update after the engine's
  // MenuOpenCloseEvent, skyrim-platform EventHandler.cpp, so natives are
  // legal there, as LockService reads them), and one TimersService
  // deadline. The two loops that would erase the facts first are held for
  // the book (sync/bookHold.ts).
  // Assumed: the Take is the menu's Accept
  // calling the player's PickUpObject (CommonLibSSE-NG include/RE/A/Actor.h:
  // 402, slot 0CC) straight from BookMenu::ProcessMessage, with no
  // ActivateRef and no script event (a static read),
  // the reference leaving the world and the base landing
  // in the player's inventory before the menu's close event; the menu's take
  // is on E ("E Steal" on an owned book, where Enter
  // raised no user event)
  private bookOpenAt(refr: ObjectReference, remoteId: number, base: Form): BookOpen {
    const player = Game.getPlayer();
    const cell = refr.getParentCell();
    return {
      remoteId,
      localId: refr.getFormID(),
      baseId: base.getFormID(),
      cellId: cell ? cell.getFormID() : 0,
      heldBefore: player ? player.getItemCount(base) : 0,
      menuOpened: false,
      deadline: 0,
    };
  }

  private awaitBookMenu(book: BookOpen): void {
    const last = this.bookOpen;
    if (last !== undefined) {
      this.endBookOpen(last);
      logLab("verb:books", `E_BOOK_OPEN_SUPERSEDED: book ${last.remoteId.toString(16)} (base ${last.baseId.toString(16)}): the server's open of book ${book.remoteId.toString(16)} came before its Book Menu closed; nothing sent for ${last.remoteId.toString(16)} (the activation the new open answers made the server forget it)`);
    }
    this.bookOpen = book;
    holdBook(book.localId, book.baseId, Infinity, "while its Book Menu decides");
    book.deadline = this.controller.lookupListener(TimersService).setTimeout(() => this.onBookMenuDeadline(book), RemoteServer.bookMenuDeadlineMs);
    logLab("verb:books", `book ${book.remoteId.toString(16)} (base ${book.baseId.toString(16)}): the server's open run here; waiting for the Book Menu (held ${book.heldBefore})`);
  }

  private onBookMenuOpen(e: MenuOpenEvent): void {
    const book = this.bookOpen;
    if (e.name !== Menu.Book || book === undefined || book.menuOpened) {
      return;
    }
    book.menuOpened = true;
    logLab("verb:books", `book ${book.remoteId.toString(16)}: the Book Menu is open`);
  }

  private onBookMenuDeadline(book: BookOpen): void {
    book.deadline = 0;
    if (this.bookOpen !== book || book.menuOpened) {
      return;
    }
    // RE::BookMenu::MENU_NAME (CommonLibSSE-NG include/RE/B/BookMenu.h:36)
    if (Ui.isMenuOpen(Menu.Book)) {
      book.menuOpened = true;
      logLab("verb:books", `book ${book.remoteId.toString(16)}: the Book Menu is open with no menuOpen event within ${RemoteServer.bookMenuDeadlineMs} ms; its close decides`);
      return;
    }
    this.endBookOpen(book);
    this.sendBookActivation(book, true);
    logLab("verb:books", `E_BOOK_MENU_NONE: book ${book.remoteId.toString(16)} (base ${book.baseId.toString(16)}): no Book Menu within ${RemoteServer.bookMenuDeadlineMs} ms of the open; closing activation sent`);
  }

  private onBookMenuClose(e: MenuCloseEvent): void {
    if (e.name !== Menu.Book) {
      return;
    }
    const book = this.bookOpen;
    if (book === undefined) {
      // ADR-073 decision 7: a Book Menu no server open is pending for (a
      // book read from the inventory, a menu the engine opened by itself,
      // one that showed after E_BOOK_MENU_NONE sent its closing activation)
      // sends nothing; said once a session, since every inventory read
      // closes here
      if (!this.bookMenuCloseUnownedLogged) {
        this.bookMenuCloseUnownedLogged = true;
        logLab("verb:books", "the Book Menu closed with no server open pending here (an inventory read, or a menu after E_BOOK_MENU_NONE); nothing sent (said once a session)");
      }
      return;
    }
    this.endBookOpen(book);
    const refr = ObjectReference.from(Game.getFormEx(book.localId));
    const deleted = refr === null || refr.isDeleted();
    const disabled = refr !== null && refr.isDisabled();
    const cell = refr === null ? null : refr.getParentCell();
    const cellId = cell ? cell.getFormID() : 0;
    const gone = deleted || disabled || cellId !== book.cellId;
    const base = Game.getFormEx(book.baseId);
    const player = Game.getPlayer();
    const heldNow = player && base ? player.getItemCount(base) : 0;
    const gained = heldNow > book.heldBefore;
    const id = book.remoteId.toString(16);
    const facts = `(reference ${refr === null ? "not found" : "found"}, deleted ${deleted}, disabled ${disabled}, cell ${book.cellId.toString(16)} to ${cellId.toString(16)}; base ${book.baseId.toString(16)} held ${book.heldBefore} to ${heldNow}; menu seen open ${book.menuOpened})`;
    if (gone && gained) {
      this.sendBookActivation(book, false);
      // the Take's echo, as an own AddItem's (ScriptCallService's
      // ownItemHoldMs): the server's SetInventory and harvested word come
      // back within it, a refused Take's record landing at its lapse
      holdBook(book.localId, book.baseId, Date.now() + RemoteServer.bookEchoMs, "until the server's record of its Take comes back");
      logLab("verb:books", `book ${id}: taken in the Book Menu ${facts}; its Take sent as an Activate`);
      return;
    }
    this.sendBookActivation(book, true);
    if (gone) {
      logLab("verb:books", `E_BOOK_TAKE_UNHELD: book ${id}: the reference left the world at the Book Menu's close with no more of its base held ${facts}; closing activation sent, no Take`);
    } else if (gained) {
      logLab("verb:books", `E_BOOK_TAKE_PLACED: book ${id}: more of its base held at the Book Menu's close with the reference still placed ${facts}; closing activation sent, no Take`);
    } else {
      logLab("verb:books", `book ${id}: the Book Menu closed with nothing taken ${facts}; closing activation sent`);
    }
  }

  // the open's end, whichever decides it: its deadline stopped, its holds
  // released (a Take's echo hold follows), the book forgotten
  private endBookOpen(book: BookOpen): void {
    if (book.deadline !== 0) {
      // never undefined: TimersService.clearTimeout(undefined) clears every timer
      this.controller.lookupListener(TimersService).clearTimeout(book.deadline);
      book.deadline = 0;
    }
    releaseBook(book.localId);
    if (this.bookOpen === book) {
      this.bookOpen = undefined;
    }
  }

  private sendBookActivation(book: BookOpen, isSecondActivation: boolean): void {
    const message: ActivateMessage = {
      t: messages.MsgType.Activate,
      data: { caster: 0x14, target: book.remoteId, isSecondActivation },
    };
    this.controller.emitter.emit("sendMessage", { message, reliability: "reliable" });
  }

  private bookOpen: BookOpen | undefined;
  // onBookMenuClose's line for a close with no open pending, once a session
  private bookMenuCloseUnownedLogged = false;
  // the Book Menu showed 183 ms after the activate in 040825 (its trace's
  // rows 9 to 15); a menu not open by this is the engine's refusal
  private static readonly bookMenuDeadlineMs = 5000;
  private static readonly bookEchoMs = 10_000;

  // a released body's open, step by step on the timers service (the
  // handler's awaits after the AI switch never resumed in four lab runs):
  // the AI on now; 150 ms later the activate, its return logged; then a poll
  // every 100 ms: at the open the AI goes off (the game pauses in the menu,
  // so nothing walks) and the poll waits for the close to send the closing
  // activation; with no open within 3 s the AI goes off and the closing
  // activation releases the occupant as the give-up does. Every callback
  // runs inside the game's update.
  private openBodyOnTimers(localId: number, remoteTarget: number, body: Actor): void {
    const timers = this.controller.lookupListener(TimersService);
    const tag = `body ${localId.toString(16)}`;
    const refOf = () => ObjectReference.from(Game.getFormEx(localId));
    const actorOf = () => Actor.from(Game.getFormEx(localId));
    let aiOn = false;
    const aiOff = (why: string) => {
      if (!aiOn) {
        return;
      }
      aiOn = false;
      const ac = actorOf();
      const wasOn = ac ? ac.isAIEnabled() : undefined;
      if (ac) {
        ac.enableAI(false);
      }
      logTrace(this, `${tag}: AI off again, ${why}; it read ${wasOn} before the off`);
    };
    const sendClosing = (why: string) => {
      const message: ActivateMessage = {
        t: messages.MsgType.Activate,
        data: { caster: 0x14, target: remoteTarget, isSecondActivation: true },
      };
      this.controller.emitter.emit("sendMessage", { message, reliability: "reliable" });
      logTrace(this, `${tag}: closing activation sent, ${why}`);
    };
    body.enableAI(true);
    aiOn = true;
    logTrace(this, `${tag}: AI on for the server's open; reads ${body.isAIEnabled()} at the switch`);
    // one activate 150 ms after the switch can return false with the AI reading
    // true, while an actor whose
    // AI was on for five seconds or more takes it. So the activate
    // is retried every kRetryMs until the engine takes it or
    // kActivateDeadlineMs pass, each return logged with the body's state: the
    // beat the engine needs is the measurement, and the first true is the
    // open (assumed: the dead actor's process wants more than a frame
    // after EnableAI before it takes an activation; a run of refusals to the
    // deadline falsifies it and sends the read to Actor::ActivateRef).
    const kBeatMs = 150;
    const kRetryMs = 200;
    const kActivateDeadlineMs = 5000;
    const kPollMs = 100;
    const kOpenDeadlineMs = 3000;
    const switchedAt = Date.now();
    let attempts = 0;
    const pollOpen = (deadline: number) => {
      if (Ui.isMenuOpen("ContainerMenu")) {
        logTrace(this, `${tag}: the ContainerMenu is open`);
        aiOff("the menu is open");
        const pollClose = () => {
          if (Ui.isMenuOpen("ContainerMenu")) {
            timers.setTimeout(pollClose, kPollMs);
            return;
          }
          sendClosing("the menu closed");
        };
        timers.setTimeout(pollClose, kPollMs);
        return;
      }
      if (Date.now() > deadline) {
        aiOff(`no menu within ${kOpenDeadlineMs} ms`);
        sendClosing("gave up waiting for the menu; releasing the occupant");
        return;
      }
      timers.setTimeout(() => pollOpen(deadline), kPollMs);
    };
    const tryActivate = () => {
      const ac = actorOf();
      const again = refOf();
      const elapsed = Date.now() - switchedAt;
      if (!again || !ac) {
        aiOff("the reference is gone");
        return;
      }
      attempts += 1;
      const ok = again.activate(Game.getPlayer(), true);
      const opened = ok || Ui.isMenuOpen("ContainerMenu");
      logTrace(this, `${tag}: activate returned ${ok} at +${elapsed} ms (attempt ${attempts}; AI ${ac.isAIEnabled()}, dead ${ac.isDead()}, 3D ${ac.is3DLoaded()}, blocked ${again.isActivationBlocked()}, health ${ac.getActorValue("Health").toFixed(0)}${opened && !ok ? ", the menu open regardless" : ""})`);
      if (opened) {
        timers.setTimeout(() => pollOpen(Date.now() + kOpenDeadlineMs), kPollMs);
        return;
      }
      if (elapsed + kRetryMs <= kActivateDeadlineMs) {
        timers.setTimeout(tryActivate, kRetryMs);
        return;
      }
      aiOff(`the activate refused ${attempts} times over ${elapsed} ms`);
      sendClosing("the engine refused the open; releasing the occupant");
    };
    timers.setTimeout(tryActivate, kBeatMs);
  }

  private onTeleportMessage(event: ConnectionMessage<TeleportMessage> | ConnectionMessage<TeleportMessage2>): void {
    const msg = event.message;
    // the idx and the view's local form
    // id are read NOW, in pure JavaScript (no native call: Skyrim Platform
    // refuses natives in a message handler's context, and the lookup that
    // called them here broke every teleport), because a hosted actor's
    // Teleport to a viewer
    // arrives in the same tick as the DestroyActor that frees its idx and
    // view, and a lookup deferred to the update found nothing (013234).
    // Every native, the form lookup and the move, waits for the update.
    const resolvedId = ("idx" in msg && typeof msg.idx === "number") ? this.getIdManager().getId(msg.idx) : this.getMyActorIndex();
    const resolvedRefrId = resolvedId === this.getMyActorIndex() ? 0 : getLocalRefrIdOfIndex(resolvedId);
    once('update', () => {
      const id = resolvedId;
      const refr = id === this.getMyActorIndex() ? Game.getPlayer() : (resolvedRefrId > 0 ? ObjectReference.from(Game.getFormEx(resolvedRefrId)) : null);
      logTrace(this,
        `Teleporting id`, id, `refrId`, refr?.getFormID().toString(16), `...`,
        msg.pos,
        'cell/world is',
        msg.worldOrCell.toString(16),
      );
      const ragdollService = this.controller.lookupListener(RagdollService);

      const refrId = refr?.getFormID();

      const removeRagdollCallback = () => {
        TESModPlatform.moveRefrToPosition(
          ObjectReference.from(Game.getFormEx(refrId || 0)),
          Cell.from(Game.getFormEx(msg.worldOrCell)),
          WorldSpace.from(Game.getFormEx(msg.worldOrCell)),
          msg.pos[0],
          msg.pos[1],
          msg.pos[2],
          degreesToRadians(msg.rot[0]),
          degreesToRadians(msg.rot[1]),
          degreesToRadians(msg.rot[2]),
        );
        // the move above took the actor's ragdoll out of the world, and a live
        // actor's engine builds its controller again at the move, but a corpse's
        // only collision is its ragdoll, which nothing put back: a watcher's copy
        // of a body placed at its record took no aimed projectile (the non-host's
        // Reanimate Corpse passed through it, no hit, no claim) and no hit at all.
        // So a dead actor's ragdoll goes back into the world once it stands at the
        // record (assumed for the non-host's raise)
        // (RagdollService.restoreCorpseRagdoll, the one rule the record's lay
        // shares)
        if (refrId) {
          ragdollService.restoreCorpseRagdoll(refrId, "placed at its record");
        }
      };
      const actor = Actor.from(refr);
      if (actor /*&& actor.getFormID() === 0x14*/) {
        ragdollService.safeRemoveRagdollFromWorld(actor, removeRagdollCallback);
      } else {
        removeRagdollCallback();
      }
    });
  }

  private onCreateActorMessage(event: ConnectionMessage<CreateActorMessage>): void {
    const msg = event.message;
    if (this.skipFormViewCreation(msg)) {
      const refrId = msg.refrId!;
      // a merchant's container's recorded restock day, for the platform's
      // next barter fill (sync/barter.ts)
      if (msg.props?.vendorResetDay !== undefined) {
        layRecordedDay(sp, refrId, msg.props.vendorResetDay);
      }
      this.onceLoad(refrId, (refr: ObjectReference) => {
        if (refr) {
          ObjectReferenceEx.dealWithRef(refr, refr.getBaseObject() as Form, msg.props?.lock);
          if (msg.props) {
            if (msg.props.inventory) {
              // a game-file container's
              // record comes with its CreateActor now (the server's
              // VisitProperties), as many as the cell has recorded containers
              // at once; one lands per tick through the queue
              ContainerApplyQueue.enqueue(refr.getFormID(), msg.props.inventory);
            }
            ModelApplyUtils.applyModelIsOpen(refr, !!msg.props['isOpen']);
            ModelApplyUtils.applyModelIsHarvested(
              refr,
              !!msg.props['isHarvested'],
              !!msg.props.isDisabled,
            );

            ModelApplyUtils.applyModelNodeScale(refr, msg.props.setNodeScale);

            ModelApplyUtils.applyModelNodeTextureSet(refr, msg.props.setNodeTextureSet);

            // ADR-068 amendment B (rung 4): no
            // disabled apply here. This one read `disabled` where the server
            // sends isDisabled, so it enabled every game-file reference the
            // engine held disabled at each create word, a host's scripted
            // Disable undone on every seat; the reference's engine state is
            // the server's DestructionStage word, applied by RefStateService

            // TODO: move to a separate module
            const animation = msg.props.lastAnimation;
            if (typeof animation === "string") {
              const refrid = refr.getFormID();

              (async () => {
                // the record's replay is a guest's view of a scripted object; a seat
                // that hosts the cell never replays it, since its script owns the
                // graph and a replayed event moves the graph off the script's state
                // (objectAnimationService.playRelayed).
                // The first attempt waits one interval: the host grant follows this
                // seat's CellLoaded report by one round trip, and the engine's graph
                // is rarely there at onceLoad anyway (a trigger refused by a graph not
                // yet loaded, or on
                // another side). A grant slower than the interval still lets a host
                // replay once: the limit until the server sends the record to
                // non-host loaders alone.
                // ADR-068, traps follow the interaction: a trap family
                // reference (a plate, a swinging wall, a blade) is never
                // replayed: every seat fires the family itself, so its record's
                // last event is no state to catch up on (a record kept from
                // before that rule; the seam records none of its calls now), and a
                // replay would swing the wall at a late joiner for nothing.
                // Read after the wait, on the form taken again, when its
                // scripts are bound
                const host = this.controller.lookupListener(HostService);
                for (let i = 0; i < 5; i++) {
                  await Utility.wait(2);
                  const again = ObjectReference.from(Game.getFormEx(refrid));
                  if (!again) {
                    continue;
                  }
                  if (ObjectReferenceEx.isTrapFamily(refrid)) {
                    logTrace(this, `object animation ${refrid.toString(16)} ${animation} not replayed: a trap reference, every seat fires the trap family itself`);
                    break;
                  }
                  const cell = again.getParentCell();
                  if (cell && host.hostsCell(cell.getFormID())) {
                    logTrace(this, `object animation ${refrid.toString(16)} ${animation} not replayed: hosted here`);
                    break;
                  }
                  // ADR-068 amendment A (rung 3): a reference
                  // whose script record carries a view takes that view
                  // (ScriptStateService) and not this replay; a record still being
                  // applied is waited for, one with no view or given up leaves the
                  // replay as it was
                  const view = this.controller.lookupListener(ScriptStateService).viewOf(refrid);
                  if (view === "applied") {
                    logTrace(this, `object animation ${refrid.toString(16)} ${animation} not replayed: its script record carries the view`);
                    break;
                  }
                  if (view === "pending") {
                    continue;
                  }
                  // a guest's replay carries the jump to the trigger's side (the record's
                  // side is then this seat's); the host never gets here
                  if (this.controller.lookupListener(ObjectAnimationService).playRelayed(again, animation, "the record")) {
                    break;
                  }
                }
              })();
            }


            let displayName = msg.props.displayName;

            // keep in sync with spSnippetService.ts
            if (typeof displayName === "string") {

              const replaceValue = refr.getBaseObject()?.getName();

              if (replaceValue !== undefined) {
                displayName = displayName.replace(/%original_name%/g, replaceValue);
              } else {
                logError(this, "Couldn't get a replaceValue for SetDisplayName, refr.getFormID() was", refr.getFormID().toString(16));
              }

              refr.setDisplayName(displayName, true);
              logTrace(this, `calling setDisplayName`, displayName, `for`, refr.getFormID().toString(16));
            }
          }
        } else {
          logError(this, 'Failed to apply model to', refrId.toString(16));
        }
      });
      return;
    }

    logTrace(this, "Create actor");

    const i = this.getIdManager().allocateIdFor(msg.idx);
    if (this.worldModel.forms.length <= i) {
      this.worldModel.forms.length = i + 1;
    }

    let movement: Movement | undefined = undefined;
    // an actor: a 0xff copy or figure, or an actor from the game files
    // (its own id, baseRecordType NPC_)
    if (msg.refrId !== undefined && (msg.refrId >= 0xff000000 || msg.baseRecordType === 'NPC_')) {
      movement = {
        pos: msg.transform.pos,
        rot: msg.transform.rot,
        worldOrCell: msg.transform.worldOrCell,
        runMode: 'Standing',
        direction: 0,
        isInJumpState: false,
        isSneaking: false,
        isBlocking: false,
        isWeapDrawn: false,
        isDead: false,
        healthPercentage: 1.0,
        speed: 0,
      };
    }

    const form: FormModel = {
      idx: msg.idx,
      movement,
      numMovementChanges: 0,
      numAppearanceChanges: 0,
      baseId: msg.baseId,
      refrId: msg.refrId,
      isMyClone: msg.isMe,
    };
    this.worldModel.forms[i] = form;
    if (msg.refrId !== undefined && msg.refrId < 0xff000000) {
      this.serverIdxByRefrId.set(msg.refrId, msg.idx);
    }

    if (msg.appearance) {
      form.appearance = msg.appearance;
    }

    if (msg.equipment) {
      form.equipment = msg.equipment;
    }

    if (msg.isDead) {
      form.isDead = msg.isDead;
    }

    if (msg.animation) {
      form.animation = msg.animation;
    }

    if (msg.props) {
      for (const propName in msg.props) {
        (form as Record<string, unknown>)[propName] = msg.props[propName as keyof CreateActorMessageAdditionalProps];
      }
    }

    msg.customPropsJsonDumps.forEach(element => {
      let parsed: unknown;
      try {
        parsed = JSON.parse(element.propValueJsonDump);
      } catch (e) {
        if (e instanceof SyntaxError) {
          logError(this, "createActor", msg.refrId?.toString(16), "failed to parse custom prop", element.propName, element.propValueJsonDump, e.message);
        } else {
          throw e;
        }
      }
      (form as Record<string, unknown>)[element.propName] = parsed;
    });

    // ADR-068 rung 5: a figure under a race overlay (its
    // props' overlay) wears the overlay's race
    if (!msg.isMe && form.overlay !== undefined) {
      form.appearance = withOverlayRace(form.appearance, form.overlay);
    }

    // the create's movement said sheathed whatever the
    // actor held (the hard-coded false above, upstream's), so a figure or
    // puppet came into view sheathed until its first relayed sample. The
    // server's recorded drawn flag rides the create as the property
    // "isWeapDrawn" (a JSON bool, beside "lastAction"); a create without it
    // keeps false
    const createDrawn = (form as Record<string, unknown>)["isWeapDrawn"];
    if (form.movement && typeof createDrawn === "boolean") {
      form.movement.isWeapDrawn = createDrawn;
    }

    // a seat that joins while a hosted NPC works
    // sees the work: a hosted NPC's last
    // action rides its CreateActor as the custom property "lastAction", and
    // the puppet replays it once as the view's first action, the way a
    // relayed one is replayed.
    // A carried sheathe on an actor
    // whose first sample says drawn is dropped, never replayed, since it
    // would sheathe a draugr fighting with its weapon out
    const last = (form as Record<string, unknown>)["lastAction"];
    const sheatheOnDrawn = RemoteServer.isLastAction(last) && form.movement?.isWeapDrawn === true &&
      last.eventName.toLowerCase() === "unequip";
    if (sheatheOnDrawn && !msg.isMe && msg.props?.isHostedByOther) {
      logLab("verb:npc-stream", `${(msg.refrId ?? 0).toString(16)}: the create's carried Unequip dropped, its first sample says drawn`);
    } else if (!msg.isMe && msg.props?.isHostedByOther && RemoteServer.isLastAction(last)) {
      const carried: UpdateActionMessage = {
        t: MsgType.UpdateAction,
        idx: msg.idx,
        action: last.action,
        idle: last.idle,
        eventName: last.eventName,
        type: last.type,
        actorAnimationVariables: last.actorAnimationVariables,
      };
      carriedActions.add(carried);
      form.actionQueue = [carried];
    }

    if (msg.isMe) {
      this.worldModel.playerCharacterFormIdx = i;
      this.worldModel.playerCharacterRefrId = msg.refrId || 0;
      // the player's own node scales and texture sets, re-applied at every 3D
      // load by nodeOverridesService
      this.myNodeOverrides = {
        setNodeScale: msg.props?.setNodeScale,
        setNodeTextureSet: msg.props?.setNodeTextureSet,
      };
    }

    // TODO: move to a separate module

    // a promotion inside the create word (this seat simulates the actor from
    // its first sight of it: a late joiner hosting, a grant at a login): the
    // same hold as a flip's, until the engine's copy stands at the record
    // isHostedByOther === false: the server sets the field for actors alone,
    // so an absent field (a prop, a door) is no promotion (review item 5)
    if (msg.props && msg.props.isHostedByOther === false && !msg.isMe && movement !== undefined && msg.refrId !== undefined &&
        (msg.baseRecordType === 'NPC_' || (msg.refrId >= 0xff000000 && msg.baseId !== undefined && msg.baseId !== 0x7))) {
      this.controller.lookupListener(HostService).holdUntilPlaced(msg.refrId, movement, msg.isDead === true);
    }

    // the race menu the record keeps open
    // opens on the recorded look for a recorded character (a CreateActor
    // with an appearance): RaceMenuService opens it once its passes have put
    // the server's look on the player (openRaceMenuAfterOwnLook); opened
    // here at once, before them, it showed the race's defaults, and its
    // close would have recorded them over the record. A new character's (no
    // appearance) opens here at once, on the race's defaults, as before.
    // Every own CreateActor sets or drops the wait
    if (msg.isMe) {
      const menuOpen = !!(msg.props && msg.props.isRaceMenuOpen);
      const open = () => this.onSetRaceMenuOpenMessage({ message: { t: MsgType.SetRaceMenuOpen, open: true } });
      this.controller.lookupListener(RaceMenuService).openRaceMenuAfterOwnLook(menuOpen && msg.appearance ? open : null);
      if (menuOpen && !msg.appearance) {
        open();
      }
    }

    const numSetInventory = this.numSetInventory;

    const applyPcInv = () => {
      if (msg.equipment) {
        applyEquipment(Game.getPlayer()!, msg.equipment)
        // the loop's next apply lands the plain rows this wipe
        // removed, and its hands pass takes this equipment (loginHands)
        loginHands = { eq: msg.equipment, until: Date.now() + loginHandsMs };
      }

      if (numSetInventory !== this.numSetInventory) {
        logTrace(this, 'Skipping inventory apply due to newer setInventory message');
        return;
      }

      if (msg.props && msg.props.inventory) {
        this.onSetInventoryMessage({
          message: {
            t: MsgType.SetInventory,
            inventory: msg.props.inventory
          }
        });
      }
    };

    // the spells the server added to the player since the last CreateActor
    // become the sync's own (sync/spell.ts), and this login's, which its
    // passes below never remove, start empty
    if (msg.isMe) {
      resetSpellsAddedSinceLogin();
    }

    if (msg.isMe && msg.props && msg.props.learnedSpells) {
      const learnedSpells = msg.props.learnedSpells;

      // the server's list applied
      // as a diff (sync/spell.ts), with a second pass a second later for
      // whatever did not stick; the wipe and re-add it replaces lost every
      // listed spell on a reconnect with the game process up
      once('update', () => {
        Utility.wait(1).then(() => {
          const player = Game.getPlayer();

          if (player) {
            const first = syncSpells(player, learnedSpells);
            logTrace(this,
              `player learnedSpells:`, JSON.stringify(learnedSpells), 'first pass', JSON.stringify(first),
            );
            Utility.wait(1).then(() => {
              const again = Game.getPlayer();
              if (again) {
                // add-only, its list a second old
                const second = syncSpells(again, learnedSpells, true);
                if (second.added > 0 || second.missing.length > 0) {
                  logTrace(this, `player learnedSpells: second pass`, JSON.stringify(second));
                }
              }
            });
          }
        });
      });
    }

    if (msg.isMe) {
      if (msg.props?.isDead) {
        once("update", () => {
          this.controller.emitter.emit("applyDeathStateEvent", {
            actor: Game.getPlayer()!,
            isDead: true
          });
        });
      }
    }

    if (msg.isMe) {
      const spawnTask = { running: false };
      once('update', () => {
        // Use MoveRefrToPosition to spawn if possible (not in main menu)
        // In case of connection lost this is essential
        if (!spawnTask.running) {
          spawnTask.running = true;
          logTrace(this, 'Using moveRefrToPosition to spawn player');
          (async () => {
            while (true) {
              logTrace(this, 'Spawning...');
              TESModPlatform.moveRefrToPosition(
                Game.getPlayer(),
                Cell.from(Game.getFormEx(msg.transform.worldOrCell)),
                WorldSpace.from(Game.getFormEx(msg.transform.worldOrCell)),
                msg.transform.pos[0],
                msg.transform.pos[1],
                msg.transform.pos[2],
                degreesToRadians(msg.transform.rot[0]),
                degreesToRadians(msg.transform.rot[1]),
                degreesToRadians(msg.transform.rot[2]),
              );
              await Utility.wait(1);
              const pl = Game.getPlayer();
              if (!pl) {
                break;
              }
              const pos = [
                pl.getPositionX(),
                pl.getPositionY(),
                pl.getPositionZ(),
              ];
              const sqr = (x: number) => x * x;
              const distance = Math.sqrt(
                sqr(pos[0] - msg.transform.pos[0]) +
                sqr(pos[1] - msg.transform.pos[1]),
              );
              if (distance < 256) {
                this.controller.emitter.emit("ownSpawnSettled", { how: "moved" });
                break;
              }
            }
          })();
          // Unfortunatelly it requires two calls to work
          Utility.wait(1).then(applyPcInv);
          Utility.wait(1.3).then(applyPcInv);
          // Note: appearance part was copy-pasted
          if (msg.appearance) {
            applyAppearanceToPlayer(msg.appearance);
            this.controller.lookupListener(RaceMenuService).ownAppearanceApplied();
          }
        }

        if (msg.props) {
          const baseActorValues = new Map<string, unknown>([
            ['healRate', msg.props.healRate],
            ['healRateMult', msg.props.healRateMult],
            ['health', msg.props.health],
            ['magickaRate', msg.props.magickaRate],
            ['magickaRateMult', msg.props.magickaRateMult],
            ['magicka', msg.props.magicka],
            ['staminaRate', msg.props.staminaRate],
            ['staminaRateMult', msg.props.staminaRateMult],
            ['stamina', msg.props.stamina],
            ['healthPercentage', msg.props.healthPercentage],
            ['staminaPercentage', msg.props.staminaPercentage],
            ['magickaPercentage', msg.props.magickaPercentage],
          ]);

          const player = Game.getPlayer();
          if (player) {
            baseActorValues.forEach((value, key) => {
              if (typeof value === 'number') {
                if (key.includes('Percentage')) {
                  const subKey = key.replace('Percentage', '');
                  const subValue = baseActorValues.get(subKey);
                  if (typeof subValue === 'number') {
                    setActorValuePercentage(player, subKey, value);
                  }
                } else {
                  player.setActorValue(key, value);
                }
              }
            });
          }
        }
      });
      once('tick', () => {
        once('tick', () => {
          if (!spawnTask.running) {
            spawnTask.running = true;

            let loadOrder = new Array<string>();
            for (let i = 0; i < this.sp.Game.getModCount(); ++i) {
              loadOrder.push(this.sp.Game.getModName(i));
            }

            logTrace(this, `loading game in world/cell`, msg.transform.worldOrCell.toString(16));
            const loadGameService = this.controller.lookupListener(LoadGameService);
            loadGameService.loadGame(
              msg.transform.pos,
              msg.transform.rot,
              msg.transform.worldOrCell,
              msg.appearance
                ? {
                  name: msg.appearance.name,
                  raceId: msg.appearance.raceId,

                  // TODO: In types, isFemale is under face, but in the reality SP expects it here. Fix required.
                  // @ts-expect-error
                  isFemale: msg.appearance.isFemale,

                  face: {
                    hairColor: msg.appearance.hairColor,
                    bodySkinColor: msg.appearance.skinColor,
                    headTextureSetId: msg.appearance.headTextureSetId,
                    headPartIds: msg.appearance.headpartIds,
                    presets: msg.appearance.presets
                  },
                }
                : undefined,
              loadOrder,
              this.controller.lookupListener(TimeService).getLoginTime()
            );
            once('update', () => {
              this.controller.emitter.emit("ownSpawnSettled", { how: "loaded" });
              applyPcInv();
              Utility.wait(0.3).then(applyPcInv);
              // Note: appearance part was copy-pasted
              if (msg.appearance) {
                applyAppearanceToPlayer(msg.appearance);
                this.controller.lookupListener(RaceMenuService).ownAppearanceApplied();
              }
            });
          }
        });
      });
    }
  }

  private onDestroyActorMessage(event: ConnectionMessage<DestroyActorMessage>): void {
    const msg = event.message;

    const i = this.getIdManager().getId(msg.idx);
    const pendingRefrId = this.worldModel.forms[i]?.refrId;
    if (pendingRefrId !== undefined) {
      this.pendingLoads.delete(pendingRefrId);
    }
    this.worldModel.forms[i] = undefined;
    getViewFromStorage()?.syncFormArray(this.worldModel);

    // Shrink to fit
    while (1) {
      const length = this.worldModel.forms.length;
      if (!length) {
        break;
      }
      if (this.worldModel.forms[length - 1]) {
        break;
      }
      this.worldModel.forms.length = length - 1;
    }

    if (this.worldModel.playerCharacterFormIdx === i) {
      this.worldModel.playerCharacterFormIdx = -1;
      this.worldModel.playerCharacterRefrId = 0;

      // TODO: move to a separate module
      once('update', () => Game.quitToMainMenu());
    }

    this.getIdManager().freeIdFor(msg.idx);
  }

  private onUpdateMovementMessage(event: ConnectionMessage<UpdateMovementMessage>): void {
    const msg = event.message;

    const i = this.getIdManager().getId(msg.idx);

    const form = this.worldModel.forms[i];

    if (form === undefined) {
      logError(this, `onUpdateMovementMessage - Form with idx`, msg.idx, `not found`);
      return;
    }

    form.movement = msg.data;
    // the teleport snap: the server
    // vouched for this report as a jump, so the view places the figure
    const placedUntil = this.placedIdx.get(msg.idx);
    if (placedUntil !== undefined) {
      this.placedIdx.delete(msg.idx);
      if (Date.now() <= placedUntil) {
        form.movement.placed = true;
      }
    }
    if (!form.numMovementChanges) {
      form.numMovementChanges = 0;
    }
    form.numMovementChanges++;
  }

  // the server's word that the next report of this actor is a jump; kept a
  // second, long past the report that follows it on the same connection
  private readonly placedIdx = new Map<number, number>();
  // a game-file container's newest record from the server, until its apply
  private readonly pendingContainerInventory = new LatestPerKey<Inventory>();
  private onActorJumpMessage(event: ConnectionMessage<ActorJumpMessage>): void {
    this.placedIdx.set(event.message.idx, Date.now() + 1000);
  }

  private onUpdateAnimationMessage(event: ConnectionMessage<UpdateAnimationMessage>): void {
    const msg = event.message;

    const i = this.getIdManager().getId(msg.idx);

    const form = this.worldModel.forms[i];

    if (form === undefined) {
      logError(this, `onUpdateAnimationMessage - Form with idx`, msg.idx, `not found`);
      return;
    }

    form.animation = msg.data;
    // kept in order for the view, which
    // plays every one (the caster's own graph takes a concentration cast's
    // start and release in one frame); at most the sender's own burst
    const queue = form.animationQueue || (form.animationQueue = []);
    queue.push(msg.data);
    if (queue.length > maxQueuedAnimations) {
      queue.shift();
    }
  }

  private onUpdateAppearanceMessage(event: ConnectionMessage<UpdateAppearanceMessage>): void {
    const msg = event.message;

    const i = this.getIdManager().getId(msg.idx);

    const form = this.worldModel.forms[i];

    if (form === undefined) {
      logError(this, `onUpdateAppearanceMessage - Form with idx`, msg.idx, `not found`);
      return;
    }

    // ADR-068 rung 5: the race overlay that holds with this
    // look, absent for none (FormView puts it on the figure, or takes it
    // off), and the race it wears (withOverlayRace), for another player's
    // figure alone: this seat's own model keeps
    // its look as sent, as its own apply below takes it
    const isMe = i === this.getMyActorIndex();
    form.overlay = isMe ? undefined : msg.overlay;
    form.appearance = isMe ? msg.data || undefined : withOverlayRace(msg.data || undefined, msg.overlay);
    if (!form.numAppearanceChanges) {
      form.numAppearanceChanges = 0;
    }
    form.numAppearanceChanges++;

    const newAppearance = msg.data;

    if (i === this.getMyActorIndex() && newAppearance) {
      this.controller.once("update", () => {
        applyAppearanceToPlayer(newAppearance);
        this.controller.lookupListener(RaceMenuService).ownAppearanceApplied();
        logTrace(this, "Applied appearance to the player");
      });
    }
  }

  private onUpdateEquipmentMessage(event: ConnectionMessage<UpdateEquipmentMessage>): void {
    const msg = event.message;

    const i = this.getIdManager().getId(msg.idx);

    const form = this.worldModel.forms[i];

    if (form === undefined) {
      logError(this, `onUpdateEquipmentMessage - Form with idx`, msg.idx, `not found`);
      return;
    }

    form.equipment = msg.data;
  }

  private onUpdatePropertyMessage(event: ConnectionMessage<UpdatePropertyMessage>): void {
    // a server-made NPC's copy: a base that is not a player's, not this seat's own clone
    const npcCopyOf = (f: FormModel) => !!f.baseId && f.baseId !== 0x7 && f.isMyClone !== true;
    const msg = event.message;
    const msgData = this.extractUpdatePropertyMessageData(msg);

    if (this.skipFormViewCreation(msg)) {
      const refrId = msg.refrId;
      // a burst of one container's records within a tick lands as its newest,
      // in one apply (sync/latestPerKey.ts: each apply reads the container
      // before the one before it has landed)
      if (msg.propName === 'inventory') {
        // a record queued at the cell's load is older: this one supersedes it
        ContainerApplyQueue.supersede(refrId);
      }
      if (msg.propName === 'inventory' && !this.pendingContainerInventory.put(refrId, msgData as Inventory)) {
        return;
      }
      // a merchant's container's recorded restock day: the platform's alone,
      // nothing of the reference to apply
      if (msg.propName === 'vendorResetDay') {
        layRecordedDay(sp, refrId, msgData);
        return;
      }
      once('update', () => {
        const pendingInventory = msg.propName === 'inventory' ? this.pendingContainerInventory.take(refrId) : undefined;
        const refr = ObjectReference.from(Game.getFormEx(refrId));
        if (!refr) {
          logError(this, 'UpdateProperty: refr not found');
          return;
        }
        if (msg.propName === 'inventory') {
          ModelApplyUtils.applyModelInventory(refr, pendingInventory ?? (msgData as Inventory));
          // this is the path a shared
          // chest's re-sent inventory takes while this seat's ContainerMenu is
          // open on it (one seat's addItemEx landing within 0.4 s of another's puts and
          // take); the engine does not redraw the menu from the apply,
          // so the platform's refreshContainerMenu is asked (it checks the menu's
          // own target; absent on an older dist)
          if (Ui.isMenuOpen('ContainerMenu')) {
            const api = sp as unknown as Record<string, unknown>;
            const refresh = api['refreshContainerMenu'];
            // the setting chestRedraw: unset, the engine's in-place redraw (the
            // apply lands under the paused menu and the platform posts the
            // engine's inventory-update message);
            // "reopen", the flicker fallback below
            const s = settings['skymp5-client'] as Record<string, unknown> | undefined;
            const pick = s ? String(s['chestRedraw'] ?? 'inplace') : 'inplace';
            if (pick === 'reopen') {
              // the fallback (the list's
              // re-read showed nothing and took the store button): the engine
              // draws a ContainerMenu whole at its open, so the menu is closed
              // (the engine's kHide through the platform's CloseMenu, as the
              // lab does) and the chest is activated again through the
              // server's own flow: the closing activation leaves, the new one
              // brings the inventory and the OpenContainer back. A flicker per
              // change, TES3MP's live view at that cost
              callNative('TESModPlatform', 'CloseMenu', undefined, 'ContainerMenu');
              const me = localIdToRemoteId(0x14);
              if (me) {
                (async () => {
                  await Utility.wait(0.4);
                  this.controller.emitter.emit('sendMessage', {
                    message: { t: MsgType.Activate, data: { caster: me, target: refrId, isSecondActivation: false } },
                    reliability: 'reliable',
                  });
                })();
              }
              logTrace(this, `live chest ${refrId.toString(16)}: inventory applied under the open ContainerMenu, the menu closed and the chest asked again (reopen)`);
            } else {
              const asked = typeof refresh === 'function' ? !!(refresh as (id: number) => boolean)(refrId) : false;
              logTrace(this, `live chest ${refrId.toString(16)}: inventory applied under the open ContainerMenu, the engine's redraw ${asked ? 'asked' : 'unavailable on this dist'}`);
            }
          }
        } else if (msg.propName === 'isOpen') {
          ModelApplyUtils.applyModelIsOpen(refr, !!msgData);
        } else if (msg.propName === 'lock') {
          ModelApplyUtils.applyModelLock(refr, msgData as { level: number; key: number; locked: boolean } | undefined);
        } else if (msg.propName === 'isHarvested') {
          ModelApplyUtils.applyModelIsHarvested(refr, !!msgData);
        }
      });
      return;
    }
    const i = this.getIdManager().getId(msg.idx);
    const form = this.worldModel.forms[i];
    if (!form) {
      // a property for a form this game does not hold (an interior door's
      // isOpen sent to a resident's host outside, which would throw on
      // 'tick'): nothing to set
      logTrace(this, `UpdateProperty ${msg.propName} for idx ${msg.idx} (refr ${msg.refrId.toString(16)}): no form held, skipped`);
      return;
    }
    const hostedBefore = form.isHostedByOther;
    (form as Record<string, unknown>)[msg.propName] = msgData;
    // ADR-073 decision 6: who rides this horse in every game that hears
    // it: the rider's copy by its idx, this seat's own player, or nobody
    if (msg.propName === RIDDEN_BY && typeof form.refrId === "number" && form.isMyClone !== true) {
      const riderIdx = riderIndexFromWord(msgData);
      const riderLocal = riderIdx === 0 ? 0 : this.getIdManager().getId(riderIdx) === this.getMyActorIndex() ? 0x14 : getLocalRefrIdOfIndex(this.getIdManager().getId(riderIdx));
      setRidden(form.refrId, riderLocal);
      if (riderLocal === 0x14) {
        this.controller.lookupListener(MountClaimService)?.ack(form.refrId);
      }
      logTrace(this, `mount: ${form.refrId.toString(16)} ${riderLocal === 0 ? "is ridden by nobody" : "is ridden by " + riderLocal.toString(16)} (the server's word)`);
    }

    // the word's flip to "mine" is a
    // promotion, and the copy must STAND at the record BEFORE this seat's
    // first report goes out, or the engine's own position (the day copy at
    // the mill) becomes the record and the other side's copy passes the actor
    // back. So the flip holds the actor's stream (HostService) until its
    // check reads the engine's copy at the record (the server's keyframe sent
    // ahead of the word, or the last sample held), asking the move itself if
    // nothing else has; only a FLIP holds and places (a re-sent word for an
    // actor this seat already runs would yank its live copy to a stale
    // model). The reconcile runs on the next update for either flip.
    const npcForm = !!form && typeof form.refrId === 'number' && form.isMyClone !== true && (form.refrId < 0xff000000 || npcCopyOf(form));
    if (npcForm && msg.propName === 'isHostedByOther') {
      const remoteId = form.refrId as number;
      const host = this.controller.lookupListener(HostService);
      const puppets = this.controller.lookupListener(PuppetService);
      if (msgData === false && hostedBefore !== false) {
        // the hold ends when the copy stands at the record (HostService's
        // check each update asks the move and reads the engine), never here
        host.holdUntilPlaced(remoteId, form.movement, form.isDead === true);
      }
      if (msgData === true && hostedBefore === false) {
        // a demote ends any hold: the word names another game now
        host.releaseHold(remoteId, "demoted by the word");
      }
      if ((msgData === false && hostedBefore !== false) || (msgData === true && hostedBefore === false)) {
        // the reconcile reads the word as it stands when it runs (a flip and
        // a flip back inside one frame toggle nothing twice)
        once('update', () => {
          puppets.reconcile(remoteIdToLocalId(remoteId));
        });
      }
    }

    // ADR-048's seam: a game-file actor's death
    // is the server's word on every seat (the server broadcasts isDead to the
    // actor's listeners); the relayed sample's isDead no longer kills an
    // engine reference (movementApply), this does. Idempotent with the
    // DeathStateContainer's own apply on the host (deathService returns when
    // the engine already agrees).
    // ADR-050 decision 3: a server-made NPC's copies hear the
    // word too (the server sends it for every NPC)
    const npcCopy = !!form && !!form.baseId && form.baseId !== 0x7 && form.isMyClone !== true;
    // another player's figure hears its player's death too (the server sends
    // it to every listening game but the dying player's own): its engine's
    // own kill ragdolls it, where its player's relayed samples were its only
    // death before. Its stand-up stays its player's live sample's
    // (movementApply's death state: formView deletes the dead figure and
    // places a new one), so the respawn's live word only clears its model
    // (above), which DeathService reads to keep a sample sent before the
    // death from standing the body up
    const figureDeath = !!form && isFigureForm(form) && !!msgData;
    if (form && msg.propName === 'isDead' && typeof form.refrId === 'number' && (form.refrId < 0xff000000 || npcCopy || figureDeath)) {
      const engineRefrId = form.refrId;
      const isDead = !!msgData;
      if (!isDead) {
        // the live word (the RespawnEvent): a dead hold turns back into a
        // placing hold
        this.controller.lookupListener(HostService).reviveHold(engineRefrId, form.movement);
      }
      once('update', () => {
        const actor = Actor.from(Game.getFormEx(remoteIdToLocalId(engineRefrId)));
        if (actor) {
          this.controller.emitter.emit("applyDeathStateEvent", { actor, isDead });
        }
      });
    }
  }

  private onDeathStateContainerMessage(event: ConnectionMessage<DeathStateContainerMessage>): void {
    const msg = event.message;

    logTrace(this, `Received death state:`, JSON.stringify(msg.tIsDead));

    const id = this.getIdManager().getId(msg.tIsDead.idx);
    const form = this.worldModel.forms[id];

    if (form === undefined) {
      logError(this, `onDeathStateContainerMessage - Form with idx`, msg.tIsDead.idx, `not found`);
      return;
    }

    if (msg.tIsDead.propName !== nameof<FormModel>('isDead')) {
      logError(this, `onDeathStateContainerMessage - Invalid propName`, msg.tIsDead.propName);
      return;
    }

    const msgData = this.extractUpdatePropertyMessageData(msg.tIsDead);
    if (typeof msgData !== 'boolean') {
      logError(this, `onDeathStateContainerMessage - Invalid data`, msgData);
      return;
    }

    if (msg.tChangeValues) {
      this.onChangeValuesMessage({ message: msg.tChangeValues });
    }
    once('update', () => this.onUpdatePropertyMessage({ message: msg.tIsDead }));

    if (msg.tTeleport) {
      // a respawn that teleports: a dead hold on this actor turns back into a
      // placing hold with the TELEPORT's place as its record, ahead of the
      // standalone live word, so the hold never asks the corpse's place over
      // the spawn point
      if (msgData === false && typeof form.refrId === 'number' && form.movement) {
        const t = msg.tTeleport;
        const record = { ...form.movement, pos: [t.pos[0], t.pos[1], t.pos[2]] as [number, number, number], rot: [t.rot[0], t.rot[1], t.rot[2]] as [number, number, number], worldOrCell: t.worldOrCell, isDead: false };
        this.controller.lookupListener(HostService).reviveHold(form.refrId, record);
      }
      this.onTeleportMessage({ message: msg.tTeleport });
    }

    once('update', () => {
      const actor =
        id === this.getWorldModel().playerCharacterFormIdx
          ? Game.getPlayer()!
          : Actor.from(Game.getFormEx(remoteIdToLocalId(form.refrId ?? 0)));
      if (actor) {
        try {
          this.controller.emitter.emit("applyDeathStateEvent", {
            actor: actor,
            isDead: msgData
          });
        } catch (e) {
          if (e instanceof RespawnNeededError) {
            // a player's figure alone (deathService: an NPC's copy stands up
            // through resurrectActor):
            // disabled first, deleted once the engine has let it go (the
            // engine crashes on a delete before that; formView.destroy)
            const id = actor.getFormID();
            actor.disable(false).then(() => {
              const again = Actor.from(Game.getFormEx(id));
              if (again && !again.isDeleted()) {
                again.delete();
              }
            });
          } else {
            throw e;
          }
        }
      }
    });
  }

  private handleConnectionAccepted(): void {
    this.worldModel.forms = [];
    this.worldModel.playerCharacterFormIdx = -1;
    this.worldModel.playerCharacterRefrId = 0;
    this.serverIdxByRefrId.clear();

    logTrace(this, "Handle connection accepted");
  }

  private onChangeValuesMessage(event: ConnectionMessage<ChangeValuesMessage>): void {
    const msg = event.message;

    once('update', () => {
      const id = this.getIdManager().getId(msg.idx);
      const refr = id === this.getMyActorIndex() ? Game.getPlayer() : getObjectReference(id);
      const ac = Actor.from(refr);
      if (!ac) {
        return;
      }

      const { health, stamina, magicka } = msg.data;
      if (typeof health === "number") {
        setActorValuePercentage(ac, 'health', health);
      }
      if (typeof stamina === "number") {
        setActorValuePercentage(ac, 'stamina', stamina);
      }
      if (typeof magicka === "number") {
        setActorValuePercentage(ac, 'magicka', magicka);
      }
    });
  }

  private onSetRaceMenuOpenMessage(event: ConnectionMessage<SetRaceMenuOpenMessage>): void {
    const msg = event.message;

    if (msg.open) {
      // the open waits while
      // RaceMenu's copy of the player's tints is due (RaceMenuService), so
      // `mp racemenu` shows the player's own tints and warpaint
      this.controller.lookupListener(RaceMenuService).openRaceMenuWhenTintsSaved(() => {
        // wait 0.3s cause we can see visual bugs when teleporting
        // and showing this menu at the same time in onConnect
        once('update', () =>
          Utility.wait(0.3).then(() => {
            Game.showRaceMenu();
          }),
        );
      });
    } else {
      // TODO: Implement closeMenu in SkyrimPlatform
    }
  }

  /** Packet handlers end **/

  getWorldModel(): WorldModel {
    return this.worldModel;
  }

  // the index the server last gave a game-file reference here, kept past its
  // view's end: the server's index of a form (WorldState's form index) is
  // the form's own while it stands, and a reference the game files hold is
  // never deleted there, so an actor claim may name one the server stopped
  // showing this game (a crime's witness walking after this player through a
  // door). Forgotten at a new connection, whose server indexes anew
  lastServerIdx(refrId: number): number | undefined {
    return this.serverIdxByRefrId.get(refrId);
  }

  private readonly serverIdxByRefrId = new Map<number, number>();

  getMyActorIndex(): number {
    return this.worldModel.playerCharacterFormIdx;
  }

  // the custom property "lastAction" as the server writes it (MpActor::VisitProperties): UpdateAction's fields
  private static isLastAction(value: unknown): value is { action: number; idle: number; eventName: string; type: number; actorAnimationVariables: { booleans: number[]; floats: number[]; integers: number[] } } {
    if (!value || typeof value !== "object") {
      return false;
    }
    const v = value as Record<string, unknown>;
    const vars = v["actorAnimationVariables"] as Record<string, unknown> | undefined;
    return typeof v["action"] === "number" && typeof v["idle"] === "number" && typeof v["eventName"] === "string" && typeof v["type"] === "number"
      && !!vars && Array.isArray(vars["booleans"]) && Array.isArray(vars["floats"]) && Array.isArray(vars["integers"]);
  }

  getMyNodeOverrides(): { setNodeScale?: SetNodeScaleEntry[]; setNodeTextureSet?: SetNodeTextureSetEntry[] } | undefined {
    return this.myNodeOverrides;
  }

  private myNodeOverrides?: { setNodeScale?: SetNodeScaleEntry[]; setNodeTextureSet?: SetNodeTextureSetEntry[] };

  getMyRemoteRefrId(): number {
    return this.worldModel.playerCharacterRefrId;
  }

  getIdManager() {
    return this.idManager_;
  }

  private get worldModel(): WorldModel {
    if (typeof storage["worldModel"] === "function") {
      storage["worldModel"] = { forms: [], playerCharacterFormIdx: -1, playerCharacterRefrId: 0 };
    }
    return storage["worldModel"] as WorldModel;
  }

  private get idManager_(): IdManager {
    if (typeof storage["idManager"] === "function") {
      // Note: full IdManager object preserved across hot-reloads, including methods.
      storage["idManager"] = new IdManager();
    }
    return storage["idManager"] as IdManager;
  }

  private onceLoad(
    refrId: number,
    callback: (refr: ObjectReference) => void,
    maxAttempts: number = 120,
  ) {
    once('update', () => {
      const refr = ObjectReference.from(Game.getFormEx(refrId));
      if (refr) {
        callback(refr);
      } else {
        maxAttempts--;
        if (maxAttempts > 0) {
          once('update', () => this.onceLoad(refrId, callback, maxAttempts));
        } else {
          // a CreateActor for a game-file reference lands while the engine is
          // still loading its cell on a slow landing (up to 9.6 s), so these
          // frames can run out (on 0x371e9, whose lock was never applied). The
          // props wait for the reference instead of being dropped
          this.pendingLoads.set(refrId, { callback, since: Date.now() });
          logTrace(this, 'object reference', refrId.toString(16), 'not loaded after', String(RemoteServer.ONCE_LOAD_FRAMES), 'frames; its props wait for its cell');
        }
      }
    });
  };

  // The references whose CreateActor came before the engine loaded them
  // (onceLoad's frames ran out): tried again as a cell loads or attaches and
  // on a slow sweep, applied once the engine has the reference, dropped with
  // one line after PENDING_LOAD_MS; a newer CreateActor for the same
  // reference replaces the wait, its DestroyActor ends it
  private pendingLoads = new Map<number, { callback: (refr: ObjectReference) => void; since: number }>();
  private pendingLoadSweepAt = 0;
  private static readonly ONCE_LOAD_FRAMES = 120;
  private static readonly PENDING_LOAD_MS = 120_000;
  private static readonly PENDING_LOAD_SWEEP_MS = 2_000;

  private sweepPendingLoads() {
    if (this.pendingLoads.size === 0) {
      return;
    }
    const now = Date.now();
    if (now < this.pendingLoadSweepAt) {
      return;
    }
    this.pendingLoadSweepAt = now + RemoteServer.PENDING_LOAD_SWEEP_MS;
    for (const [refrId, pending] of Array.from(this.pendingLoads.entries())) {
      const refr = ObjectReference.from(Game.getFormEx(refrId));
      if (refr) {
        this.pendingLoads.delete(refrId);
        logTrace(this, 'object reference', refrId.toString(16), 'loaded after', String(now - pending.since), 'ms; its props apply now');
        pending.callback(refr);
      } else if (now - pending.since > RemoteServer.PENDING_LOAD_MS) {
        this.pendingLoads.delete(refrId);
        logError(this, 'Failed to load object reference ' + refrId.toString(16), 'within', String(RemoteServer.PENDING_LOAD_MS), 'ms');
      }
    }
  }

  private skipFormViewCreation(
    msg: UpdatePropertyMessage | CreateActorMessage,
  ) {
    // Optimization added in #1186, however it doesn't work for doors for some reason
    // an actor from the game files (NPC_) gets a
    // form model and a view bound to the engine's own reference, as a copy did
    return msg.refrId && msg.refrId < 0xff000000 && msg.baseRecordType !== 'DOOR' && msg.baseRecordType !== 'NPC_';
  };

  private extractUpdatePropertyMessageData(updatePropertyMessage: UpdatePropertyMessage) {
    let msgData: unknown = updatePropertyMessage.data;

    if (updatePropertyMessage.dataDump !== undefined) {
      try {
        msgData = JSON.parse(updatePropertyMessage.dataDump);
      } catch (e) {
        if (e instanceof SyntaxError) {
          logError(this, 'extractUpdatePropertyMessageData - Failed to parse dataDump', updatePropertyMessage.dataDump);
          return;
        } else {
          throw e;
        }
      }
    }

    return msgData;
  }

  // an action the caster's actor performed,
  // queued for the view in order; at most the sender's own burst
  private onUpdateActionMessage(event: ConnectionMessage<UpdateActionMessage>): void {
    const msg = event.message;

    const i = this.getIdManager().getId(msg.idx);

    const form = this.worldModel.forms[i];

    if (form === undefined) {
      logError(this, `onUpdateActionMessage - Form with idx`, msg.idx, `not found`);
      return;
    }

    const queue = form.actionQueue || (form.actionQueue = []);
    queue.push(msg);
    if (queue.length > maxQueuedActions) {
      queue.shift();
    }
  }

  private onSpellCastMessage(event: ConnectionMessage<SpellCastMessage>): void {
    const msg = event.message;

    once('update', () => {
      // a cast whose caster is this game's own
      // player is the server's imposition on it (a bond's concealment proc,
      // cast through the player's instant caster), the sibling of the
      // target rule below; no game ever relays a player's cast back to it,
      // so the id can only be the server's
      const casterIsMe = msg.data.caster !== 0 && msg.data.caster === this.worldModel.playerCharacterRefrId;
      const ac = Actor.from(Game.getFormEx(casterIsMe ? 0x14 : remoteIdToLocalId(msg.data.caster)));
      if (!ac) {
        this.sayRelayedCastDropped(msg.data.interruptCast ? "end" : "cast", "no actor here", msg.data.caster, msg.data.spell);
        return;
      }

      // a relayed cast on an actor this
      // game hosts is this game's own report coming back. The server handed
      // one copy per offline listener to that listener's host, which for a
      // hosted caster is the reporter itself (RelayCast now skips them), and
      // castSpellImmediate on the live actor launched a real bolt per copy:
      // the atronach fired ten to thirteen a cast on its host's screen. The
      // host's engine runs its actors' casts and their ends itself, so no
      // relay for one of them is performed here, whatever the server sends.
      if (!casterIsMe && this.controller.lookupListener(HostService).isMineLocal(ac.getFormID())) {
        this.sayRelayedCastDropped(msg.data.interruptCast ? "end" : "cast", "its actor hosted here", msg.data.caster, msg.data.spell);
        return;
      }

      // a relayed cast on an NPC
      // puppet and its end, traced so a run can count them (a figure's are
      // the cast verb's). An end is said here, before its animation
      // variables are read and before the native runs, so an end that
      // reached this game shows even when either throws (MagicApi's
      // InterruptCast logs its own two silent returns natively); only the
      // puppet test the line needs comes first
      const onPuppet = !casterIsMe && this.sp.isPuppet(ac.getFormID());
      if (msg.data.interruptCast && onPuppet) {
        logTrace(this, `cast end ${msg.data.spell.toString(16)} on puppet ${ac.getFormID().toString(16)} hand ${msg.data.castingSource}`);
      }

      // a cast the server built carries no animation variables (it holds
      // none); castSpellImmediate applies the set before it casts and casts
      // nothing when the set does not apply, so the actor's own current set
      // stands in, a write-back of what the graph already holds
      const carried = msg.data.actorAnimationVariables;
      const empty = carried.booleans.length === 0 && carried.floats.length === 0 && carried.integers.length === 0;
      const actorAnimationVariables: ActorAnimationVariables = empty
        ? getAnimationVariablesFromActor(ac.getFormID())
        : {
          booleans: new Uint8Array(carried.booleans),
          floats: new Uint8Array(carried.floats),
          integers: new Uint8Array(carried.integers)
        };

      if (msg.data.interruptCast) {
        interruptCast(ac.getFormID(), msg.data.castingSource, actorAnimationVariables);
        // this hand's alone (a dual hold's hands end
        // apart: one hand can end seconds before the other)
        releaseFigureAimOffset(ac.getFormID(), msg.data.castingSource);
        return;
      }

      // The spell the server relayed (it relays only a cast of a spell the
      // caster has equipped), not what this game's figure holds by now, which
      // its equipment's own message sets and can lag the cast. A
      // target-location cast that carries its caster's launch is launched at
      // the point the caster's game picked, with that launch's angles
      // (castSpellImmediate's last six). A relayed staff's cast names its
      // enchantment, a MagicItem no Spell.from takes, and the server's relay of
      // an enchanted weapon's hit names a made enchantment by its definition
      // (createdSpell, spell 0), the form this engine's creator made for it
      // (sync/createdForms.ts; the figure's dressed weapon made it already).
      // Both cast as a spell does: castSpellImmediate takes any MagicItem, and
      // the reads below are an Enchantment's too (getNumEffects,
      // getNthEffectMagicEffect, getNthEffectArea)
      let spellId = msg.data.spell;
      if (msg.data.createdSpell) {
        spellId = localIdOf(msg.data.createdSpell);
        if (spellId <= 0) {
          logTrace(this, `relayed cast of a made enchantment for ${msg.data.caster.toString(16)}: ${spellId === 0 ? "its form still being made" : "no form for its definition"}, dropped`);
          return;
        }
      }
      const spellForm = Game.getFormEx(spellId);
      const spell = (Spell.from(spellForm) || Enchantment.from(spellForm)) as Spell | null;
      if (spell) {
        // the class pass's target-actor
        // spells: a relayed cast at this
        // game's own player names it by its server id, which
        // remoteIdToLocalId made 0 (no figure stands for the player here),
        // so the figure's target-actor spell landed on the figure itself
        // (Azure Reconstruction healed it) or on nothing (Shadowbond). A
        // spell delivered to its target lands on the player, as a figure's
        // spell does (its Health, Magicka and Stamina numbers refused there, the
        // server's instead); an aimed one keeps no target, so its
        // projectile follows the caster's relayed aim and hits only where
        // it flies
        // the caster's aim, held on the
        // figure while its hand's cast runs (sync/figureAim.ts),
        // held as its offset from the caster's record heading
        // (the world model's movement, angle Z in degrees; the figure's own
        // angle Z when the record has none), so the view turns it with the
        // record's heading of the moment
        if (msg.data.castingSource === 0 || msg.data.castingSource === 1) {
          const record = this.worldModel.forms.find((f) => f !== undefined && f.refrId === msg.data.caster);
          const recordDegrees = record?.movement?.rot[2];
          const headingDegrees = recordDegrees !== undefined && Number.isFinite(recordDegrees) ? recordDegrees : ac.getAngleZ();
          holdFigureAimOffset(ac.getFormID(), msg.data.castingSource, msg.data.aimHeading, headingDegrees * Math.PI / 180);
        }
        const atPlayer = msg.data.target !== 0 && msg.data.target === this.worldModel.playerCharacterRefrId;
        const target = atPlayer && landsOnItsTarget(spell)
          ? 0x14
          : remoteIdToLocalId(msg.data.target);
        // the launch's surface, when the cast carries one (the rune's glyph:
        // the observer's game places the caster's decal after its launch)
        const decal = msg.data.hasLaunch ? msg.data.decal : undefined;
        // the server's relay of an enchanted hit (the instant hand,
        // castingSource 3, an Enchantment) is logged, so the log shows whether
        // it reached this game
        if (msg.data.castingSource === 3 && Enchantment.from(spellForm)) {
          logLab("verb:magic-effects", `an enchanted hit's cast ${spell.getFormID().toString(16)} by ${ac.getFormID().toString(16)} at ${target.toString(16)}${msg.data.createdSpell ? " (made at the enchanter)" : ""}`);
        }
        // an enchanted hit at this game's own player is applied by contact
        // from the attacker's hand whose weapon carries it, as the engine's
        // own hit applies it (sync/hitEnchantment.ts): nothing is launched
        // from the attacker's copy, wherever it stands here
        if (toldCastRoute({ castingSource: msg.data.castingSource, isEnchantment: !!Enchantment.from(spellForm), atPlayer }) === "contact") {
          const right = ac.getEquippedWeapon(false);
          const left = ac.getEquippedWeapon(true);
          const hand = contactHand(spell.getFormID(), right?.getEnchantment()?.getFormID(), left?.getEnchantment()?.getFormID());
          const weapon = hand === "left" ? left : hand === "right" ? right : null;
          applyHitEnchantment(ac.getFormID(), hand === "left", spell.getFormID(), 0x14, weapon ? weapon.getFormID() : 0);
          logLab("verb:magic-effects", `an enchanted hit's ${spell.getFormID().toString(16)} by ${ac.getFormID().toString(16)} applied by contact from its ${hand ?? "right (no weapon here names it)"} hand`);
          return;
        }
        castSpellImmediate(ac.getFormID(), msg.data.castingSource, spell.getFormID(), target,
          msg.data.aimAngle, msg.data.aimHeading, actorAnimationVariables,
          msg.data.hasLaunch, msg.data.originX, msg.data.originY, msg.data.originZ, msg.data.launchAngleX, msg.data.launchAngleZ,
          !!decal, decal ? decal.normalX : 0, decal ? decal.normalY : 0, decal ? decal.normalZ : 0, decal ? decal.materialId : 0);
        if (onPuppet) {
          logTrace(this, `cast ${spell.getFormID().toString(16)} on puppet ${ac.getFormID().toString(16)} hand ${msg.data.castingSource} at ${msg.data.target.toString(16)}`);
        }
        // (otherwise nothing of
        // Thrumming Stone, Lightning Strike or
        // the rune shows on the other screen): a target-location spell whose
        // area effect has no projectile is placed as an explosion at the
        // point the caster's game picked, which rides the cast's launch;
        // castSpellImmediate launches nothing for it
        if (msg.data.hasLaunch && RemoteServer.placesAnExplosion(spell)) {
          placeAreaEffect(ac.getFormID(), spell.getFormID(), msg.data.castingSource,
            msg.data.originX, msg.data.originY, msg.data.originZ, msg.data.isDualCasting);
        }
      }
    });
  }

  // a relayed cast or end this game did not perform, by kind (cast or end,
  // and why: no actor here, or its actor one this game hosts, the latter
  // return, once said once per caster and never counted), in the lab's log
  // so a run reads which return took a relay: said in full at
  // a kind's first, naming that message's caster and spell, and then as the
  // kind's count at its 2nd, 4th, 8th and so on (ADR-073 decision 7:
  // once per kind with one subject, then counted)
  private readonly relayedCastDrops = new Map<string, number>();
  private sayRelayedCastDropped(what: "cast" | "end", why: "no actor here" | "its actor hosted here", caster: number, spell: number): void {
    const kind = `${what}: ${why}`;
    const n = (this.relayedCastDrops.get(kind) ?? 0) + 1;
    this.relayedCastDrops.set(kind, n);
    if ((n & (n - 1)) !== 0) {
      return;
    }
    const head = `relayed ${what} ${spell.toString(16)} for ${caster.toString(16)}: ${why}, dropped`;
    logLab("verb:magic-effects", n === 1 ? head : `${head} (${n} relayed ${what}s dropped as ${why} so far)`);
  }

  // A spell with a target-location effect that has an area and no
  // projectile: the engine places its explosion at the picked point
  // (MagicSystem::Delivery::kTargetLocation 4, CommonLibSSE-NG
  // include/RE/M/MagicSystem.h:45)
  private static placesAnExplosion(spell: Spell): boolean {
    const n = spell.getNumEffects();
    for (let i = 0; i < n; ++i) {
      const effect = spell.getNthEffectMagicEffect(i);
      if (effect && effect.getDeliveryType() === 4 && !RemoteServer.hasProjectile(effect, spell.getFormID()) && spell.getNthEffectArea(i) > 0) {
        return true;
      }
    }
    return false;
  }

  // Every
  // relayed rune and Lightning Strike cast ended this callback with "Cannot
  // read properties of undefined (reading 'prototype')": Skyrim Platform
  // wraps the projectile it returns by its VM class name, PROJECTILE, which
  // its class list may not carry, so getProjectile throws for a spell that
  // HAS one. The throw came after the figure's launch and placed nothing
  // wrong, but it was the callback's end and a false lead in every read. A
  // throw counts as a projectile, as magicSyncService's sender-side guard
  // counts it; logged once per spell
  private static readonly projectileThrows = new Set<number>();
  private static hasProjectile(effect: MagicEffect, spellId: number): boolean {
    try {
      return !!effect.getProjectile();
    } catch (err) {
      if (!RemoteServer.projectileThrows.has(spellId)) {
        RemoteServer.projectileThrows.add(spellId);
        logTrace(`remoteServer: placesAnExplosion: getProjectile threw for spell ${spellId.toString(16)}: ${String(err)}`);
      }
      return true;
    }
  }

  private onUpdateAnimVariablesMessage(event: ConnectionMessage<UpdateAnimVariablesMessage>): void {
    const msg = event.message;

    once('update', () => {
      const ac = Actor.from(Game.getFormEx(remoteIdToLocalId(msg.data.actorRemoteId)));
      if (!ac) {
        return;
      }

      const actorAnimationVariables: ActorAnimationVariables = {
        booleans: new Uint8Array(msg.data.actorAnimationVariables.booleans),
        floats: new Uint8Array(msg.data.actorAnimationVariables.floats),
        integers: new Uint8Array(msg.data.actorAnimationVariables.integers)
      };

      // on a figure the casting bits are the
      // relayed actions' (the want variables rise with a start and fall with
      // an exit, the rest is the graph's own); the caster's 500 ms snapshot
      // keeps its aim and the rest, and leaves those seven as the figure
      // holds them, so it neither raises a want the graph would then not see
      // rise nor drops one mid-cast
      if (ac.getFormID() !== 0x14) {
        const own = getAnimationVariablesFromActor(ac.getFormID());
        const ownBooleans = new Uint8Array(own.booleans);
        const snapshot = actorAnimationVariables.booleans;
        if (ownBooleans.length === snapshot.length) {
          for (const i of figureCastingBooleanIndexes) {
            if (i < snapshot.length) {
              snapshot[i] = ownBooleans[i];
            }
          }
        }
      }

      const isApplyed = applyAnimationVariablesToActor(ac.getFormID(), actorAnimationVariables);

      if (!isApplyed) {
        logError(this, 'Failed apply AnimationVariables to actor with id: ' + ac.getFormID().toString(16));
      }
    });
  }

  private numSetInventory = 0;
}
