// A shown frame (wire SCHEMA_VERSION 80), JS state alone. A world object's owner answers at once the wait of an
// animation its script plays for another player's press, and its own graph never plays it (OwnedObject.h). The
// presser's game does: its copy plays the relay. So that game reads its copy's graph state once the play is over,
// which is when the copy's own graph raises the event the script's wait ends on (the relay carries its name behind
// the animation's; the engine's own ObjectReference.WaitForAnimationEvent waits for it)
// (TESModPlatform.SerializeGraphState, the engine's own saved frame) and sends it on ScriptCall's `graph`; the server
// hands it to the owner on SpSnippet's `graph`, and the owner restores it in place of the plays it owes its graph
// (ObjectAnimationService's settleOwed), so the object stands as the presser saw it with no animation shown late.
import { MsgType } from "../messages";
import { ScriptCallMessage } from "../services/messages/scriptCallMessage";

// how long after this game's own player's press of an object a relayed animation of it is that press's answer (the
// server's PRESS_FRAME_MS, wire-rules natives)
export const PRESS_FRAME_MS = 10_000;
// this game's own presses held, at most (past it the set starts over)
const PRESSES_MAX = 64;

const presses = new Map<number, number>();

// this game's own player pressed a reference (ActivationService, at its Activate's send), by its local id
export const notePress = (localId: number, now: number): void => {
  if (presses.size >= PRESSES_MAX && !presses.has(localId)) {
    presses.clear();
  }
  presses.set(localId, now);
};

// when this game's own player last pressed the reference, undefined for never
export const pressedAt = (localId: number): number | undefined => presses.get(localId);

export const forgetPresses = (): void => presses.clear();

// whether a relayed animation of an object answers this game's own player's press of it: the owner answered that
// press at once, so its own graph is owed the animation and this game's frame is the one that shows it
export const answersOwnPress = (pressed: number | undefined, now: number): boolean =>
  pressed !== undefined && now >= pressed && now - pressed <= PRESS_FRAME_MS;

// the event a relayed animation's wait ends on: the relay's second argument, there for a latent call alone (its twin
// takes the first). A relay with none is no latent call: its owner's own graph took it, and no frame is owed
export const waitEndOf = (args: readonly unknown[]): string | undefined => {
  const until = args[1];
  return typeof until === "string" && until.length > 0 ? until : undefined;
};

// the frame's message: the relay this game's copy played, by its own pair and argument, with the copy's graph state
export const frameMessage = (selfId: number, event: string, graph: string): ScriptCallMessage => ({
  t: MsgType.ScriptCall,
  epoch: 0,
  selfId,
  cls: "ObjectReference",
  fn: "PlayAnimation",
  args: [event],
  caller: "",
  handler: "",
  latent: false,
  graph,
});

// a frame the server sent this game, an object's owner: the graph state another game's copy held after it played
// `event`, the relay of the object's sequence `seq`
export interface ShownFrame {
  event: string;
  seq: number;
  graph: string;
}

// the newer of two frames of one object, by the object's sequence
export const newerFrame = (held: ShownFrame | undefined, got: ShownFrame): ShownFrame =>
  held !== undefined && held.seq > got.seq ? held : got;

// whether a held frame stands for every turn this game's graph is owed on the object: it shows the object after the
// last of them. An engine's event names are case-blind. A frame of an earlier turn stands for nothing: the frame of
// the last is on its way
export const frameSettles = (turns: { event: string }[], frame: ShownFrame | undefined): boolean =>
  frame !== undefined && turns.length > 0 && turns[turns.length - 1].event.toLowerCase() === frame.event.toLowerCase();
