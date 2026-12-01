// Another player's own globals as this game holds them for its figure. A player's own global (a shout's count of words
// found, a progress value) is that player's: each game's engine keeps one value of it, its own player's. The server
// sends a player's recorded values to every game that sees its figure (PlayerGlobals with `actor`), and a script this
// game runs for that player reads them from the platform (setFigureGlobals) in place of this game's own. A value the
// player never changed is in no record: it is the game files', which this game read from its own global before its
// own player's values were set. JS state alone
export interface GlobalValue {
  global: number;
  value: number;
}

export interface FigureGlobals {
  globals: number[];
  values: number[];
}

// the table for one figure: for each global the players keep (`watch`, in its order), the player's recorded value,
// else this game's pristine value; a global with neither is left out, and the platform then answers nothing for it
export const figureGlobals = (
  watch: readonly number[],
  pristine: ReadonlyMap<number, number>,
  recorded: readonly GlobalValue[],
): FigureGlobals => {
  const record = new Map<number, number>();
  for (const { global, value } of recorded) {
    record.set(global, value);
  }
  const out: FigureGlobals = { globals: [], values: [] };
  for (const id of watch) {
    const value = record.has(id) ? record.get(id) : pristine.get(id);
    if (value !== undefined) {
      out.globals.push(id);
      out.values.push(value);
    }
  }
  return out;
};
