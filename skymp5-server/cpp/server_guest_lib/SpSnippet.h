#pragma once
#include "SpSnippetMessage.h" // SpSnippetObjectArgument
#include "papyrus-vm/Structures.h"
#include <cstdint>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <variant>

class MpActor;
class WorldState;

enum class SpSnippetMode
{
  kNoReturnResult,
  kReturnResult,
};

class SpSnippet
{
public:
  SpSnippet(const char* cl_, const char* func_,
            const std::vector<std::optional<std::variant<
              bool, double, std::string, SpSnippetObjectArgument>>>& args_,
            uint32_t selfId_ = 0 /*zero indicates static function call*/);

  // actorExecutor will be used to detect userId to execute SpSnippet on
  Viet::Promise<VarValue> Execute(MpActor* actorExecutor, SpSnippetMode mode);

  // ADR-068 (the one seam): a script call the subject's owner reported,
  // relayed to one listener's game: no return value, the subject's sequence
  // `seq` on the message, sent at once (MpActor::SendToUser, reliable),
  // never through the deferred queue Execute's snippets take (6.11 item 1: a
  // relay must not land behind the object's later record or relay)
  // and a look row's keep code (SpSnippetMessage's `keep`), 0
  // for none
  void Relay(MpActor* listener, uint32_t seq, uint8_t keep = 0,
             uint32_t acting = 0);

  // the one script channel: a question about `player`'s own player, sent to
  // that player's game alone (the snippet's self its own 0x14 there), which
  // watches the read and answers; and an answer, another player's game's
  // read of its own player, sent to a seat that asked
  // a shown frame (SCHEMA_VERSION 80): the snippet as a relay at the
  // subject's sequence, with the graph state another game's copy held after
  // playing it, for the subject's owner to restore
  void Show(MpActor* owner, uint32_t seq, const std::string& graph);
  void Ask(MpActor* player);
  void Answer(MpActor* asker,
              const std::variant<bool, double, std::string,
                                 SpSnippetObjectArgument>& answer);

  // ADR-068 rung 4 (the standing's serve): a recorded state's applier
  // to one listener's game behind a create word, at once, no answer and no
  // sequence (several appliers serve one subject, and a receiver drops a
  // seq at or below the last it took). `acting` names the player whose act
  // the snippet runs as (an act a script another game ran for that player
  // makes on it, ADR-086), as the listener's game names it, 0 for none
  void Serve(MpActor* listener, uint32_t acting = 0);

  static VarValue VarValueFromSpSnippetReturnValue(
    const std::optional<std::variant<bool, double, std::string>>& returnValue);

  static uint64_t MakeLongFormId(WorldState* worldState, uint32_t formId);

  // the id `listener`'s engine numbers the form `formId` by: its own player
  // is always 0x14 on its client, while the server numbers a player's actor
  // 0xff000000 and up; every other form keeps its id, and so does every form
  // for no listener. The one rule SpSnippetFunctionGen::SerializeArguments
  // maps a Papyrus argument by and MakeMessage the self and each object
  // argument by
  static uint32_t ClientFormId(uint32_t formId, const MpActor* listener);

private:
  // the message to `actorExecutor`'s game, its self as that engine numbers it
  SpSnippetMessage MakeMessage(MpActor* actorExecutor,
                               uint32_t snippetIdx) const;

  const char* const cl;
  const char* const func;
  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>& args;
  const uint32_t selfId;
};
