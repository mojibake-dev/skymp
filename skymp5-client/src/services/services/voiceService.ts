import { isPuppet } from "skyrimPlatform";
import { ClientListener, CombinedController, Sp } from "./clientListener";
import { MsgType } from "../../messages";
import { ActorSpeechMessage } from "../messages/actorSpeechMessage";
import { MessageWithRefrId } from "../events/sendMessageWithRefrIdEvent";
import { ConnectionMessage } from "../events/connectionMessage";
import { HostService } from "./hostService";
import { RemoteServer } from "./remoteServer";
import { localIdToRemoteId, remoteIdToLocalId } from "../../view/worldViewMisc";
import { logTrace } from "../../logging";
import { LAST_LOAD_ORDER_FORM, NO_ACTOR, SCOPE_SPOKEN, SpokenLine, sayRelayedLine } from "../../sync/spokenLine";

// the voice slice, ADR-050: the lines the
// actors this game simulates speak (greetings, idle chatter, scenes: every
// topic info the engine begins on them; the fork's Skyrim Platform raises
// topicInfo for a speaker in the hosted set, the begin alone, filtered in
// native) go to the server as ActorSpeech under the actor's idx, unreliable;
// the server relays them to the actor's other listeners, and here a puppet
// says the same info through the engine's own say (sayTopicInfo: the lip
// sync, the talking idle and the begin event are the engine's, the line's
// end the puppet detour's). TES3MP's ActorSpeech shape. Under the npcStream
// switch. Assumed: the puppet's line starts (the native answers
// 1) and ends (the detour's "line ended" line). ADR-063: a line a reference
// that is no actor speaks (a marker a scene's alias forces) is its cell's
// host's; the platform passes its begin from a cell this game hosts, it goes
// out naming the reference by its form id, and a relayed one is said on this
// game's own copy of the reference (sync/spokenLine).
export class VoiceService extends ClientListener {
    constructor(private sp: Sp, private controller: CombinedController) {
        super();
        // the voice slice: the client switch
        // npcVoice; on by default, off keeps the host's lines unsent and a
        // puppet's say unplayed (the voice rides a build only when P7
        // is green; a merge that carries this code with a red P7 flips the
        // default off)
        this.enabled = this.sp.settings["skymp5-client"]["npcVoice"] !== false;
        if (!this.enabled) {
            logTrace(this, "npcVoice is off in settings: no spoken line goes out and no puppet says one");
        }
        this.controller.on("topicInfo", (e) => this.onTopicInfo(e));
        this.controller.emitter.on("actorSpeechMessage", (e) => this.onActorSpeech(e));
        this.controller.on("update", () => this.onUpdate());
    }

    // the event's context allows no game call; the id is mapped on the update
    private onTopicInfo(e: { speakerId: number; topicInfo: number; topic: number }) {
        if (!this.enabled) {
            return;
        }
        if (!this.controller.lookupListener(HostService).isStreamEnabled()) {
            return;
        }
        if (!e.topicInfo || !e.topic) {
            return;
        }
        // the actor's last line on this engine, for the dialogue claim's
        // release (TalkService: the post-dialogue line came 3 s after the
        // menu's close, on the grace's edge)
        this.lastSpokeAt.set(e.speakerId, Date.now());
        this.controller.once("update", () => {
            if (!this.sp.Actor.from(this.sp.Game.getFormEx(e.speakerId))) {
                this.sendReferenceLine(e);
                return;
            }
            const remoteId = localIdToRemoteId(e.speakerId);
            if (!remoteId) {
                return;
            }
            const message: MessageWithRefrId<ActorSpeechMessage> = {
                t: MsgType.ActorSpeech,
                topic: e.topic,
                info: e.topicInfo,
                _refrId: remoteId,
            };
            // two lines fired 24 ms apart on the
            // host (a response, then a greeting) reached the watcher in the other
            // order over the unreliable channel, and the greeting cut the response;
            // the newest line wins on both engines, so the order must be the host's
            this.controller.emitter.emit("sendMessageWithRefrId", { message, reliability: "reliable" });
            logTrace(this, `speech ${remoteId.toString(16)}: info ${e.topicInfo.toString(16)} topic ${e.topic.toString(16)}`);
        });
    }

    // a line a reference that is no actor speaks in a cell this game hosts
    // (ADR-063): named by its form id, no actor named, reliably as an actor's
    // line goes. A reference made in play is this game's own, named nowhere
    // else, so its line stays here
    private sendReferenceLine(e: { speakerId: number; topicInfo: number; topic: number }) {
        const what = `speech by reference ${e.speakerId.toString(16)}: info ${e.topicInfo.toString(16)} topic ${e.topic.toString(16)}`;
        if (!(e.speakerId > 0 && e.speakerId <= LAST_LOAD_ORDER_FORM)) {
            logTrace(this, `${what} not sent: a reference made in play here`);
            return;
        }
        const message: ActorSpeechMessage = { t: MsgType.ActorSpeech, idx: NO_ACTOR, topic: e.topic, info: e.topicInfo, speaker: e.speakerId };
        this.controller.emitter.emit("sendMessage", { message, reliability: "reliable" });
        logTrace(this, what);
    }

    // a relayed line: the puppet of that actor says it (never an actor this
    // game hosts, Rule A; never a figure or a dead actor); a reference's
    // line is sayReferenceLine's
    private onActorSpeech(event: ConnectionMessage<ActorSpeechMessage>) {
        if (!this.enabled) {
            return;
        }
        const msg = event.message;
        if (msg.speaker !== undefined) {
            const line: SpokenLine = { speaker: msg.speaker, topic: msg.topic, info: msg.info };
            this.controller.once("update", () => this.sayReferenceLine(line));
            return;
        }
        this.controller.once("update", () => {
            const world = this.controller.lookupListener(RemoteServer).getWorldModel();
            const form = world.forms.find((f) => f !== undefined && f.idx === msg.idx);
            if (!form || form.refrId === undefined) {
                return;
            }
            const localId = remoteIdToLocalId(form.refrId);
            if (!localId || localId === 0x14) {
                return;
            }
            if (this.controller.lookupListener(HostService).isMineLocal(localId)) {
                return;
            }
            if (!isPuppet(localId)) {
                // a greeting
                // fires on the host the moment the entering player's figure
                // appears, and its relay reaches the entering seat while its
                // engine still loads the cell, before the speaker is a puppet
                // here; the line was dropped on this test. It waits arrivalMs
                // for the puppet instead (TES3MP says a late line late)
                this.arrivals.set(localId, { info: msg.info, topic: msg.topic, since: Date.now() });
                logTrace(this, `say ${localId.toString(16)} info ${msg.info.toString(16)} waits for the puppet`);
                return;
            }
            this.ask(localId, msg.info, msg.topic);
        });
    }

    // a relayed line a reference that is no actor speaks (ADR-063): said on
    // this game's own copy of the reference through Papyrus Say (akActorToSpeakAs
    // None, so the reference speaks; the info's own output model), inside the
    // relayed scope over the line's info (sync/spokenLine); a reference this
    // game does not hold is skipped, said
    private sayReferenceLine(line: SpokenLine) {
        const verdict = sayRelayedLine(line, {
            reference: (id) => this.sp.ObjectReference.from(this.sp.Game.getFormEx(id)),
            topic: (id) => this.sp.Topic.from(this.sp.Game.getFormEx(id)),
            scope: (info) => typeof this.sp.setRelayedScope === "function" && this.sp.setRelayedScope(info, SCOPE_SPOKEN, VoiceService.lineScopeMs) === true,
            say: (ref, topic) => ref.say(topic, null, false),
        });
        const what = `speech by reference ${line.speaker.toString(16)}: info ${line.info.toString(16)} topic ${line.topic.toString(16)}`;
        logTrace(this, verdict === "said" ? `${what} said here` : verdict === "no reference" ? `${what} skipped: this game holds no such reference` : `${what} not said: ${verdict}`);
    }

    // the guest's engine resolved none of the
    // scene's infos, so the native answered 0 for each ("say 35534 info 954cc
    // -> no actor or info"); the relayed topic goes
    // with the info as the native's key when the info does not resolve here
    // (its info array, then the engine's own pick; assumed)
    private ask(localId: number, info: number, topic: number): boolean {
        const actor = this.sp.Actor.from(this.sp.Game.getFormEx(localId));
        if (!actor || actor.isDead()) {
            return false;
        }
        if (!this.sp.sayTopicInfo(localId, info, topic)) {
            return false;
        }
        this.pending.set(localId, { info, since: Date.now() });
        logTrace(this, `say ${localId.toString(16)} info ${info.toString(16)} asked`);
        return true;
    }

    // the native's answer, read on the updates after the ask
    private onUpdate() {
        if (this.arrivals.size > 0) {
            const now = Date.now();
            for (const [localId, line] of Array.from(this.arrivals.entries())) {
                if (now - line.since > VoiceService.arrivalMs) {
                    this.arrivals.delete(localId);
                    logTrace(this, `say ${localId.toString(16)} info ${line.info.toString(16)} -> no puppet within ${VoiceService.arrivalMs} ms, dropped`);
                    continue;
                }
                if (this.controller.lookupListener(HostService).isMineLocal(localId)) {
                    this.arrivals.delete(localId);
                    continue;
                }
                if (isPuppet(localId)) {
                    this.arrivals.delete(localId);
                    this.ask(localId, line.info, line.topic);
                }
            }
        }
        if (this.pending.size === 0) {
            return;
        }
        const now = Date.now();
        for (const [localId, ask] of Array.from(this.pending.entries())) {
            const result = this.sp.sayTopicInfoResult(localId);
            if (result >= 0) {
                const word = VoiceService.verdicts[result] ?? "no actor, process or info";
                logTrace(this, `say ${localId.toString(16)} info ${ask.info.toString(16)} -> ${word}`);
                this.pending.delete(localId);
            } else if (now - ask.since > VoiceService.answerMs) {
                logTrace(this, `say ${localId.toString(16)} info ${ask.info.toString(16)} -> no answer in ${VoiceService.answerMs} ms`);
                this.pending.delete(localId);
            }
        }
    }

    // when an actor last began a line on this engine (ms), by local id
    lastSpoke(localId: number): number {
        return this.lastSpokeAt.get(localId) ?? 0;
    }

    private readonly lastSpokeAt = new Map<number, number>();
    private readonly pending = new Map<number, { info: number; since: number }>();
    // lines that arrived before their speaker was a puppet here (a cell still loading)
    private readonly arrivals = new Map<number, { info: number; topic: number; since: number }>();
    // the native's answers by code (PuppetApi.h's SayTopicInfo); 0, or an
    // older platform's 0 for an info it did not resolve, is the default word
    private static readonly verdicts: Record<number, string> = {
        1: "started",
        2: "refused",
        3: "played",
        4: "deferred",
        5: "inaudible",
        6: "unresolved",
        7: "another info",
    };
    private static readonly answerMs = 2000;
    // how long the relayed scope over a reference's line lasts, ms: the
    // info's end fragment runs at the line's last response (UNMEASURED)
    private static readonly lineScopeMs = 30000;
    private static readonly arrivalMs = 6000;
    private readonly enabled: boolean;
}
