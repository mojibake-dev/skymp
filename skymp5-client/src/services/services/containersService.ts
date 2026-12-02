import { Actor, ContainerChangedEvent, PickUpObjectEvent, printConsole } from "skyrimPlatform";
import { ClientListener, CombinedController, Sp } from "./clientListener";
import { MsgType } from "../../messages";
import { getPcInventory } from "./remoteServer";
import { getInventory, getDiff, sameStack, keepDeficit, keepSurplus } from "../../sync/inventory";
import { ownMoveHoldMs, ownMoveHolds } from "../../sync/ownMoves";
import { advanceBaseline } from "../../sync/baseline";
import { LastInvService } from "./lastInvService";
import { sameCreated, toWireEntry, toWireInventory } from "../../sync/createdForms";

import { PutItemMessage } from "../messages/putItemMessage";
import { TakeItemMessage } from "../messages/takeItemMessage";
import { SweetTaffySweetCantDropService } from "./sweetTaffySweetCantDropService";
import { localIdToRemoteId, snippetIdToLocalId } from "../../view/worldViewMisc";
import { eventMove, grantPickup, holdBook, PICKUP_HOLD_MS, pickupTake } from "../../sync/bookHold";
import { logLab } from "../../logging";
import { ConnectionMessage } from "../events/connectionMessage";
import { SpSnippetMessage } from "../messages/spSnippetMessage";

export class ContainersService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        controller.on('containerChanged', (e) => this.onContainerChanged(e));
        controller.on('pickUpObject', (e) => this.onPickUpObject(e));
        controller.emitter.on("spSnippetMessage", (e) => this.onGrantSnippet(e));
    }

    // the server's grant of a pickup to this game: its
    // ObjectReference.Activate snippet on the item with this player and true,
    // after which this game's engine runs the pickup. The asked pickup
    // (activationService) becomes a hold of that one reference. A message's
    // context: JS state alone, no game call
    private onGrantSnippet(event: ConnectionMessage<SpSnippetMessage>): void {
        const msg = event.message;
        if (msg.class.toLowerCase() !== "objectreference" || msg.function.toLowerCase() !== "activate") {
            return;
        }
        const args = Array.isArray(msg.arguments) ? msg.arguments : [];
        const taker = args[0];
        const takerId = taker !== null && typeof taker === "object" && typeof taker.formId === "number" ? snippetIdToLocalId(taker.formId) : 0;
        if (takerId !== 0x14 || args[1] !== true) {
            return;
        }
        const localId = snippetIdToLocalId(msg.selfId);
        if (localId && grantPickup(localId, Date.now())) {
            logLab("verb:pickup", `reference ${localId.toString(16)} granted to this game: its engine's pickup runs`);
        }
    }

    // this game's engine picked a world reference up (the platform's
    // pickUpObject, from PlayerCharacter's PickUpObject: the server's grant
    // ran the activation's default processing, or the Book Menu's Take ran
    // it). It is reported as one take from that reference: the base and
    // count the player's inventory gained and the owner the engine marked the
    // stack with, the stack's other extras read from the player's inventory
    // against the record (lastInv). The base is held against the inventory
    // apply until the server's echo, and the record's baseline advances by
    // the take, so it is never sent again
    private onPickUpObject(e: PickUpObjectEvent): void {
        if (!e.refId || !e.baseId || !(e.count > 0)) {
            return;
        }
        holdBook(e.refId, e.baseId, Date.now() + PICKUP_HOLD_MS, "its pickup until the server's echo");
        const lastInvService = this.controller.lookupListener(LastInvService);
        if (!lastInvService.lastInv) {
            lastInvService.lastInv = getPcInventory();
        }
        const player = this.sp.Game.getPlayer();
        const diff = lastInvService.lastInv && player
            ? getDiff(lastInvService.lastInv, toWireInventory(getInventory(player as Actor)), false).entries
            : [];
        // the taken stack in the wire's shape, as the difference is (a created
        // potion by its template and definition, sync/createdForms.ts), so it
        // meets its own gain there and the take names no session id; a
        // session form with no definition cannot cross and is not reported
        const taken = toWireEntry({ baseId: e.baseId, count: e.count });
        if (!taken) {
            logLab("verb:pickup", `reference ${e.refId.toString(16)} taken by this game's engine: ${e.baseId.toString(16)} is a session form with no definition this game reads; not reported`);
            return;
        }
        const take = pickupTake(diff, { ...taken, ownerId: e.ownerId },
            (x) => x.baseId === taken.baseId && sameCreated(x.createdBase, taken.createdBase));
        const msg: TakeItemMessage = {
            ...JSON.parse(JSON.stringify(take)) as typeof take,
            t: MsgType.TakeItem,
            target: localIdToRemoteId(e.refId),
        };
        if (msg.name !== undefined && this.sp.Game.getFormEx(take.baseId)?.getName() === msg.name) {
            delete msg.name;
        }
        this.controller.emitter.emit("sendMessage", {
            message: msg,
            reliability: "reliable"
        });
        logLab("verb:pickup", `reference ${e.refId.toString(16)} taken by this game's engine: ${take.count} of ${take.baseId.toString(16)}${take.ownerId ? `, owner ${take.ownerId.toString(16)}` : ""}, reported as a take`);
        if (lastInvService.lastInv) {
            lastInvService.lastInv = { entries: advanceBaseline(lastInvService.lastInv.entries, [{ ...take, count: -take.count }], sameStack) };
        }
    }

    private onContainerChanged(e: ContainerChangedEvent) {
        const sweetCantDropService = this.controller.lookupListener(SweetTaffySweetCantDropService);

        if (e.oldContainer && e.newContainer) {
            if (
                e.oldContainer.getFormID() === 0x14 ||
                e.newContainer.getFormID() === 0x14
            ) {
                const lastInvService = this.controller.lookupListener(LastInvService);

                if (!lastInvService.lastInv) {
                    lastInvService.lastInv = getPcInventory();
                }
                if (lastInvService.lastInv) {
                    // the event is one of the engine's moves: one stack, its
                    // base and count, between the two containers it names
                    // (an arrest's strip raises one per stack it moves,
                    // GoToPrison's 16120 and 16121), reported as that move
                    // alone, into or out of the container this event names,
                    // the stack's extras from the player's difference against
                    // the record for its base (compared in the wire's shape,
                    // the record's own, so a created form moves by its
                    // definition, sync/createdForms.ts; 'ignoreWorn = false',
                    // skyrim-multiplayer/issue-tracker#43)
                    const put = e.oldContainer.getFormID() === 0x14;
                    const baseId = e.baseObj ? e.baseObj.getFormID() : 0;
                    const moved = baseId ? toWireEntry({ baseId, count: Math.max(1, Math.floor(e.numItems)) }) : undefined;
                    if (!moved) {
                        logLab("verb:containers", `a container event of ${baseId.toString(16)} names no form this game can report; not reported`);
                        return;
                    }
                    const newInv = toWireInventory(getInventory(this.sp.Game.getPlayer() as Actor));
                    const all = getDiff(lastInvService.lastInv, newInv, false).entries;
                    const diff = {
                        entries: [eventMove(all, moved, e.numItems, put,
                            (x) => x.baseId === moved.baseId && sameCreated(x.createdBase, moved.createdBase))],
                    };

                    printConsole(`containerChanged: ${JSON.stringify(diff.entries[0])} ${put ? "into" : "out of"} ${(put ? e.newContainer : e.oldContainer).getFormID().toString(16)}`);
                    const msgs = diff.entries
                        .filter((entry) =>
                            // TODO: review this condition, seems to be incorrect
                            entry.count > 0
                                ? sweetCantDropService.canDropOrPutItem(entry.baseId)
                                : true,
                        )
                        .filter((entry) => entry.count !== 0)
                        .map((entry) => {
                            const entryCopy = JSON.parse(JSON.stringify(entry)) as typeof entry;
                            const msg: PutItemMessage | TakeItemMessage = {
                                ...entryCopy,
                                t: entry.count > 0 ? MsgType.PutItem : MsgType.TakeItem,
                                target: e.oldContainer.getFormID() === 0x14
                                    ? localIdToRemoteId(e.newContainer.getFormID())
                                    : localIdToRemoteId(e.oldContainer.getFormID())
                            };
                            msg.count = Math.abs(msg.count);
                            if (this.sp.Game.getFormEx(entry.baseId)?.getName() === msg.name) {
                                delete msg.name;
                            }
                            return msg;
                        });

                    msgs.forEach((msg) => this.controller.emitter.emit("sendMessage", {
                        message: msg,
                        reliability: "reliable"
                    }));

                    // each reported stack stays as this engine holds it, on
                    // the player and on the container, until the record has
                    // it (sync/ownMoves.ts): a put leaves the player below
                    // its record and the container above its own, a take the
                    // other way round
                    const containerId = e.oldContainer.getFormID() === 0x14
                        ? e.newContainer.getFormID()
                        : e.oldContainer.getFormID();
                    const until = Date.now() + ownMoveHoldMs;
                    msgs.forEach((msg) => {
                        const put = msg.t === MsgType.PutItem;
                        ownMoveHolds.hold(0x14, msg.baseId, put ? keepDeficit : keepSurplus, until);
                        ownMoveHolds.hold(containerId, msg.baseId, put ? keepSurplus : keepDeficit, until);
                    });

                    // the move this event reported is the baseline's now,
                    // extras and all (sync/baseline.ts), so the burst's other
                    // events each report their own stack
                    if (lastInvService.lastInv) {
                        lastInvService.lastInv = { entries: advanceBaseline(lastInvService.lastInv.entries, diff.entries, sameStack) };
                    }
                }
            }
        }
    }
}
