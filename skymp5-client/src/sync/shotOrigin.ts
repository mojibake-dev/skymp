// A player's bow shot as the lab reads its origin: the event that gave it
// (the engine's launch, Projectile::Launch's LaunchData, or the arrow's first
// flight update when no launch was seen), where it is, and how far from this
// game's player it left. The server refuses a launch farther than its bound
// from where it has the shooter (E_SHOT_ORIGIN, kMaxLaunchOffsetUnits), so a
// refused shot's line says whether the origin or the shooter's place was off.
export type OriginSource = "launch" | "flight" | "none";

export interface Point {
    x: number;
    y: number;
    z: number;
}

const place = (p: Point) => `(${p.x.toFixed(0)}, ${p.y.toFixed(0)}, ${p.z.toFixed(0)})`;

export const shotOriginLine = (ammo: number, source: OriginSource, origin: Point | null, player: Point | null): string => {
    const who = player ? `the player at ${place(player)}` : "the player not read";
    if (source === "none" || !origin) {
        return `shot of ${ammo.toString(16)} with no launch; ${who}`;
    }
    const off = player
        ? `, ${Math.hypot(origin.x - player.x, origin.y - player.y, origin.z - player.z).toFixed(0)} units from ${who}`
        : `; ${who}`;
    return `shot of ${ammo.toString(16)} from the ${source} at ${place(origin)}${off}`;
};
