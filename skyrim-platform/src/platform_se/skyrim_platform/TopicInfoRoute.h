#pragma once

// Which line the platform's TESTopicInfoEvent sink passes to JavaScript (the
// voice slice, ADR-050; EventHandler.cpp): a line's begin (the event's type
// 0) whose speaker is an actor this game hosts. Every other event stays
// native. The header is std only, so the server's T0 build reaches it by
// path, as ActRouteTest.cpp reaches ActRoute.h
namespace TopicInfoRoute {

enum class Speaker
{
  kNone,
  kActor,
  kReference
};

// begin: the event's type is 0; isActor: the speaker is an actor;
// hostedActor: this game hosts that actor (Hosted.h); cellHosted: this game
// hosts the speaker's parent cell (FridaHooks.h IsCellHosted)
inline Speaker Of(bool begin, bool isActor, bool hostedActor,
                  [[maybe_unused]] bool cellHosted)
{
  return begin && isActor && hostedActor ? Speaker::kActor : Speaker::kNone;
}
}
