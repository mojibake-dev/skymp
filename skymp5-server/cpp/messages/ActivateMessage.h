#pragma once
#include "MessageBase.h"
#include "MsgType.h"
#include <optional>
#include <type_traits>
#include <vector>

struct ActivateMessage : public MessageBase<ActivateMessage>
{
  static constexpr auto kMsgType =
    std::integral_constant<char, static_cast<char>(MsgType::Activate)>{};

  struct Data
  {
    template <class Archive>
    void Serialize(Archive& archive)
    {
      archive.Serialize("t", kMsgType)
        .Serialize("caster", caster)
        .Serialize("target", target)
        .Serialize("isSecondActivation", isSecondActivation)
        .Serialize("entry", entry)
        .Serialize("merchant", merchant)
        .Serialize("contents", contents);
    }

    uint64_t caster = 0;
    uint64_t target = 0;
    bool isSecondActivation = false;
    // SCHEMA_VERSION 40: the presser's owner's report
    // of an entry into a trigger whose world script runs on the cell's host,
    // 1 OnTriggerEnter, 2 OnTriggerLeave (a u8 on the wire); `caster` is the
    // presser (0x14 for the sender's own player, or an actor it simulates)
    // and `target` the trigger. Absent on every activation
    // (ActionListener::OnTriggerEntry; wire-schema skymp.rs, ActivateData)
    std::optional<uint32_t> entry;
    // SCHEMA_VERSION 90: a barter's hold of its merchant's container
    // (`target`), the merchant by its form id, from the sender's own player
    // (`caster` 0x14) as the barter opens (ADR-063: a container's opener
    // owns it); absent on every other activation and on the barter's close,
    // the container's plain second activation (ActionListener::OnActivate;
    // wire-schema skymp.rs, ActivateData)
    std::optional<uint32_t> merchant;
    // SCHEMA_VERSION 90: the opener's engine's contents of a container
    // (`target`) on its first activation, each base once with its count
    // above zero (wire-validate holds the item a load-order form below
    // 0xff000000, the count above zero and each base once), which the server
    // records when it holds no record of the container (ADR-063: the opener
    // owns it); absent on a second activation, an entry, a barter's hold and
    // a reference that is no container
    struct Content
    {
      template <class Archive>
      void Serialize(Archive& archive)
      {
        archive.Serialize("item", item).Serialize("count", count);
      }

      uint32_t item = 0;
      int32_t count = 0;
    };
    std::optional<std::vector<Content>> contents;
  };

  template <class Archive>
  void Serialize(Archive& archive)
  {
    archive.Serialize("t", kMsgType).Serialize("data", data);
  }

  Data data;
};
