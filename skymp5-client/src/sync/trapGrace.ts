// Whether a live destroyed record of a trap family reference waits before this game sets the flag
// (TrapResultService's FIRE_GRACE_MS), so this game's own copy can fire first for what it saw. JS state alone.

// what the platform's getTrapRole says of the reference: a trigger (a script reaching TrapTriggerBase), and
// whether its class is one the presser rule's exempt list names
export interface TrapGraceRole {
  trigger: boolean;
  exempt: boolean;
}

let presserRuleOn = false;

// ActivationService's answer to the client setting triggerPresser, as the platform took it
export const setPresserRule = (on: boolean): void => {
  presserRuleOn = on;
};

export const presserRule = (): boolean => presserRuleOn;

// whether the record's destroyed flag waits for this game's own copy; a reference the platform could not
// read keeps the wait
export const destroyedWaitsForOwnCopy = (
  presser: boolean,
  role: TrapGraceRole | null,
): boolean => {
  void presser;
  void role;
  return true;
};
