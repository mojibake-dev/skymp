import { ClientListener, CombinedController, Sp } from "./clientListener";

// Another player's figure holds that player's perks and skills on this game (ADR-094).
export class FigurePerksService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
    }
}
