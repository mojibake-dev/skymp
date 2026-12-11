// A door's reset goes to the head of the script call queue
// (ScriptCallService.noteRecord), ahead of the cell's other resets. A cell's
// reset pass resets every reference at once (a jail's six hundred in one
// pass), each reset a record call through the record bucket (32 a second
// after a burst of 128, the server's record budget), queued in the engine's
// order; a door late in that order reached the server seconds after the
// pass, and a guest's game showed the server's stale lock on it until then.

// whether a record call goes to the head of the queue: a door's reset
export const resetGoesFirst = (family: string, baseType: number | undefined, doorType: number): boolean =>
  family === "reset" && baseType !== undefined && baseType === doorType;

// where a call that goes first is put: after the calls already ahead, before
// every other, so the doors keep the engine's order among themselves
export const firstSlot = (queue: ReadonlyArray<{ first?: boolean }>): number => {
  const i = queue.findIndex((e) => !e.first);
  return i === -1 ? queue.length : i;
};
