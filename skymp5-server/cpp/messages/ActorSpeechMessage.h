#pragma once
#include "MessageBase.h"
#include "MsgType.h"
#include <array>
#include <cstdint>
#include <optional>
#include <type_traits>

// the voice slice, ADR-050: a spoken line
// begins on an actor the sender's game simulates: the actor's idx, the
// topic's form id and the topic info's (the line). Client to server,
// unreliable; the server gates the host and relays the bytes to the actor's
// other listeners (ActionListener::OnActorSpeech), whose puppets say the
// same info through the engine's own say. Since SCHEMA_VERSION 92 (ADR-063)
// a line a reference that is no actor speaks names that reference
// (`speaker`) and no actor (`idx` UINT32_MAX); from the host of the
// reference's cell it is relayed to every other game that has the cell
// loaded. Since SCHEMA_VERSION 96 a line a reference made in play speaks,
// whose form id names nothing on another game, names its place instead
// (`cell` and `pos`, `idx` UINT32_MAX, no `speaker`), relayed the same way
// from that cell's host. The contract is skymp-wire's (wire-schema skymp.rs,
// ActorSpeech, MsgType 54, wire id 62).
struct ActorSpeechMessage : public MessageBase<ActorSpeechMessage>
{
  static constexpr auto kMsgType =
    std::integral_constant<char, static_cast<char>(MsgType::ActorSpeech)>{};

  template <class Archive>
  void Serialize(Archive& archive)
  {
    archive.Serialize("t", kMsgType)
      .Serialize("idx", idx)
      .Serialize("topic", topic)
      .Serialize("info", info)
      .Serialize("speaker", speaker)
      .Serialize("cell", cell)
      .Serialize("pos", pos);
  }

  uint32_t idx = 0;
  uint32_t topic = 0;
  uint32_t info = 0;
  // a line a reference that is no actor speaks: the reference's form id in
  // the load order, idx then UINT32_MAX; absent on an actor's line
  std::optional<uint32_t> speaker;
  // a line a reference made in play speaks: the cell it stands in, a form
  // of the load order, and its position there, the two together, idx then
  // UINT32_MAX and no speaker; absent on any other line
  std::optional<uint32_t> cell;
  std::optional<std::array<float, 3>> pos;
};
