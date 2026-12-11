// A door's reset goes to the head of the script call queue
// (ScriptCallService.doorsFirst), ahead of the cell's other resets. A cell's
// reset pass resets every reference at once (a jail's six hundred in one
// pass), each reset a record call through the record bucket (32 a second
// after a burst of 128, the server's record budget), queued in the engine's
// order; a door late in that order reached the server seconds after the
// pass, and a guest's game showed the server's stale lock on it until then.
// Which reset is a door's is read at the update (ScriptCallService.flush):
// the platform's batch event allows no game call, and a throw there loses
// the whole batch.

// whether a record call goes to the head of the queue: a door's reset
export const resetGoesFirst = (family: string, baseType: number | undefined, doorType: number): boolean =>
  family === "reset" && baseType !== undefined && baseType === doorType;

// the queue with the calls that go first ahead of every other, each side in
// its own order, so the doors keep the engine's order among themselves
export const headFirst = <T extends { first?: boolean }>(queue: T[]): T[] =>
  queue.filter((e) => e.first).concat(queue.filter((e) => !e.first));
