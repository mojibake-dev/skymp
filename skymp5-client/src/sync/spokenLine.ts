// A relayed line a reference speaks (ActorSpeech `speaker`, ADR-063): the
// line, by its speaker's form id, its topic's and its info's
export type SpokenLine = { speaker: number; topic: number; info: number };

// the relayed scope's subject kind for a spoken line (setRelayedScope's
// stage argument; the platform's ActingScope::kSpoken)
export const SCOPE_SPOKEN = -5;

// a line names no actor with this idx (ActorSpeech's u32::MAX)
export const NO_ACTOR = 0xffffffff;

// the last form id a load order holds; 0xff000000 and up are made in play,
// each game's own, so such a reference names nothing on another game
export const LAST_LOAD_ORDER_FORM = 0xfeffffff;

// what a relayed line does here, and the reads and calls it makes
export type SpokenLineVerdict = "said" | "no reference" | "no topic" | "no scope";
export type SpokenLineCalls<Ref, Topic> = {
  reference: (formId: number) => Ref | null;
  topic: (formId: number) => Topic | null;
  scope: (info: number) => boolean;
  say: (ref: Ref, topic: Topic) => void;
};

// a relayed line a reference speaks, said here as the owner's engine said it:
// on this game's own copy of the reference (none here: skipped, nothing more
// read), its topic (the engine picks the info by the topic's conditions, as
// the owner's did), inside the relayed scope over the line's info, armed
// before the say, so the info's fragments, which this game's engine runs at
// the line's begin and end, are rooted at the relay; a scope the platform
// refuses says nothing
export const sayRelayedLine = <Ref, Topic>(line: SpokenLine, calls: SpokenLineCalls<Ref, Topic>): SpokenLineVerdict => {
  const ref = calls.reference(line.speaker);
  if (ref === null) {
    return "no reference";
  }
  const topic = calls.topic(line.topic);
  if (topic === null) {
    return "no topic";
  }
  if (!calls.scope(line.info)) {
    return "no scope";
  }
  calls.say(ref, topic);
  return "said";
};
