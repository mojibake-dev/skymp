// What a captured native call crosses as, from the platform's scriptCalls
// batch: an action, a creation, a forward and a question are sent as
// ScriptCall 75 (a question's message is scriptChannel.ts's). A forward is a
// state call this seat's engine skipped on a subject another seat owns, made
// by a stack only this seat runs (a dialogue, scene or package fragment,
// another player's relayed entry or press); it is marked `forward`,
// and the server sends it to the subject's owner alone, who runs it there.
// A place call is a scene's own fragment's call of a row that renders on this
// seat's player's screen alone, which the server serves to every other game
// with the scene's place loaded (ADR-063).
// Every other kind stays on this seat: a state row's change travels as its
// subject's change form, a touch is a record read, a look a trigger's own.

export type CallKind = "action" | "state" | "everyone" | "touch" | "look" | "created" | "forward" | "question" | "place";

// whether a call of this kind is sent as ScriptCall 75
export const isSent = (kind: CallKind): boolean => kind === "action" || kind === "created" || kind === "forward" || kind === "question" || kind === "place";

// the message's forward mark: present, as true, on a forward alone
export const forwardMark = (kind: CallKind): { forward?: true } => (kind === "forward" ? { forward: true } : {});
