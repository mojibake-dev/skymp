import { MsgType } from "../../messages";

// The wire's id contract (wire-schema SCHEMA_VERSION's note): MsgType 85 is
// the push branch's PushActor, a dead
// placeholder here (ReservedPushActorMessage.h's pair). Never sent.
export interface ReservedPushActorMessage {
    t: MsgType.ReservedPushActor;
}
