// The turns a grant feeds a puzzle pillar's script (ObjectAnimationService's
// onCellHosted). The game that takes a pillar's cell runs its script from
// then on; where that script stands on another side than the record's last
// event names, the game feeds it its own activations, each one turn, until
// it stands on the record's side. A pillar's faces are a cycle of
// PILLAR_CYCLE, so the feed is the turns from the script's side on to the
// record's, and none when the record's event names no side. JS state alone
export const PILLAR_CYCLE = 3;

export interface PillarFeedFacts {
  // the side this game's script stands on (ObjectAnimationService's scriptSide)
  scriptSide: number;
  // the side the record's last event names; undefined when it names none
  recordSide: number | undefined;
  // a script record of the pillar was applied on this game; not read
  recordApplied: boolean;
}

export const turnsToFeed = (f: PillarFeedFacts): number => {
  const target = f.recordSide ?? f.scriptSide;
  return (((target - f.scriptSide) % PILLAR_CYCLE) + PILLAR_CYCLE) % PILLAR_CYCLE;
};
