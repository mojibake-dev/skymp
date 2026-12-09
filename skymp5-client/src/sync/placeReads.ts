// The game reads a world root's place is named by (ADR-063; sync/questActing reportPlace holds the rule): the root
// frame's self as this game holds it, and the cell this game's own player stands in. A world-caused stage report
// (QuestStageService) and a scene's own fragment's call of a row that renders on its player's screen
// (ScriptCallService's place call) name their place by the one rule over these two reads. Each read answers none for
// a failed read, so a report goes without a place rather than not at all.

import type { Sp } from "../services/services/clientListener";
import type { RootSelfRead } from "./questActing";

// a root frame's self as this game holds it: whether it is a placed reference and its parent cell's form id, its
// form type, and whether the platform named it a scene's line (a topic info whose topic is a scene's, a read of the
// topic's type only the platform makes); none for no self, a form this game does not hold or a failed read
export const rootSelfRead = (sp: Sp, formId: number, sceneLine: boolean): RootSelfRead | undefined => {
  if (formId === 0) {
    return undefined;
  }
  try {
    const form = sp.Game.getFormEx(formId);
    if (!form) {
      return undefined;
    }
    const ref = sp.ObjectReference.from(form);
    const cell = ref ? ref.getParentCell() : null;
    return { placed: ref !== null, cell: cell ? cell.getFormID() >>> 0 : 0, formType: form.getType(), sceneLine };
  } catch (err) {
    return undefined;
  }
};

// the cell this game's own player stands in; 0 for none or a failed read
export const playerCellRead = (sp: Sp): number => {
  try {
    const cell = sp.Game.getPlayer()?.getParentCell();
    return cell ? cell.getFormID() >>> 0 : 0;
  } catch (err) {
    return 0;
  }
};
