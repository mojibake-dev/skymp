#pragma once
#include "MessageBase.h"
#include "MsgType.h"
#include <cstdint>
#include <optional>
#include <type_traits>
#include <vector>

// A player's own global variables (ADR-029's A2). Both directions, reliable.
// Server to client, after a login:
// the globals the server keeps per player, to watch, and the player's
// recorded values, which the client's game sets. Client to server: the
// watched globals whose values changed since its last report (R2: recorded
// unvalidated), naming none to watch. The latest value wins per global.
// Server to client also, with `actor`: another player's recorded values, for
// every game that sees that player's figure, naming none to watch.
struct PlayerGlobalsMessage : public MessageBase<PlayerGlobalsMessage>
{
  static constexpr auto kMsgType =
    std::integral_constant<char, static_cast<char>(MsgType::PlayerGlobals)>{};

  struct Entry
  {
    template <class Archive>
    void Serialize(Archive& archive)
    {
      archive.Serialize("global", global).Serialize("value", value);
    }

    friend bool operator==(const Entry& lhs, const Entry& rhs)
    {
      return lhs.global == rhs.global && lhs.value == rhs.value;
    }

    uint32_t global = 0; // its form id in the load order both ends share
    float value = 0.f;
  };

  template <class Archive>
  void Serialize(Archive& archive)
  {
    archive.Serialize("t", kMsgType)
      .Serialize("watch", watch)
      .Serialize("values", values)
      .Serialize("actor", actor);
  }

  std::vector<uint32_t> watch; // server to client only
  std::vector<Entry> values;
  // the player whose values these are (its server id), when another
  // player's: its figure on the receiving game holds them for the scripts
  // that game runs for it; absent for the receiver's own player
  std::optional<uint32_t> actor;
};
