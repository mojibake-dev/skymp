import { MenuCloseEvent } from "skyrimPlatform";
import { logLab } from "../../logging";
import { getInventory } from "../../sync/inventory";
import { BarterFill, barterCloseMessage, barterOpenMessages } from "../../sync/barter";
import { ClientListener, CombinedController, Sp } from "./clientListener";

const TAG = "verb:barter";

const hex = (n: number) => n.toString(16);

// A barter with a merchant (ADR-063: the barterer's game holds the merchant's
// container for the barter). Each update takes the barter fills the platform
// saw (takeBarterFills) and sends each one's hold and, after a restock, the
// container's contents (sync/barter.ts); the barter menu's close frees the
// hold. The server's recorded restock day reaches the platform through
// setVendorResetDay (RemoteServer, the container's create word and its
// property), which the platform lays before the next fill
export class BarterService extends ClientListener {
  private held: number | undefined;

  constructor(private sp: Sp, private controller: CombinedController) {
    super();
    this.controller.on("update", () => this.onUpdate());
    this.controller.on("menuClose", (e) => this.onMenuClose(e));
  }

  private onUpdate() {
    const take = (this.sp as unknown as Record<string, unknown>)["takeBarterFills"];
    if (typeof take !== "function") {
      return;
    }
    for (const fill of (take as () => BarterFill[])()) {
      let contents: { baseId: number; count: number }[] | undefined;
      if (fill.restocked) {
        const container = this.sp.ObjectReference.from(this.sp.Game.getFormEx(fill.container));
        contents = container ? getInventory(container).entries : undefined;
      }
      for (const message of barterOpenMessages(fill, contents)) {
        this.controller.emitter.emit("sendMessage", { message, reliability: "reliable" });
      }
      this.held = fill.container;
      logLab(TAG, `barter with ${hex(fill.merchant)}: container ${hex(fill.container)} held, `
        + (!fill.restocked ? `not restocked (day ${fill.day})`
          : contents ? `restocked at day ${fill.day}, ${contents.length} entries reported`
            : `restocked at day ${fill.day}, but this game cannot read the container: nothing reported`));
    }
  }

  private onMenuClose(e: MenuCloseEvent) {
    if (e.name !== "BarterMenu" || this.held === undefined) {
      return;
    }
    this.controller.emitter.emit("sendMessage", { message: barterCloseMessage(this.held), reliability: "reliable" });
    logLab(TAG, `barter closed: container ${hex(this.held)} released`);
    this.held = undefined;
  }
}
