// Each quest's acting player as this seat last learned it: the acting stamp of
// its latest start or stage. This seat's own report names the player whose act
// it was (the platform's acting scope), none meaning this seat's own; a relay
// carries the server's stamp, and an unstamped relay leaves the quest's seat
// unknown. A quest's scenes run on the game of its acting player, which claims
// their actors: a scene's phase conditions and packages read "the player",
// and only that player's own game has that player as its player. JS state
// alone.

import { FormType } from "skyrimPlatform";

export type QuestSeat = "here" | "other" | "unknown";

// how this seat saw a scene: a start with no acting player, a start inside
// another player's acting scope, an action on an actor this seat simulates,
// an action on a puppet here
export type SceneSeen = "start" | "start-acting" | "action-mine" | "action-puppet";

export const QUEST_ACTING_MAX = 512;

export class QuestActing {
  private readonly seats = new Map<number, { here: boolean; acting: number | undefined }>();

  constructor(private readonly max = QUEST_ACTING_MAX) {}

  // this seat's own report of a start or a stage: the acting player the
  // platform named, none for this seat's own player; `me` when that player
  // is this seat's own
  noteReport(quest: number, acting: number | undefined, me: boolean): void {
    this.set(quest, acting === undefined || me, acting);
  }

  // a relayed start or stage: the server's stamp, `me` when it names this
  // seat's own player; an unstamped relay leaves the seat unknown
  noteRelay(quest: number, acting: number | undefined, me: boolean): void {
    if (acting === undefined) {
      this.seats.delete(quest);
      return;
    }
    this.set(quest, me, acting);
  }

  seatOf(quest: number): QuestSeat {
    const seat = this.seats.get(quest);
    return seat === undefined ? "unknown" : seat.here ? "here" : "other";
  }

  actingOf(quest: number): number | undefined {
    return this.seats.get(quest)?.acting;
  }

  clear(): void {
    this.seats.clear();
  }

  // the latest note last in order, so the one noted longest ago goes past
  // the cap
  private set(quest: number, here: boolean, acting: number | undefined): void {
    this.seats.delete(quest);
    if (this.seats.size >= this.max) {
      const oldest = this.seats.keys().next();
      if (!oldest.done) {
        this.seats.delete(oldest.value);
      }
    }
    this.seats.set(quest, { here, acting });
  }
}

// the one table, QuestStageService's notes and SceneClaimService's reads
export const questActing = new QuestActing();

// whether a scene is this seat's own: by its quest's seat when known, else
// by how this seat saw it (a start with no acting player or an action on an
// actor this seat simulates is its own, a start inside another player's
// acting scope is that seat's, an action on a puppet marks nothing)
export const sceneOwnHere = (seat: QuestSeat, seen: SceneSeen): boolean | undefined => {
  if (seat !== "unknown") {
    return seat === "here";
  }
  if (seen === "start" || seen === "action-mine") {
    return true;
  }
  return seen === "start-acting" ? false : undefined;
};

// the scope a live relay's apply arms: another player's acting scope for a
// stamp naming another player; none for this seat's own player (its
// fragment's scenes start here and are claimed here); a relayed scope with
// no swap for an unstamped relay
export const relayScope = (acting: number | undefined, me: boolean): "acting" | "none" | "relayed" =>
  acting === undefined ? "relayed" : me ? "none" : "acting";

// the last form id a load order holds; 0xff000000 and up are forms made in
// play, which no cell is
const LAST_LOAD_ORDER_FORM = 0xfeffffff;

// the root frame's self as this game holds it: whether it is a placed
// reference and the cell it stands in (0 for none), and its form type
// (FormType's numbers, Form.getType's); whether the platform named it a
// scene's line (a topic info whose topic is a scene's)
export type RootSelfRead = { placed: boolean; cell: number; formType: number; sceneLine?: boolean };

// the fragments whose act is the world's and whose self stands in no cell: a
// scene's and a package's, run by the game that runs their actors. A topic
// info's fragment is its talker's act and a perk's its owner's, so neither
// is here, nor a quest's; a scene's line is the scene's (reportPlace)
const PLAYER_CELL_KINDS: readonly number[] = [FormType.Scene, FormType.Package];

// the place a stage report names (QuestStage `cell`, ADR-063): for a world
// cause, the cell its root ran in on this game, read by the root frame's
// self's form type: a placed reference's own cell; this game's own player's
// cell for a scene's or a package's fragment, and for a scene's line's (a
// topic info the platform names a scene's); none for any other self (a
// topic info's or a perk's fragment, a player's act, the talker's or the
// perk owner's; a quest's), for no self, for the seat's own cause (nothing
// read), and when the read names no load-order form. The server takes it
// from that cell's host alone (R1) and relays a stage naming no acting player
// with no acting player to the games that have the cell loaded, where the
// fragment's acts on the player run on each game's own. A scene's own
// fragment's call of a row that renders on its player's screen names its
// place by the same rule (ScriptCallService's place call)
export const reportPlace = (world: boolean, self: () => RootSelfRead | undefined, playerCell: () => number): number | undefined => {
  if (!world) {
    return undefined;
  }
  const read = self();
  const playersCell = read !== undefined && !read.placed && (PLAYER_CELL_KINDS.indexOf(read.formType) >= 0 || read.sceneLine === true);
  const cell = read === undefined ? 0 : read.placed ? read.cell : playersCell ? playerCell() : 0;
  return Number.isInteger(cell) && cell > 0 && cell <= LAST_LOAD_ORDER_FORM ? cell : undefined;
};
