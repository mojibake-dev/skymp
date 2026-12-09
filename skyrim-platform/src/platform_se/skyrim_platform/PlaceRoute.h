#pragma once

#include <cstdint>

// What a scene puts on one player's screen, and where (ADR-063). A scene
// runs on one game, its owner's (a relayed stage's Scene.Start is skipped on
// every other game, ScriptNatives.cpp OnCall), so a call its own fragment
// makes of a row that renders on that game's player's screen alone (the
// natives table's look column Place: a rumble, an image space, a fade, a
// message, the player's controls and camera) would play for that one player.
// Such a call crosses with its place, the cell that player stands in, and
// the server serves it to every other game with that cell loaded, each
// running it on its own player. A scene's line is the scene's too: a stage
// its fragment sets names the same place as a stage the scene's own fragment
// sets (skymp5-client sync/questActing reportPlace). Std only, so the
// server's unit build reaches it by path, as ActRouteTest.cpp reaches
// ActRoute.h.
namespace PlaceRoute {

// What started a call as ScriptNatives.cpp's CauseOf names it (wire-schema
// ScriptCause's kind): 3 a scene's own fragment
constexpr std::uint8_t kSceneCause = 3;

// Whether a call crosses with its place: a call of a row whose look column
// is the place (`placeRow`), made by a stack whose cause is a scene's own
// fragment, and not inside a relayed scope (a stage another game set and
// relayed here, whose game made the call). A topic line's call is its
// talker's act, and a package's, an event's and a stage's fragment run where
// their actor, their object or every game that applied the stage runs them,
// so none of them crosses. The call still runs on this game; a game that
// receives it runs it as the platform's own call, which the seam never
// judges, so it never crosses again.
inline bool Crosses(bool placeRow, std::uint8_t causeKind, bool relayed)
{
  return placeRow && causeKind == kSceneCause && !relayed;
}

// A scene's lines' topic type: DIALOGUE_DATA's type (CommonLibSSE-NG
// include/RE/T/TESTopic.h:127, TESTopic::data at :167) of a scene's topic,
// DIALOGUE_TYPE kSceneDialogue (include/RE/D/DialogueTypes.h:14, which is
// kBranchedTotal, 2, at :12)
constexpr std::uint8_t kSceneDialogue = 2;

// Whether a topic info's fragment is a scene line's, by its topic's type
// (TESTopicInfo::parentTopic, include/RE/T/TESTopicInfo.h:135): a scene's
// line is said by the scene's actors on the game that runs the scene, the
// world's act as the scene's own fragment is, so a stage it sets names the
// scene's place; any other topic's line is its talker's own.
inline bool SceneLine(std::uint8_t topicType)
{
  return topicType == kSceneDialogue;
}

}
