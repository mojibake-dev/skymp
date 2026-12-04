import { logLab } from "../../logging";
import { ConnectionMessage } from "../events/connectionMessage";
import { HostedActorStateMessage } from "../messages/hostedActorStateMessage";
import { furnitureToStore, ReportedFurniture } from "../../sync/puppetFurniture";
import { remoteIdToLocalId } from "../../view/worldViewMisc";
import { ClientListener, CombinedController, Sp } from "./clientListener";
import { RemoteServer } from "./remoteServer";

// ADR-063 (sync/puppetFurniture.ts): the furniture each actor's host reports
// its engine has the actor occupy, from the relayed HostedActorState, kept by
// the actor's server id while it names one; a few times a second, a puppet
// copy the relay seated (sit state 3) with no furniture of its own, or
// another, has the platform store the host's on it (setPuppetFurniture,
// 39912 on the game thread), once per furniture, so its engine's furniture
// exit runs when this game takes the actor
export class PuppetFurnitureService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        this.controller.emitter.on("hostedActorStateMessage", (e) => this.onHostedState(e));
        this.controller.on("update", () => this.onUpdate());
    }

    private onHostedState(event: ConnectionMessage<HostedActorStateMessage>) {
        const remote = this.controller.lookupListener(RemoteServer);
        const i = remote.getIdManager().getId(event.message.idx);
        const form = i >= 0 ? remote.getWorldModel().forms[i] : undefined;
        const refrId = form ? form.refrId : undefined;
        if (!refrId) {
            return;
        }
        const { furniture, furnitureMarker } = event.message;
        // an older sender names neither: the last word stands
        if (typeof furniture !== "number" || typeof furnitureMarker !== "number") {
            return;
        }
        if (furniture) {
            this.reported.set(refrId, { furniture, marker: furnitureMarker });
        } else {
            this.reported.delete(refrId);
        }
    }

    private onUpdate() {
        if (this.reported.size === 0) {
            return;
        }
        const now = Date.now();
        if (now - this.lastCheck < PuppetFurnitureService.checkMs) {
            return;
        }
        this.lastCheck = now;
        this.reported.forEach((reported, remoteId) => {
            const localId = remoteIdToLocalId(remoteId);
            if (!localId) {
                return;
            }
            const puppet = this.sp.isPuppet(localId);
            const actor = puppet ? this.sp.Actor.from(this.sp.Game.getFormEx(localId)) : null;
            if (!actor) {
                this.asked.delete(localId);
                return;
            }
            const held = actor.getFurnitureReference();
            const decision = furnitureToStore({ puppet, sitState: actor.getSitState(), occupied: held ? held.getFormID() : 0, reported });
            if (!decision) {
                this.asked.delete(localId);
                return;
            }
            if (this.asked.get(localId) === decision.furniture) {
                return;
            }
            this.asked.set(localId, decision.furniture);
            const queued = this.sp.setPuppetFurniture(localId, decision.furniture, decision.marker);
            logLab("verb:npc-puppet", `furniture ${remoteId.toString(16)}: its host's ${decision.furniture.toString(16)} marker ${decision.marker} asked on its copy, seated by the relay with ${held ? held.getFormID().toString(16) : "none"} (${queued ? "queued" : "refused"})`);
        });
    }

    // the host's reported furniture by the actor's server id
    private readonly reported = new Map<number, ReportedFurniture>();
    // the furniture last asked on each copy, so a copy is asked once per furniture
    private readonly asked = new Map<number, number>();
    private lastCheck = 0;
    // how often the copies are read (an actor's Papyrus reads, a few a second)
    private static readonly checkMs = 250;
}
