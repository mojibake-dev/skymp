import { Game, ObjectReference, once } from "skyrimPlatform";
import { Inventory, getInventory } from "../sync/inventory";
import { stillReads } from "../sync/ownMoves";
import { isBadMenuShown } from "../sync/equipment";
import { logLab } from "../logging";
import { ModelApplyUtils } from "./modelApplyUtils";

interface PendingApply {
  inventory: Inventory;
  // the read-back pass of a landing that wrote something, owed no other
  readBack?: boolean;
}

// the server sends a container's recorded inventory
// to every player whose grid loads it (MpObjectReference::VisitProperties), a
// game-file container's inside its CreateActor (remoteServer, no view) and a
// server-made copy's through its view (formView), so a cell load brings as
// many inventories as the cell has recorded containers at once. Each entry of
// an apply is a native call, so the applies queue here and one container lands
// per update tick, none under an item menu (the gate the crosshair apply
// keeps). A newer inventory for a queued container replaces the older; a
// container gone by its turn is skipped. A container lands only on an update
// whose read of its inventory equals the read of the update before it, so
// this game's own moves into it (an arrest's strip under its load screen) are
// reported and held first (sync/ownMoves.ts). The open chest's own apply (the
// opener's and the occupants' sends) stays immediate in its callers, its
// read-back pass queued here.
export class ContainerApplyQueue {
  static enqueue(refrId: number, inventory: Inventory): void {
    ContainerApplyQueue.pending.set(refrId, { inventory });
    ContainerApplyQueue.arm();
  }

  // a landing's read-back pass (ModelApplyUtils.applyModelInventory), unless
  // a newer record of the container is queued already
  static readBack(refrId: number, inventory: Inventory): void {
    if (ContainerApplyQueue.pending.has(refrId)) {
      return;
    }
    ContainerApplyQueue.pending.set(refrId, { inventory, readBack: true });
    ContainerApplyQueue.arm();
  }

  // a newer record of the container on its way (UpdateProperty's own apply,
  // on the next update): its queued older one is dropped, so the older never
  // lands after it
  static supersede(refrId: number): void {
    ContainerApplyQueue.pending.delete(refrId);
  }

  private static arm(): void {
    if (!ContainerApplyQueue.armed) {
      ContainerApplyQueue.armed = true;
      once("update", () => ContainerApplyQueue.drain());
    }
  }

  private static drain(): void {
    if (isBadMenuShown()) {
      once("update", () => ContainerApplyQueue.drain());
      return;
    }
    const next = ContainerApplyQueue.pending.entries().next();
    if (next.done) {
      ContainerApplyQueue.armed = false;
      return;
    }
    const [refrId, apply] = next.value;
    const refr = ObjectReference.from(Game.getFormEx(refrId));
    if (refr && !stillReads.ready(refrId, JSON.stringify(getInventory(refr).entries))) {
      once("update", () => ContainerApplyQueue.drain());
      return;
    }
    ContainerApplyQueue.pending.delete(refrId);
    if (refr) {
      ModelApplyUtils.applyModelInventory(refr, apply.inventory, !apply.readBack);
      logLab("verb:containers", `container ${refrId.toString(16)}: the server's inventory applied${apply.readBack ? ", read back," : ""} at its load (${apply.inventory.entries.length} entries, ${ContainerApplyQueue.pending.size} queued)`);
    }
    if (ContainerApplyQueue.pending.size > 0) {
      once("update", () => ContainerApplyQueue.drain());
    } else {
      ContainerApplyQueue.armed = false;
    }
  }

  private static readonly pending = new Map<number, PendingApply>();
  private static armed = false;
}

ModelApplyUtils.readBack = (refrId, inventory) => ContainerApplyQueue.readBack(refrId, inventory);
