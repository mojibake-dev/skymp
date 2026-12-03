#pragma once
#include "MessageBase.h"
#include "MsgType.h"
#include <cstdint>
#include <optional>
#include <type_traits>
#include <vector>

// The arrested player's own game reports its arrest as its engine starts it
// (GoToPrison), before the strip's moves. Client to server, reliable. The
// arrest is that game's own: the server records the jail term and its end on
// the shared clock, and takes the strip and the outfit for the arrest's
// window (PartOne::OnArrest). The contract is skymp-wire's (wire-schema
// skymp.rs, Arrest, MsgType 86, wire id 94).
struct ArrestMessage : public MessageBase<ArrestMessage>
{
  static constexpr auto kMsgType =
    std::integral_constant<char, static_cast<char>(MsgType::Arrest)>{};

  // one item of the jail outfit the engine put on the player (since
  // SCHEMA_VERSION 86)
  struct OutfitItem
  {
    template <class Archive>
    void Serialize(Archive& archive)
    {
      archive.Serialize("item", item).Serialize("count", count);
    }

    friend bool operator==(const OutfitItem& lhs, const OutfitItem& rhs)
    {
      return lhs.item == rhs.item && lhs.count == rhs.count;
    }

    uint32_t item = 0;
    int32_t count = 0;
  };

  template <class Archive>
  void Serialize(Archive& archive)
  {
    archive.Serialize("t", kMsgType)
      .Serialize("faction", faction)
      .Serialize("days", days)
      .Serialize("outfit", outfit);
  }

  uint32_t faction = 0; // the crime faction that jailed the player, never 0
  uint32_t days = 0;    // the sentence its engine set, 1 to 7 game days
  // since SCHEMA_VERSION 86: the jail outfit its engine put on the player in
  // this arrest (InventoryChanges::InitOutfitItems, which raises no container
  // event), each base once; absent on an arrest that strips nothing
  std::optional<std::vector<OutfitItem>> outfit;
};
