#pragma once
#include "MessageBase.h"
#include "MsgType.h"
#include <cstdint>
#include <optional>
#include <type_traits>

// ADR-035: the server's grant. Server to one
// client, reliable, R0: the client's game hosts the cell from now, at this
// epoch, one counter per cell that goes up at every grant, so a grant or a
// report from an older epoch is dropped. Idempotent per (cell, epoch).
// leftHour (ADR-063): the Calendar hour at which the cell's last host left
// it, with the first grant after the cell stood unhosted and never again;
// the receiving game hands it to its engine as the cell's detach time and
// the engine's own reset pass decides whether the cell is due.
struct HostGrantMessage : public MessageBase<HostGrantMessage>
{
  static constexpr auto kMsgType =
    std::integral_constant<char, static_cast<char>(MsgType::HostGrant)>{};

  template <class Archive>
  void Serialize(Archive& archive)
  {
    archive.Serialize("t", kMsgType)
      .Serialize("cell", cell)
      .Serialize("epoch", epoch)
      .Serialize("leftHour", leftHour);
  }

  uint32_t cell = 0;
  uint32_t epoch = 0;
  std::optional<uint32_t> leftHour;
};
