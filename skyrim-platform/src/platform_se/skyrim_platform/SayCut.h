#pragma once

// Whether a say on a puppet stops the line still in flight first
// (PuppetApi.cpp's sayTopicInfo, the voice slice, ADR-050). The host's
// engine cuts a line for the next, so the puppet's line in flight is
// stopped and its item cleared before the relayed say, or the say takes
// the sound descriptor path and plays with no lip sync. The header is std
// only, so the server's T0 build reaches it by path, as
// TopicInfoRouteTest.cpp reaches TopicInfoRoute.h
namespace SayCut {

// repeat: the say is a relayed repeat of the item in progress (left to the
// puppet's continuation, PuppetHooks.cpp DriveVoice); hasHigh: the speaker
// has a high process; timerBefore: its voice timer before the say
// (Actor::voiceTimer); stateBefore: its sound callback's state byte before
// the say (Actor::soundCallBackSet, Actor.h:698)
inline bool CutsLineInFlight(bool repeat, bool hasHigh, float timerBefore,
                             int stateBefore)
{
  (void)stateBefore;
  return !repeat && hasHigh && timerBefore > 0.f;
}
}
