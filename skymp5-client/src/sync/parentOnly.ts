// ADR-062 (a door's open state is the server's, applied on every seat): a reference its record lets only its
// activation parents activate. The engine's TESObjectREFR::ActivateRef (Address Library 19796) admits an activator of
// a reference whose ExtraActivateRef carries the parent-only flag only when that activator is one of its parents
// (11794 reads the flag, 11789 looks the activator up among the parents), so ObjectReference.SetOpen, which
// activates with no activator, never moves such a door, and no player's press reaches it. Skyrim Platform's
// getActivateParents reads the flag and the parents from the engine; nothing here names a door or a lever.

export interface ActivateParents {
  parentOnly: boolean;
  parents: number[];
}

// Skyrim Platform's open states: 0 none, 1 open, 2 opening, 3 closed, 4 closing
const OPEN = 1;
const OPENING = 2;

// a reference the engine lets only its parents activate: the activation block guards nothing on it, since no
// player's activation reaches it, and its parent's own activation on the game that runs the parent must
export const isParentOnly = (link: ActivateParents | null): boolean => link?.parentOnly === true;

// the parent a parent-only reference is activated with so its open state comes to the server's isOpen, or null
// when it needs none: a reference SetOpen moves (no parent-only flag), one already open or opening for an open
// isOpen (closed or closing for a shut one), or one with no parent that resolves on this game
export const parentToOpenWith = (link: ActivateParents | null, openState: number, isOpen: boolean): number | null => {
  if (!isParentOnly(link)) {
    return null;
  }
  const openOrOpening = openState === OPEN || openState === OPENING;
  if (openOrOpening === isOpen) {
    return null;
  }
  return link!.parents.length > 0 ? link!.parents[0] : null;
};

let unavailableSaid = false;

// the platform's read of a reference's parents; a platform without the export (an older dist) answers null, said once
export const activateParentsOf = (
  formId: number,
  read: (formId: number) => ActivateParents | null,
  log: (line: string) => void,
): ActivateParents | null => {
  try {
    return read(formId) ?? null;
  } catch (e) {
    if (!unavailableSaid) {
      unavailableSaid = true;
      log(`getActivateParents unavailable on this platform: ${e}`);
    }
    return null;
  }
};
