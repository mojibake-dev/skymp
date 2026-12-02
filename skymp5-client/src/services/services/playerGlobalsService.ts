import { MsgType } from "../../messages";
import { logError, logTrace } from "../../logging";
import { figureGlobals, GlobalValue } from "../../sync/figureGlobals";
import { remoteIdToLocalId } from "../../view/worldViewMisc";
import { ConnectionMessage } from "../events/connectionMessage";
import { PlayerGlobalsMessage } from "../messages/playerGlobalsMessage";
import { ClientListener, CombinedController, Sp } from "./clientListener";

// How often the watched globals are read, ms: the server takes one report a
// second (wire-validate's player_globals_budget)
const WATCH_MS = 1000;

// The storage key of the list to watch (sp.storage survives a plugin reload)
const WATCH_STORAGE_KEY = "playerGlobalsWatch";

// The storage key of the watched globals' values as this game had them
// before its own player's were first set, [id, value] pairs
const PRISTINE_STORAGE_KEY = "playerGlobalsPristine";

// Other players whose own globals are held for their figures, at most: past
// it the table starts over (a cell's players are a few)
const FIGURES_MAX = 64;

// ADR-029's A2: the globals the server
// keeps per player (Apocalypse's progress and its MCM settings) follow the
// player. After a login the server sends the list to watch and the recorded
// values, which are set on the next update (GlobalVariable.setValue, as
// TimeService sets the clock's); then the watched globals are read once a
// second and the ones whose values changed are sent. Nothing is watched
// before the server's list arrives, so no report comes before the record is
// set.
//
// The list lives in the platform's storage (ADR-041's survivor of a plugin
// reload), not in this object alone: a hot-reloaded client (lab client-hot,
// ADR-054) keeps its connection and never logs in again, so the server's list
// never comes a second time, and the watched values (a Survival need)
// would freeze in the record after a hot push until a relaunch.
// A fresh service with a stored list
// resumes the watch and reports every watched value once, so the record
// catches up with whatever moved during the reload.
//
// ADR-068 rung 5: the watch is the platform's too. The
// list (the server's playerGlobals, the marked quests' globals composed in:
// PlayerIsVampire, VampireFeedReady) goes to setPlayerGlobals whenever it is
// set, at the login and after a reload, so inside another player's acting
// scope (a relayed fragment that reaches a per-player script) a
// GlobalVariable.SetValue on one is skipped here and this seat's own player's
// global keeps its value. A table write, no game call; the set lives in the
// platform past a game load. An older platform without the export is said
// once.
//
// A player's own global is that player's wherever a script acts for it. The
// server also sends another player's recorded values, named by that player
// (the message's `actor`), to every game that sees its figure. Such a word
// is never set on this game's globals and never read as its list to watch:
// it is held for that player's figure and handed to the platform
// (setFigureGlobals, sync/figureGlobals), which answers a script's read of a
// player's own global inside that player's act from it. A value the player
// never changed is in no record, so the table takes this game's own value
// from before its own player's were first set (the game files'), read at
// the login and kept in the platform's storage across a plugin reload. The
// table goes to the figure once the figure is here (looked for once a second,
// with this game's own read), again when the record,
// the list or the figure's own form changes, and on an older platform not at
// all, said once.
export class PlayerGlobalsService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        this.controller.emitter.on("playerGlobalsMessage", (e) => this.onPlayerGlobalsMessage(e));
        this.controller.on("update", () => this.onUpdate());
        this.resume();
    }

    // WorldGlobalService's: the globals watched here are each player's own
    // (ADR-029's A2), so the world's stream leaves them out. JS state alone
    watched(): readonly number[] {
        return this.watch;
    }

    private onPlayerGlobalsMessage(e: ConnectionMessage<PlayerGlobalsMessage>) {
        const m = e.message;
        // another player's values: held for its figure (JS state alone), never
        // this game's own to set or to watch
        if (typeof m.actor === "number") {
            if (this.figures.size >= FIGURES_MAX && !this.figures.has(m.actor)) {
                this.figures.clear();
            }
            this.figures.set(m.actor, { recorded: m.values, given: 0, fresh: true });
            return;
        }
        this.pending = m;
    }

    private onUpdate() {
        if (this.pending) {
            const m = this.pending;
            this.pending = undefined;
            this.apply(m);
            return;
        }
        const now = Date.now();
        if (this.watch.length === 0 || now - this.lastRead < WATCH_MS) {
            return;
        }
        this.lastRead = now;
        // once a second, with the own read: a figure's table needs a list
        this.giveFigures();
        const changed: Array<{ global: number; value: number }> = [];
        for (const id of this.watch) {
            const value = this.read(id);
            if (value === undefined || value === this.last.get(id)) {
                continue;
            }
            this.last.set(id, value);
            changed.push({ global: id, value });
        }
        if (changed.length > 0) {
            this.controller.emitter.emit("sendMessage", {
                message: { t: MsgType.PlayerGlobals, watch: [], values: changed },
                reliability: "reliable",
            });
        }
    }

    // each held player's table to its figure, when the figure is here and
    // the table is new for it: a changed record or list, a figure that just
    // appeared, a figure made again under another form
    private giveFigures() {
        if (this.figures.size === 0 || this.figureExportMissing) {
            return;
        }
        if (typeof this.sp.setFigureGlobals !== "function") {
            this.figureExportMissing = true;
            logTrace(this, "setFigureGlobals unavailable on this platform; a script run here for another player reads this game's own globals");
            return;
        }
        this.figures.forEach((held, player) => {
            const figure = remoteIdToLocalId(player);
            if (!figure || (!held.fresh && held.given === figure)) {
                return;
            }
            const table = figureGlobals(this.watch, this.pristine, held.recorded);
            try {
                if (this.sp.setFigureGlobals(figure, table.globals, table.values) !== true) {
                    logError(this, "setFigureGlobals refused", table.globals.length, "globals for figure", figure.toString(16));
                    return;
                }
            } catch (e) {
                logError(this, "setFigureGlobals threw for figure", figure.toString(16), e);
                return;
            }
            held.fresh = false;
            held.given = figure;
        });
    }

    // the watched globals' values before this game's own player's are first
    // set: the game files', which another player who never changed one keeps
    private readPristine(watch: readonly number[]) {
        let read = 0;
        for (const id of watch) {
            if (this.pristine.has(id)) {
                continue;
            }
            const value = this.read(id);
            if (value !== undefined) {
                this.pristine.set(id, value);
                read++;
            }
        }
        if (read > 0) {
            this.sp.storage[PRISTINE_STORAGE_KEY] = Array.from(this.pristine.entries());
        }
    }

    private apply(m: PlayerGlobalsMessage) {
        this.readPristine(m.watch);
        for (const { global, value } of m.values) {
            const g = this.global(global);
            if (g) {
                g.setValue(value);
            }
        }
        this.watch = m.watch;
        this.sp.storage[WATCH_STORAGE_KEY] = [...m.watch];
        this.tellPlatform();
        // the list may have changed: every held figure's table is made again
        this.figures.forEach((held) => {
            held.fresh = true;
        });
        this.last = new Map();
        for (const id of this.watch) {
            const value = this.read(id);
            if (value !== undefined) {
                this.last.set(id, value);
            }
        }
        logTrace(this, "watching", this.watch.length, "globals,", m.values.length, "set from the record");
    }

    // After a plugin reload: the list the last login brought, from storage;
    // `last` stays empty so the next read reports every watched value once
    private resume() {
        const pristine: unknown = this.sp.storage[PRISTINE_STORAGE_KEY];
        if (Array.isArray(pristine)) {
            for (const pair of pristine) {
                if (Array.isArray(pair) && typeof pair[0] === "number" && typeof pair[1] === "number") {
                    this.pristine.set(pair[0], pair[1]);
                }
            }
        }
        const stored: unknown = this.sp.storage[WATCH_STORAGE_KEY];
        if (!Array.isArray(stored) || stored.length === 0) {
            return;
        }
        const list = stored.filter((id): id is number => typeof id === "number" && Number.isInteger(id) && id > 0);
        if (list.length === 0) {
            return;
        }
        this.watch = list;
        this.last = new Map();
        logTrace(this, "resumed watching", this.watch.length, "globals after a reload; a full report follows");
        this.tellPlatform();
    }

    // the watch as the platform's set of the globals each player keeps
    private tellPlatform() {
        if (this.exportMissing) {
            return;
        }
        if (typeof this.sp.setPlayerGlobals !== "function") {
            this.exportMissing = true;
            logTrace(this, "setPlayerGlobals unavailable on this platform; a relayed fragment may write this player's own globals here");
            return;
        }
        try {
            if (this.sp.setPlayerGlobals([...this.watch]) !== true) {
                logError(this, "setPlayerGlobals refused the list of", this.watch.length, "globals");
            }
        } catch (e) {
            logError(this, "setPlayerGlobals threw for the list of", this.watch.length, "globals", e);
        }
    }

    private global(id: number) {
        return this.sp.GlobalVariable.from(this.sp.Game.getFormEx(id));
    }

    private read(id: number): number | undefined {
        const g = this.global(id);
        return g ? g.getValue() : undefined;
    }

    private pending?: PlayerGlobalsMessage;
    // other players' recorded own globals by the player's server id: the
    // figure the table was last given to (0 for none) and whether it changed
    // since
    private readonly figures = new Map<number, { recorded: GlobalValue[]; given: number; fresh: boolean }>();
    // the watched globals' values from before this game's own player's were
    // first set
    private readonly pristine = new Map<number, number>();
    // an older platform without setFigureGlobals
    private figureExportMissing = false;
    private watch: number[] = [];
    // an older platform without setPlayerGlobals (rung 5)
    private exportMissing = false;
    private last = new Map<number, number>();
    private lastRead = 0;
}
