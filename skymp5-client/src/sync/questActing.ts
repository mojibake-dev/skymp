// Each quest's acting player as this seat last learned it: the acting stamp of
// its latest start or stage. This seat's own report names the player whose act
// it was (the platform's acting scope), none meaning this seat's own; a relay
// carries the server's stamp, and an unstamped relay leaves the quest's seat
// unknown. A quest's scenes run on the game of its acting player, which claims
// their actors: a scene's phase conditions and packages read "the player",
// and only that player's own game has that player as its player. JS state
// alone.

export type QuestSeat = "here" | "other" | "unknown";

// how this seat saw a scene: a start with no acting player, a start inside
// another player's acting scope, an action on an actor this seat simulates,
// an action on a puppet here
export type SceneSeen = "start" | "start-acting" | "action-mine" | "action-puppet";

export const QUEST_ACTING_MAX = 512;

// the platform's table of each quest's acting player's figure here, which its
// package target hook reads (PackageTargetRoute.h): on the game that runs a
// quest's NPC, a package of the quest that follows or faces "the player"
// follows or faces the quest's acting player. figureOf is that player's
// figure's local form id (0 when this game holds none); cross the native
// write (setQuestActingFigure), true when the platform stored it
export type ActingFigureSink = {
  figureOf: (acting: number) => number;
  cross: (quest: number, figure: number) => boolean;
};

export class QuestActing {
  private readonly seats = new Map<number, { here: boolean; acting: number | undefined }>();
  private sink: ActingFigureSink | undefined;
  // each quest's figure as the platform last stored it, none held for 0: a
  // quest's figure crosses only when it differs, and never more quests than
  // the seats hold
  private readonly crossed = new Map<number, number>();

  constructor(private readonly max = QUEST_ACTING_MAX) {}

  // where each quest's acting player's figure crosses to; none crosses nothing
  crossTo(sink: ActingFigureSink | undefined): void {
    this.sink = sink;
  }

  // this seat's own report of a start or a stage: the acting player the
  // platform named, none for this seat's own player; `me` when that player
  // is this seat's own
  noteReport(quest: number, acting: number | undefined, me: boolean): void {
    this.set(quest, acting === undefined || me, acting);
    this.cross(quest);
  }

  // a relayed start or stage: the server's stamp, `me` when it names this
  // seat's own player; an unstamped relay leaves the seat unknown
  noteRelay(quest: number, acting: number | undefined, me: boolean): void {
    if (acting === undefined) {
      this.seats.delete(quest);
    } else {
      this.set(quest, me, acting);
    }
    this.cross(quest);
  }

  seatOf(quest: number): QuestSeat {
    const seat = this.seats.get(quest);
    return seat === undefined ? "unknown" : seat.here ? "here" : "other";
  }

  actingOf(quest: number): number | undefined {
    return this.seats.get(quest)?.acting;
  }

  // the platform's figures go with the seats
  clear(): void {
    this.seats.clear();
    const quests: number[] = [];
    this.crossed.forEach((_figure, quest) => quests.push(quest));
    quests.forEach((quest) => this.cross(quest));
  }

  // the latest note last in order, so the one noted longest ago goes past
  // the cap
  private set(quest: number, here: boolean, acting: number | undefined): void {
    this.seats.delete(quest);
    if (this.seats.size >= this.max) {
      const oldest = this.seats.keys().next();
      if (!oldest.done) {
        this.seats.delete(oldest.value);
        this.cross(oldest.value);
      }
    }
    this.seats.set(quest, { here, acting });
  }

  // the quest's acting player's figure to the platform when it changed: that
  // player's figure here for another player, 0 (none held) for this seat's
  // own player, an unknown seat or a figure this game does not hold. A
  // crossing the platform did not store is noted as not made, so the quest's
  // next note crosses it again
  private cross(quest: number): void {
    if (this.sink === undefined) {
      return;
    }
    const seat = this.seats.get(quest);
    const figure = seat === undefined || seat.here || seat.acting === undefined ? 0 : this.sink.figureOf(seat.acting);
    if ((this.crossed.get(quest) ?? 0) === figure || !this.sink.cross(quest, figure)) {
      return;
    }
    if (figure === 0) {
      this.crossed.delete(quest);
    } else {
      this.crossed.set(quest, figure);
    }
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
// reference and the cell it stands in (0 for none)
export type RootSelfRead = { placed: boolean; cell: number };

// the place a stage report names (QuestStage `cell`, ADR-063): for a world
// cause, the cell its root ran in on this game. A world-caused stage is a
// shared step, no one player's act, whoever set it: the place is the root
// frame's self's own cell when that self is a placed reference, else the cell
// of the player whose act set it, `playerCell` (sync/placeReads
// actingPlayerCellRead: another player's figure's under that player's acting
// scope, else this game's own player's), for every other root (a scene's, a
// package's, a topic info's, a perk's or a quest's fragment or event, or no
// self, or a self this game does not hold). None for the seat's own cause
// (nothing read) and when the read names no load-order form. The server takes
// it when the reporter's game hosts that cell (R1) or when it is the cell its
// own record puts that player in, and relays the stage with no acting player
// to the games that have the cell loaded (but the acting player's own), where
// the fragment's acts on the player run on each game's own. A scene's own
// fragment's call of a row that renders on its player's screen names its
// place by the same rule (ScriptCallService's place call)
export const reportPlace = (world: boolean, self: () => RootSelfRead | undefined, playerCell: () => number): number | undefined => {
  if (!world) {
    return undefined;
  }
  const read = self();
  const cell = read !== undefined && read.placed ? read.cell : playerCell();
  return Number.isInteger(cell) && cell > 0 && cell <= LAST_LOAD_ORDER_FORM ? cell : undefined;
};
