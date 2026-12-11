// A jailed player's escape at a door that teleports, and its escaping mark at
// an unlocked door that teleports nowhere, as the engine's own door activation
// makes them (TESObjectDOOR::Activate calls PlayerCharacter::SetEscaping for
// the player while it holds a sentence: its escape set at a load door, its
// mark alone at any other door past the lock). A player's press of a door goes
// to the server behind the door's activation block, and the server's teleport
// carries the player through a load door (ADR-060) or its open swings the door,
// so the door's activation never runs on this game: its own player's press of
// a door asks the platform's TESModPlatform.EscapeAtDoor, which makes the rest
// of the door's test on the engine's data (the door teleports or is unlocked,
// the sentence is set) and queues the call. The platform's escape event then
// reports what the engine ran (JailEscape); the mark is read at the release
// (TESModPlatform.IsPlayerEscaping).

// whether a press asks the escape: this game's own player pressing a door
export const asksEscapeAtPress = (casterLocalId: number, isDoor: boolean): boolean =>
  casterLocalId === 0x14 && isDoor;
