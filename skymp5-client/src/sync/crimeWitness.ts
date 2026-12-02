// A crime's witnesses on this game (ActorClaim purpose 4; CrimeClaim.h on the
// platform). The engine's alarm hands this player's crime to each actor it
// asks, and an actor reacts only on the game whose engine runs it; a copy
// here that saw the crime, as its host relayed, is claimed so its reaction
// runs here against this player. JS state alone.

export class CrimeWitnessClaims {
  // the witnesses the platform's scan named, to claim now: as the client
  // has it, none
  claim(scanned: number[], now: number): number[] {
    return [];
  }

  // the claimed witnesses whose reaction is over, to release now: as the
  // client has it, none
  release(now: number, reacting: (actor: number) => boolean): number[] {
    return [];
  }

  // every witness this game holds a claim on
  held(): number[] {
    return [];
  }
}
