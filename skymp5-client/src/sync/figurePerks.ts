import { FIRST_SKILL_AV, SKILL_NAMES } from "./actorvalues";

// Another player's figure holds that player's perks and skills on this game
// (ADR-094). The server sends a player's PerkState and ActorValues, named by
// its server id (`actor`), to each game that shows its figure, at the
// figure's sight and at each change; a message naming no player is this
// game's own (PerkService, ActorValuesService). The figure takes the perk
// list through the platform's setFigurePerks (its entries put on the figure by
// the engine's own ApplyPerkEntry, its HasPerk answered from the list) and its
// eighteen skills' bases through Actor.SetActorValue. The entries live in the
// figure's process, which its base rebuilds at a load, so the list goes on
// afresh at each 3D load and at each making (a new local id); between, a
// change goes on as itself. A figure made anew or gone hands its old id back
// to the engine ([] there), since another actor can take that id later; an id
// another player's figure holds on the same pass is never handed back. JS
// state alone; FigurePerksService makes the calls.

// one player's figure as this game sees it on a pass: its local id (0 when
// this game holds none) and whether its 3D is loaded
export interface Sighting {
    player: number;
    figure: number;
    loaded: boolean;
}

// what a pass does: an old id handed back to the engine, or a player's state
// given to its figure (each part undefined when it has nothing to give)
export type FigureAct =
    | { kind: "drop"; figure: number }
    | {
          kind: "give";
          player: number;
          figure: number;
          perks: number[] | undefined;
          fresh: boolean;
          skills: [string, number][] | undefined;
      };

// the player a message names, when it is another player's
export const namedPlayer = (m: { actor?: number | null }): number | undefined =>
    typeof m.actor === "number" ? m.actor : undefined;

// a record's eighteen skills' bases, by name; the rest of the record is not a
// figure's
export const skillBases = (bases: { av: number; base: number }[]): [string, number][] => {
    const out: [string, number][] = [];
    bases.forEach((b) => {
        const name = SKILL_NAMES[b.av - FIRST_SKILL_AV];
        if (b.av >= FIRST_SKILL_AV && name !== undefined) {
            out.push([name, b.base]);
        }
    });
    return out;
};

export class FigureHoldings {
    private perks = new Map<number, number[]>();
    private skills = new Map<number, [string, number][]>();
    private perksOwed = new Set<number>();
    private skillsOwed = new Set<number>();
    // the figure each player's state went to last while loaded, 0 once it
    // was seen unloaded or gone
    private at = new Map<number, number>();
    // the figure the platform holds each player's perks for, until handed back
    private holder = new Map<number, number>();

    setPerks(player: number, perks: number[]): void {
        this.perks.set(player, perks.slice());
        this.perksOwed.add(player);
    }

    setSkills(player: number, skills: [string, number][]): void {
        this.skills.set(player, skills);
        this.skillsOwed.add(player);
    }

    // the players whose state this game holds
    players(): number[] {
        const out: number[] = [];
        this.perks.forEach((_perks, player) => out.push(player));
        this.skills.forEach((_skills, player) => {
            if (!this.perks.has(player)) {
                out.push(player);
            }
        });
        return out;
    }

    // what to do now for the figures seen, every hand-back before every give
    pass(sightings: Sighting[]): FigureAct[] {
        const inUse = new Set<number>();
        sightings.forEach((s) => {
            if (s.figure) {
                inUse.add(s.figure);
            }
        });
        const drops: FigureAct[] = [];
        const gives: FigureAct[] = [];
        sightings.forEach(({ player, figure, loaded }) => {
            const holder = this.holder.get(player);
            if (holder !== undefined && holder !== figure) {
                this.holder.delete(player);
                if (!inUse.has(holder)) {
                    drops.push({ kind: "drop", figure: holder });
                }
            }
            if (!figure || !loaded) {
                this.at.set(player, 0);
                return;
            }
            const fresh = this.at.get(player) !== figure;
            const perks = fresh || this.perksOwed.has(player) ? this.perks.get(player) : undefined;
            const skills = fresh || this.skillsOwed.has(player) ? this.skills.get(player) : undefined;
            if (perks !== undefined || skills !== undefined) {
                gives.push({ kind: "give", player, figure, perks, fresh, skills });
            }
        });
        return drops.concat(gives);
    }

    // a give went on
    given(player: number, figure: number): void {
        this.at.set(player, figure);
        this.holder.set(player, figure);
        this.perksOwed.delete(player);
        this.skillsOwed.delete(player);
    }
}
