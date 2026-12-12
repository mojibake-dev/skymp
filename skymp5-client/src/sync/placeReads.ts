// The game reads a world root's place is named by (ADR-063; sync/questActing reportPlace holds the rule): the root
// frame's self as this game holds it, and the cell the player whose act it is stands in here (another player's figure
// under that player's acting scope, else this game's own player). A world-caused stage report (QuestStageService)
// and a scene's own fragment's call of a row that renders on its player's screen (ScriptCallService's place call)
// name their place by the one rule over these reads. Each read answers none for a failed read, so a report goes
// without a place rather than not at all.

import type { Sp } from "../services/services/clientListener";
import type { RootSelfRead } from "./questActing";

// the cell a reference stands in as this game holds it; 0 for none or a failed read
const refCellRead = (sp: Sp, formId: number): number => {
  if (formId === 0) {
    return 0;
  }
  try {
    const ref = sp.ObjectReference.from(sp.Game.getFormEx(formId));
    const cell = ref ? ref.getParentCell() : null;
    return cell ? cell.getFormID() >>> 0 : 0;
  } catch (err) {
    return 0;
  }
};

// a root frame's self as this game holds it: whether it is a placed reference and its parent cell's form id; none
// for no self, a form this game does not hold or a failed read
export const rootSelfRead = (sp: Sp, formId: number): RootSelfRead | undefined => {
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
    return { placed: ref !== null, cell: cell ? cell.getFormID() >>> 0 : 0 };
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

// the cell the player whose act it is stands in here: under another player's acting scope that player's figure's,
// `figure` its form id on this game (0, a figure this game does not hold, reads none: the act is not this game's
// player's), else this game's own player's; 0 for none or a failed read
export const actingPlayerCellRead = (sp: Sp, figure: number | undefined): number =>
  figure === undefined ? playerCellRead(sp) : refCellRead(sp, figure);
