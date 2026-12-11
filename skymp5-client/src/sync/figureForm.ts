// Another player's figure in the world model: a server-made id with no base,
// the players' base 0x7 or the message's 0 (a player's CreateActor carries no
// base), and not this game's own clone. A server-made NPC's copy has its NPC
// base; an actor from the game files has its own id.
export interface FigureFormFacts {
  refrId?: number;
  baseId?: number;
  isMyClone?: boolean;
}

export const isFigureForm = (f: FigureFormFacts): boolean =>
  typeof f.refrId === "number" && f.refrId >= 0xff000000 && f.isMyClone !== true && (!f.baseId || f.baseId === 0x7);
