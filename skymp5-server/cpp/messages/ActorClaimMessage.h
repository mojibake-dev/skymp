#pragma once
#include "MessageBase.h"
#include "MsgType.h"
#include <cstdint>
#include <optional>
#include <type_traits>

// ADR-052: a player asks for an NPC another
// player's game simulates, for a dialogue (claim true), or gives it back
// (claim false). Client to server, reliable, R0: the server grants when the
// claimant stands in the actor's cell within activation reach and the actor
// is an NPC, alive, not in combat and unclaimed
// (ActionListener::OnActorClaim); the word names the claimant as the simulator
// for the claim's lease. Since SCHEMA_VERSION 47 (ADR-073 decision 6,
// step 5a) a claim or a release names its purpose: absent or 0 a talk as
// before, 1 a quest's lead (`quest` and `package`: the quest's own package
// running on the actor, which fills one of its aliases), 2 a scene
// the sender's seat started (`quest` and `scene`), each absent unless
// set, so a talk reads and writes as before. A lead's release may say `why`: 1
// the sender's game started a package that is not one of
// the quest's own, 2 the actor is no longer loaded in the sender's game; its
// own report (R2). Since SCHEMA_VERSION 76 a purpose 3 is a force-greet
// (`package`: the actor's ForceGreet package as its host reports it
// running), run on the claimant's game for its own player; a talk's gates
// but the reach. Since SCHEMA_VERSION 84 a purpose 4 is a crime's witness
// (no form): granted when the actor's host last reported seeing the
// claimant. The contract is skymp-wire's (wire-schema skymp.rs,
// ActorClaim, MsgType 56, wire id 64).
struct ActorClaimMessage : public MessageBase<ActorClaimMessage>
{
  static constexpr auto kMsgType =
    std::integral_constant<char, static_cast<char>(MsgType::ActorClaim)>{};

  template <class Archive>
  void Serialize(Archive& archive)
  {
    archive.Serialize("t", kMsgType)
      .Serialize("idx", idx)
      .Serialize("claim", claim)
      .Serialize("purpose", purpose)
      .Serialize("quest", quest)
      .Serialize("package", package)
      .Serialize("scene", scene)
      .Serialize("why", why);
  }

  uint32_t idx = 0;
  bool claim = true;
  // since SCHEMA_VERSION 47: 0 a talk, 1 a lead, 2 a scene, and since 76 3
  // a force-greet (a u8 on the wire); absent means a talk
  std::optional<uint32_t> purpose;
  // a lead's or a scene's QUST, in the load order both ends share
  std::optional<uint32_t> quest;
  // a lead's PACK, the package the sender's engine runs on the actor; a
  // force-greet's, the package the actor's host reports
  std::optional<uint32_t> package;
  // a scene's SCEN
  std::optional<uint32_t> scene;
  // since SCHEMA_VERSION 49, a lead's release only: 1 its game
  // left the quest's own packages, 2 its game unloaded the actor (a u8 on
  // the wire); absent or 0 a release
  std::optional<uint32_t> why;
};
