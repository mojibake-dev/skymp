import { MsgType } from "../messages";
import type { ActivateMessage } from "../services/messages/activateMessage";
import type { ScriptCallMessage } from "../services/messages/scriptCallMessage";

// A barter's fill as the platform saw it (takeBarterFills, Hooks.cpp's hook
// on the barter's merchant inventory): the merchant, its vendor faction's
// merchant container, whether the engine restocked that container as the
// barter's menu filled, and the faction's last reset day after the fill
export interface BarterFill {
  merchant: number;
  container: number;
  restocked: boolean;
  day: number;
}

// ADR-063, a container's opener owns it: the barterer's game holds the
// merchant's container for the barter's length. Its hold (Activate with the
// merchant), and, when the engine restocked the container as the menu
// filled, the container's whole contents after the restock as the held
// container's reset (ObjectReference.Reset with `landed`), in that order on
// the reliable channel, so the server holds the container for this game
// before it reads the reset. `contents` undefined is a container this game
// could not read: the hold goes alone, and nothing records an empty stock
export const barterOpenMessages = (
  fill: BarterFill,
  contents: { baseId: number; count: number }[] | undefined,
): (ActivateMessage | ScriptCallMessage)[] => {
  const hold: ActivateMessage = {
    t: MsgType.Activate,
    data: { caster: 0x14, target: fill.container, isSecondActivation: false, merchant: fill.merchant },
  };
  if (!fill.restocked || contents === undefined) {
    return [hold];
  }
  const reset: ScriptCallMessage = {
    t: MsgType.ScriptCall,
    epoch: 0,
    selfId: fill.container,
    cls: "ObjectReference",
    fn: "Reset",
    // Reset's one parameter, the target to move to, unread
    args: [null],
    caller: "BarterRestock",
    handler: "Reset",
    latent: false,
    landed: foldContents(contents),
  };
  return [hold, reset];
};

// a container's contents as a reset's `landed`: each base once, its count
// summed; a stack of none is no entry
export const foldContents = (contents: { baseId: number; count: number }[]): { item: number; count: number }[] => {
  const counts = new Map<number, number>();
  for (const entry of contents) {
    if (entry.count > 0) {
      counts.set(entry.baseId, (counts.get(entry.baseId) ?? 0) + entry.count);
    }
  }
  const landed: { item: number; count: number }[] = [];
  counts.forEach((count, item) => landed.push({ item, count }));
  return landed;
};

// A reset row on a container (ObjectReference.Reset; ADR-063): the server
// never rolls a container's contents, so the owner's report carries what its
// engine's reset left in it, read a tick after the reset. True for a Reset on
// a reference whose base is a container
export const isContainerReset = (message: { cls: string; fn: string }, baseType: number | undefined): boolean =>
  message.cls.toLowerCase() === "objectreference" && message.fn.toLowerCase() === "reset" && baseType === CONTAINER_FORM_TYPE;

// FormType::Container (CommonLibSSE-NG include/RE/F/FormTypes.h:168, 0x1C), the
// form type Form.getType answers for a container base
export const CONTAINER_FORM_TYPE = 28;

// the server's recorded restock day of a merchant's container, from its
// create word or its property, handed to the platform, which lays it as the
// vendor faction's last reset day before the next barter's fill
// (setVendorResetDay); a value that is no day is dropped
export const layRecordedDay = (sp: unknown, container: number, day: unknown): boolean => {
  const set = (sp as Record<string, unknown>)["setVendorResetDay"];
  if (typeof set !== "function" || typeof day !== "number" || !Number.isInteger(day) || day < 0 || day > 0xffffffff) {
    return false;
  }
  (set as (container: number, day: number) => void)(container, day);
  return true;
};

// the barter's close: the container's plain second activation, which frees
// the hold as a container's close does
export const barterCloseMessage = (container: number): ActivateMessage => ({
  t: MsgType.Activate,
  data: { caster: 0x14, target: container, isSecondActivation: true },
});
