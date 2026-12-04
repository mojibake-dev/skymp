import { ClientListener, CombinedController, Sp } from "./clientListener";

// ADR-063: the host's reported furniture stored on this game's puppet copies
// (sync/puppetFurniture.ts)
export class PuppetFurnitureService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
    }
}
