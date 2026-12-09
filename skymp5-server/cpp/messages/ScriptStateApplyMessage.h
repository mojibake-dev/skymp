#pragma once
#include "MessageBase.h"
#include "MsgType.h"
#include "ScriptStateTypes.h"
#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

// ADR-068 rung 3 (the script record, decision 5 and its amendment A):
// a reference's recorded scripts served to a seat, right ahead of HostGrant
// to the seat about to host the reference's cell (ApplyHostDecisions), and
// right behind the reference's create word to a seat that does not host it
// (PartOne's onSubscribe: a late joiner, a restart), with the object's
// sequence when the record was taken and its view then, the reference's
// lastAnimation (none when no animation had reached it). Server to client,
// reliable, R0 output (MpObjectReference::BuildScriptStateApply); relayed
// live, to the reference's listeners but its owner, only when an owner's
// record moved its graph state (ActionListener::OnScriptState). The receiver
// applies the scripts, then restores the graph state through its engine's
// own 3D-load restore where one is served, else replays the view where its
// own sequence for the object differs. The contract is skymp-wire's
// (wire-schema skymp.rs,
// ScriptStateApply, MsgType 77, wire id 85).
struct ScriptStateApplyMessage : public MessageBase<ScriptStateApplyMessage>
{
  static constexpr auto kMsgType =
    std::integral_constant<char,
                           static_cast<char>(MsgType::ScriptStateApply)>{};

  template <class Archive>
  void Serialize(Archive& archive)
  {
    archive.Serialize("t", kMsgType)
      .Serialize("formId", formId)
      .Serialize("fnv1a", fnv1a)
      .Serialize("seq", seq)
      .Serialize("event", event)
      .Serialize("scripts", scripts)
      .Serialize("graphVars", graphVars)
      .Serialize("graph", graph)
      .Serialize("pre", pre)
      .Serialize("made", made)
      .Serialize("doneFor", doneFor);
  }

  uint32_t formId = 0; // the reference
  uint32_t fnv1a = 0;  // the record's FNV-1a 32, the owner's
  uint32_t seq = 0;    // the object's sequence when the record was taken
  std::optional<std::string> event;       // the reference's view then
  std::vector<ScriptStateObject> scripts; // as the owner read them
  // SCHEMA_VERSION 40: the reference's graph
  // variables as kept at the serve, each with its own sequence, not stamped
  // at the record's take (at most 16); absent when none is kept
  std::optional<std::vector<ScriptStateGraphVar>> graphVars;
  // the reference's animation
  // graph state as the server keeps it from its owner's records (lowercase
  // hex of the engine's frame); absent when none is kept
  std::optional<std::string> graph;
  // since wire schema 94 (ADR-097 decision 2): the object's one-time
  // record, the per-player fields' values before the first marked visit
  // (the image a player outside doneFor gets), as the latest marked record
  // left them (the image a player in doneFor gets), and the players done,
  // each once; all three or none
  std::optional<ScriptStateImage> pre;
  std::optional<ScriptStateImage> made;
  std::optional<std::vector<uint32_t>> doneFor;
};
