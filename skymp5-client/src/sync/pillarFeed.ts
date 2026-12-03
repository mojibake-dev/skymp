// The turns a grant feeds a puzzle pillar's script (ObjectAnimationService's
// onCellHosted). The game that takes a pillar's cell runs its script from
// then on; where that script stands on another side than the record's last
// event names, the game feeds it its own activations, each one turn, until
// it stands on the record's side. A pillar's faces are a cycle of
// PILLAR_CYCLE, so the feed is the turns from the script's side on to the
// record's, and none when the record's event names no side. A script record
// of the pillar applied on this game already put the script where its
// owner's stood, with the lever's count its turns made: such a pillar is fed
// nothing, since a turn fed on top of the record moves the script off the
// recorded side and the lever's count with it. JS state alone
export const PILLAR_CYCLE = 3;

export interface PillarFeedFacts {
  // the side this game's script stands on (ObjectAnimationService's scriptSide)
  scriptSide: number;
  // the side the record's last event names; undefined when it names none
  recordSide: number | undefined;
  // a script record of the pillar was applied on this game
  // (ObjectAnimationService's noteRecordApplied)
  recordApplied: boolean;
}

export const turnsToFeed = (f: PillarFeedFacts): number => {
  if (f.recordApplied) {
    return 0;
  }
  const target = f.recordSide ?? f.scriptSide;
  return (((target - f.scriptSide) % PILLAR_CYCLE) + PILLAR_CYCLE) % PILLAR_CYCLE;
};
