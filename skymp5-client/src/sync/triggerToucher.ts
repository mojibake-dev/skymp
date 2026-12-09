// ADR-063's toucher over the presser rule's triggers, the client's half. The
// platform's gate (setTriggerToucher, TriggerTouch.h) holds this game's entry
// on a trap family trigger it does not hold and tells the claim to send; on
// one it holds it runs every body's entry and leave and tells the release at
// the last leave. The server's word on the trigger (PropOwner) goes back to
// the platform (TESModPlatform.TriggerWord), whose answer may ask a claim
// again or the release.

// PropClaim's touch for a trigger this game's player entered, and for that
// trigger emptied on this game (wire-rules props touch::TRIGGER and
// TRIGGER_EMPTY)
export const TOUCH_TRIGGER = 4;
export const TOUCH_TRIGGER_EMPTY = 5;

export interface ToucherTell {
  claim?: boolean;
  emptied?: boolean;
}

// the touch a triggerEntry tell asks for, or null for an entry the presser
// rule tells as before
export const touchOfTell = (e: ToucherTell): number | null =>
  e.claim === true ? TOUCH_TRIGGER : e.emptied === true ? TOUCH_TRIGGER_EMPTY : null;

// the word TriggerWord takes: 0 it names this game's player, 1 another
// player, 2 nobody (player 0, the cell host's by default)
export const wordOf = (player: number, myId: number): 0 | 1 | 2 =>
  player === 0 ? 2 : player === myId ? 0 : 1;

// the touches TriggerWord's answer asks for (a JSON string): a reclaim asks
// a claim, emptied the release; nothing for an answer not applied or
// unreadable
export const touchesOfAnswer = (raw: unknown): number[] => {
  if (typeof raw !== "string") {
    return [];
  }
  let answer: unknown;
  try {
    answer = JSON.parse(raw);
  } catch {
    return [];
  }
  if (answer === null || typeof answer !== "object") {
    return [];
  }
  const a = answer as { applied?: unknown; reclaim?: unknown; emptied?: unknown };
  if (a.applied !== true) {
    return [];
  }
  const touches: number[] = [];
  if (a.reclaim === true) {
    touches.push(TOUCH_TRIGGER);
  }
  if (a.emptied === true) {
    touches.push(TOUCH_TRIGGER_EMPTY);
  }
  return touches;
};
