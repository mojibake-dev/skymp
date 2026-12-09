#pragma once
#include "MessageBase.h"
#include "MsgType.h"
#include "SpSnippetMessage.h" // SpSnippetObjectArgument
#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

// ADR-068 (the one seam): a tabled native a script ran on the engine that owns
// the call's
// subject, read at the native boundary (NativeFunctionBase::Call) from the
// call's typed frame and reported as it ran. The server judges the shape
// alone (wire-rules natives: the pair an action row or a state row kept as
// evidence, the arguments the row's count and kinds, the sender's budget,
// the subject's owner at the epoch; ActionListener::OnScriptCall) and relays
// an accepted action to the subject's other listeners as SpSnippet with the
// subject's sequence, or notes an evidence row's call for its subject
// (ProcessTrapHit's, a trap's hit on an NPC the sender simulates: the NPC's
// death evidence); a value is never judged.
// Client to server, reliable. The contract is skymp-wire's (wire-schema
// skymp.rs, ScriptCall, MsgType 75, wire id 83). Since SCHEMA_VERSION 44
// a leveled AddItem on the sender's
// own player carries `landed`, what the engine's roll put in that player's
// inventory (each base once, its count summed; empty when the roll landed
// nothing), which the server records as plain grants of bases the list can
// roll (ActionListener's RecordPlayerOwn, wire-rules player_own).
// Since SCHEMA_VERSION 92 (ADR-063) a call a scene's own fragment made of a
// row that renders on its game's own player's screen alone names its place,
// `cell`, which the server takes from that cell's host at the epoch and
// serves the call to every other game with the cell loaded (ActionListener's
// OnScriptCall, wire-rules natives' place).
struct ScriptCallMessage : public MessageBase<ScriptCallMessage>
{
  static constexpr auto kMsgType =
    std::integral_constant<char, static_cast<char>(MsgType::ScriptCall)>{};

  // one landing of a leveled roll: a base the roll put in the sender's own
  // player and how many (wire-schema ItemDelta; wire-validate holds the item
  // a load-order form below 0xff000000, the count above zero and each base
  // once)
  struct Landing
  {
    template <class Archive>
    void Serialize(Archive& archive)
    {
      archive.Serialize("item", item).Serialize("count", count);
    }

    friend bool operator==(const Landing& lhs, const Landing& rhs)
    {
      return lhs.item == rhs.item && lhs.count == rhs.count;
    }

    uint32_t item = 0;
    int32_t count = 0;
  };

  // what started the call (wire-schema ScriptCause): its kind (1 a quest
  // stage, 2 a conversation line, 3 a scene, 4 a package, 5 an interaction
  // event, 6 another player's relayed entry or press), the form at its root
  // and the kind's number (a stage, a relay's sequence, else 0)
  struct Cause
  {
    template <class Archive>
    void Serialize(Archive& archive)
    {
      archive.Serialize("kind", kind)
        .Serialize("form", form)
        .Serialize("n", n);
    }

    uint32_t kind = 0;
    uint32_t form = 0;
    uint32_t n = 0;
  };

  template <class Archive>
  void Serialize(Archive& archive)
  {
    archive.Serialize("t", kMsgType)
      .Serialize("epoch", epoch)
      .Serialize("selfId", selfId)
      .Serialize("cls", cls)
      .Serialize("fn", fn)
      .Serialize("args", args)
      .Serialize("caller", caller)
      .Serialize("handler", handler)
      .Serialize("latent", latent)
      .Serialize("landed", landed)
      .Serialize("placed", placed)
      .Serialize("localArgs", localArgs)
      .Serialize("forward", forward)
      .Serialize("cause", cause)
      .Serialize("acting", acting)
      .Serialize("answer", answer)
      .Serialize("graph", graph)
      .Serialize("cell", cell);
  }

  // the subject's owner epoch the sender holds (the cell's host epoch;
  // unread for an actor, whose owner is its simulator)
  uint32_t epoch = 0;
  // the call's subject: a method native's self, a static one's target (its
  // first argument); a load-order form, or 0x14 for the sender's own player
  uint32_t selfId = 0;
  std::string cls; // the native's Papyrus class
  std::string fn;  // the native's name
  // the call's arguments in the native's order; an unread one is empty
  std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    args;
  std::string caller;  // the calling script's type, for the log
  std::string handler; // the calling function, for the log
  bool latent = false; // the native is latent: a receiver runs its twin
  // since SCHEMA_VERSION 44: a leveled AddItem's roll as it landed on the
  // sender's own player, at most 255 (TESLeveledList's one-byte entry
  // count); absent on every other call
  std::optional<std::vector<Landing>> landed;
  // since SCHEMA_VERSION 55 (ADR-073 decision 13, the spell channel):
  // on a PlaceAtMe or PlaceActorAtMe alone, the sender's local id (0xff000000
  // and up) of the reference its engine returned; a selfId of 0xff000000 and
  // up, and an object argument whose bit is set in localArgs, name such a
  // reference by that id, which the server maps to its own copy
  std::optional<uint32_t> placed;
  std::optional<uint32_t> localArgs; // 16 bits on the wire (wire-schema)
  // since SCHEMA_VERSION 68 (the forward): true on
  // a state call the sender's engine skipped on a subject it does not own,
  // which the server sends to that subject's owner alone; absent otherwise
  std::optional<bool> forward;
  // since SCHEMA_VERSION 68 (the one script channel): what started the call,
  // delivered once; the player who acted, by its actor's id; and a player's
  // game's answer to a question about its own player
  std::optional<Cause> cause;
  std::optional<uint32_t> acting;
  std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>
    answer;
  // since SCHEMA_VERSION 80: on a call a game reports for a relayed
  // animation its own copy played, on a world object another seat owns that
  // its own player pressed, the copy's animation graph state after the play
  // (lowercase hex of the engine's frame), which the server sends to the
  // object's owner alone; absent on every other call
  std::optional<std::string> graph;
  // since SCHEMA_VERSION 92 (ADR-063): on a call a scene's own fragment made
  // of a row that renders on its game's own player's screen alone, beside its
  // cause, the cell the sender's own player stands in (a load-order form),
  // which the server takes from that cell's host at the epoch alone (R1);
  // absent on every other call
  std::optional<uint32_t> cell;
};
