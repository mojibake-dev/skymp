// The native SendEvent gate's server references (Skyrim Platform's ServerRefs.h, fed through setServerReference): a
// local reference at or above 0xff000000 that a view holds is one the server sent, so its scripts are no placement of
// this game's own engine. One this game's engine placed that no view holds, a cast's marker or an explosion's bolt, is
// this game's (ADR-063), and the gate passes its scripts' events here whatever their class. A view's change of its
// local reference marks the new one and clears the old; a game-file reference is never marked, since the gate's rule
// reads runtime ids alone.
const kRuntimeIds = 0xff000000;

export const serverRefChanges = (prev: number, next: number): Array<[number, boolean]> => {
  if (prev === next) {
    return [];
  }
  const out: Array<[number, boolean]> = [];
  if (prev >= kRuntimeIds) {
    out.push([prev, false]);
  }
  if (next >= kRuntimeIds) {
    out.push([next, true]);
  }
  return out;
};
