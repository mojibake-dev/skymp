// The books client half. A world book whose Book
// Menu this game opened on the server's open reply is decided at the menu's
// close by two facts read from the engine (RemoteServer's book branch,
// services/services/remoteServer.ts): the reference gone from the world and
// the player holding more of its base than before the open. Two loops would
// erase them first: the player inventory apply (remoteServer.ts, every 5 s)
// takes back a copy the server's record does not hold, and a form view's
// harvested apply (modelApplyUtils.ts, every 666 ms) enables an item the
// record does not count as taken (a book held open 10 s meets
// both). So an open book holds its base against the first (the engine's
// surplus kept, inventory.ts keepSurplus) and its reference against the
// second, from the open until its close is decided, and after a Take for the
// server's echo of the pickup (its SetInventory and the harvested word), one
// hold a book. JS state alone, read by the two loops.
export interface BookHold {
  baseId: number;
  until: number;
  // why it holds, for the view's line
  why: string;
  // the view's line for this hold, once
  viewLogged: boolean;
}

// by the reference's local id; bounded, the oldest hold going first (the map
// keeps insertion order)
const holds = new Map<number, BookHold>();
const holdsMax = 16;

// how long a world item's pickup holds its reference and base: from the
// player's activation, through the server's grant and the engine's take, to
// the server's echo of the record (the grant lasts as long)
export const PICKUP_HOLD_MS = 10000;
export const holdBook = (localId: number, baseId: number, until: number, why: string): void => {
  holds.delete(localId);
  if (holds.size >= holdsMax) {
    const oldest = holds.keys().next();
    if (!oldest.done) {
      holds.delete(oldest.value);
    }
  }
  holds.set(localId, { baseId, until, why, viewLogged: false });
};

export const releaseBook = (localId: number): void => {
  holds.delete(localId);
};

// the reference's hold still running at `now`, a lapsed one dropped
export const bookHeld = (localId: number, now: number): BookHold | undefined => {
  const held = holds.get(localId);
  if (held !== undefined && held.until <= now) {
    holds.delete(localId);
    return undefined;
  }
  return held;
};

// the bases of the holds still running at `now`, the lapsed ones dropped
export const heldBookBases = (now: number): number[] => {
  const bases: number[] = [];
  holds.forEach((held, localId) => {
    if (held.until <= now) {
      holds.delete(localId);
      return;
    }
    bases.push(held.baseId);
  });
  return bases;
};
// a player's activation of a game-file item, asked of the server and not yet
// granted: its reference and base, read in the activation's own game context,
// and when it was asked; bounded, the oldest going first
const asked = new Map<number, { baseId: number; at: number }>();
const askedMax = 16;
export const notePickupAsked = (localId: number, baseId: number, now: number): void => {
  asked.delete(localId);
  if (asked.size >= askedMax) {
    const oldest = asked.keys().next();
    if (!oldest.done) {
      asked.delete(oldest.value);
    }
  }
  asked.set(localId, { baseId, at: now });
};

// the server's grant of `localId` to this game (its Activate(player, true)
// snippet, JS state alone): the asked pickup becomes a hold of its reference
// for PICKUP_HOLD_MS; false when nothing was asked of it or the ask lapsed,
// so a refused activation never holds
export const grantPickup = (localId: number, now: number): boolean => {
  const ask = asked.get(localId);
  asked.delete(localId);
  if (ask === undefined || now - ask.at > PICKUP_HOLD_MS) {
    return false;
  }
  holdBook(localId, ask.baseId, now + PICKUP_HOLD_MS, "its pickup's grant");
  return true;
};

// the one entry a pickup reports out of the player's inventory difference
// (the record less the game: a gain is a negative count): the gain of the
// stack the engine added (its base, or `same`, the caller's match of that
// stack: a created form's definition too), counted as that add at most;
// undefined for none. Every other difference is left to its own path
export const pickupTakeEntry = <E extends { baseId: number; count: number }>(
  diff: E[],
  baseId: number,
  numItems: number,
  same: (e: E) => boolean = (e) => e.baseId === baseId,
): E | undefined => {
  const entry = diff.find((e) => same(e) && e.count < 0);
  if (entry === undefined) {
    return undefined;
  }
  const count = Math.min(-entry.count, Math.max(1, Math.floor(numItems)));
  return { ...entry, count: -count };
};

// the move one container event of the engine's reports (the platform's
// containerChanged, CommonLibSSE-NG TESContainerChangedEvent: one stack, its
// base and count, between two containers): its base and count the event's,
// put (out of the player, positive) or taken (into it, negative), the
// stack's extras from the player's difference against the record for that
// base on the same side, a stack whose count is the event's own first; with
// no such difference, the base alone
export const eventMove = <E extends { baseId: number; count: number }>(
  diff: E[],
  base: E,
  numItems: number,
  put: boolean,
  same: (e: E) => boolean = (e) => e.baseId === base.baseId,
): E => {
  const n = Math.max(1, Math.floor(numItems));
  const side = diff.filter((e) => same(e) && (put ? e.count > 0 : e.count < 0));
  const stack = side.find((e) => Math.abs(e.count) === n) ?? side[0];
  return { ...(stack ?? base), count: put ? n : -n };
};

// the take a pickup reports (the platform's pickUpObject event): the base
// and count the player's inventory gained and the owner the engine marked
// the stack with (0 for none), with the stack's other extras taken from the
// player's inventory difference against the record when it holds a gain of
// that base (pickupTakeEntry); a positive count, the event's
export const pickupTake = <E extends { baseId: number; count: number; ownerId?: number }>(
  diff: E[],
  e: Partial<E> & { baseId: number; count: number; ownerId: number },
  same?: (x: E) => boolean,
): E | { baseId: number; count: number; ownerId?: number } => {
  const gain = pickupTakeEntry(diff, e.baseId, e.count, same);
  // with no gain to take its extras from, the stack as the caller named it
  // (a created form's definition kept), its owner set below
  const { ownerId: _owner, ...named } = e;
  const take: { baseId: number; count: number; ownerId?: number } = gain !== undefined
    ? { ...gain, count: e.count }
    : { ...named, count: e.count };
  if (e.ownerId) {
    take.ownerId = e.ownerId;
  }
  return take;
};
