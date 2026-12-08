#pragma once

// Which line the platform's TESTopicInfoEvent sink passes to JavaScript (the
// voice slice, ADR-050; EventHandler.cpp): a line's begin (the event's type
// 0) whose speaker this game owns (ADR-063). An actor's line is its
// simulator's, so it crosses when this game hosts the actor (Hosted.h); a
// line a reference that is no actor speaks (a marker a scene's alias forces,
// which the engine voices through its say for a non-actor speaker and names
// in the line's begin) is its cell's host's, so it crosses when this game
// hosts the reference's parent cell. Every other event stays native: an end
// (each game's engine ends its own line), an actor another game hosts, a
// reference in a cell another game hosts. The header is std only, so the
// server's T0 build reaches it by path, as ActRouteTest.cpp reaches
// ActRoute.h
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
inline Speaker Of(bool begin, bool isActor, bool hostedActor, bool cellHosted)
{
  if (!begin) {
    return Speaker::kNone;
  }
  if (isActor) {
    return hostedActor ? Speaker::kActor : Speaker::kNone;
  }
  return cellHosted ? Speaker::kReference : Speaker::kNone;
}
}
