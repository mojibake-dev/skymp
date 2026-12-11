#pragma once

// Whether a say on a puppet stops the line still in flight first
// (PuppetApi.cpp's sayTopicInfo, the voice slice, ADR-050). The host's
// engine cuts a line for the next, so the puppet's line in flight is
// stopped and its item cleared before the relayed say, or the say takes
// the sound descriptor path and plays with no lip sync. The header is std
// only, so the server's T0 build reaches it by path, as
// TopicInfoRouteTest.cpp reaches TopicInfoRoute.h
namespace SayCut {

// the sound callback's state byte (Actor::soundCallBackSet, Actor.h:698):
// SpeakSoundFunction's lip path sets it at a line's start, before
// UpdateSoundCallBack (37544) arms the voice timer; the engine's END leaves
// it idle
constexpr int kCallbackIdle = -1;
constexpr int kLipLineStarted = 3;

// the voice timer at rest (Actor::voiceTimer, Actor.h:656): the engine's
// own pair (PuppetHooks.cpp DriveVoice) leaves it at -1 when a line ends
constexpr float kTimerStopped = -1.f;

// a speaker's voice as a say finds it: whether both done bits are set
// (Actor's kSoundFileDone and kVoiceFileDone, Actor.h:166-167), the sound
// callback's state byte and the voice timer; whether the high process still
// holds a line's lip-sync entry (HighProcessData's +0x3B8, unk3B8 in
// HighProcessData.h:315) and a sound in its voice handle slot
// (soundHandles[0], HighProcessData.h:282)
struct Voice
{
  bool doneBits;
  int state;
  float timer;
  bool lipEntry = false;
  bool soundHandle = false;
};

// the engine's busy test (37266, the static read): a say starts nothing
// while the two done bits are not both set or the voice timer runs
inline bool Busy(const Voice& voice)
{
  return !voice.doneBits || voice.timer > 0.f;
}

// whether the next say takes the lip entry left in place (the static reads
// of 37542 and 39772): its lip lookup (39373) finds the entry, so no lip
// file loads (16256) and the voice start writes the soundDelay from the
// held entry, the old line's
inline bool ReusesLipEntry(const Voice& voice)
{
  return voice.lipEntry;
}

// a line cut in flight leaves its speaker's voice as the engine's END
// leaves an ended one: the done bits set, the state byte idle and the timer
// stopped, so the next say passes the busy test however long the cut line
// had left on its timer; and as the engine's own cut of a line in flight
// leaves it (TESObjectREFR::PauseCurrentDialogue, 37741, the static read):
// the voice handle slot stopped and released (39401) and the line's lip
// entry released (39376), so the next say loads its own lip file and delay
inline void Cut(Voice& voice)
{
  voice.doneBits = true;
  voice.state = kCallbackIdle;
  voice.timer = kTimerStopped;
  voice.lipEntry = false;
  voice.soundHandle = false;
}

// repeat: the say is a relayed repeat of the item in progress (left to the
// puppet's continuation, PuppetHooks.cpp DriveVoice); hasHigh: the speaker
// has a high process; timerBefore: its voice timer before the say
// (Actor::voiceTimer); stateBefore: its sound callback's state byte before
// the say (kLipLineStarted for a lip-path line in flight)
inline bool CutsLineInFlight(bool repeat, bool hasHigh, float timerBefore,
                             int stateBefore)
{
  if (repeat || !hasHigh) {
    return false;
  }
  return timerBefore > 0.f || stateBefore == kLipLineStarted;
}
}
