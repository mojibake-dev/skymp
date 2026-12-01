// Another player's figure holds that player's perks and skills on this game (ADR-094).

// one player's figure as this game sees it on a pass: its local id (0 when this game holds none) and whether its 3D
// is loaded
export interface Sighting {
    player: number;
    figure: number;
    loaded: boolean;
}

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

export const namedPlayer = (_m: { actor?: number | null }): number | undefined => undefined;

export const skillBases = (_bases: { av: number; base: number }[]): [string, number][] => [];

export class FigureHoldings {
    setPerks(_player: number, _perks: number[]): void {}

    setSkills(_player: number, _skills: [string, number][]): void {}

    players(): number[] {
        return [];
    }

    pass(_sightings: Sighting[]): FigureAct[] {
        return [];
    }

    given(_player: number, _figure: number): void {}
}
