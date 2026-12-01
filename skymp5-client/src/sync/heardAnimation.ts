// An animation event this game's own player's graph raised for a script another game runs (the platform's
// heardAnimation: the Papyrus event gate blanks an OnAnimationEvent on a world object whose cell this game does not
// host). That object's script, on the cell's host, registered for the event on this player: a mining furniture's
// script waits for "AddToInventory" to give the ore and for "IdleFurnitureExit" to let go. The host's copy of this
// player raises neither, so this game tells the server each one it hears. JS state alone
export interface Heard {
  refrId: number;
  event: string;
}

// the heard events held for one update
export const HEARD_MAX = 16;

// the wire's cap on an animation event's name (wire-schema cap::ANIM_EVENT)
const NAME_MAX = 128;
const PLAYER_ID = 0x14;
const LAST_GAME_FILE_ID = 0xfeffffff;

// what this game tells the server of a heard event (ObjectAnimation's fields, with the heard mark), by the
// reference's id as the server names it; undefined for one it tells nobody: no reference of a game file, or no name
// the wire carries
export const heardReport = (heard: { refrId?: unknown; event?: unknown }, remoteId: (localId: number) => number): { refr: number; event: string; heard: true } | undefined => {
  const { refrId, event } = heard;
  if (typeof refrId !== "number" || !Number.isInteger(refrId) || refrId <= 0 || refrId === PLAYER_ID || refrId > LAST_GAME_FILE_ID) {
    return undefined;
  }
  if (typeof event !== "string" || event === "" || event.length > NAME_MAX) {
    return undefined;
  }
  const refr = remoteId(refrId);
  return refr > 0 ? { refr, event, heard: true } : undefined;
};
