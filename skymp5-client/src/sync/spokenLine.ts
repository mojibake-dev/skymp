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

// the engine's own marker, Skyrim.esm's STAT 0x3b (XMarker, no model): the
// base of the reference a quest's alias creates to speak from (DA09's
// xMarkerVoice), and the one a relayed line spoken at a place is said on
export const XMARKER = 0x3b;

// where a reference stands: the cell, a load-order form, and its position
// there in the engine's units
export type ReferencePlace = { cell: number; pos: [number, number, number] };

// A relayed line a reference made in play speaks (ActorSpeech `cell` and
// `pos`, ADR-063): the line, by its speaker's place, its topic's and its
// info's
export type PlacedLine = ReferencePlace & { topic: number; info: number };

// how a line a reference that is no actor speaks goes out: a load-order
// reference by its form id; one made in play here, whose form id names
// nothing on another game, by its place, its parent cell and its position as
// this game reads them; none (the line stays here) when that place is
// unread, its cell is made in play too, or a coordinate is not a number
export const referenceLineNaming = (speakerId: number, placeOf: (formId: number) => ReferencePlace | null): { speaker: number } | ReferencePlace | null => {
  if (speakerId > 0 && speakerId <= LAST_LOAD_ORDER_FORM) {
    return { speaker: speakerId };
  }
  const place = placeOf(speakerId);
  if (place === null || !(place.cell > 0 && place.cell <= LAST_LOAD_ORDER_FORM) || !place.pos.every((v) => Number.isFinite(v))) {
    return null;
  }
  return { cell: place.cell, pos: place.pos };
};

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
