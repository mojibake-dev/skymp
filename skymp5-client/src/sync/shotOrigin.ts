export type OriginSource = "launch" | "flight" | "none";

export interface Point {
    x: number;
    y: number;
    z: number;
}

export const shotOriginLine = (_ammo: number, _source: OriginSource, _origin: Point | null, _player: Point | null): string => "";
