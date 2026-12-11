import { Actor, ArrestEvent, CrimeGoldEvent, EscapeEvent, Faction, ServePrisonTimeEvent } from "skyrimPlatform";
import { logLab, logTrace } from "../../logging";
import { MsgType } from "../../messages";
import { ArrestMessage } from "../messages/arrestMessage";
import { CrimeGoldMessage } from "../messages/crimeGoldMessage";
import { JailEscapeMessage } from "../messages/jailEscapeMessage";
import { JailTermMessage } from "../messages/jailTermMessage";
import { ConnectionMessage } from "../events/connectionMessage";
import { ClientListener, CombinedController, Sp } from "./clientListener";
import { LastInvService } from "./lastInvService";
import { getPcInventory } from "./remoteServer";
import { getDiff, getInventory, keepSurplus, sameStack } from "../../sync/inventory";
import { toWireInventory } from "../../sync/createdForms";
import { advanceBaseline } from "../../sync/baseline";
import { ownMoveHoldMs, ownMoveHolds } from "../../sync/ownMoves";

const TAG = "verb:jail";
// Skyrim.esm GLOB TimeScale (timeService.ts's timeScaleId)
const kTimeScaleId = 0x3a;

// This game's player's arrest is its own game's, its sentence runs on the
// shared clock, and its bounty per hold is the server's record (R0).
//
// - arrest (the platform's, from PlayerCharacter::GoToPrison's entry, a real
//   jail only, before the engine strips and moves the player; Hooks.cpp
//   PlayerGoToPrison): an Arrest with the faction and the sentence the
//   engine's own rule gives, so the server takes the strip into the
//   faction's two chests and its jail outfit as this game's. It goes at
//   once, ahead of the strip's containerChanged events, which the same
//   update queue raises after it (assumed from the queue's order, not yet
//   traced).
// - crimeGold (the platform's, after the engine changed the player's crime
//   gold for a faction): a CrimeGold with the faction's violent and
//   non-violent gold as Papyrus reads them (Faction.GetCrimeGoldViolent and
//   GetCrimeGoldNonViolent), when they differ from what this game last sent.
//   The server's own tell at a login or a release (Faction.SetCrimeGold and
//   SetCrimeGoldViolent) comes back through here: its two calls raise two
//   events, so the first may send a half-told pair for a moment, which the
//   second corrects to the values the server holds.
// - servePrisonTime (the platform's, the jail bed's serve, which never runs:
//   its time skip would be this game's alone): the sentence is waited out on
//   the shared clock, and the player is told how much of it is left from the
//   term the server holds.
// - escape (the platform's, after the engine's SetEscaping ran its escape at a
//   jail's load door): a JailEscape with the prison faction, so the server
//   ends that hold's term; this game keeps no term after it.
// - jailTermMessage (the server's JailTerm): the term as the server's record
//   holds it, its end on the shared clock, at the arrest's record, at every
//   login while it stands and once when the clock passes the end; kept whole,
//   the newest. The end is the record's, never this game's own clock at the
//   arrest: a game that did not see the arrest (a relaunch) knows it too.
//
// - the release: a served term (the server's JailTerm, kept in `term`) is
//   released by this game's own engine once this connection's login spawn has
//   settled (releaseIfServed), and never while the engine marks its player
//   escaping (out of its cell, not serving); the server gives the prisoner's
//   own belongings back when the move out leaves the jail's cell.
// - the relaunch's arrest: a term that stands at a login, on a game whose
//   engine never ran its arrest in this run (a relaunch loads the template
//   save: no prison faction, no sentence, no JailQuest), gets the engine's own
//   arrest without its strip once the login spawn has settled
//   (arrestIfRelaunched: Faction.SendPlayerToJail(false, true), 40655). The
//   engine then holds the prison faction, the sentence and JailQuest again, so
//   a walk out of the cell is its own escape (PlayerCharacter::SetEscaping,
//   40660) with the faction's escape bounty. Its Arrest reaches the server,
//   which keeps the standing term.
// - the server's clear (its JailTerm with `cleared`, the console's
//   `mp clearcrime`): the record's term and bounties are gone, and the server
//   told each hold's bounty zero and no enemy (Faction.SetCrimeGold,
//   SetCrimeGoldViolent, SetPlayerEnemy). This game drops its term as at an
//   escape, so nothing releases or re-arrests the player, and at the next
//   update runs its engine's own clear of what only it holds
//   (clearEngineCrime).
interface JailTerm {
    faction: number;
    releaseAt: number;
    served: boolean;
}

const TERM_KEY = "jailService.term";
const SPAWN_SETTLED_KEY = "jailService.spawnSettled";
const ENGINE_JAIL_KEY = "jailService.engineJail";

// What the engine's own clear needs of this game: Game.ClearPrison and the
// player's Actor
export interface EngineCrimeGame {
    clearPrison(): void;
    getPlayer(): { stopCombatAlarm(): void } | null;
}

// The engine's own clear of this game's player's prison state, which only
// this game's engine holds. Game.ClearPrison clears the prison faction and
// the sentence (its native a stub over 40709, which clears them with the
// faction's part of the crime state and the move-pending bit). The player's
// StopCombatAlarm clears the escaping mark (PlayerCharacter.h:278's
// `escaping`), assumed: its native is taken to reach
// ProcessLists::StopCombatAndAlarmOnActor (ProcessLists.h:47; 41340), whose
// call of PlayerCharacter::SetEscaping(0, 0) (40660) clears the bit, a
// static read not yet traced. What it cleared, for the lab line
export function clearEngineCrime(game: EngineCrimeGame): string {
    game.clearPrison();
    const player = game.getPlayer();
    player?.stopCombatAlarm();
    const escaping = player ? " and the escaping mark (the player's StopCombatAlarm)" : "; no player for StopCombatAlarm";
    return `the prison faction and the sentence (Game.ClearPrison)${escaping}`;
}

export class JailService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        // an older platform without the events refuses the subscription (the
        // summon service's guard); no arrest or bounty is reported then
        try {
            this.controller.on("arrest", (e) => this.onArrest(e));
            this.controller.on("crimeGold", (e) => this.onCrimeGold(e));
            this.controller.on("servePrisonTime", (e) => this.onServePrisonTime(e));
            this.controller.on("escape", (e) => this.onEscape(e));
        } catch (e) {
            logTrace(this, `the jail's events are unavailable on this platform (${e}); no arrest or bounty is reported`);
        }
        this.controller.emitter.on("jailTermMessage", (e) => this.onJailTermMessage(e));
        // a new connection (a reconnect, or another character in this game)
        // is told its own term after its login; the stored one was the
        // earlier connection's, and its spawn settles again
        this.controller.emitter.on("connectionAccepted", () => {
            this.term = undefined;
            this.spawnSettled = false;
        });
        this.controller.emitter.on("ownSpawnSettled", () => { this.spawnSettled = true; });
        this.controller.on("update", () => this.releaseIfServed());
        this.controller.on("update", () => this.arrestIfRelaunched());
        this.controller.on("update", () => this.clearIfAsked());
    }

    private onJailTermMessage(e: ConnectionMessage<JailTermMessage>): void {
        const m = e.message;
        if (m.cleared) {
            this.term = undefined;
            this.engineJail = undefined;
            this.arrestAsked = undefined;
            this.clearAsked = { faction: m.faction, said: false };
            return;
        }
        this.term = { faction: m.faction, releaseAt: m.releaseAt, served: m.served };
        logLab(TAG, `the server's term by ${m.faction.toString(16)}: ends at day ${m.releaseAt.toFixed(3)} of the shared clock${m.served ? ", served" : ""}`);
    }

    // A served term is released once this connection's own login spawn has
    // settled, so the login's re-sent move to the record's spot, inside the
    // jail, never pulls the released player back. The release is the engine's
    // own fine path with the hold's bounty and the prison state cleared first:
    // Game.ClearPrison zeroes the engine's sentence and prison faction (its
    // native is a stub over 40709), PayFine then takes the bounty's gold (none)
    // and sets the jail-move bit, and the player's queued move (40438) runs the
    // move out past the jail's door (40661). The queued move reads the
    // sentence to pick: with it still set, the same bit runs the arrest's step
    // (40656), back to the jail's marker with the loaded jail cell's forced
    // reset, so ClearPrison runs right before the fine path and nothing in
    // between. Once per term. The update's context
    private releaseIfServed(): void {
        const term = this.term;
        if (!term || !term.served || !this.spawnSettled) {
            return;
        }
        // the release is this client's own call into the engine, so it waits
        // for a dialogue the player is in to end rather than move the player
        // out of the middle of it
        if (this.sp.Ui.isMenuOpen("Dialogue Menu")) {
            return;
        }
        // a prisoner out of its cell is not serving its term: while this
        // game's engine marks its player escaping (the mark SetEscaping sets
        // at the cell door, 40660), the term is kept and nothing is released
        if (this.playerEscaping()) {
            this.sayOnce(term, `the served term by ${term.faction.toString(16)}: this game's engine marks its player escaping (out of its cell); kept, not released while the mark stands`);
            return;
        }
        // the term is kept until its release has run: a faction this game
        // does not find, or a fine call that throws, is asked again at the
        // next update (the calls are safe to repeat: two set the bounty to 0,
        // and the fine path's own runs last), its reason said once per term
        const hex = term.faction.toString(16);
        const faction = Faction.from(this.sp.Game.getFormEx(term.faction));
        if (!faction) {
            this.sayOnce(term, `the served term by ${hex}: no such faction in this game yet; kept, asked again each update`);
            return;
        }
        try {
            faction.setCrimeGold(0);
            faction.setCrimeGoldViolent(0);
            this.sp.Game.clearPrison();
            faction.playerPayCrimeGold(false, true);
        } catch (e) {
            this.sayOnce(term, `the served term by ${hex}: its release threw (${e}); kept, asked again each update`);
            return;
        }
        this.term = undefined;
        this.engineJail = undefined;
        logLab(TAG, `the term by ${hex} served at day ${term.releaseAt.toFixed(3)} of the shared clock: released through the engine's own fine path, its bounty and prison state cleared first`);
    }

    // A term that stands at this connection's login, on a game whose engine
    // has not run its arrest in this run, gets the engine's own arrest
    // without its strip (Faction.SendPlayerToJail(false, true), 40655) once
    // the login spawn has settled: it sets the prison faction and the
    // sentence, raises the JAIL story event that starts JailQuest, and queues
    // the move to the jail's marker (40438, 40656), so the engine's jail is
    // whole again on a relaunched game. Not under an open Dialogue Menu (the
    // move is a far move). Asked once per term on this client; a call that
    // fails is asked again at the next update. The update's context
    private arrestIfRelaunched(): void {
        const term = this.term;
        if (!term || term.served || !this.spawnSettled || this.engineJail === term.faction) {
            return;
        }
        const key = `${term.faction}:${term.releaseAt}`;
        if (this.arrestAsked === key || this.sp.Ui.isMenuOpen("Dialogue Menu")) {
            return;
        }
        const hex = term.faction.toString(16);
        const faction = Faction.from(this.sp.Game.getFormEx(term.faction));
        if (!faction) {
            this.sayOnce(term, `the standing term by ${hex}: no such faction in this game yet; its arrest asked again each update`);
            return;
        }
        this.arrestAsked = key;
        let asked: Promise<void>;
        try {
            asked = faction.sendPlayerToJail(false, true);
        } catch (e) {
            this.arrestAsked = undefined;
            this.sayOnce(term, `the standing term by ${hex}: its arrest threw (${e}); asked again at the next update`);
            return;
        }
        logLab(TAG, `the standing term by ${hex} ends at day ${term.releaseAt.toFixed(3)} of the shared clock and this game's engine holds no arrest: the engine's own arrest asked, without its strip`);
        Promise.resolve(asked).then(() => {
            this.engineJail = term.faction;
        }, (e) => {
            if (this.arrestAsked === key) {
                this.arrestAsked = undefined;
            }
            logLab(TAG, `the standing term by ${hex}: its arrest failed (${e}); asked again at the next update`);
        });
    }

    // The server's clear, run on this game's engine at the update after its
    // word (the update's context, as releaseIfServed makes its calls): the
    // prison state only this game's engine holds (clearEngineCrime). A call
    // that throws is asked again at the next update, its reason said once
    private clearIfAsked(): void {
        const asked = this.clearAsked;
        if (!asked) {
            return;
        }
        let cleared: string;
        try {
            cleared = clearEngineCrime(this.sp.Game);
        } catch (e) {
            if (!asked.said) {
                asked.said = true;
                logLab(TAG, `the server's clear: this game's engine clear threw (${e}); asked again each update`);
            }
            return;
        }
        this.clearAsked = undefined;
        const term = asked.faction !== 0 ? ` of the term by ${asked.faction.toString(16)}` : "";
        logLab(TAG, `the server's clear${term}: no term kept here; this game's engine cleared ${cleared}`);
    }

    // the engine's escaping mark on this game's player
    // (TESModPlatform.IsPlayerEscaping, PlayerCharacter.h:278); false on a
    // platform without the native
    private playerEscaping(): boolean {
        try {
            return this.sp.callNative("TESModPlatform", "IsPlayerEscaping", undefined) === true;
        } catch (e) {
            return false;
        }
    }

    // a release's held reason, said once per term and reason
    private sayOnce(term: JailTerm, line: string): void {
        const key = `${term.faction}:${term.releaseAt}:${line}`;
        if (this.said !== key) {
            this.said = key;
            logLab(TAG, line);
        }
    }

    // The escape this game's own engine ran (the platform's escape event,
    // raised after PlayerCharacter::SetEscaping ran its escape, fn 40660, at a
    // jail's load door, fn 17922): the server is told its prison faction
    // (JailEscape) and ends that hold's term on the record. The engine cleared
    // its prison state, so this game keeps no term and no arrest of its own
    private onEscape(e: EscapeEvent): void {
        const message: JailEscapeMessage = {
            t: MsgType.JailEscape,
            faction: e.factionId,
        };
        this.controller.emitter.emit("sendMessage", { message, reliability: "reliable" });
        this.term = undefined;
        this.engineJail = undefined;
        this.arrestAsked = undefined;
        logLab(TAG, `escaped from ${e.factionId.toString(16)} by this game's own engine: JailEscape sent, no term kept here`);
    }

    private onArrest(e: ArrestEvent): void {
        this.engineJail = e.factionId;
        const outfit = this.arrestOutfit();
        const message: ArrestMessage = {
            t: MsgType.Arrest,
            faction: e.factionId,
            days: e.days,
            ...(outfit.length > 0 ? { outfit } : {}),
        };
        this.controller.emitter.emit("sendMessage", { message, reliability: "reliable" });
        logLab(TAG, `arrested by ${e.factionId.toString(16)} for ${e.days} day(s): Arrest sent, its outfit ${outfit.length > 0 ? outfit.map((o) => `${o.count} of ${o.item.toString(16)}`).join(", ") : "none"}`);
    }

    // The jail outfit the engine put on the player in this arrest: GoToPrison
    // strips (40746) and then adds the faction's JOUT items
    // (InventoryChanges::InitOutfitItems, 16072, through 16155) before it
    // returns, an inventory add that raises no container event, so the
    // arrest's event finds them as the player's gains against the record, the
    // strip's moves being losses (assumed: the update that runs this event
    // does not run while GoToPrison runs on its Papyrus thread, so the outfit
    // is in by then; an arrest reported with no outfit while its game wears
    // the rags would say otherwise). Each base once, its count summed. The
    // baseline takes them in, so no later container event reports them, and
    // the player's record apply keeps them as the engine holds them until the
    // server's echo (sync/ownMoves.ts)
    private arrestOutfit(): { item: number; count: number }[] {
        const lastInv = this.controller.lookupListener(LastInvService);
        const record = lastInv?.lastInv ?? getPcInventory();
        const player = this.sp.Game.getPlayer();
        if (!record || !Array.isArray(record.entries) || !player) {
            return [];
        }
        const gains = getDiff(record, toWireInventory(getInventory(player as Actor)), false).entries
            .filter((entry) => entry.count < 0);
        const outfit = new Map<number, number>();
        gains.forEach((entry) => outfit.set(entry.baseId, (outfit.get(entry.baseId) ?? 0) - entry.count));
        const until = Date.now() + ownMoveHoldMs;
        outfit.forEach((_count, item) => ownMoveHolds.hold(0x14, item, keepSurplus, until));
        lastInv.lastInv = { entries: advanceBaseline(record.entries, gains, sameStack) };
        const items: { item: number; count: number }[] = [];
        outfit.forEach((count, item) => items.push({ item, count }));
        return items;
    }

    private onCrimeGold(e: CrimeGoldEvent): void {
        const faction = Faction.from(e.faction);
        if (!faction) {
            return;
        }
        const violent = Math.max(0, Math.floor(faction.getCrimeGoldViolent()));
        const nonViolent = Math.max(0, Math.floor(faction.getCrimeGoldNonViolent()));
        // the engine's fine (PayFine) carries the gold it took from the
        // player, which the engine removes with no destination container, so
        // the record pays it too (the platform's crimeGold event, paidGold)
        const paidGold = Math.max(0, Math.floor(e.paidGold ?? 0));
        const last = this.sent.get(e.factionId);
        if (paidGold === 0 && last && last.violent === violent && last.nonViolent === nonViolent) {
            return;
        }
        this.sent.set(e.factionId, { violent, nonViolent });
        const message: CrimeGoldMessage = {
            t: MsgType.CrimeGold,
            faction: e.factionId,
            violent,
            nonViolent,
            ...(paidGold > 0 ? { paidGold } : {}),
        };
        this.controller.emitter.emit("sendMessage", { message, reliability: "reliable" });
        logLab(TAG, `bounty in ${e.factionId.toString(16)}: ${violent} violent, ${nonViolent} non-violent${paidGold > 0 ? `, ${paidGold} gold paid` : ""}; CrimeGold sent`);
    }

    private onServePrisonTime(e: ServePrisonTimeEvent): void {
        // the record's end on the shared clock, which sets this game's clock
        const term = this.term;
        const left = term === undefined || term.served ? undefined : term.releaseAt - this.sp.Utility.getCurrentGameTime();
        if (left !== undefined && left > 0) {
            const hours = Math.ceil(left * 24);
            this.sp.Debug.notification(`Your sentence is served in time, not in sleep: about ${hours} hour(s)${this.realTimeOf(left)} left`);
        } else {
            this.sp.Debug.notification("Your sentence is served in time, not in sleep");
        }
        logLab(TAG, `the bed's serve of ${e.days} day(s) for ${e.factionId.toString(16)} asked and not run (ADR-079.2)`);
    }

    // " (about N minutes)" for `days` of game time at this game's TimeScale
    // (the global 0x3a, game seconds per real second, which TimeService sets
    // from the server's SetGameTime, so the server's rate, never a constant);
    // "" when the global reads no rate
    private realTimeOf(days: number): string {
        const timeScale = this.sp.GlobalVariable.from(this.sp.Game.getFormEx(kTimeScaleId))?.getValue() ?? 0;
        if (!(timeScale > 0)) {
            return "";
        }
        const minutes = Math.ceil((days * 24 * 60) / timeScale);
        return minutes >= 120 ? ` (about ${Math.round(minutes / 60)} real hours)` : ` (about ${minutes} real minute(s))`;
    }

    // the last held reason releaseIfServed said (sayOnce)
    // the term whose relaunch arrest this client asked (arrestIfRelaunched)
    private arrestAsked: string | undefined = undefined;
    private said: string | undefined = undefined;
    // the server's clear not yet run on this game's engine (clearIfAsked): the
    // faction of the term that stood (0 for none), and whether a failed run
    // was said
    private clearAsked: { faction: number; said: boolean } | undefined = undefined;
    // the bounty per faction last sent, so each change goes once
    private sent = new Map<number, { violent: number; nonViolent: number }>();
    // this game's player's jail term as the server's record holds it (the
    // newest JailTerm), whole; none before the first word or once the term's
    // release has run here. Kept in the platform's storage, which a hot reload
    // of the client keeps: the connection stays, so the server's one tell of
    // it per connection does not come again
    get term(): JailTerm | undefined {
        return this.sp.storage[TERM_KEY] as JailTerm | undefined;
    }
    set term(term: JailTerm | undefined) {
        this.sp.storage[TERM_KEY] = term;
    }
    // this connection's own login spawn has put the player at the record's
    // spot (RemoteServer's ownSpawnSettled); in the storage too, since a
    // reload runs no login spawn again
    private get spawnSettled(): boolean {
        return this.sp.storage[SPAWN_SETTLED_KEY] === true;
    }
    private set spawnSettled(settled: boolean) {
        this.sp.storage[SPAWN_SETTLED_KEY] = settled;
    }
    // the faction whose arrest this game's own engine ran in this run (its
    // GoToPrison's arrest event), until this game releases it; in the
    // storage, which lives as long as the game: a reload and a reconnect keep
    // it, a relaunch starts with none
    private get engineJail(): number | undefined {
        return this.sp.storage[ENGINE_JAIL_KEY] as number | undefined;
    }
    private set engineJail(faction: number | undefined) {
        this.sp.storage[ENGINE_JAIL_KEY] = faction;
    }
}
