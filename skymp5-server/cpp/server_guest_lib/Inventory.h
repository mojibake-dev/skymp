#pragma once
#include "CreatedForm.h"
#include <cstdint>
#include <nlohmann/json.hpp>
#include <simdjson.h>
#include <string>
#include <tuple>
#include <vector>

class Inventory
{
public:
  enum class Worn
  {
    None = 0,
    Right,
    Left
  };

  // Doesn't parse extra data currently
  template <class Archive>
  void Serialize(Archive& archive)
  {
    archive.Serialize("entries", entries);
  }

  // TODO: get rid of this in favor of Serialize
  nlohmann::json ToJson() const;
  static Inventory FromJson(const simdjson::dom::element& element);
  static Inventory FromJson(const nlohmann::json& j);

  class ExtraData
  {
  public:
    template <class Archive>
    void Serialize(Archive& archive)
    {
      archive.Serialize("health", health)
        .Serialize("enchantmentId", enchantmentId)
        .Serialize("maxCharge", maxCharge)
        .Serialize("removeEnchantmentOnUnequip", removeEnchantmentOnUnequip)
        .Serialize("chargePercent", chargePercent)
        .Serialize("name", name)
        .Serialize("soul", soul)
        .Serialize("poisonId", poisonId)
        .Serialize("poisonCount", poisonCount)
        .Serialize("worn", worn_)
        .Serialize("wornLeft", wornLeft)
        .Serialize("createdBase", createdBase)
        .Serialize("createdEnchantment", createdEnchantment)
        .Serialize("createdPoison", createdPoison)
        .Serialize("ownerId", ownerId);
    }

    std::optional<float> health;
    std::optional<uint32_t> enchantmentId;
    std::optional<float> maxCharge;
    std::optional<bool> removeEnchantmentOnUnequip;
    std::optional<float> chargePercent;
    std::optional<std::string> name;
    std::optional<uint8_t> soul;
    std::optional<uint32_t> poisonId;
    std::optional<uint32_t> poisonCount;
    std::optional<bool> worn_;
    std::optional<bool> wornLeft;
    // CreatedForm.h: a brewed potion or poison this stack is (then baseId is
    // the game-file template the engine copies it from), the item's own
    // enchantment made at the enchanter (then enchantmentId is absent) and a
    // brewed poison on the weapon (then poisonId is absent), each by its
    // definition; absent in older records and messages, read as none
    std::optional<CreatedForm> createdBase;
    std::optional<CreatedForm> createdEnchantment;
    std::optional<CreatedForm> createdPoison;
    // the stack's owner as the player's own game holds it (ExtraOwnership's
    // form, the engine's stolen mark), R2, recorded from that game's reports
    // and never computed here. A stack with one is a stack apart
    // (EqualExceptCount), as ExtraOwnership::IsNotEqual keeps it apart in the
    // engine. An older record has none
    std::optional<uint32_t> ownerId;

    // the player's base (Skyrim.esm's Player NPC_), the owner every game
    // reads as its own player, whose stacks its engine shows free to take: a
    // record never holds it, since every game would read a stack so named
    // as its own. A game's view of a container names that game's own stacks
    // by it (PartOne::BelongingsChestView), and a reported stack naming it
    // is recorded with no owner (ActionListener's moves)
    static constexpr uint32_t kOwnPlayer = 0x7;
  };

  class Entry : public ExtraData
  {
  public:
    template <class Archive>
    void Serialize(Archive& archive)
    {
      archive.Serialize("baseId", baseId).Serialize("count", count);

      ExtraData::Serialize(archive);
    }

    Entry();
    Entry(uint32_t baseId_, uint32_t count_,
          const ExtraData& extraData_ = ExtraData());

    uint32_t baseId = 0;
    uint32_t count = 0;

    // TODO: get rid of this in favor of Serialize
    static Entry FromJson(const simdjson::dom::element& e);

    Worn GetWorn() const;
    void SetWorn(Worn worn);
    bool EqualExceptCount(const Entry& other) const;

    friend bool operator==(const Entry& lhs, const Entry& rhs)
    {
      return lhs.EqualExceptCount(rhs) && lhs.count == rhs.count;
    }

    friend bool operator!=(const Entry& lhs, const Entry& rhs)
    {
      return !(lhs == rhs);
    }
  };

  Inventory& AddItem(uint32_t baseId, uint32_t count);
  Inventory& AddItems(const std::vector<Entry>& entries);
  // the leveled roll's gap: AddItems for plain items (no extra data,
  // unworn, as a
  // script's AddItem or a leveled roll's landing adds them), each joining
  // the first plain stack of its base or appended, in the call's order, the
  // stacks read once for the call rather than once per item (a roll's 255
  // landings into a record of 4096 stacks); an item that is not plain takes
  // AddItems' own rule
  Inventory& AddPlainItems(const std::vector<Entry>& entries);
  Inventory& RemoveItems(const std::vector<Entry>& entries);
  // A stack with a created base (CreatedForm.h) holds no item of its
  // template base, so these two pass it by
  bool HasItem(uint32_t baseId) const;
  // A brewed potion's or poison's stack, named by its template base and its
  // definition (CreatedForm::SameAs)
  bool HasCreatedStack(uint32_t baseId, const CreatedForm& createdBase) const;
  // the record's own stack that a move its owner's game reported takes. The
  // reported stack, when the record holds that many of it; else, for a
  // report whose stack carries an owner the record never heard (a pickup's,
  // a take from a shop's chest: the engine marks the taker's copy), the same
  // stack with no owner, when the record holds that many of that; else the
  // report, whose removal throws
  Entry RecordedCopyOf(const Entry& reported) const;
  uint32_t GetItemCount(uint32_t baseId) const;
  uint32_t GetTotalItemCount() const;
  bool IsEmpty() const;

  std::vector<Entry> entries;

  friend bool operator==(const Inventory& lhs, const Inventory& rhs)
  {
    return lhs.entries == rhs.entries;
  }

  friend bool operator!=(const Inventory& lhs, const Inventory& rhs)
  {
    return !(lhs == rhs);
  }
};
