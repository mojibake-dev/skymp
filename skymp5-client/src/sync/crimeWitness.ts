// A crime's witnesses on this game (ActorClaim purpose 4; CrimeClaim.h on the
// platform). The engine's alarm hands this player's crime to each actor it
// asks, and an actor reacts only on the game whose engine runs it; a copy
// here that saw the crime, as its host relayed, is claimed so its reaction
// runs here against this player: the owner's warning, a guard's approach and
// the crime's dialogue. JS state alone.

export class CrimeWitnessClaims {
  // each claimed witness, with the last time it was seen reacting
  private readonly lastActive = new Map<number, number>();

  // how long a witness stays claimed after its reaction ends: a talk's
  // release cap (talkService.ts releaseCapMs)
  static readonly quietMs = 10000;

  // the witnesses the platform's scan named, to claim now: each one this
  // game holds no claim on yet
  claim(scanned: number[], now: number): number[] {
    const out: number[] = [];
    for (const actor of scanned) {
      if (!this.lastActive.has(actor)) {
        this.lastActive.set(actor, now);
        out.push(actor);
      }
    }
    return out;
  }

  // the claimed witnesses whose reaction is over, to release now: no crime
  // held, no fight and no dialogue with this player (`reacting` false) for
  // quietMs
  release(now: number, reacting: (actor: number) => boolean): number[] {
    const out: number[] = [];
    this.lastActive.forEach((last, actor) => {
      if (reacting(actor)) {
        this.lastActive.set(actor, now);
      } else if (now - last >= CrimeWitnessClaims.quietMs) {
        out.push(actor);
      }
    });
    for (const actor of out) {
      this.lastActive.delete(actor);
    }
    return out;
  }

  // every witness this game holds a claim on
  held(): number[] {
    const out: number[] = [];
    this.lastActive.forEach((_, actor) => out.push(actor));
    return out;
  }
}
