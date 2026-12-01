#include "SpSnippet.h"

#include "../../viet/include/Overloaded.h"
#include "MpActor.h"
#include "NetworkingInterface.h" // Format
#include "SpSnippetMessage.h"
#include <cmath>
#include <limits>
#include <spdlog/spdlog.h>
#include <variant>

SpSnippet::SpSnippet(
  const char* cl_, const char* func_,

  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>& args_,
  uint32_t selfId_)
  : cl(cl_)
  , func(func_)
  , args(args_)
  , selfId(selfId_)
{
}

Viet::Promise<VarValue> SpSnippet::Execute(MpActor* actorExecutor,
                                           SpSnippetMode mode)
{
  if (!actorExecutor->IsCreatedAsPlayer()) {
    // Return promise that never resolves in this case
    // TODO: somehow detect user instead as this breaks potential feature of
    // transferring user into an npc actor
    return Viet::Promise<VarValue>();
  }

  Viet::Promise<VarValue> promise;

  const uint32_t snippetIdx = mode == SpSnippetMode::kReturnResult
    ? actorExecutor->NextSnippetIndex(promise)
    : std::numeric_limits<uint32_t>::max();

  SpSnippetMessage message = MakeMessage(actorExecutor, snippetIdx);

  // TODO: change to SendToUser, probably was deferred only for ability to send
  // text packets
  constexpr int kChannelSpSnippet = 1;
  actorExecutor->SendToUserDeferred(message, true, kChannelSpSnippet, false);

  return promise;
}

void SpSnippet::Relay(MpActor* listener, uint32_t seq, uint8_t keep,
                      uint32_t acting)
{
  if (!listener->IsCreatedAsPlayer()) {
    return;
  }
  SpSnippetMessage message =
    MakeMessage(listener, std::numeric_limits<uint32_t>::max());
  message.seq = seq;
  if (keep != 0) {
    message.keep = keep;
  }
  if (acting != 0) {
    message.acting = ClientFormId(acting, listener);
  }
  listener->SendToUser(message, true);
}

void SpSnippet::Show(MpActor* owner, uint32_t seq, const std::string& graph)
{
  if (!owner->IsCreatedAsPlayer()) {
    return;
  }
  SpSnippetMessage message =
    MakeMessage(owner, std::numeric_limits<uint32_t>::max());
  message.seq = seq;
  message.graph = graph;
  owner->SendToUser(message, true);
}

void SpSnippet::Ask(MpActor* player)
{
  if (!player->IsCreatedAsPlayer()) {
    return;
  }
  SpSnippetMessage message =
    MakeMessage(player, std::numeric_limits<uint32_t>::max());
  message.question = true;
  player->SendToUser(message, true);
}

void SpSnippet::Answer(MpActor* asker,
                       const std::variant<bool, double, std::string,
                                          SpSnippetObjectArgument>& answer)
{
  if (!asker->IsCreatedAsPlayer()) {
    return;
  }
  SpSnippetMessage message =
    MakeMessage(asker, std::numeric_limits<uint32_t>::max());
  message.answer = answer;
  asker->SendToUser(message, true);
}

void SpSnippet::Serve(MpActor* listener, uint32_t acting)
{
  if (!listener->IsCreatedAsPlayer()) {
    return;
  }
  SpSnippetMessage message =
    MakeMessage(listener, std::numeric_limits<uint32_t>::max());
  if (acting != 0) {
    message.acting = ClientFormId(acting, listener);
  }
  listener->SendToUser(message, true);
}

SpSnippetMessage SpSnippet::MakeMessage(MpActor* actorExecutor,
                                        uint32_t snippetIdx) const
{
  // Player character is always 0x14 on client, but 0xff000000+ in our server
  // (ClientFormId; see also SpSnippetFunctionGen.cpp): the self, and since
  // a later change, every object argument too, so an applier relayed or
  // served to the game of the player it names reaches that game as its own
  // player (a standing's relationship toward a player, the SetRelationshipRank
  // a relayed fragment made under that player's acting scope: its own seat
  // holds no view of its own actor, so the server's id resolved to nothing
  // there, after a relog included). An argument a SerializeArguments call
  // mapped already reads 0x14, which keeps its id; a long id (a game-file
  // actor's, MakeLongFormId) names no player
  SpSnippetMessage message;
  message.class_ = cl;
  message.function = func;
  message.arguments = args;
  for (auto& argument : message.arguments) {
    auto* object =
      argument ? std::get_if<SpSnippetObjectArgument>(&*argument) : nullptr;
    if (object && object->formId <= std::numeric_limits<uint32_t>::max()) {
      object->formId =
        ClientFormId(static_cast<uint32_t>(object->formId), actorExecutor);
    }
  }
  message.selfId = MakeLongFormId(actorExecutor->GetParent(),
                                  ClientFormId(selfId, actorExecutor));
  message.snippetIdx = static_cast<int64_t>(snippetIdx);
  return message;
}

uint32_t SpSnippet::ClientFormId(uint32_t formId, const MpActor* listener)
{
  return listener && formId >= 0xff000000 && formId == listener->GetFormId()
    ? 0x14
    : formId;
}

VarValue SpSnippet::VarValueFromSpSnippetReturnValue(
  const std::optional<std::variant<bool, double, std::string>>& returnValue)
{
  if (!returnValue) {
    return VarValue::None();
  }
  return std::visit(
    Viet::Overloaded{
      [&](bool v) { return VarValue(v); },
      [&](double v) {
        auto rounded = static_cast<int32_t>(std::floor(v));
        if (std::abs(std::floor(v) - v) >
            std::numeric_limits<double>::epsilon()) {
          spdlog::error(
            "VarValueFromSpSnippetReturnValue - Floating point values are not "
            "yet supported, rounding down ({} -> {})",
            v, rounded);
        }
        return VarValue(rounded);
      },
      [&](const std::string& v) { return VarValue(v); } },
    *returnValue);
}

uint64_t SpSnippet::MakeLongFormId(WorldState* worldState, uint32_t formId)
{
  if (formId == 0x14 || formId >= 0xff000000) {
    return static_cast<uint64_t>(formId);
  }

  const std::shared_ptr<MpForm>& form =
    worldState->LookupFormByIdNoLoad(formId);
  auto actor = form ? form->AsActor() : nullptr;
  if (!actor) {
    return static_cast<uint64_t>(formId);
  }

  return static_cast<uint64_t>(formId) + 0x100000000;
}
