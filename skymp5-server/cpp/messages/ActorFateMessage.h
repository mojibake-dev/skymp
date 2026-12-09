#pragma once
#include "MessageBase.h"
#include "MsgType.h"
#include <cstdint>
#include <type_traits>
#include <vector>

// ADR-046 decision 1, ADR-049: the server's
// roll for the game-file actors of the cells a player's engine is about to
// attach, sent once per square per player ahead of the engine's own roll at
// the reference's load (PartOne::SendFates), and again at a respawn. Server
// to client, reliable, R0: the client pins the engine's roll from it (the
// leveled base and the worn list); a fate that arrives after the engine
// rolled goes through the engine's own re-roll. At most 64 entries and 32
// worn items each (wire-validate).
struct ActorFateMessage : public MessageBase<ActorFateMessage>
{
  static constexpr auto kMsgType =
    std::integral_constant<char, static_cast<char>(MsgType::ActorFate)>{};

  // one inventory row of the record apart from the worn items: the server's
  // container roll,
  // for every seat's copy to carry instead of its own
  struct InvRow
  {
    template <class Archive>
    void Serialize(Archive& archive)
    {
      archive.Serialize("baseId", baseId).Serialize("count", count);
    }

    friend bool operator==(const InvRow& lhs, const InvRow& rhs)
    {
      return lhs.baseId == rhs.baseId && lhs.count == rhs.count;
    }

    uint32_t baseId = 0;
    uint32_t count = 0;
  };

  struct Fate
  {
    template <class Archive>
    void Serialize(Archive& archive)
    {
      archive.Serialize("refrId", refrId)
        .Serialize("baseId", baseId)
        .Serialize("level", level)
        .Serialize("worn", worn)
        .Serialize("inv", inv);
    }

    friend bool operator==(const Fate& lhs, const Fate& rhs)
    {
      return lhs.refrId == rhs.refrId && lhs.baseId == rhs.baseId &&
        lhs.level == rhs.level && lhs.worn == rhs.worn && lhs.inv == rhs.inv;
    }

    uint32_t refrId = 0; // the placement's own form id (under 0xff000000)
    // the NPC_ the roll chose, 0 when it chose none; for a placed leveled
    // item (no actor; worn and inv empty), the item its list's roll chose
    uint32_t baseId = 0;
    uint32_t level = 0; // the level the roll used (0: the old rule's roll)
    std::vector<uint32_t> worn; // the outfit roll's items, by form id
    std::vector<InvRow> inv;    // the record's other rows (wire cap 32)
  };

  template <class Archive>
  void Serialize(Archive& archive)
  {
    archive.Serialize("t", kMsgType).Serialize("fates", fates);
  }

  std::vector<Fate> fates;
};
