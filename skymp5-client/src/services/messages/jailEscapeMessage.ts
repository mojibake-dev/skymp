import { MsgType } from "../../messages";

// The escape this game's own engine ran: PlayerCharacter::SetEscaping with its
// escaped argument (fn 40660), which TESObjectDOOR::Activate (fn 17922) calls
// when the jailed player passes a load door. Client to server, reliable. The
// escape is this game's own: the server ends the term its record holds for that
// faction, the prisoner's belongings left in the faction's chest. The contract
// is skymp-wire's (wire-schema skymp.rs, JailEscape, MsgType 90).
export interface JailEscapeMessage {
    t: MsgType.JailEscape;
    faction: number; // the prison faction this game's engine held before the escape cleared it, never 0
}
