import { Actor } from "skyrimPlatform";
import { logError, logTrace } from "../../logging";
import { ConnectionMessage } from "../events/connectionMessage";
import { ActorValuesMessage } from "../messages/actorValuesMessage";
import { PerkStateMessage } from "../messages/perkStateMessage";
import { remoteIdToLocalId } from "../../view/worldViewMisc";
import { FigureHoldings, namedPlayer, skillBases } from "../../sync/figurePerks";
import { ClientListener, CombinedController, Sp } from "./clientListener";

const hex = (n: number) => n.toString(16);

// how often the figures are looked at: a 3D load is polled (the platform's
// objectLoaded has no listener in this client, as ObjectAnimationService says)
const PASS_MS = 1000;

// Another player's figure holds that player's perks and skills on this game
// (src/sync/figurePerks.ts, ADR-094): the server's PerkState and ActorValues
// naming another player are kept per player, and each pass gives them to
// that player's figure while its 3D is loaded. The calls run on the update,
// where Skyrim Platform takes a Papyrus native (Actor.SetActorValue).
// Lines for the lab: "figure <id> given <player>'s perks (<n>, fresh) and <n>
// skill(s)", "figure <id> handed back to the engine".
export class FigurePerksService extends ClientListener {
    private holdings = new FigureHoldings();
    private lastPass = 0;
    private warnedNoNative = false;

    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        this.controller.emitter.on("perkStateMessage", (e) => this.onPerkState(e));
        this.controller.emitter.on("actorValuesMessage", (e) => this.onActorValues(e));
        this.controller.on("update", () => this.onUpdate());
    }

    private onPerkState(e: ConnectionMessage<PerkStateMessage>) {
        const player = namedPlayer(e.message);
        if (player !== undefined) {
            this.holdings.setPerks(player, e.message.perks);
        }
    }

    private onActorValues(e: ConnectionMessage<ActorValuesMessage>) {
        const player = namedPlayer(e.message);
        if (player !== undefined) {
            this.holdings.setSkills(player, skillBases(e.message.bases));
        }
    }

    private onUpdate() {
        const now = Date.now();
        if (now - this.lastPass < PASS_MS) {
            return;
        }
        this.lastPass = now;
        const actors = new Map<number, Actor>();
        const sightings = this.holdings.players().map((player) => {
            const figure = remoteIdToLocalId(player);
            const actor = figure ? this.sp.Actor.from(this.sp.Game.getFormEx(figure)) : null;
            if (actor) {
                actors.set(figure, actor);
            }
            return { player, figure: actor ? figure : 0, loaded: !!actor && actor.is3DLoaded() };
        });
        const native = typeof this.sp.setFigurePerks === "function";
        if (!native && !this.warnedNoNative) {
            this.warnedNoNative = true;
            logError(this, "setFigurePerks unavailable on this platform: figures take their players' skills alone");
        }
        this.holdings.pass(sightings).forEach((act) => {
            try {
                if (act.kind === "drop") {
                    if (native) {
                        this.sp.setFigurePerks(act.figure, [], true);
                        logTrace(this, `figure ${hex(act.figure)} handed back to the engine`);
                    }
                    return;
                }
                // a give names a figure this pass found (FigureHoldings.pass)
                const actor = actors.get(act.figure);
                if (act.perks && native) {
                    this.sp.setFigurePerks(act.figure, act.perks, act.fresh);
                }
                (act.skills ?? []).forEach(([name, base]) => actor?.setActorValue(name, base));
                this.holdings.given(act.player, act.figure);
                logTrace(
                    this,
                    `figure ${hex(act.figure)} given ${hex(act.player)}'s perks (${act.perks ? act.perks.length : "none new"}${act.fresh ? ", fresh" : ""}) and ${act.skills ? act.skills.length : 0} skill(s)`,
                );
            } catch (err) {
                logError(this, `giving figure ${hex(act.figure)} its player's state failed`, err);
            }
        });
    }
}
