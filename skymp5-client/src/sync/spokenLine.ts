// A relayed line a reference speaks (ActorSpeech `speaker`, ADR-063): the
// line, by its speaker's form id, its topic's and its info's
export type SpokenLine = { speaker: number; topic: number; info: number };

// what a relayed line does here, and the reads and calls it makes
export type SpokenLineVerdict = "said" | "no reference" | "no topic" | "no scope";
export type SpokenLineCalls<Ref, Topic> = {
  reference: (formId: number) => Ref | null;
  topic: (formId: number) => Topic | null;
  scope: (info: number) => boolean;
  say: (ref: Ref, topic: Topic) => void;
};

// a relayed line a reference speaks: nothing said here
export const sayRelayedLine = <Ref, Topic>(_line: SpokenLine, _calls: SpokenLineCalls<Ref, Topic>): SpokenLineVerdict =>
  "no reference";
