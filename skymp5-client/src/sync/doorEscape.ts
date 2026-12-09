// A jailed player's escape at a door that teleports, as the engine's own door
// activation makes it (TESObjectDOOR::Activate calls
// PlayerCharacter::SetEscaping with its escape set for the player at a load
// door while it holds a sentence). A player's press of a door goes to the
// server behind the door's activation block, and the server's teleport carries
// the player through a load door (ADR-060), so the door's activation never runs
// on this game: its own player's press of a door asks the platform's
// TESModPlatform.EscapeAtDoor, which makes the rest of the door's test on the
// engine's data (the door teleports, the sentence is set) and queues the
// escape. The platform's escape event then reports what the engine ran
// (JailEscape).

// whether a press asks the escape: this game's own player pressing a door
export const asksEscapeAtPress = (casterLocalId: number, isDoor: boolean): boolean =>
  casterLocalId === 0x14 && isDoor;
