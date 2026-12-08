// A weapon's equip slot judged against the engine's default hand slots, the
// right-, left- and either-hand slots its default object record names (DOBJ
// keys RHEQ, LHEQ and EHEQ). The both-hands slot is no default object: it is
// the slot whose parents are the right and left hands and that takes them all
// (BGSEquipSlot's kUseAllParents, include/RE/B/BGSEquipSlot.h:19). The
// either-hand slot has the same two parents and takes one, and Papyrus reads
// no slot's flags, so the both-hands slot is the two hands' child that is not
// the either-hand slot.

export interface HandSlots {
  right: number;
  left: number;
  either: number;
}

export interface SlotRead {
  id: number;
  parents: number[];
}

export const isBothHandsSlot = (slot: SlotRead | null, hands: HandSlots | null): boolean => {
  if (!slot || !hands || !hands.right || !hands.left || hands.right === hands.left) {
    return false;
  }
  const parents = new Set(slot.parents);
  return slot.parents.length === 2 && parents.has(hands.right) && parents.has(hands.left) &&
    slot.id !== hands.either;
};
