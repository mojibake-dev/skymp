// A script's write to a form nobody owns, as this game reports it (the natives table's "world" rows:
// Faction.SetAlly, SetEnemy and SetReaction, ActorBase.SetEssential). The server keeps the writes that still stand and
// every other game applies them, so each must leave here in the order its script made it. Within one send the last
// call of a piece of state stands for the earlier ones of that piece (ScriptCallService.noteRecord drops the earlier
// and queues the later behind the calls between them). JS state alone.

type Arg = unknown;

const formOf = (arg: Arg): string | undefined => {
  if (arg === null || typeof arg !== "object") {
    return undefined;
  }
  const id = (arg as { formId?: unknown }).formId;
  return typeof id === "number" && Number.isInteger(id) && id > 0 ? id.toString(16) : undefined;
};

// the piece of state a call sets on its self: a pair's ally or enemy toward one other faction (either replaces the
// other), a reaction toward one other faction (its own piece: it sets one direction and leaves the pair's ally or
// enemy deciding the other), a base's essential flag. Undefined for a call that names no other faction, which is
// sent as it is for the server to refuse
export const worldFormSlot = (fn: string, first: Arg): string | undefined => {
  switch (fn.toLowerCase()) {
    case "setally":
    case "setenemy": {
      const other = formOf(first);
      return other === undefined ? undefined : `pair ${other}`;
    }
    case "setreaction": {
      const other = formOf(first);
      return other === undefined ? undefined : `reaction ${other}`;
    }
    case "setessential":
      return "essential";
    default:
      return undefined;
  }
};
