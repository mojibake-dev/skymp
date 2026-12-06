// Whether a live destroyed record of a trap family reference waits before this game sets the flag
// (TrapResultService's FIRE_GRACE_MS), so this game's own copy can fire first for what it saw. JS state alone.

// what the platform's getTrapRole says of the reference: a trigger (a script reaching TrapTriggerBase), and
// whether its class is one the presser rule's exempt list names
export interface TrapGraceRole {
  trigger?: boolean;
  exempt?: boolean;
}

let presserRuleOn = false;

// ActivationService's answer to the client setting triggerPresser, as the platform took it
export const setPresserRule = (on: boolean): void => {
  presserRuleOn = on;
};

export const presserRule = (): boolean => presserRuleOn;

// whether the record's destroyed flag waits for this game's own copy: it may still fire where every seat fires the
// family itself (the presser rule off, or a class the exempt list names) and for a family reference that is no trigger
// (a later link each seat fires); under the presser rule a trigger fires only on the game whose player set it off, so
// another game's copy never fires and the record applies at once. A reference the platform could not read, or a
// platform that does not say trigger, keeps the wait
export const destroyedWaitsForOwnCopy = (
  presser: boolean,
  role: TrapGraceRole | null,
): boolean =>
  !presser || role === null || role.trigger !== true || role.exempt === true;
