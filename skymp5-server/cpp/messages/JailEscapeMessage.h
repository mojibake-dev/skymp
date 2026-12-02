#pragma once
#include "MessageBase.h"
#include "MsgType.h"
#include <cstdint>
#include <type_traits>

// The escape the prisoner's own game ran: PlayerCharacter::SetEscaping with
// its escaped argument (fn 40660), called by TESObjectDOOR::Activate (fn
// 17922) when the jailed player passes a load door. Client to server,
// reliable. The escape is that game's own: the server ends the term its record
// holds for that faction, the prisoner's belongings left in the faction's
// chest (PartOne::OnJailEscape). The contract is skymp-wire's (wire-schema
// skymp.rs, JailEscape, MsgType 90, wire id 98).
struct JailEscapeMessage : public MessageBase<JailEscapeMessage>
{
  static constexpr auto kMsgType =
    std::integral_constant<char, static_cast<char>(MsgType::JailEscape)>{};

  template <class Archive>
  void Serialize(Archive& archive)
  {
    archive.Serialize("t", kMsgType).Serialize("faction", faction);
  }

  uint32_t faction = 0; // the prison faction the engine held, never 0
};
