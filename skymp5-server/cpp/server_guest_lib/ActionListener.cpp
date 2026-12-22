#include "ActionListener.h"
#include "AnimationSystem.h"
#include "ConditionsEvaluator.h"
#include "ConsoleCommands.h"
#include "CrimeReach.h"
#include "CropRegeneration.h"
#include "Exceptions.h"
#include "GetBaseActorValues.h"
#include "HitData.h"
#include "LocationalDataUtils.h"
#include "MathUtils.h"
#include "MovementValidation.h"
#include "MpObjectReference.h"
#include "MsgType.h"
#include "Overloaded.h"
#include "ShoutSnippets.h"
#include "TeleportMessage.h"
#include "WorldState.h"
#include "gamemode_events/CustomEvent.h"
#include "gamemode_events/EatItemEvent.h"
#include "gamemode_events/UpdateAppearanceAttemptEvent.h"
#include "gamemode_events/UpdateEquipmentAttemptEvent.h"
#include "libespm/ACHR.h"
#include "libespm/ALCH.h"
#include "libespm/CONT.h"
#include "libespm/Convert.h"
#include "libespm/ENCH.h"
#include "libespm/GLOB.h"
#include "libespm/GMST.h"
#include "libespm/HDPT.h"
#include "libespm/LVLI.h"
#include "libespm/MOVT.h"
#include "libespm/NPC_.h"
#include "libespm/ObjectBounds.h"
#include "libespm/PACK.h"
#include "libespm/QUST.h"
#include "libespm/RACE.h"
#include "libespm/REFR.h"
#include "libespm/SCEN.h"
#include "libespm/SHOU.h"
#include "libespm/SPEL.h"
#include "libespm/ScriptData.h"
#include "libespm/Utils.h"
#include "libespm/WEAP.h"
#include "papyrus-vm/Utils.h"
#include "script_classes/PapyrusObjectReference.h"
#include "script_objects/EspmGameObject.h"
#include "wire_bridge_cxx/rules.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <spdlog/spdlog.h>
#include <unordered_map>
#include <unordered_set>

#include "ArrowShotMessage.h"
#include "CustomPacketMessage.h"
#include "PlayerRelations.h"
#include "SpSnippet.h"
#include "UpdateAnimVariablesMessage.h"
#include "UpdateEquipmentMessage.h"

namespace FormIdCasts {
uint32_t LongToNormal(uint64_t longFormId)
{
  return static_cast<uint32_t>(longFormId % 0x100000000);
}
}

namespace {
// "Reanimation is any player's, on any body": the effect among `effects` whose
// archetype is Reanimate,
// by its MGEF record (libespm MGEF::DATA::effectType, DATA 0x40;
// EffectType::Reanimate is 22, the value CommonLibSSE-NG names kReanimate in
// include/RE/E/EffectArchetypes.h:32), or none. An effect whose record the
// server cannot read is no reanimation.
std::optional<uint32_t> ReanimateEffectOf(
  WorldState* worldState, const std::vector<espm::Effects::Effect>& effects)
{
  for (const auto& effect : effects) {
    try {
      if (espm::GetData<espm::MGEF>(effect.effectId, worldState)
            .data.effectType == espm::MGEF::EffectType::Reanimate) {
        return effect.effectId;
      }
    } catch (std::exception& e) {
      spdlog::warn("ReanimateEffectOf - effect {:x}: {}", effect.effectId,
                   e.what());
    }
  }
  return std::nullopt;
}
}

MpActor* ActionListener::ActorUpdatableBy(uint32_t idx,
                                          Networking::UserId userId,
                                          MsgType msgType)
{
  // slice 4's counters: the row this outcome lands in
  const auto count = [&](bool accepted, bool foreign) {
    if (msgType != MsgType::Invalid) {
      partOne.serverState.CountStream(userId, static_cast<uint8_t>(msgType),
                                      accepted, foreign);
    }
  };
  MpActor* myActor = partOne.serverState.ActorByUser(userId);
  // The old behavior is doing nothing in that case. This is covered by tests
  if (!myActor) {
    spdlog::warn("SendToNeighbours - No actor assigned to user");
    count(false, false);
    return nullptr;
  }

  MpForm* form = partOne.worldState.LookupFormByIdx(idx);
  MpActor* actor = form ? form->AsActor() : nullptr;
  if (!actor) {
    spdlog::error("SendToNeighbours - Target actor doesn't exist");
    count(false, false);
    return nullptr;
  }

  if (idx != myActor->GetIdx()) {
    // Possible fix for "players link to each other" bug
    // See also PartOne::SetUserActor
    Networking::UserId actorsOwningUserId =
      partOne.serverState.UserByActor(actor);
    if (actorsOwningUserId != Networking::InvalidUserId) {
      spdlog::error("SendToNeighbours - No permission to update actor {:x} "
                    "(already owned by user {})",
                    actor->GetFormId(), actorsOwningUserId);
      count(false, true);
      return nullptr;
    }

    // ADR-035: an actor no user plays is
    // the host's of its cell; a report from any other game is dropped and
    // nothing is sent back (the client's HostService knows its grants)
    if (partOne.worldState.HostOf(*actor) != myActor) {
      if (idx == 0) {
        spdlog::warn("SendToNeighbours - idx=0, <Message>::ReadJson or "
                     "similar is probably incorrect");
      }
      spdlog::error("SendToNeighbours - No permission to update actor {:x} "
                    "(not the host of its cell)",
                    actor->GetFormId());
      count(false, true);
      return nullptr;
    }
  }

  count(true, false);
  return actor;
}

void ActionListener::RelayToListeners(MpActor& actor,
                                      Networking::PacketData data,
                                      size_t length, bool reliable,
                                      Networking::UserId sender)
{
  // the host's own game has the truth of an
  // actor it hosts (its engine moved it), so its report goes to every other
  // listener and not back to it: the echo replayed the actor's own turn and
  // movement events on the actor and spun it (on the host's
  // screen
  // too). A player's own actor keeps the echo it always had.
  MpActor* senderActor = sender == Networking::InvalidUserId
    ? nullptr
    : partOne.serverState.ActorByUser(sender);
  const bool hosted = senderActor && senderActor != &actor;
  for (auto listener : actor.GetActorListeners()) {
    if (hosted && listener == senderActor) {
      continue;
    }
    auto targetuserId = partOne.serverState.UserByActor(listener);
    if (targetuserId != Networking::InvalidUserId) {
      partOne.GetSendTarget().Send(targetuserId, data, length, reliable);
    }
  }
}

MpActor* ActionListener::SendToNeighbours(uint32_t idx,
                                          Networking::UserId userId,
                                          Networking::PacketData data,
                                          size_t length, bool reliable,
                                          MsgType msgType)
{
  MpActor* actor = ActorUpdatableBy(idx, userId, msgType);
  if (actor) {
    RelayToListeners(*actor, data, length, reliable, userId);
  }
  return actor;
}

MpActor* ActionListener::SendToNeighbours(uint32_t idx,
                                          const RawMessageData& rawMsgData,
                                          bool reliable, MsgType msgType)
{
  return SendToNeighbours(idx, rawMsgData.userId, rawMsgData.unparsed,
                          rawMsgData.unparsedLength, reliable, msgType);
}

size_t ActionListener::RelayCast(MpActor& caster, const MpActor& sender,
                                 const SpellCastData& data)
{
  SpellCastMessage relay;
  relay.data = data;
  // ADR-060: a reanimate at a dead body
  // reaches every other game as any cast's look; the body's host used to be
  // skipped for the server's own Spell.Cast snippet there, retired with
  // the commanded claim (the caster's own engine runs the effect, the body
  // is its seat's from the hit; the former host's copy is a puppet and
  // stands by the server's live word, as ADR-060 assumes)
  size_t games = 0;
  for (auto listener : caster.GetActorListeners()) {
    // A relay is one game's report for the other games, so only a listener
    // with a user hears it, and directly. GetActorToSendTo hands an offline
    // listener's copy (a game-file or server-made NPC in reach) to its
    // cell's host, and when the caster is hosted that host is the very game
    // that reported the cast: it received one SpellCast per NPC it hosted
    // near the caster and cast each copy on
    // its live atronach, a real bolt every time.
    // UpdateHoster, CastBondProc and PlayTeleportVanish skip such listeners
    // the same way. The sender's own actor is skipped as before.
    if (listener == &sender ||
        partOne.serverState.UserByActor(listener) ==
          Networking::InvalidUserId) {
      continue;
    }
    listener->SendToUser(relay, true);
    ++games;
  }
  return games;
}

void ActionListener::OnCustomPacket(const RawMessageData& rawMsgData,
                                    const CustomPacketMessage& msg)
{
  simdjson::dom::parser parser;
  auto content = parser.parse(msg.contentJsonDump).value();
  for (auto& listener : partOne.GetListeners()) {
    listener->OnCustomPacket(rawMsgData.userId, content);
  }
}

void ActionListener::OnUpdateMovement(const RawMessageData& rawMsgData,
                                      const UpdateMovementMessage& msg)
{
  // Validate, then relay: a move the server rejects must not reach the
  // neighbours (Movement)
  MpActor* actor = nullptr;
  bool hostedCellChange = false;
  bool passed = false;
  // "The body's rest", ADR-067: the report is
  // a dead NPC's, from the body's owner, inside its settle window; and that
  // owner, the sender (the settling line names it)
  bool bodySample = false;
  uint32_t bodySender = 0;
  const uint64_t nowMs = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
  {
    // the cell-change rule: a hosted actor's
    // report is its cell's host's; one naming another cell is accepted when
    // the sender hosts the destination and the cell it leaves is unhosted or
    // the sender's too (npc-handoff's row otherwise: dropped, logged)
    MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);
    MpForm* form = partOne.worldState.LookupFormByIdx(msg.idx);
    MpActor* moved = form ? form->AsActor() : nullptr;
    // ADR-068 rung 4 (WorldGlobal 80): a player's own movement report
    // (its first, past the login's load block) makes its seat eligible to
    // stream the world's globals
    if (myActor && moved == myActor) {
      partOne.WorldStreamerMoved(*myActor);
    }
    if (myActor && moved && moved != myActor &&
        partOne.serverState.UserByActor(moved) == Networking::InvalidUserId) {
      const NiPoint3 destPos{ msg.data.pos[0], msg.data.pos[1],
                              msg.data.pos[2] };
      const auto destCell =
        partOne.worldState.CellOf(msg.data.worldOrCell, destPos);
      // "The body's rest", ADR-067 decision
      // 4: a dead NPC's movement report is a BODY sample, never a
      // stand-up: the message's healthPercentage and isDead are not read
      // on this path, and a stand-up is OnHostedActorState's alone, from
      // the health the host samples. The corpse is a physics object, a row
      // of the prop table (physics rung 5a, ADR-071 decision 5: a dead
      // actor's row is owned by the death's simulator): its owner
      // (PartOne::PropOwnerOf: the engine that simulated the actor at its
      // death while its row is live, else the host of the cell the record
      // stands in, one owner table for props and bodies) moves the record
      // with its ragdoll for the settle window (WorldState::bodySettleMs)
      // and the record keeps the pose the ragdoll rests at (its samples
      // still for the dwell, which returns the row to the host), so a
      // watcher places its corpse there and the loot reach measures from it
      // (without it, a watcher's body lay 1,700 units down Bleak
      // Falls' slope while the record kept the death point). Every other
      // seat's report is refused (E_PROP_NOT_OWNER), and once at rest so is
      // the owner's (E_BODY_AT_REST), until a later claim (a drag or a
      // push: rung 5). Declared narrowings: a body nobody simulated at its
      // death is its cell's host's alone (a follower or a claimant after
      // it is refused, where the first simulator to report claimed it
      // before); the owner's departure or unload of the death's cell
      // returns the row to the host with its word mid-settle, so
      // the new host's samples move the record from then; and the row keeps
      // the death's cell, which this path never moves (rung 5's stream
      // does). R2: the owner's ragdoll is recorded, not judged,
      // inside the movement bounds below. Each refusal is said once a
      // minute per sender and body, the rest counted, its line "moves body"
      // (apart from the prop stream's "moves prop"). A body dead since
      // before this process or placed dead has no window and no row here
      // and keeps the host's samples as before (TODO: its rest at load,
      // with the prop claim)
      // physics rung 5: a body whose prop row another
      // seat holds live (its drag, its push, and a living actor's knock: the
      // live-body kind) has that seat as its one writer, a dead body with no
      // settle record too (one dead before this process, which the branch
      // below never sees): every other report is refused, the host's settle
      // samples of its own copy among them, and a knocked NPC's host's
      // samples while the gripper or the shouter streams its ragdoll
      const uint32_t bodyLiveOwner = partOne.PropLiveOwner(*moved);
      const bool bodyHeldElsewhere =
        bodyLiveOwner != 0 && bodyLiveOwner != myActor->GetFormId();
      if (bodyHeldElsewhere ||
          (moved->IsDead() && moved->IsFateRespawned() &&
           moved->HasBodySettle())) {
        const auto refuseBody = [&](const char* code, const std::string& why) {
          // the throttle per code, sender and body: a NOT_OWNER line must
          // not silence an AT_REST line seconds later, nor mix their counts
          static std::map<
            std::tuple<std::string, uint32_t, uint32_t>,
            std::pair<std::chrono::steady_clock::time_point, uint32_t>>
            refusals;
          auto& [since, count] = refusals[{
            std::string(code), myActor->GetFormId(), moved->GetFormId() }];
          const auto now = std::chrono::steady_clock::now();
          ++count;
          if (since.time_since_epoch().count() == 0 ||
              now - since >= std::chrono::minutes(1)) {
            spdlog::warn("[verb:npc-fate] {}: {:x} moves body {:x} to "
                         "({:.0f}, {:.0f}, {:.0f}); {}; dropped, {} "
                         "refusal(s) since the last line",
                         code, myActor->GetFormId(), moved->GetFormId(),
                         destPos.x, destPos.y, destPos.z, why, count);
            since = now;
            count = 0;
          }
          // a foreign refusal in the stream counters, as ActorUpdatableBy's
          // "not the host" is
          partOne.serverState.CountStream(
            rawMsgData.userId, static_cast<uint8_t>(MsgType::UpdateMovement),
            false, true);
        };
        if (bodyHeldElsewhere) {
          refuseBody("E_PROP_NOT_OWNER",
                     fmt::format("{:x} simulates it (its row's, a touch's)",
                                 bodyLiveOwner));
          return;
        }
        // the window may have ended since the last sweep
        moved->SettleBodyIfDue(nowMs);
        if (moved->IsBodyAtRest()) {
          const auto& rest = moved->GetPos();
          refuseBody(
            "E_BODY_AT_REST",
            fmt::format("the body is at rest at ({:.0f}, {:.0f}, {:.0f}) "
                        "since {} ms; a later claim (a drag, a push: the "
                        "prop claim) wakes it",
                        rest.x, rest.y, rest.z,
                        nowMs >= moved->BodyRestAtMs()
                          ? nowMs - moved->BodyRestAtMs()
                          : 0u));
          return;
        }
        // the one owner table's answer: the live row's owner, else the
        // host of the record's cell
        const uint32_t owner = partOne.PropOwnerOf(*moved);
        if (owner != myActor->GetFormId()) {
          refuseBody(
            "E_PROP_NOT_OWNER",
            owner == 0
              ? std::string("nobody simulates it (no live row, and nobody "
                            "hosts the cell its record stands in)")
              : partOne.PropLiveOwner(*moved) == owner
              ? fmt::format("{:x} simulates it (its row's, the engine that "
                            "simulated it at its death)",
                            owner)
              : fmt::format("{:x} simulates it (the host of the cell its "
                            "record stands in, its row nobody's)",
                            owner));
          return;
        }
        bodySample = true;
        bodySender = owner;
      }
      auto verdict =
        partOne.MayMoveActor(*myActor, *moved, msg.data.worldOrCell, destPos);
      if (verdict == PartOne::MoveVerdict::Refuse && bodySample &&
          destCell.has_value() &&
          destCell == partOne.worldState.CellOf(*moved)) {
        // the body's owner inside the record's cell: the cell-host rule
        // stands aside for the ragdoll's owner within the window (ADR-063,
        // ownership, not permission; a host change mid-ragdoll leaves the
        // body with its mover while its game keeps the cell loaded, its
        // unload or departure returning the row); a roll across a cell
        // border keeps the cell-change rule
        verdict = PartOne::MoveVerdict::Accept;
      }
      if (verdict == PartOne::MoveVerdict::Refuse) {
        // one warn line a minute per actor, the rest counted (npc-handoff
        // (e): Stump's 751 lines in five minutes)
        static std::unordered_map<
          uint32_t, std::pair<std::chrono::steady_clock::time_point, uint32_t>>
          refusals;
        auto& [since, count] = refusals[moved->GetFormId()];
        const auto now = std::chrono::steady_clock::now();
        ++count;
        if (since.time_since_epoch().count() != 0 &&
            now - since < std::chrono::minutes(1)) {
          partOne.serverState.CountStream(
            rawMsgData.userId, static_cast<uint8_t>(MsgType::UpdateMovement),
            false);
          return;
        }
        spdlog::warn("ActionListener::OnUpdateMovement - cell-host: {:x} may "
                     "not move {:x} to cell {:x} (it simulates the actor "
                     "nowhere it may take it: not its cell, not a cell it "
                     "hosts, not a follow it can vouch for); dropped, {} "
                     "refusal(s) since the last line",
                     myActor->GetFormId(), moved->GetFormId(),
                     destCell.value_or(0), count);
        since = now;
        count = 0;
        partOne.serverState.CountStream(
          rawMsgData.userId, static_cast<uint8_t>(MsgType::UpdateMovement),
          false);
        return;
      }
      hostedCellChange =
        destCell.has_value() && destCell != partOne.worldState.CellOf(*moved);
      passed = verdict == PartOne::MoveVerdict::Pass;
      if (hostedCellChange) {
        spdlog::info("ActionListener::OnUpdateMovement - cell-host: {:x} {} "
                     "{:x} into cell {:x}, which {}",
                     myActor->GetFormId(),
                     verdict == PartOne::MoveVerdict::Follow ? "follows"
                       : passed                              ? "passes"
                                                             : "moves",
                     moved->GetFormId(), *destCell,
                     verdict == PartOne::MoveVerdict::Follow
                       ? (partOne.GetCellHost(*destCell).hosted
                            ? "another game hosts, within the pass margin "
                              "(the crossing host keeps it)"
                            : "nobody hosts")
                       : passed ? "another game hosts (the "
                                  "simulation passes with it)"
                                : "it hosts");
      }
      if (hostedCellChange) {
        // a hosted cell change, the viewer's half (without it, the host's
        // engine walked Alvor into the inn
        // and the other seat's engine kept him at the door): the record's
        // move re-subscribes it on the destination's grid, so every viewer
        // outside it is dropped at once and a dropped view moves nothing.
        // Before that, each listening game but the host's gets a Teleport
        // for the actor, the reliable channel ahead of the DestroyActor, so
        // its engine moves its own reference into the record's cell
        // (remoteServer's onTeleportMessage, moveRefrToPosition).
        TeleportMessage teleport;
        teleport.idx = moved->GetIdx();
        teleport.pos = { destPos.x, destPos.y, destPos.z };
        teleport.rot = { msg.data.rot[0], msg.data.rot[1], msg.data.rot[2] };
        teleport.worldOrCell = msg.data.worldOrCell;
        // only the games the move unsubscribes (outside the destination's
        // 3x3, and not holding the destination loaded, which keeps them
        // listening: ForceSubscriptionsUpdate): a border crossed inside a
        // seat's grid or its loaded cells rides the relay as every other
        // step, no snap (unfiltered, the teleports came to about thirty such
        // lines in four minutes for Riverwood's walkers)
        const auto& staying = partOne.worldState.GetNeighborsByPosition(
          msg.data.worldOrCell, static_cast<int16_t>(destPos.x / 4096),
          static_cast<int16_t>(destPos.y / 4096));
        std::vector<uint32_t> destLoaders;
        if (destCell && partOne.worldState.cellLoadersOf) {
          destLoaders = partOne.worldState.cellLoadersOf(*destCell);
        }
        size_t told = 0;
        for (MpObjectReference* listener : moved->GetListeners()) {
          MpActor* viewer = listener ? listener->AsActor() : nullptr;
          if (!viewer || viewer == myActor || staying.count(viewer) ||
              std::find(destLoaders.begin(), destLoaders.end(),
                        viewer->GetFormId()) != destLoaders.end()) {
            continue;
          }
          const auto viewerUser = partOne.serverState.UserByActor(viewer);
          if (viewerUser == Networking::InvalidUserId) {
            continue;
          }
          partOne.GetSendTarget().Send(viewerUser, teleport, true);
          ++told;
        }
        if (told) {
          spdlog::info(
            "ActionListener::OnUpdateMovement - npc-handoff: {:x}'s "
            "move into {:x} told to {} viewing game(s) as a "
            "Teleport ahead of their unsubscribe",
            moved->GetFormId(), destCell.value_or(0), told);
        }
      }
      actor = moved;
    } else {
      actor =
        ActorUpdatableBy(msg.idx, rawMsgData.userId, MsgType::UpdateMovement);
    }
  }
  if (actor) {
    // a teleport the server made (MpActor::Teleport sets the flag): the
    // player's reports from anywhere else were sent before it, so the
    // movement rule waits for one from where the server put it (arrivals).
    // Upstream sent the next report
    // back with a snap back (kInfinityPos) and a second stale report then
    // took the record back: a server teleport landed a little, or not at
    // all (MoveTo). A hosted actor keeps upstream's.
    const bool teleportFlag = actor->GetTeleportFlag();
    actor->SetTeleportFlag(false);
    const bool isPlayersOwn =
      partOne.serverState.ActorByUser(rawMsgData.userId) == actor;

    static const NiPoint3 kInfinityPos = {
      std::numeric_limits<float>::infinity(),
      std::numeric_limits<float>::infinity(),
      std::numeric_limits<float>::infinity()
    };

    auto& espmFiles = actor->GetParent()->espmFiles;

    const auto& currentPos = actor->GetPos();
    const auto& currentRot = actor->GetAngle();
    const auto& currentCellOrWorld = actor->GetCellOrWorld();

    if (teleportFlag && isPlayersOwn) {
      partOne.ExpectArrival(actor->GetFormId(),
                            currentCellOrWorld.ToFormId(espmFiles),
                            currentPos.x, currentPos.y);
    }

    bool placed = false;
    if (!MovementValidation::Validate(
          partOne, currentPos, currentRot, currentCellOrWorld,
          teleportFlag && !isPlayersOwn
            ? kInfinityPos
            : NiPoint3{ msg.data.pos[0], msg.data.pos[1], msg.data.pos[2] },
          FormDesc::FromFormId(msg.data.worldOrCell, espmFiles),
          rawMsgData.userId, actor, espmFiles, &placed, hostedCellChange)) {
      return;
    }

    // the teleport snap, playtest
    // twenty-three: a jump under 1024 units slid on every other screen: a
    // move the server vouches for as a jump tells the other games to place
    // the figure at the report that follows, reliably and before it
    if (placed) {
      ActorJumpMessage jump;
      jump.idx = msg.idx;
      for (auto listener : actor->GetActorListeners()) {
        if (listener != actor) {
          listener->GetActorToSendTo().SendToUser(jump, true);
        }
      }
    }

    // "The body's rest", ADR-067: the sample
    // that puts a body at rest is the record's final one, so it goes to
    // the other games reliably, as a prop's does at sleep (ADR-058); the
    // ragdoll's samples before it ride the unreliable relay as any step
    const NiPoint3 reportedPos{ msg.data.pos[0], msg.data.pos[1],
                                msg.data.pos[2] };
    const NiPoint3 reportedRot{ msg.data.rot[0], msg.data.rot[1],
                                msg.data.rot[2] };
    const bool bodyRests =
      bodySample && actor->BodySampleRests(reportedPos, reportedRot, nowMs);
    RelayToListeners(*actor, rawMsgData.unparsed, rawMsgData.unparsedLength,
                     bodyRests, rawMsgData.userId);

    // the player's grid square may have
    // moved, and with it the cells the server's grid gives it (a cell
    // already loaded that the grid now reaches is granted here)
    if (isPlayersOwn) {
      partOne.RefreshReach(*actor);
    }

    // the first movement after a login
    // means the player's own world is up, so its map can be shown, what it
    // learned of its ingredients taught again, its favorites marked again, its
    // RaceMenu look applied again, its actor values and progress, and its
    // shouts and words of power. Its own globals go at the login itself
    // (PartOne::SetUserActor): the client
    // holds them until its first in-game update, ahead of the scripts
    // that read them at their first check.
    // the login's jail pass runs after this report's own write below, so the
    // release's teleport is the record's last word
    bool loginPass = false;
    if (actor == partOne.serverState.ActorByUser(rawMsgData.userId) &&
        actor->TakeMapMarkersPending()) {
      loginPass = true;
      SendMapMarkers(*actor);
      SendWorldForms(*actor);
      // its own relations to the players' faction after the world's, which
      // name none of them
      partOne.ServePlayerRelations(*actor);
      SendIngredientEffects(*actor);
      SendFavorites(*actor);
      SendRaceMenuPreset(*actor);
      SendActorValues(*actor);
      // a known word's shout the record lacks (a word
      // wall's word recorded before the wall recorded its shout) goes into
      // the record first, so the record sent below gives it back
      partOne.RecordShoutsOfKnownWords(*actor);
      SendShoutRecord(*actor);
      // the enchantments it learned by disenchanting, known again (a
      // relaunched engine starts with none)
      SendKnownEnchantments(*actor);
    }

    if (!msg.data.isBlocking) {
      actor->IncreaseBlockCount();
    } else {
      actor->ResetBlockCount();
    }

    // a jump the server permitted (COC) may land in another cell: the record
    // moves there as a teleport
    // moves it, and SetPos below attaches it to that cell's grid
    const auto newCellOrWorld =
      FormDesc::FromFormId(msg.data.worldOrCell, espmFiles);
    // npc-handoff (d) through a door (ADR-047's note): a pass
    // into a cell whose grid the sender does not share (an interior from
    // outside, or the way back) unsubscribes the sender at the move below,
    // so its word goes first, while it still holds the view: its engine
    // demotes the copy it walked through instead of running it on indoors
    if (passed && hostedCellChange) {
      if (MpActor* sender =
            partOne.serverState.ActorByUser(rawMsgData.userId)) {
        actor->TellHostedByOther(*sender);
      }
    }
    // ADR-063 as amended: a player's body
    // another player's grip holds has that gripper's samples as its one
    // writer (OnPropTransform) until the gripper's rest returns it; the
    // player's own reports lag them by the follow's delay, so they move no
    // record meanwhile, its cell no more than its position (a cell change
    // alone would leave the record in one cell with another's coordinates,
    // and a throw's sample measured from a lagging record could pass the
    // step allowance and be refused); its rotation and its relay stand
    const uint32_t bodyHeldBy =
      isPlayersOwn ? partOne.PropLiveOwner(*actor) : 0;
    const bool ownWriter = bodyHeldBy == 0 || bodyHeldBy == actor->GetFormId();
    if (ownWriter && newCellOrWorld != actor->GetCellOrWorld()) {
      actor->SetCellOrWorldObsolete(newCellOrWorld);
    }
    if (ownWriter) {
      actor->SetPos(
        NiPoint3{ msg.data.pos[0], msg.data.pos[1], msg.data.pos[2] },
        SetPosMode::CalledByUpdateMovement);
    }
    // at the first movement after a login, the player's jail term goes to
    // its game (served or not: a served one its own game then releases, the
    // server moving nothing), and its bounty per hold. After the report's
    // own write above, so a release this pass records reads where the
    // player's own game has it
    if (loginPass) {
      partOne.TellJailTermAtLogin(*actor);
      partOne.TellCrimeRecord(*actor);
    }

    // ADR-048's B: a game-file actor's
    // heights from its host's samples, a fall report's evidence
    if (actor->IsFateRespawned()) {
      actor->RecordHeight(msg.data.pos[2], std::chrono::steady_clock::now());
    }
    // npc-handoff (d), ADR-047: the record stands in
    // the destination now, so its simulator is that cell's host; the word
    // goes out per actor (UpdateHoster): the new host's game
    // hears "not hosted by other" and goes live from the relayed point, every
    // other listener, the sender's game first, hears "hosted by other" and
    // demotes its copy. Without this the sender's
    // engine walked Sigrid live where the other game held her record.
    if (passed) {
      MpActor* newHost = partOne.worldState.HostOf(*actor);
      // the hand-off's settle (Hod 0x1348a at the
      // Sleeping Giant's door): the passing report itself
      // goes to the new host's game reliably, ahead of the word on the same
      // channel, so its promote places the copy at the door's far side (the
      // puppet's last sample, puppetService) and not where the copy stood;
      // the unreliable relay of the same report may land after the word, on
      // a live actor that ignores it, or not at all
      const auto newHostUser = newHost
        ? partOne.serverState.UserByActor(newHost)
        : Networking::InvalidUserId;
      if (newHostUser != Networking::InvalidUserId && rawMsgData.unparsed &&
          rawMsgData.unparsedLength > 0) {
        partOne.GetSendTarget().Send(newHostUser, rawMsgData.unparsed,
                                     rawMsgData.unparsedLength, true);
      }
      actor->UpdateHoster(newHost ? newHost->GetFormId() : 0);
      spdlog::info("ActionListener::OnUpdateMovement - npc-handoff: {:x} "
                   "now simulates {:x} in cell {:x} from the passing report, "
                   "sent to it reliably ahead of the word; the sender's game "
                   "is told to demote",
                   newHost ? newHost->GetFormId() : 0u, actor->GetFormId(),
                   partOne.worldState.CellOf(*actor).value_or(0));
    }
    actor->SetAngle(
      NiPoint3{ msg.data.rot[0], msg.data.rot[1], msg.data.rot[2] },
      SetAngleMode::CalledByUpdateMovement);
    // the body's sample, after the record took it: the rest, when the
    // samples held still for the dwell, saves the record at once and ends
    // the window
    if (bodySample) {
      actor->NoteBodySample(reportedPos, reportedRot, nowMs, bodySender);
    }
    actor->SetAnimationVariableBool(
      AnimationVariableBool::kVariable_bInJumpState, msg.data.isInJumpState);
    actor->SetAnimationVariableBool(
      AnimationVariableBool::kVariable__skymp_isWeapDrawn,
      msg.data.isWeapDrawn);
    actor->SetAnimationVariableBool(
      AnimationVariableBool::kVariable_IsBlocking, msg.data.isBlocking);
    actor->SetAnimationVariableBool(
      AnimationVariableBool::kVariable_IsSneaking, msg.data.isSneaking);

    if (actor->GetBlockCount() == 5) {
      actor->SetIsBlockActive(false);
      actor->ResetBlockCount();
    }

    if (msg.data.runMode != "Standing") {
      actor->SetLastAnimEvent(std::nullopt);
    }

    if (partOne.worldState.lastMovUpdateByIdx.size() <= msg.idx) {
      auto newSize = static_cast<size_t>(msg.idx) + 1;
      partOne.worldState.lastMovUpdateByIdx.resize(newSize);
    }
    partOne.worldState.lastMovUpdateByIdx[msg.idx] =
      std::chrono::system_clock::now();
  }
}

void ActionListener::OnUpdateAnimation(const RawMessageData& rawMsgData,
                                       const UpdateAnimationMessage& msg)
{
  MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!myActor) {
    return;
  }

  auto targetActor =
    SendToNeighbours(msg.idx, rawMsgData, false, MsgType::UpdateAnimation);

  if (!targetActor) {
    return;
  }

  // Only the player's own actor goes through the animation system (it spends
  // the player's stamina); a hosted actor keeps its last event too (a later
  // subscriber's CreateActor carries it,
  // as a player's does)
  if (targetActor != myActor) {
    targetActor->SetLastAnimEvent(msg.data);
    return;
  }

  partOne.animationSystem.Process(targetActor, msg.data);
  targetActor->SetLastAnimEvent(msg.data);
}

void ActionListener::OnUpdateAction(const RawMessageData& rawMsgData,
                                    const UpdateActionMessage& msg)
{
  MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!myActor) {
    return;
  }
  // the actor the sender may update (its own, or an NPC it hosts), else
  // nothing; the bytes go as they came (the wire validated them), reliably,
  // to every user listening to the actor but the sender, whose own game
  // performed the action already
  MpActor* actor =
    ActorUpdatableBy(msg.idx, rawMsgData.userId, MsgType::UpdateAction);
  if (!actor) {
    return;
  }
  // Hilde's tanning missing on
  // a seat that joined two minutes into it: a hosted NPC's last action is
  // kept on the record (R2, memory), and its CreateActor carries it to a
  // late joiner, whose puppet replays it once
  if (actor != myActor) {
    actor->SetLastAction(msg);
  }
  for (auto listener : actor->GetActorListeners()) {
    if (listener == myActor) {
      continue;
    }
    auto targetUserId = partOne.serverState.UserByActor(listener);
    if (targetUserId != Networking::InvalidUserId) {
      partOne.GetSendTarget().Send(targetUserId, rawMsgData.unparsed,
                                   rawMsgData.unparsedLength, true);
    }
  }
}

namespace {
// defined with the record placements below (ADR-063): a line a reference
// that is no actor speaks, taken from the host of the reference's cell
void RelayReferenceSpeech(PartOne& partOne, MpActor& reporter,
                          const ActorSpeechMessage& msg);
}

// the voice slice, ADR-050: a spoken line
// begins on an actor the sender hosts. The sender's own actor is refused (a
// player's lines are its own game's), the gate is ActorUpdatableBy's (the
// host of the actor's cell), and the bytes go as they came, unreliable (a
// lost line is a lost line, TES3MP's shape), to every listener with a user
// but the host, whose puppet says the same info through the engine's own
// say. Nothing is recorded; one info line a minute per actor with the count.
// A line a reference that is no actor speaks (`speaker`, ADR-063) is
// RelayReferenceSpeech's.
void ActionListener::OnActorSpeech(const RawMessageData& rawMsgData,
                                   const ActorSpeechMessage& msg)
{
  MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!myActor) {
    return;
  }
  if (msg.speaker) {
    return RelayReferenceSpeech(partOne, *myActor, msg);
  }
  const auto now = std::chrono::steady_clock::now();
  if (msg.idx == myActor->GetIdx()) {
    static std::unordered_map<uint32_t, std::chrono::steady_clock::time_point>
      lastOwn;
    auto& last = lastOwn[myActor->GetFormId()];
    if (last == std::chrono::steady_clock::time_point() ||
        now - last >= std::chrono::minutes(1)) {
      spdlog::warn("[verb:npc-stream] E_SPEECH_OWN: {:x} sent a spoken line "
                   "for its own actor (idx {}); dropped",
                   myActor->GetFormId(), msg.idx);
      last = now;
    }
    partOne.serverState.CountStream(
      rawMsgData.userId, static_cast<uint8_t>(MsgType::ActorSpeech), false);
    return;
  }
  MpActor* actor =
    ActorUpdatableBy(msg.idx, rawMsgData.userId, MsgType::ActorSpeech);
  if (!actor) {
    return;
  }
  size_t sent = 0;
  for (auto listener : actor->GetActorListeners()) {
    if (listener == myActor) {
      continue;
    }
    auto targetUserId = partOne.serverState.UserByActor(listener);
    if (targetUserId != Networking::InvalidUserId) {
      partOne.GetSendTarget().Send(targetUserId, rawMsgData.unparsed,
                                   rawMsgData.unparsedLength, false);
      ++sent;
    }
  }
  static std::unordered_map<
    uint32_t,
    std::tuple<std::chrono::steady_clock::time_point, uint32_t, uint32_t>>
    lines;
  auto& [since, count, relayed] = lines[actor->GetFormId()];
  ++count;
  relayed += static_cast<uint32_t>(sent);
  if (since == std::chrono::steady_clock::time_point() ||
      now - since >= std::chrono::minutes(1)) {
    spdlog::info("[verb:npc-stream] speech {:x} by {:x}: topic {:x} info "
                 "{:x} to {} listener(s); {} line(s), {} relays since the "
                 "last line",
                 actor->GetFormId(), myActor->GetFormId(), msg.topic, msg.info,
                 sent, count, relayed);
    since = now;
    count = 0;
    relayed = 0;
  }
}

// ADR-052: a player asks for an NPC another
// game simulates, for a dialogue, or gives it back. The gates: the actor an
// NPC (no user, not a player's), alive, not in combat by the host's last
// state, in the claimant's cell or world and within activation reach of its
// record (the activate rule's own bound), the claimant loaded in the actor's
// cell and nobody else's claim on it (wire-rules cells.rs). Granted, the
// claimant simulates the actor: the word names it on every seat (the old
// host's demotes, the claimant's promotes and opens the dialogue), for the
// lease or until the release.
namespace {
// defined with the activation rule below (the reach a dialogue claim shares
// with an activation, wire-rules activation)
float ActivationTargetSize(MpObjectReference& target);
// defined with the journal's alias fills below (ADR-073 step 5a): how
// `actor` fills one of `quest`'s reference aliases, `only` the aliases a
// scene names when it is given
skymp::rules::AliasActorFill ActorAliasFill(PartOne& partOne,
                                            const MpActor& actor,
                                            uint32_t quest,
                                            const std::vector<uint32_t>* only);

// ADR-073 step 5a: whether the world's run record holds `quest`
// stopped (its last recorded word a stop, wire-rules quest_runs); a quest
// the record never took a word of is not
bool QuestRecordedStopped(PartOne& partOne, uint32_t quest)
{
  FormDesc desc;
  try {
    desc = FormDesc::FromFormId(quest, partOne.worldState.espmFiles);
  } catch (const std::exception&) {
    return false;
  }
  for (const auto& run : partOne.GetQuestRuns()) {
    if (run.quest == desc) {
      return !run.running;
    }
  }
  return false;
}

// the claim `actor`'s row holds, for a refusal's line: "<player>'s lead of
// <quest>", "<player>'s talk", "<player>'s crime witness", or "none"
std::string DescribeClaim(const PartOne& partOne, const MpActor& actor)
{
  for (const auto& row : partOne.GetFollows()) {
    if (row.actor != actor.GetFormId()) {
      continue;
    }
    std::vector<std::string> purposes;
    if (row.talk) {
      purposes.push_back("talk");
    }
    if (row.witness) {
      purposes.push_back("crime witness");
    }
    if (!row.leads.empty()) {
      std::vector<std::string> quests;
      for (uint32_t quest : row.leads) {
        quests.push_back(fmt::format("{:x}", quest));
      }
      purposes.push_back(
        fmt::format("lead of {}", fmt::join(quests, " and ")));
    }
    if (row.scene != 0) {
      purposes.push_back(fmt::format("scene {:x}", row.scene));
    }
    if (!purposes.empty()) {
      return fmt::format("{:x}'s {}", row.player, fmt::join(purposes, ", "));
    }
  }
  return "none";
}
}

// ADR-052, ADR-073 decision 6: a player's claim on an NPC, or its release, for
// a purpose. A talk (a
// dialogue) as before: the claimant stands within activation reach in the
// actor's cell and the actor fights nothing. A lead: the quest's
// own package running on the actor, which fills one of the quest's aliases;
// the claimant must be the actor's simulator, anywhere. A scene: a scene the
// claimant's seat started, the actor one of
// its actors; the claimant has the cell loaded, the first claim wins. A
// lead's and a scene's records are read here (the quest a QUST the
// world's record does not hold stopped, the package's QNAM, the scene's own
// PNAM, the alias the actor fills); an alias the server cannot read is
// accepted as the seat's word and logged unvalidated (R2). Every purpose is
// an NPC's, alive. A lead's release may say why its seat's game stopped
// running the actor (a package that is not the quest's own, her
// unload there), the holder's own report, recorded as the lead's end (R2);
// the actor then returns to its cell's rule.
void ActionListener::OnActorClaim(const RawMessageData& rawMsgData,
                                  const ActorClaimMessage& msg)
{
  MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!myActor) {
    return;
  }
  MpForm* form = partOne.worldState.LookupFormByIdx(msg.idx);
  MpActor* actor = form ? form->AsActor() : nullptr;
  const uint32_t kind = msg.purpose.value_or(0);
  PartOne::ClaimPurpose purpose;
  // a force-greet (3) is held as a talk is: its lease, its release at the
  // dialogue's end; a crime's witness (4) is the rule's own purpose (3), on
  // its own lease, which wants no loaded cell and outlives the claimant's
  // unload of it, since the alarm reaches past a door and the reaction walks
  // through one (the reach gate below judges it)
  purpose.kind = static_cast<uint8_t>(kind == 4 ? 3 : kind <= 2 ? kind : 0);
  purpose.quest = msg.quest.value_or(0);
  purpose.scene = msg.scene.value_or(0);
  const uint32_t package = msg.package.value_or(0);
  // a talk's lines read as before; a lead's and a scene's name it
  const std::string what = kind == 1
    ? fmt::format(" for the lead of {:x} (package {:x})", purpose.quest,
                  package)
    : kind == 2
    ? fmt::format(" for the scene {:x} of {:x}", purpose.scene, purpose.quest)
    : kind == 3 ? fmt::format(" for a force-greet (package {:x})", package)
    : kind == 4 ? std::string(" for a crime's witness")
                : std::string();
  const auto refuse = [&](const char* code, const std::string& why) {
    spdlog::warn("[verb:npc-talk] {}: {:x} {} idx {} ({:x}){}; {}", code,
                 myActor->GetFormId(), msg.claim ? "claims" : "releases",
                 msg.idx, actor ? actor->GetFormId() : 0u, what, why);
  };
  if (!actor) {
    refuse("E_CLAIM_NO_ACTOR", "no such actor");
    return;
  }
  if (kind > 5) {
    // the validator refuses it first (wire-validate check_actor_claim,
    // which admits 0 to 5)
    refuse("E_CLAIM_PURPOSE", fmt::format("no purpose {}", kind));
    return;
  }
  const uint32_t why = msg.why.value_or(0);
  if (msg.why && (msg.claim || kind != 1 || why > 2)) {
    // the validator refuses it first: a why rides a lead's release alone
    refuse("E_CLAIM_WHY",
           fmt::format("a why {} rides a lead's release alone", why));
    return;
  }
  if (kind == 5) {
    // ADR-073 decision 6: a mount's rider. The engine's own activation
    // decided that the rider can mount the actor, so no record names a
    // mountable one here; the server holds the row alone and tells every
    // game that hears the actor who rides it. The talk's gates but its
    // combat one (a horse under attack can be mounted): nobody's own
    // player, alive, the rider's cell or world, and the activation's reach
    if (actor->IsCreatedAsPlayer() ||
        partOne.serverState.UserByActor(actor) != Networking::InvalidUserId) {
      refuse("E_CLAIM_NPC", "a player's actor is nobody's to mount");
      return;
    }
    if (actor->IsDead()) {
      refuse("E_CLAIM_DEAD", "the actor is dead");
      return;
    }
    if (myActor->GetCellOrWorld() != actor->GetCellOrWorld()) {
      refuse("E_CLAIM_REACH", "another cell or world");
      return;
    }
    if (msg.claim) {
      const float distance = (myActor->GetPos() - actor->GetPos()).Length();
      const auto reach = skymp::rules::activation_within_reach(
        distance, ActivationTargetSize(*actor));
      if (!reach.allowed) {
        refuse("E_CLAIM_REACH",
               fmt::format("{:.0f} units from its record, reach {:.0f}",
                           distance, reach.bound));
        return;
      }
    }
    if (msg.claim) {
      const auto verdict = partOne.ClaimMount(*myActor, *actor);
      switch (verdict) {
        case PartOne::ClaimVerdict::Granted:
          spdlog::info("[verb:npc-mount] {:x} mounts {:x} in cell {:x}: its "
                       "game simulates it for the ride",
                       myActor->GetFormId(), actor->GetFormId(),
                       partOne.worldState.CellOf(*actor).value_or(0));
          break;
        case PartOne::ClaimVerdict::Reclaimed:
          spdlog::info("[verb:npc-mount] {:x} rides {:x} already",
                       myActor->GetFormId(), actor->GetFormId());
          break;
        default:
          refuse("E_CLAIM_MOUNT",
                 verdict == PartOne::ClaimVerdict::Held
                   ? "another rider, a command or a claim holds it"
                   : verdict == PartOne::ClaimVerdict::Unloaded
                   ? "the rider's game has not loaded its cell"
                   : "refused by the owner table");
          return;
      }
      return;
    }
    const auto released = partOne.ReleaseMount(*myActor, *actor);
    if (released == PartOne::ClaimRelease::NotHeld) {
      spdlog::info("[verb:npc-mount] {:x} rides no {:x}; its dismount "
                   "releases nothing",
                   myActor->GetFormId(), actor->GetFormId());
      return;
    }
    spdlog::info("[verb:npc-mount] {:x} dismounts {:x}; the cell's rule "
                 "names {:x}",
                 myActor->GetFormId(), actor->GetFormId(),
                 partOne.SimulatorOf(*actor));
    return;
  }
  if (!msg.claim) {
    // the holder's game no longer running her, its own report
    // (R2), one line per why (ADR-073 decision 7)
    std::string whyWords;
    switch (why) {
      case 0:
        break;
      case 1:
        whyWords = ": its game started a package that is not one of the "
                   "quest's own (the holder's report, R2)";
        break;
      case 2:
        whyWords = ": it is no longer loaded in its game (the holder's "
                   "report, R2)";
        break;
      default:
        whyWords = fmt::format(": an unknown why {}", why);
        break;
    }
    const auto released = partOne.ReleaseClaim(*myActor, *actor, purpose,
                                               static_cast<uint8_t>(why));
    if (released == PartOne::ClaimRelease::NotHeld) {
      // ADR-060: the commander's own dialogue with its thrall claimed
      // nothing (its command names it already), so its close releases
      // nothing and the command stands
      if (partOne.CommanderOf(*actor) == myActor->GetFormId()) {
        spdlog::info("[verb:npc-talk] {:x} closes its dialogue with its "
                     "thrall {:x}; the command stands (ADR-060)",
                     myActor->GetFormId(), actor->GetFormId());
        return;
      }
      refuse("E_CLAIM_NONE", "it holds no claim on it");
      return;
    }
    if (released == PartOne::ClaimRelease::Kept) {
      spdlog::info("[verb:npc-talk] {:x} releases {:x}{}{}; its claim stands "
                   "for its other purposes ({})",
                   myActor->GetFormId(), actor->GetFormId(), what, whyWords,
                   DescribeClaim(partOne, *actor));
      return;
    }
    spdlog::info("[verb:npc-talk] {:x} releases {:x}{}{}; the cell's rule "
                 "names {:x}",
                 myActor->GetFormId(), actor->GetFormId(), what, whyWords,
                 partOne.SimulatorOf(*actor));
    return;
  }
  if (actor->IsCreatedAsPlayer() ||
      partOne.serverState.UserByActor(actor) != Networking::InvalidUserId) {
    refuse("E_CLAIM_NPC", "a player's actor is nobody's to claim");
    return;
  }
  if (actor->IsDead()) {
    refuse("E_CLAIM_DEAD", "the actor is dead");
    return;
  }
  std::string fillWords;
  if (kind == 0 || kind == 3) {
    if (actor->GetHostedCombatTarget() != 0) {
      refuse("E_CLAIM_COMBAT", "the actor fights (its host's last state)");
      return;
    }
    if (myActor->GetCellOrWorld() != actor->GetCellOrWorld()) {
      refuse("E_CLAIM_REACH", "another cell or world");
      return;
    }
  }
  if (kind == 4) {
    // a crime's witness: the claimant's own alarm handed its player's crime
    // to the actor, which reacts only on the game that runs it: a copy
    // another game runs, taken, or the claimant's own, held so that its
    // cell's next host never takes it mid-reaction. No
    // combat gate (a witness may fight the thief); the alarm's own reach: the
    // claimant's cell or world, or past a load door of it, the alarm rung on
    // either side (CrimeReach.h: a door within 4000 units of the claimant,
    // the actor within 4000 units of where it lands). Who saw is
    // the claimant's alarm's own test (ADR-094), and the server arbitrates
    // the hand-off alone (ADR-063)
    if (myActor->GetCellOrWorld() != actor->GetCellOrWorld()) {
      const auto& files = partOne.worldState.espmFiles;
      const uint32_t mySpace = myActor->GetCellOrWorld().ToFormId(files);
      const uint32_t itsSpace = actor->GetCellOrWorld().ToFormId(files);
      const NiPoint3 myPos = myActor->GetPos();
      const NiPoint3 itsPos = actor->GetPos();
      std::vector<CrimeReach::Door> doors;
      const auto& near = partOne.worldState.GetNeighborsByPosition(
        mySpace, static_cast<int16_t>(myPos.x / 4096),
        static_cast<int16_t>(myPos.y / 4096));
      for (MpObjectReference* ref : near) {
        if (!ref || ref->AsActor()) {
          continue;
        }
        std::optional<MpObjectReference::DoorDestination> far;
        try {
          far = ref->TeleportDestination();
        } catch (const std::exception&) {
          // a teleport naming no destination door record reaches nowhere
          far.reset();
        }
        if (!far) {
          continue;
        }
        const NiPoint3 at = ref->GetPos();
        doors.push_back({ { at.x, at.y, at.z },
                          far->worldOrCell,
                          { far->pos.x, far->pos.y, far->pos.z } });
      }
      if (!CrimeReach::Reaches(mySpace, { myPos.x, myPos.y, myPos.z },
                               itsSpace, { itsPos.x, itsPos.y, itsPos.z },
                               doors)) {
        refuse("E_CLAIM_REACH",
               "another cell or world, past the alarm's reach through its "
               "load doors");
        return;
      }
    }
    // ADR-063: the fight's target owns the fight, as a crime's owns its
    // witnesses. An engine yields, accepts a yield and walks the alarm's
    // walk-up for its own player alone, so an actor whose host's last state
    // names the claimant's player its combat target (R2, the host's own
    // report) is the claimant's to run, taken from another player's row
    // that holds it for a crime's witness alone (wire-rules
    // Cells::claim_fought)
    purpose.fought = actor->GetHostedCombatTarget() == myActor->GetFormId();
    if (purpose.fought) {
      uint32_t holder = 0;
      for (const auto& row : partOne.GetFollows()) {
        if (row.actor == actor->GetFormId() && row.witness) {
          holder = row.player;
        }
      }
      fillWords = holder != 0 && holder != myActor->GetFormId()
        ? fmt::format(", its fight's target by its host's last state, taken "
                      "from {:x}'s crime witness",
                      holder)
        : std::string(", its fight's target by its host's last state");
    }
  } else if (kind == 3) {
    // a force-greet has no reach: the claimant's engine runs the actor's
    // ForceGreet package, which walks it up to the claimant's player. Its
    // package must be the one the actor's host reports running (R2). The
    // host's own claim, sent at its engine's force-greet start, is that
    // report: its last state may still name the package before, and the
    // claim records the new one. Held, it refuses another player's claim on
    // the actor while it greets (ADR-063: one owner)
    if (partOne.SimulatorOf(*actor) == myActor->GetFormId()) {
      actor->SetHostedState(actor->GetHostedCombatTarget(), package);
    } else if (actor->GetHostedPackage() != package) {
      refuse("E_CLAIM_PACKAGE",
             fmt::format("it names package {:x}, its host reports {:x}",
                         package, actor->GetHostedPackage()));
      return;
    }
  } else if (kind == 0) {
    const float distance = (myActor->GetPos() - actor->GetPos()).Length();
    const auto reach = skymp::rules::activation_within_reach(
      distance, ActivationTargetSize(*actor));
    if (!reach.allowed) {
      refuse("E_CLAIM_REACH",
             fmt::format("{:.0f} units from its record, reach {:.0f}",
                         distance, reach.bound));
      return;
    }
  } else {
    // a lead or a scene has no reach, cell or combat gate: its claimant's
    // engine runs the actor wherever the quest or the scene takes it
    if (!partOne.HasEspm()) {
      refuse("E_CLAIM_QUEST", "no master files");
      return;
    }
    const auto& browser = partOne.GetEspm().GetBrowser();
    auto& cache = partOne.worldState.GetEspmCache();
    if (!espm::Convert<espm::QUST>(browser.LookupById(purpose.quest).rec)) {
      refuse("E_CLAIM_QUEST",
             fmt::format("{:x} is no QUST record", purpose.quest));
      return;
    }
    if (QuestRecordedStopped(partOne, purpose.quest)) {
      refuse("E_CLAIM_QUEST", "the world's record holds the quest stopped");
      return;
    }
    std::vector<uint32_t> sceneActors;
    if (kind == 1) {
      // the package's owner quest (QNAM, TESPackage::ownerQuest), the
      // winning plugin's record (USSEP's names MS13 on 0xced81 where
      // Skyrim.esm's names none)
      const auto packLookup = browser.LookupById(package);
      const auto* pack = espm::Convert<espm::PACK>(packLookup.rec);
      const uint32_t raw = pack ? pack->GetData(cache).ownerQuest : 0;
      const uint32_t owner = raw ? packLookup.ToGlobalId(raw) : 0;
      if (owner != purpose.quest) {
        refuse("E_CLAIM_PACKAGE",
               pack ? fmt::format("its owner quest (QNAM) is {:x}", owner)
                    : fmt::format("{:x} is no PACK record", package));
        return;
      }
    } else {
      // the scene's own quest (its PNAM outside an action) and its actors
      const auto sceneLookup = browser.LookupById(purpose.scene);
      const auto* scen = espm::Convert<espm::SCEN>(sceneLookup.rec);
      if (!scen) {
        refuse("E_CLAIM_SCENE",
               fmt::format("{:x} is no SCEN record", purpose.scene));
        return;
      }
      auto data = scen->GetData(cache);
      const uint32_t owner =
        data.quest ? sceneLookup.ToGlobalId(data.quest) : 0;
      if (owner != purpose.quest) {
        refuse("E_CLAIM_SCENE",
               fmt::format("its quest (PNAM) is {:x}", owner));
        return;
      }
      sceneActors = std::move(data.actorAliases);
    }
    const auto fill = ActorAliasFill(partOne, *actor, purpose.quest,
                                     kind == 2 ? &sceneActors : nullptr);
    switch (fill.kind) {
      case 0:
        refuse("E_CLAIM_ALIAS",
               kind == 2 ? "none of the scene's actor aliases can hold it"
                         : "none of the quest's aliases can hold it");
        return;
      case 1:
        fillWords =
          fmt::format(", its alias {} by the journal's fill", fill.alias);
        break;
      case 2:
        fillWords = fmt::format(", its alias {} forced", fill.alias);
        break;
      case 3:
        fillWords = fmt::format(", its alias {} its unique actor", fill.alias);
        break;
      default:
        fillWords = ", by an alias the server cannot read: unvalidated (R2)";
        break;
    }
    purpose.alias = fill.alias;
  }
  const auto verdict = partOne.ClaimActor(*myActor, *actor, purpose);
  switch (verdict) {
    case PartOne::ClaimVerdict::Granted:
    case PartOne::ClaimVerdict::Reclaimed:
      // ADR-060: the commander's own dialogue with its thrall renews
      // nothing; its command names it, with no lease
      if (verdict == PartOne::ClaimVerdict::Reclaimed &&
          partOne.CommanderOf(*actor) == myActor->GetFormId()) {
        spdlog::info("[verb:npc-talk] {:x} talks to its thrall {:x} in cell "
                     "{:x}; the command stands, no lease (ADR-060)",
                     myActor->GetFormId(), actor->GetFormId(),
                     partOne.worldState.CellOf(*actor).value_or(0));
        break;
      }
      if (kind == 0) {
        spdlog::info("[verb:npc-talk] {:x} claims {:x} in cell {:x} for a "
                     "dialogue{}; it simulates the actor for the lease",
                     myActor->GetFormId(), actor->GetFormId(),
                     partOne.worldState.CellOf(*actor).value_or(0),
                     verdict == PartOne::ClaimVerdict::Reclaimed ? " (renewed)"
                                                                 : "");
      } else {
        spdlog::info(
          "[verb:npc-talk] {:x} claims {:x} in cell {:x}{}{}{}; "
          "it simulates the actor until {}",
          myActor->GetFormId(), actor->GetFormId(),
          partOne.worldState.CellOf(*actor).value_or(0), what, fillWords,
          verdict == PartOne::ClaimVerdict::Reclaimed ? " (held)" : "",
          kind == 1     ? "the quest releases it, stops, or it dies"
            : kind == 2 ? "the scene ends, its quest stops, or it dies"
                        : "its release, its lease's end, or its death");
      }
      break;
    case PartOne::ClaimVerdict::Held:
      refuse("E_CLAIM_HELD",
             fmt::format("another player holds a claim on it ({})",
                         DescribeClaim(partOne, *actor)));
      break;
    case PartOne::ClaimVerdict::Unloaded:
      refuse("E_CLAIM_UNLOADED", "the claimant has not loaded its cell");
      break;
    case PartOne::ClaimVerdict::NotSimulator:
      refuse("E_CLAIM_NOT_SIMULATOR",
             fmt::format("its simulator is {:x}; a lead is the game's that "
                         "runs the actor",
                         partOne.SimulatorOf(*actor)));
      break;
    case PartOne::ClaimVerdict::Full:
      refuse("E_CLAIM_FULL",
             fmt::format("its claim holds the most quests' leads it may ({})",
                         DescribeClaim(partOne, *actor)));
      break;
    case PartOne::ClaimVerdict::NoPurpose:
      refuse("E_CLAIM_PURPOSE", "the rules know no such purpose");
      break;
    case PartOne::ClaimVerdict::Waiting:
      spdlog::info("[verb:npc-talk] {:x} claims {:x} in cell {:x}{}{}; it "
                   "waits for the actor's furniture exit on {:x}'s engine "
                   "(ADR-063)",
                   myActor->GetFormId(), actor->GetFormId(),
                   partOne.worldState.CellOf(*actor).value_or(0), what,
                   fillWords, partOne.SimulatorOf(*actor));
      break;
  }
}

// ADR-050 decision 1, slice 2: a host's
// state for an actor it simulates. The gate is ActorUpdatableBy's (the host
// of the actor's cell); the sender's own actor is refused (a player's values
// go as ChangeValues, with the regeneration crop). The core gathers the facts
// (the record, the hold table's answer per value, the time since the server
// last lowered the health by its own number: the last hit it numbered) and
// wire-rules hosted_state judges: a report that would undo a value the server
// lowered or raised lately is dropped, an equal one changes nothing, a 0 on a
// living record is floored at one point (until ADR-050's deaths-by-the-engine
// train), a dead or respawning record drops the report whole (npc-fate owns
// the transition). The changed values are written as judged (no kill, no
// respawn check) and go as ChangeValues to every listener with a user but
// the host (Rule A: the host's engine has them). The target and the package
// are recorded in memory. The running effects (Ownership) are recorded
// whatever the values' verdict, one info line per
// change, and a report carrying them is relayed reliable. One info line a
// minute per actor with the counts, the first state at once (the lab's
// read).
void ActionListener::OnHostedActorState(const RawMessageData& rawMsgData,
                                        const HostedActorStateMessage& msg)
{
  MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!myActor) {
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  if (msg.idx == myActor->GetIdx()) {
    // the effects a player's own
    // engine runs on its player with a look are that engine's, as a host's
    // are on its actor (Ownership; ADR-063): its
    // game names the set and the server records it on the player (R2) and
    // relays it reliable to the player's other listeners, whose figure of
    // the player plays the looks (PuppetService), and serves it to a later
    // subscriber (MpActor::SendHostedEffectsTo; HostedBy is null for a
    // player). SunAffectsNPCVampires' burn is one: its ability's
    // _SunBurningEffect carries FireCloakFXShader 0x2ACD8 (the mod's DATA),
    // active on the player's own engine, and no channel took it to
    // the other game's figure. The values stay the player's ChangeValues, so
    // only the set is taken; a report without one stays dropped
    if (msg.effects.has_value()) {
      if (myActor->SetHostedEffects(*msg.effects)) {
        std::vector<std::string> ids;
        ids.reserve(msg.effects->size());
        for (uint32_t id : *msg.effects) {
          ids.push_back(fmt::format("{:x}", id));
        }
        spdlog::info("[verb:npc-puppet] effects {:x} by its own game: {} "
                     "running ({}), recorded and relayed reliable to its "
                     "other listeners",
                     myActor->GetFormId(), ids.size(),
                     ids.empty() ? std::string("none")
                                 : fmt::format("{}", fmt::join(ids, ", ")));
      }
      HostedActorStateMessage out = msg;
      out.idx = myActor->GetIdx();
      for (auto listener : myActor->GetActorListeners()) {
        if (listener == myActor ||
            listener->GetUserId() == Networking::InvalidUserId) {
          continue;
        }
        listener->SendToUser(out, true);
      }
      return;
    }
    static std::unordered_map<uint32_t, std::chrono::steady_clock::time_point>
      lastOwn;
    auto& last = lastOwn[myActor->GetFormId()];
    if (last == std::chrono::steady_clock::time_point() ||
        now - last >= std::chrono::minutes(1)) {
      spdlog::warn("[verb:npc-stream] E_STATE_OWN: {:x} sent a hosted state "
                   "for its own actor (idx {}); a player's values go as "
                   "ChangeValues; dropped",
                   myActor->GetFormId(), msg.idx);
      last = now;
    }
    partOne.serverState.CountStream(
      rawMsgData.userId, static_cast<uint8_t>(MsgType::HostedActorState),
      false);
    return;
  }
  MpActor* actor =
    ActorUpdatableBy(msg.idx, rawMsgData.userId, MsgType::HostedActorState);
  if (!actor) {
    return;
  }
  // ADR-063: the simulator's sit state for the actor (R2): a furniture exit
  // holds a claim that would move it until it stands
  if (msg.sitState.has_value()) {
    partOne.NoteSitState(*actor, *myActor, *msg.sitState);
  }

  const ActorValues& recorded = actor->GetActorValues();
  skymp::rules::HostedStateFacts facts{};
  facts.health.reported = msg.health;
  facts.health.recorded = recorded.healthPercentage;
  facts.magicka.reported = msg.magicka;
  facts.magicka.recorded = recorded.magickaPercentage;
  facts.stamina.reported = msg.stamina;
  facts.stamina.recorded = recorded.staminaPercentage;
  // the hold table: a value the server raised
  // that this host has not reported yet refuses the report; the call that
  // reaches the held value ends the hold, as the players' path has it
  facts.health.held =
    !actor->TakeReportedPercentage(espm::ActorValue::Health, msg.health);
  facts.magicka.held =
    !actor->TakeReportedPercentage(espm::ActorValue::Magicka, msg.magicka);
  facts.stamina.held =
    !actor->TakeReportedPercentage(espm::ActorValue::Stamina, msg.stamina);
  // the server lowers an NPC's health by its own number at a hit it judged
  // (OnWeaponHit stamps the time); magicka and stamina have no such path
  const auto lastHit = actor->GetLastHitTakenTime();
  facts.health.lowered = lastHit.time_since_epoch().count() != 0;
  facts.health.lowered_ago_ms = facts.health.lowered
    ? static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now - lastHit)
          .count())
    : 0;
  facts.magicka.lowered = false;
  facts.magicka.lowered_ago_ms = 0;
  facts.stamina.lowered = false;
  facts.stamina.lowered_ago_ms = 0;
  const float onePoint = 1.f / std::max(actor->GetMaximumValues().health, 1.f);
  // a host's resurrection (as when a
  // necromancer's Reanimate stood a dead skeever up on its host's engine,
  // where it fought, while the record and the other seat kept the body): a
  // hosted NPC the record holds dead whose host samples it alive, above one
  // point of health, has been resurrected by its host's engine, which runs
  // the spell that did it; the server records the result (R2): the
  // death cleared through the artificial respawn (MpActor::Respawn without a
  // teleport: the inventory kept, the body's day and its reset due ended),
  // the live word to every listener (RespawnEvent's isDead false, the
  // puppets' Resurrect), then this sample judged as any live one. Guards: an
  // NPC (a player's death is the server's own numbers), and the death older
  // than MpActor::kPendingDeathMs on the server's clock: a sample the host
  // sent before the server's kill word reached it is in flight for a round
  // trip, not a resurrection. A death this process never stamped (DiedAgo
  // nothing: RecordDeathAt runs at SendAndSetDeathState alone and a body
  // loaded dead gets none, the body dead across a
  // restart that could never be stood up) has no kill word of this process
  // in flight, so it counts as past the grace
  if (actor->IsDead() && actor->IsFateRespawned() && msg.health > onePoint) {
    // a placement that starts
    // dead has no death of this process to grace (DiedAgo nothing) and its
    // host's engine spawned it as a corpse, so one live sample must not
    // stand it (the train's review, the no-stamp reading above
    // took the first sample above one point as a resurrection). Its
    // stand-up is the cast's rule alone: a reanimate hit the server accepted
    // on it within MpActor::kReanimateWindowMs (NoteReanimateAccepted at
    // OnHit, ahead of ClaimReanimated). Any other live sample of it
    // stays a sample of a dead record, judged dead below; said once in ten
    // seconds per body, at debug
    const auto reanimatedAgo = actor->ReanimateAcceptedAgo(now);
    const bool reanimated = reanimatedAgo &&
      reanimatedAgo->count() <=
        static_cast<int64_t>(MpActor::kReanimateWindowMs);
    const auto stampGap = actor->DeadStampGap(myActor->GetFormId(),
                                              myActor->LoginGeneration(), now);
    if (!actor->IsPlacedDead() && !reanimated && stampGap) {
      // a host's engine that
      // has not seen the death loads the body alive (a corpse's loading frame
      // before the kill word lands; a fresh process after a relaunch; a later
      // joiner that hosts), and its first live sample read here as a
      // resurrection ("35534 stands again with health 1.000 on 0xff000000's
      // sample, 171 s after its death"). A live sample stands a body only
      // after ITS HOST has sampled it dead once (the engine's own respawn or a
      // reanimation follows a corpse), or within a reanimate's window; the
      // stamp names its WITNESS (the host's id and login generation) and its
      // time (MpActor::DeadStampGap), so a relaunch, a reconnect or
      // another host is a new witness and a bleedout's old zero is not a
      // death's. Said once in ten seconds per body, at info: the lab reads it
      static std::unordered_map<uint32_t,
                                std::chrono::steady_clock::time_point>
        unstampedLines;
      auto& last = unstampedLines[actor->GetFormId()];
      if (last == std::chrono::steady_clock::time_point{} ||
          now - last >= std::chrono::seconds(10)) {
        last = now;
        spdlog::info("[verb:npc-fate] {:x}'s live sample (health {:.3f}) of "
                     "{:x} stands nothing: {}; the record stays dead",
                     myActor->GetFormId(), msg.health, actor->GetFormId(),
                     *stampGap);
      }
    } else if (actor->IsPlacedDead() && !reanimated) {
      static std::unordered_map<uint32_t,
                                std::chrono::steady_clock::time_point>
        placedLines;
      auto& last = placedLines[actor->GetFormId()];
      if (last == std::chrono::steady_clock::time_point{} ||
          now - last >= std::chrono::seconds(10)) {
        last = now;
        spdlog::debug("[verb:npc-fate] {:x} is a placed corpse: {:x}'s live "
                      "sample (health {:.3f}) stands nothing; a reanimation "
                      "is the cast's rule",
                      actor->GetFormId(), myActor->GetFormId(), msg.health);
      }
    } else {
      const auto diedAgo = actor->DiedAgo(now);
      if (!diedAgo ||
          diedAgo->count() >= static_cast<int64_t>(MpActor::kPendingDeathMs)) {
        spdlog::info(
          "[verb:npc-fate] resurrection by its host's engine: {:x} "
          "stands again with health {:.3f} on {:x}'s sample, {}; "
          "the record's death cleared, the live word to every "
          "listener",
          actor->GetFormId(), msg.health, myActor->GetFormId(),
          diedAgo
            ? fmt::format("{} s after its death", diedAgo->count() / 1000)
            : actor->IsPlacedDead()
            ? fmt::format("a placed corpse, the reanimate accepted {} ms ago",
                          reanimatedAgo->count())
            : std::string("its death before this process"));
        actor->ClearHostSampledDead();
        actor->NoteHostStoodUp(now);
        // through PartOne: a claim on the body stands through its
        // simulator's own stand-up (a reanimation's command) and ends at
        // any other respawn (ADR-060)
        partOne.ResurrectByHost(*actor);
        // ADR-060, the reanimate's look: the
        // accepted reanimate's effects land now, on the living record at the
        // record's magnitudes and under their conditions (ADR-039), since a
        // dead target takes none at the hit. Its Reanimate effect is the
        // thrall's state, which every game that sees the body shows
        // (MagicEffects: the hit shader for the seconds left), a later load
        // included, until the death's emptied set
        const uint32_t spell = actor->ReanimateAcceptedSpell();
        const bool commanded =
          partOne.CommanderOf(*actor) == myActor->GetFormId();
        if ((reanimated || commanded) && spell != 0 && !actor->IsDead()) {
          const uint32_t caster = actor->ReanimateAcceptedCaster();
          actor->ApplyEffects(spell,
                              MpActor::EffectsOf(&partOne.worldState, spell),
                              1.f, caster, false);
          std::string running;
          for (const auto& e : actor->GetRunningEffects()) {
            running +=
              fmt::format("{}{:x} for {:.0f} s", running.empty() ? "" : ", ",
                          e.effect, e.secondsLeft);
          }
          spdlog::info("[verb:npc-fate] {:x} stands by reanimate {:x} of "
                       "{:x}: its effects on the record ({}), every game "
                       "told (MagicEffects, ADR-060)",
                       actor->GetFormId(), spell, caster,
                       running.empty() ? std::string("none") : running);
        }
      }
    }
  } else if (actor->IsFateRespawned() && msg.health <= onePoint) {
    // the host has this body down: a later live sample of
    // its may stand it. The record may still be alive here: under ADR-050's
    // order the engine's death comes first and the host's zero reaches the
    // record before the server's word, floored, and that zero is the host's
    // stamp too, so a later stand-up with no claimed hit (a script's
    // Resurrect, the console) is not refused
    actor->NoteHostSampledDead(myActor->GetFormId(),
                               myActor->LoginGeneration(), now);
  }
  facts.alive = !actor->IsDead() && !actor->IsRespawning();
  facts.one_point = onePoint;

  const skymp::rules::HostedStateVerdict verdict =
    skymp::rules::hosted_state_judge(facts);

  // Ownership (ADR-063, ADR-073 decision 1):
  // the effects the host's engine runs on the actor with a look it keeps are
  // that engine's, so the record takes them whatever the values' verdict
  // (R2: the host's word, the wire's shape checked; a dead record's body
  // keeps what its host's engine keeps on it). A report carries them only on
  // a change or its first read after a grant, so its relay goes reliable,
  // and a later subscriber hears the record (MpActor::SendHostedEffectsTo)
  const bool carriesEffects = msg.effects.has_value();
  if (carriesEffects && actor->SetHostedEffects(*msg.effects)) {
    std::vector<std::string> ids;
    ids.reserve(msg.effects->size());
    for (uint32_t id : *msg.effects) {
      ids.push_back(fmt::format("{:x}", id));
    }
    spdlog::info("[verb:npc-puppet] effects {:x} by {:x}: {} running ({}), "
                 "recorded and relayed reliable to its other listeners",
                 actor->GetFormId(), myActor->GetFormId(), ids.size(),
                 ids.empty() ? std::string("none")
                             : fmt::format("{}", fmt::join(ids, ", ")));
  }
  // the actor's detection of each player is
  // its host's engine's too (R2, the wire's shape checked, not recorded); a
  // report carries it only on a change, so its relay goes reliable as well.
  // The last one is kept in memory on the actor, the gate of a crime
  // witness's claim (OnActorClaim, purpose 4)
  const bool carriesDetects = msg.detects.has_value();
  if (carriesDetects) {
    std::vector<std::pair<uint32_t, int32_t>> levels;
    levels.reserve(msg.detects->size());
    for (const auto& d : *msg.detects) {
      levels.emplace_back(d.player, d.level);
    }
    actor->SetHostedDetects(std::move(levels));
  }
  // ADR-063: the furniture the host's engine has the actor occupy and its
  // marker are that engine's too (R2, the wire's shape checked): recorded in
  // memory, and a report that changes the record relays reliable, so another
  // game's copy stores the furniture its relayed lean or seat shows (its
  // engine's furniture exit runs when that game takes it); a report without
  // them (an older sender) keeps the record
  const bool furnitureChanged = msg.furniture.has_value() &&
    actor->SetHostedFurniture(*msg.furniture,
                              msg.furnitureMarker.value_or(0xffffffff));
  if (furnitureChanged) {
    spdlog::info("[verb:npc-puppet] furniture {:x} by {:x}: {:x} marker {}, "
                 "recorded and relayed reliable to its other listeners",
                 actor->GetFormId(), myActor->GetFormId(), *msg.furniture,
                 msg.furnitureMarker.value_or(0xffffffff));
  }
  // the message itself to every listener with a user but the host, whose
  // puppets aim, make the face, play the effects' looks and store the
  // furniture; unreliable but for a report that carries the effects or the
  // detection or changes the furniture
  const bool reliable = carriesEffects || carriesDetects || furnitureChanged;
  const auto relay = [&]() {
    HostedActorStateMessage out = msg;
    out.idx = actor->GetIdx();
    for (auto listener : actor->GetActorListeners()) {
      if (listener == myActor ||
          listener->GetUserId() == Networking::InvalidUserId) {
        continue;
      }
      listener->SendToUser(out, reliable);
    }
  };

  static std::unordered_map<
    uint32_t,
    std::tuple<std::chrono::steady_clock::time_point, uint32_t, uint32_t>>
    lines;
  auto& [since, taken, dropped] = lines[actor->GetFormId()];
  if (verdict.dead) {
    ++dropped;
    // the values are dropped; a change of the effects or the detection
    // still reaches the other games (their gaze and face read a puppet's, and
    // a body here is released from the puppet state after its ragdoll)
    if (reliable) {
      relay();
    }
  } else {
    ++taken;
    actor->SetJudgedPercentages(
      verdict.health.changed ? std::optional<float>(verdict.health.record)
                             : std::nullopt,
      verdict.magicka.changed ? std::optional<float>(verdict.magicka.record)
                              : std::nullopt,
      verdict.stamina.changed ? std::optional<float>(verdict.stamina.record)
                              : std::nullopt);
    actor->SetHostedState(msg.combatTarget, msg.package);
    // slice 5 (the gaze and the face): recorded, and the message itself
    // relayed (above) to every listener with a user but the host, whose
    // puppets aim and make the face (the percentages stay the judged
    // ChangeValues below; a puppet seat ignores the message's values)
    actor->SetHostedGaze(msg.gazeTarget, msg.gazeSlot, msg.emotionType,
                         msg.emotionValue);
    relay();
    if (verdict.health.changed || verdict.magicka.changed ||
        verdict.stamina.changed) {
      ChangeValuesMessage out;
      out.idx = actor->GetIdx();
      if (verdict.health.changed) {
        out.data.health = verdict.health.record;
      }
      if (verdict.magicka.changed) {
        out.data.magicka = verdict.magicka.record;
      }
      if (verdict.stamina.changed) {
        out.data.stamina = verdict.stamina.record;
      }
      // every listener with a user but the host (UpdateHoster's loop: an
      // offline listener's GetActorToSendTo would hand it to its host)
      for (auto listener : actor->GetActorListeners()) {
        if (listener == myActor ||
            listener->GetUserId() == Networking::InvalidUserId) {
          continue;
        }
        listener->SendToUser(out, true);
      }
    }
  }
  if (since == std::chrono::steady_clock::time_point() ||
      now - since >= std::chrono::minutes(1)) {
    spdlog::info(
      "[verb:npc-stream] state {:x} by {:x}: health {:.3f}{} magicka {:.3f}{} "
      "stamina {:.3f}{} target {:x} package {:x}{}{}; {} taken, {} dropped "
      "whole since the last line",
      actor->GetFormId(), myActor->GetFormId(), verdict.health.record,
      verdict.health.dropped ? " (report dropped)" : "",
      verdict.magicka.record,
      verdict.magicka.dropped ? " (report dropped)" : "",
      verdict.stamina.record,
      verdict.stamina.dropped ? " (report dropped)" : "", msg.combatTarget,
      msg.package, verdict.floored ? "; floored at one point" : "",
      verdict.dead ? "; the record is dead, the report dropped" : "", taken,
      dropped);
    since = now;
    taken = 0;
    dropped = 0;
  }
}

namespace {
// the facts the race rule needs; the
// rule is Rust's (skymp-wire wire-rules appearance, ADR-020)
bool IsAllowedRace(PartOne& partOne, const MpActor& actor, uint32_t raceId)
{
  skymp::rules::RaceFacts facts{};
  facts.has_game_files = partOne.HasEspm();
  if (facts.has_game_files) {
    auto recorded = actor.GetAppearance();
    facts.is_recorded_race = recorded && recorded->raceId == raceId;
    auto race = espm::Convert<espm::RACE>(
      partOne.GetEspm().GetBrowser().LookupById(raceId).rec);
    facts.is_playable_race = race &&
      (race->GetData(partOne.worldState.GetEspmCache()).flags &
       espm::RACE::kPlayable);
    // the permit: a restricted race passes for a listed profile alone; the
    // profile is the login's, never the client's word
    const auto restricted = partOne.worldState.RestrictedRaceIds();
    facts.is_restricted = std::find(restricted.begin(), restricted.end(),
                                    raceId) != restricted.end();
    const auto permitted =
      partOne.worldState.PermittedRaceIds(actor.GetProfileId());
    facts.is_permitted =
      std::find(permitted.begin(), permitted.end(), raceId) != permitted.end();
  }
  return skymp::rules::race_allowed(facts);
}
}

namespace {
// ADR-026: a RaceMenu look is the one record of a character's face; the
// appearance's head parts, hair colour, weight and face texture set follow
// it. Race, sex, skin and tints stay the appearance's: a look carries no
// race, and RaceMenu's save carries only the tint layers it set itself.
enum class LookVerdict
{
  kDerived,   // the appearance the look implies
  kRefused,   // a part the server lacks or the race may not wear
  kNotJudged, // no game files, or no appearance to derive into
};

// "<plugin>|<id>" to a form id in the server's load order, light plugins
// numbered as the engine numbers them;
// 0 for a plugin the server does not load
uint32_t LookFormId(const PartOne& partOne, const skymp::rules::LookRef& ref)
{
  return partOne.LookFormIdOf(std::string(ref.plugin), ref.id);
}

skymp::rules::LookPartFacts HeadPartFacts(PartOne& partOne, uint32_t formId,
                                          uint32_t raceId)
{
  skymp::rules::LookPartFacts facts{};
  facts.form = 0;
  facts.valid_for_race = false;
  if (!formId) {
    return facts;
  }
  auto& browser = partOne.GetEspm().GetBrowser();
  auto& cache = partOne.worldState.GetEspmCache();
  const auto part = browser.LookupById(formId);
  const auto hdpt = espm::Convert<espm::HDPT>(part.rec);
  if (!hdpt) {
    return facts;
  }
  const auto data = hdpt->GetData(cache);
  facts.form = formId;
  for (uint32_t extra : data.extraParts) {
    facts.extras.push_back(part.ToGlobalId(extra));
  }
  if (!data.validRaces) {
    facts.valid_for_race = true; // the record gives no answer
    return facts;
  }
  const auto list = browser.LookupById(part.ToGlobalId(data.validRaces));
  if (const auto flst = espm::Convert<espm::FLST>(list.rec)) {
    for (uint32_t race : flst->GetData(cache).formIds) {
      if (list.ToGlobalId(race) == raceId) {
        facts.valid_for_race = true;
        break;
      }
    }
  }
  return facts;
}

LookVerdict AppearanceFromLook(PartOne& partOne, const Appearance& current,
                               const std::string& look, Appearance& out)
{
  if (!partOne.HasEspm()) {
    return LookVerdict::kNotJudged;
  }
  const auto facts = skymp::rules::racemenu_look_facts(rust::Str(look));
  if (!facts.ok) {
    return LookVerdict::kRefused;
  }
  std::vector<skymp::rules::LookPartFacts> parts;
  for (const auto& ref : facts.parts) {
    parts.push_back(
      HeadPartFacts(partOne, LookFormId(partOne, ref), current.raceId));
  }
  const auto derived = skymp::rules::racemenu_derived_head_parts(
    rust::Slice<const skymp::rules::LookPartFacts>(parts.data(),
                                                   parts.size()));
  if (!derived.ok) {
    return LookVerdict::kRefused;
  }
  out = current;
  if (!parts.empty()) {
    out.headpartIds.assign(derived.parts.begin(), derived.parts.end());
  }
  if (facts.has_hair_color) {
    out.hairColor = static_cast<int32_t>(facts.hair_color);
  }
  if (facts.has_weight) {
    out.weight = facts.weight;
  }
  if (facts.has_head_texture) {
    if (const uint32_t texture = LookFormId(partOne, facts.head_texture);
        texture && partOne.GetEspm().GetBrowser().LookupById(texture).rec &&
        partOne.GetEspm().GetBrowser().LookupById(texture).rec->GetType() ==
          "TXST") {
      out.headTextureSetId = texture;
    }
  }
  return LookVerdict::kDerived;
}

// the player's derived appearance to everyone who sees it but the player,
// whose own game already wears it; with the race overlay it wears beyond its
// record, if any (ADR-068 rung 5, the figure's look and its
// overlay travel together, an UpdateAppearance without one ending it), and
// the head parts its own game draws from its race's overlay list, held in
// memory (PartOne::AppearanceForOthers)
void SendAppearanceToOthers(PartOne& partOne, MpActor& actor,
                            const Appearance& appearance)
{
  UpdateAppearanceMessage out;
  out.idx = actor.GetIdx();
  out.data = partOne.AppearanceForOthers(actor, appearance);
  out.overlay = partOne.PlayerOverlayOf(actor.GetFormId());
  for (auto listener : actor.GetActorListeners()) {
    if (listener == &actor ||
        partOne.serverState.UserByActor(listener) ==
          Networking::InvalidUserId) {
      continue;
    }
    listener->SendToUser(out, true);
  }
}

// the player's stored RaceMenu look to everyone who sees it but the player,
// whose own game wears it already (its race menu's close sent it, or its
// script's own ChangeHeadPart ran there); how many games heard it
size_t SendRaceMenuPresetToOthers(PartOne& partOne, MpActor& actor)
{
  RaceMenuPresetMessage out;
  out.actor = actor.GetFormId();
  // without the server's own stash of a race's dropped parts (the V-look
  // of a SetRace), with the held overlay head parts
  // (PartOne::RaceMenuPresetForOthers)
  out.preset = partOne.RaceMenuPresetForOthers(actor);
  size_t sent = 0;
  for (auto listener : actor.GetActorListeners()) {
    if (listener == &actor ||
        partOne.serverState.UserByActor(listener) ==
          Networking::InvalidUserId) {
      continue;
    }
    listener->SendToUser(out, true);
    ++sent;
  }
  return sent;
}

bool SameAppearanceParts(const Appearance& a, const Appearance& b)
{
  return a.headpartIds == b.headpartIds && a.hairColor == b.hairColor &&
    a.weight == b.weight && a.headTextureSetId == b.headTextureSetId;
}
}

void ActionListener::OnUpdateAppearance(const RawMessageData& rawMsgData,
                                        const UpdateAppearanceMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor || !msg.data.has_value()) {
    return;
  }

  const bool isRaceMenuOpen = actor->IsRaceMenuOpen();
  const bool isAllowed =
    isRaceMenuOpen && IsAllowedRace(partOne, *actor, msg.data->raceId);

  if (isRaceMenuOpen && !isAllowed) {
    spdlog::warn("ActionListener::OnUpdateAppearance - E_APPEARANCE_RACE: "
                 "{:x} chose race {:x}, which the race menu does not offer "
                 "or profile {} may not wear; refused",
                 actor->GetFormId(), msg.data->raceId, actor->GetProfileId());
  }

  if (isAllowed) {
    actor->SetRaceMenuOpen(false);
    // ADR-026: the appearance follows the player's recorded look,
    // whichever of the two a menu's close sends first
    Appearance derived;
    const std::string look = actor->GetRaceMenuPreset();
    if (!look.empty() &&
        AppearanceFromLook(partOne, msg.data.value(), look, derived) ==
          LookVerdict::kDerived &&
        !SameAppearanceParts(derived, msg.data.value())) {
      actor->SetAppearance(&derived);
      SendAppearanceToOthers(partOne, *actor, derived);
      spdlog::info("RaceMenu: actor {:x} appearance follows its look "
                   "(ADR-026): {} head parts",
                   actor->GetFormId(), derived.headpartIds.size());
    } else if (partOne.PlayerOverlayOf(actor->GetFormId()) ||
               partOne.OwnOverlayPartsOf(actor->GetFormId())) {
      // ADR-068 rung 5: the seat's look relayed as is would
      // drop the figure's overlay on every other screen; the server's word
      // carries both (and the held overlay head parts)
      actor->SetAppearance(&msg.data.value());
      SendAppearanceToOthers(partOne, *actor, msg.data.value());
    } else {
      actor->SetAppearance(&msg.data.value());
      SendToNeighbours(msg.idx, rawMsgData, true);
    }
    // the saved look
    // holds only head parts its race may wear, as the login's fit
    // (PartOne::SetUserActor) has it; what the fit takes off, every other
    // game hears at once
    if (const auto now = actor->GetAppearance()) {
      const auto fitted = partOne.RecordRaceLook(*actor, now->raceId);
      if (fitted.preset) {
        SendRaceMenuPresetToOthers(partOne, *actor);
      }
      if (fitted.look) {
        if (const auto after = actor->GetAppearance()) {
          SendAppearanceToOthers(partOne, *actor, *after);
          spdlog::info("RaceMenu: actor {:x}'s look fitted to its race {:x}: "
                       "{} head part(s) left, its race's list barring the "
                       "rest",
                       actor->GetFormId(), now->raceId,
                       after->headpartIds.size());
        }
      }
    }
  }

  UpdateAppearanceAttemptEvent updateAppearanceAttemptEvent(
    actor, msg.data.value(), isAllowed);
  updateAppearanceAttemptEvent.Fire(actor->GetParent());
}

namespace {
// the shout in a voice slot, if it holds one (a
// SHOU; the slot can also hold a power, a SPEL)
std::optional<uint32_t> VoiceShout(const Equipment& equipment,
                                   WorldState& worldState)
{
  if (!equipment.voiceSpell || !*equipment.voiceSpell) {
    return std::nullopt;
  }
  const auto res =
    worldState.GetEspm().GetBrowser().LookupById(*equipment.voiceSpell);
  if (!res.rec || res.rec->GetType() != espm::SHOU::kType) {
    return std::nullopt;
  }
  return *equipment.voiceSpell;
}

// What the server knows of a shout an actor's game reported (wire-rules
// shouts): the shout recorded, the spell's place among its variations
// (SHOU's SNAM), the words the record unlocked, and the variation's
// recovery with ShoutRecoveryMult, the actor value 86 (CommonLibSSE-NG
// include/RE/A/ActorValues.h:94) as the actor-values record and the
// running effects have it, 1 without either
PartOne::VoiceFacts VoiceFactsOf(const MpActor& actor, uint32_t shout,
                                 uint32_t spell, WorldState& worldState)
{
  constexpr uint8_t kNone = 3;
  PartOne::VoiceFacts f;
  f.shoutEquipped = actor.HasShoutEntry(MpActor::ShoutEntry::Shout, shout);
  f.variation = kNone;
  const auto res = worldState.GetEspm().GetBrowser().LookupById(shout);
  const auto data = espm::GetData<espm::SHOU>(shout, &worldState);
  for (uint32_t i = 0; i < data.count; ++i) {
    const auto& variation = data.variations[i];
    if (actor.HasShoutEntry(MpActor::ShoutEntry::WordUnlocked,
                            res.ToGlobalId(variation.word))) {
      f.wordsUnlocked |= static_cast<uint8_t>(1u << i);
    }
    if (f.variation == kNone && res.ToGlobalId(variation.spell) == spell) {
      f.variation = static_cast<uint8_t>(i);
      f.recoverySeconds = variation.recovery;
    }
  }
  f.recoveryMult = actor
                     .GetRecordedActorValueBase(static_cast<uint8_t>(
                       espm::ActorValue::ShoutRecoveryMult))
                     .value_or(1.f) +
    actor.GetEffectModifier(espm::ActorValue::ShoutRecoveryMult);
  // TGM is "no shout cooldown" in the game
  // (UESP's Console page), so a god-mode player's shout starts no recovery
  // here either; its game sets none, and its shouts came refused
  if (actor.IsGodMode()) {
    f.recoveryMult = 0.f;
  }
  return f;
}

// The archetype a cast spell carries that its own cast spares (the engine's
// exception: Invisibility before Etherealize, none otherwise)
std::optional<espm::MGEF::EffectType> ConcealmentExceptionOf(
  WorldState* worldState, uint32_t spell)
{
  if (!spell) {
    return std::nullopt;
  }
  bool invisibility = false;
  bool etherealize = false;
  for (const auto& effect : MpActor::EffectsOf(worldState, spell)) {
    try {
      const auto type =
        espm::GetData<espm::MGEF>(effect.effectId, worldState).data.effectType;
      invisibility |= type == espm::MGEF::EffectType::Invisibility;
      etherealize |= type == espm::MGEF::EffectType::Etherealize;
    } catch (std::exception& e) {
      spdlog::warn("ConcealmentExceptionOf - effect {:x} of {:x}: {}",
                   effect.effectId, spell, e.what());
    }
  }
  if (invisibility) {
    return espm::MGEF::EffectType::Invisibility;
  }
  if (etherealize) {
    return espm::MGEF::EffectType::Etherealize;
  }
  return std::nullopt;
}

// an invisible or ethereal actor's own act
// (an attack, a cast) ends that state on the server, as the engine ends it in
// its game: Actor::DispelAlteredStates (38819 on 1.6.1170), which the
// caster's SpellCast calls at the fire with one exception, the archetype the
// cast spell itself carries, so a recast of Invisibility replaces the running
// copy instead of ending it (the engine's own replace pass); a hit or an
// activation passes none (a static read, assumed
// until a lab run reads it). Without the exception the server ended the state
// and told every game at once, and the observer's dispel, landing after its
// figure's fresh cast, ended the new copy: a recast lost invisibility on
// the other players' screens but not on the caster's own.
void EndConcealment(PartOne& partOne, MpActor& actor, uint32_t castSpell = 0)
{
  const auto exception = ConcealmentExceptionOf(actor.GetParent(), castSpell);
  bool ended = false;
  if (exception == espm::MGEF::EffectType::Invisibility) {
    ended =
      actor.EndRunningEffectsOfTypes({ espm::MGEF::EffectType::Etherealize });
  } else if (exception == espm::MGEF::EffectType::Etherealize) {
    ended =
      actor.EndRunningEffectsOfTypes({ espm::MGEF::EffectType::Invisibility });
  } else {
    ended =
      actor.EndRunningEffectsOfTypes({ espm::MGEF::EffectType::Invisibility,
                                       espm::MGEF::EffectType::Etherealize });
  }
  if (ended) {
    spdlog::info("ActionListener - {:x} acts: its invisibility and ethereal "
                 "state end{}",
                 actor.GetFormId(),
                 exception ? " (but the one its own spell carries)" : "");
  }
  // a bonded actor's act is the mod's trigger
  // for the swap, whether or not the server holds its concealment (it once
  // held none: the invisibility was the mod's script's, run in the caster's
  // game alone, and the gate on `ended` never opened for the caster's own
  // attack; where the server records the
  // bond's proc on both, so `ended` opens too, and the break is the same).
  // The bond spell's own cast is not an act against it: the bond is
  // recorded at that cast's hit, after this
  if (!partOne.IsBondSpell(castSpell)) {
    partOne.BreakBondsOf(actor.GetFormId());
  }
}

// whether a worn weapon in the hand `want` names (Inventory::Worn Right or
// Left) is a staff (libespm WEAP DNAM's animType Staff), the hand a staff's
// cast and its hits come from
static bool HoldsStaff(const Equipment& equipment, WorldState& worldState,
                       Inventory::Worn want)
{
  for (const auto& e : equipment.inv.entries) {
    if (e.GetWorn() != want) {
      continue;
    }
    try {
      const auto dnam =
        espm::GetData<espm::WEAP>(e.baseId, &worldState).weapDNAM;
      if (dnam && dnam->animType == espm::WEAP::AnimType::Staff) {
        return true;
      }
    } catch (const std::exception&) {
      // not a weapon of the files: no staff
    }
  }
  return false;
}

// whether a cast's id names a spell (SPEL) in the records
static bool IsSpellRecord(WorldState& worldState, uint32_t spellId)
{
  const auto lookup = worldState.GetEspm().GetBrowser().LookupById(spellId);
  return lookup.rec && lookup.rec->GetType() == espm::SPEL::kType;
}

// a fire-and-forget spell of Self delivery
// (a shout's included) runs its effects on its caster on the server, as a
// drink's do: the server holds them and their time, every game sees them
void RunSelfSpell(WorldState& worldState, MpActor& caster, uint32_t spellId)
{
  // a staff's cast names its enchantment (ENCH), never a Self spell
  if (!IsSpellRecord(worldState, spellId)) {
    return;
  }
  try {
    const auto spell = espm::GetData<espm::SPEL>(spellId, &worldState);
    if (!spell.spellItem ||
        spell.spellItem->delivery != espm::SPEL::Delivery::Self) {
      return;
    }
    const bool concentration =
      spell.spellItem->castType == espm::SPEL::CastType::Concentration;
    if (!concentration &&
        spell.spellItem->castType != espm::SPEL::CastType::FireAndForget) {
      return;
    }
    // the
    // engine alone: two Shock Novas left their caster's health whole while
    // the bandit beside it took every effect: a Self burst's hostile area
    // effects are for those around the caster, claimed as its hits, never
    // for the caster itself
    auto effects = MpActor::EffectsOf(&worldState, spellId);
    effects.erase(std::remove_if(effects.begin(), effects.end(),
                                 [&](const espm::Effects::Effect& effect) {
                                   return MpActor::IsHostileArea(&worldState,
                                                                 effect);
                                 }),
                  effects.end());
    if (concentration) {
      // self-cast
      // heals: a Self concentration spell (vanilla Healing) runs on the
      // server as a stream at the record's magnitude a second for as long
      // as the cast holds: its end message ends it (EndSelfStream), or the
      // cap when that message is lost. A recast restarts it
      caster.EndRunningEffectsOfSource(spellId);
      caster.ApplyEffects(spellId, effects, 1.f, caster.GetFormId(), false,
                          false, skymp::rules::self_stream_cap_seconds());
      spdlog::info("ActionListener - {:x} casts {:x} on itself as a stream: "
                   "its effects run on the server until the cast ends",
                   caster.GetFormId(), spellId);
      return;
    }
    caster.ApplyEffects(spellId, effects, 1.f, caster.GetFormId(), false);
    spdlog::info("ActionListener - {:x} casts {:x} on itself: its effects run "
                 "on the server",
                 caster.GetFormId(), spellId);
  } catch (std::exception& e) {
    spdlog::warn("ActionListener - self spell {:x}: {}", spellId, e.what());
  }
}

// the end of a Self concentration cast ends its stream on the server
// (RunSelfSpell); a fire-and-forget Self spell's end message (its cast
// animation's) ends nothing, its effects run their recorded time
void EndSelfStream(WorldState& worldState, MpActor& caster, uint32_t spellId)
{
  if (!IsSpellRecord(worldState, spellId)) {
    return;
  }
  try {
    const auto spell = espm::GetData<espm::SPEL>(spellId, &worldState);
    if (!spell.spellItem ||
        spell.spellItem->delivery != espm::SPEL::Delivery::Self ||
        spell.spellItem->castType != espm::SPEL::CastType::Concentration) {
      return;
    }
    if (caster.EndRunningEffectsOfSource(spellId)) {
      spdlog::info("ActionListener - {:x} ends {:x} on itself: its stream on "
                   "the server ends with the cast",
                   caster.GetFormId(), spellId);
    }
  } catch (std::exception& e) {
    spdlog::warn("ActionListener - self stream's end {:x}: {}", spellId,
                 e.what());
  }
}

// how far from where the server
// has an actor its own launch may leave from (a shooter's bow, a caster's
// magic node): the node's height above the recorded position and that
// position's age
constexpr float kMaxLaunchOffsetUnits = 512.f;

// how far from its magic node a player's
// target-location cast reaches: its game picks the point with a ray along
// the caster's aim as long as the spell's range (SPIT) x 22 units, 5000 for
// a range of 0 (a static read, assumed
// until a lab run); none for a spell without a record to read it from
std::optional<float> LaunchRay(WorldState& worldState, uint32_t spellId)
{
  constexpr float kUnitsPerRange = 22.f;
  constexpr float kRayWithoutRange = 5000.f;
  try {
    const auto spell = espm::GetData<espm::SPEL>(spellId, &worldState);
    if (!spell.spellItem || !std::isfinite(spell.spellItem->range)) {
      return std::nullopt;
    }
    return spell.spellItem->range > 0.f
      ? spell.spellItem->range * kUnitsPerRange
      : kRayWithoutRange;
  } catch (std::exception& e) {
    spdlog::warn("ActionListener - launch of spell {:x}: {}", spellId,
                 e.what());
    return std::nullopt;
  }
}

// Whether `spell` is a variation of the shout in the voice slot
bool IsVoiceVariation(const Equipment& equipment, uint32_t spell,
                      WorldState& worldState)
{
  const auto shout = VoiceShout(equipment, worldState);
  if (!shout) {
    return false;
  }
  const auto res = worldState.GetEspm().GetBrowser().LookupById(*shout);
  const auto data = espm::GetData<espm::SHOU>(*shout, &worldState);
  for (uint32_t i = 0; i < data.count; ++i) {
    if (res.ToGlobalId(data.variations[i].spell) == spell) {
      return true;
    }
  }
  return false;
}

const char* VoiceRefusalCode(PartOne::VoiceCheck check)
{
  switch (check) {
    case PartOne::VoiceCheck::NoShout:
      return "E_SHOUT_UNKNOWN";
    case PartOne::VoiceCheck::NotAVariation:
      return "E_SHOUT_SPELL";
    case PartOne::VoiceCheck::WordLocked:
      return "E_SHOUT_WORD";
    default:
      return "accepted";
  }
}
}

void ActionListener::OnUpdateEquipment(const RawMessageData& rawMsgData,
                                       const UpdateEquipmentMessage& msg)
{
  MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!myActor) {
    return;
  }
  // ADR-050 decision 1, slice 3: an idx that
  // is not the sender's own names an actor it hosts (ActorUpdatableBy's
  // gate): its equipment is the host's engine's word, checked against the
  // actor's own record (the items it wears present in its inventory, the
  // spells its base knows) and written to the actor's record (not the
  // sender's: an idx was resolved to the sender's own actor here, the latent
  // corruption cell-host noted). A refusal drops the report with one warn a
  // minute per actor and sends the host nothing (Rule A: the server writes
  // to an actor the host's engine runs only through its declared
  // exceptions, the death and the fate, ADR-046 decision 1, which a removal
  // the server made rides; SetInventory has no idx and would
  // replace the host player's own inventory)
  const bool hosted = msg.idx != myActor->GetIdx();
  MpActor* actor = hosted
    ? ActorUpdatableBy(msg.idx, rawMsgData.userId, MsgType::UpdateEquipment)
    : myActor;
  if (!actor) {
    return;
  }

  // a
  // player's report with one entry the server cannot take (an item its
  // inventory lacks, a spell or a shout it has not learned, armor sharing a
  // slot) was refused whole, so the hands it also carried (the bow just
  // drawn) never reached the record and every shot from them was refused
  // (E_SHOT_EQUIPMENT, 32 arrows that did nothing). Each such entry is now
  // dropped on its own, with the correction a refusal always sent (the item
  // unequipped, the spell removed, the inventory re-sent), and the rest
  // stands as the record. A hosted actor's report keeps npc-stream's shape
  // (slice 3): one entry the record cannot take refuses it whole, and the
  // host hears nothing (Rule A)
  const auto actorFormId = actor->GetFormId();
  const Equipment& data = msg.data;
  // the report less the entries dropped below
  Equipment kept = data;
  bool dropped = false;
  uint32_t leftSpell = data.leftSpell.value_or(0);
  uint32_t rightSpell = data.rightSpell.value_or(0);
  uint32_t voiceSpell = data.voiceSpell.value_or(0);
  uint32_t instantSpell = data.instantSpell.value_or(0);

  enum class SpellSlotId : size_t
  {
    Left = 0,
    Right,
    Voice,
    Instant,
    kCount
  };

  std::array<uint32_t, static_cast<size_t>(SpellSlotId::kCount)>
    spellIdsToRemove = {};

  // ADR-068 rung 5: what a player's race overlay holds (the
  // beast form's level abilities, its howl, WolfSkinFXArmor) passes the gate
  // as its record's would, and is relayed as reported, but never reaches the
  // change form (recorded below without it); a
  // hosted actor has none
  const auto overlay = hosted ? std::optional<RaceOverlay>()
                              : partOne.PlayerOverlayOf(actor->GetFormId());
  const auto inOverlay = [&](const std::vector<uint32_t> RaceOverlay::* list,
                             uint32_t formId) {
    return overlay &&
      std::find(((*overlay).*list).begin(), ((*overlay).*list).end(),
                formId) != ((*overlay).*list).end();
  };
  const auto learned = [&](uint32_t spellId) {
    return actor->IsSpellLearned(spellId) ||
      inOverlay(&RaceOverlay::spells, spellId);
  };

  // ADR-050: the known set is a
  // player's (the learned spells, the base's and its race's lists, the
  // template's where the chain is evaluated); a hosted actor's hands are its
  // host's engine's, which draws on templates and leveled spell lists the
  // server does not walk, so a spell or a shout the set lacks in a hosted
  // report is recorded as unvalidated (R2) with one line, when the
  // form is a spell or a shout at all; anything else refuses the report
  auto recordedUnknown = [&](const char* slot, uint32_t formId,
                             bool shout) -> bool {
    if (!hosted || !partOne.HasEspm()) {
      return false;
    }
    const auto rec = partOne.GetEspm().GetBrowser().LookupById(formId).rec;
    const bool spellForm = rec &&
      (rec->GetType() == espm::SPEL::kType ||
       (shout && rec->GetType() == espm::SHOU::kType));
    if (!spellForm) {
      return false;
    }
    spdlog::info("[verb:npc-stream] E_EQUIP_UNKNOWN_SPELL: {:x}'s {} slot by "
                 "{:x} holds {} {:x}, which its record's known set lacks; "
                 "recorded unvalidated (the host's engine's list)",
                 actorFormId, slot, myActor->GetFormId(),
                 shout ? "shout" : "spell", formId);
    return true;
  };

  if (leftSpell > 0 && !learned(leftSpell) &&
      !recordedUnknown("left", leftSpell, false)) {
    spdlog::warn("ActionListener::OnUpdateEquipment {:x} - dropped from the "
                 "equipment update: spell {:x} is not learned",
                 actorFormId, leftSpell);
    kept.leftSpell.reset();
    dropped = true;
    spellIdsToRemove[static_cast<size_t>(SpellSlotId::Left)] = leftSpell;
  }

  if (rightSpell > 0 && !learned(rightSpell) &&
      !recordedUnknown("right", rightSpell, false)) {
    spdlog::warn("ActionListener::OnUpdateEquipment {:x} - dropped from the "
                 "equipment update: spell {:x} is not learned",
                 actorFormId, rightSpell);
    kept.rightSpell.reset();
    dropped = true;
    spellIdsToRemove[static_cast<size_t>(SpellSlotId::Right)] = rightSpell;
  }

  // the voice slot holds a power or a shout; a
  // shout is the player's when the server's record has it (the console's
  // AddShout for an admin), and one it lacks leaves the player's game
  const bool voiceIsShout = VoiceShout(data, partOne.worldState).has_value();
  if (voiceSpell > 0 &&
      !(voiceIsShout
          ? (actor->HasShoutEntry(MpActor::ShoutEntry::Shout, voiceSpell) ||
             inOverlay(&RaceOverlay::shouts, voiceSpell))
          : learned(voiceSpell)) &&
      !recordedUnknown("voice", voiceSpell, voiceIsShout)) {
    spdlog::warn("ActionListener::OnUpdateEquipment {:x} - dropped from the "
                 "equipment update: {} {:x} is not learned",
                 actorFormId, voiceIsShout ? "shout" : "spell", voiceSpell);
    kept.voiceSpell.reset();
    dropped = true;
    spellIdsToRemove[static_cast<size_t>(SpellSlotId::Voice)] = voiceSpell;
  }

  if (instantSpell > 0 && !learned(instantSpell) &&
      !recordedUnknown("instant", instantSpell, false)) {
    spdlog::warn("ActionListener::OnUpdateEquipment {:x} - dropped from the "
                 "equipment update: spell {:x} is not learned",
                 actorFormId, instantSpell);
    kept.instantSpell.reset();
    dropped = true;
    spellIdsToRemove[static_cast<size_t>(SpellSlotId::Instant)] = instantSpell;
  }

  std::vector<uint32_t> itemIdsToUnequip;

  // ADR-063: the engine
  // that simulates an actor owns what it wears, R2: a hosted actor wears
  // what its simulator's engine has on, so an item its report names that the
  // record's inventory lacks is that engine's own (its roll where the fate
  // came late; a light its AI lit; a skin a script equipped, Undead FX's on a
  // thrall; a helmet
  // a bandit took up): recorded unvalidated when its record is an
  // item the game files know (libespm utils::IsItem, the inventory's own
  // test), the item added to the record's inventory (the body holds what it
  // wore), one line per actor and item. Anything else (an id no file has, a
  // form that is no item) refuses the report as before
  std::vector<uint32_t> engineItems;
  const auto isItemRecord = [&](uint32_t formId) -> bool {
    if (!partOne.HasEspm()) {
      return false;
    }
    const auto rec = partOne.GetEspm().GetBrowser().LookupById(formId).rec;
    return rec && espm::utils::IsItem(rec->GetType());
  };
  // an item the record lacks because the server's own removal took it (the
  // console's RemoveItem on Arvel's cuirass; MpActor::RemovedByServer, until
  // the record holds it again) is no item the engine took up. The report
  // was read before its engine ran the fate the removal sent (in flight, or
  // polled ahead of the late path), or by an engine whose copy still holds
  // it (a new host's first report, a re-dress), so it leaves the report and
  // the relay and is never added back; the fate already in that game's table
  // brings its copy to the record. Any other item the record lacks is the
  // engine's own as before (a take included)
  std::vector<Inventory::Entry> staleItems;

  const auto& inventory = actor->GetInventory();
  // A reported brewed potion or poison names its template base and its
  // definition; the record's stack of it is found by that definition,
  // normalized as a report's rows are (CraftService::NormalizeCreated), never
  // by the plain base, which no plain count holds (Inventory::HasItem), or
  // each equipment report while a brew is in the bag would erase its row and
  // resend the whole inventory
  const auto heldCreated = [&](const Inventory::Entry& reported) {
    Inventory::Entry e = reported;
    CraftService::NormalizeCreated(partOne.worldState, e);
    return inventory.HasCreatedStack(e.baseId, *e.createdBase);
  };
  {
    auto& entries = kept.inv.entries;
    for (auto it = entries.begin(); it != entries.end();) {
      // a hosted actor's report names what it wears; its engine's whole
      // inventory is npc-fate's record, not this message's
      if ((hosted && it->GetWorn() == Inventory::Worn::None) ||
          (it->createdBase ? heldCreated(*it)
                           : inventory.HasItem(it->baseId)) ||
          inOverlay(&RaceOverlay::items, it->baseId)) {
        ++it;
        continue;
      }
      if (hosted && isItemRecord(it->baseId)) {
        if (actor->RemovedByServer(it->baseId)) {
          // the server's removal, its fate sent (above)
          staleItems.push_back(*it);
          it = entries.erase(it);
          continue;
        }
        // the simulator's engine's own item: the entry stays in the report
        // and is recorded below
        engineItems.push_back(it->baseId);
        ++it;
        continue;
      }
      spdlog::warn("ActionListener::OnUpdateEquipment {:x} - dropped from the "
                   "equipment update: inventory does not contain item {:x}",
                   actorFormId, it->baseId);
      if (it->GetWorn() != Inventory::Worn::None) {
        itemIdsToUnequip.push_back(it->baseId);
      }
      it = entries.erase(it);
      dropped = true;
    }
  }

  if (auto worldState = actor->GetParent()) {
    uint32_t occupiedSlots = 0;
    // Track which item owns each bit so we can report conflicts
    std::array<uint32_t, 32> slotOwner = {};
    // the items sharing a slot, if any: they leave the report together and
    // the player's game is told to take them off (as the refusal told it)
    std::unordered_set<uint32_t> conflictingItems;
    for (auto& entry : kept.inv.entries) {
      if (entry.GetWorn() == Inventory::Worn::None) {
        continue;
      }
      auto lookupRes =
        worldState->GetEspm().GetBrowser().LookupById(entry.baseId);
      if (!lookupRes.rec || lookupRes.rec->GetType() != espm::ARMO::kType) {
        continue;
      }
      auto armoData = espm::GetData<espm::ARMO>(entry.baseId, worldState);
      uint32_t bodyPartFlags = 0;
      if (armoData.bod2.present) {
        bodyPartFlags = armoData.bod2.bodyPartFlags;
      } else if (armoData.bodt.present) {
        bodyPartFlags = armoData.bodt.bodyPartFlags;
      }
      if (bodyPartFlags == 0) {
        continue;
      }
      uint32_t overlap = occupiedSlots & bodyPartFlags;
      if (overlap) {
        // Collect all conflicting item IDs from slotOwner
        conflictingItems.insert(entry.baseId);
        for (int bit = 0; bit < 32; ++bit) {
          if (overlap & (1u << bit)) {
            conflictingItems.insert(slotOwner[bit]);
          }
        }
        std::string conflictList;
        for (uint32_t id : conflictingItems) {
          if (!conflictList.empty()) {
            conflictList += ", ";
          }
          conflictList += fmt::format("{:x}", id);
        }
        std::string binaryStr(32, '0');
        for (int bit = 31; bit >= 0; --bit) {
          if (overlap & (1u << (31 - bit))) {
            binaryStr[bit] = '1';
          }
        }
        spdlog::warn(
          "ActionListener::OnUpdateEquipment {:x} - dropped from the "
          "equipment update: items [{}] share armor slot flags {:x} (0b{})",
          actorFormId, conflictList, overlap, binaryStr);
        break;
      }
      for (int bit = 0; bit < 32; ++bit) {
        if (bodyPartFlags & (1u << bit)) {
          slotOwner[bit] = entry.baseId;
        }
      }
      occupiedSlots |= bodyPartFlags;
    }
    if (!conflictingItems.empty()) {
      auto& entries = kept.inv.entries;
      entries.erase(std::remove_if(entries.begin(), entries.end(),
                                   [&](const Inventory::Entry& entry) {
                                     return conflictingItems.count(
                                              entry.baseId) > 0;
                                   }),
                    entries.end());
      for (uint32_t id : conflictingItems) {
        itemIdsToUnequip.push_back(id);
      }
      dropped = true;
    }
  }

  if (dropped && hosted) {
    // the refusal as npc-stream's slice 3 has it: the record stands, nothing
    // is sent to the host (Rule A, above: no correction from here; the fate
    // is the record's word to its engine), one warn a minute per actor
    static std::unordered_map<
      uint32_t, std::pair<std::chrono::steady_clock::time_point, uint32_t>>
      refusals;
    const auto now = std::chrono::steady_clock::now();
    auto& [since, count] = refusals[actorFormId];
    ++count;
    if (since == std::chrono::steady_clock::time_point() ||
        now - since >= std::chrono::minutes(1)) {
      spdlog::warn("[verb:npc-stream] E_EQUIP_REFUSED: {:x}'s equipment by "
                   "{:x} refused (the lines above say why); the record "
                   "stands, nothing sent to the host; {} since the last line",
                   actorFormId, myActor->GetFormId(), count);
      partOne.serverState.CountStream(
        rawMsgData.userId, static_cast<uint8_t>(MsgType::UpdateEquipment),
        false);
      since = now;
      count = 0;
    }
    UpdateEquipmentAttemptEvent refusedEvent(actor, data, false);
    refusedEvent.Fire(actor->GetParent());
    return;
  }

  // what stands is the record and the neighbours' picture: the bytes as
  // they came when nothing was dropped (SendToNeighbours), else the kept
  // report to the same audience (RelayToListeners': every listener with a
  // user, the player's own echo kept, a host's never sent back to it; a
  // hosted report reaches here with nothing dropped but a stale item)
  if (dropped || !staleItems.empty()) {
    UpdateEquipmentMessage relay;
    relay.idx = msg.idx;
    relay.data = kept;
    for (auto listener : actor->GetActorListeners()) {
      if (listener->GetUserId() == Networking::InvalidUserId ||
          (hosted && listener == myActor)) {
        continue;
      }
      listener->SendToUser(relay, true);
    }
  } else {
    SendToNeighbours(msg.idx, rawMsgData, true);
  }
  // the record's worn set as the hosted report changes it (below), for the
  // accepted line
  size_t keptWorn = 0;
  size_t takenOff = 0;
  size_t displaced = 0;
  size_t notHeld = 0;
  if (hosted) {
    for (const auto itemId : engineItems) {
      // the add's SetInventory goes to the actor's own user, which a hosted
      // actor has none of (PartOne's sendToUserDeferred drops it); nothing
      // reaches the host's game
      actor->AddItem(itemId, 1);
      const auto rec = partOne.GetEspm().GetBrowser().LookupById(itemId).rec;
      spdlog::info("[verb:npc-stream] E_EQUIP_UNKNOWN_ITEM: {:x} by {:x} "
                   "wears {:x} (a {} record), which its record's inventory "
                   "lacks (its simulator's engine's own); recorded "
                   "unvalidated, the item added to the record",
                   actorFormId, myActor->GetFormId(), itemId,
                   rec ? rec->GetType().ToString() : std::string("?"));
    }
    // the record's worn set changes by what its simulator changed (ADR-063,
    // R2; the design law's "the wire carries DELTAS"): an entry the record
    // wears that this report lacks comes off when this connection's previous
    // report about the actor wore it (the simulator's engine took it off),
    // or when an entry of the report takes its place (one object a hand, one
    // armor a biped slot: the engine's own rule); any other stays. The
    // record's worn set is the fate's worn list (PartOne's FateOf), the
    // dress every seat's engine puts on the copy, and a simulator's first
    // read can come before its engine dressed the copy (the
    // naked bandit: 29600's "1 worn, right 1397e left 0" replaced the record
    // whole and redressed the copy naked on every seat; the placed 0xff000002
    // first read with one of its four pieces), so a first read
    // never shrinks the record, and every later change of the engine's (a
    // helmet taken off, a torch put away: a record held Torch01 worn 25 s
    // after the host's actor let it go) does. The previous report is the
    // connection's (UserInfo::hostedWorn), so a new host or a relaunched one
    // starts with nothing taken off
    std::vector<uint32_t>* previous = nullptr;
    if (partOne.serverState.IsConnected(rawMsgData.userId)) {
      previous = &partOne.serverState.userInfo[rawMsgData.userId]
                    ->hostedWorn[actorFormId];
    }
    const auto wasReported = [&](uint32_t baseId) {
      return previous &&
        std::binary_search(previous->begin(), previous->end(), baseId);
    };
    WorldState* espmWorld = actor->GetParent();
    // an ARMO record's biped slots (its BOD2, else its BODT), none for any
    // other record
    const auto armorSlots = [&](uint32_t baseId) -> std::optional<uint32_t> {
      if (!espmWorld || !espmWorld->HasEspm()) {
        return std::nullopt;
      }
      const auto res = espmWorld->GetEspm().GetBrowser().LookupById(baseId);
      if (!res.rec || res.rec->GetType() != espm::ARMO::kType) {
        return std::nullopt;
      }
      const auto armo = espm::GetData<espm::ARMO>(baseId, espmWorld);
      return armo.bod2.present ? armo.bod2.bodyPartFlags
        : armo.bodt.present    ? armo.bodt.bodyPartFlags
                               : 0u;
    };
    // the hand an entry holds: a shield is armor in the left hand (by its
    // flag, or by its shield slot, 0x200, for the outfit's dressing that
    // flags every piece worn: MpObjectReference's outfit roll;
    // GetEquippedShield's kBodShield), any other armor holds none, the rest
    // the hand its flag names, a two-hander the right (MpActor::WornHand)
    const auto handOf = [&](const Inventory::Entry& entry,
                            const std::optional<uint32_t>& slots) {
      constexpr uint32_t kShieldSlot = 0x00000200;
      const auto worn =
        espmWorld ? MpActor::WornHand(*espmWorld, entry) : entry.GetWorn();
      if (slots) {
        if (worn == Inventory::Worn::None) {
          return Inventory::Worn::None;
        }
        return worn == Inventory::Worn::Left || (*slots & kShieldSlot) != 0
          ? Inventory::Worn::Left
          : Inventory::Worn::None;
      }
      return worn;
    };
    // a two-hander fills both hands, so it and anything else in a hand take
    // each other's place
    const auto twoHanded = [&](const Inventory::Entry& entry) {
      return espmWorld && MpActor::IsBothHandsWeapon(*espmWorld, entry.baseId);
    };
    const auto takesPlaceOf = [&](const Inventory::Entry& recordEntry) {
      const auto slots = armorSlots(recordEntry.baseId);
      const auto hand = handOf(recordEntry, slots);
      for (const auto& reported : kept.inv.entries) {
        if (reported.GetWorn() == Inventory::Worn::None) {
          continue;
        }
        const auto reportedSlots = armorSlots(reported.baseId);
        const auto reportedHand = handOf(reported, reportedSlots);
        if ((slots.value_or(0) & reportedSlots.value_or(0)) != 0 ||
            (hand != Inventory::Worn::None &&
             reportedHand != Inventory::Worn::None &&
             (hand == reportedHand || twoHanded(recordEntry) ||
              twoHanded(reported)))) {
          return true;
        }
      }
      return false;
    };
    std::vector<uint32_t> reportedWorn;
    for (const auto& entry : kept.inv.entries) {
      if (entry.GetWorn() != Inventory::Worn::None) {
        reportedWorn.push_back(entry.baseId);
      }
    }
    // a record entry stays worn only while the record
    // holds the piece; one its inventory lost is no piece the copy can wear
    // (the take's rule, MpActor::DropWornBeyondInventory), so a stale entry
    // goes at its host's next report
    const Inventory& held = actor->GetInventory();
    std::vector<Inventory::Entry> stays;
    for (const auto& entry : actor->GetEquipment().inv.entries) {
      if (entry.GetWorn() == Inventory::Worn::None ||
          kept.inv.HasItem(entry.baseId)) {
        continue;
      }
      if (wasReported(entry.baseId)) {
        ++takenOff;
        continue;
      }
      if (takesPlaceOf(entry)) {
        ++displaced;
        continue;
      }
      if (!held.HasItem(entry.baseId)) {
        ++notHeld;
        continue;
      }
      stays.push_back(entry);
    }
    if (!stays.empty()) {
      kept.inv.AddItems(stays);
      keptWorn = stays.size();
    }
    if (previous) {
      std::sort(reportedWorn.begin(), reportedWorn.end());
      reportedWorn.erase(std::unique(reportedWorn.begin(), reportedWorn.end()),
                         reportedWorn.end());
      *previous = std::move(reportedWorn);
    }
  }
  // an entry that passed by the overlay
  // alone is the figure's, relayed above as reported, and never the
  // record's, which nothing would strip at the overlay's end
  Equipment recorded = kept;
  if (overlay) {
    const auto overlaySpell = [&](std::optional<uint32_t>& slot) {
      if (slot && !actor->IsSpellLearned(*slot) &&
          inOverlay(&RaceOverlay::spells, *slot)) {
        slot.reset();
      }
    };
    overlaySpell(recorded.leftSpell);
    overlaySpell(recorded.rightSpell);
    overlaySpell(recorded.instantSpell);
    if (recorded.voiceSpell && voiceIsShout) {
      if (!actor->HasShoutEntry(MpActor::ShoutEntry::Shout,
                                *recorded.voiceSpell) &&
          inOverlay(&RaceOverlay::shouts, *recorded.voiceSpell)) {
        recorded.voiceSpell.reset();
      }
    } else {
      overlaySpell(recorded.voiceSpell);
    }
    auto& entries = recorded.inv.entries;
    entries.erase(std::remove_if(entries.begin(), entries.end(),
                                 [&](const Inventory::Entry& entry) {
                                   return !inventory.HasItem(entry.baseId) &&
                                     inOverlay(&RaceOverlay::items,
                                               entry.baseId);
                                 }),
                  entries.end());
  }
  actor->SetEquipment(recorded);
  if (hosted) {
    uint32_t right = 0;
    uint32_t left = 0;
    size_t worn = 0;
    for (auto& entry : kept.inv.entries) {
      // a two-hander, reported worn and wornLeft, reads as the right hand
      // (MpActor::WornHand)
      const auto w = MpActor::WornHand(partOne.worldState, entry);
      if (w == Inventory::Worn::None) {
        continue;
      }
      ++worn;
      if (w == Inventory::Worn::Right) {
        right = entry.baseId;
      } else {
        left = entry.baseId;
      }
    }
    spdlog::info("[verb:npc-stream] equipment {:x} by {:x}: {} worn, "
                 "right {:x} left {:x}, spells {:x} {:x}, numChanges {}; of "
                 "the record's worn {} kept (not yet worn in this host's "
                 "reports), {} taken off by it, {} displaced, {} gone from "
                 "its inventory; {} the server removed left out (its fate "
                 "tells the engine)",
                 actorFormId, myActor->GetFormId(), worn, right, left,
                 rightSpell, leftSpell, data.numChanges, keptWorn, takenOff,
                 displaced, notHeld, staleItems.size());
  }

  if (dropped) {
    // the corrections a refusal sent, now for the dropped entries alone:
    // the server's inventory again, each spell removed, each item taken off
    actor->SendInventoryUpdate();

    for (size_t slot = 0; slot < spellIdsToRemove.size(); ++slot) {
      const uint32_t spellId = spellIdsToRemove[slot];
      if (spellId == 0) {
        continue;
      }
      const bool shout =
        slot == static_cast<size_t>(SpellSlotId::Voice) && voiceIsShout;
      SpSnippetObjectArgument spellArg;
      spellArg.formId = spellId;
      spellArg.type = shout ? "Shout" : "Spell";
      std::vector<std::optional<
        std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
        args;
      args.push_back(spellArg);
      SpSnippet("Actor", shout ? "RemoveShout" : "RemoveSpell", args,
                actor->GetFormId())
        .Execute(actor, SpSnippetMode::kNoReturnResult);
    }

    for (uint32_t itemId : itemIdsToUnequip) {
      spdlog::info("ActionListener::OnUpdateEquipment {:x} - unequipping item "
                   "{:x} (dropped from the equipment update, unauthorized "
                   "change)",
                   actorFormId, itemId);
      SpSnippetObjectArgument itemArg;
      itemArg.formId = itemId;
      itemArg.type = "Form";
      std::vector<std::optional<
        std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
        args;
      args.push_back(itemArg);
      args.push_back(false);
      args.push_back(true);
      SpSnippet("Actor", "UnequipItem", args, actor->GetFormId())
        .Execute(actor, SpSnippetMode::kNoReturnResult);
    }
  }

  UpdateEquipmentAttemptEvent updateEquipmentAttemptEvent(actor, kept, true);
  updateEquipmentAttemptEvent.Fire(actor->GetParent());
}

namespace {
// the target's size, for the reach rule
// in Rust (skymp-wire wire-rules activation, ADR-020): the farthest point of
// its base record's bounds, times the reference's scale
float ActivationTargetSize(MpObjectReference& target)
{
  float size = 0.f;
  if (auto worldState = target.GetParent();
      worldState && worldState->HasEspm()) {
    auto& browser = worldState->GetEspm().GetBrowser();
    if (auto base = browser.LookupById(target.GetBaseId()).rec) {
      if (auto bounds =
            espm::GetObjectBounds(base, worldState->GetEspmCache())) {
        size = espm::BoundsRadius(*bounds);
      }
    }
    if (target.IsEspmForm() && !target.AsActor()) {
      size *= espm::GetData<espm::REFR>(target.GetFormId(), worldState).scale;
    }
  }
  return size;
}

// ADR-068 (wire-rules trigger_entry's firing_source): the facts of a trap
// trigger's
// firing `reporter`'s game reports, judged in `cell`: its host, then, for a
// reporter that is not the host, whether its game has the cell loaded and
// how far the nearest of its actors stands from `trigger` (-1 for none, and
// for a trigger the server never loads). Its actors are its own player and
// the actors the world names it the simulator of (WorldState::HostOf) among
// the trigger's listeners (the actors of the grid squares around it). One
// inside the trigger's primitive stands at it, the engine's own condition
// for a trigger volume as OnWordWall reads it (a trigger box's bounds are
// its primitive, which its base's bounds do not give); any other is measured
// from the trigger's position.
skymp::rules::TriggerFiringFacts GatherFiringFacts(PartOne& partOne,
                                                   MpActor& reporter,
                                                   MpObjectReference* trigger,
                                                   uint32_t cell)
{
  skymp::rules::TriggerFiringFacts facts{};
  facts.reporter = reporter.GetFormId();
  facts.cell = cell;
  const auto host = partOne.GetCellHost(cell);
  facts.host = host.hosted ? host.player : 0;
  facts.nearest = -1.f;
  if (facts.host != 0 && facts.host == facts.reporter) {
    // the host's word is taken first: nothing more to gather
    return facts;
  }
  const auto loaders = partOne.GetCellLoaders(cell);
  facts.loader = std::find(loaders.begin(), loaders.end(),
                           reporter.GetFormId()) != loaders.end();
  if (!trigger) {
    return facts;
  }
  facts.trigger_size = ActivationTargetSize(*trigger);
  const auto measure = [&](const MpActor& actor) {
    if (actor.GetCellOrWorld() != trigger->GetCellOrWorld()) {
      return;
    }
    const float distance = trigger->HasPrimitive() &&
        trigger->IsPointInsidePrimitive(actor.GetPos())
      ? 0.f
      : (actor.GetPos() - trigger->GetPos()).Length();
    if (facts.nearest < 0.f || distance < facts.nearest) {
      facts.nearest = distance;
    }
  };
  measure(reporter);
  for (MpActor* listener : trigger->GetActorListeners()) {
    if (!listener || listener == &reporter ||
        partOne.serverState.UserByActor(listener) !=
          Networking::InvalidUserId) {
      // another seat's player is that seat's
      continue;
    }
    if (partOne.worldState.HostOf(*listener) == &reporter) {
      measure(*listener);
    }
  }
  return facts;
}

// M4's row, "a distance check on PutItem and
// TakeItem": a move in or out of a container is taken from a player in the
// container's cell or world and within the activation reach of it (the rule
// an open passes, wire-rules activation); the occupant set is pruned at
// opens alone, so a player who walked off with the menu open, or a forged
// message, could otherwise move items across the cell (R1). A refusal
// resyncs the mover's and the container's inventories, as a refused move
// does, since the engine moved the item locally already. ADR-063: a move by
// a barter's holder (MpObjectReference::TakeBarterHold) is the barter's
// trade, made where the barterer stands with its merchant, so while that
// hold stands the cell and the reach are the merchant's, the container in
// a cell of its own or under the shop's floor alike
bool ContainerMoveWithinReach(MpActor& actor, MpObjectReference& container,
                              const char* what)
{
  MpObjectReference* anchor = &container;
  std::string by;
  if (const auto merchantId = container.GetBarterMerchant(actor)) {
    const auto& merchant =
      container.GetParent()->LookupFormByIdNoLoad(*merchantId);
    if (merchant && merchant->AsObjectReference()) {
      anchor = merchant->AsObjectReference();
      by = fmt::format(" (its barter's merchant {:x})", *merchantId);
    }
  }
  if (actor.GetCellOrWorld() != anchor->GetCellOrWorld()) {
    spdlog::warn("[verb:containers] E_CONTAINER_CELL: {:x} {}s {:x} from "
                 "another cell or world than {:x}{}; refused",
                 actor.GetFormId(), what, container.GetFormId(),
                 anchor->GetFormId(), by);
    container.ResyncAfterRefusedMove(actor);
    return false;
  }
  const float distance = (actor.GetPos() - anchor->GetPos()).Length();
  const auto verdict = skymp::rules::activation_within_reach(
    distance, ActivationTargetSize(*anchor));
  if (!verdict.allowed) {
    spdlog::warn("[verb:containers] E_CONTAINER_REACH: {:x} {}s {:x} from "
                 "{:.0f} units of {:x}{}, reach {:.0f}; refused",
                 actor.GetFormId(), what, container.GetFormId(), distance,
                 anchor->GetFormId(), by, verdict.bound);
    container.ResyncAfterRefusedMove(actor);
    return false;
  }
  return true;
}

// whether one of `merchant`'s factions names `container` its merchant
// container (FACT VENC; MpActor::GetMerchantContainers: the record's
// factions once a standing row wrote them, a script's AddToFaction among
// them, else its base's through its template chain)
bool MerchantNamesContainer(MpActor& merchant, uint32_t container)
{
  const auto containers = merchant.GetMerchantContainers();
  return std::find(containers.begin(), containers.end(), container) !=
    containers.end();
}

// ADR-063 (a container's opener owns it): a barter's hold of its merchant's
// container. A barter fills its menu from the container the merchant's
// vendor faction names (FACT VENC), which the barterer's engine restocks at
// the barter's open; the barterer's game holds that container for the
// barter's length, one holder at a time as an open holds a container
// (ADR-067 decision 6), so one engine's restock is the record (RecordReset).
// The judgement is wire-rules barter's hold: the target a container the
// server holds, the merchant a game-file actor one of whose factions names
// it, the barterer within the merchant's activation reach (the container may
// stand under the shop's floor or in a cell of its own), and no other holder
// after the prune. Taken, the hold opens no container menu, since the
// barter's own menu is open: no isOpen, no contents, no OpenContainer. Its
// close is the container's second activation (ProcessActivateSecond)
void OnBarterHold(PartOne& partOne, MpActor& barterer,
                  const ActivateMessage& msg)
{
  const auto targetId = static_cast<uint32_t>(msg.data.target);
  const uint32_t merchantId = msg.data.merchant.value_or(0);
  auto container = std::dynamic_pointer_cast<MpObjectReference>(
    partOne.worldState.LookupFormById(targetId));
  const auto& merchantForm = partOne.worldState.LookupFormById(merchantId);
  MpActor* merchant = merchantForm ? merchantForm->AsActor() : nullptr;

  skymp::rules::BarterHoldFacts facts{};
  facts.barterer = barterer.GetFormId();
  facts.container = container && container->GetBaseType() == "CONT";
  facts.merchant = merchant && merchant->GetFormId() < 0xff000000 &&
    !merchant->IsCreatedAsPlayer();
  facts.names_container = facts.container && facts.merchant &&
    MerchantNamesContainer(*merchant, targetId);
  facts.same_space =
    merchant && barterer.GetCellOrWorld() == merchant->GetCellOrWorld();
  if (facts.same_space) {
    facts.distance = (barterer.GetPos() - merchant->GetPos()).Length();
    facts.merchant_size = ActivationTargetSize(*merchant);
  }
  if (facts.container && facts.names_container) {
    container->PruneContainerHolds();
    MpActor* holder = container->GetContainerHolder();
    facts.holder = holder && !container->IsContainerOccupant(&barterer)
      ? holder->GetFormId()
      : 0;
  }
  const auto verdict = skymp::rules::barter_hold(facts);
  if (!verdict.held) {
    spdlog::info("[verb:barter] {}: {:x} barters with {:x} for {:x}: {}; "
                 "refused",
                 std::string(verdict.name), barterer.GetFormId(), merchantId,
                 targetId, std::string(verdict.why));
    return;
  }
  container->TakeBarterHold(barterer, merchantId);
  spdlog::info("[verb:barter] {:x} holds {:x} for its barter with {:x} "
               "({:.0f} units from the merchant, its reach {:.0f}); no "
               "container menu opened",
               barterer.GetFormId(), targetId, merchantId, facts.distance,
               verdict.bound);
}
}

void ActionListener::OnActivate(const RawMessageData& rawMsgData,
                                const ActivateMessage& msg)
{
  if (!partOne.HasEspm())
    throw std::runtime_error("No loaded esm or esp files are found");

  const auto ac = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!ac)
    throw std::runtime_error("Can't do this without Actor attached");

  // SCHEMA_VERSION 40: an Activate carrying `entry` is a
  // trigger entry, never an activation; its own path, before every branch
  // below (the edge checked its shape, wire-validate check_activate)
  if (msg.data.entry) {
    OnTriggerEntry(*ac, msg);
    return;
  }

  // SCHEMA_VERSION 90: an Activate carrying `merchant` is a barter's hold of
  // the merchant's container, never an activation of it (the edge checked
  // its shape, wire-validate check_barter_hold: the sender's own player, no
  // entry, no second activation); its own path, before every branch below
  if (msg.data.merchant) {
    if (msg.data.caster != 0x14 || msg.data.isSecondActivation) {
      spdlog::warn("[verb:barter] {:x} sends a barter's hold of {:x} from "
                   "caster {:x}, second activation {}: no barter's shape; "
                   "dropped",
                   ac->GetFormId(), static_cast<uint32_t>(msg.data.target),
                   static_cast<uint32_t>(msg.data.caster),
                   msg.data.isSecondActivation);
      return;
    }
    OnBarterHold(partOne, *ac, msg);
    return;
  }

  // ADR-048's B, the hazard evidence: a
  // reference's activation of itself is a trap trigger's firing (every
  // vanilla trigger script activates itself, and the engine forwards it to
  // the trap with the plate as the activator; the stepping actor is never
  // the action reference, so no activation names the victim). The firing's
  // owner reports it (ADR-068: the seat that owns the trigger's
  // presser, judged by wire-rules trigger_entry's firing_source: the cell's
  // host, or a game with the cell loaded one of whose actors stands by the
  // trigger); it is noted where and when as a hazard death's evidence (R2)
  // and nothing is activated here.
  if (msg.data.caster == msg.data.target && msg.data.caster != 0x14) {
    auto trigger = std::dynamic_pointer_cast<MpObjectReference>(
      partOne.worldState.LookupFormById(
        static_cast<uint32_t>(msg.data.target)));
    if (!trigger) {
      return;
    }
    const auto cell = partOne.worldState.CellOf(
      trigger->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles),
      trigger->GetPos());
    if (!cell) {
      return;
    }
    const auto firing = skymp::rules::trigger_firing_source(
      GatherFiringFacts(partOne, *ac, trigger.get(), *cell));
    if (firing.code != skymp::rules::TriggerFiringCode::Host &&
        firing.code != skymp::rules::TriggerFiringCode::Loader) {
      spdlog::info("[verb:npc-fate] {}: {:x} reports trigger {:x} firing "
                   "itself in cell {:x}, {}; dropped",
                   std::string(firing.name), ac->GetFormId(),
                   trigger->GetFormId(), *cell, std::string(firing.why));
      return;
    }
    NoteTrapFiring(*trigger, std::chrono::steady_clock::now());
    if (firing.code == skymp::rules::TriggerFiringCode::Loader) {
      spdlog::info("[verb:npc-fate] trigger {:x} fired itself in cell {:x} "
                   "({:x} reports with the cell loaded, its firing): noted as "
                   "a hazard death's evidence",
                   trigger->GetFormId(), *cell, ac->GetFormId());
      return;
    }
    spdlog::info("[verb:npc-fate] trigger {:x} fired itself in cell {:x} (its "
                 "host {:x} reports): noted as a hazard death's evidence",
                 trigger->GetFormId(), *cell, ac->GetFormId());
    return;
  }

  // M4: a reference that is no actor activating
  // another (a plate its spike wall, a lever its portcullis) is a linked
  // activation the cell's host reports; its own path, before the hosted
  // caster's rule below throws on it
  if (msg.data.caster != 0x14) {
    const auto casterId = static_cast<uint32_t>(msg.data.caster);
    const auto& casterForm = partOne.worldState.LookupFormById(casterId);
    MpObjectReference* casterRef =
      casterForm ? casterForm->AsObjectReference() : nullptr;
    if (casterRef && !casterRef->AsActor()) {
      OnLinkedActivation(rawMsgData, *ac, casterId, casterRef,
                         static_cast<uint32_t>(msg.data.target));
      return;
    }
    // ADR-059 decision 2: a played actor other than the reporter's own as the
    // caster is the host's engine echoing the relay below (the guest's figure
    // activated the object there); nothing more to do with it
    if (casterRef && casterRef->AsActor() &&
        partOne.serverState.UserByActor(casterRef->AsActor()) !=
          Networking::InvalidUserId &&
        casterRef->GetFormId() != ac->GetFormId()) {
      spdlog::debug(
        "ActionListener::OnActivate - {:x} reports {:x} activating "
        "{:x}: a relayed activation's echo",
        ac->GetFormId(), casterId, static_cast<uint32_t>(msg.data.target));
      return;
    }
    // ADR-059 decision 2: a caster the server never loads as a form (the
    // loader skips STAT bases: Bleak Falls Temple's puzzle marker 0x3e728,
    // whose activation parents open the portcullis 0x3b9f1) still names a
    // link in the game files; judged by its id alone, with no server-side
    // activation of the target through it
    if (!casterForm && partOne.HasEspm()) {
      const auto rec = partOne.GetEspm().GetBrowser().LookupById(casterId).rec;
      if (rec && rec->GetType() == espm::REFR::kType) {
        OnLinkedActivation(rawMsgData, *ac, casterId, nullptr,
                           static_cast<uint32_t>(msg.data.target));
        return;
      }
      // a caster that is no form and no record falls to the hosted caster
      // rule below, whose throw the dispatcher logs (PartOne_ActivateTest's
      // "Activate with bad hoster" keeps that shape)
    }
  }
  // a hosted caster is its cell's host's;
  // an actor a user plays is nobody's to report for
  uint32_t hosterId = 0;
  if (msg.data.caster != 0x14) {
    const auto& casterForm = partOne.worldState.LookupFormById(
      static_cast<uint32_t>(msg.data.caster));
    MpActor* casterActor = casterForm ? casterForm->AsActor() : nullptr;
    const bool played = casterActor &&
      partOne.serverState.UserByActor(casterActor) !=
        Networking::InvalidUserId;
    MpActor* host = casterActor && !played
      ? partOne.worldState.HostOf(*casterActor)
      : nullptr;
    hosterId = host ? host->GetFormId() : 0;
    if (hosterId != ac->GetFormId()) {
      // design B's door, the arrival: a game-file
      // actor's load door reported by a game that does not simulate it. Its
      // engine walked the actor there in the dark (an actor no game
      // simulates, ADR-051 decision 1), and only that engine can take it
      // through. The one door walk judges it (MpObjectReference::
      // WalkThroughDoor, the Rust cells judge asked for this sender): the
      // far side the sender's own cell while no game simulates the actor,
      // the sender's engine walks it through; anything else a refusal line,
      // never this throw, since a copy waiting at the door reports it again.
      // Activate's world check and the reach rule are skipped: the record
      // stands frozen where the engine no longer has the actor. The rest of
      // the door's activation (the gamemode's event, the linked activations,
      // OnActivate) runs in WalkThroughDoor for an accepted arrival alone
      if (casterActor && !played && casterActor->GetFormId() < 0xff000000 &&
          !msg.data.isSecondActivation) {
        auto door = std::dynamic_pointer_cast<MpObjectReference>(
          partOne.worldState.LookupFormById(
            static_cast<uint32_t>(msg.data.target)));
        if (door && door->WalkThroughDoor(*casterActor, ac)) {
          return;
        }
      }
      std::stringstream ss;
      ss << std::hex << "Bad hoster is attached to caster 0x"
         << msg.data.caster << ", expected 0x" << ac->GetFormId()
         << ", but found 0x" << hosterId;
      throw std::runtime_error(ss.str());
    }
  }

  auto targetPtr = std::dynamic_pointer_cast<MpObjectReference>(
    partOne.worldState.LookupFormById(static_cast<uint32_t>(msg.data.target)));
  if (!targetPtr)
    return;

  // ADR-063: a barter's close, the plain second activation of the merchant's
  // container its barter holds, releases the hold wherever the container
  // stands (in a cell of its own too, which Activate's world check refuses);
  // the container never opened, so nothing else of a close runs
  if (msg.data.isSecondActivation && msg.data.caster == 0x14 &&
      targetPtr->IsBarterHolder(*ac)) {
    targetPtr->RemoveContainerOccupant(*ac);
    spdlog::info("[verb:barter] {:x} closes its barter: {:x} released",
                 ac->GetFormId(), targetPtr->GetFormId());
    return;
  }

  MpObjectReference& caster = msg.data.caster == 0x14
    ? *ac
    : partOne.worldState.GetFormAt<MpObjectReference>(
        static_cast<uint32_t>(msg.data.caster));

  // A client's first activation must be within reach; closing a container
  // (the second activation) is not checked, so nobody is left holding one.
  // Across cells or worlds a distance means nothing: Activate's own check
  // refuses that, with its own error.
  if (!msg.data.isSecondActivation &&
      caster.GetCellOrWorld() == targetPtr->GetCellOrWorld()) {
    const float distance = (caster.GetPos() - targetPtr->GetPos()).Length();
    const auto verdict = skymp::rules::activation_within_reach(
      distance, ActivationTargetSize(*targetPtr));
    if (!verdict.allowed) {
      spdlog::warn("ActionListener::OnActivate - E_ACTIVATE_REACH: {:x} "
                   "activates {:x} from {:.0f} units, reach {:.0f}; refused",
                   caster.GetFormId(), targetPtr->GetFormId(), distance,
                   verdict.bound);
      return;
    }
  }

  // a hosted caster's activation is its host's report (the hand-off's door)
  const bool reportedByHost = msg.data.caster != 0x14;

  // ADR-071 decision 2's table: a pickup
  // is a take, refused on a prop another seat holds or streams awake, the
  // reference standing for every seat (RefusePropPickup). A player's open of
  // a world book takes nothing (the book branch
  // of MpObjectReference::ProcessActivateNormal), so the rule judges a
  // book's Take alone, never its open (a review's point
  // 1). A Take it refuses ends the open, as a take does (a skill book's held
  // record going to its game, MpActor::EndOpenBook), so the player's next
  // activation opens the book again, and sends the player's inventory back,
  // since its own game's Book Menu took a copy the server never gave
  // (assumed)
  const bool bookRead = targetPtr->IsBookReadBy(caster, reportedByHost);
  const bool bookOpen =
    bookRead && ac->GetOpenBook() != targetPtr->GetFormId();
  if (!msg.data.isSecondActivation && !bookOpen &&
      RefusePropPickup(rawMsgData, *ac, *targetPtr)) {
    if (bookRead) {
      ac->EndOpenBook();
      ac->SendInventoryUpdate();
    }
    return;
  }

  // ADR-048's B: where things were set off
  // lately, a hazard death's evidence
  if (!msg.data.isSecondActivation) {
    NoteActivation(*targetPtr, std::chrono::steady_clock::now());
  }
  // the activation goes to the object's owner: a player's own, and an
  // actor's the reporter simulates (its report, checked above)
  // An activator or a movable static runs its engine's own activation on the
  // game that hosts its cell (the client's activation block, lifted there
  // alone: objectReferenceEx.ts liftsInHostedCell), so the host's engine
  // activates the references whose activation parents name it and reports
  // each (OnLinkedActivation, the record of each) for the host's own press
  // and for a press relayed to it; the server's own activation of them would
  // move each a second time (ADR-063)
  const auto& targetType = targetPtr->GetBaseType();
  const bool hostRunsKind = targetType == "ACTI" || targetType == "MSTT";
  bool childrenReported = false;
  if (!msg.data.isSecondActivation) {
    if (msg.data.caster == 0x14) {
      const bool toHost = RelayActivationToHost(*ac, *targetPtr);
      childrenReported = hostRunsKind &&
        (toHost || partOne.worldState.HostOf(*targetPtr) == ac);
    } else if (MpActor* casterActor = caster.AsActor()) {
      constexpr bool kActorOfTheReporter = false;
      RelayActivationToHost(*casterActor, *targetPtr, kActorOfTheReporter);
    }
  }

  // SCHEMA_VERSION 90 (ADR-063, the opener owns the container): a first
  // activation by the sender's own player carries its engine's contents of
  // a container, the record of one the server holds none of (the CONT
  // branch of MpObjectReference::ProcessActivateNormal); wire-validate
  // checked each base once, its count above zero
  std::optional<Inventory> openerContents;
  if (msg.data.contents && msg.data.caster == 0x14 &&
      !msg.data.isSecondActivation) {
    Inventory rows;
    for (const auto& content : *msg.data.contents) {
      if (content.count > 0) {
        rows.AddItems({ Inventory::Entry(
          content.item, static_cast<uint32_t>(content.count)) });
      }
    }
    openerContents = std::move(rows);
  }

  constexpr bool kDefaultProcessingOnlyFalse = false;
  targetPtr->Activate(caster, kDefaultProcessingOnlyFalse,
                      msg.data.isSecondActivation, reportedByHost,
                      openerContents ? &*openerContents : nullptr,
                      childrenReported);
  // an actor's activation ends its
  // concealment (TESObjectREFR::ActivateRef 19796 calls DispelAlteredStates
  // for an actor activator, with no exception; pick-up goes the same way;
  // assumed); the player's own here, a hosted actor's in
  // its host's game
  if (msg.data.caster == 0x14) {
    EndConcealment(partOne, *ac);
  }
  // a hosted actor's activation leaves its equipment as its host reported
  // it: the engine that simulates an NPC owns what it wears, and the host's
  // own equipment report is the record. EquipBestWeapon here would rewrite
  // the record on each activation the host reports (every worn weapon
  // stripped, the inventory's highest-damage WEAP worn in the right hand
  // alone, numChanges one up), and every copy would apply it: a two-hander
  // the host's engine holds in both hands would be recorded in the right
  // hand only, and a watching copy would take it off and on and draw an
  // empty hand (a draugr rising from its alcove activates its
  // CreatureAlcoveMarker four times). The fate roll and Init keep their
  // EquipBestWeapon (MpActor.cpp), the server's own first dressing of an
  // actor no engine has dressed yet
}

namespace {
// a reported stack named by the player's base is the reporting game's own
// (a game's view names its own stacks so, PartOne::BelongingsChestView, and
// its engine's move may keep the name): recorded with no owner, since every
// game would read the name as its own player
void DropOwnPlayerName(Inventory::Entry& entry)
{
  if (entry.ownerId == Inventory::ExtraData::kOwnPlayer) {
    entry.ownerId.reset();
  }
}
}

void ActionListener::OnPutItem(const RawMessageData& rawMsgData,
                               const PutItemMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return;
  }

  auto& ref = partOne.worldState.GetFormAt<MpObjectReference>(msg.target);

  auto worldState = actor->GetParent();
  if (!worldState) {
    return spdlog::error("No WorldState attached");
  }

  Inventory::Entry entry;
  entry.baseId = msg.baseId;
  entry.count = msg.count;
  static_cast<Inventory::ExtraData&>(entry) =
    static_cast<const Inventory::ExtraData&>(msg);
  entry.SetWorn(Inventory::Worn::None);
  DropOwnPlayerName(entry);

  // an arrest's strip, the prisoner's own game's, reported as its engine's
  // moves into the faction's chests, each as its own container event named
  // its chest. The engine strips in GoToPrison from wherever the player
  // stood, so the reach is not asked; the move is PartOne's, and never
  // refused back into the prisoner's game
  if (actor->ArrestStripTakes(ref.GetFormId())) {
    partOne.OnArrestStripPut(*actor, ref, entry);
    return;
  }
  // an owned stack's put into a crime faction's evidence chest is the
  // engine's confiscation, made from wherever the player stood (a fine paid
  // with removeStolen): PartOne's, no reach asked and never refused back
  // into the player's game
  if (entry.ownerId &&
      partOne.CrimeFactionOfEvidenceChest(ref.GetFormId()) != 0) {
    partOne.OnConfiscation(*actor, ref, entry);
    return;
  }
  if (!ContainerMoveWithinReach(*actor, ref, "put")) {
    return;
  }
  const uint32_t before = ref.GetInventory().GetItemCount(entry.baseId);
  ref.PutItem(*actor, entry);
  const uint32_t after = ref.GetInventory().GetItemCount(entry.baseId);
  // a scripted container's owner runs its OnItemAdded for a move that landed
  if (after > before) {
    RelayedActivationMessage event;
    event.event = RelayedActivationMessage::kEventItemAdded;
    event.source = entry.baseId;
    event.count = static_cast<int32_t>(after - before);
    SendScriptEventToOwner(*actor, ref, event, "OnItemAdded");
  }
}

void ActionListener::OnTakeItem(const RawMessageData& rawMsgData,
                                const TakeItemMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return;
  }

  auto& ref = partOne.worldState.GetFormAt<MpObjectReference>(msg.target);

  auto worldState = actor->GetParent();
  if (!worldState) {
    return spdlog::error("No WorldState attached");
  }

  Inventory::Entry entry;
  entry.baseId = msg.baseId;
  entry.count = msg.count;
  static_cast<Inventory::ExtraData&>(entry) =
    static_cast<const Inventory::ExtraData&>(msg);
  // as the put strips it: the record's
  // row matches by every extra but the count, and the taker's worn flag is
  // its own engine's, never the container's
  entry.SetWorn(Inventory::Worn::None);
  DropOwnPlayerName(entry);

  if (!ContainerMoveWithinReach(*actor, ref, "take")) {
    return;
  }
  const uint32_t before = ref.GetInventory().GetItemCount(entry.baseId);
  ref.TakeItem(*actor, entry);
  const uint32_t after = ref.GetInventory().GetItemCount(entry.baseId);
  // a prisoner's take back from its jail's belongings chest comes off its
  // own belongings
  if (after < before) {
    Inventory::Entry taken = entry;
    taken.count = before - after;
    partOne.OnJailChestTake(*actor, ref, taken);
  }
  // and its OnItemRemoved for a take that landed
  if (after < before) {
    RelayedActivationMessage event;
    event.event = RelayedActivationMessage::kEventItemRemoved;
    event.source = entry.baseId;
    event.count = static_cast<int32_t>(before - after);
    SendScriptEventToOwner(*actor, ref, event, "OnItemRemoved");
  }
}

namespace {
const char* RestRefusalName(skymp::rules::RestRefusal refusal)
{
  switch (refusal) {
    case skymp::rules::RestRefusal::Hours:
      return "E_REST_HOURS";
    case skymp::rules::RestRefusal::Off:
      return "E_REST_OFF";
    case skymp::rules::RestRefusal::Dead:
      return "E_REST_DEAD";
    case skymp::rules::RestRefusal::Fighting:
      return "E_REST_FIGHTING";
    default:
      return "E_REST";
  }
}
}

// A player waited or slept (ADR-021 decision 2):
// the shared clock does not move; the server checks the rest (R1) and gives
// the player its recovery (R0), each attribute's regeneration over the rested
// hours at the rates CropRegeneration judges by.
void ActionListener::OnRestIntent(const RawMessageData& rawMsgData,
                                  const RestIntentMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return spdlog::warn("OnRestIntent - no actor for user {}",
                        rawMsgData.userId);
  }

  // the last hit the player dealt or took, as the server saw it
  const auto now = std::chrono::steady_clock::now();
  const auto lastHit = std::max(actor->GetLastHitTime(std::nullopt),
                                actor->GetLastHitTakenTime());
  const bool hasHit = lastHit != std::chrono::steady_clock::time_point{};

  // a sleep is the server's call, from the bed
  // the player last activated; the client's flag comes from a furniture test
  // vanilla beds never pass
  const auto [bedId, bedAt] = actor->GetLastBed();
  std::shared_ptr<MpObjectReference> bed;
  if (bedId) {
    bed = std::dynamic_pointer_cast<MpObjectReference>(
      partOne.worldState.LookupFormById(bedId));
  }
  skymp::rules::BedFacts bedFacts{};
  bedFacts.has_bed = bed != nullptr;
  bedFacts.since_bed_activation_ms = bed
    ? static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now - bedAt)
          .count())
    : 0;
  bedFacts.distance_to_bed =
    bed && bed->GetCellOrWorld() == actor->GetCellOrWorld()
    ? (bed->GetPos() - actor->GetPos()).Length()
    : std::numeric_limits<float>::infinity();
  const bool slept = skymp::rules::rest_slept(bedFacts);

  skymp::rules::RestFacts facts{};
  facts.hours = msg.hours;
  facts.sleep = slept;
  facts.is_dead = actor->IsDead();
  facts.has_hit = hasHit;
  facts.since_last_hit_ms = hasHit
    ? static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now - lastHit)
          .count())
    : 0;
  // ADR-023: no rest in a fight with another player, however long ago
  // its last hit, until it ends (a minute quiet, or walked apart)
  facts.in_fight = partOne.GetFights().in_fight(actor->GetFormId());
  const auto refusal =
    skymp::rules::rest_check(partOne.GetRestSettings(), facts);
  if (refusal != skymp::rules::RestRefusal::Allowed) {
    return spdlog::info("{}: user {} actor {:x} rest of {} h refused",
                        RestRefusalName(refusal), rawMsgData.userId,
                        actor->GetFormId(), msg.hours);
  }

  // the rest runs the player's magic effects
  // for its time, so one of a minute ends in any rest, as in the player's
  // game (Invisibility, for one); first, so a buff's end moves the
  // maximum before the rest's percentages
  actor->AdvanceEffects(skymp::rules::rest_effect_seconds(msg.hours));

  const auto after = [&](float percentage, RegenRate r) {
    skymp::rules::Regen regen{};
    regen.percentage = percentage;
    regen.rate = r.rate;
    regen.rate_mult = r.rateMult;
    return skymp::rules::rest_after(regen, msg.hours);
  };
  ActorValues values = actor->GetActorValues();
  values.healthPercentage =
    after(values.healthPercentage, GetHealthRegenRate(actor));
  values.magickaPercentage =
    after(values.magickaPercentage, GetMagickaRegenRate(actor));
  values.staminaPercentage =
    after(values.staminaPercentage, GetStaminaRegenRate(actor));
  actor->NetSetPercentages(values, nullptr, std::nullopt);

  // the bed's use is over: forget it
  actor->SetLastBed(0, {});
  const uint64_t restedMs =
    skymp::rules::rested_ms(slept, partOne.GetGameTime().timeScale);
  if (restedMs > 0) {
    GrantRested(*actor, restedMs);
  }

  spdlog::info("Rest: user {} actor {:x} {} {} h, percentages now {} {} {}{}",
               rawMsgData.userId, actor->GetFormId(),
               slept ? "slept" : "waited", msg.hours, values.healthPercentage,
               values.magickaPercentage, values.staminaPercentage,
               restedMs > 0 ? fmt::format(", Rested for {} s", restedMs / 1000)
                            : std::string());
}

namespace {
void SendSpellSnippet(MpActor& actor, const char* function, uint32_t spellId)
{
  SpSnippetObjectArgument spell;
  spell.formId = spellId;
  spell.type = "Spell";
  std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    args{ spell };
  if (std::string_view(function) == "AddSpell") {
    args.push_back(false); // abVerbose
  }
  SpSnippet("Actor", function, args, actor.GetFormId())
    .Execute(&actor, SpSnippetMode::kNoReturnResult);
}
}

namespace {
// The STAT every map marker reference places (Skyrim.esm 0x00000010
// "MapMarker").
constexpr uint32_t kMapMarkerBase = 0x00000010;

// A record header's Deleted flag (CommonLibSSE-NG include/RE/T/TESForm.h:62,
// RecordFlags kDeleted = 1 << 5; TESObjectREFR.h:171 the same for
// references; UESP, "Skyrim Mod:Mod File Format", record flags).
constexpr uint32_t kRecordDeleted = 0x00000020;

// The master files' map markers of a type around the player, by reference
// id; a later file's record of the same reference replaces an earlier one's.
// libespm keys references by position over 4096, truncated (Browser.cpp), so
// the scan covers the cells the discovery range reaches, plus one.
std::vector<skymp::rules::MarkerCandidate> MapMarkersNear(
  WorldState& worldState, const MpActor& actor, uint16_t markerType)
{
  const auto& br = worldState.GetEspm().GetBrowser();
  auto& cache = worldState.GetEspmCache();
  const uint32_t world = actor.GetCellOrWorld().ToFormId(worldState.espmFiles);
  const NiPoint3& pos = actor.GetPos();
  const auto cell = [](float v) { return static_cast<int16_t>(v / 4096); };
  const int16_t reach =
    static_cast<int16_t>(skymp::rules::map_marker_range() / 4096) + 1;
  const int16_t cx = cell(pos.x);
  const int16_t cy = cell(pos.y);

  std::map<uint32_t, skymp::rules::MarkerCandidate> found;
  for (size_t i = 0; i < worldState.espmFiles.size(); ++i) {
    const auto* combMapping = br.GetCombMapping(i);
    const auto* rawMapping = br.GetRawMapping(i);
    const uint32_t localWorld = espm::utils::GetMappedId(world, *rawMapping);
    for (int16_t x = cx - reach; x <= cx + reach; ++x) {
      for (int16_t y = cy - reach; y <= cy + reach; ++y) {
        auto records = br.GetRecordsAtPos(localWorld, x, y);
        for (const auto* rec : *records[i]) {
          if (rec->GetType() != "REFR") {
            continue;
          }
          const auto* refr = reinterpret_cast<const espm::REFR*>(rec);
          const auto data = refr->GetData(cache);
          if (!data.loc ||
              espm::utils::GetMappedId(data.baseId, *combMapping) !=
                kMapMarkerBase) {
            continue;
          }
          const uint32_t id =
            espm::utils::GetMappedId(rec->GetId(), *combMapping);
          if ((rec->GetFlags() & kRecordDeleted) ||
              static_cast<uint16_t>(data.mapMarkerType) != markerType) {
            found.erase(id);
            continue;
          }
          skymp::rules::MarkerCandidate c{};
          c.refr_id = id;
          c.x = data.loc->pos[0];
          c.y = data.loc->pos[1];
          c.z = data.loc->pos[2];
          found[id] = c;
        }
      }
    }
  }

  std::vector<skymp::rules::MarkerCandidate> res;
  res.reserve(found.size());
  for (const auto& [id, c] : found) {
    res.push_back(c);
  }
  return res;
}
}

// the client says only that its engine
// discovered a location of a type. The server finds which marker that was
// from the master files and the player's position, and records it on the
// player; a refusal logs the nearest candidate's distance, which is how the
// lab measures the engine's discovery range.
void ActionListener::OnMapMarkerDiscovered(
  const RawMessageData& rawMsgData, const MapMarkerDiscoveredMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return spdlog::warn("OnMapMarkerDiscovered - no actor for user {}",
                        rawMsgData.userId);
  }
  WorldState& worldState = partOne.worldState;
  if (!worldState.HasEspm()) {
    return spdlog::warn("OnMapMarkerDiscovered - no master files");
  }

  const auto candidates = MapMarkersNear(worldState, *actor, msg.markerType);
  const NiPoint3& pos = actor->GetPos();
  const auto choice = skymp::rules::map_marker_discovered(
    pos.x, pos.y, pos.z,
    rust::Slice<const skymp::rules::MarkerCandidate>(candidates.data(),
                                                     candidates.size()));
  if (!choice.found) {
    return spdlog::info(
      "E_MARKER_NONE: user {} actor {:x} discovered a location of type {}, "
      "no marker of it in range (nearest {:x} at {} units)",
      rawMsgData.userId, actor->GetFormId(), msg.markerType, choice.refr_id,
      choice.distance);
  }

  const bool changed = actor->RecordMapMarker(
    FormDesc::FromFormId(choice.refr_id, worldState.espmFiles), msg.canTravel);
  spdlog::info("MapMarker: user {} actor {:x} discovered {:x} (type {}, {} "
               "units{}){}",
               rawMsgData.userId, actor->GetFormId(), choice.refr_id,
               msg.markerType, choice.distance,
               msg.canTravel ? ", fast travel" : "",
               changed ? "" : ", already recorded");
}

// show the player's recorded markers on its
// client's map, Papyrus ObjectReference.AddToMap with each marker as self:
// its own (its discoveries and its own quests' markers) and, since ADR-073
// step 4's S6, every world quest's the journal
// records (PartOne::GetWorldMapMarkers), so a late joiner and a player back
// after a restart are shown them; a marker of both once, with the wider
// travel flag
void ActionListener::SendMapMarkers(MpActor& actor)
{
  auto markers = actor.GetMapMarkers();
  size_t world = 0;
  for (const auto& marker : partOne.GetWorldMapMarkers()) {
    auto own =
      std::find_if(markers.begin(), markers.end(),
                   [&](const MapMarker& m) { return m.refr == marker.refr; });
    if (own == markers.end()) {
      markers.push_back(marker);
      ++world;
    } else {
      own->canTravel = skymp::rules::map_marker_travel_after(own->canTravel,
                                                             marker.canTravel);
    }
  }
  for (const auto& marker : markers) {
    std::vector<std::optional<
      std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
      args{ marker.canTravel };
    SpSnippet("ObjectReference", "AddToMap", args,
              marker.refr.ToFormId(partOne.worldState.espmFiles))
      .Execute(&actor, SpSnippetMode::kNoReturnResult);
  }
  if (!markers.empty()) {
    spdlog::info("MapMarker: actor {:x} shown its {} markers after a login{}",
                 actor.GetFormId(), markers.size(),
                 world == 0
                   ? std::string()
                   : fmt::format(", {} of them a world quest's", world));
  }
}

// after the player ate an ingredient,
// its client reports the effects its engine now knows of it. The server keeps
// the report only when it saw that player eat that ingredient just before,
// and the record only grows.
void ActionListener::OnIngredientEffectsKnown(
  const RawMessageData& rawMsgData, const IngredientEffectsKnownMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return spdlog::warn("OnIngredientEffectsKnown - no actor for user {}",
                        rawMsgData.userId);
  }
  WorldState& worldState = partOne.worldState;
  if (!worldState.HasEspm()) {
    return spdlog::warn("OnIngredientEffectsKnown - no master files");
  }
  const auto lookup =
    worldState.GetEspm().GetBrowser().LookupById(msg.ingredient);
  if (!lookup.rec || lookup.rec->GetType() != "INGR") {
    return spdlog::info("E_EFFECTS_FORM: user {} actor {:x} reported "
                        "effects of {:x}, which is no ingredient",
                        rawMsgData.userId, actor->GetFormId(), msg.ingredient);
  }

  const auto [eatenId, eatenAt] = actor->GetLastEaten();
  const bool hasEat = eatenId != 0;
  const uint64_t sinceEatMs = hasEat
    ? static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - eatenAt)
          .count())
    : 0;
  if (!skymp::rules::ingredient_effects_kept(eatenId == msg.ingredient, hasEat,
                                             sinceEatMs)) {
    return spdlog::info("E_EFFECTS_NO_EAT: user {} actor {:x} reported "
                        "effects {:#x} of {:x}, last ate {:x} {} ms ago",
                        rawMsgData.userId, actor->GetFormId(), msg.mask,
                        msg.ingredient, eatenId, sinceEatMs);
  }

  const bool changed = actor->RecordIngredientEffects(
    FormDesc::FromFormId(msg.ingredient, worldState.espmFiles), msg.mask);
  spdlog::info("IngredientEffects: user {} actor {:x} knows {:#x} of {:x}{}",
               rawMsgData.userId, actor->GetFormId(), msg.mask, msg.ingredient,
               changed ? "" : ", already recorded");
}

// teach the player's recorded effects to
// its client's engine, Papyrus Ingredient.LearnEffect with the ingredient as
// self, one per effect
void ActionListener::SendIngredientEffects(MpActor& actor)
{
  size_t sent = 0;
  for (const auto& entry : actor.GetIngredientEffects()) {
    const uint32_t ingredientId =
      entry.ingredient.ToFormId(partOne.worldState.espmFiles);
    for (int i = 0; i < 4; ++i) {
      if (!(entry.mask & (1 << i))) {
        continue;
      }
      std::vector<std::optional<
        std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
        args{ static_cast<double>(i) };
      SpSnippet("Ingredient", "LearnEffect", args, ingredientId)
        .Execute(&actor, SpSnippetMode::kNoReturnResult);
      ++sent;
    }
  }
  if (sent > 0) {
    spdlog::info("IngredientEffects: actor {:x} taught its {} effects after "
                 "a login",
                 actor.GetFormId(), sent);
  }
}

// Teach the player's recorded enchantments to its client's engine, SKSE's
// Form.SetPlayerKnows(true) with the enchantment as self, one per
// enchantment; assumes a disenchant sets only that known flag
// (CommonLibSSE-NG TESForm.h:349). ShoutSnippets.cpp's word known is the same
// call
void ActionListener::SendKnownEnchantments(MpActor& actor)
{
  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    knows{ true };
  size_t sent = 0;
  for (const auto& enchantment : actor.GetKnownEnchantments()) {
    uint32_t formId = 0;
    try {
      formId = enchantment.ToFormId(partOne.worldState.espmFiles);
    } catch (std::exception& e) {
      spdlog::warn("KnownEnchantments: actor {:x}'s {} is in no loaded "
                   "plugin: {}",
                   actor.GetFormId(), enchantment.ToString(), e.what());
      continue;
    }
    SpSnippet("Form", "SetPlayerKnows", knows, formId)
      .Execute(&actor, SpSnippetMode::kNoReturnResult);
    ++sent;
  }
  if (sent > 0) {
    spdlog::info("KnownEnchantments: actor {:x} taught its {} enchantments "
                 "after a login",
                 actor.GetFormId(), sent);
  }
}

namespace {
// what the server knows of a favorite's form.
// Magic is a SPEL or SHOU in the master files; an item counts while the
// player holds it; a form made in a session (the FF range) or without a
// record is nothing to keep.
skymp::rules::FavoriteKind FavoriteKindOf(WorldState& worldState,
                                          MpActor& actor, uint32_t formId)
{
  using Kind = skymp::rules::FavoriteKind;
  if (formId >= 0xff000000) {
    return Kind::Other;
  }
  const auto lookup = worldState.GetEspm().GetBrowser().LookupById(formId);
  if (!lookup.rec) {
    return Kind::Other;
  }
  const auto type = lookup.rec->GetType();
  if (type == "SPEL" || type == "SHOU") {
    return Kind::Magic;
  }
  return actor.GetInventory().GetItemCount(formId) > 0 ? Kind::HeldItem
                                                       : Kind::MissingItem;
}

// The favorites the rule keeps of `entries`, as (form id, hotkey)
std::vector<skymp::rules::FavoriteEntry> KeptFavorites(
  WorldState& worldState, MpActor& actor,
  const std::vector<std::pair<uint32_t, int8_t>>& entries)
{
  std::vector<skymp::rules::FavoriteFacts> facts;
  facts.reserve(entries.size());
  for (const auto& [formId, hotkey] : entries) {
    facts.push_back(skymp::rules::FavoriteFacts{
      formId, hotkey, FavoriteKindOf(worldState, actor, formId) });
  }
  const auto kept = skymp::rules::favorites_kept(
    rust::Slice<const skymp::rules::FavoriteFacts>(facts.data(),
                                                   facts.size()));
  return std::vector<skymp::rules::FavoriteEntry>(kept.begin(), kept.end());
}
}

// the player's favorites after a menu where
// they change closed. Items count while the player holds them; magic is
// recorded as reported (the server's spell list lacks the starting spells,
// race powers and shouts its engine knows, and the client marks magic only
// when its engine knows it); anything else is dropped. A kept report
// replaces the record.
void ActionListener::OnFavorites(const RawMessageData& rawMsgData,
                                 const FavoritesMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return spdlog::warn("OnFavorites - no actor for user {}",
                        rawMsgData.userId);
  }
  WorldState& worldState = partOne.worldState;
  if (!worldState.HasEspm()) {
    return spdlog::warn("OnFavorites - no master files");
  }

  std::vector<std::pair<uint32_t, int8_t>> reported;
  reported.reserve(msg.entries.size());
  for (const auto& entry : msg.entries) {
    reported.emplace_back(entry.form, entry.hotkey);
  }
  std::vector<Favorite> favorites;
  for (const auto& entry : KeptFavorites(worldState, *actor, reported)) {
    favorites.push_back(Favorite{
      FormDesc::FromFormId(entry.form, worldState.espmFiles), entry.hotkey });
  }
  const size_t keptCount = favorites.size();
  const bool changed = actor->SetFavorites(std::move(favorites));
  spdlog::info("Favorites: user {} actor {:x} keeps {} of {} reported{}",
               rawMsgData.userId, actor->GetFormId(), keptCount,
               msg.entries.size(), changed ? "" : ", unchanged");
}

// the record, through the same rule (an item
// sold since is left out), for the client's engine to mark
void ActionListener::SendFavorites(MpActor& actor)
{
  WorldState& worldState = partOne.worldState;
  const auto recorded = actor.GetFavorites();
  if (recorded.empty() || !worldState.HasEspm()) {
    return;
  }
  std::vector<std::pair<uint32_t, int8_t>> entries;
  entries.reserve(recorded.size());
  for (const auto& favorite : recorded) {
    entries.emplace_back(favorite.form.ToFormId(worldState.espmFiles),
                         favorite.hotkey);
  }
  FavoritesMessage message;
  for (const auto& entry : KeptFavorites(worldState, actor, entries)) {
    message.entries.push_back(
      FavoritesMessage::Entry{ entry.form, entry.hotkey });
  }
  actor.SendToUser(message, true);
  spdlog::info("Favorites: actor {:x} sent {} of {} recorded after a login",
               actor.GetFormId(), message.entries.size(), recorded.size());
}

// the player's RaceMenu look after the
// race menu closed. It is taken only from a race menu the server opened, as
// SkyMP takes an appearance (OnUpdateAppearance), so a look and its hair
// color change together or not at all. The server cannot check a look
// against the engine, so it records it bounded (a JSON object, within the
// wire's capacity) and hands it to every client that shows the player; a new
// client gets it with the player's figure (PartOne's onSubscribe).
void ActionListener::OnRaceMenuPreset(const RawMessageData& rawMsgData,
                                      const RaceMenuPresetMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return spdlog::warn("OnRaceMenuPreset - no actor for user {}",
                        rawMsgData.userId);
  }
  if (!skymp::rules::racemenu_preset_ok(rust::Str(msg.preset))) {
    return spdlog::info("RaceMenu: user {} actor {:x} preset of {} bytes "
                        "refused (not a bounded JSON object)",
                        rawMsgData.userId, actor->GetFormId(),
                        msg.preset.size());
  }
  // the stash of the head parts a race
  // took off (PartOne::RecordRaceLook, wire-rules racemenu::RACE_STASH) is
  // the server's own record, never a seat's word, and a race
  // menu's new look replaces any stash
  const std::string preset =
    PartOne::RaceMenuPresetForGames(std::string(msg.preset));
  // ADR-026: a look whose head parts the server lacks or the race may
  // not wear is no look either, and does not use up the opening
  Appearance derived;
  LookVerdict verdict = LookVerdict::kNotJudged;
  if (auto current = actor->GetAppearance()) {
    verdict = AppearanceFromLook(partOne, *current, preset, derived);
  }
  if (verdict == LookVerdict::kRefused) {
    return spdlog::info("RaceMenu: user {} actor {:x} preset of {} bytes "
                        "refused (E_RACEMENU_PARTS: a head part the server "
                        "lacks or the race may not wear, ADR-026)",
                        rawMsgData.userId, actor->GetFormId(),
                        msg.preset.size());
  }
  // a look that is no look does not use up the opening
  if (!actor->TakeRaceMenuLookDue()) {
    return spdlog::info("RaceMenu: user {} actor {:x} preset of {} bytes "
                        "refused (E_RACEMENU_CLOSED: the server did not open "
                        "the race menu)",
                        rawMsgData.userId, actor->GetFormId(),
                        msg.preset.size());
  }
  if (!actor->SetRaceMenuPreset(preset)) {
    return spdlog::info("RaceMenu: user {} actor {:x} preset unchanged",
                        rawMsgData.userId, actor->GetFormId());
  }
  const size_t sent = SendRaceMenuPresetToOthers(partOne, *actor);
  spdlog::info("RaceMenu: user {} actor {:x} recorded a preset of {} bytes, "
               "sent to {} other players",
               rawMsgData.userId, actor->GetFormId(), msg.preset.size(), sent);
  if (verdict == LookVerdict::kDerived) {
    auto current = actor->GetAppearance();
    if (current && !SameAppearanceParts(derived, *current)) {
      actor->SetAppearance(&derived);
      SendAppearanceToOthers(partOne, *actor, derived);
      spdlog::info("RaceMenu: actor {:x} appearance follows its look "
                   "(ADR-026): {} head parts",
                   actor->GetFormId(), derived.headpartIds.size());
    }
  }
}

void ActionListener::OnOwnHeadParts(const RawMessageData& rawMsgData,
                                    const OwnHeadPartsMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return spdlog::warn("OnOwnHeadParts - no actor for user {}",
                        rawMsgData.userId);
  }
  // the head of every line: whose, under which race, from which list
  const std::string head =
    fmt::format("{:x}'s own head parts under race {:x} ({} from its {} list)",
                actor->GetFormId(), msg.race, msg.parts.size(),
                msg.overlay ? "overlay" : "base");
  // the report's bounds before anything is written, judged by wire-rules
  // player_own::own_head_parts over what the core reads here: the
  // reporter's own player alone (the message names no actor), a recorded
  // look to write, the race that look records (a race overlay's,
  // never reaches the change form, and a report under a race the server
  // refused or has not recorded yet is stale), 1 to 64 parts, the game files
  // and every part an HDPT, and every part one the recorded race may wear
  // (ChangeHeadPart's: its HDPT's valid-race list, RNAM, read
  // as the look's derivation and RecordRaceLook read it, a record that gives
  // no answer taken as yes)
  const auto look = actor->GetAppearance();
  skymp::rules::OwnHeadPartsFacts facts{};
  facts.has_look = static_cast<bool>(look);
  facts.recorded_race = look ? look->raceId : 0;
  facts.reported_race = msg.race;
  facts.files = partOne.HasEspm();
  std::vector<skymp::rules::OwnHeadPartFacts> parts;
  parts.reserve(msg.parts.size());
  for (uint32_t part : msg.parts) {
    skymp::rules::OwnHeadPartFacts row{};
    row.form = part;
    if (facts.files) {
      const auto rec = partOne.GetEspm().GetBrowser().LookupById(part).rec;
      row.kind = rec && rec->GetType() == espm::HDPT::kType;
      row.race_valid = row.kind &&
        partOne.HeadPartRaceListHolds(part, facts.recorded_race)
          .value_or(true);
    }
    parts.push_back(row);
  }
  const auto verdict = skymp::rules::player_own_head_parts(
    facts,
    rust::Slice<const skymp::rules::OwnHeadPartFacts>(parts.data(),
                                                      parts.size()));
  if (verdict.code != 0) {
    return spdlog::warn(
      "[verb:appearance] {}: {}: {}; refused, nothing written",
      std::string(verdict.name), head, std::string(verdict.why));
  }

  // the overlay list's parts are held in memory as the
  // figure's, never on the change form. A login applies the change form's
  // look to the player's own base, so an overlay written there became the
  // base's own parts after a relog, and the cure's race then drew them from
  // the base list. The stored look goes first to every other game, then the
  // look, both the record's with the held parts in place
  // (PartOne::AppearanceForOthers, RaceMenuPresetForOthers); the player's own
  // game draws them already
  if (msg.overlay) {
    if (!partOne.HoldOwnOverlayParts(actor->GetFormId(), msg.parts)) {
      return spdlog::info("[verb:appearance] {}: folded, its figure wears "
                          "them already",
                          head);
    }
    std::string what = "held in memory as its figure's, never on its change "
                       "form (R2)";
    if (!actor->GetRaceMenuPreset().empty()) {
      what += fmt::format(", its RaceMenu look with them sent to {} game(s)",
                          SendRaceMenuPresetToOthers(partOne, *actor));
    }
    SendAppearanceToOthers(partOne, *actor, *look);
    what += fmt::format(", its look with their {} head part(s) sent to every "
                        "game that sees it",
                        msg.parts.size());
    return spdlog::info("[verb:appearance] {}: {}", head, what);
  }

  // R2, the seat's word from its base list: the look wears exactly the
  // reported parts and the stored look names each one of a type the report
  // names once; the stored look goes first to every game that sees the
  // player, then the look, the head part row's shape (each figure is built
  // again at the appearance and loads the stored look its game holds then).
  // A base list report ends any held overlay parts, so the other
  // games are sent the record again even where it folds
  const bool ended = partOne.EndOwnOverlayParts(actor->GetFormId());
  const auto recorded = partOne.RecordOwnHeadParts(*actor, msg.parts);
  if (!recorded.look && !recorded.preset && !ended) {
    return spdlog::info("[verb:appearance] {}: folded, its look wears them "
                        "already",
                        head);
  }
  std::string what = recorded.look || recorded.preset
    ? "recorded on its look as its seat reported them (R2)"
    : "folded on its look";
  if (ended) {
    what += "; its held overlay head parts ended";
  }
  if (recorded.preset || (ended && !actor->GetRaceMenuPreset().empty())) {
    const size_t sent = SendRaceMenuPresetToOthers(partOne, *actor);
    what += recorded.preset
      ? fmt::format(", its RaceMenu look's part(s) of {} type(s) rewritten "
                    "to them and sent to {} game(s)",
                    recorded.rewritten, sent)
      : fmt::format(", its RaceMenu look sent to {} game(s)", sent);
  }
  if (recorded.look || ended) {
    if (const auto now = actor->GetAppearance()) {
      SendAppearanceToOthers(partOne, *actor, *now);
      what += fmt::format(", its look's {} head part(s) sent to every game "
                          "that sees it",
                          now->headpartIds.size());
    }
  }
  spdlog::info("[verb:appearance] {}: {}", head, what);
}

void ActionListener::OnSummon(const RawMessageData& rawMsgData,
                              const SummonMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return spdlog::warn("OnSummon - no actor for user {}", rawMsgData.userId);
  }
  // ADR-063: one engine owns each piece of the world: the caster is the
  // sender's own player (casterId 0 or absent) or an NPC
  // the sender's game simulates, by its server id. A summon is its caster's
  // owner's, so an NPC's summon starts from the NPC's host alone, the rule
  // OnSpellCast keeps for a hosted caster (an actor a user plays is nobody
  // else's to report for, a hosted one its cell's host's): two games each
  // reporting one NPC's summon would be two owners. The reporting game
  // simulates the summon either way, so the row, the bind and the end stay
  // keyed on its player; an end is taken from the row's game whoever hosts
  // the NPC by then (its key is the sender and the local id). wire-validate
  // held the shape; the rule holds the rest
  const uint32_t casterId = msg.casterId.value_or(0);
  MpActor* npc = nullptr;
  if (casterId != 0 && casterId != 0x14 && casterId != actor->GetFormId()) {
    const auto& form = partOne.worldState.LookupFormById(casterId);
    npc = form ? form->AsActor() : nullptr;
    if (!msg.ended &&
        (!npc ||
         partOne.serverState.UserByActor(npc) != Networking::InvalidUserId ||
         partOne.worldState.HostOf(*npc) != actor)) {
      const MpActor* host = npc ? partOne.worldState.HostOf(*npc) : nullptr;
      return spdlog::warn(
        "[verb:summon] E_SUMMON_CASTER: {:x} reports summon {:x} of caster "
        "{:x}, {}; nothing placed (an NPC's summon is its "
        "host's to report)",
        actor->GetFormId(), msg.localId, casterId,
        !npc ? std::string("no actor the record holds")
          : partOne.serverState.UserByActor(npc) != Networking::InvalidUserId
          ? std::string("an actor another user plays")
          : fmt::format("its host {:x}", host ? host->GetFormId() : 0u));
    }
  }
  if (msg.ended) {
    partOne.OnSummonEnd(*actor, msg, npc);
  } else {
    partOne.OnSummonStart(*actor, msg, npc);
  }
}

void ActionListener::SendRaceMenuPreset(MpActor& actor)
{
  auto preset = actor.GetRaceMenuPreset();
  if (preset.empty()) {
    return;
  }
  RaceMenuPresetMessage message;
  message.actor = actor.GetFormId();
  // the player's own game too gets no stash (the V-look review's
  // rule)
  message.preset = PartOne::RaceMenuPresetForGames(std::move(preset));
  actor.SendToUser(message, true);
  spdlog::info("RaceMenu: actor {:x} sent its preset of {} bytes after a "
               "login",
               actor.GetFormId(), message.preset.size());
}

namespace {
// the record and the message as the rule
// takes them
skymp::rules::AvSnapshot ToAvSnapshot(const ActorValueRecord& record)
{
  skymp::rules::AvSnapshot out{};
  for (const auto& [av, base] : record.bases) {
    out.bases.push_back(skymp::rules::AvBase{ av, base });
  }
  for (const auto& skill : record.skills) {
    out.skills.push_back(skymp::rules::AvSkill{ skill.skill, skill.level,
                                                skill.xp, skill.threshold });
  }
  out.xp = record.xp;
  out.threshold = record.threshold;
  out.level = record.level;
  for (const auto& [skill, count] : record.legendary) {
    out.legendary.push_back(skymp::rules::AvLegendary{ skill, count });
  }
  return out;
}

ActorValueRecord ToRecord(const ActorValuesMessage& msg)
{
  ActorValueRecord out;
  for (const auto& base : msg.bases) {
    out.bases.emplace_back(base.av, base.base);
  }
  for (const auto& skill : msg.skills) {
    out.skills.push_back(ActorValueRecord::Skill{ skill.skill, skill.level,
                                                  skill.xp, skill.threshold });
  }
  out.xp = msg.xp;
  out.threshold = msg.threshold;
  out.level = msg.level;
  for (const auto& legendary : msg.legendary) {
    out.legendary.emplace_back(legendary.skill, legendary.count);
  }
  return out;
}

ActorValueRecord ToRecord(const skymp::rules::AvSnapshot& snapshot)
{
  ActorValueRecord out;
  for (const auto& base : snapshot.bases) {
    out.bases.emplace_back(base.av, base.base);
  }
  for (const auto& skill : snapshot.skills) {
    out.skills.push_back(ActorValueRecord::Skill{ skill.skill, skill.level,
                                                  skill.xp, skill.threshold });
  }
  out.xp = snapshot.xp;
  out.threshold = snapshot.threshold;
  out.level = snapshot.level;
  for (const auto& legendary : snapshot.legendary) {
    out.legendary.emplace_back(legendary.skill, legendary.count);
  }
  return out;
}

// the eighteen skills' actor values (CommonLibSSE-NG include/RE/A/
// ActorValues.h: kOneHanded 6 to kEnchanting 23), the ones leveling owns
bool IsSkillActorValue(uint8_t av)
{
  return av >= 6 && av <= 23;
}

std::vector<skymp::rules::AvBase> ToAvBases(
  const std::vector<std::pair<uint8_t, float>>& values)
{
  std::vector<skymp::rules::AvBase> out;
  out.reserve(values.size());
  for (const auto& [av, base] : values) {
    out.push_back(skymp::rules::AvBase{ av, base });
  }
  return out;
}
}

// the player's actor values and progress
// after a skill or level increase. Recorded within bounds (R2; wire-rules
// actor_values), except a value the server set that the report does not
// carry yet; after a login, not until a report shows the login's record
// applied.
void ActionListener::OnActorValues(const RawMessageData& rawMsgData,
                                   const ActorValuesMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return spdlog::warn("OnActorValues - no actor for user {}",
                        rawMsgData.userId);
  }
  const auto report = ToAvSnapshot(ToRecord(msg));
  const auto held = ToAvBases(actor->GetHeldActorValues());
  const rust::Slice<const skymp::rules::AvBase> heldSlice(held.data(),
                                                          held.size());
  if (!skymp::rules::actor_values_report_ok(report, heldSlice)) {
    return spdlog::info("ActorValues: user {} actor {:x} report refused "
                        "(out of bounds)",
                        rawMsgData.userId, actor->GetFormId());
  }
  const auto record = actor->GetActorValueRecord();
  if (actor->IsActorValuesLoginPending()) {
    if (record &&
        !skymp::rules::actor_values_login_applied(ToAvSnapshot(*record),
                                                  report)) {
      // the values it fell under, named (a relaunch's reports were refused for
      // a whole session
      // with no line saying on what)
      std::string under;
      for (const auto& base : skymp::rules::actor_values_login_shortfall(
             ToAvSnapshot(*record), report)) {
        under += fmt::format(" {}:{:.4g}", base.av, base.base);
      }
      return spdlog::info("ActorValues: user {} actor {:x} report before "
                          "the login's record was applied, not taken (level "
                          "{} against the record's {}; under the record:{})",
                          rawMsgData.userId, actor->GetFormId(), msg.level,
                          record->level, under.empty() ? " nothing" : under);
    }
    actor->SetActorValuesLoginPending(false);
  }
  const auto merged = skymp::rules::actor_values_merge(
    ToAvSnapshot(record.value_or(ActorValueRecord{})), report, heldSlice);
  std::vector<std::pair<uint8_t, float>> stillHeld;
  for (const auto& h : merged.held) {
    stillHeld.emplace_back(h.av, h.base);
  }
  const bool holding = !stillHeld.empty();
  actor->SetHeldActorValues(std::move(stillHeld));
  auto next = ToRecord(merged.record);
  if (record) {
    // the perks are the server's (R0) and ride no
    // report, so the merged record carries the ones held
    next.perks = record->perks;
    next.perkPicks = record->perkPicks; // the picks ride no report either
    // with leveling on, the skills, the
    // experience and the level are the server's (R0); the report's numbers
    // for them are its echo at best and stay out of the record, so a pick's
    // conditions read what the server wrote. The bases of the
    // skills' actor values go the same way: the leveling path mirrors a
    // skill's level into them, and a pick reads the bases first.
    if (partOne.LevelingEnabled()) {
      next.skills = record->skills;
      next.xp = record->xp;
      next.threshold = record->threshold;
      next.level = record->level;
      next.legendary = record->legendary;
      next.bases.erase(std::remove_if(next.bases.begin(), next.bases.end(),
                                      [](const std::pair<uint8_t, float>& b) {
                                        return IsSkillActorValue(b.first);
                                      }),
                       next.bases.end());
      for (const auto& base : record->bases) {
        if (IsSkillActorValue(base.first)) {
          next.bases.push_back(base);
        }
      }
    }
  }
  const bool changed = actor->SetActorValueRecord(std::move(next));
  spdlog::info("ActorValues: user {} actor {:x} recorded {} bases, level "
               "{}{}",
               rawMsgData.userId, actor->GetFormId(), msg.bases.size(),
               msg.level, changed ? "" : ", unchanged");
  if (changed) {
    // the other games' figures of this
    // player take the new maxima
    actor->SendMaximaToListeners();
  }
  if (holding) {
    // values the server set that this report does not carry: the record
    // goes back so the player's game applies them
    actor->SendActorValueRecord();
  }
}

// ADR-029's A2: a player's game reports
// the watched globals whose values changed; the server keeps them per player
// (R2, recorded unvalidated) and sets them in its game after a login. A
// global named by a form id no loaded plugin holds reads as unlisted.
void ActionListener::OnPlayerGlobals(const RawMessageData& rawMsgData,
                                     const PlayerGlobalsMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return spdlog::warn("OnPlayerGlobals - no actor for user {}",
                        rawMsgData.userId);
  }
  std::vector<PlayerGlobal> report;
  report.reserve(msg.values.size());
  for (const auto& entry : msg.values) {
    try {
      report.push_back(
        { FormDesc::FromFormId(entry.global, partOne.worldState.espmFiles),
          entry.value });
    } catch (const std::exception&) {
      return spdlog::info("PlayerGlobals: user {} actor {:x} report refused "
                          "(global {:x} is in no loaded plugin)",
                          rawMsgData.userId, actor->GetFormId(), entry.global);
    }
  }
  if (const uint8_t refusal = partOne.CheckPlayerGlobals(report)) {
    return spdlog::info("PlayerGlobals: user {} actor {:x} report refused "
                        "({})",
                        rawMsgData.userId, actor->GetFormId(), refusal);
  }
  const auto merged =
    PartOne::MergePlayerGlobals(actor->GetPlayerGlobals(), report);
  const bool changed = actor->SetPlayerGlobals(merged);
  spdlog::info("PlayerGlobals: user {} actor {:x} recorded {} values{}",
               rawMsgData.userId, actor->GetFormId(), report.size(),
               changed ? "" : ", unchanged");
  // a death from recorded state is the server's word
  // (R0). A listed global may carry a killAt in the settings (Survival's
  // cold need 81b at 1000, the mod's own CheckIfMaxCold threshold); when the
  // record reaches it the server kills the player through its own death
  // path, the respawn following as for any death, and the client's own
  // Kill stays untrusted input (the seat's deferred kill holds it)
  KillByPlayerGlobals(*actor, merged);
}

namespace {
// a monotonic clock in ms, defined with the lock rules below
uint64_t MonotonicMs();
// a name in lower case, ASCII: the engine's event names compare without case
std::string LowerAscii(std::string text)
{
  for (auto& c : text) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return text;
}

// Rule 5: the stage index is the
// record's to check. A quest's stages are its INDX fields (libespm QUST.h
// QuestStage::JournalIndex, QUST.cpp GetQuestStages), int16 in the record
// and u16 on the wire, compared at the wire's width. A stage the quest does
// not define is refused (E_QUEST_STAGE) instead of recorded for every seat's
// engine to park in its journal.
bool QuestHasStage(PartOne& partOne, const espm::RecordHeader* record,
                   uint16_t stage)
{
  const auto qust = espm::Convert<espm::QUST>(record);
  if (!qust) {
    return false;
  }
  for (const auto& questStage :
       qust->GetQuestStages(partOne.worldState.GetEspmCache())) {
    if (questStage.journalIndex &&
        static_cast<uint16_t>(questStage.journalIndex->index) == stage) {
      return true;
    }
  }
  return false;
}

// the wire's cap on a run word's engine stages (wire-schema
// cap::WORD_STAGES)
constexpr size_t kWordStagesPerWord = 16;

// ADR-068 rung 5: the stages whose
// fragments the engine runs with a run word, read from the quest's record as
// canon read them (QuestStageIsEngineStart): for a start (word 1)
// stage 0 and the record's start-up stages (QUST INDX,
// JournalIndex::StartUpStage), for a stop (word 2) its shut-down stages
// (ShutDownStage); each once in the record's order, int16 in the record and
// u16 on the wire as QuestHasStage compares them, at most the wire's cap.
// Every start and stop word the server sends carries them (`wordStages`), so
// the receiver of a served word suppresses the fragments its acting seat ran.
// A start's list also judges a seat's report with no word (OnQuestStage):
// one of its stages is the start word's
std::vector<uint16_t> WordStages(PartOne& partOne,
                                 const espm::RecordHeader* record,
                                 uint32_t word)
{
  std::vector<uint16_t> stages;
  const auto qust = espm::Convert<espm::QUST>(record);
  if (!qust || (word != 1 && word != 2)) {
    return stages;
  }
  using Flags = espm::QUST::QuestStage::JournalIndex;
  for (const auto& questStage :
       qust->GetQuestStages(partOne.worldState.GetEspmCache())) {
    if (!questStage.journalIndex) {
      continue;
    }
    const auto index = static_cast<uint16_t>(questStage.journalIndex->index);
    const auto flags = questStage.journalIndex->flags;
    const bool runs = word == 1
      ? (index == 0 || (flags & Flags::StartUpStage) != 0)
      : (flags & Flags::ShutDownStage) != 0;
    if (runs && stages.size() < kWordStagesPerWord &&
        std::find(stages.begin(), stages.end(), index) == stages.end()) {
      stages.push_back(index);
    }
  }
  return stages;
}

// a run word's `wordStages`, set only when the record flags any
void StampWordStages(PartOne& partOne, QuestStageMessage& message)
{
  if (!message.word || !partOne.HasEspm()) {
    return;
  }
  auto stages = WordStages(
    partOne, partOne.GetEspm().GetBrowser().LookupById(message.quest).rec,
    *message.word);
  if (!stages.empty()) {
    message.wordStages = std::move(stages);
  }
}

// ADR-068 rung 5: whether a line of `name` is due for `reporter`, one a
// minute per seat, the rest counted into it (RefuseStateRow's shape for a
// line that is no refusal of a row)
bool QuestLineDue(
  std::map<std::pair<uint32_t, std::string>,
           std::pair<std::chrono::steady_clock::time_point, uint32_t>>& lines,
  uint32_t reporter, const std::string& name, uint32_t& since)
{
  const auto now = std::chrono::steady_clock::now();
  auto& [said, count] = lines[{ reporter, name }];
  ++count;
  if (said.time_since_epoch().count() != 0 &&
      now - said < std::chrono::minutes(1)) {
    return false;
  }
  since = count;
  said = now;
  count = 0;
  return true;
}

// the actor a report's `acting` names when it is a connected player's
// (ADR-068 rung 5, read 7: a scope's player), else none
MpActor* ConnectedPlayer(PartOne& partOne, uint32_t actorId)
{
  if (actorId < 0xff000000) {
    return nullptr;
  }
  const auto& form = partOne.worldState.LookupFormByIdNoLoad(actorId);
  MpActor* actor = form ? form->AsActor() : nullptr;
  if (!actor ||
      partOne.serverState.UserByActor(actor) == Networking::InvalidUserId) {
    return nullptr;
  }
  return actor;
}

std::vector<skymp::rules::QuestRunRow> QuestRunRows(
  const std::vector<MpChangeFormREFR::QuestRun>& runs)
{
  std::vector<skymp::rules::QuestRunRow> rows;
  rows.reserve(runs.size());
  for (const auto& run : runs) {
    rows.push_back({ run.quest.shortFormId, rust::String(run.quest.file),
                     run.running, run.seq });
  }
  return rows;
}

std::vector<MpChangeFormREFR::QuestRun> QuestRunsOf(
  const rust::Vec<skymp::rules::QuestRunRow>& rows)
{
  std::vector<MpChangeFormREFR::QuestRun> runs;
  runs.reserve(rows.size());
  for (const auto& row : rows) {
    runs.push_back(
      { FormDesc(row.short_id, std::string(row.file)), row.running, row.seq });
  }
  return runs;
}
}

// ADR-056, ADR-068 rung
// 5: a
// player's game reports what its engine did to a quest: set a stage, or
// started or stopped it (`word` 1 or 2; a report with no word of stage 0 or
// of a start-up stage is the start word's, as generalized
// from stage 0). The server checks the quest (a QUST of the load
// order, the world's by the sharing mode: listed in mode list, not denied in
// mode all, and never a player-class quest while the quest scope acts,
// E_QUEST_PLAYER; R1), stamps the acting player (the report's when it names
// a connected player, the scope's player of read 7, else the reporter,
// E_QUEST_ACTING once a minute per seat; the reported `acting` is R2) and
// records it as the world's (R0): a stage the record has is a no-op, a word
// equal to the quest's run is folded, a seat flipping one quest's run past
// the churn bound is held out of the record (E_QUEST_CHURN, wire-rules
// quest_runs), and each record is bounded (QUEST_RECORD_CAP, E_QUEST_FULL;
// RUN_RECORD_CAP, E_QUEST_RUNS_FULL): explicit resource bounds on
// a client-fed table. What moved the record is relayed at once to every
// other connected player with the acting player, its fragment run there
// under that player's scope, a stage whose fragment calls a
// player-class quest's script relayed served instead (applied as a
// load, so only its acting seat runs it). A client names no list, no mode,
// no quest 0 and no replay: those are the login's, server to client. The
// seats' own-start rule (a start-game-enabled quest's own start each
// seat's) retired with the start word, which records that start once.
// SCHEMA_VERSION 43: a report names its cause and its stack's root
// (R2, logged). A run word whose cause is the seat's own is refused
// (E_QUEST_CAUSE: a seat whose rule held it never sends one), one line a
// minute per seat and quest. Two designed paths are not recorded either, each
// in a plain line with no E_QUEST_ code: a run word of a quest a Story Manager
// quest node names while questStoryInstances is "seat", whatever its cause
// (each seat's own instance: a world-caused completion's Stop comes here, as
// A Lovely Letter's Fragment_22 does after a typed setstage), the node named,
// one line a minute per seat and quest; and a stage report the record reads
// as a start (a start-up stage: the seat cannot tell one, the record can)
// with the seat's own cause, one line a minute per seat. Any other stage
// crosses whatever its cause. Under
// questPlayerAliasCause "seat", the default, a world cause rooted at a
// player alias's OnLocationChange is judged the seat's own, its line naming
// the re-judgment. SCHEMA_VERSION 91 (ADR-063): a world-caused stage that
// names no acting player, from the host of the cell it names as its place, is
// relayed with no acting player to the games that have that cell loaded and
// stamped with the reporter to the others; a place the reporter does not host
// is ignored (E_QUEST_PLACE).
void ActionListener::OnQuestStage(const RawMessageData& rawMsgData,
                                  const QuestStageMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return spdlog::warn("OnQuestStage - no actor for user {}",
                        rawMsgData.userId);
  }
  if (!msg.shared.empty() || msg.mode != 0 || msg.quest == 0 ||
      msg.served.value_or(false)) {
    return spdlog::info("QuestStage: user {} actor {:x} report refused (a "
                        "client names no shared list, no mode, no quest 0 "
                        "and no replay)",
                        rawMsgData.userId, actor->GetFormId());
  }
  if (!partOne.HasEspm()) {
    return spdlog::warn("OnQuestStage - no master files");
  }
  // whether the reported stage is one the quest's start runs (WordStages for
  // a start: stage 0 and the record's start-up stages), the fact wire-rules
  // quest_runs judges a report with no word by: a start-up stage's report is
  // the start word's, as a stage-0 report is (read 5, generalized
  // to start-up stages); a form that is no quest names none, refused below
  const auto lookup = partOne.GetEspm().GetBrowser().LookupById(msg.quest);
  const auto startStages = WordStages(partOne, lookup.rec, 1);
  const bool startUp = std::find(startStages.begin(), startStages.end(),
                                 msg.stage) != startStages.end();
  // 0 a stage, 1 a start, 2 a stop; 3 a word the wire refuses first
  const uint8_t what =
    skymp::rules::quest_report_word(msg.word.value_or(0), msg.stage, startUp);
  if (what == 3) {
    return spdlog::info("QuestStage: user {} actor {:x} report refused (word "
                        "{} with stage {})",
                        rawMsgData.userId, actor->GetFormId(),
                        msg.word.value_or(0), msg.stage);
  }
  const char* const verb = what == 1 ? "start" : what == 2 ? "stop" : "stage";
  FormDesc quest;
  try {
    quest = FormDesc::FromFormId(msg.quest, partOne.worldState.espmFiles);
  } catch (const std::exception&) {
    return spdlog::info("E_QUEST_UNKNOWN: user {} actor {:x} reported {} {} "
                        "of {:x}, which is in no loaded plugin",
                        rawMsgData.userId, actor->GetFormId(), verb, msg.stage,
                        msg.quest);
  }
  if (!lookup.rec || lookup.rec->GetType() != "QUST") {
    return spdlog::info("E_QUEST_UNKNOWN: user {} actor {:x} reported {} {} "
                        "of {:x}, which is no quest",
                        rawMsgData.userId, actor->GetFormId(), verb, msg.stage,
                        msg.quest);
  }
  if (what == 0 && !QuestHasStage(partOne, lookup.rec, msg.stage)) {
    return spdlog::info("E_QUEST_STAGE: user {} actor {:x} reported stage {} "
                        "of {}, a stage the quest's record does not define "
                        "(QUST INDX)",
                        rawMsgData.userId, actor->GetFormId(), msg.stage,
                        quest.ToString());
  }
  // the mode's own refusal first (ADR-068 rung
  // 5), the setting's word, then the player class's
  if (const uint8_t refusal = partOne.CheckSharedQuest(quest)) {
    if (refusal == 2) {
      return spdlog::info("E_QUEST_DENIED: user {} actor {:x} reported {} {} "
                          "of {}, a quest the world denies",
                          rawMsgData.userId, actor->GetFormId(), verb,
                          msg.stage, quest.ToString());
    }
    if (refusal == 3) {
      // every seat runs its own player's quest and reports it at the
      // engine's rate until its client takes the login's list: one line a
      // minute per seat, the rest counted
      uint32_t since = 0;
      if (QuestLineDue(questLines, actor->GetFormId(), "E_QUEST_PLAYER",
                       since)) {
        spdlog::info("E_QUEST_PLAYER: user {} actor {:x} reported {} {} of "
                     "{}, a quest of the player class, each player's own "
                     "(ADR-068 rung 5); {} such report(s) since the "
                     "last line",
                     rawMsgData.userId, actor->GetFormId(), verb, msg.stage,
                     quest.ToString(), since);
      }
      return;
    }
    return spdlog::info("E_QUEST_UNLISTED: user {} actor {:x} reported {} {} "
                        "of {}, a quest the world does not share ({})",
                        rawMsgData.userId, actor->GetFormId(), verb, msg.stage,
                        quest.ToString(), refusal);
  }

  // the acting player: the report's when it names a connected player (a
  // relayed fragment's chained set on this seat, read 7), else the reporter
  uint32_t acting = actor->GetFormId();
  if (msg.acting && *msg.acting != actor->GetFormId()) {
    if (MpActor* scoped = ConnectedPlayer(partOne, *msg.acting)) {
      acting = scoped->GetFormId();
    } else {
      uint32_t since = 0;
      if (QuestLineDue(questLines, actor->GetFormId(), "E_QUEST_ACTING",
                       since)) {
        spdlog::info("E_QUEST_ACTING: user {} actor {:x} reported {} {} of "
                     "{} acting for {:x}, no connected player's actor: "
                     "stamped as the reporter; {} such report(s) since the "
                     "last line",
                     rawMsgData.userId, actor->GetFormId(), verb, msg.stage,
                     quest.ToString(), *msg.acting, since);
      }
    }
  }

  // `relay` to every other connected player; a player whose actor `bare`
  // names gets it with no acting player. How many got it, and how many of
  // them bare
  const auto relayToOthers = [&](const QuestStageMessage& relay,
                                 const std::vector<uint32_t>& bare) {
    QuestStageMessage unstamped = relay;
    unstamped.acting.reset();
    std::pair<size_t, size_t> relayed{ 0, 0 };
    for (size_t i = 0, n = partOne.serverState.maxConnectedId; i <= n; ++i) {
      const auto userId = static_cast<Networking::UserId>(i);
      MpActor* other = partOne.serverState.ActorByUser(userId);
      if (userId == rawMsgData.userId || !other) {
        continue;
      }
      const bool inPlace =
        std::find(bare.begin(), bare.end(), other->GetFormId()) != bare.end();
      partOne.GetSendTarget().Send(userId, inPlace ? unstamped : relay, true);
      ++relayed.first;
      relayed.second += inPlace ? 1 : 0;
    }
    return relayed;
  };

  // ADR-068 rung 5 (SCHEMA_VERSION 43): what the seat says
  // made the report, 1 a world cause, 2 its own, 0 none (an older client;
  // the wire refuses any other value first), and its stack's root; both the
  // seat's word (R2), judged by wire-rules quest_runs and named in the lines
  uint8_t cause =
    msg.cause && *msg.cause <= 2 ? static_cast<uint8_t>(*msg.cause) : 0;
  std::string causeWords = cause == 0
    ? std::string()
    : fmt::format("cause {}, root {}, R2", cause == 1 ? "world" : "seat",
                  msg.root && !msg.root->empty() ? *msg.root : "none");
  // a player alias's OnLocationChange is
  // its seat's own cause, the event being about that seat's player, so
  // under questPlayerAliasCause "seat" (the default) a world-caused report
  // whose root, split at its last dot, is such an event (wire-rules
  // quest_runs::root_is_seat_own: the function one of PLAYER_ALIAS_EVENTS,
  // the script one the game files attach to player aliases alone) is judged
  // with the seat's own cause: a run word refused (E_QUEST_CAUSE), a report
  // judged a start not recorded, a plain stage crossing as before. Only ever
  // toward the seat's own, so a forged root gains nothing (R2)
  if (cause == 1 && msg.root && partOne.QuestPlayerAliasCauseSeat()) {
    const auto dot = msg.root->rfind('.');
    if (dot != std::string::npos) {
      const std::string script = msg.root->substr(0, dot);
      const std::string function = msg.root->substr(dot + 1);
      if (skymp::rules::quest_root_is_seat_own(
            function, partOne.ScriptRidesPlayerAliasesOnly(script))) {
        cause = 2;
        causeWords = fmt::format("cause world re-judged the seat's own: {} is "
                                 "a player alias's {}",
                                 *msg.root, function);
      }
    }
  }
  const std::string causeText =
    causeWords.empty() ? std::string() : " (" + causeWords + ")";

  // ADR-073 decision 14: a Story Manager instance with an alias its
  // conditions pick is each seat's own under questStoryInstances "seat", its
  // runs and its stages alike (wire-rules quest_runs' Code::Instance), since
  // each game's engine picks that alias for its own instance: the designed
  // path, so no E_QUEST_ code. Nothing written, relayed or counted; one line
  // a minute per seat and quest, the rest counted into it, naming the picked
  // aliases and the nodes
  const auto keptToSeat = [&](const std::string& act) {
    uint32_t since = 0;
    if (QuestLineDue(questLines, actor->GetFormId(),
                     "story instance " + quest.ToString(), since)) {
      const std::string nodes = partOne.StoryNodesOf(quest);
      const std::string picked = partOne.StoryPickedOf(quest);
      spdlog::info(
        "[verb:quest-stage] the {} of {} by {:x} kept to its seat: a Story "
        "Manager instance whose alias{} {} its conditions pick "
        "(questStoryInstances seat{}){}; user {}'s report not recorded, "
        "nothing relayed; {} such report(s) of the quest since the last line",
        act, quest.ToString(), actor->GetFormId(),
        picked.find(", ") == std::string::npos ? "" : "es", picked,
        causeWords.empty() ? std::string() : "; " + causeWords,
        nodes.empty() ? std::string() : fmt::format(", named by {}", nodes),
        rawMsgData.userId, since);
    }
  };

  if (what != 0) {
    // a run word (wire-rules quest_runs): its cause, a Story
    // Manager instance, the churn, the fold, the cap
    const auto rows = QuestRunRows(partOne.GetQuestRuns());
    const rust::Slice<const skymp::rules::QuestRunRow> record(rows.data(),
                                                              rows.size());
    const auto verdict = partOne.GetQuestRunRules().quest_runs_judge(
      record, quest.shortFormId, quest.file, what, cause, actor->GetFormId(),
      MonotonicMs());
    if (verdict.code == 4 && !msg.word) {
      // a stage report the record judges a start (a start-up stage;
      // the seat holds its stage-0 reports itself) with the seat's own cause,
      // from the login's load or an engine start: the designed path, since
      // the seat cannot tell a start-up stage and the record can, so no
      // E_QUEST_ code. Nothing written or relayed; one line a minute per
      // seat, the rest counted into it
      uint32_t since = 0;
      if (QuestLineDue(questLines, actor->GetFormId(), "seat-own start-up",
                       since)) {
        spdlog::info("QuestStage: user {} actor {:x} reported stage {} of "
                     "{}, which the record reads as its start{}: the seat's "
                     "own, not the world's, nothing recorded; {} "
                     "such report(s) since the last line",
                     rawMsgData.userId, actor->GetFormId(), msg.stage,
                     quest.ToString(), causeText, since);
      }
      return;
    }
    if (verdict.code == 5) {
      keptToSeat(verb);
      return;
    }
    if (verdict.code == 4) {
      // a run word with the seat's own cause (a seat whose rule held
      // it never sends one): nothing written, relayed or counted; one line a
      // minute per seat and quest, the rest counted into it
      const std::string name = std::string(verdict.name);
      uint32_t since = 0;
      if (QuestLineDue(questLines, actor->GetFormId(),
                       name + " " + quest.ToString(), since)) {
        spdlog::info("{}: user {} actor {:x} reported the {} of {}{}: {}; "
                     "not recorded, nothing relayed; {} such report(s) of "
                     "the quest since the last line",
                     name, rawMsgData.userId, actor->GetFormId(), verb,
                     quest.ToString(), causeText, std::string(verdict.why),
                     since);
      }
      return;
    }
    if (verdict.code == 1) {
      return spdlog::debug("QuestStage: user {} actor {:x} reported the {} "
                           "of {}, already the world's",
                           rawMsgData.userId, actor->GetFormId(), verb,
                           quest.ToString());
    }
    if (verdict.code == 2) {
      if (verdict.first) {
        // held for the run: no replay starts or stops it
        partOne.SetQuestRuns(QuestRunsOf(skymp::rules::quest_runs_without(
          record, quest.shortFormId, quest.file)));
      }
      uint32_t since = 0;
      const bool due =
        QuestLineDue(questLines, actor->GetFormId(), "E_QUEST_CHURN", since);
      if (verdict.first || due) {
        spdlog::info(
          "E_QUEST_CHURN: user {} actor {:x} reported the {} of "
          "{}: {}; held out of the world's run record for the "
          "server's run, nothing relayed",
          rawMsgData.userId, actor->GetFormId(), verb, quest.ToString(),
          verdict.first ? std::string("its run flipped past the churn bound "
                                      "on this seat (wire-rules quest_runs, "
                                      "UNMEASURED)")
                        : fmt::format("a held quest ({} such report(s) since "
                                      "the last line)",
                                      since));
      }
      return;
    }
    if (verdict.code == 3) {
      static std::chrono::steady_clock::time_point lastFull;
      const auto now = std::chrono::steady_clock::now();
      if (lastFull == std::chrono::steady_clock::time_point() ||
          now - lastFull >= std::chrono::seconds(10)) {
        spdlog::warn("{}: user {} actor {:x} reported the {} of {}: {}, "
                     "refused (one line per 10 s)",
                     std::string(verdict.name), rawMsgData.userId,
                     actor->GetFormId(), verb, quest.ToString(),
                     std::string(verdict.why));
        lastFull = now;
      }
      return;
    }
    partOne.SetQuestRuns(QuestRunsOf(skymp::rules::quest_runs_merge(
      record, quest.shortFormId, quest.file, what)));
    QuestStageMessage relay;
    relay.quest = msg.quest;
    relay.stage = 0;
    relay.word = what;
    relay.acting = acting;
    StampWordStages(partOne, relay);
    const size_t relayed = relayToOthers(relay, {}).first;
    spdlog::info("[verb:quest-stage] {:x} {} {}: recorded, relayed to {}{}{}",
                 actor->GetFormId(), what == 1 ? "starts" : "stops",
                 quest.ToString(), relayed,
                 relay.wordStages
                   ? fmt::format(" with its engine stages {}",
                                 fmt::join(*relay.wordStages, ", "))
                   : std::string(),
                 causeText);
    // ADR-073 decision 6: a recorded stop ends the quest's leads and
    // the claims of its scenes (their words name the cells' rules again)
    if (what == 2) {
      partOne.QuestStopped(msg.quest);
    }
    return;
  }

  if (partOne.GetQuestRunRules().quest_runs_story_instance(quest.shortFormId,
                                                           quest.file)) {
    keptToSeat(fmt::format("stage {}", msg.stage));
    return;
  }

  const QuestStageDone done{ quest, msg.stage };
  if (partOne.QuestStageDoneAlready(done)) {
    return spdlog::debug("QuestStage: user {} actor {:x} reported stage {} "
                         "of {}, already the world's",
                         rawMsgData.userId, actor->GetFormId(), msg.stage,
                         quest.ToString());
  }
  if (partOne.QuestRecordFull()) {
    // the record is the world's, not a seat's, and every report past the
    // cap says the same thing: one warn line per 10 s
    static std::chrono::steady_clock::time_point lastFull;
    const auto now = std::chrono::steady_clock::now();
    if (lastFull == std::chrono::steady_clock::time_point() ||
        now - lastFull >= std::chrono::seconds(10)) {
      spdlog::warn("E_QUEST_FULL: user {} actor {:x} reported stage {} of {}: "
                   "the world's quest record holds its cap of {} stages, "
                   "refused (one line per 10 s)",
                   rawMsgData.userId, actor->GetFormId(), msg.stage,
                   quest.ToString(), partOne.GetQuestStages().size());
      lastFull = now;
    }
    return;
  }
  const auto before = partOne.GetQuestStages();
  const bool firstStage =
    std::none_of(before.begin(), before.end(),
                 [&](const auto& stage) { return stage.quest == quest; });
  partOne.SetQuestStages(partOne.MergeQuestStage(done));
  // ADR-068 rung 4 (amendment B, read 8): a quest the world records
  // for the first time has filled its aliases, so the items its aliases
  // create go into their containers already attached, once each
  if (firstStage) {
    partOne.AddCreatedItemsOfQuest(msg.quest);
  }

  QuestStageMessage relay;
  relay.quest = msg.quest;
  relay.stage = msg.stage;
  relay.acting = acting;
  // a stage whose fragment calls a
  // player-class quest's script (VC01's cure, DLC1VQ03's progression) is
  // applied as a load on the other seats, so it never turns or cures their
  // own players; only its acting seat ran its fragment
  if (partOne.IsServedStage(quest, msg.stage)) {
    relay.served = true;
  }
  // ADR-063, ADR-073: a world-caused stage that names no acting player is no
  // player's act. Its place, the cell its root ran in, is taken from that
  // cell's host alone (R1): the games that have the cell loaded get the relay
  // with no acting player, so the fragment's rows on the acting seat alone
  // (a screen effect, a rumble) run there as each player's own under the
  // relayed scope, and every other game gets the reporter's stamp and skips
  // them. A place the reporter does not host is ignored, one line a minute
  // per seat (E_QUEST_PLACE). A served stage runs no fragment where it lands
  // and keeps the stamp; a seat cause, a cause re-judged the seat's own and a
  // named acting player never read the place
  std::vector<uint32_t> inPlace;
  std::optional<uint32_t> place;
  if (cause == 1 && !msg.acting && msg.cell && !relay.served.value_or(false)) {
    const auto host = partOne.GetCellHost(*msg.cell);
    if (host.hosted && host.player == actor->GetFormId()) {
      place = *msg.cell;
      inPlace = partOne.GetCellLoaders(*msg.cell);
    } else {
      uint32_t since = 0;
      if (QuestLineDue(questLines, actor->GetFormId(), "E_QUEST_PLACE",
                       since)) {
        spdlog::info(
          "E_QUEST_PLACE: user {} actor {:x} reported stage {} of {} in cell "
          "{:x}, {}: its place ignored, stamped as the reporter; {} such "
          "report(s) since the last line",
          rawMsgData.userId, actor->GetFormId(), msg.stage, quest.ToString(),
          *msg.cell,
          host.hosted ? fmt::format("a cell {:x} hosts", host.player)
                      : std::string("a cell nobody hosts"),
          since);
      }
    }
  }
  const auto [relayed, bare] = relayToOthers(relay, inPlace);
  spdlog::info("[verb:quest-stage] {:x} set {} stage {}: recorded, relayed "
               "to {}{}{}",
               actor->GetFormId(), quest.ToString(), msg.stage, relayed,
               causeText,
               place ? fmt::format("; its place, cell {:x}: {} with no acting "
                                   "player",
                                   *place, bare)
                     : std::string());
}

namespace {
// ADR-058, slice one, physics rung 4: what a reference is to the prop stream,
// read
// from the server's own record alone, never a record lookup and never the
// body's class. An item (libespm's item types, the client's
// FormTypeEx.isItem set, a key and a light among them: libespm
// src/Utils.cpp:41-49), from the game files or server-made (a drop), is a
// prop whose body is one part. A world body is any other game-file reference
// that is no actor, door, container, furniture or static: a trap's rock or
// tripwire, a hinged sign, a cart's wheel. The server holds every movable
// static (WorldState's loader) and no class: whether a world body moves at
// all is each seat's read of its loaded 3D (the root's BSX kDynamic), its
// unvalidated word (R2), bounded here by the kind, the listener check
// (E_PROP_UNSEEN), the step budget and the tether (kWorldBodyTether). A
// server-made reference is no world body (DEF-4e: it has no game-file
// position to be tethered to; WorldState.cpp's split of the ids at
// 0xff000000), nor is a static (DEF-4f: the rule gives a STAT with a dynamic
// model no row). A body (physics rung 5, ADR-071 decision 5) is a
// dead game-file actor no player plays: its ragdoll is a world body of parts
// to every seat (its bones in the seat's walk order), claimed by a touch and
// streamed as any prop, with no tether (a corpse is carried off by design,
// and its game-file position is where it stood alive). A living actor, a
// player's and a server-made one (its id seat-local, change-form's read 4)
// answer None as bodies. A live body (rung 5's live-body kind, a shout on a
// player) is a living actor's
// ragdoll while its engine holds it knocked (ActionKnockDown to ActionGetUp,
// a grip or a shout): a game-file NPC's, claimed by the seat whose cause moved
// it as a dead body is, or a player's, which its own game alone claims
// (ADR-063: a player's own game owns its actor). Whether the actor is knocked
// is the claimant's word, unvalidated (R2): the server records the
// row, refuses every other writer (OnUpdateMovement's one-writer rule), and
// the owner's asleep sample at the get-up returns it to the host. A
// server-made NPC answers None living or dead (its id is seat-local).
// RefusePropPickup asks for an item alone, and the destruction handler for a
// world body alone.
// A world body is also the one kind whose destruction a seat's report
// records (OnDestructionStage, E_DESTRUCTION_KIND)
enum class PropKind
{
  None,
  Item,
  WorldBody,
  Body,
  LiveBody
};

PropKind PropKindOf(MpObjectReference& refr)
{
  if (auto* actor = refr.AsActor()) {
    // a player's body is its own game's alive or dead (a death mid-knock
    // keeps the row its own game's, whose rest returns it: the review of
    // the live-body kind)
    if (actor->GetUserId() != Networking::InvalidUserId) {
      return PropKind::LiveBody;
    }
    if (refr.GetFormId() >= 0xff000000) {
      return PropKind::None;
    }
    return actor->IsDead() ? PropKind::Body : PropKind::LiveBody;
  }
  const auto& baseType = refr.GetBaseType();
  if (espm::utils::IsItem(espm::Type(baseType.c_str()))) {
    return PropKind::Item;
  }
  if (!refr.IsEspmForm()) {
    return PropKind::None;
  }
  if (baseType == "DOOR" || baseType == "CONT" || baseType == "FURN" ||
      baseType == "NPC_" || baseType == "STAT") {
    return PropKind::None;
  }
  return PropKind::WorldBody;
}

// A1 to A7 of ADR-071 decision 2: whether
// `actor` is a listener of `refr`: the server sent its game the reference's
// create word and has not told it the reference is gone (the subscription
// the 3x3 grid squares around each keep, MpObjectReference's
// ForceSubscriptionsUpdate). A consistency fact of the server's own state,
// never a judgment of where the claimant stands (ADR-063 decision 4); it
// replaces the claimant-in-cell gate and the reach gate (E_PROP_CELL,
// E_PROP_REACH), which retire with A1 to A7
bool IsPropListener(const MpObjectReference& refr, const MpActor& actor)
{
  const auto& listeners = refr.GetActorListeners();
  return std::find(listeners.begin(), listeners.end(), &actor) !=
    listeners.end();
}

// how far a world
// body's sample may stand from the body's game-file position. A world body
// is almost every world object (PropKindOf), and since physics rung 4 any
// touch claims one, so a crafted seat could carry one off for good
// at the step budget's pace; the tether keeps every one within a fall of
// where the game files place it. UNMEASURED: a fall's extent (a lab run that
// reads Embershard's rocks; DEF-4b keeps 2048 for rung 4)
constexpr float kWorldBodyTether = 2048.f;

// physics rung 4 (DEF-4h): the most bones a sample may carry, the wire's own
// cap (skymp-wire wire-schema lib.rs:360, cap::PROP_BONES); the Rust edge
// refuses more at decode, and the legacy path's JSON is held to it here
constexpr size_t kPropBonesMax = 64;

// whether a prop refusal's line is due for
// its sender, one line per 10 s per seat, a refused sample's and a refused
// claim's alike, the first at once (unthrottled, a
// claim's references were each said, up to 32 warn lines a second per seat);
// every refusal is counted all the same (CountStream). The last line's time
// is the connection's (UserInfo), so a seat's reconnect starts afresh and the
// table is never larger than the connections
bool PropRefusalLineDue(ServerState& serverState, Networking::UserId user,
                        std::chrono::steady_clock::time_point now)
{
  if (!serverState.IsConnected(user)) {
    return true;
  }
  auto& last = serverState.userInfo[user]->lastPropRefusalLine;
  if (last && now - *last < std::chrono::seconds(10)) {
    return false;
  }
  last = now;
  return true;
}
}

// ADR-058 decision 1, A2, A3 and A5 of
// ADR-071 decision 2: a player's game touched a physics prop it does not
// simulate; since physics rung 2 (ADR-071 decision 6) one claim names one to
// sixteen props, each judged alone, its own verdict, word and line. The
// gates, per reference: the reference a prop the server holds (an item, or
// since physics rung 4 a world body by any touch, admitted by kind: the
// server holds no class, PropKindOf; since physics rung 5 a dead NPC's
// body, never a living actor; E_PROP_KIND), a touch
// the contract names, the claimant a listener of the prop (E_PROP_UNSEEN:
// the server's own record of which games it sent the prop), and the prop's
// record in a cell (E_PROP_OUTSIDE: the cell is the rule's row key, never a
// gate on the claimant). Then the rule (wire-rules props), a world body's as
// an item's: a prop at rest or stalled is the newest toucher's, one epoch
// per prop; a grabbed prop refuses everything (E_PROP_HELD); a prop another
// seat streams awake refuses a contact, a drop or an impulse (E_PROP_MOVING,
// A3; a grab takes it, A2), a trap body's second firing among them; a claim
// from a game that unloaded the prop's cell waits for its load report
// (E_PROP_AWAY); a grab ends the claimant's hold of any other prop (one
// grabbed object per player). Granted, the word (PropOwner) goes reliable to
// every listener of the prop with a user, the claimant among them (it
// learns its epoch); a refused claimant hears the current word, once per
// prop per second, and every refusal counts in the stream counters. The two
// gates that stood here, the claimant in the prop's cell (E_PROP_CELL) and
// within 256, 512 or 2048 units of the record (E_PROP_REACH), retire with
// A1 to A7 (ADR-071 decision 2): they refused carried props
// at a cell's edge against records the
// carrier had already moved.
void ActionListener::OnPropClaim(const RawMessageData& rawMsgData,
                                 const PropClaimMessage& msg)
{
  MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!myActor) {
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  // physics rung 2 (ADR-071 decision 6): one to sixteen references, each
  // judged alone through the gates below, with its own verdict, its own word
  // or answer and its own line, the line a lone reference's (the probes
  // count it by its text); a refusal's line is said once per 10 s per seat,
  // with the seat's refused samples (PropRefusalLineDue)
  const auto claimOne = [&](uint32_t refr) {
    // every touch names a reference the server holds already (NoLoad: a
    // claim never loads the id a seat chose): an item, or
    // a world body (any touch
    // since physics rung 4), which stands loaded with the chunks the
    // claimant's own grid pass loads around it (GetNeighborsByPosition, the
    // 3x3 squares of 4096 units)
    const auto& form = partOne.worldState.LookupFormByIdNoLoad(refr);
    MpObjectReference* prop = form ? form->AsObjectReference() : nullptr;
    const auto refuse = [&](const char* code, const char* why) {
      partOne.serverState.CountStream(
        rawMsgData.userId, static_cast<uint8_t>(MsgType::PropClaim), false);
      if (PropRefusalLineDue(partOne.serverState, rawMsgData.userId, now)) {
        spdlog::warn(
          "[verb:prop-physics] {}: {:x} claims prop {:x} by touch {}; {}",
          code, myActor->GetFormId(), refr, msg.touch, why);
      }
    };
    if (!prop) {
      return refuse("E_PROP_UNKNOWN", "no such reference");
    }
    // physics rung 4: a world body by any touch, as an item; the
    // impulse-only gate retires with it. Rung 5: a dead
    // NPC's body by any touch too (a drag's grab, a shout's impulse), and a
    // knocked living actor's (the live-body kind), a player's by its own
    // game alone
    const PropKind kind = PropKindOf(*prop);
    if (kind == PropKind::None) {
      return refuse("E_PROP_KIND",
                    "neither an item, a world body nor an NPC's or a "
                    "player's body");
    }
    // a trigger the presser rule covers, its player's entry (touch 4) and
    // its game's word that it emptied (touch 5): a world object, ADR-063's
    // toucher, never an item or a body
    constexpr uint32_t kTouchTrigger = 4;
    constexpr uint32_t kTouchTriggerEmpty = 5;
    const bool triggerTouch =
      msg.touch == kTouchTrigger || msg.touch == kTouchTriggerEmpty;
    if (triggerTouch && kind != PropKind::WorldBody) {
      return refuse("E_PROP_KIND",
                    "a trigger touch names a world object, never an item or "
                    "a body");
    }
    const auto* propActor = prop->AsActor();
    const bool self = prop == myActor;
    // A player's body is its own game's, except in another player's grip or
    // throw. A grip is a hand (touch 1, the engine's grab: a Vampiric Grip
    // names its actor as the gripper's grabbed object); a throw is the
    // pusher's impulse (touch 3) on a player its cast hit, the hit the
    // server took (PartOne::ClaimedHit, the cast still in its window), since
    // the pusher's own game throws its copy of that player (the push-figure
    // hook, PushRoute.h). Either makes the body the claimant's until its rest
    // returns it (A4's word, player 0), and the player's own game follows
    // that stream. Any other touch of another player's body (a contact, a
    // drop, an impulse with no hit taken) stays refused: its own game
    // simulates its knock
    constexpr uint32_t kTouchGrab = 1;
    constexpr uint32_t kTouchImpulse = 3;
    if (kind == PropKind::LiveBody && propActor &&
        propActor->GetUserId() != Networking::InvalidUserId && !self &&
        msg.touch != kTouchGrab &&
        !(msg.touch == kTouchImpulse &&
          partOne.ClaimedHit(myActor->GetFormId(), prop->GetFormId()))) {
      return refuse("E_PROP_KIND",
                    "a player's body, which its own game simulates (ADR-063)");
    }
    if (msg.touch > kTouchTriggerEmpty) {
      return refuse("E_PROP_RANGE", "a touch the contract does not name");
    }
    // a game the server never sent the prop, or told it is gone, has no copy
    // to heal, so no word answers it (a claim racing an unsubscription reads
    // here too)
    if (!self && !IsPropListener(*prop, *myActor)) {
      return refuse("E_PROP_UNSEEN",
                    "the claimant is no listener of the prop (its game was "
                    "never sent it, or was told it is gone)");
    }
    // the prop's own cell is the rule's row key, not a gate on the claimant
    const auto cell = partOne.worldState.CellOf(*prop);
    if (!cell) {
      return refuse("E_PROP_OUTSIDE", "the prop's record stands in no cell");
    }
    const auto verdict = partOne.ClaimProp(*myActor, *prop, *cell,
                                           static_cast<uint8_t>(msg.touch));
    switch (verdict) {
      case PartOne::PropClaimVerdict::Granted: {
        const auto epoch = partOne.PropEpochOf(*prop);
        const size_t told = partOne.SendPropOwnerWord(
          prop->GetFormId(), myActor->GetFormId(), epoch);
        spdlog::info("[verb:prop-physics] {:x} claims prop {:x} by touch {}: "
                     "granted, epoch {}; {} listener(s) told",
                     myActor->GetFormId(), prop->GetFormId(), msg.touch, epoch,
                     told);
        // a grip is an assault: the
        // gripper's own engine fights its copy of the gripped player from the
        // grab, and the server hears the grab alone, so the granted grab of
        // another player's body begins the players' fight as a hit does: the
        // gripped player's game is told, and TickFights ends it on both games
        if (kind == PropKind::LiveBody && msg.touch == kTouchGrab && !self &&
            propActor && propActor->GetUserId() != Networking::InvalidUserId) {
          NotifyHostility(*myActor, *prop->AsActor(), now);
        }
        break;
      }
      case PartOne::PropClaimVerdict::Held:
        refuse("E_PROP_HELD",
               triggerTouch ? "another player holds it (its grab, or a "
                              "trigger its body stands in)"
                            : "another player holds it grabbed");
        // the claimant hears who (A5: a refused claim is an owner conflict,
        // answered; the loser of a double grab lets go)
        partOne.AnswerPropWord(rawMsgData.userId, *prop);
        break;
      case PartOne::PropClaimVerdict::Same:
        spdlog::debug("[verb:prop-physics] {:x} claims prop {:x} by touch {}: "
                      "it simulates it already",
                      myActor->GetFormId(), prop->GetFormId(), msg.touch);
        break;
      case PartOne::PropClaimVerdict::Moving:
        // A3, a consistency refusal between two owners, not a check on the
        // claimant (the newest touch from any copy took a prop
        // the other seat was moving); a trap body's second firing reads here
        // too, the first firing winning, and its seat follows the body by the
        // word it heard at the grant until the owner's rest
        refuse(
          "E_PROP_MOVING",
          "another seat streams it awake: a contact, a drop or an impulse "
          "takes a prop at rest, a grab takes it at once");
        partOne.AnswerPropWord(rawMsgData.userId, *prop);
        break;
      case PartOne::PropClaimVerdict::Away:
        // the unload is a state: the
        // claimant's game reported the prop's cell unloaded and has not
        // reported it loaded since, nor had the cell back in its reach, so
        // this claim is a late one (a grab release after a door, a report that
        // raced the unload); the row returned to the host at the unload and
        // stays there
        refuse("E_PROP_AWAY",
               "its game unloaded the prop's cell and has not loaded or "
               "reached it since");
        partOne.AnswerPropWord(rawMsgData.userId, *prop);
        break;
      case PartOne::PropClaimVerdict::Released: {
        // the holder's game counted the last body out of its trigger: the
        // host's again, every listener told with player 0 (A4's word)
        const auto epoch = partOne.PropEpochOf(*prop);
        const size_t told =
          partOne.SendPropOwnerWord(prop->GetFormId(), 0, epoch);
        spdlog::info("[verb:prop-physics] {:x} releases trigger {:x}: "
                     "emptied on its game, the host's again at epoch {}; {} "
                     "listener(s) told",
                     myActor->GetFormId(), prop->GetFormId(), epoch, told);
        break;
      }
    }
  };
  for (const uint32_t refr : msg.refrs) {
    claimOne(refr);
  }
}

// A2 and A3 of ADR-071 decision 2, physics
// rung 1: a pickup is a take. An item reference's activation gives the item
// and deletes a server-made reference for every seat (ProcessActivateNormal's
// pickable branch), and a grab the engine refuses in its own frame ends in
// such a pickup at the key's release: in
// one game a key-up deleted the ingot another game was
// moving. The rule (wire-rules props) reads the claim's rows: a prop another
// player holds is taken by nothing (E_PROP_HELD); any other is taken, one
// another seat streams awake included, as the engine takes a moving item
// into the picker's hand (a hand-off: the deletion ends that stream for
// every seat). A refused pickup does nothing else: the reference stands for
// every seat, nothing reaches the picker's inventory, and its game hears the
// current word, once per prop per second (A5). The picker is the reporting
// game's player, the id the rows name, a hosted caster's pickup its host's.
bool ActionListener::RefusePropPickup(const RawMessageData& rawMsgData,
                                      const MpActor& picker,
                                      MpObjectReference& target)
{
  if (PropKindOf(target) != PropKind::Item) {
    return false;
  }
  const auto refuse = [&](const char* code, const char* why) {
    spdlog::warn("[verb:prop-physics] {}: {:x} picks up prop {:x}; {}", code,
                 picker.GetFormId(), target.GetFormId(), why);
    partOne.AnswerPropWord(rawMsgData.userId, target);
    return true;
  };
  switch (partOne.PropPickup(picker, target)) {
    case PartOne::PropPickupVerdict::Taken:
      return false;
    case PartOne::PropPickupVerdict::Held:
      return refuse("E_PROP_HELD", "another player holds it grabbed");
  }
  return false;
}

// ADR-057 shape A: the
// caster's answer to the server's PlacedRequest for one base. The sender
// must be a player with an actor; the rest (the set, the base, the band) is
// the rule's, judged and logged in PartOne::ReportPlacedObject, which places
// the object for every other seat when the report stands.
void ActionListener::OnPlacedReport(const RawMessageData& rawMsgData,
                                    const PlacedReportMessage& msg)
{
  MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!myActor) {
    return;
  }
  partOne.ReportPlacedObject(*myActor, msg.set, msg.base,
                             NiPoint3{ msg.pos[0], msg.pos[1], msg.pos[2] },
                             msg.yaw);
}

// M5: the uses a player's engine made in the
// last second. Dropped whole while the server's `leveling` switch is off
// (the client's own advance is off as before, so nothing moves); otherwise
// each use runs the formulas into the record (PartOne::ApplySkillUse), the
// Rust edge having bounded the shape and the rate.
void ActionListener::OnSkillUse(const RawMessageData& rawMsgData,
                                const SkillUseMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return;
  }
  if (!partOne.LevelingEnabled()) {
    spdlog::debug("[verb:leveling] {:x} reports {} use(s) with leveling off; "
                  "dropped",
                  actor->GetFormId(), msg.uses.size());
    return;
  }
  for (const auto& use : msg.uses) {
    partOne.ApplySkillUse(*actor, use.skill, use.amount);
  }
}

namespace {
// the Lockpick, Skyrim.esm MISC 0xa
constexpr uint32_t kLockpick = 0xa;

uint64_t MonotonicMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

// ADR-068: a reported argument as the rule reads it, its kind and an
// object's form id (wire-bridge's ScriptArg: 0 null, 1 bool, 2 number, 3
// string, 4 object); its value travels as it came
skymp::rules::ScriptArg ScriptArgOf(
  const std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>& arg)
{
  skymp::rules::ScriptArg out{};
  if (!arg) {
    out.kind = 0;
  } else if (std::holds_alternative<bool>(*arg)) {
    out.kind = 1;
  } else if (std::holds_alternative<double>(*arg)) {
    out.kind = 2;
  } else if (std::holds_alternative<std::string>(*arg)) {
    out.kind = 3;
  } else if (auto object = std::get_if<SpSnippetObjectArgument>(&*arg)) {
    out.kind = 4;
    out.form_id = object->formId;
  }
  return out;
}

// ADR-068 (the hall door's FX, rung 2's merged-head review): a
// game-file placement the server holds no reference for, read from its
// record as AttachEspmRecord reads one it attaches: a REFR alone (an ACHR is
// an actor's, the streams'), whether its base is a door or a container, the
// world or cell its group names (the load order's id) and its position; none
// for another record, for no record, or for one with no base or no place.
// The script seam's placements are a STAT or another base the loader never
// attaches (a room marker, an XMarker a script names), and the prop tether
// (OnPropTransform) reads a held world body's own record here; since physics
// rung 4 the loader holds every movable static (MSTT), so Bleak
// Falls Sanctum 0x371dd's door FX 0x5256c, which
// HallofStoriesKeyholeScript.openDoor plays FXDoorOpen on, is a held
// reference (base 0x52172 RuinsPuzzleDoorFX).
// `actors` (ADR-068 rung 4, a record row's subject): an ACHR is
// placed too, by its record's cell, so an actor the loader never held (an
// initially disabled ambush draugr, Bleak Falls Temple 0x371de's 0x380ba,
// which the trigger 0x4e421's script enables) is judged by that cell's host
struct RecordPlacement
{
  bool doorOrContainer = false;
  bool actor = false;
  uint32_t worldOrCell = 0;
  NiPoint3 pos;
};

std::optional<RecordPlacement> PlacementOfRecord(WorldState& worldState,
                                                 uint32_t formId,
                                                 bool actors = false)
{
  if (!worldState.HasEspm()) {
    return std::nullopt;
  }
  const auto& browser = worldState.GetEspm().GetBrowser();
  const auto lookup = browser.LookupById(formId);
  const auto* achr = actors ? espm::Convert<espm::ACHR>(lookup.rec) : nullptr;
  const auto* refr = espm::Convert<espm::REFR>(lookup.rec);
  if (!refr && !achr) {
    return std::nullopt;
  }
  // an ACHR's data is a REFR's (libespm ACHR::Data derives from it)
  const espm::REFR::Data data = achr
    ? static_cast<espm::REFR::Data>(achr->GetData(worldState.GetEspmCache()))
    : refr->GetData(worldState.GetEspmCache());
  const auto base = browser.LookupById(lookup.ToGlobalId(data.baseId));
  const uint32_t worldOrCell =
    LocationalDataUtils::GetWorldOrCell(browser, lookup);
  if (!base.rec || !data.loc || worldOrCell == 0) {
    return std::nullopt;
  }
  const auto baseType = base.rec->GetType();
  RecordPlacement out;
  out.actor = achr != nullptr;
  out.doorOrContainer =
    !out.actor && (baseType == "DOOR" || baseType == "CONT");
  out.worldOrCell = worldOrCell;
  out.pos = LocationalDataUtils::GetPos(data.loc);
  return out;
}

// ADR-063, the owner of what speaks says it: a line a reference that is no
// actor speaks (a marker a scene's alias forces, which the engine of the
// game hosting the reference's cell voices through its say for a non-actor
// speaker, raising the line's begin naming the reference) is taken from that
// cell's host alone (R1), and relayed as the server's own ActorSpeech naming
// the reference to every other game that has the cell loaded (the cell host
// table's loaders), each of which says it on its own copy of the reference.
// Reliably: a scene's line is spoken once, where an actor's ambient lines
// take the unreliable channel. Nothing is recorded. The reference is placed
// by the server's own reference when it holds one, else by its REFR record
// (PlacementOfRecord); an actor speaks by its idx. The line is noted for
// the script calls' fold: its fragment ran on the host's engine, so a state
// call that fragment forwards from another game is folded (FOLD_LINE). A
// refusal is one line a minute per reporter and code: E_SPEECH_SPEAKER, an
// actor or a reference the server can place nowhere; E_SPEECH_HOST, a cell
// another game or nobody hosts
void RelayReferenceSpeech(PartOne& partOne, MpActor& reporter,
                          const ActorSpeechMessage& msg)
{
  const uint32_t speaker = *msg.speaker;
  const auto refuse = [&](const std::string& code, const std::string& why) {
    static std::map<std::pair<uint32_t, std::string>,
                    std::chrono::steady_clock::time_point>
      said;
    const auto now = std::chrono::steady_clock::now();
    auto& last = said[{ reporter.GetFormId(), code }];
    if (last == std::chrono::steady_clock::time_point() ||
        now - last >= std::chrono::minutes(1)) {
      spdlog::warn("[verb:npc-stream] {}: {:x} sent a line spoken by "
                   "reference {:x}{}: dropped",
                   code, reporter.GetFormId(), speaker, why);
      last = now;
    }
  };
  std::optional<std::pair<uint32_t, NiPoint3>> place;
  const auto& form = partOne.worldState.LookupFormByIdNoLoad(speaker);
  MpObjectReference* held = form ? form->AsObjectReference() : nullptr;
  if (held && held->AsActor()) {
    return refuse("E_SPEECH_SPEAKER", ", an actor, which speaks by its idx");
  }
  if (held) {
    place.emplace(
      held->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles),
      held->GetPos());
  } else if (const auto record =
               PlacementOfRecord(partOne.worldState, speaker)) {
    place.emplace(record->worldOrCell, record->pos);
  }
  const std::optional<uint32_t> cell = place
    ? partOne.worldState.CellOf(place->first, place->second)
    : std::nullopt;
  if (!cell) {
    return refuse("E_SPEECH_SPEAKER",
                  ", which the server neither holds nor reads a placement "
                  "for");
  }
  const auto host = partOne.GetCellHost(*cell);
  if (!host.hosted || host.player != reporter.GetFormId()) {
    return refuse("E_SPEECH_HOST",
                  fmt::format(" in cell {:x}, which {}", *cell,
                              host.hosted
                                ? fmt::format("{:x} hosts", host.player)
                                : std::string("nobody hosts")));
  }
  // the line's fragment ran on this host's engine: the forwards it causes
  // on the games that say the line are folded (wire-rules natives FOLD_LINE)
  partOne.GetScriptCalls().note_line(msg.info, reporter.GetFormId(),
                                     MonotonicMs());
  ActorSpeechMessage relay;
  relay.idx = std::numeric_limits<uint32_t>::max();
  relay.topic = msg.topic;
  relay.info = msg.info;
  relay.speaker = speaker;
  size_t sent = 0;
  for (const uint32_t loader : partOne.GetCellLoaders(*cell)) {
    if (loader == reporter.GetFormId()) {
      continue;
    }
    const auto& loaderForm = partOne.worldState.LookupFormByIdNoLoad(loader);
    MpActor* player = loaderForm ? loaderForm->AsActor() : nullptr;
    const auto user = player ? partOne.serverState.UserByActor(player)
                             : Networking::InvalidUserId;
    if (user == Networking::InvalidUserId) {
      continue;
    }
    partOne.GetSendTarget().Send(user, relay, true);
    ++sent;
  }
  spdlog::info("[verb:npc-stream] speech by reference {:x} in cell {:x} "
               "from {:x}: topic {:x} info {:x} to {} game(s) with the cell "
               "loaded",
               speaker, *cell, reporter.GetFormId(), msg.topic, msg.info,
               sent);
}
}

// M5: a player's perk pick
void ActionListener::OnPerkPick(const RawMessageData& rawMsgData,
                                const PerkPickMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return;
  }
  if (!partOne.PerksEnabled()) {
    spdlog::debug("[verb:perks] {:x} picks {:x} with perks off; dropped",
                  actor->GetFormId(), msg.perk);
    return;
  }
  partOne.PickPerk(*actor, msg.perk);
}

void ActionListener::NoteActRelayed(uint32_t reference, uint32_t player,
                                    uint32_t owner)
{
  constexpr size_t kActsHeld = 256;
  const uint64_t key = (static_cast<uint64_t>(reference) << 32) | player;
  if (actsRelayed.size() >= kActsHeld && !actsRelayed.count(key)) {
    const auto oldest =
      std::min_element(actsRelayed.begin(), actsRelayed.end(),
                       [](const auto& a, const auto& b) {
                         return a.second.second < b.second.second;
                       });
    actsRelayed.erase(oldest);
  }
  actsRelayed[key] = { owner, MonotonicMs() };
}

void ActionListener::OnObjectAnimation(const RawMessageData& rawMsgData,
                                       const ObjectAnimationMessage& msg)
{
  MpActor* reporter = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!reporter) {
    return;
  }
  if (msg.refr == 0 || msg.event.empty()) {
    spdlog::info("[verb:traps] E_OBJANIM_RANGE: {:x} reports an animation "
                 "with refr {:x} and event '{}'",
                 reporter->GetFormId(), msg.refr, msg.event);
    return;
  }
  if (msg.refr >= 0xff000000) {
    // a server-made copy's animation is the server's Papyrus's
    // (PlayAnimation), never a host's report
    spdlog::info("[verb:traps] E_OBJANIM_RANGE: {:x} reports '{}' on {:x}, "
                 "not a game-file reference",
                 reporter->GetFormId(), msg.event, msg.refr);
    return;
  }
  auto refrPtr = std::dynamic_pointer_cast<MpObjectReference>(
    partOne.worldState.LookupFormById(msg.refr));
  if (!refrPtr) {
    spdlog::info("[verb:traps] E_OBJANIM_NO_REF: {:x} reports '{}' on {:x}, "
                 "no such reference",
                 reporter->GetFormId(), msg.event, msg.refr);
    return;
  }
  if (dynamic_cast<MpActor*>(refrPtr.get())) {
    // an actor's animations are UpdateAnimation's and the stream's
    spdlog::info("[verb:traps] E_OBJANIM_ACTOR: {:x} reports '{}' on {:x}, "
                 "an actor",
                 reporter->GetFormId(), msg.event, msg.refr);
    return;
  }
  if (refrPtr->GetBaseType() == "DOOR" || refrPtr->GetBaseType() == "CONT") {
    // a door's open is isOpen's (Activate's path), not an animation; so is a
    // container's lid (the host's chest Close relayed
    // onto the guest's chest under its open ContainerMenu lost the menu its
    // target)
    return;
  }
  const auto cell = partOne.worldState.CellOf(
    refrPtr->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles),
    refrPtr->GetPos());
  if (!cell) {
    spdlog::info("[verb:traps] E_OBJANIM_NO_CELL: {:x} reports '{}' on {:x}, "
                 "whose cell is unknown",
                 reporter->GetFormId(), msg.event, msg.refr);
    return;
  }
  // the fifty fixes' furniture rule (wire-rules object_animation): the owner
  // of a
  // world object's graph event is the engine that drives its graph, a
  // furniture's recorded occupant's owner while it is used (a player's own
  // seat, an NPC's simulator), else the cell's host as before; a
  // furniture's event is relayed and kept nowhere, every other kept as the
  // reference's lastAnimation (R2: the owner's engine computed it)
  skymp::rules::ObjectAnimationFacts facts{};
  facts.reporter = reporter->GetFormId();
  facts.furniture = refrPtr->GetBaseType() == "FURN";
  MpActor* occupant = facts.furniture ? refrPtr->GetOccupant() : nullptr;
  if (occupant) {
    facts.occupant = occupant->GetFormId();
    if (partOne.serverState.UserByActor(occupant) !=
        Networking::InvalidUserId) {
      facts.occupant_owner = occupant->GetFormId();
    } else if (MpActor* simulator = partOne.worldState.HostOf(*occupant)) {
      facts.occupant_owner = simulator->GetFormId();
    }
  }
  facts.cell = *cell;
  const auto host = partOne.GetCellHost(*cell);
  facts.host = host.hosted ? host.player : 0;
  // a heard event (SCHEMA_VERSION 79): the reporter's own player's graph
  // raised it, and the reference's script registered for it on that player
  // when the server served that registration to the player's game
  facts.heard = msg.heard.value_or(false);
  if (facts.heard) {
    const auto served = servedListens.find(
      (static_cast<uint64_t>(msg.refr) << 32) | reporter->GetFormId());
    facts.registered = served != servedListens.end() &&
      served->second.count(LowerAscii(msg.event)) > 0;
  }
  const auto verdict = skymp::rules::object_animation_owner(facts);
  const bool toScript =
    verdict.code == skymp::rules::ObjectAnimationCode::Script;
  const bool byUser = verdict.code == skymp::rules::ObjectAnimationCode::User;
  if (!toScript && !byUser &&
      verdict.code != skymp::rules::ObjectAnimationCode::Host) {
    spdlog::info("[verb:traps] {}: {:x} reports '{}' on {:x} in cell {:x}, {}",
                 std::string(verdict.name), reporter->GetFormId(), msg.event,
                 msg.refr, *cell, std::string(verdict.why));
    return;
  }
  const uint64_t nowMs = MonotonicMs();
  auto& window = objectAnimationWindows[msg.refr];
  if (nowMs - window.startMs >= 1000) {
    window.startMs = nowMs;
    window.count = 0;
  }
  if (window.count >= 8) {
    spdlog::info("[verb:traps] E_OBJANIM_RATE: {:x} reports '{}' on {:x}, "
                 "the ninth in a second on that reference; dropped",
                 reporter->GetFormId(), msg.event, msg.refr);
    return;
  }
  ++window.count;
  // a heard event: the script's owner raises OnAnimationEvent on its copy
  // for the player's figure (RelayedActivation's kEventAnimation); no copy
  // plays the event and nothing keeps it
  if (toScript) {
    RelayedActivationMessage heard;
    heard.event = RelayedActivationMessage::kEventAnimation;
    heard.name = msg.event;
    SendScriptEventToOwner(*reporter, *refrPtr, heard, "OnAnimationEvent");
    return;
  }
  if (verdict.keep) {
    refrPtr->SetLastAnimation(msg.event);
  }
  ObjectAnimationMessage relay;
  relay.refr = msg.refr;
  relay.event = msg.event;
  // the reference's owner, wherever its player stands, and its other
  // listeners
  const size_t relayed =
    refrPtr
      ->SendToOwnerAndActorListeners(
        reporter, true, [&](MpActor& to, bool) { to.SendToUser(relay, true); })
      .sent;
  // every line keeps today's "<refr> animates <refr>" head, which
  // log readers count
  if (byUser && occupant && occupant != reporter) {
    spdlog::info("[verb:traps] {:x} animates {:x} '{}' in cell {:x} (its user "
                 "{:x}'s simulator {:x} reports): relayed to {} game(s), not "
                 "kept",
                 msg.refr, msg.refr, msg.event, *cell, occupant->GetFormId(),
                 reporter->GetFormId(), relayed);
    return;
  }
  if (byUser) {
    spdlog::info("[verb:traps] {:x} animates {:x} '{}' in cell {:x} (its user "
                 "{:x} reports): relayed to {} game(s), not kept",
                 msg.refr, msg.refr, msg.event, *cell, reporter->GetFormId(),
                 relayed);
    return;
  }
  if (!verdict.keep) {
    spdlog::info("[verb:traps] {:x} animates {:x} '{}' in cell {:x} (its host "
                 "{:x} reports): relayed to {} game(s), not kept",
                 msg.refr, msg.refr, msg.event, *cell, reporter->GetFormId(),
                 relayed);
    return;
  }
  spdlog::info("[verb:traps] {:x} animates {:x} '{}' in cell {:x} (its host "
               "{:x} reports): recorded, relayed to {} game(s)",
               msg.refr, msg.refr, msg.event, *cell, reporter->GetFormId(),
               relayed);
}

// ADR-068 (the one seam): the rule judges the shape alone, in two
// steps. Its shape step comes first, before the server reads anything of the
// subject: the reporter's budget (a token for every call that reaches it,
// refused or not), the row, the arguments and the subject's form, so a call
// it refuses costs no lookup (a lookup
// of a subject the server does not hold tries LoadForm, then reads its
// record). For a shaped call the core gathers the subject's facts (the
// reference the server holds, loaded as OnObjectAnimation loads it: the
// server loads references by chunk around players, so a far gate a lever
// turns may not be loaded yet), its kind, the
// host of its cell and that host's epoch, and the rule's owner step judges
// them.
namespace {
// ADR-068 rung 4: a refusal's line, once a minute per reporter and
// code, the rest counted (OnScriptCall's shape)
void RefuseStateRow(
  std::map<std::pair<uint32_t, std::string>,
           std::pair<std::chrono::steady_clock::time_point, uint32_t>>&
    refusals,
  uint32_t reporter, const std::string& name, const std::string& line)
{
  const auto now = std::chrono::steady_clock::now();
  auto& [since, count] = refusals[{ reporter, name }];
  ++count;
  if (since.time_since_epoch().count() != 0 &&
      now - since < std::chrono::minutes(1)) {
    return;
  }
  spdlog::info("{}; refused, {} since the last line", line, count);
  since = now;
  count = 0;
}

// a journal fill's clear: the empty desc, which names no plugin's form (a
// fill never names a server form: wire-validate refuses one)
bool IsClearedFill(const FormDesc& refr)
{
  return refr.shortFormId == 0 && refr.file.empty();
}

// the journal's alias fills as the rules read them (the ref half's entries,
// a clear as 0; a fill whose plugin this load order lacks names nothing here)
std::vector<skymp::rules::AliasFillEntry> JournalFillEntries(
  const std::vector<MpChangeFormREFR::AliasFill>& fills,
  const EspmFileList& files)
{
  std::vector<skymp::rules::AliasFillEntry> record;
  for (const auto& fill : fills) {
    if (!fill.refr) {
      continue;
    }
    try {
      skymp::rules::AliasFillEntry entry{};
      entry.quest = fill.quest.ToFormId(files);
      entry.alias = fill.alias;
      entry.refr = IsClearedFill(*fill.refr) ? 0 : fill.refr->ToFormId(files);
      record.push_back(entry);
    } catch (const std::exception&) {
      // a fill whose plugin this load order lacks names nothing here
    }
  }
  return record;
}

// ADR-073 step 5a: how `actor` fills one of `quest`'s reference
// aliases (wire-rules alias_fills::fills_actor), over the record's aliases
// (libespm QUST::GetQuestAliases with the location aliases set apart, ALFR
// and ALUA in the load order, as AliasCreationsOf reads them; a scene's
// claim reads only the aliases its SCEN names, `only`), the journal's
// reported fills (OnAliasFill's record) and the base's unique flag (its
// NPC_'s ACBS, libespm NPC_::Data::isUnique)
skymp::rules::AliasActorFill ActorAliasFill(PartOne& partOne,
                                            const MpActor& actor,
                                            uint32_t quest,
                                            const std::vector<uint32_t>* only)
{
  const auto& browser = partOne.GetEspm().GetBrowser();
  auto& cache = partOne.worldState.GetEspmCache();
  std::vector<skymp::rules::QuestAliasRow> rows;
  const auto lookup = browser.LookupById(quest);
  if (const auto* qust = espm::Convert<espm::QUST>(lookup.rec)) {
    for (const auto& alias : qust->GetQuestAliases(cache)) {
      if (alias.locationAlias) {
        continue;
      }
      if (only &&
          std::find(only->begin(), only->end(), alias.aliasID) ==
            only->end()) {
        continue;
      }
      skymp::rules::QuestAliasRow row{};
      row.id = alias.aliasID;
      row.created = alias.aliasCreatedObject
        ? lookup.ToGlobalId(alias.aliasCreatedObject)
        : 0;
      row.create_at = alias.createAt;
      row.forced = alias.aliasForcedReference
        ? lookup.ToGlobalId(alias.aliasForcedReference)
        : 0;
      row.unique_actor =
        alias.aliasUniqueActor ? lookup.ToGlobalId(alias.aliasUniqueActor) : 0;
      rows.push_back(row);
    }
  }
  const auto journal =
    JournalFillEntries(partOne.GetAliasFills(), partOne.worldState.espmFiles);
  const uint32_t base = actor.GetBaseId();
  const auto* npc = espm::Convert<espm::NPC_>(browser.LookupById(base).rec);
  const bool unique = npc && npc->GetData(cache).isUnique;
  return skymp::rules::alias_fills_actor(
    rust::Slice<const skymp::rules::QuestAliasRow>(rows.data(), rows.size()),
    rust::Slice<const skymp::rules::AliasFillEntry>(journal.data(),
                                                    journal.size()),
    quest, actor.GetFormId(), base, unique);
}

// kConstant, a GLOB record's flag (CommonLibSSE-NG include/RE/T/
// TESGlobal.h:28, 1 << 6): its value is the game files' on every seat
constexpr uint32_t kGlobalConstantFlag = 0x40;

// the messages a WorldGlobal holds at most (wire-schema cap::WORLD_GLOBALS)
constexpr size_t kWorldGlobalsPerMessage = 512;
}

namespace {
// ADR-097 decision 2: the owner's own copy of an object whose own on and off
// is each player's, turned back on for its own player outside the object's
// one-time record, so that player's walk-up raises the object's entry (a
// platform call on the owner's game, which its script channel does not
// report again)
void TurnOwnersCopyBackOn(MpActor& owner, uint32_t id, const char* when)
{
  SpSnippet("ObjectReference", "EnableNoWait", { false }, id)
    .Execute(&owner, SpSnippetMode::kNoReturnResult);
  spdlog::info("[verb:one-time] {:x} is outside {:x}'s one-time record: its "
               "own copy turned back on {}",
               owner.GetFormId(), id, when);
}

// ADR-068 rung 4 (amendment B; the notes on
// rung 4's state rows, RefState): the owner's
// Enable, EnableNoWait, Disable, DisableNoWait or Delete of a reference,
// recorded. A reference the loader never held is attached by its record
// first (WorldState::AttachForRecord, starting as the game files start it),
// then the rule (wire-rules ref_state) moves the record; a repeat is folded
// (nothing written or relayed; the sequence the owner step took stays
// unused, a gap no receiver reads). The record (isDisabled, isDeleted and
// refStateSeq, the call's sequence) is written through SetRefState and the
// word, DestructionStage with disabled, deleted and seq, goes at once to the
// listeners the reference had before the change but the reporter (a seat the
// change subscribed hears the record behind its create word instead); an
// actor's disable is relayed before MpActor::Disable unsubscribes its
// listeners. R2: the owner's engine ran the call; recorded as
// reported.
void RecordRefState(PartOne& partOne, MpActor& reporter,
                    const ScriptCallMessage& msg,
                    const skymp::rules::ScriptCallVerdict& verdict,
                    MpObjectReference* subject)
{
  const uint32_t id = verdict.subject;
  if (!subject && partOne.worldState.AttachForRecord(id)) {
    const auto& form = partOne.worldState.LookupFormByIdNoLoad(id);
    subject = form ? form->AsObjectReference() : nullptr;
  }
  if (!subject) {
    spdlog::info("[verb:scripts] {:x} reports {}.{} on {:x} (from {}.{}): no "
                 "reference attaches by its record; not recorded",
                 reporter.GetFormId(), msg.cls, msg.fn, id, msg.caller,
                 msg.handler);
    return;
  }
  const auto rule = skymp::rules::ref_state_apply(
    subject->IsDisabled(), subject->IsDeleted(), msg.fn);
  const char* state =
    rule.deleted ? "deleted" : (rule.disabled ? "disabled" : "enabled");
  if (rule.code == 2) {
    return; // the table's row names no ref state native
  }
  // an object whose own on and off a marked visit changed (ADR-097 decision
  // 2): its on and off is each player's (DisabledFor), so each listener
  // hears its own, a repeat too (a player done since the record's Disable
  // holds its copy on until the object's next one)
  const auto& oneTimeRecord = subject->GetScriptState();
  const bool perPlayer = !subject->AsActor() && !rule.deleted &&
    oneTimeRecord && OneTime::OnOffPerPlayer(oneTimeRecord->oneTime);
  if (rule.code == 1 && !perPlayer) {
    spdlog::debug("[verb:scripts] {:x} sets {:x} {} ({}.{} from {}.{}): here "
                  "already, nothing recorded",
                  reporter.GetFormId(), id, state, msg.cls, msg.fn, msg.caller,
                  msg.handler);
    return;
  }
  const std::vector<MpActor*> listeners(subject->GetActorListeners().begin(),
                                        subject->GetActorListeners().end());
  DestructionStageMessage word;
  word.refr = id;
  if (const auto destruction = subject->GetDestruction()) {
    word.stage = destruction->stage;
    word.destroyed = destruction->destroyed;
  }
  word.disabled = rule.disabled;
  word.deleted = rule.deleted;
  word.seq = verdict.seq;
  word.served = false;
  size_t relayed = 0;
  const auto relay = [&] {
    for (MpActor* listener : listeners) {
      if (listener == &reporter ||
          partOne.serverState.UserByActor(listener) ==
            Networking::InvalidUserId) {
        continue;
      }
      if (perPlayer) {
        DestructionStageMessage own = word;
        own.disabled = partOne.DisabledFor(*subject, *listener);
        listener->SendToUser(own, true);
      } else {
        listener->SendToUser(word, true);
      }
      ++relayed;
    }
  };
  if (rule.code == 1) {
    relay();
  } else if (subject->AsActor() && rule.disabled) {
    relay();
    subject->SetRefState(rule.disabled, rule.deleted, verdict.seq);
  } else {
    subject->SetRefState(rule.disabled, rule.deleted, verdict.seq);
    relay();
  }
  spdlog::info("[verb:scripts] {:x} sets {:x} {} ({}.{} from {}.{}, seq {}): "
               "{}, relayed to {} game(s){}",
               reporter.GetFormId(), id, state, msg.cls, msg.fn, msg.caller,
               msg.handler, verdict.seq,
               rule.code == 1 ? "here already" : "recorded", relayed,
               perPlayer ? ", each by its player's one-time record" : "");
  // the owner's engine ran the call on its own copy: an object the owner's
  // own player is outside the one-time record of is turned back on there, so
  // that player's walk-in raises its entry (a platform call on its game,
  // which its script channel does not report again)
  if (perPlayer && rule.disabled && !partOne.DisabledFor(*subject, reporter)) {
    TurnOwnersCopyBackOn(reporter, id, "after its Disable");
  }
}

// An owner's write to its reference's destruction (wire-rules destruction's
// write): SetDestroyed sets or lifts the destroyed flag, ClearDestruction
// takes the stage to none. The record after is kept on the reference, and
// the call goes to the reference's other listeners as the same native with
// the object's sequence, so each runs it on its own copy; a write the record
// holds already is relayed to nobody. A game that subscribes later is served
// the record as it stands then (PartOne's ServeReferenceRecords)
void RecordDestructionWrite(PartOne& partOne, MpActor& reporter,
                            const ScriptCallMessage& msg,
                            const skymp::rules::ScriptCallVerdict& verdict,
                            MpObjectReference* subject)
{
  const uint32_t id = verdict.subject;
  if (!subject && partOne.worldState.AttachForRecord(id)) {
    const auto& form = partOne.worldState.LookupFormByIdNoLoad(id);
    subject = form ? form->AsObjectReference() : nullptr;
  }
  if (!subject) {
    spdlog::info("[verb:scripts] {:x} reports {}.{} on {:x} (from {}.{}): no "
                 "reference attaches by its record; not recorded",
                 reporter.GetFormId(), msg.cls, msg.fn, id, msg.caller,
                 msg.handler);
    return;
  }
  // SetDestroyed's one flag; ClearDestruction has no argument
  bool on = false;
  if (!msg.args.empty() && msg.args.front()) {
    if (const auto* flag = std::get_if<bool>(&*msg.args.front())) {
      on = *flag;
    }
  }
  skymp::rules::DestructionRow record{};
  if (const auto kept = subject->GetDestruction()) {
    record.stage = kept->stage;
    record.destroyed = kept->destroyed;
  }
  const auto rule = skymp::rules::destruction_write(record, msg.fn, on);
  if (rule.verdict == 2) {
    return; // the table's row names no destruction native
  }
  if (rule.verdict == 1) {
    spdlog::debug("[verb:scripts] {:x} reports {}.{} on {:x} (from {}.{}): "
                  "its destruction record says so already (stage {}, "
                  "destroyed {}); nothing recorded",
                  reporter.GetFormId(), msg.cls, msg.fn, id, msg.caller,
                  msg.handler, static_cast<int>(record.stage),
                  record.destroyed);
    return;
  }
  MpChangeFormREFR::Destruction after;
  after.stage = rule.record.stage;
  after.destroyed = rule.record.destroyed;
  subject->SetDestruction(after);
  // the snippet reads its arguments where they stand
  std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    args;
  if (!msg.args.empty()) {
    args.push_back(on);
  }
  SpSnippet relay(msg.cls.c_str(), msg.fn.c_str(), args, id);
  size_t relayed = 0;
  for (MpActor* listener : subject->GetActorListeners()) {
    if (!listener || listener == &reporter ||
        partOne.serverState.UserByActor(listener) ==
          Networking::InvalidUserId) {
      continue;
    }
    relay.Relay(listener, verdict.seq);
    ++relayed;
  }
  spdlog::info("[verb:scripts] {:x} reports {}.{} on {:x} (from {}.{}): its "
               "destruction recorded as stage {}, destroyed {} (was stage "
               "{}, destroyed {}), seq {}, relayed to {} game(s)",
               reporter.GetFormId(), msg.cls, msg.fn, id, msg.caller,
               msg.handler, static_cast<int>(after.stage), after.destroyed,
               static_cast<int>(record.stage), record.destroyed, verdict.seq,
               relayed);
}

// ADR-095 decisions 1 and 4: an owner's reset of its reference (record kind
// 9), the cell's host's ObjectReference.Reset on it, a script's or its
// engine's reset pass's, or a held container's holder's (ADR-063, the owner
// step). One clock, the reporting engine's: what the server records of the
// reference returns to what its cell's reset makes of it, by wire-rules
// reset's `judge`: a dead NPC stood at its placement rolled anew, a harvested
// flora or a taken item back, a placed leveled item the server rolled rolled
// again and its new roll sent to every game (ADR-049), its script record
// dropped, once per grant. A container's contents are never rolled here: the
// report's own (ScriptCall's `landed`, each base once, its count above zero
// by the wire's check; R2, the reporting engine's roll) are the record, set
// exactly and heard by every game that watches the container, once per grant
// for an ordinary container and once a day by the shared clock for a
// merchant's (a vendor faction's VENC names it), whose restock day is stamped
// and sent with them; a report without them leaves the record as it stands,
// and says so
namespace {
// ADR-063: whether the report is an arrested player's own pass in a jail's
// cell another player's game runs: the reporter owns none of the cell's
// records, so only what every game applies from the record alone (a lock, an
// open state) follows its reset. A container the reporter holds is its
// holder's reset, whoever hosts the cell
bool PrisonersResetInHostedJail(PartOne& partOne, MpActor& reporter,
                                MpObjectReference& subject)
{
  const auto* window = reporter.GetArrestWindow();
  if (!window || window->jailCell == 0 ||
      subject.GetContainerHolder() == &reporter) {
    return false;
  }
  const auto cell = partOne.worldState.CellOf(
    subject.GetCellOrWorld().ToFormId(partOne.worldState.espmFiles),
    subject.GetPos());
  if (!cell || *cell != window->jailCell) {
    return false;
  }
  const auto host = partOne.GetCellHost(*cell);
  return host.hosted && host.player != reporter.GetFormId();
}
}

void RecordReset(PartOne& partOne, MpActor& reporter,
                 const ScriptCallMessage& msg,
                 const skymp::rules::ScriptCallVerdict& verdict,
                 MpObjectReference* subject)
{
  const uint32_t id = verdict.subject;
  if (!subject && partOne.worldState.AttachForRecord(id)) {
    const auto& form = partOne.worldState.LookupFormByIdNoLoad(id);
    subject = form ? form->AsObjectReference() : nullptr;
  }
  if (!subject) {
    spdlog::info("[verb:cell-reset] {:x} reports {}.{} on {:x} (from {}.{}): "
                 "no reference the server holds; not recorded",
                 reporter.GetFormId(), msg.cls, msg.fn, id, msg.caller,
                 msg.handler);
    return;
  }
  skymp::rules::ResetHeld held{};
  if (subject->GetBaseType() == "CONT") {
    held.container = true;
    held.merchant = partOne.worldState.IsMerchantContainer(id);
    if (const auto day = subject->GetVendorResetDay()) {
      held.restocked = true;
      held.restocked_on = *day;
    }
  }
  MpActor* actor = subject->AsActor();
  if (actor && actor->IsDead()) {
    held.dead = true;
    held.player = !actor->IsFateRespawned();
    held.placed_dead = actor->IsPlacedDead();
    held.summon = actor->IsSummon();
    if (actor->GetBaseType() == "NPC_") {
      held.unique =
        espm::GetData<espm::NPC_>(actor->GetBaseId(), &partOne.worldState)
          .isUnique;
    }
  }
  held.harvested = subject->IsHarvested();
  // a lock an owner's engine wrote (a door's pick, a key's use): the reset
  // returns the game files' lock
  held.locked = !actor && subject->LockRecorded();
  // an open record no player's hold keeps (a door's; a container's lasts its
  // holder's menu): the reset shut the reference on its owner's game, and the
  // open record applied to it again would open it, which unlocks a locked
  // door (the engine's SetOpen opens by activating, 56233)
  held.open =
    !actor && subject->IsOpen() && subject->GetContainerHolder() == nullptr;
  // ADR-049: a placed leveled item the server rolled is rolled again
  held.leveled_pick = !actor && subject->GetLeveledPick().has_value();
  held.scripted = subject->GetScriptState().has_value();
  skymp::rules::ResetReport report{};
  report.landed = msg.landed.has_value();
  report.reset_at = partOne.GetResetEpoch(id);
  report.epoch = msg.epoch;
  report.guest = PrisonersResetInHostedJail(partOne, reporter, *subject);
  report.days_passed = partOne.worldState.gameTime
    ? partOne.worldState.gameTime().daysPassed
    : 0.f;
  const auto judged = skymp::rules::reference_reset(held, report);

  std::vector<std::string> done;
  // the contents: 0 no container, 1 none reported, 2 recorded, 3 recorded at
  // this grant already, 4 a merchant's restocked on this day already
  switch (judged.contents) {
    case 1:
      done.push_back("no contents reported: its contents' record stands, "
                     "the server rolls none");
      break;
    case 2: {
      Inventory contents;
      for (const auto& landing : *msg.landed) {
        if (landing.count > 0) {
          contents.AddItems({ Inventory::Entry(
            landing.item, static_cast<uint32_t>(landing.count)) });
        }
      }
      if (judged.stamp_day) {
        subject->RecordRestock(contents, judged.day);
        done.push_back(fmt::format(
          "its reported contents recorded, {} entries, its restock day {} "
          "stamped, sent to {} game(s)",
          contents.entries.size(), judged.day,
          subject->GetActorListeners().size()));
      } else {
        subject->RecordContents(contents);
        done.push_back(fmt::format(
          "its reported contents recorded, {} entries, sent to {} game(s)",
          contents.entries.size(), subject->GetActorListeners().size()));
      }
      break;
    }
    case 3:
      done.push_back("its contents reported at this grant already; their "
                     "record stands");
      break;
    case 4:
      done.push_back(fmt::format("a merchant's container restocked on day {} "
                                 "already; its record stands",
                                 judged.day));
      break;
    default:
      break;
  }
  if (judged.stamp_epoch) {
    partOne.SetResetEpoch(id, msg.epoch);
  }
  if (judged.stand && actor) {
    actor->RespawnFated();
    done.push_back("its body stood at its placement");
  }
  // the new roll goes out before the item is back, so a game holds it when
  // the reference shows again
  if (judged.reroll && subject->RerollLeveledPick()) {
    if (partOne.worldState.onPlacementFate) {
      partOne.worldState.onPlacementFate(*subject);
    }
    done.push_back(fmt::format("its leveled item rolled again: {:x}",
                               subject->GetLeveledPick().value_or(0)));
  }
  if (judged.regrow) {
    subject->SetHarvested(false);
    done.push_back("its harvest back");
  }
  if (judged.forget) {
    subject->SetScriptState(std::nullopt);
    done.push_back("its script record dropped");
  }
  if (judged.shut) {
    subject->SetOpen(false);
    done.push_back("its open record shut");
  }
  if (judged.relock) {
    // sent again where the record held it already (an arrest's own relock):
    // the reporter's game may have been served an older lock since
    subject->ReturnLockToFiles(true);
    done.push_back("its lock returned to the game files', sent to every "
                   "game that holds it");
  }
  if (judged.grant_done && judged.contents != 3) {
    done.push_back("reset at this grant already; its record stands");
  }
  if (done.empty()) {
    spdlog::debug("[verb:cell-reset] {:x} reports {}.{} on {:x} (from {}.{}) "
                  "at epoch {}: nothing it holds is its cell's reset's; its "
                  "record stands",
                  reporter.GetFormId(), msg.cls, msg.fn, id, msg.caller,
                  msg.handler, msg.epoch);
    return;
  }
  spdlog::info("[verb:cell-reset] {:x} reports {}.{} on {:x} (from {}.{}) at "
               "epoch {}: {}",
               reporter.GetFormId(), msg.cls, msg.fn, id, msg.caller,
               msg.handler, msg.epoch, fmt::join(done, "; "));
}

// a call's object argument and number, as the standing's rule reads them (a
// None object as 0, the first number as an integer)
std::pair<uint32_t, int64_t> StandingArgs(const ScriptCallMessage& msg)
{
  uint32_t object = 0;
  int64_t number = 0;
  bool objectRead = false;
  bool numberRead = false;
  for (const auto& arg : msg.args) {
    if (!arg) {
      objectRead = true; // a None object
      continue;
    }
    if (auto o = std::get_if<SpSnippetObjectArgument>(&*arg);
        o && !objectRead) {
      object = static_cast<uint32_t>(o->formId);
      objectRead = true;
    } else if (auto d = std::get_if<double>(&*arg); d && !numberRead) {
      // finite by the wire's own check; a Papyrus Int, read whole
      number =
        static_cast<int64_t>(std::clamp(*d, -2147483648.0, 2147483647.0));
      numberRead = true;
    }
  }
  return { object, number };
}

// ADR-068 rung 4 (the standing; the notes on
// rung 4's state rows): an NPC's simulator's
// SetFactionRank, ModFactionRank, RemoveFromFaction, RemoveFromAllFactions,
// SetCrimeFaction or SetRelationshipRank, merged into the NPC's record by
// the rule (wire-rules standing) and relayed at once to the NPC's other
// listeners as the one applier that brings each engine to the record's value
// (a step lands as the rank it reached), with the call's sequence
// (SpSnippet::Relay). libespm reads no CRIF, so while the record keeps no
// crime faction the base's is unread and no SetCrimeFaction folds against
// it. Refusals once a minute per reporter and code (E_STANDING_FACTION,
// _RANK, _OTHER). R2: the simulator's engine ran the call; its
// numbers are bounded, never judged.
void RecordStanding(
  PartOne& partOne, MpActor& reporter, const ScriptCallMessage& msg,
  const skymp::rules::ScriptCallVerdict& verdict, MpObjectReference* subject,
  std::map<std::pair<uint32_t, std::string>,
           std::pair<std::chrono::steady_clock::time_point, uint32_t>>&
    refusals)
{
  MpActor* npc = subject ? subject->AsActor() : nullptr;
  if (!npc || !partOne.HasEspm()) {
    return;
  }
  const auto& files = partOne.worldState.espmFiles;
  const auto& browser = partOne.GetEspm().GetBrowser();
  const auto [object, number] = StandingArgs(msg);
  const auto* objectRec = object ? browser.LookupById(object).rec : nullptr;
  const bool factionIsFact = objectRec && objectRec->GetType() == "FACT";
  bool otherIsActor = objectRec && objectRec->GetType() == "ACHR";
  if (object != 0 && !otherIsActor) {
    const auto& form = partOne.worldState.LookupFormByIdNoLoad(object);
    otherIsActor = form && form->AsActor();
  }
  std::vector<skymp::rules::StandingFaction> factions;
  for (const auto& faction : npc->GetFactionRanks()) {
    try {
      factions.push_back({ faction.formDesc.ToFormId(files), faction.rank });
    } catch (const std::exception&) {
    }
  }
  uint32_t crime = 0xffffffffu; // the base's, unread
  if (const auto recorded = npc->GetCrimeFactionRecord()) {
    crime = 0;
    if (recorded->shortFormId != 0 || !recorded->file.empty()) {
      try {
        crime = recorded->ToFormId(files);
      } catch (const std::exception&) {
      }
    }
  }
  std::vector<skymp::rules::StandingRelation> relationships;
  for (const auto& relationship : npc->GetRelationships()) {
    try {
      relationships.push_back(
        { relationship.other.ToFormId(files), relationship.rank });
    } catch (const std::exception&) {
    }
  }
  const auto rule = skymp::rules::standing_judge(
    msg.fn, object, number, factionIsFact, otherIsActor,
    rust::Slice<const skymp::rules::StandingFaction>(factions.data(),
                                                     factions.size()),
    crime,
    rust::Slice<const skymp::rules::StandingRelation>(relationships.data(),
                                                      relationships.size()));
  if (rule.code == 3) {
    return;
  }
  if (rule.code == 2) {
    RefuseStateRow(refusals, reporter.GetFormId(), std::string(rule.name),
                   fmt::format("[verb:scripts] {}: {:x} reports {}.{} on {:x} "
                               "(from {}.{}): {}",
                               std::string(rule.name), reporter.GetFormId(),
                               msg.cls, msg.fn, npc->GetFormId(), msg.caller,
                               msg.handler, std::string(rule.why)));
    return;
  }
  if (rule.code == 1) {
    spdlog::debug("[verb:scripts] {:x} reports {}.{} on {:x}: its standing "
                  "holds it already",
                  reporter.GetFormId(), msg.cls, msg.fn, npc->GetFormId());
    return;
  }
  FormDesc form;
  if (rule.form != 0) {
    try {
      form = FormDesc::FromFormId(rule.form, files);
    } catch (const std::exception&) {
      return;
    }
  }
  const char* applier = "";
  std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    args;
  // an object argument numbered as SerializeArguments numbers one (an actor
  // the server holds by its long id, SpSnippet::MakeLongFormId; a player's
  // actor as 0x14 to that player's own game, SpSnippet::Relay's MakeMessage)
  const auto object_ = [&](const char* type) {
    if (rule.form == 0) {
      args.push_back(std::nullopt);
    } else {
      args.push_back(SpSnippetObjectArgument{
        SpSnippet::MakeLongFormId(&partOne.worldState, rule.form), type });
    }
  };
  switch (rule.change) {
    case 1:
      npc->SetFactionRank(form, rule.rank);
      applier = "SetFactionRank";
      object_("Faction");
      args.push_back(static_cast<double>(rule.rank));
      break;
    case 2:
      npc->RemoveFromFaction(form);
      applier = "RemoveFromFaction";
      object_("Faction");
      break;
    case 3:
      npc->RemoveFromAllFactions();
      applier = "RemoveFromAllFactions";
      break;
    case 4:
      npc->SetCrimeFactionRecord(form);
      applier = "SetCrimeFaction";
      object_("Faction");
      break;
    case 5:
      npc->SetRelationshipRank(form, rule.rank);
      applier = "SetRelationshipRank";
      object_("Actor");
      args.push_back(static_cast<double>(rule.rank));
      break;
    default:
      return;
  }
  SpSnippet relay("Actor", applier, args, npc->GetFormId());
  size_t relayed = 0;
  for (MpActor* listener : npc->GetActorListeners()) {
    if (!listener || listener == &reporter ||
        partOne.serverState.UserByActor(listener) ==
          Networking::InvalidUserId) {
      continue;
    }
    relay.Relay(listener, verdict.seq);
    ++relayed;
  }
  spdlog::info("[verb:scripts] {:x} reports {}.{} on {:x} (from {}.{}): its "
               "standing recorded as Actor.{}, seq {}, relayed to {} game(s)",
               reporter.GetFormId(), msg.cls, msg.fn, npc->GetFormId(),
               msg.caller, msg.handler, applier, verdict.seq, relayed);
}

// ADR-062's SetAV row as amended (ADR-068 rung 4's state rows): an NPC's
// simulator's SetActorValue, its AI variables (Variable01 to
// Variable10, wire-rules ai_variables) recorded on the NPC's change form and
// relayed at once to its other listeners as SetActorValue with the
// variable's own spelling and the call's sequence (SpSnippet::Relay), so
// every copy holds the value its packages' and idles' conditions read and
// the next game that simulates the NPC reads it too. Any other actor value
// ran on the simulator alone and is not recorded. Refusal once a minute per
// reporter and code (E_AIVAR_VALUE). R2: the simulator's engine set the
// value; it is bounded, never judged.
void RecordAiVariable(
  PartOne& partOne, MpActor& reporter, const ScriptCallMessage& msg,
  const skymp::rules::ScriptCallVerdict& verdict, MpObjectReference* subject,
  std::map<std::pair<uint32_t, std::string>,
           std::pair<std::chrono::steady_clock::time_point, uint32_t>>&
    refusals)
{
  MpActor* npc = subject ? subject->AsActor() : nullptr;
  if (!npc || msg.args.size() < 2 || !msg.args[0] || !msg.args[1]) {
    return;
  }
  const auto* name = std::get_if<std::string>(&*msg.args[0]);
  const auto* value = std::get_if<double>(&*msg.args[1]);
  if (!name || !value) {
    return;
  }
  std::vector<skymp::rules::AiVariableValue> record;
  for (const auto& variable : npc->GetAiVariables()) {
    record.push_back({ variable.index, variable.value });
  }
  const auto rule = skymp::rules::ai_variable_judge(
    *name, *value,
    rust::Slice<const skymp::rules::AiVariableValue>(record.data(),
                                                     record.size()));
  if (rule.code == 3) {
    return;
  }
  if (rule.code == 2) {
    RefuseStateRow(refusals, reporter.GetFormId(), std::string(rule.name),
                   fmt::format("[verb:scripts] {}: {:x} reports {}.{} on {:x} "
                               "(from {}.{}): {}",
                               std::string(rule.name), reporter.GetFormId(),
                               msg.cls, msg.fn, npc->GetFormId(), msg.caller,
                               msg.handler, std::string(rule.why)));
    return;
  }
  if (rule.code == 1) {
    spdlog::debug("[verb:scripts] {:x} reports {}.{} on {:x}: its AI "
                  "variables hold it already",
                  reporter.GetFormId(), msg.cls, msg.fn, npc->GetFormId());
    return;
  }
  npc->SetAiVariable(rule.index, rule.value);
  const std::string variable(rule.name);
  std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    args;
  args.push_back(variable);
  args.push_back(static_cast<double>(rule.value));
  SpSnippet relay("Actor", "SetActorValue", args, npc->GetFormId());
  size_t relayed = 0;
  for (MpActor* listener : npc->GetActorListeners()) {
    if (!listener || listener == &reporter ||
        partOne.serverState.UserByActor(listener) ==
          Networking::InvalidUserId) {
      continue;
    }
    relay.Relay(listener, verdict.seq);
    ++relayed;
  }
  spdlog::info("[verb:scripts] {:x} reports {}.{} on {:x} (from {}.{}): its "
               "AI variable {} recorded at {}, seq {}, relayed to {} game(s)",
               reporter.GetFormId(), msg.cls, msg.fn, npc->GetFormId(),
               msg.caller, msg.handler, variable, rule.value, verdict.seq,
               relayed);
}

// a call's argument `i` as an object's form id (0 for None, an argument that
// is no object, or none at `i`)
uint32_t ObjectArgAt(const ScriptCallMessage& msg, size_t i)
{
  if (i >= msg.args.size() || !msg.args[i]) {
    return 0;
  }
  const auto* object = std::get_if<SpSnippetObjectArgument>(&*msg.args[i]);
  return object && object->formId <= std::numeric_limits<uint32_t>::max()
    ? static_cast<uint32_t>(object->formId)
    : 0;
}

// the row's form, its first argument's object (0 for None or an argument
// that is no object)
uint32_t OwnRowForm(const ScriptCallMessage& msg)
{
  return ObjectArgAt(msg, 0);
}

// a call's argument `i` as a number (0 for none or another kind): AddItem's
// and RemoveItem's aiCount, which wire-rules player_own::item_count judges
// (wire-validate refuses a number that is not finite first)
double NumberArgAt(const ScriptCallMessage& msg, size_t i)
{
  if (i >= msg.args.size() || !msg.args[i]) {
    return 0;
  }
  const auto* number = std::get_if<double>(&*msg.args[i]);
  return number ? *number : 0;
}

// the stacks a removal of `count` of `form`
// takes from `inventory`, its plain stack first (no extra data: the stack a
// script's AddItem and a pickup join), then the form's other stacks in the
// record's order, each as the record holds it with the count taken from it,
// so Inventory::RemoveItems, which matches a stack by its extra data, finds
// every one and never throws; never more than the record holds (wire-rules
// player_own clamps the count first). Which stack the engine itself took is
// its own, unread
std::vector<Inventory::Entry> StacksToRemove(const Inventory& inventory,
                                             uint32_t form, uint32_t count)
{
  std::vector<Inventory::Entry> stacks;
  uint32_t left = count;
  const Inventory::Entry plain(form, 0);
  for (const bool plainPass : { true, false }) {
    for (const auto& entry : inventory.entries) {
      if (left == 0) {
        return stacks;
      }
      if (entry.baseId != form || entry.count == 0 ||
          entry.EqualExceptCount(plain) != plainPass) {
        continue;
      }
      Inventory::Entry taken = entry;
      taken.count = std::min(left, entry.count);
      left -= taken.count;
      stacks.push_back(taken);
    }
  }
  return stacks;
}

bool NamesFunc(const std::string& fn, const char* name)
{
  return fn.size() == std::strlen(name) &&
    std::equal(fn.begin(), fn.end(), name, [](char a, char b) {
           return std::tolower(static_cast<unsigned char>(a)) ==
             std::tolower(static_cast<unsigned char>(b));
         });
}

// the leveled gap: a leveled AddItem on the
// reporter's own player whose report carries its roll (ScriptCall's
// `landed`, SCHEMA_VERSION 44: what the engine's roll put in the player's
// inventory, read inside the call's AddItemFunctor on the seat). The call's
// form must be a leveled item list (an LVLI), else its landings land on no
// list (E_SCRIPTCALL_ARGS). Each landing is judged by wire-rules player_own
// as a plain add of its base (its record type, the count the record holds,
// the stacks and whether the base needs a new one, the u32 room), refused by
// name first when the base is none the list can roll (E_SCRIPTCALL_ROLL:
// PartOne::LeveledReach, the list's entries with nested
// lists followed), and the accepted ones are written together as plain
// grants (MpObjectReference::AddPlainItems: one record edit, save request and
// inventory update for the call, whose update the player's own game alone
// hears at the tick, and one OnItemAdded per landing). The call's work is
// one plain AddItem's plus a constant per landing, since the record budget
// spends one token per call (wire-rules natives' BURST_RECORD, at most 255
// landings each). One line
// names the landings recorded (the first eight, the rest counted), or that
// the roll landed nothing; each refusal is RefuseStateRow's, one line a
// minute per seat and code. R2: the seat's word that its engine's roll
// landed these bases, checked against the list's reach and never
// rolled again here
void RecordLandings(
  PartOne& partOne, MpActor& reporter, const ScriptCallMessage& msg,
  uint32_t list, const std::string& listType,
  std::map<std::pair<uint32_t, std::string>,
           std::pair<std::chrono::steady_clock::time_point, uint32_t>>&
    refusals)
{
  const auto& landed = *msg.landed;
  const auto said = [&](const std::string& what) {
    spdlog::info("[verb:quest-stage] {:x}'s own {}.{} {:x} (from {}.{}): {}",
                 reporter.GetFormId(), msg.cls, msg.fn, list, msg.caller,
                 msg.handler, what);
  };
  if (listType != espm::LVLI::kType) {
    return RefuseStateRow(
      refusals, reporter.GetFormId(), "E_SCRIPTCALL_ARGS",
      fmt::format("[verb:quest-stage] E_SCRIPTCALL_ARGS: {:x}'s own {}.{} "
                  "{:x} (from {}.{}): {:x} is no leveled list (LVLI), so its "
                  "{} landing(s) land on no list: nothing is written",
                  reporter.GetFormId(), msg.cls, msg.fn, list, msg.caller,
                  msg.handler, list, landed.size()));
  }
  if (landed.empty()) {
    return said("its roll landed nothing");
  }
  const auto& reach = partOne.LeveledReach(list); // sorted
  const auto& browser = partOne.GetEspm().GetBrowser();
  const std::vector<skymp::rules::ScriptPropertyRow> none;
  // the record's facts for each landed base, read in one pass over its
  // stacks (the count it holds over them, and whether it has the plain stack
  // a plain add joins), then carried forward as the call's accepted landings
  // move them, so each landing is judged as a plain AddItem would be after
  // the ones before it (Fix B's 4096 stacks counted landing by landing),
  // while the stacks are read once for the call, not once per landing (the
  // `held` map below)
  struct Held
  {
    uint32_t count = 0;
    bool plain = false;
  };
  std::unordered_map<uint32_t, Held> held;
  for (const auto& landing : landed) {
    held.emplace(landing.item, Held());
  }
  const auto& before = reporter.GetInventory();
  for (const auto& entry : before.entries) {
    const auto at = held.find(entry.baseId);
    if (at == held.end()) {
      continue;
    }
    at->second.count += entry.count; // as Inventory::GetItemCount sums
    if (!at->second.plain &&
        entry.EqualExceptCount(Inventory::Entry(entry.baseId, 0))) {
      at->second.plain = true;
    }
  }
  size_t stacks = before.entries.size();
  std::vector<Inventory::Entry> recorded;
  for (const auto& landing : landed) {
    const uint32_t base = landing.item;
    const auto rec = browser.LookupById(base).rec;
    const std::string type = rec ? rec->GetType().ToString() : std::string();
    auto& record = held[base];
    skymp::rules::PlayerOwnFacts facts{};
    facts.kind =
      !type.empty() && espm::utils::IsItem(espm::Type(type.c_str()));
    facts.leveled = type == espm::LVLI::kType;
    facts.held_count = record.count;
    facts.count = static_cast<double>(landing.count);
    facts.stacks = stacks;
    facts.new_stack = !record.plain;
    facts.landing_of = list;
    facts.in_reach = std::binary_search(reach.begin(), reach.end(), base);
    const auto verdict = partOne.GetPlayerOverlays().player_own_judge(
      reporter.GetFormId(), msg.cls, msg.fn, base,
      rust::Slice<const skymp::rules::ScriptPropertyRow>(none.data(),
                                                         none.size()),
      facts);
    if (verdict.code == 0) {
      // written below with the call's other accepted landings
      recorded.push_back(Inventory::Entry(base, verdict.count));
      record.count += verdict.count;
      if (!record.plain) {
        record.plain = true; // the add appends the base's plain stack
        ++stacks;
      }
      continue;
    }
    if (verdict.code == 3) {
      // no room left below the record's count bound: nothing moves
      spdlog::debug("[verb:quest-stage] {:x}'s own {}.{} {:x}: its landing "
                    "{:x} folded",
                    reporter.GetFormId(), msg.cls, msg.fn, list, base);
      continue;
    }
    RefuseStateRow(refusals, reporter.GetFormId(), std::string(verdict.name),
                   fmt::format("[verb:quest-stage] {}: {:x}'s own {}.{} {:x} "
                               "(from {}.{}): {}",
                               std::string(verdict.name), reporter.GetFormId(),
                               msg.cls, msg.fn, list, msg.caller, msg.handler,
                               std::string(verdict.why)));
  }
  if (recorded.empty()) {
    return;
  }
  // one record edit, one save request and one inventory update for the
  // call, then OnItemAdded once per landing, as AddItem raises it
  reporter.AddPlainItems(recorded);
  // the line names the first kNamedLandings landings and counts the rest,
  // each landed base's count read again in one pass after the call
  constexpr size_t kNamedLandings = 8;
  std::unordered_map<uint32_t, uint32_t> now;
  for (size_t i = 0; i < recorded.size() && i < kNamedLandings; ++i) {
    now.emplace(recorded[i].baseId, 0);
  }
  for (const auto& entry : reporter.GetInventory().entries) {
    if (const auto at = now.find(entry.baseId); at != now.end()) {
      at->second += entry.count;
    }
  }
  std::string landings;
  std::string heldNow;
  for (size_t i = 0; i < recorded.size() && i < kNamedLandings; ++i) {
    const uint32_t base = recorded[i].baseId;
    landings += fmt::format("{}{:x} x{}", landings.empty() ? "" : ", ", base,
                            recorded[i].count);
    heldNow += fmt::format("{}{} of {:x}", heldNow.empty() ? "" : ", ",
                           now[base], base);
  }
  if (recorded.size() > kNamedLandings) {
    landings +=
      fmt::format(" and {} more base(s)", recorded.size() - kNamedLandings);
  }
  said(fmt::format("its roll landed {}, added to its inventory as its seat "
                   "reported it (R2; each a base the list can roll"
                   "), {} held now",
                   landings, heldNow));
}

// ADR-068 rung 5 (the two transformations; the notes on
// rung 5's quests): a per-player quest's script
// changed its own player through one of the seven rows (Actor.SetRace,
// AddSpell, RemoveSpell, AddShout, RemoveShout, EquipItem and,
// ChangeHeadPart, on 0x14, the owner step's record 4; the head part valid
// for the recorded race by its HDPT's RNAM list, swapped on the look in
// place of the part of its HDPT type). wire-rules player_own judges it over
// the facts gathered here (the form's record type, the bound over the VMAD
// properties of the caller's attachments live for this player, the twin
// rule over their FormLists, the recorded race, the RACE's Playable flag,
// the permit, what the record holds): recorded on the change form (R1) and
// the look sent to every game that sees the player (the twin, the base
// after a cure, the swapped head part), held in the player's race overlay
// instead (never on the change form; its figure's CreateActor and
// UpdateAppearance carry it, the equipment gate counts it), the overlay
// ended at the race's return, folded, or refused by name
// (E_SCRIPTCALL_ARGS, E_SCRIPTCALL_UNNAMED, E_SCRIPTCALL_RACE), one line a
// minute per seat and code. The calling
// class is the seat's own word (`caller`), so an attachment counts only
// while it is live for the reporter: a QUST's
// while the quest scope classes the quest the player's or the world's
// journal records it running or staged (PartOne::QuestAttachmentLive), an
// MGEF's while the player's record or overlay holds a SPEL that carries it;
// the rest is R1 on the seat's word that its script ran.
// The player's inventory joins in the same shape: a script's
// ObjectReference.AddItem or RemoveItem on its own player (a quest's
// reward, A Lovely Letter's 25 gold) is recorded in the player's change form
// as the seat reported it, R2 (recorded as unvalidated), with no
// bound and so no attachment read; the facts are the form's record type (an
// item, or a leveled list refused by name, E_SCRIPTCALL_LEVELED), the count
// the record holds, the call's own count, the stacks the record holds and
// whether an add needs a new one (refused by name once the record holds the
// wire's stacks in one inventory, E_SCRIPTCALL_FULL: a review of the
// second head, FIX FIRST 2) and, for a removal, whether its other container
// is one the player holds open (that container's PutItem moves the item, so
// the row folds). The record's change sends the player its inventory
// (MpObjectReference::SendInventoryUpdate, deferred to the tick), which its
// client's 5 s apply reads from then on. For a list's roll (the leveled
// gap) a leveled AddItem whose report carries `landed` records its roll
// (RecordLandings above); one that carries none is refused by name
// (E_SCRIPTCALL_LEVELED, the seat's scriptLeveledLandings off).
// ADR-063, ADR-086: the reference a script call's cause names (kind 5, an
// interaction's event, or 6, another player's relayed entry or press), the
// object a script on a reference runs on: a wall's trigger, a shrine
MpObjectReference* CauseReference(PartOne& partOne,
                                  const ScriptCallMessage& msg)
{
  if (!msg.cause || (msg.cause->kind != 5 && msg.cause->kind != 6) ||
      msg.cause->form == 0) {
    return nullptr;
  }
  const auto& form = partOne.worldState.LookupFormById(msg.cause->form);
  return form ? form->AsObjectReference() : nullptr;
}

// the forms a script on `ref` names when its record or its base's carries
// the calling script (libespm VMAD): every object property value of the
// scripts on the record and its base, as an attachment's named forms are;
// none when neither carries the caller
std::vector<uint32_t> ReferenceScriptForms(PartOne& partOne,
                                           MpObjectReference& ref,
                                           const std::string& caller)
{
  auto& browser = partOne.GetEspm().GetBrowser();
  auto& cache = partOne.worldState.GetEspmCache();
  bool carries = false;
  std::vector<uint32_t> out;
  for (const uint32_t id : { ref.GetFormId(), ref.GetBaseId() }) {
    const auto lookup = browser.LookupById(id);
    if (!lookup.rec) {
      continue;
    }
    espm::ScriptData data;
    lookup.rec->GetScriptData(&data, cache);
    for (const auto& script : data.scripts) {
      if (script.status == 3) {
        continue;
      }
      carries = carries ||
        Utils::stricmp(script.scriptName.data(), caller.data()) == 0;
      for (const auto& property : script.properties) {
        if (property.type == espm::Property::Type::Object &&
            property.value.formId) {
          out.push_back(lookup.ToGlobalId(property.value.formId));
        }
      }
    }
  }
  return carries ? out : std::vector<uint32_t>();
}

// whether `player` stands within `ref`'s own reach as the data holds it:
// inside its primitive (REFR XPRM, MpObjectReference::IsPointInsidePrimitive),
// else within the activation reach (wire-rules activation_within_reach), in
// the same cell or world
bool WithinReferenceReach(MpActor& player, MpObjectReference& ref,
                          float& distance)
{
  distance = (player.GetPos() - ref.GetPos()).Length();
  if (player.GetCellOrWorld() != ref.GetCellOrWorld()) {
    return false;
  }
  if (ref.HasPrimitive()) {
    return ref.IsPointInsidePrimitive(player.GetPos());
  }
  return skymp::rules::activation_within_reach(distance,
                                               ActivationTargetSize(ref))
    .allowed;
}

// for a call whose cause names no reference (a timer's stack: a wall's
// TeachWord from its update loop): the reference near the reporter that
// carries the calling script, in a cell the reporter's game has loaded, the
// reporter within its reach as the data holds it, the nearest of them, its
// scripts' named forms in `forms`; none when no reference there carries it
MpObjectReference* ReferenceAtReach(PartOne& partOne, MpActor& reporter,
                                    const std::string& caller,
                                    std::vector<uint32_t>& forms)
{
  const uint32_t cellOrWorld =
    reporter.GetCellOrWorld().ToFormId(partOne.worldState.espmFiles);
  const auto loaders = partOne.GetCellLoaders(cellOrWorld);
  if (std::find(loaders.begin(), loaders.end(), reporter.GetFormId()) ==
      loaders.end()) {
    return nullptr;
  }
  const NiPoint3 pos = reporter.GetPos();
  const auto& near = partOne.worldState.GetNeighborsByPosition(
    cellOrWorld, static_cast<int16_t>(pos.x / 4096),
    static_cast<int16_t>(pos.y / 4096));
  MpObjectReference* best = nullptr;
  float bestDistance = 0.f;
  for (MpObjectReference* ref : near) {
    if (!ref || ref->AsActor()) {
      continue;
    }
    float distance = 0.f;
    if (!WithinReferenceReach(reporter, *ref, distance) ||
        (best && distance >= bestDistance)) {
      continue;
    }
    auto named = ReferenceScriptForms(partOne, *ref, caller);
    if (named.empty()) {
      continue;
    }
    best = ref;
    bestDistance = distance;
    forms = std::move(named);
  }
  return best;
}

void RecordPlayerOwn(
  PartOne& partOne, MpActor& reporter, const ScriptCallMessage& msg,
  std::map<std::pair<uint32_t, std::string>,
           std::pair<std::chrono::steady_clock::time_point, uint32_t>>&
    refusals)
{
  const uint32_t form = OwnRowForm(msg);
  // the inventory's two rows, which read no attachment
  const bool addItem = NamesFunc(msg.fn, "AddItem");
  const bool itemRow = addItem || NamesFunc(msg.fn, "RemoveItem");
  if (!partOne.HasEspm()) {
    const char* const code =
      itemRow ? "E_SCRIPTCALL_ARGS" : "E_SCRIPTCALL_UNNAMED";
    return RefuseStateRow(
      refusals, reporter.GetFormId(), code,
      fmt::format("[verb:quest-stage] {}: {:x}'s own {}.{} {:x} (from {}.{}): "
                  "the server holds no game files to read {} from",
                  code, reporter.GetFormId(), msg.cls, msg.fn, form,
                  msg.caller, msg.handler,
                  itemRow ? "the form's record type"
                          : "the calling script's attachments"));
  }
  // the leveled gap: a leveled AddItem that carries its
  // roll's landings records them, each a plain add of its base
  if (addItem && msg.landed) {
    const auto rec = partOne.GetEspm().GetBrowser().LookupById(form).rec;
    return RecordLandings(partOne, reporter, msg, form,
                          rec ? rec->GetType().ToString() : std::string(),
                          refusals);
  }

  // the attachments live for this player, and what they name, each once;
  // none for the inventory's rows, which have no bound
  size_t attached = 0;
  size_t live = 0;
  std::vector<skymp::rules::ScriptPropertyRow> properties;
  if (!itemRow) {
    const auto& attachments = partOne.ScriptAttachmentsOf(msg.caller);
    attached = attachments.size();
    const auto overlayNow = partOne.PlayerOverlayOf(reporter.GetFormId());
    std::optional<std::vector<uint32_t>> held;
    const auto holds = [&](uint32_t spell) {
      if (!held) {
        held = reporter.GetSpellList();
        const auto base = reporter.KnownBaseSpells();
        held->insert(held->end(), base.begin(), base.end());
        if (overlayNow) {
          held->insert(held->end(), overlayNow->spells.begin(),
                       overlayNow->spells.end());
        }
      }
      return std::find(held->begin(), held->end(), spell) != held->end();
    };
    for (const auto& attachment : attachments) {
      const bool counts = attachment.quest
        ? partOne.QuestAttachmentLive(attachment.form)
        : std::any_of(attachment.spells.begin(), attachment.spells.end(),
                      holds);
      if (!counts) {
        continue;
      }
      ++live;
      for (const auto& n : attachment.named) {
        if (std::any_of(properties.begin(), properties.end(),
                        [&](const auto& row) { return row.form == n.form; })) {
          continue;
        }
        skymp::rules::ScriptPropertyRow row;
        row.form = n.form;
        for (uint32_t member : n.members) {
          row.members.push_back(member);
        }
        properties.push_back(std::move(row));
      }
    }
  }
  // a script on a reference (ADR-063, ADR-086): the reference the call's
  // cause names, carrying the calling script, in a cell the player's game
  // has loaded, the player within its reach as the data holds it; its
  // scripts' object values join the attachments' named forms, so the bound
  // takes only a form the reference's scripts name (a wall's words). A call
  // whose cause names no reference takes the reference the reporter stands
  // within the reach of that carries the calling script (ReferenceAtReach),
  // when the live attachments do not name the form already
  if (!itemRow) {
    const bool namedAlready =
      std::any_of(properties.begin(), properties.end(), [&](const auto& row) {
        return row.form == form ||
          std::find(row.members.begin(), row.members.end(), form) !=
          row.members.end();
      });
    MpObjectReference* const caused = CauseReference(partOne, msg);
    if (!caused && !namedAlready) {
      std::vector<uint32_t> forms;
      if (ReferenceAtReach(partOne, reporter, msg.caller, forms)) {
        for (const uint32_t named : forms) {
          if (std::none_of(
                properties.begin(), properties.end(),
                [&](const auto& row) { return row.form == named; })) {
            skymp::rules::ScriptPropertyRow row;
            row.form = named;
            properties.push_back(std::move(row));
          }
        }
      }
    }
    if (MpObjectReference* ref = caused) {
      const auto forms = ReferenceScriptForms(partOne, *ref, msg.caller);
      if (!forms.empty()) {
        const uint32_t cell =
          ref->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles);
        const auto loaders = partOne.GetCellLoaders(cell);
        const bool loaded = std::find(loaders.begin(), loaders.end(),
                                      reporter.GetFormId()) != loaders.end();
        float distance = 0.f;
        if (!loaded || !WithinReferenceReach(reporter, *ref, distance)) {
          return RefuseStateRow(
            refusals, reporter.GetFormId(), "E_SCRIPTCALL_REACH",
            fmt::format(
              "[verb:quest-stage] E_SCRIPTCALL_REACH: {:x}'s own "
              "{}.{} {:x} (from {}.{} on {:x}): {}; refused",
              reporter.GetFormId(), msg.cls, msg.fn, form, msg.caller,
              msg.handler, ref->GetFormId(),
              loaded
                ? fmt::format("{:.0f} units off, past its reach", distance)
                : std::string("its cell is not loaded on the "
                              "player's game")));
        }
        for (const uint32_t named : forms) {
          if (std::none_of(
                properties.begin(), properties.end(),
                [&](const auto& row) { return row.form == named; })) {
            skymp::rules::ScriptPropertyRow row;
            row.form = named;
            properties.push_back(std::move(row));
          }
        }
      }
    }
  }

  skymp::rules::PlayerOwnFacts facts{};
  const auto look = reporter.GetAppearance();
  facts.recorded_race = look ? look->raceId : 0;
  const bool setRace = NamesFunc(msg.fn, "SetRace");
  // the form's record type, the row's own: a non-race written to the look
  // drops the player's whole change form at the next start (WorldState
  // skips a record whose appearance names no RACE)
  const auto typeOf = [&]() -> std::string {
    const auto rec = partOne.GetEspm().GetBrowser().LookupById(form).rec;
    return rec ? rec->GetType().ToString() : std::string();
  };
  const std::string type = form != 0 ? typeOf() : std::string();
  // the seventh row, a head part swapped on the look
  const bool headRow = NamesFunc(msg.fn, "ChangeHeadPart");
  facts.kind = setRace ? type == espm::RACE::kType
    : (NamesFunc(msg.fn, "AddSpell") || NamesFunc(msg.fn, "RemoveSpell"))
    ? type == espm::SPEL::kType
    : (NamesFunc(msg.fn, "AddShout") || NamesFunc(msg.fn, "RemoveShout"))
    ? type == espm::SHOU::kType
    : NamesFunc(msg.fn, "TeachWord") ? type == "WOOP"
    : headRow                        ? type == espm::HDPT::kType
              : (itemRow || NamesFunc(msg.fn, "EquipItem")) && !type.empty() &&
      espm::utils::IsItem(espm::Type(type.c_str()));
  if (itemRow) {
    // a leveled list (its roll is the engine's), what the record
    // holds over all the form's stacks, the call's own count (aiCount) and
    // a removal's other container (akOtherContainer), held open by the
    // player or not
    facts.leveled = type == espm::LVLI::kType;
    facts.held_count =
      form != 0 ? reporter.GetInventory().GetItemCount(form) : 0;
    facts.count = NumberArgAt(msg, 1);
    // the bound on the stacks an add mints (wire-rules
    // player_own::INVENTORY_STACKS, the wire's stacks in one inventory): how
    // many the record holds, and whether a plain add of the form joins none
    // of them (Inventory::AddItems appends an item that matches no stack,
    // its extra data and worn state compared)
    const auto& inventory = reporter.GetInventory();
    facts.stacks = inventory.entries.size();
    const Inventory::Entry plain(form, 0);
    facts.new_stack =
      std::none_of(inventory.entries.begin(), inventory.entries.end(),
                   [&](const Inventory::Entry& entry) {
                     return entry.EqualExceptCount(plain);
                   });
    if (const uint32_t other = addItem ? 0 : ObjectArgAt(msg, 3); other != 0) {
      const auto& otherForm = partOne.worldState.LookupFormByIdNoLoad(other);
      const MpObjectReference* container =
        otherForm ? otherForm->AsObjectReference() : nullptr;
      facts.into_held_open =
        container && container->IsContainerOccupant(&reporter);
    }
  }
  if (headRow && form != 0) {
    facts.race_valid = partOne.HeadPartFitsRace(form, facts.recorded_race);
    facts.held = look &&
      std::find(look->headpartIds.begin(), look->headpartIds.end(), form) !=
        look->headpartIds.end();
  }
  if (setRace && form != 0) {
    const auto race = espm::Convert<espm::RACE>(
      partOne.GetEspm().GetBrowser().LookupById(form).rec);
    facts.playable = race &&
      (race->GetData(partOne.worldState.GetEspmCache()).flags &
       espm::RACE::kPlayable);
    const auto restricted = partOne.worldState.RestrictedRaceIds();
    facts.restricted = std::find(restricted.begin(), restricted.end(), form) !=
      restricted.end();
    const auto permitted =
      partOne.worldState.PermittedRaceIds(reporter.GetProfileId());
    facts.permitted =
      std::find(permitted.begin(), permitted.end(), form) != permitted.end();
  }
  const bool spellRow =
    NamesFunc(msg.fn, "AddSpell") || NamesFunc(msg.fn, "RemoveSpell");
  const bool shoutRow =
    NamesFunc(msg.fn, "AddShout") || NamesFunc(msg.fn, "RemoveShout");
  const bool equipRow = NamesFunc(msg.fn, "EquipItem");
  const bool wordRow = NamesFunc(msg.fn, "TeachWord");
  if (form != 0) {
    if (wordRow) {
      facts.held =
        reporter.HasShoutEntry(MpActor::ShoutEntry::WordKnown, form);
    } else if (spellRow) {
      facts.held = reporter.IsSpellLearned(form);
    } else if (shoutRow) {
      facts.held = reporter.HasShoutEntry(MpActor::ShoutEntry::Shout, form);
    } else if (equipRow) {
      facts.held = reporter.GetInventory().HasItem(form);
    }
  }

  // a word known already without its shout (the console's teachword records
  // the word alone): its shout joins the record and the game is told, as a
  // login sends it
  if (wordRow && facts.held) {
    if (const auto shout = partOne.RecordShoutOfWord(reporter, form)) {
      SendShoutEntry(reporter, MpActor::ShoutEntry::Shout, *shout);
    }
  }
  const auto verdict = partOne.GetPlayerOverlays().player_own_judge(
    reporter.GetFormId(), msg.cls, msg.fn, form,
    rust::Slice<const skymp::rules::ScriptPropertyRow>(properties.data(),
                                                       properties.size()),
    facts);
  const auto said = [&](const std::string& what) {
    spdlog::info("[verb:quest-stage] {:x}'s own {}.{} {:x} (from {}.{}): {}",
                 reporter.GetFormId(), msg.cls, msg.fn, form, msg.caller,
                 msg.handler, what);
  };
  if (itemRow && verdict.code == 0) {
    // R2: the seat's grant added whole, its removal at most what
    // the record holds (the rule clamped it), the plain stack first. Either
    // way the change form's inventory moves and the player's own game hears
    // it (MpObjectReference::SendInventoryUpdate, deferred to the tick);
    // nobody else hears a player's inventory
    if (addItem) {
      reporter.AddItem(form, verdict.count);
    } else {
      reporter.RemoveItems(
        StacksToRemove(reporter.GetInventory(), form, verdict.count), nullptr);
    }
    return said(fmt::format("{} {} its inventory as its seat reported it "
                            "(R2), {} held now",
                            verdict.count,
                            addItem ? "added to" : "removed from",
                            reporter.GetInventory().GetItemCount(form)));
  }
  if (itemRow && verdict.code == 1) {
    // a removal of an item the open overlay holds (the beast form's skin,
    // which its EquipItem put there): taken from the overlay, the record
    // untouched, and every game that sees the player hears its look without
    // it
    if (look) {
      SendAppearanceToOthers(partOne, reporter, *look);
    }
    return said(fmt::format("taken from its race overlay {:x}, {} "
                            "item(s) left in it, its record untouched",
                            verdict.overlay.race,
                            verdict.overlay.items.size()));
  }
  switch (verdict.code) {
    case 0: {
      // the change form's, R1
      std::string what = "recorded on its change form";
      if (setRace) {
        if (!look) {
          return said("no recorded look to wear the race, nothing written");
        }
        Appearance appearance = *look;
        appearance.raceId = form;
        reporter.SetAppearance(&appearance);
        // the held overlay head parts end at the race's
        // change (the cure's SetRace back among them); the new race's are
        // its own game's next report. So every other game hears the record's
        // stored look below, even where the race's fit leaves it unchanged
        const bool overlayEnded =
          partOne.EndOwnOverlayParts(reporter.GetFormId());
        // the look at a race change (read in
        // r-v3-v4-v5-look.md, R-V3): the head parts the new race may not
        // wear leave the look and the stored RaceMenu look
        // (PartOne::RecordRaceLook), the stored look sent first to every
        // game that sees the player, then the look, the head part branch's
        // shape: each figure is built again at the appearance and loads the
        // stored look its game holds then (raceMenuService's
        // LoadCharacterPresetEx, APPLY_ALL), which would put the old race's
        // parts back by type
        // (the dropped parts kept in the stored
        // look's stash, and a stashed part the race may wear given back, the
        // cure's return to the base race)
        const auto recorded = partOne.RecordRaceLook(reporter, form);
        if (recorded.preset && recorded.given == 0) {
          what += fmt::format(", its RaceMenu look's head parts the race may "
                              "not wear dropped and sent to {} game(s)",
                              SendRaceMenuPresetToOthers(partOne, reporter));
        } else if (recorded.preset) {
          what += fmt::format(", its RaceMenu look's head parts fitted to "
                              "the race (any it may not wear dropped, {} "
                              "stashed one(s) it may wear given back) and "
                              "sent to {} game(s)",
                              recorded.given,
                              SendRaceMenuPresetToOthers(partOne, reporter));
        }
        if (overlayEnded) {
          what += "; its held overlay head parts ended";
          if (!recorded.preset && !reporter.GetRaceMenuPreset().empty()) {
            what += fmt::format(", its RaceMenu look sent to {} game(s)",
                                SendRaceMenuPresetToOthers(partOne, reporter));
          }
        }
        // ADR-073 decision 7 (the review's rules-10): what the drop left
        // and why
        if (recorded.presetLeft) {
          what += fmt::format(", its RaceMenu look left as stored ({})",
                              recorded.presetLeft);
        }
        if (recorded.unanswered != 0) {
          what += fmt::format(", {} of its RaceMenu look's head part(s) "
                              "kept with no race list to read",
                              recorded.unanswered);
        }
        if (const auto now = reporter.GetAppearance()) {
          SendAppearanceToOthers(partOne, reporter, *now);
          if (recorded.look) {
            what += fmt::format(", {} head part(s) left on its look",
                                now->headpartIds.size());
          }
        }
        what += fmt::format(", its look's race {:x} sent to every game that "
                            "sees it",
                            form);
      } else if (NamesFunc(msg.fn, "AddSpell")) {
        reporter.AddSpell(form);
      } else if (NamesFunc(msg.fn, "RemoveSpell")) {
        reporter.RemoveSpell(form);
      } else if (shoutRow) {
        FormDesc shout;
        try {
          shout = FormDesc::FromFormId(form, partOne.worldState.espmFiles);
        } catch (const std::exception&) {
          return said("a shout in no loaded plugin, nothing written");
        }
        if (NamesFunc(msg.fn, "AddShout")) {
          reporter.RecordShoutEntry(MpActor::ShoutEntry::Shout, shout);
        } else {
          reporter.ForgetShoutEntry(MpActor::ShoutEntry::Shout, shout);
        }
      } else if (wordRow) {
        // the word its script taught, and the shout it belongs to, told to
        // the player's game as a login sends them
        FormDesc word;
        try {
          word = FormDesc::FromFormId(form, partOne.worldState.espmFiles);
        } catch (const std::exception&) {
          return said("a word in no loaded plugin, nothing written");
        }
        reporter.RecordShoutEntry(MpActor::ShoutEntry::WordKnown, word);
        if (const auto shout = partOne.RecordShoutOfWord(reporter, form)) {
          SendShoutEntry(reporter, MpActor::ShoutEntry::Shout, *shout);
        }
      } else if (equipRow) {
        // no row mints an item: outside an
        // overlay the rule folds an item the record holds and refuses one
        // it lacks, so nothing reaches here to write
        return said("nothing written (EquipItem moves nothing into the "
                    "record)");
      } else if (headRow) {
        // the part of the same HDPT type swapped on the look and on
        // the stored RaceMenu look (PartOne::RecordHeadPart), the stored
        // look sent first to every game that sees the player, then the
        // look: the look's figure is built again at the appearance and
        // takes the stored look its game holds then, whose head parts
        // replace the base's by type
        if (!look) {
          return said("no recorded look to wear the head part, nothing "
                      "written");
        }
        const auto recorded = partOne.RecordHeadPart(reporter, form);
        if (recorded.preset) {
          what += fmt::format(", its RaceMenu look's part of that type "
                              "rewritten and sent to {} game(s)",
                              SendRaceMenuPresetToOthers(partOne, reporter));
        }
        if (!recorded.look) {
          return said(recorded.preset
                        ? what
                        : std::string("the look wears it already, nothing "
                                      "written"));
        }
        if (const auto now = reporter.GetAppearance()) {
          SendAppearanceToOthers(partOne, reporter, *now);
        }
        what += fmt::format(", its look's head part {:x} sent to every game "
                            "that sees it",
                            form);
      }
      if (verdict.ended.open) {
        what += fmt::format("; its race overlay {:x} ended with it",
                            verdict.ended.race);
      }
      return said(what);
    }
    case 1:
    case 2: {
      // the overlay's: every game that sees the player hears its
      // look with the overlay now held, or with none once it ended
      if (look) {
        SendAppearanceToOthers(partOne, reporter, *look);
      }
      const auto& o = verdict.code == 1 ? verdict.overlay : verdict.ended;
      return said(fmt::format(
        "{} race overlay {:x} over {:x}: {} spell(s), {} shout(s), "
        "{} item(s), never on its change form",
        verdict.code == 1 ? "held in its" : "ended its", o.race, o.base,
        o.spells.size(), o.shouts.size(), o.items.size()));
    }
    case 3:
      // a head part the look wears already: the stored RaceMenu look that
      // still names another of its type is brought to it (ADR-026's one
      // authority), and every game that sees the player hears it
      if (headRow && partOne.RecordHeadPart(reporter, form).preset) {
        return said(
          fmt::format("folded on the look; its RaceMenu look's part "
                      "of that type rewritten to it and sent to {} "
                      "game(s)",
                      SendRaceMenuPresetToOthers(partOne, reporter)));
      }
      return spdlog::debug("[verb:quest-stage] {:x}'s own {}.{} {:x}: folded",
                           reporter.GetFormId(), msg.cls, msg.fn, form);
    default: {
      // the inventory's rows read no attachment (no bound), so
      // their line names none
      const std::string reads = itemRow
        ? std::string()
        : fmt::format("; the class has {} attachment(s), {} live for this "
                      "player",
                      attached, live);
      RefuseStateRow(refusals, reporter.GetFormId(), std::string(verdict.name),
                     fmt::format("[verb:quest-stage] {}: {:x}'s own {}.{} "
                                 "{:x} (from {}.{}): {}{}",
                                 std::string(verdict.name),
                                 reporter.GetFormId(), msg.cls, msg.fn, form,
                                 msg.caller, msg.handler,
                                 std::string(verdict.why), reads));
      return;
    }
  }
}

// a SetAnimationVariable call's
// variable kept on its subject; defined with the view's bound below
void KeepScriptVariable(MpObjectReference& subject,
                        const ScriptCallMessage& msg, uint8_t kind,
                        uint32_t seq);

// a look row's call kept as its actor's look (PartOne::
// KeepActorLook); defined beside KeepScriptVariable below
void KeepActorLook(PartOne& partOne, MpActor& reporter,
                   const skymp::rules::ScriptCallVerdict& verdict,
                   const ScriptCallMessage& msg);
}

namespace {
// ADR-073 step 4's S6: whether `id` is a map marker by
// the master files, a reference whose base is the MapMarker STAT
// (kMapMarkerBase): the held reference's base, or for one the server holds
// none of (a STAT's placement the loader never attaches) its REFR's NAME
bool IsMapMarker(WorldState& worldState, uint32_t id,
                 const MpObjectReference* held)
{
  if (held) {
    return held->GetBaseId() == kMapMarkerBase;
  }
  if (!worldState.HasEspm()) {
    return false;
  }
  const auto lookup = worldState.GetEspm().GetBrowser().LookupById(id);
  const auto* refr = espm::Convert<espm::REFR>(lookup.rec);
  if (!refr) {
    return false;
  }
  const auto data = refr->GetData(worldState.GetEspmCache());
  return data.baseId != 0 && lookup.ToGlobalId(data.baseId) == kMapMarkerBase;
}

// a quest marker's cause (wire-rules natives::Cause): the first of its
// calling script's attachments (PartOne::ScriptCausesOf, a QUST's, an INFO's
// or a SCEN's) whose quest is live (PartOne::QuestCauseLive), else the first
// attachment, not live; kind 0 for a class no such record attaches
struct MarkerCause
{
  uint8_t kind = 0;
  uint32_t quest = 0;
  bool live = false;
};

MarkerCause MarkerCauseOf(PartOne& partOne, const std::string& caller)
{
  MarkerCause out;
  for (const auto& cause : partOne.ScriptCausesOf(caller)) {
    if (partOne.QuestCauseLive(cause.quest)) {
      return MarkerCause{ cause.kind, cause.quest, true };
    }
    if (out.kind == 0) {
      out.kind = cause.kind;
      out.quest = cause.quest;
    }
  }
  return out;
}

// ADR-073 step 4's S6: an accepted quest marker, recorded with its
// travel flag for every player its quest is shown to. A world quest's (the
// shared quests' word 0) goes on the world's map-markers record, the
// journal's, which every login serves beside the player's own and a restart
// keeps, and is relayed at once as AddToMap to every other connected player
// (the reporter's own engine ran it); any other quest's (one each seat
// keeps: unlisted, denied, or a player's class) goes on the reporter's own
// change form alone. A marker the record holds already (another seat's run
// of the same fragment, the same call again) changes nothing and is relayed
// to no one. R2: recorded as reported, the marker, the cause and its live
// quest consistency bounds (wire-rules natives' marker_owner), the calling
// script (ScriptCall's caller) and the travel flag the reporter's word
// (the map markers' known limit). A stopgap until step 1's
// quest record holds the quest's own markers
// A write to a form nobody owns (wire-rules world_forms): whether `id` is a
// record of the native's own class by the master files, a FACT for a
// Faction row, an NPC_ for an ActorBase row
bool WorldFormFits(PartOne& partOne, const std::string& cls, uint32_t id)
{
  if (!partOne.HasEspm() || id == 0) {
    return false;
  }
  const char* type = NamesFunc(cls, "Faction") ? "FACT"
    : NamesFunc(cls, "ActorBase")              ? "NPC_"
                                               : nullptr;
  const auto* rec = partOne.GetEspm().GetBrowser().LookupById(id).rec;
  return type && rec && rec->GetType() == type;
}

// The world's kept writes as the rules read them, each form by its id in
// this load order; a write whose plugin this load order lacks keeps its
// place with no form, which matches nothing
std::vector<skymp::rules::WorldFormWrite> WorldFormsOf(PartOne& partOne)
{
  std::vector<skymp::rules::WorldFormWrite> out;
  for (const auto& kept : partOne.GetWorldForms()) {
    out.push_back(WorldFormIds(partOne.worldState, kept)
                    .value_or(skymp::rules::WorldFormWrite{}));
  }
  return out;
}

// A write to a form nobody owns as its call names it: the first object, the
// first number, the first two flags
struct WorldFormCall
{
  uint32_t object = 0;
  int64_t number = 0;
  bool first = false;
  bool second = false;
};

WorldFormCall WorldFormCallOf(const ScriptCallMessage& msg)
{
  WorldFormCall call;
  std::vector<bool> flags;
  bool numbered = false;
  for (const auto& arg : msg.args) {
    if (!arg) {
      continue;
    }
    if (const auto* form = std::get_if<SpSnippetObjectArgument>(&*arg)) {
      if (call.object == 0) {
        call.object = static_cast<uint32_t>(form->formId);
      }
    } else if (const auto* value = std::get_if<double>(&*arg)) {
      if (!numbered) {
        numbered = true;
        call.number = static_cast<int64_t>(*value);
      }
    } else if (const auto* flag = std::get_if<bool>(&*arg)) {
      flags.push_back(*flag);
    }
  }
  call.first = !flags.empty() && flags[0];
  call.second = flags.size() > 1 && flags[1];
  return call;
}

// whether `id` is a FACT by the master files
bool IsFact(PartOne& partOne, uint32_t id)
{
  const auto* rec = id && partOne.HasEspm()
    ? partOne.GetEspm().GetBrowser().LookupById(id).rec
    : nullptr;
  return rec && rec->GetType() == "FACT";
}

// Whether a call of `msg`'s native on `form` names one of the players'
// factions, those the player's base lists (wire-rules player_relations): a
// faction's relation is then the player's own
bool NamesPlayers(PartOne& partOne, const ScriptCallMessage& msg,
                  uint32_t form)
{
  const auto players = PlayersFactions(partOne.worldState);
  return skymp::rules::player_relation_names(
    msg.cls, msg.fn, form, WorldFormCallOf(msg).object,
    rust::Slice<const uint32_t>(players.data(), players.size()));
}

// A faction's relation to the players' faction is each player's own
// (wire-rules player_relations): a write naming it, made by `player`'s own
// game or forwarded from a script another game ran for it (`how` says
// which), kept on `player`'s record with the shared clock's day, at the
// record's end with the writes it replaces dropped (while a term stands, a
// write after its arrest keeps those made at or before it). Never the
// world's, and run on no other game. True when the write stands on the
// record (recorded, or the record ends with it already); a refusal is said
// once a minute per player and code. R2: recorded as the game made it
bool KeepPlayerRelation(
  PartOne& partOne, MpActor& player, const ScriptCallMessage& msg,
  uint32_t form, const std::string& how,
  std::map<std::pair<uint32_t, std::string>,
           std::pair<std::chrono::steady_clock::time_point, uint32_t>>&
    refusals)
{
  const auto call = WorldFormCallOf(msg);
  const double day = partOne.worldState.gameTime
    ? static_cast<double>(partOne.worldState.gameTime().daysPassed)
    : 0.0;
  const auto record = player.GetCrimeRecord();
  const bool arrested = record.jail.has_value();
  const double arrestedAt =
    arrested ? record.jail->releaseAt - record.jail->days : 0.0;
  const auto relations = player.GetPlayerRelations();
  std::vector<skymp::rules::PlayerRelationEntry> kept;
  for (const auto& relation : relations) {
    kept.push_back({ WorldFormIds(partOne.worldState, relation.write)
                       .value_or(skymp::rules::WorldFormWrite{}),
                     relation.day });
  }
  const auto rule = skymp::rules::player_relation_judge(
    msg.cls, msg.fn, form, call.object, call.number, call.first, call.second,
    WorldFormFits(partOne, msg.cls, form), IsFact(partOne, call.object),
    rust::Slice<const skymp::rules::PlayerRelationEntry>(kept.data(),
                                                         kept.size()),
    day, arrested, arrestedAt);
  if (rule.code == 3) {
    return false;
  }
  if (rule.code == 2) {
    RefuseStateRow(
      refusals, player.GetFormId(), std::string(rule.name),
      fmt::format("[verb:scripts] {}: {:x}'s {}.{} on {:x} {} (from {}.{}): "
                  "{}",
                  std::string(rule.name), player.GetFormId(), msg.cls, msg.fn,
                  form, how, msg.caller, msg.handler, std::string(rule.why)));
    return false;
  }
  if (rule.code == 1) {
    spdlog::debug("[verb:scripts] {:x}'s {}.{} on {:x} {} (from {}.{}): its "
                  "own record ends with it already",
                  player.GetFormId(), msg.cls, msg.fn, form, how, msg.caller,
                  msg.handler);
    return true;
  }
  const auto write = WorldFormDescs(partOne.worldState, rule.write);
  if (!write) {
    spdlog::warn("[verb:scripts] {:x}'s {}.{} on {:x} {} (from {}.{}): no "
                 "form of the load order; not recorded",
                 player.GetFormId(), msg.cls, msg.fn, form, how, msg.caller,
                 msg.handler);
    return false;
  }
  const std::set<uint32_t> drops(rule.drops.begin(), rule.drops.end());
  std::vector<MpChangeFormREFR::PlayerRelation> next;
  for (size_t i = 0; i < relations.size(); ++i) {
    if (drops.count(static_cast<uint32_t>(i)) == 0) {
      next.push_back(relations[i]);
    }
  }
  next.push_back({ *write, day });
  const size_t held = next.size();
  player.SetPlayerRelations(std::move(next));
  spdlog::info("[verb:scripts] {:x}'s {}.{} on {:x} {} (from {}.{}) at day "
               "{:.3f}: a relation to the players' faction, kept on its own "
               "record ({} kept write(s) replaced, {} held{}), never the "
               "world's",
               player.GetFormId(), msg.cls, msg.fn, form, how, msg.caller,
               msg.handler, day, drops.size(), held,
               arrested
                 ? fmt::format(", its term's arrest at day {:.3f}", arrestedAt)
                 : std::string());
  return true;
}

// A script's write to a form nobody owns (wire-rules natives' record kind
// 7: Faction.SetAlly, SetEnemy and SetReaction, ActorBase.SetEssential):
// judged against the world's kept writes (wire-rules world_forms), kept on
// the world's journal at the record's end with the writes it replaces
// dropped, and relayed to every other connected player as the same native.
// A write the record ends with already changes nothing and goes to nobody.
// R2: recorded as the reporter's game made it
void RecordWorldForm(
  PartOne& partOne, MpActor& reporter, const ScriptCallMessage& msg,
  const skymp::rules::ScriptCallVerdict& verdict,
  std::map<std::pair<uint32_t, std::string>,
           std::pair<std::chrono::steady_clock::time_point, uint32_t>>&
    refusals)
{
  // a faction's relation to the players' faction is the reporter's own
  // (wire-rules player_relations): its record's, run on no other game
  if (NamesPlayers(partOne, msg, verdict.subject)) {
    KeepPlayerRelation(partOne, reporter, msg, verdict.subject,
                       "by its own game", refusals);
    return;
  }
  const auto call = WorldFormCallOf(msg);
  const auto kept = WorldFormsOf(partOne);
  const auto rule = skymp::rules::world_form_judge(
    msg.cls, msg.fn, verdict.subject, call.object, call.number, call.first,
    call.second, WorldFormFits(partOne, msg.cls, verdict.subject),
    IsFact(partOne, call.object),
    rust::Slice<const skymp::rules::WorldFormWrite>(kept.data(), kept.size()));
  if (rule.code == 3) {
    return;
  }
  if (rule.code == 2) {
    return RefuseStateRow(
      refusals, reporter.GetFormId(), std::string(rule.name),
      fmt::format("[verb:scripts] {}: {:x}'s {}.{} on {:x} (from {}.{}): {}",
                  std::string(rule.name), reporter.GetFormId(), msg.cls,
                  msg.fn, verdict.subject, msg.caller, msg.handler,
                  std::string(rule.why)));
  }
  if (rule.code == 1) {
    return spdlog::debug("[verb:scripts] {:x} reports {}.{} on {:x} (from "
                         "{}.{}): the world's record ends with it already",
                         reporter.GetFormId(), msg.cls, msg.fn,
                         verdict.subject, msg.caller, msg.handler);
  }
  const auto& files = partOne.worldState.espmFiles;
  MpChangeFormREFR::WorldFormWrite write;
  try {
    write.form = FormDesc::FromFormId(rule.write.form, files);
    if (rule.write.call != 4) {
      write.other = FormDesc::FromFormId(rule.write.other, files);
    }
  } catch (const std::exception& e) {
    return spdlog::warn("[verb:scripts] {:x}'s {}.{} on {:x} (from {}.{}): "
                        "no form of the load order ({}); not recorded",
                        reporter.GetFormId(), msg.cls, msg.fn, verdict.subject,
                        msg.caller, msg.handler, e.what());
  }
  write.call = rule.write.call;
  write.first = rule.write.first;
  write.second = rule.write.second;
  write.value = rule.write.value;
  auto writes = partOne.GetWorldForms();
  const std::set<uint32_t> drops(rule.drops.begin(), rule.drops.end());
  std::vector<MpChangeFormREFR::WorldFormWrite> next;
  for (size_t i = 0; i < writes.size(); ++i) {
    if (drops.count(static_cast<uint32_t>(i)) == 0) {
      next.push_back(std::move(writes[i]));
    }
  }
  next.push_back(std::move(write));
  const size_t held = next.size();
  partOne.SetWorldForms(std::move(next));
  // the snippet reads its arguments where they stand, so they are kept for
  // as long as it is served
  const auto relayArgs = WorldFormArgs(rule.write);
  SpSnippet relay(msg.cls.c_str(), msg.fn.c_str(), relayArgs, verdict.subject);
  // a write that replaces a kept one is run on its reporter's game too: the
  // replaced write's relay may have reached that game after its script made
  // this one, and this is delivered behind that relay
  const bool replaced = !drops.empty();
  size_t relayed = 0;
  for (size_t i = 0, n = partOne.serverState.maxConnectedId; i <= n; ++i) {
    MpActor* player =
      partOne.serverState.ActorByUser(static_cast<Networking::UserId>(i));
    if (!player || (player == &reporter && !replaced)) {
      continue;
    }
    relay.Serve(player);
    if (player != &reporter) {
      ++relayed;
    }
  }
  spdlog::info("[verb:scripts] {:x} reports {}.{} on {:x} (from {}.{}): a "
               "write to a form nobody owns, recorded as the world's ({} "
               "kept write(s) replaced, {} held) and relayed to {} other "
               "player(s){}",
               reporter.GetFormId(), msg.cls, msg.fn, verdict.subject,
               msg.caller, msg.handler, drops.size(), held, relayed,
               replaced ? " and to its reporter again" : "");
}

void RecordQuestMarker(PartOne& partOne, MpActor& reporter,
                       const ScriptCallMessage& msg,
                       const skymp::rules::ScriptCallVerdict& verdict,
                       const MarkerCause& cause)
{
  bool canTravel = false;
  if (!msg.args.empty() && msg.args.front()) {
    if (auto flag = std::get_if<bool>(&*msg.args.front())) {
      canTravel = *flag;
    }
  }
  const auto& files = partOne.worldState.espmFiles;
  FormDesc refr;
  FormDesc quest;
  try {
    refr = FormDesc::FromFormId(verdict.subject, files);
    quest = FormDesc::FromFormId(cause.quest, files);
  } catch (const std::exception& e) {
    return spdlog::warn("[verb:map-markers] {:x}'s {}.{} on {:x} (from "
                        "{}.{}): no form of the load order ({}); not recorded",
                        reporter.GetFormId(), msg.cls, msg.fn, verdict.subject,
                        msg.caller, msg.handler, e.what());
  }
  if (partOne.CheckSharedQuest(quest) != 0) {
    const bool changed = reporter.RecordMapMarker(refr, canTravel);
    return spdlog::info("[verb:map-markers] {:x} reports {}.{} on {:x}{} "
                        "(from {}.{}): quest {:x} is each seat's own, {} on "
                        "its own map",
                        reporter.GetFormId(), msg.cls, msg.fn, verdict.subject,
                        canTravel ? ", fast travel" : "", msg.caller,
                        msg.handler, cause.quest,
                        changed ? "recorded" : "already recorded");
  }
  if (!partOne.RecordWorldMapMarker(refr, canTravel)) {
    return spdlog::info("[verb:map-markers] {:x} reports {}.{} on {:x}{} "
                        "(from {}.{}): quest {:x} is the world's, already "
                        "recorded, relayed to no one",
                        reporter.GetFormId(), msg.cls, msg.fn, verdict.subject,
                        canTravel ? ", fast travel" : "", msg.caller,
                        msg.handler, cause.quest);
  }
  // the record's travel flag after the call, the wider of the two
  bool travel = canTravel;
  for (const auto& marker : partOne.GetWorldMapMarkers()) {
    if (marker.refr == refr) {
      travel = marker.canTravel;
    }
  }
  std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    args{ travel };
  SpSnippet relay("ObjectReference", "AddToMap", args, verdict.subject);
  size_t relayed = 0;
  for (size_t i = 0, n = partOne.serverState.maxConnectedId; i <= n; ++i) {
    MpActor* player =
      partOne.serverState.ActorByUser(static_cast<Networking::UserId>(i));
    if (!player || player == &reporter) {
      continue;
    }
    relay.Serve(player);
    ++relayed;
  }
  spdlog::info("[verb:map-markers] {:x} reports {}.{} on {:x}{} (from "
               "{}.{}): quest {:x} is the world's, recorded for every player "
               "and relayed to {} other player(s)",
               reporter.GetFormId(), msg.cls, msg.fn, verdict.subject,
               travel ? ", fast travel" : "", msg.caller, msg.handler,
               cause.quest, relayed);
}
}

// A game-file placement the loader never attaches (a STAT or another base
// the loader skips; since physics rung 4 the hall door's FX of rung 2's
// merged-head review is a held reference) is judged by its record
// instead: its record's cell, its listeners the games that report that cell
// loaded, and nothing kept, since no reference of the server's carries it.
// An accepted action goes at once (SpSnippet::Relay, never the deferred queue)
// to the subject's listeners but the reporter as the row's relay native
// (PlayAnimationAndWait as PlayAnimation), with the subject's sequence; the
// PlayAnimation pair's event stays the reference's lastAnimation until rung 7,
// a SetAnimationVariable call's variable is kept on the reference with the
// call's sequence, and a call relayed
// as a graph event writes ObjectAnimation's "animates" line byte for byte
// before the call's own line. A trap family
// trigger's own call in a firing is its firing seat's look (ADR-068 option
// A, wire-rules natives' look channel): the cell's host at the
// epoch, or a game with the cell loaded one of whose actors stands by the
// trigger (the firing's own rule over the subject's gathered facts), relayed
// to the subject's other listeners and kept nowhere, with its own line.
// ADR-073 decision 13, the spell channel's first slice (wire-rules
// created, Raise Wall): a script on the reporter's game placed a
// reference with PlaceAtMe on its own player, or on a reference it created
// before, and moves, turns, shows, hides or deletes it with the engine's own
// natives. The reporter names each created reference by its own local id;
// the server maps it to its copy, which every other seat draws as the
// reporter's placement (placedBy), and relays each call as the same native
// to the copy's listeners with the copy's sequence, so each receiver's
// engine runs the script's own motion (the wall's 512 units a second). R2:
// the creator's engine's word, its numbers bounded by the world alone.
void ActionListener::OnCreatedCall(MpActor& reporter,
                                   const ScriptCallMessage& msg)
{
  auto& created = partOne.GetCreatedRefs();
  const uint32_t creator = reporter.GetFormId();
  const auto refused = [&](const skymp::rules::CreatedVerdict& verdict) {
    const auto now = std::chrono::steady_clock::now();
    auto& [since, count] =
      createdRefusals[{ creator, std::string(verdict.name) }];
    ++count;
    if (since.time_since_epoch().count() != 0 &&
        now - since < std::chrono::minutes(1)) {
      return;
    }
    spdlog::info("[verb:spell-placed] {}: {:x} reports {}.{} on {:x} (from "
                 "{}.{}): {}; refused, {} since the last line",
                 std::string(verdict.name), creator, msg.cls, msg.fn,
                 msg.selfId, msg.caller, msg.handler, std::string(verdict.why),
                 count);
    since = now;
    count = 0;
  };

  // the arguments as every receiver names them: a created reference's local
  // id mapped to its copy, the reporter's own player to its actor; and the
  // numbers for the rule's bounds (NaN for any other argument)
  auto args = msg.args;
  const uint32_t marks = msg.localArgs.value_or(0);
  uint32_t arg0Local = 0;
  std::vector<double> nums;
  nums.reserve(args.size());
  for (size_t i = 0; i < args.size(); ++i) {
    nums.push_back(std::numeric_limits<double>::quiet_NaN());
    if (!args[i]) {
      continue;
    }
    if (auto number = std::get_if<double>(&*args[i])) {
      nums.back() = *number;
      continue;
    }
    auto object = std::get_if<SpSnippetObjectArgument>(&*args[i]);
    if (!object) {
      continue;
    }
    if (i < 16 && (marks & (1u << i))) {
      const auto local = static_cast<uint32_t>(object->formId);
      const auto mapped = created.created_local(creator, local);
      if (!mapped.accepted) {
        refused(mapped);
        return;
      }
      if (i == 0) {
        arg0Local = local;
      }
      object->formId = mapped.copy;
    } else if (object->formId == 0x14) {
      object->formId = creator;
    }
  }
  const auto copyRef = [&](uint32_t id) -> MpObjectReference* {
    const auto& form = partOne.worldState.LookupFormByIdNoLoad(id);
    return form ? form->AsObjectReference() : nullptr;
  };
  const auto relayTo = [&](MpObjectReference& subject, uint32_t relaySelf,
                           uint32_t seq) {
    SpSnippet relay(msg.cls.c_str(), msg.fn.c_str(), args, relaySelf);
    size_t relayed = 0;
    for (MpActor* listener : subject.GetActorListeners()) {
      if (!listener || listener == &reporter ||
          partOne.serverState.UserByActor(listener) ==
            Networking::InvalidUserId) {
        continue;
      }
      // the Moorside Inn at 01:36:15Z: a
      // one-shot (seq 0; a copy's calls number from 1, wire-rules created.rs
      // `call`) goes with no sequence, as the server's own word, which every
      // client takes as it comes (spSnippetService takeSeq). Sent as seq 0,
      // it was one of the copy's numbered calls to the client, so the caster's
      // Fabricate Wall explosion, relayed between its anchor's MoveTo seq 1
      // and seq 2, was dropped on the other player's
      // seat as stale ("script call
      // 0xff000003 ObjectReference.PlaceAtMe seq 0 dropped: at or below 1")
      // and her screen never placed it
      if (seq == 0) {
        relay.Serve(listener);
      } else {
        relay.Relay(listener, seq, 0);
      }
      ++relayed;
    }
    return relayed;
  };

  // a creation: a copy for a base the rule copies, or the call relayed as a
  // one-shot each receiver's engine places itself (an explosion)
  if (msg.placed) {
    uint32_t baseId = 0;
    if (!msg.args.empty() && msg.args.front()) {
      if (auto base =
            std::get_if<SpSnippetObjectArgument>(&*msg.args.front())) {
        baseId = static_cast<uint32_t>(base->formId);
      }
    }
    std::string recordType;
    if (partOne.HasEspm() && baseId) {
      if (const auto rec =
            partOne.GetEspm().GetBrowser().LookupById(baseId).rec) {
        recordType = rec->GetType().ToString();
      }
    }
    const auto verdict = created.created_create(
      creator, msg.selfId, recordType, *msg.placed, MonotonicMs());
    if (!verdict.accepted) {
      refused(verdict);
      return;
    }
    MpObjectReference* self =
      msg.selfId == 0x14 ? &reporter : copyRef(verdict.copy);
    if (verdict.creation == 2) {
      const size_t relayed = self
        ? relayTo(*self, self == &reporter ? creator : verdict.copy, 0)
        : 0;
      spdlog::info("[verb:spell-placed] {:x}'s script placed {:x} ({}) on "
                   "{:x} (from {}.{}): a one-shot, relayed to {} game(s), "
                   "each engine placing its own",
                   creator, baseId, recordType, msg.selfId, msg.caller,
                   msg.handler, relayed);
      return;
    }
    if (!self) {
      spdlog::warn("[verb:spell-placed] {:x}'s script placed {:x} on {:x}: "
                   "the self's copy is gone; no copy",
                   creator, baseId, msg.selfId);
      return;
    }
    // PlaceAtMe(akFormToPlace, aiCount, abForcePersist, abInitiallyDisabled)
    bool disabled = false;
    if (msg.args.size() > 3 && msg.args[3]) {
      if (auto flag = std::get_if<bool>(&*msg.args[3])) {
        disabled = *flag;
      }
    }
    const uint32_t copy = partOne.PlaceCreatedCopy(
      reporter, baseId, recordType, self->GetPos(), self->GetAngle(),
      self->GetCellOrWorld(), disabled);
    if (!copy || !created.created_bind(creator, *msg.placed, copy)) {
      spdlog::warn("[verb:spell-placed] {:x}'s script placed {:x} on {:x}: "
                   "its {:x} not bound (copy {:x})",
                   creator, baseId, msg.selfId, *msg.placed, copy);
      if (copy) {
        partOne.DeleteCreatedCopy(copy, "its creator's id was bound already");
      }
      return;
    }
    spdlog::info("[verb:spell-placed] {:x}'s script placed {:x} ({}) on {:x} "
                 "(from {}.{}): its {:x} is the server's {:x}{}",
                 creator, baseId, recordType, msg.selfId, msg.caller,
                 msg.handler, *msg.placed, copy,
                 disabled ? ", off every screen until its first Enable" : "");
    return;
  }

  // a call on a created reference: its self (a method native's), or its
  // first argument (EffectShader.Play's object, the shader its self)
  const bool selfLocal = msg.selfId >= 0xff000000;
  const uint32_t local = selfLocal ? msg.selfId : arg0Local;
  if (local == 0) {
    return;
  }
  const auto verdict = created.created_call(
    creator, local, msg.fn,
    rust::Slice<const double>(nums.data(), nums.size()), MonotonicMs());
  if (!verdict.accepted) {
    refused(verdict);
    return;
  }
  MpObjectReference* copy = copyRef(verdict.copy);
  if (!copy) {
    created.created_forget_copy(verdict.copy);
    return;
  }
  const uint32_t relaySelf = selfLocal ? verdict.copy : msg.selfId;
  // the copy's record, as the creator's engine set it (R2), so a seat whose
  // subscription begins later draws it where it stands
  NiPoint3 pos = copy->GetPos();
  NiPoint3 rot = copy->GetAngle();
  switch (verdict.keep) {
    case 1: { // MoveTo(akTarget, afXOffset, afYOffset, afZOffset,
              // abMatchRotation): the target's pose plus the offset
      MpObjectReference* target = nullptr;
      if (!args.empty() && args.front()) {
        if (auto object =
              std::get_if<SpSnippetObjectArgument>(&*args.front())) {
          target = copyRef(static_cast<uint32_t>(object->formId));
        }
      }
      if (target) {
        pos = target->GetPos() + NiPoint3(verdict.x, verdict.y, verdict.z);
        bool match = true;
        if (args.size() > 4 && args[4]) {
          if (auto flag = std::get_if<bool>(&*args[4])) {
            match = *flag;
          }
        }
        if (match) {
          rot = target->GetAngle();
        }
        copy->SetPosAndAngleSilent(pos, rot);
      }
      break;
    }
    case 2:
      copy->SetPosAndAngleSilent({ verdict.x, verdict.y, verdict.z }, rot);
      break;
    case 3:
      copy->SetPosAndAngleSilent(pos, { verdict.ax, verdict.ay, verdict.az });
      break;
    case 4:
      copy->SetPosAndAngleSilent({ verdict.x, verdict.y, verdict.z },
                                 { verdict.ax, verdict.ay, verdict.az });
      break;
    case 5:
      copy->SetCreatedRefState(false, verdict.seq);
      break;
    case 6:
      copy->SetCreatedRefState(true, verdict.seq);
      break;
    case 7:
      // the server's delete is the word (every subscriber's DestroyActor);
      // the native is never relayed
      partOne.DeleteCreatedCopy(verdict.copy,
                                "its creator's script deleted it");
      return;
    default:
      break;
  }
  const size_t relayed = relayTo(*copy, relaySelf, verdict.seq);
  spdlog::info("[verb:spell-placed] {:x} reports {}.{} on its created {:x}, "
               "the server's {:x} (from {}.{}): seq {}, relayed to {} game(s)",
               creator, msg.cls, msg.fn, local, verdict.copy, msg.caller,
               msg.handler, verdict.seq, relayed);
}

namespace {
// a digest of a script call's argument values (FNV-1a over each one's kind
// and value), which the rule folds one cause's call by: the same native on
// the same subject with other values is another call
uint64_t ArgsDigest(
  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>& args)
{
  uint64_t h = 1469598103934665603ull;
  const auto mix = [&h](const void* data, size_t n) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < n; ++i) {
      h ^= bytes[i];
      h *= 1099511628211ull;
    }
  };
  for (const auto& arg : args) {
    const unsigned char kind =
      arg ? static_cast<unsigned char>(arg->index() + 1) : 0;
    mix(&kind, 1);
    if (!arg) {
      continue;
    }
    if (const bool* b = std::get_if<bool>(&*arg)) {
      const unsigned char v = *b ? 1 : 0;
      mix(&v, 1);
    } else if (const double* d = std::get_if<double>(&*arg)) {
      mix(d, sizeof(*d));
    } else if (const std::string* s = std::get_if<std::string>(&*arg)) {
      mix(s->data(), s->size());
    } else if (const auto* o = std::get_if<SpSnippetObjectArgument>(&*arg)) {
      mix(&o->formId, sizeof(o->formId));
    }
  }
  return h;
}
}

namespace {
// An act on the acting player's inventory: ObjectReference.AddItem or
// RemoveItem that a script another game runs for that player called on the
// player. The server's own native runs it on that player's actor, as the
// console's additem and removeitem do (ConsoleCommands.cpp): the item lands
// in, or leaves, that player's record here, a leveled list is rolled here,
// once (LeveledListUtils, in PapyrusObjectReference::AddItem), and the
// player's game hears its inventory by the record's own word
// (MpObjectReference::SendInventoryUpdate), with the item's notice unless
// the call is silent. So no game is handed the native to run (ADR-063: one
// owner per inventory; ADR-091). The count is the calling script's, held to
// an Int; a form that is no item is the native's own refusal, logged. False
// for any other native, which the caller serves
bool RunInventoryAct(PartOne& partOne, MpActor& player,
                     const ScriptCallMessage& msg)
{
  const bool add = NamesFunc(msg.fn, "AddItem");
  if (!NamesFunc(msg.cls, "ObjectReference") ||
      (!add && !NamesFunc(msg.fn, "RemoveItem")) || !partOne.HasEspm()) {
    return false;
  }
  const uint32_t item = OwnRowForm(msg);
  const double reported =
    std::clamp(NumberArgAt(msg, 1),
               static_cast<double>(std::numeric_limits<int32_t>::min()),
               static_cast<double>(std::numeric_limits<int32_t>::max()));
  const bool* silentArg = msg.args.size() > 2 && msg.args[2]
    ? std::get_if<bool>(&*msg.args[2])
    : nullptr;
  std::vector<VarValue> arguments;
  arguments.push_back(VarValue(std::make_shared<EspmGameObject>(
    partOne.GetEspm().GetBrowser().LookupById(item))));
  arguments.push_back(VarValue(static_cast<int32_t>(reported)));
  arguments.push_back(VarValue(silentArg && *silentArg));
  if (!add) {
    // akOtherContainer: a reference the server holds, or None
    const auto& other =
      partOne.worldState.LookupFormByIdNoLoad(ObjectArgAt(msg, 3));
    arguments.push_back(other ? other->ToVarValue() : VarValue::None());
  }
  PapyrusObjectReference papyrusObjectReference;
  try {
    if (add) {
      (void)papyrusObjectReference.AddItem(player.ToVarValue(), arguments);
    } else {
      (void)papyrusObjectReference.RemoveItem(player.ToVarValue(), arguments);
    }
  } catch (std::exception& e) {
    spdlog::info("[verb:scripts] {}.{} {:x} on {:x}'s record: {}", msg.cls,
                 msg.fn, item, player.GetFormId(), e.what());
  }
  return true;
}
}

// a forwarded player's own row: the acting player's, when the reporter hosts
// the cell of the reference the call's cause names (the host's script ran
// the act for that player); the bound and the record are RecordPlayerOwn's
// with the acting player as the player
void RecordForwardedOwn(
  PartOne& partOne, MpActor& reporter, const ScriptCallMessage& msg,
  std::map<std::pair<uint32_t, std::string>,
           std::pair<std::chrono::steady_clock::time_point, uint32_t>>&
    refusals)
{
  const auto& actingForm = msg.acting
    ? partOne.worldState.LookupFormByIdNoLoad(*msg.acting)
    : std::shared_ptr<MpForm>();
  MpActor* acting = actingForm ? actingForm->AsActor() : nullptr;
  MpObjectReference* ref = CauseReference(partOne, msg);
  if (!acting || !ref) {
    spdlog::info("[verb:quest-stage] {:x} forwards {}.{} (from {}.{}): no "
                 "acting player or no reference its cause names; nothing "
                 "recorded",
                 reporter.GetFormId(), msg.cls, msg.fn, msg.caller,
                 msg.handler);
    return;
  }
  const uint32_t cell =
    ref->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles);
  const auto host = partOne.GetCellHost(cell);
  if (!host.hosted || host.player != reporter.GetFormId()) {
    return RefuseStateRow(
      refusals, reporter.GetFormId(), "E_SCRIPTCALL_OWNER",
      fmt::format("[verb:quest-stage] E_SCRIPTCALL_OWNER: {:x} forwards "
                  "{}.{} for {:x} (from {}.{} on {:x}): it does not host "
                  "cell {:x}; nothing recorded",
                  reporter.GetFormId(), msg.cls, msg.fn, acting->GetFormId(),
                  msg.caller, msg.handler, ref->GetFormId(), cell));
  }
  RecordPlayerOwn(partOne, *acting, msg, refusals);
}

void ActionListener::OnScriptCall(const RawMessageData& rawMsgData,
                                  const ScriptCallMessage& msg)
{
  MpActor* reporter = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!reporter) {
    return;
  }
  // ADR-073 decision 13, the spell channel: a creation, or a call whose
  // subject is a reference the reporter's game created through it (its self
  // a local id the channel bound for this reporter, or a first argument the
  // reporter marked), is the channel's alone. Any other self of 0xff000000
  // and up (another player's actor, a server form) is the table's to judge,
  // as before the channel (E_SCRIPTCALL_ARGS at the shape)
  const bool selfCreated = msg.selfId >= 0xff000000 &&
    partOne.GetCreatedRefs()
      .created_local(reporter->GetFormId(), msg.selfId)
      .accepted;
  if (msg.placed || selfCreated || (msg.localArgs.value_or(0) & 1u)) {
    return OnCreatedCall(*reporter, msg);
  }
  std::vector<skymp::rules::ScriptArg> args;
  args.reserve(msg.args.size());
  for (const auto& arg : msg.args) {
    args.push_back(ScriptArgOf(arg));
  }
  const rust::Slice<const skymp::rules::ScriptArg> argSlice(args.data(),
                                                            args.size());
  const auto at =
    skymp::rules::script_call_subject(msg.cls, msg.fn, msg.selfId, argSlice);

  // a refusal's line, either step's: one a minute per reporter and code, the
  // rest counted (OnChangeForm's shape): a script repeats its call at every
  // turn
  const auto refused = [&](const skymp::rules::ScriptCallVerdict& verdict,
                           const char* outcome = "refused") {
    const auto now = std::chrono::steady_clock::now();
    auto& [since, count] = scriptCallRefusals[{
      reporter->GetFormId(), static_cast<uint8_t>(verdict.code) }];
    ++count;
    if (since.time_since_epoch().count() != 0 &&
        now - since < std::chrono::minutes(1)) {
      return;
    }
    spdlog::info("[verb:scripts] {}: {:x} reports {}.{} on {:x} (epoch {}, "
                 "from {}.{}): {}; {}, {} since the last line",
                 std::string(verdict.name), reporter->GetFormId(), msg.cls,
                 msg.fn, msg.selfId, msg.epoch, msg.caller, msg.handler,
                 std::string(verdict.why), outcome, count);
    since = now;
    count = 0;
  };

  // the shape step, before anything of the subject is read: a spent budget,
  // a row or arguments the table refuses, a subject the reporter may not
  // name; a refusal here costs no lookup
  auto& scriptCalls = partOne.GetScriptCalls();
  // the forward: a state call the reporter's engine skipped on
  // a subject it does not own, for that subject's owner to run
  const bool forward = msg.forward.value_or(false);
  // the one script channel: a player's game's answer to a question about its
  // own player, for the seats that asked
  const bool answering = msg.answer.has_value();
  // a shown frame: the graph state the reporter's own copy held after a
  // relayed animation, for the object's owner
  const bool showing = msg.graph.has_value();
  // ADR-063: a call a scene's own fragment made of a row that renders on its
  // game's own player's screen alone, naming its place, for every other game
  // there (wire-rules natives' place)
  const bool placing = msg.cell.has_value();
  const auto shape = answering
    ? scriptCalls.shape_answer(at.row, argSlice, reporter->GetFormId(),
                               msg.selfId, MonotonicMs())
    : showing
    ? scriptCalls.shape_shown(at.row, argSlice, reporter->GetFormId(),
                              msg.selfId, MonotonicMs())
    : placing
    ? scriptCalls.shape_place(at.row, argSlice, reporter->GetFormId(),
                              msg.selfId, MonotonicMs())
    : forward
    ? scriptCalls.shape_forward(at.row, argSlice, reporter->GetFormId(),
                                msg.selfId, MonotonicMs())
    : scriptCalls.shape(at.row, argSlice, reporter->GetFormId(), msg.selfId,
                        MonotonicMs());
  if (shape.code != skymp::rules::ScriptCallCode::Accepted) {
    refused(shape);
    return;
  }

  // ADR-095 decision 1: a reset of a reference the server holds nothing of
  // returns nothing, and its form is never loaded for it (a reset pass
  // reaches every item of its cell)
  if (at.record == 9 && shape.subject != 0x14 &&
      !partOne.worldState.HoldsRecord(shape.subject)) {
    spdlog::debug("[verb:cell-reset] {:x} reports {}.{} on {:x} (from {}.{}): "
                  "the server holds nothing of it; not recorded",
                  reporter->GetFormId(), msg.cls, msg.fn, shape.subject,
                  msg.caller, msg.handler);
    return;
  }

  // ADR-068 rung 5: inside an acting scope a seat's call names the
  // acting player's figure where its script named the player, by the
  // player's actor id; such an argument is taken only when it names a
  // connected player's actor (wire-rules natives::figures), never any other
  // server form. The list is gathered only for a call that names one
  const bool namesServerForm =
    std::any_of(args.begin(), args.end(), [](const auto& arg) {
      return arg.kind == 4 && arg.form_id >= 0xff000000;
    });
  if (namesServerForm) {
    std::vector<uint32_t> players;
    for (size_t i = 0, n = partOne.serverState.maxConnectedId; i <= n; ++i) {
      if (MpActor* player = partOne.serverState.ActorByUser(
            static_cast<Networking::UserId>(i))) {
        players.push_back(player->GetFormId());
      }
    }
    const auto figures = skymp::rules::script_call_figures(
      argSlice, rust::Slice<const uint32_t>(players.data(), players.size()));
    if (figures.code != skymp::rules::ScriptCallCode::Accepted) {
      refused(figures);
      return;
    }
  }

  // ADR-063 (wire-rules natives' place): a scene runs on its owner's game
  // alone, so a call its own fragment made of a row that renders on that
  // game's player's screen names its place, the cell that player stands in.
  // It is judged by the place's host at the epoch and by its cause, never by
  // a subject the server holds (an image space modifier, a message, the
  // player). An accepted call is served to every other game the cell host
  // table lists as having the place loaded, as the same native with that
  // game's own player acting (0x14 there), so each runs it on its own
  // player; nothing is kept and no sequence is taken
  if (placing) {
    skymp::rules::ScriptCallFacts facts{};
    facts.sender = reporter->GetFormId();
    facts.self_id = msg.selfId;
    facts.epoch = msg.epoch;
    facts.died_ago_ms = std::numeric_limits<uint64_t>::max();
    facts.pressed_ago_ms = std::numeric_limits<uint64_t>::max();
    facts.cell = *msg.cell;
    const auto host = partOne.GetCellHost(*msg.cell);
    if (host.hosted) {
      facts.owner = host.player;
      facts.owner_epoch = host.epoch;
    }
    if (msg.cause) {
      facts.origin_kind = static_cast<uint8_t>(msg.cause->kind);
      facts.origin_form = msg.cause->form;
      facts.origin_n = msg.cause->n;
    }
    const auto verdict = scriptCalls.owner(facts);
    if (verdict.code != skymp::rules::ScriptCallCode::Accepted) {
      refused(verdict);
      return;
    }
    std::vector<std::optional<
      std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
      placeArgs;
    for (uint8_t i : verdict.relay_args) {
      if (i < msg.args.size()) {
        placeArgs.push_back(msg.args[i]);
      }
    }
    const std::string placeCls(verdict.relay_cls);
    const std::string placeFn(verdict.relay_fn);
    SpSnippet serve(placeCls.c_str(), placeFn.c_str(), placeArgs,
                    verdict.relay_self);
    size_t served = 0;
    for (const uint32_t loader : partOne.GetCellLoaders(*msg.cell)) {
      if (loader == reporter->GetFormId()) {
        continue;
      }
      const auto& form = partOne.worldState.LookupFormByIdNoLoad(loader);
      MpActor* player = form ? form->AsActor() : nullptr;
      if (!player ||
          partOne.serverState.UserByActor(player) ==
            Networking::InvalidUserId) {
        continue;
      }
      serve.Serve(player, loader);
      ++served;
    }
    spdlog::info("[verb:scripts] {:x} plays {}.{} in cell {:x} (from {}.{}, "
                 "scene {:x}): served to {} game(s) with the cell loaded, "
                 "each on its own player",
                 reporter->GetFormId(), msg.cls, msg.fn, *msg.cell, msg.caller,
                 msg.handler, facts.origin_form, served);
    return;
  }

  // the shaped subject's facts: subject_kind 0 no reference, 1 a world
  // object, 2 a door or a container, 3 an actor, 4 a world object the server
  // holds no reference for, placed by its game-file record; the owner and
  // its epoch are the host's of the cell the subject stands in
  skymp::rules::ScriptCallFacts facts{};
  facts.sender = reporter->GetFormId();
  facts.self_id = msg.selfId;
  facts.epoch = msg.epoch;
  // no death recorded unless an actor's below
  facts.died_ago_ms = std::numeric_limits<uint64_t>::max();
  // no press of the subject by the reporter's player unless one is held
  facts.pressed_ago_ms = std::numeric_limits<uint64_t>::max();
  if (showing) {
    const auto pressed = relayedPresses.find(
      (static_cast<uint64_t>(msg.selfId) << 32) | reporter->GetFormId());
    if (pressed != relayedPresses.end()) {
      const uint64_t now = MonotonicMs();
      facts.pressed_ago_ms =
        now >= pressed->second ? now - pressed->second : 0;
    }
  }
  MpObjectReference* subject = nullptr;
  // a world object's world or cell and position, the reference's or its
  // record's
  std::optional<std::pair<uint32_t, NiPoint3>> place;
  // ADR-068 rung 4 (the state rows): a record row's subject is placed
  // whatever its kind, a door's and a container's too (its enabled state is
  // the record's, never Activate's), an actor by its cell (or its ACHR's
  // when the server holds none) for the cell's host that owns it when
  // nobody simulates it
  const bool recordRow = at.record != 0;
  std::optional<std::pair<uint32_t, NiPoint3>> actorPlace;
  if (shape.subject == 0x14) {
    // the reporter's own player, an actor: its animations are the streams'
    facts.subject_kind = 3;
  } else {
    // a form the reporter may name (the shape step's: never 0, never one
    // the server names)
    const auto& form = partOne.worldState.LookupFormById(shape.subject);
    subject = form ? form->AsObjectReference() : nullptr;
    if (!subject) {
      // no reference of the server's: a game-file placement the loader
      // never attaches is judged by its record (its base's kind as a held
      // reference's, its record's cell), anything else stays unknown; a
      // record row's ACHR is placed too
      const auto record =
        PlacementOfRecord(partOne.worldState, shape.subject, recordRow);
      if (!record) {
        facts.subject_kind = 0;
      } else if (record->actor) {
        facts.subject_kind = 3;
        actorPlace.emplace(record->worldOrCell, record->pos);
      } else if (record->doorOrContainer) {
        facts.subject_kind = 2;
        if (recordRow) {
          place.emplace(record->worldOrCell, record->pos);
        }
      } else {
        facts.subject_kind = 4;
        place.emplace(record->worldOrCell, record->pos);
      }
    } else if (MpActor* actor = subject->AsActor()) {
      // an actor's owner is its simulator (ADR-063 decision 1; the death
      // report's own E_DEATH_NOT_HOST rule), which a row kept as evidence
      // reads (wire-rules natives Keep::Evidence: ProcessTrapHit's) and an
      // actor's look row; an animation row on an actor is the streams' and
      // refused by its kind
      facts.subject_kind = 3;
      facts.owner = partOne.SimulatorOf(*actor);
      // a dead thrall's
      // looks are its reanimate's caster's for wire-rules natives'
      // ASH_WINDOW_MS after its death, once ADR-060 ended the command there;
      // the server's own facts, the reanimate hit it accepted (OnHit's
      // NoteReanimateAccepted) and the death it recorded
      // (SendAndSetDeathState), never the reporter's word
      facts.dead = actor->IsDead();
      facts.reanimate_caster = actor->ReanimateAcceptedCaster();
      if (const auto diedAgo =
            actor->DiedAgo(std::chrono::steady_clock::now())) {
        facts.died_ago_ms =
          static_cast<uint64_t>(std::max<int64_t>(0, diedAgo->count()));
      }
      if (const auto cell = partOne.worldState.CellOf(*actor)) {
        facts.cell = *cell;
        if (recordRow) {
          const auto host = partOne.GetCellHost(*cell);
          if (host.hosted) {
            facts.host = host.player;
            facts.host_epoch = host.epoch;
          }
        }
      }
    } else if (subject->GetBaseType() == "DOOR" ||
               subject->GetBaseType() == "CONT") {
      facts.subject_kind = 2;
      // a forward to a door's or a container's owner reads its cell's host
      // as a record row does (a guest's unlock of a gate the host owns)
      if (recordRow || forward) {
        place.emplace(
          subject->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles),
          subject->GetPos());
      }
      // ADR-063 (a container's opener owns it): a container a player holds,
      // by an open or a barter, is its holder's to reset; a holder gone
      // (out of reach, disabled, to another cell) leaves first, so a stale
      // hold never keeps the reset from the cell's host
      if (at.record == 9 && subject->GetBaseType() == "CONT") {
        subject->PruneContainerHolds();
        if (MpActor* holder = subject->GetContainerHolder(); holder &&
            partOne.serverState.UserByActor(holder) !=
              Networking::InvalidUserId) {
          facts.holder = holder->GetFormId();
        }
      }
    } else {
      facts.subject_kind = 1;
      place.emplace(
        subject->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles),
        subject->GetPos());
    }
  }
  if (place) {
    const auto cell = partOne.worldState.CellOf(place->first, place->second);
    if (cell) {
      facts.cell = *cell;
      const auto host = partOne.GetCellHost(*cell);
      if (host.hosted) {
        facts.owner = host.player;
        facts.owner_epoch = host.epoch;
      }
      if (at.record == 9) {
        // ADR-063: an arrest's forced reset of its jail's cell is the
        // arrested player's engine's, inside its arrest's window and at no
        // epoch: GoToPrison (40655) marks the cell for a forced reset, which
        // the queued move (40656) runs at once on the prisoner's game when
        // the cell is loaded there, whoever hosts the cell
        const auto* window = reporter->GetArrestWindow();
        facts.prisoner =
          window && window->jailCell != 0 && window->jailCell == *cell;
      }
    }
  }
  if (actorPlace) {
    // an actor the server holds no reference for: nobody simulates it, its
    // ACHR's cell's host owns its record rows at the epoch
    const auto cell =
      partOne.worldState.CellOf(actorPlace->first, actorPlace->second);
    if (cell) {
      facts.cell = *cell;
      const auto host = partOne.GetCellHost(*cell);
      if (host.hosted) {
        facts.host = host.player;
        facts.host_epoch = host.epoch;
      }
    }
  }

  // ADR-068 (wire-rules natives' look channel): a row with a
  // look channel on a world object gathers its subject's firing facts as
  // a trigger's are (GatherFiringFacts: the cell's host, then
  // whether the reporter's game has the cell loaded and how far its nearest
  // actor stands from the subject); a placement by its record has no
  // reference to measure from, so only its host's word is taken
  if (at.look != 0 && facts.cell != 0 &&
      (facts.subject_kind == 1 || facts.subject_kind == 4)) {
    facts.firing = GatherFiringFacts(partOne, *reporter, subject, facts.cell);
  }

  // ADR-068 rung 3: a subject with a stored record seeds its sequence
  // first (a record saved before a restart, which started every sequence at
  // 0; ScriptCalls::seed, a max), so a relay never takes a number at or
  // below the one the record was served with; rung 4: so does its recorded
  // ref state's, and each kept graph variable's, so
  // a later call's variable is never taken as older than a kept one's
  if (subject) {
    if (const auto& record = subject->GetScriptState()) {
      scriptCalls.seed(shape.subject, record->seq);
    }
    if (const auto refStateSeq = subject->GetRefStateSeq()) {
      scriptCalls.seed(shape.subject, *refStateSeq);
    }
    for (const auto& variable : subject->GetGraphVariables()) {
      scriptCalls.seed(shape.subject, variable.seq);
    }
  }

  // ADR-073 step 4's S6: a quest marker's facts, its
  // record kind 5 (AddToMap): the subject a map marker by the master files,
  // and the calling script's cause by the game files' attachment of its
  // class (a QUST's, an INFO's or a SCEN's), its quest live or not
  MarkerCause markerCause;
  if (at.record == 5) {
    facts.marker = IsMapMarker(partOne.worldState, shape.subject, subject);
    markerCause = MarkerCauseOf(partOne, msg.caller);
    facts.cause = markerCause.kind;
    facts.cause_live = markerCause.live;
  }
  // a write to a form nobody owns, its record kind 7: the subject a record
  // of the row's own class by the master files
  if (at.record == 7) {
    facts.world_form = WorldFormFits(partOne, msg.cls, shape.subject);
  }

  // the one script channel's facts: the player who acted (a question's
  // audience), what started the call, the argument values a cause's call is
  // folded by, and whether a quest stage cause reached every seat
  facts.acting = msg.acting.value_or(0);
  if (facts.acting != 0) {
    auto* actingActor = dynamic_cast<MpActor*>(
      partOne.worldState.LookupFormById(facts.acting).get());
    facts.acting_other = actingActor && actingActor != reporter &&
      partOne.serverState.UserByActor(actingActor) !=
        Networking::InvalidUserId;
    // the acting player's own use of the subject (wire-rules natives'
    // use_by): ObjectReference.Activate forwarded with that player as its
    // activator and default processing only, the engine's seat of a
    // furniture's user, which the reporter's platform skipped on the figure
    const bool* defaultOnly = msg.args.size() > 1 && msg.args[1]
      ? std::get_if<bool>(&*msg.args[1])
      : nullptr;
    facts.acting_use = forward && NamesFunc(msg.cls, "ObjectReference") &&
      NamesFunc(msg.fn, "Activate") && ObjectArgAt(msg, 0) == facts.acting &&
      defaultOnly && *defaultOnly;
    // a forwarded write of a global for the acting player (wire-rules
    // natives' act on a player's own global): whether the global is one of
    // the players' own by the server's list
    if (forward) {
      const auto own = partOne.PlayerGlobalsWatch();
      facts.own_global =
        std::find(own.begin(), own.end(), shape.subject) != own.end();
      // a forwarded faction's relation for the acting player (wire-rules
      // natives' act on a world form row): whether it names the players'
      // faction by the master files, the one relation that is a player's own
      facts.player_relation = at.record == 7 &&
        NamesFunc(msg.cls, "Faction") &&
        NamesPlayers(partOne, msg, shape.subject);
    }
  }
  if (msg.cause) {
    facts.origin_kind = static_cast<uint8_t>(msg.cause->kind);
    facts.origin_form = msg.cause->form;
    facts.origin_n = msg.cause->n;
    if (msg.cause->kind == 1) {
      facts.origin_relayed =
        partOne.CheckSharedQuest(FormDesc::FromFormId(
          msg.cause->form, partOne.worldState.espmFiles)) == 0;
    }
  }
  facts.args_digest = ArgsDigest(msg.args);

  // the owner step on the shaped call, over its subject's facts
  const auto verdict = scriptCalls.owner(facts);
  if (verdict.code == skymp::rules::ScriptCallCode::Skipped) {
    // a door's open is isOpen's (Activate's path), not an animation; so is a
    // container's lid (OnObjectAnimation's rule). A
    // forward folded by its cause says why, one line a minute; a named fold
    // (ADR-063: a line the server relayed from the owner, FOLD_LINE) each
    // time
    if (!std::string(verdict.name).empty()) {
      spdlog::info("[verb:scripts] {}: {:x} forwards {}.{} on {:x} (from "
                   "{}.{}, cause {} {:x}): {}; folded, not delivered",
                   std::string(verdict.name), reporter->GetFormId(), msg.cls,
                   msg.fn, msg.selfId, msg.caller, msg.handler,
                   msg.cause ? msg.cause->kind : 0u,
                   msg.cause ? msg.cause->form : 0u, std::string(verdict.why));
      return;
    }
    if (!std::string(verdict.why).empty()) {
      refused(verdict, "folded, not delivered");
    }
    return;
  }
  if (verdict.code != skymp::rules::ScriptCallCode::Accepted) {
    refused(verdict);
    return;
  }
  // a shown frame (wire-rules natives' shown): the reporter's own copy's
  // graph state after the relayed animation its player's press started,
  // sent to the object's owner alone as that animation at the object's
  // sequence as it stands, which the owner restores in place of a play. The
  // object's script record, when it has one, takes the frame too: the
  // owner's own graph never played the animation, so the frame it recorded
  // is the one before it, and a game that loads the object next is served
  // this one. Kept nowhere else and relayed to no other game
  if (showing) {
    std::vector<std::optional<
      std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
      shownArgs;
    for (uint8_t i : verdict.relay_args) {
      if (i < msg.args.size()) {
        shownArgs.push_back(msg.args[i]);
      }
    }
    const std::string shownCls(verdict.relay_cls);
    const std::string shownFn(verdict.relay_fn);
    SpSnippet shown(shownCls.c_str(), shownFn.c_str(), shownArgs,
                    verdict.relay_self);
    const auto& ownerForm =
      partOne.worldState.LookupFormByIdNoLoad(facts.owner);
    MpActor* owner = ownerForm ? ownerForm->AsActor() : nullptr;
    const bool sent = owner && owner != reporter &&
      partOne.serverState.UserByActor(owner) != Networking::InvalidUserId;
    if (sent) {
      shown.Show(owner, verdict.seq, *msg.graph);
    }
    bool recorded = false;
    if (subject) {
      if (auto record = subject->GetScriptState()) {
        record->graph = *msg.graph;
        subject->SetScriptState(std::move(record));
        recorded = true;
      }
    }
    spdlog::info("[verb:scripts] {:x} shows {}.{} on {:x} in cell {:x}: its "
                 "own copy's graph state after it ({} bytes), seq {}, {} to "
                 "the owner {:x}, {}",
                 reporter->GetFormId(), msg.cls, msg.fn, verdict.subject,
                 facts.cell, msg.graph->size() / 2, verdict.seq,
                 sent ? "sent" : "not sent", facts.owner,
                 recorded ? "kept as the record's graph state"
                          : "no script record to keep it");
    return;
  }
  // a call the table keeps as
  // evidence, relayed to no seat and taking no sequence: ProcessTrapHit's,
  // the simulator's word that a trap (its first argument, TrapHitBase's
  // `akTarget.ProcessTrapHit(self, ...)`) hit an actor it simulates, noted
  // as that actor's death evidence (NoteTrapHit; R2, recorded, the numbers
  // never judged)
  // the one script channel's question, answer and act: a read only a
  // player's own game can answer (its camera's look), asked by a script
  // another seat runs for that player, goes to that player's game alone as
  // the same native on its own player (audience 4); that game's answer goes
  // to the seats that asked (audience 5); what such a script does to that
  // player (a word taught, a screen effect, a message) runs on that player's
  // game alone as the same native, a method on the player on that game's own
  // (audience 6), never on the game that ran the script. None names a
  // reference of the server's
  if (verdict.audience == 4 || verdict.audience == 5 ||
      verdict.audience == 6) {
    std::vector<std::optional<
      std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
      askArgs;
    for (uint8_t i : verdict.relay_args) {
      if (i < msg.args.size()) {
        askArgs.push_back(msg.args[i]);
      }
    }
    const std::string askCls(verdict.relay_cls);
    const std::string askFn(verdict.relay_fn);
    SpSnippet ask(askCls.c_str(), askFn.c_str(), askArgs, verdict.relay_self);
    if (verdict.audience == 6) {
      const auto& form = partOne.worldState.LookupFormByIdNoLoad(facts.acting);
      MpActor* player = form ? form->AsActor() : nullptr;
      // an act on the acting player's inventory (the row keeps the player's
      // own record, 4) is the server's own to make on that player's record;
      // no game runs the native
      if (player && at.record == 4 && RunInventoryAct(partOne, *player, msg)) {
        spdlog::info("[verb:scripts] {:x} acts {}.{} {:x} for {:x} (from "
                     "{}.{}): run by the server on that player's record, "
                     "served to no game",
                     reporter->GetFormId(), msg.cls, msg.fn, OwnRowForm(msg),
                     facts.acting, msg.caller, msg.handler);
        return;
      }
      // an act the row keeps as the player's own record that is no
      // inventory act (Game.TeachWord, a wall's word): recorded for the
      // acting player when the reporter hosts the cell of the reference its
      // cause names (RecordForwardedOwn), then run on that player's game as
      // below
      if (player && at.record == 4) {
        RecordForwardedOwn(partOne, *reporter, msg, stateRowRefusals);
      }
      // the acting player's own use of a reference is the server's own
      // activation of it by that player, default processing only: the path
      // the player's own press of a furniture takes (MpObjectReference's
      // FURN branch: the occupant, and the player's game told to sit), so no
      // game is handed the native. A refusal there (out of reach, occupied)
      // is logged, and nothing sits
      if (player && subject && facts.acting_use) {
        std::string outcome = "run by the server as that player's own use";
        try {
          constexpr bool kDefaultProcessingOnly = true;
          subject->Activate(*player, kDefaultProcessingOnly);
        } catch (std::exception& e) {
          outcome =
            fmt::format("refused as that player's own use: {}", e.what());
        }
        spdlog::info("[verb:scripts] {:x} acts {}.{} on {:x} for {:x} (from "
                     "{}.{}): {}, served to no game",
                     reporter->GetFormId(), msg.cls, msg.fn,
                     subject->GetFormId(), facts.acting, msg.caller,
                     msg.handler, outcome);
        return;
      }
      // a registration for an animation event on the acting player, served
      // to that player's game, is noted: the events it names are the ones
      // that game may report as heard for the reference (OnObjectAnimation)
      if (player && subject && msg.args.size() > 1 && msg.args[1] &&
          NamesFunc(msg.cls, "Form")) {
        const bool listen = NamesFunc(msg.fn, "RegisterForAnimationEvent");
        const auto* name = std::get_if<std::string>(&*msg.args[1]);
        if (name && !name->empty() &&
            (listen || NamesFunc(msg.fn, "UnregisterForAnimationEvent"))) {
          NoteListen(subject->GetFormId(), player->GetFormId(),
                     LowerAscii(*name), listen);
        }
      }
      // a faction's relation to the players' faction a script made for the
      // acting player (wire-rules player_relations): that player's own, kept
      // on its record and run on its game alone; a write its record refuses
      // goes nowhere
      if (player && at.record == 7 &&
          !KeepPlayerRelation(
            partOne, *player, msg, shape.subject,
            fmt::format("for it by {:x}'s script", reporter->GetFormId()),
            stateRowRefusals)) {
        return;
      }
      if (player) {
        ask.Serve(player, facts.acting);
      }
      spdlog::info("[verb:scripts] {:x} acts {}.{} for {:x} (from {}.{}): {}",
                   reporter->GetFormId(), msg.cls, msg.fn, facts.acting,
                   msg.caller, msg.handler,
                   player ? "sent to that player's own game alone"
                          : "no such player, sent nowhere");
      return;
    }
    if (verdict.audience == 4) {
      const auto& form = partOne.worldState.LookupFormByIdNoLoad(facts.acting);
      if (MpActor* player = form ? form->AsActor() : nullptr) {
        ask.Ask(player);
        spdlog::info("[verb:scripts] {:x} asks {:x}'s own game {}.{} (from "
                     "{}.{}): sent",
                     reporter->GetFormId(), facts.acting, msg.cls, msg.fn,
                     msg.caller, msg.handler);
      }
      return;
    }
    size_t answered = 0;
    if (msg.answer) {
      const auto askers = scriptCalls.askers(reporter->GetFormId(), at.row,
                                             facts.args_digest, MonotonicMs());
      for (const uint32_t asker : askers) {
        const auto& form = partOne.worldState.LookupFormByIdNoLoad(asker);
        if (MpActor* seat = form ? form->AsActor() : nullptr) {
          ask.Answer(seat, *msg.answer);
          ++answered;
        }
      }
    }
    spdlog::info("[verb:scripts] {:x}'s own game answers {}.{}: sent to {} "
                 "seat(s) that asked",
                 reporter->GetFormId(), msg.cls, msg.fn, answered);
    return;
  }
  if (verdict.keep_evidence) {
    MpActor* hit = subject ? subject->AsActor() : nullptr;
    if (!hit) {
      // the rule keeps an actor's alone (the reporter's own player is
      // refused before)
      return;
    }
    uint32_t trapId = 0;
    if (!msg.args.empty() && msg.args.front()) {
      if (auto trap =
            std::get_if<SpSnippetObjectArgument>(&*msg.args.front())) {
        // below 0xff000000 by the wire's own check (wire-validate
        // check_script_call)
        trapId = static_cast<uint32_t>(trap->formId);
      }
    }
    NoteTrapHit(*hit, trapId, std::chrono::steady_clock::now());
    spdlog::info("[verb:npc-fate] {:x} reports {}.{} on {:x} in cell {:x} "
                 "(from {}.{}): the trap {:x} hit it, noted as its death's "
                 "evidence",
                 reporter->GetFormId(), msg.cls, msg.fn, verdict.subject,
                 facts.cell, msg.caller, msg.handler, trapId);
    return;
  }
  // ADR-068 rung 4 (the state rows): a call the table keeps as its
  // subject's record (wire-rules natives Keep::Record) moves the record and
  // is carried as the record's own word, never relayed as an action
  if (verdict.record == 1) {
    return RecordRefState(partOne, *reporter, msg, verdict, subject);
  }
  if (verdict.record == 2) {
    return RecordStanding(partOne, *reporter, msg, verdict, subject,
                          stateRowRefusals);
  }
  // ADR-062's SetAV row as amended: an NPC's AI variables, its simulator's
  if (verdict.record == 6) {
    return RecordAiVariable(partOne, *reporter, msg, verdict, subject,
                            stateRowRefusals);
  }
  // ADR-068 rung 5: a player's own row, its subject the reporter's own
  // player at any epoch (the owner step reads none), judged by player_own
  if (verdict.record == 4) {
    return RecordPlayerOwn(partOne, *reporter, msg, stateRowRefusals);
  }
  // ADR-073 step 4's S6: a quest's map marker, from its live cause
  if (verdict.record == 5) {
    return RecordQuestMarker(partOne, *reporter, msg, verdict, markerCause);
  }
  // a script's write to a form nobody owns: the world's record
  if (verdict.record == 7) {
    return RecordWorldForm(partOne, *reporter, msg, verdict, stateRowRefusals);
  }
  // an owner's write to its reference's destruction
  if (verdict.record == 8) {
    return RecordDestructionWrite(partOne, *reporter, msg, verdict, subject);
  }
  // an owner's reset of its reference: its record returned to the reset
  if (verdict.record == 9) {
    return RecordReset(partOne, *reporter, msg, verdict, subject);
  }
  if (verdict.record == 3) {
    uint32_t worldOrCell = 0;
    NiPoint3 anchor;
    if (subject) {
      worldOrCell =
        subject->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles);
      anchor = subject->GetPos();
    } else if (place) {
      worldOrCell = place->first;
      anchor = place->second;
    } else if (actorPlace) {
      worldOrCell = actorPlace->first;
      anchor = actorPlace->second;
    }
    uint32_t baseId = 0;
    if (!msg.args.empty() && msg.args.front()) {
      if (auto base =
            std::get_if<SpSnippetObjectArgument>(&*msg.args.front())) {
        baseId = static_cast<uint32_t>(base->formId);
      }
    }
    partOne.OpenScriptSet(*reporter, verdict.subject, worldOrCell, anchor,
                          baseId);
    return;
  }
  if (!subject && facts.subject_kind != 4) {
    // the rule accepts a world object alone, held or placed by its record
    return;
  }

  // the call's behavior graph event, the argument the row names
  std::string event;
  if (verdict.event_arg >= 0 &&
      static_cast<size_t>(verdict.event_arg) < msg.args.size()) {
    const auto& arg = msg.args[static_cast<size_t>(verdict.event_arg)];
    if (arg) {
      if (auto text = std::get_if<std::string>(&*arg)) {
        event = *text;
      }
    }
  }
  // a placement by its record keeps nothing: no reference of the server's
  // carries a lastAnimation to a late joiner (a STAT or another base the
  // loader skips); since physics rung 4 the hall door's FX is a held
  // reference, which keeps its event as any world object does
  if (subject && verdict.keep_last && !event.empty()) {
    subject->SetLastAnimation(event);
  }
  // wire-rules natives Keep::Variable:
  // the variable a SetAnimationVariable call set is kept on the reference
  // with the call's sequence and served with its script record; a placement
  // by its record keeps nothing, as lastAnimation's rule above
  if (subject && verdict.keep_var != 0) {
    KeepScriptVariable(*subject, msg, verdict.keep_var, verdict.seq);
  }
  // wire-rules actor_looks: a
  // look row's call is kept as its actor's look, served with the actor's
  // create word to a seat whose subscription begins later, and the relay
  // names its keep so the receiver's 3D keep needs no row table
  if (subject && verdict.keep_look != 0) {
    KeepActorLook(partOne, *reporter, verdict, msg);
  }

  std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    relayArgs;
  relayArgs.reserve(verdict.relay_args.size());
  for (uint8_t i : verdict.relay_args) {
    if (i < msg.args.size()) {
      relayArgs.push_back(msg.args[i]);
    }
  }
  // a look names the reporter's own player as its figure, the reporter's
  // actor, held by the receiving seat as the reporter's copy (ADR-068 option
  // A: CreateDetectionEvent's akOwner, the bone alarm's walker)
  if (verdict.figure_args) {
    for (auto& arg : relayArgs) {
      if (!arg) {
        continue;
      }
      if (auto object = std::get_if<SpSnippetObjectArgument>(&*arg);
          object && object->formId == 0x14) {
        object->formId = reporter->GetFormId();
      }
    }
  }
  const std::string relayCls(verdict.relay_cls);
  const std::string relayFn(verdict.relay_fn);
  SpSnippet relay(relayCls.c_str(), relayFn.c_str(), relayArgs,
                  verdict.relay_self);
  size_t relayed = 0;
  const auto relayTo = [&](MpActor* listener) {
    if (!listener || listener == reporter ||
        partOne.serverState.UserByActor(listener) ==
          Networking::InvalidUserId) {
      return;
    }
    // a look relayed with no sequence (Sound.Play's: its self the Sound,
    // shared by many triggers) is the same snippet without one
    if (verdict.look && verdict.seq == 0) {
      relay.Serve(listener);
    } else {
      relay.Relay(listener, verdict.seq, verdict.keep_look,
                  forward ? msg.acting.value_or(reporter->GetFormId()) : 0);
    }
    ++relayed;
  };
  // audience 0: the subject's listeners (every action row's at rung 2); a
  // placement by its record has no reference of the server's to listen to,
  // so its listeners are the games that report its cell loaded
  if (verdict.audience == 0 && subject) {
    for (auto listener : subject->GetActorListeners()) {
      relayTo(listener);
    }
  } else if (verdict.audience == 0) {
    for (const uint32_t loader : partOne.GetCellLoaders(facts.cell)) {
      const auto& form = partOne.worldState.LookupFormByIdNoLoad(loader);
      relayTo(form ? form->AsActor() : nullptr);
    }
  } else if (verdict.audience == 3 && facts.owner != 0) {
    // the subject's cell's host alone (a look's CreateDetectionEvent: the
    // engine that simulates the cell's NPCs), never the reporter
    const auto& form = partOne.worldState.LookupFormByIdNoLoad(facts.owner);
    relayTo(form ? form->AsActor() : nullptr);
  }
  // ADR-068: a firing's look, its seat's word (the cell's
  // host's or a loader's by the trigger), relayed and kept nowhere, the
  // detection event to the cell's host alone
  if (verdict.look) {
    const std::string seqWord =
      verdict.seq ? fmt::format("seq {}", verdict.seq) : std::string("no seq");
    const char* whose =
      verdict.audience == 3 ? " (the cell's host alone)" : "";
    spdlog::info("[verb:traps] {:x} reports {}.{} on {:x} in cell {:x} "
                 "(epoch {}, from {}.{}): its firing seat's look, {}, relayed "
                 "to {} game(s){} as {}.{}, kept nowhere",
                 reporter->GetFormId(), msg.cls, msg.fn, verdict.subject,
                 facts.cell, msg.epoch, msg.caller, msg.handler, seqWord,
                 relayed, whose, relayCls, relayFn);
    return;
  }
  if (forward) {
    spdlog::info("[verb:scripts] {:x} forwards {}.{} on {:x} in cell {:x} "
                 "(from {}.{}): the call its own engine skipped, sent to the "
                 "owner {:x}, seq {}, relayed to {} game(s)",
                 reporter->GetFormId(), msg.cls, msg.fn, verdict.subject,
                 facts.cell, msg.caller, msg.handler, facts.owner, verdict.seq,
                 relayed);
    return;
  }
  if (verdict.event_arg >= 0) {
    spdlog::info("[verb:traps] {:x} animates {:x} '{}' in cell {:x} (its host "
                 "{:x} reports): recorded, relayed to {} game(s)",
                 verdict.subject, verdict.subject, event, facts.cell,
                 reporter->GetFormId(), relayed);
  }
  spdlog::info("[verb:scripts] {:x} reports {}.{} on {:x} in cell {:x} "
               "(epoch {}, from {}.{}): seq {}, relayed to {} game(s) as "
               "{}.{}",
               reporter->GetFormId(), msg.cls, msg.fn, verdict.subject,
               facts.cell, msg.epoch, msg.caller, msg.handler, verdict.seq,
               relayed, relayCls, relayFn);
}

namespace {
// the longest behavior graph event the wire carries (wire-schema
// cap::ANIM_EVENT): a record's view past it would make its apply
// unrenderable, so such a view is not kept
constexpr size_t kAnimEventBytes = 128;

// wire-rules actor_looks: a look row's accepted call kept as
// its actor's look, the arguments read in the row's own order: an object's
// form id (the reporter's own player, 0x14 in its engine, as the reporter's
// actor), a number, or 0 and NaN for anything else. R2: the simulator's
// word, recorded; the rule bounds how many it keeps
void KeepActorLook(PartOne& partOne, MpActor& reporter,
                   const skymp::rules::ScriptCallVerdict& verdict,
                   const ScriptCallMessage& msg)
{
  const auto objectAt = [&](size_t i) -> uint64_t {
    if (i >= msg.args.size() || !msg.args[i]) {
      return 0;
    }
    const auto* object = std::get_if<SpSnippetObjectArgument>(&*msg.args[i]);
    if (!object) {
      return 0;
    }
    return object->formId == 0x14 ? reporter.GetFormId() : object->formId;
  };
  double number1 = std::numeric_limits<double>::quiet_NaN();
  if (msg.args.size() > 1 && msg.args[1]) {
    if (const auto* number = std::get_if<double>(&*msg.args[1])) {
      number1 = *number;
    }
  }
  const uint8_t kept = partOne.KeepActorLook(
    verdict.subject, verdict.keep_look, verdict.relay_self, objectAt(0),
    number1, objectAt(2), verdict.seq);
  static const char* const kKept[] = { "no look",
                                       "kept",
                                       "kept in place of the one before",
                                       "cleared",
                                       "nothing kept to clear",
                                       "a Play of no seconds, nothing kept" };
  spdlog::info("[verb:scripts] {:x}'s look {}.{} {:x} (seq {}): {} as its "
               "actor's look, served with its create word",
               verdict.subject, msg.cls, msg.fn, verdict.relay_self,
               verdict.seq, kept < 6 ? kKept[kept] : "no look");
}

// the variable a SetAnimationVariable
// call names (its first argument) and the value it sets (its second), of
// the row's folded `kind` (3 an int, 4 a float, 5 a bool), kept on `subject`
// with the call's `seq` where the record's slot rule puts it
// (MpObjectReference::KeepGraphVariable). R2: recorded as reported, its
// shape bounded: a name empty, carrying a NUL or past the wire's bound for
// an event (a served apply carrying it would be refused), or a value that
// is no finite number of its kind, is kept nowhere
void KeepScriptVariable(MpObjectReference& subject,
                        const ScriptCallMessage& msg, uint8_t kind,
                        uint32_t seq)
{
  if (msg.args.size() < 2 || !msg.args[0] || !msg.args[1]) {
    return;
  }
  const auto* name = std::get_if<std::string>(&*msg.args[0]);
  if (!name || name->empty() || name->size() > kAnimEventBytes ||
      name->find('\0') != std::string::npos) {
    return;
  }
  MpChangeFormREFR::GraphVariable variable;
  variable.name = *name;
  variable.k = kind;
  variable.seq = seq;
  const auto& value = *msg.args[1];
  if (kind == 5) {
    const auto* flag = std::get_if<bool>(&value);
    if (!flag) {
      return;
    }
    variable.b = *flag;
  } else {
    const auto* number = std::get_if<double>(&value);
    if (!number || !std::isfinite(*number)) {
      return;
    }
    if (kind == 3) {
      if (*number < static_cast<double>(std::numeric_limits<int32_t>::min()) ||
          *number > static_cast<double>(std::numeric_limits<int32_t>::max())) {
        return;
      }
      variable.i = static_cast<int32_t>(*number);
    } else if (kind == 4) {
      if (std::fabs(*number) >
          static_cast<double>(std::numeric_limits<float>::max())) {
        return;
      }
      variable.f = static_cast<float>(*number);
    } else {
      return;
    }
  }
  subject.KeepGraphVariable(std::move(variable));
}
}

// ADR-068 rung 3 (the script record): a
// reference's owner reports the scripts attached to it as its engine read
// them at a quiescent point (no running or waiting stack on the object). The
// wire validated the shape (wire-validate check_script_state); here the
// reference is looked up as OnDestructionStage looks up a trap's lamp
// (LookupFormById, which loads it with its chunk; an actor's record is
// refused by its type before any load, that handler's idiom), its cell,
// that cell's host and its standing epoch gathered, and the rule (wire-rules
// script_state) judges them: the epoch first (ADR-066 decision 4), then the
// owner, and while nobody hosts the cell the release read of the host that
// just released it (ApplyHostDecisions noted the release). An accepted
// record is kept on the reference (saved), stamped with the
// object's sequence (ScriptCalls' seq_of, the record it replaces seeding it
// first, so the sequence never steps back after a restart) and its view, the
// reference's lastAnimation now (amendment A: the Temple pillar's OnCellLoad
// turns the graph only once, so a late seat cannot render the record from
// the script). PartOne serves it ahead of a grant and behind a create word,
// every send at once, never the deferred queue (OnChangeForm's shape, less
// its ack). Since the graph state's rule (ADR-065
// decision 2, ADR-063: the server records and relays): the record carries
// the reference's animation graph state as its owner's engine saved it; a
// record without one keeps the graph state the record it replaces carried
// (R2, kept last: an owner whose 3D is gone saves none, and its graph has not
// moved since), and a record whose graph state moved is served at once to
// the reference's other listeners (OnChangeForm's live serve), whose engines
// restore it in place of replaying an event. The graph's bytes are the
// owner's engine's and are never read here (R2, recorded unvalidated beyond
// the frame wire-validate holds).
void ActionListener::OnScriptState(const RawMessageData& rawMsgData,
                                   const ScriptStateMessage& msg)
{
  MpActor* sender = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!sender) {
    spdlog::warn("ActionListener::OnScriptState - user {} has no actor; its "
                 "record of {:x} ignored",
                 rawMsgData.userId, msg.formId);
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  // one line a minute per sender, form and code, the rest counted
  // (OnChangeForm's shape): an owner whose premise is wrong repeats its
  // record at every stack's end and every sweep
  const auto refuse = [&](const std::string& code, const std::string& why) {
    auto& [since, count] = scriptStateRefusals[std::make_tuple(
      sender->GetFormId(), msg.formId, code)];
    ++count;
    if (since.time_since_epoch().count() != 0 &&
        now - since < std::chrono::minutes(1)) {
      return;
    }
    spdlog::info("[verb:scripts] {}: {:x} reports the script state of {:x} "
                 "({} script(s), fnv {:08x}, epoch {}): {}; refused, {} since "
                 "the last line",
                 code, sender->GetFormId(), msg.formId, msg.scripts.size(),
                 msg.fnv1a, msg.epoch, why, count);
    since = now;
    count = 0;
  };
  if (msg.formId == 0 || msg.formId >= 0xff000000) {
    // a server-made reference's scripts are the server's own (the edge
    // refuses the id first, E_VAL_RANGE)
    return refuse("E_SCRIPTSTATE_NO_REF", "not a game-file reference");
  }

  // the reference's facts: ref_kind 0 no reference, 1 a reference that is
  // no actor, 2 an actor; the owner and its epoch are the host's of the
  // cell the reference stands in, the kept epoch while nobody hosts it
  skymp::rules::ScriptStateFacts facts{};
  facts.sender = sender->GetFormId();
  facts.epoch = msg.epoch;
  MpObjectReference* refr = nullptr;
  bool actorRecord = false;
  if (partOne.HasEspm()) {
    const auto record = partOne.GetEspm().GetBrowser().LookupById(msg.formId);
    actorRecord = record.rec && record.rec->GetType() == espm::ACHR::kType;
  }
  if (actorRecord) {
    facts.ref_kind = 2;
  } else {
    const auto& form = partOne.worldState.LookupFormById(msg.formId);
    refr = form ? form->AsObjectReference() : nullptr;
    if (refr) {
      facts.ref_kind = refr->AsActor() ? 2 : 1;
    }
  }
  if (refr && facts.ref_kind == 1) {
    if (const auto cell = partOne.worldState.CellOf(*refr)) {
      facts.cell = *cell;
      const auto host = partOne.GetCellHost(*cell);
      facts.owner = host.hosted ? host.player : 0;
      facts.owner_epoch = host.epoch;
    }
  }
  const auto verdict = partOne.GetScriptStates().judge(facts);
  const bool releaseRead =
    verdict.code == skymp::rules::ScriptStateCode::ReleaseRead;
  if (verdict.code != skymp::rules::ScriptStateCode::Accepted &&
      !releaseRead) {
    return refuse(std::string(verdict.name), std::string(verdict.why));
  }
  if (!refr) {
    // the rule records a reference that is no actor alone
    return;
  }

  // the record it replaces seeds the object's sequence first (a record saved
  // before a restart), so the record taken now never names a sequence below
  // the one the last record was served with
  auto& scriptCalls = partOne.GetScriptCalls();
  std::optional<std::string> graphBefore;
  std::optional<ScriptOneTime> oneTimeBefore;
  if (const auto& before = refr->GetScriptState()) {
    scriptCalls.seed(msg.formId, before->seq);
    graphBefore = before->graph;
    oneTimeBefore = before->oneTime;
  }
  ScriptStateRecord record;
  record.epoch = msg.epoch;
  record.fnv1a = msg.fnv1a;
  record.sender = sender->GetFormId();
  record.atMs = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now().time_since_epoch())
      .count());
  record.seq = scriptCalls.seq_of(msg.formId);
  // the view, within the wire's bound for an event, or none
  if (auto event = refr->GetLastAnimation();
      event && event->size() <= kAnimEventBytes) {
    record.event = std::move(event);
  }
  record.scripts = msg.scripts;
  // the last graph state given: this record's, else the one before it
  const bool graphMoved = msg.graph.has_value() && msg.graph != graphBefore;
  record.graph = msg.graph ? msg.graph : graphBefore;
  const size_t graphBytes = record.graph ? record.graph->size() / 2 : 0;
  const uint32_t seq = record.seq;
  const std::string view = record.event.value_or("");
  // ADR-097 decision 2: the object's one-time record goes from record to
  // record; a record that closes a teaching visit (madeFor with its
  // pre-image) is taken into it when the rung's check takes its player: the
  // owner's own, or a player whose act on the object the server relayed to
  // this owner within the joined scope's window (wire-rules
  // script_state::made_for). Otherwise the record is the world's and the
  // disagreement is logged (ADR-079's shape)
  record.oneTime = std::move(oneTimeBefore);
  bool marked = false;
  if (msg.madeFor && msg.pre) {
    uint64_t age = std::numeric_limits<uint64_t>::max();
    const auto act = actsRelayed.find(
      (static_cast<uint64_t>(msg.formId) << 32) | *msg.madeFor);
    if (act != actsRelayed.end() && act->second.first == sender->GetFormId()) {
      const uint64_t nowMs = MonotonicMs();
      age = nowMs >= act->second.second ? nowMs - act->second.second
                                        : uint64_t{ 0 };
    }
    const uint8_t taken = skymp::rules::script_state_made_for(
      sender->GetFormId(), *msg.madeFor, age);
    if (taken == 2) {
      spdlog::info("[verb:one-time] disagreement: {:x}'s record of {:x} names "
                   "{:x}, whose act on it the server did not relay to it "
                   "within the window; recorded as the world's",
                   sender->GetFormId(), msg.formId, *msg.madeFor);
    } else {
      marked = OneTime::Merge(record.oneTime, *msg.pre, msg.scripts,
                              refr->IsDisabled(), *msg.madeFor);
    }
  }
  const std::optional<ScriptOneTime> oneTime = record.oneTime;
  refr->SetScriptState(std::move(record));

  // a marked visit that changed the object's own on and off: each listener
  // is served its own (the visit's switch-off reached every game before its
  // record named the player), and the owner's own copy, which its engine
  // switched, is turned back on for its own player outside the record
  if (marked && OneTime::OnOffPerPlayer(oneTime)) {
    DestructionStageMessage word;
    word.refr = msg.formId;
    if (const auto destruction = refr->GetDestruction()) {
      word.stage = destruction->stage;
      word.destroyed = destruction->destroyed;
    }
    word.deleted = refr->IsDeleted();
    word.seq = refr->GetRefStateSeq().value_or(0);
    word.served = true;
    size_t served = 0;
    for (MpActor* listener : refr->GetActorListeners()) {
      if (!listener || listener == sender ||
          partOne.serverState.UserByActor(listener) ==
            Networking::InvalidUserId) {
        continue;
      }
      DestructionStageMessage own = word;
      own.disabled = partOne.DisabledFor(*refr, *listener);
      listener->SendToUser(own, true);
      ++served;
    }
    if (refr->IsDisabled() && !partOne.DisabledFor(*refr, *sender)) {
      TurnOwnersCopyBackOn(*sender, msg.formId, "at the visit's record");
    }
    spdlog::info("[verb:one-time] {:x}'s visit at {:x} recorded by its owner "
                 "{:x}: {} player(s) done, its own on and off served to {} "
                 "listener(s) by each one's record",
                 *msg.madeFor, msg.formId, sender->GetFormId(),
                 oneTime->doneFor.size(), served);
  } else if (marked) {
    spdlog::info("[verb:one-time] {:x}'s visit at {:x} recorded by its owner "
                 "{:x}: {} player(s) done",
                 *msg.madeFor, msg.formId, sender->GetFormId(),
                 oneTime->doneFor.size());
  }

  // a graph state that moved goes at once to the reference's other
  // listeners, the record whole (its scripts keep every guest's copy current
  // for a later hand-off), reliable and in order behind the create word each
  // already heard
  if (graphMoved) {
    ScriptStateApplyMessage apply;
    size_t served = 0;
    if (refr->BuildScriptStateApply(apply)) {
      for (MpActor* listener : refr->GetActorListeners()) {
        if (listener == sender ||
            partOne.serverState.UserByActor(listener) ==
              Networking::InvalidUserId) {
          continue;
        }
        listener->SendToUser(apply, true);
        ++served;
      }
    }
    spdlog::info("[verb:scripts] script state {:x} graph state moved ({} "
                 "bytes, seq {}): served at once to {} listener(s)",
                 msg.formId, graphBytes, seq, served);
  }

  // one info line a minute per form, the rest at debug: an owner reports at
  // every stack's end that moved the hash; a release read is said every
  // time (one per reference at a release)
  auto& said = scriptStateLines[msg.formId];
  if (releaseRead || said.time_since_epoch().count() == 0 ||
      now - said >= std::chrono::minutes(1)) {
    spdlog::info("[verb:scripts] script state {:x} recorded from {:x}: {} "
                 "script(s), fnv {:08x}, epoch {}, seq {}, view '{}'{}",
                 msg.formId, sender->GetFormId(), msg.scripts.size(),
                 msg.fnv1a, msg.epoch, seq, view,
                 releaseRead ? " (its release read)" : "");
    said = now;
  } else {
    spdlog::debug("[verb:scripts] script state {:x} recorded from {:x}: fnv "
                  "{:08x}, seq {}",
                  msg.formId, sender->GetFormId(), msg.fnv1a, seq);
  }
}

// ADR-059 decision 2: whether a reference's own
// record or its base carries a script (a puzzle pillar, a lever, a plate:
// the vanilla world's mechanisms are Papyrus); the base's answer is read
// once
bool ActionListener::IsScriptedWorldObject(const MpObjectReference& target)
{
  if (!partOne.HasEspm()) {
    return false;
  }
  auto& browser = partOne.GetEspm().GetBrowser();
  auto& cache = partOne.worldState.GetEspmCache();
  const auto scripted = [&](uint32_t formId) {
    const auto lookup = browser.LookupById(formId);
    if (!lookup.rec) {
      return false;
    }
    espm::ScriptData scriptData;
    lookup.rec->GetScriptData(&scriptData, cache);
    for (const auto& script : scriptData.scripts) {
      if (script.status != 3) {
        return true;
      }
    }
    return false;
  };
  const auto baseId = target.GetBaseId();
  auto it = scriptedBases.find(baseId);
  if (it == scriptedBases.end()) {
    it = scriptedBases.emplace(baseId, scripted(baseId)).first;
  }
  if (it->second) {
    return true;
  }
  return target.IsEspmForm() && scripted(target.GetFormId());
}

void ActionListener::NoteListen(uint32_t reference, uint32_t player,
                                const std::string& name, bool listen)
{
  constexpr size_t kListensHeld = 256;
  constexpr size_t kListenNames = 16;
  const uint64_t key = (static_cast<uint64_t>(reference) << 32) | player;
  if (!listen) {
    const auto held = servedListens.find(key);
    if (held != servedListens.end()) {
      held->second.erase(name);
      if (held->second.empty()) {
        servedListens.erase(held);
      }
    }
    return;
  }
  if (servedListens.size() >= kListensHeld && servedListens.count(key) == 0) {
    servedListens.erase(servedListens.begin());
  }
  auto& names = servedListens[key];
  if (names.size() < kListenNames) {
    names.insert(name);
  }
}

void ActionListener::SendScriptEventToOwner(MpActor& actor,
                                            MpObjectReference& target,
                                            RelayedActivationMessage event,
                                            const char* what)
{
  if (!IsScriptedWorldObject(target)) {
    return;
  }
  event.target = target.GetFormId();
  event.caster = actor.GetFormId();
  const auto out = target.SendToOwnerAndActorListeners(
    &actor, false, [&](MpActor& to, bool) { to.SendToUser(event, true); });
  if (out.toOwner) {
    NoteActRelayed(target.GetFormId(), actor.GetFormId(), out.owner);
    spdlog::info("[verb:owner] {:x}'s {} on {:x}: sent to its owner {:x} as "
                 "the script event",
                 actor.GetFormId(), what, target.GetFormId(), out.owner);
  }
}

// a trigger volume's entry counts once, on its presser's owner, and a
// world trigger's script runs on the cell's host, so a seat that does not
// host the trigger's cell reports its own presser's entry (an Activate
// carrying `entry`, its shape the edge's: wire-validate check_activate). The
// facts are gathered here and the rule is Rust's (wire-rules trigger_entry's
// entry, through the bridge): the trigger a world object the server holds or
// places by its record, no actor (E_ENTRY_NO_REF, E_ENTRY_ACTOR); the
// presser the reporter's own actor or one its game simulates
// (E_ENTRY_PRESSER); the reporter a loader of the trigger's cell
// (E_ENTRY_NOT_LOADER); a host there (E_ENTRY_NO_HOST: nothing runs the
// script); the presser within the trigger's activation reach
// (E_ENTRY_REACH). The host may be the reporter: the
// platform's gate tells an entry only when it blanked it, in a cell its seat
// does not host, so the host's own report is one whose grant came while it
// was in flight, and it goes back to the host's own game (the
// argument's trigger 0x78b9a, refused E_ENTRY_HOST 33 ms after the grant of
// cell 0x133c9). An enter nobody hosts the cell for, within the reach, is
// held for the cell's grant (wire-rules trigger_entry::Entries; the grant
// judges it again here, ReplayHeldTriggerEntries), each drop said by its
// code (E_ENTRY_HELD_FULL, E_ENTRY_HELD_LEFT, E_ENTRY_HELD_EXPIRED). A leave
// pairs with its enter (wire-rules trigger_entry::Entries, PartOne's; the
// pairing rule there): one ending none is
// E_ENTRY_UNPAIRED before any other check; one ending an accepted enter of
// its presser's into its trigger is taken without the reach or the loader
// (a guest leaving by a teleport or a door reports it after the move, far
// off the trigger, its game perhaps with the cell unloaded), every other
// check kept. An
// accepted entry goes to the host's game alone as RelayedActivation {target:
// the trigger, caster: the presser, entry}, whose engine sends that event to
// the trigger's scripts with the presser as akActionRef; nothing is recorded
// but the pairing (R2: the presser's owner's engine saw the entry;
// a leave validated by its pairing). A refusal sends nothing and is said by
// name, once a minute per reporter and code.
void ActionListener::OnTriggerEntry(MpActor& reporter,
                                    const ActivateMessage& msg)
{
  const uint32_t entry = msg.data.entry.value_or(0);
  const char* moving = entry == 2 ? "leaving" : "entering";
  // below 0xff000000 by the edge's check
  const auto triggerId = static_cast<uint32_t>(msg.data.target);

  // the presser: the reporter's own player for 0x14, else the actor it
  // names; a caster past 32 bits names no form (the edge refuses it,
  // wire-validate check_activate), so it reads as no presser here too
  MpActor* presser = nullptr;
  uint32_t presserId = 0;
  if (msg.data.caster == 0x14) {
    presser = &reporter;
    presserId = reporter.GetFormId();
  } else if (msg.data.caster <= std::numeric_limits<uint32_t>::max()) {
    presserId = static_cast<uint32_t>(msg.data.caster);
    const auto& form = partOne.worldState.LookupFormById(presserId);
    presser = form ? form->AsActor() : nullptr;
  }

  const auto refuse = [&](const std::string& code, const std::string& why) {
    SayTriggerEntryRefusal(reporter.GetFormId(), presserId, entry == 2,
                           triggerId, code, why);
  };

  // the trigger's facts: trigger_kind 0 no reference, 1 a world object the
  // server holds or, holding no reference for it, places by its game-file
  // record, 2 an actor (an ACHR's record is one before any load,
  // OnScriptState's idiom); its cell, that cell's host and whether the
  // reporter's game has the cell loaded; the reach, measured from the
  // presser to the trigger in one world or cell (-1 across two, which no
  // reach takes)
  skymp::rules::TriggerEntryFacts facts{};
  facts.reporter = reporter.GetFormId();
  facts.presser = presserId;
  facts.distance = -1.f;
  std::optional<std::pair<uint32_t, NiPoint3>> place;
  float triggerSize = 0.f;
  bool actorRecord = false;
  if (partOne.HasEspm()) {
    const auto record = partOne.GetEspm().GetBrowser().LookupById(triggerId);
    actorRecord = record.rec && record.rec->GetType() == espm::ACHR::kType;
  }
  // the trigger the server holds, if it holds one: its primitive, when it
  // has one, is the engine's own volume for the entry (the reach below)
  MpObjectReference* held = nullptr;
  if (actorRecord) {
    facts.trigger_kind = 2;
  } else {
    const auto& form = partOne.worldState.LookupFormById(triggerId);
    held = form ? form->AsObjectReference() : nullptr;
    if (held && held->AsActor()) {
      facts.trigger_kind = 2;
    } else if (held) {
      facts.trigger_kind = 1;
      place.emplace(
        held->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles),
        held->GetPos());
      triggerSize = ActivationTargetSize(*held);
    } else if (const auto record =
                 PlacementOfRecord(partOne.worldState, triggerId)) {
      facts.trigger_kind = 1;
      place.emplace(record->worldOrCell, record->pos);
    }
  }
  std::optional<uint32_t> cell;
  if (place) {
    cell = partOne.worldState.CellOf(place->first, place->second);
  }
  if (cell) {
    facts.cell = *cell;
    const auto loaders = partOne.GetCellLoaders(*cell);
    facts.loader = std::find(loaders.begin(), loaders.end(),
                             reporter.GetFormId()) != loaders.end();
    const auto host = partOne.GetCellHost(*cell);
    facts.host = host.hosted ? host.player : 0;
    // a host whose game is gone (its grace) runs no script: nobody, so the
    // rule refuses the entry before the pairing keeps an enter it never
    // relayed
    if (facts.host != 0) {
      const auto& hostForm = partOne.worldState.LookupFormById(facts.host);
      MpActor* hostActor = hostForm ? hostForm->AsActor() : nullptr;
      if (!hostActor ||
          partOne.serverState.UserByActor(hostActor) ==
            Networking::InvalidUserId) {
        facts.host = 0;
      }
    }
  }
  // the presser's owner: a played actor is its own player's, any other
  // actor its simulator's (WorldState::HostOf, OnActivate's hosted caster
  // rule); a presser that is no actor is nobody's
  if (presser) {
    const bool played =
      partOne.serverState.UserByActor(presser) != Networking::InvalidUserId;
    MpActor* simulator =
      played ? presser : partOne.worldState.HostOf(*presser);
    facts.presser_owner = simulator ? simulator->GetFormId() : 0;
    if (place &&
        presser->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles) ==
          place->first) {
      // a presser inside the trigger's primitive (the box or sphere the
      // loader keeps for it) is on the trigger however far from its origin,
      // as the firing's measure and the word wall's condition take it
      facts.distance = held && held->HasPrimitive() &&
          held->IsPointInsidePrimitive(presser->GetPos())
        ? 0.f
        : (presser->GetPos() - place->second).Length();
    }
  }
  facts.trigger_size = triggerSize;
  facts.trigger_id = triggerId;
  facts.leave = entry == 2;

  // relayed, the verdict names the one game to send it to, the host's (the
  // reporter's own when it hosts the cell); a leave pairs with its presser's
  // accepted enter; an enter nobody hosts the cell for is held for its grant
  const uint64_t nowMs = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
  const auto verdict = partOne.GetTriggerEntries().judge(facts, nowMs);
  if (verdict.code == skymp::rules::TriggerEntryCode::Held) {
    if (const auto since = TriggerEntryLineDue(reporter.GetFormId(), "held")) {
      spdlog::info("[verb:traps] {:x} reports {:x} {} {:x}: {}, judged again "
                   "then (C-entry; {} since the last line)",
                   reporter.GetFormId(), presserId, moving, triggerId,
                   std::string(verdict.why), *since);
    }
    return;
  }
  if (verdict.code != skymp::rules::TriggerEntryCode::Relay) {
    return refuse(std::string(verdict.name), std::string(verdict.why));
  }
  const auto& hostForm = partOne.worldState.LookupFormById(verdict.host);
  MpActor* host = hostForm ? hostForm->AsActor() : nullptr;
  if (!host ||
      partOne.serverState.UserByActor(host) == Networking::InvalidUserId) {
    // the cell's host has no game connected: its engine cannot run the
    // script either, as the rule's own E_ENTRY_NO_HOST
    return refuse("E_ENTRY_NO_HOST", "the cell's host has no game connected");
  }
  // the presser by its server id, the host's own player's too: a relay back
  // to the host names its own actor, which its client maps to 0x14
  RelayedActivationMessage relay;
  relay.target = triggerId;
  relay.caster = presserId;
  relay.entry = entry;
  host->SendToUser(relay, true);
  NoteActRelayed(triggerId, presserId, host->GetFormId());
  if (verdict.host == reporter.GetFormId()) {
    spdlog::info("[verb:traps] {:x} reports {:x} {} {:x} in cell {:x}, "
                 "which it hosts: its gate blanked it before the grant, "
                 "relayed back to its own game (C-entry)",
                 reporter.GetFormId(), presserId, moving, triggerId,
                 facts.cell);
    return;
  }
  spdlog::info("[verb:traps] {:x} reports {:x} {} {:x} in cell {:x} (its "
               "host {:x}): relayed to the host",
               reporter.GetFormId(), presserId, moving, triggerId, facts.cell,
               verdict.host);
}

std::optional<uint32_t> ActionListener::TriggerEntryLineDue(
  uint32_t reporter, const std::string& code)
{
  const auto now = std::chrono::steady_clock::now();
  auto& [since, count] = triggerEntryRefusals[{ reporter, code }];
  ++count;
  if (since.time_since_epoch().count() != 0 &&
      now - since < std::chrono::minutes(1)) {
    return std::nullopt;
  }
  const uint32_t said = count;
  since = now;
  count = 0;
  return said;
}

void ActionListener::SayTriggerEntryRefusal(uint32_t reporter,
                                            uint32_t presser, bool leave,
                                            uint32_t trigger,
                                            const std::string& code,
                                            const std::string& why)
{
  const auto since = TriggerEntryLineDue(reporter, code);
  if (!since) {
    return;
  }
  spdlog::info("[verb:traps] {}: {:x} reports {:x} {} {:x}: {}; refused, "
               "{} since the last line",
               code, reporter, presser, leave ? "leaving" : "entering",
               trigger, why, *since);
}

// the grant's replay, OnActorSighting's shape
// (PartOne::ReplayHeldSightings): each held enter within the window comes
// back as the report it was, the presser as the wire named it (0x14 for the
// reporter's own player), judged over this moment's facts (the new host,
// the presser's owner and its place now), so a new host's own goes back to
// it and a guest's to the host; a leave that came first dropped its enter
// already (E_ENTRY_HELD_LEFT). A reporter whose game left has nothing here:
// its disconnect forgot it (PartOne's forget)
void ActionListener::ReplayHeldTriggerEntries(uint32_t cell)
{
  const uint64_t nowMs = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
  const auto held = partOne.GetTriggerEntries().granted(cell, nowMs);
  size_t replayed = 0;
  for (const auto& h : held) {
    if (!h.name.empty()) {
      SayTriggerEntryRefusal(h.reporter, h.presser, false, h.trigger_id,
                             std::string(h.name), std::string(h.why));
      continue;
    }
    const auto& form = partOne.worldState.LookupFormByIdNoLoad(h.reporter);
    MpActor* reporter = form ? form->AsActor() : nullptr;
    if (!reporter ||
        partOne.serverState.UserByActor(reporter) ==
          Networking::InvalidUserId) {
      spdlog::info("[verb:traps] {:x}'s held enter of {:x} into {:x} "
                   "dropped at the grant of cell {:x}: its game is gone",
                   h.reporter, h.presser, h.trigger_id, cell);
      continue;
    }
    ActivateMessage msg;
    msg.data.caster = h.presser == h.reporter ? 0x14 : h.presser;
    msg.data.target = h.trigger_id;
    msg.data.isSecondActivation = false;
    msg.data.entry = 1;
    OnTriggerEntry(*reporter, msg);
    ++replayed;
  }
  if (replayed > 0) {
    spdlog::info("[verb:traps] cell {:x} granted: {} trigger enter(s) held "
                 "before the grant judged again (C-entry)",
                 cell, replayed);
  }
}

void ActionListener::SweepHeldTriggerEntries(uint64_t nowMs)
{
  for (const auto& h : partOne.GetTriggerEntries().sweep(nowMs)) {
    SayTriggerEntryRefusal(h.reporter, h.presser, false, h.trigger_id,
                           std::string(h.name), std::string(h.why));
  }
}

bool ActionListener::RelayActivationToHost(MpActor& caster,
                                           MpObjectReference& target,
                                           bool player)
{
  const auto& baseType = target.GetBaseType();
  if (baseType != "ACTI" && baseType != "FURN") {
    // a player's press of a scripted door, container, book, flora or item:
    // the server ran its own consequence (a door's crossing, a container's
    // menu, a pickup), and the owner's engine runs the object's OnActivate
    // as a script event, with no default processing
    static const std::set<std::string> kPressed = {
      "DOOR", "CONT", "BOOK", "FLOR", "MISC", "WEAP", "ARMO",
      "AMMO", "ALCH", "INGR", "KEYM", "SCRL", "SLGM", "LIGH"
    };
    if (player && kPressed.count(baseType)) {
      RelayedActivationMessage event;
      event.event = RelayedActivationMessage::kEventActivate;
      event.presserInventory = caster.GetInventory();
      SendScriptEventToOwner(caster, target, event, "OnActivate");
    }
    return false;
  }
  if (!IsScriptedWorldObject(target)) {
    return false;
  }
  const auto cell = partOne.worldState.CellOf(
    target.GetCellOrWorld().ToFormId(partOne.worldState.espmFiles),
    target.GetPos());
  if (!cell) {
    return false;
  }
  const auto host = partOne.GetCellHost(*cell);
  if (!host.hosted) {
    return false;
  }
  // the press goes to the object's owner, the cell's host whose engine runs
  // the object's script, wherever the host's player stands in the cell, and
  // to the object's other listeners, whose engines run the same script while
  // the layer admits it everywhere (the hosted-cell gate's train replaces
  // the guests' share with the host's animations, ADR-059 decision 3); the
  // sender's own engine ran it already
  RelayedActivationMessage relay;
  relay.target = target.GetFormId();
  relay.caster = caster.GetFormId();
  // "go with b for 117": the host's
  // engine runs a guest's press for the guest inside its acting scope (the
  // client's ArmActivation), and a script there that counts an item on
  // Game.GetPlayer() reads the guest's figure, which carries no inventory
  // (one owner per inventory, ADR-063). So the host's copy carries the
  // presser's inventory as this server records it, the one owner's, which
  // the scope answers GetItemCount from (the Sanctum keyhole's claw). The
  // host's engine cannot ask the server mid-script, so the record
  // travels with the press it serves; no other game gets it, and a host's own
  // press sends it nowhere (the host's engine counts its own player)
  RelayedActivationMessage hostRelay = relay;
  hostRelay.presserInventory = caster.GetInventory();
  // a player's press goes to the owner and the object's other listeners, its
  // own engine having run it; an actor's press its simulator reports goes to
  // the owner alone, and is the owner's run already when the owner reports it
  const MpActor* ranIt = player ? &caster : partOne.worldState.HostOf(caster);
  const auto out = target.SendToOwnerAndActorListeners(
    ranIt, player, [&](MpActor& to, bool owner) {
      to.SendToUser(owner ? hostRelay : relay, true);
    });
  const size_t sent = out.sent;
  const bool toHost = out.toOwner;
  if (player && toHost) {
    NoteActRelayed(target.GetFormId(), caster.GetFormId(), out.owner);
  }
  // the press is noted for the frame its presser's game may send back once
  // its own copy has played the animation the owner's script answers with
  if (player && toHost) {
    constexpr size_t kPressesHeld = 256;
    if (relayedPresses.size() >= kPressesHeld) {
      const auto oldest = std::min_element(
        relayedPresses.begin(), relayedPresses.end(),
        [](const auto& a, const auto& b) { return a.second < b.second; });
      relayedPresses.erase(oldest);
    }
    relayedPresses[(static_cast<uint64_t>(target.GetFormId()) << 32) |
                   caster.GetFormId()] = MonotonicMs();
  }
  spdlog::info(
    "[verb:traps] {:x} activates {:x} in cell {:x} (its host {:x}): "
    "relayed to {} other game(s){}",
    caster.GetFormId(), target.GetFormId(), *cell, host.player, sent,
    toHost ? fmt::format(", the presser's record ({} stack(s)) to its host",
                         hostRelay.presserInventory->entries.size())
           : std::string());
  return toHost;
}

// M4: a game reports its engine's linked
// activation. The pair must be the game files' (the target's activation
// parents name the caster: WorldState's table, filled as the target loaded;
// Bleak Falls' spike wall names its plate and its portcullis names the
// lever), the reporter must be its firing's owner
// (ADR-068, wire-rules trigger_entry's firing_source: the
// target's cell's host, or a game with the cell loaded one of whose actors
// stands by the trigger), and a game sends at most eight a second. The
// server records it through Activate's own path with the caster the engine
// named (a door's open, the hazard note, the target's own children) and
// relays it to the cell's other games, the host's among them, which play it
// with that caster (R2: the reporter's engine computed it). Every refusal is
// logged by name. An actor target is its
// simulator's (ADR-068, the rule below): dropped, or relayed to the one seat
// that simulates it when that seat is not the reporter.
void ActionListener::OnLinkedActivation(const RawMessageData& rawMsgData,
                                        MpActor& reporter, uint32_t casterId,
                                        MpObjectReference* casterRef,
                                        uint32_t targetId)
{
  auto targetPtr = std::dynamic_pointer_cast<MpObjectReference>(
    partOne.worldState.LookupFormById(targetId));
  // the linked activations the server relays for one game, at most eight in
  // any second, through the actor's relay or the cell's; a report a check
  // drops or refuses spends none (an E_TRAP_ACTIVATE, the server's own
  // activation failing after the budget, has spent it)
  const auto withinBudget = [&] {
    const uint64_t nowMs = MonotonicMs();
    auto& window = linkedActivationWindows[rawMsgData.userId];
    if (nowMs - window.startMs >= 1000) {
      window.startMs = nowMs;
      window.count = 0;
    }
    if (window.count >= 8) {
      spdlog::info(
        "[verb:traps] E_TRAP_RATE: {:x} reports {:x} activating {:x}, "
        "the ninth in a second; dropped",
        reporter.GetFormId(), casterId, targetId);
      return false;
    }
    ++window.count;
    return true;
  };
  // ADR-068 (an actor's script and AI run on the seat
  // that simulates it, and the NPC stream carries what follows): a linked
  // activation whose target is an ACTOR is that actor waking on its
  // simulator, an ambush's draugr roused by its trigger (Bleak Falls Temple's
  // 0x38098 and its four ACHR children 0x380b3, 0x380b4, 0x380b5, 0x380b9,
  // whose XAPR name it). The server does
  // not judge it and never relays it to the cell's other games: a relay there
  // would run the engine's activation on a watcher's puppet, which renders
  // and never simulates (ADR-063 decision 3). Who simulates a loaded actor is
  // the world's answer (WorldState::HostOf: the player a follow or a dialogue
  // claim names, else the cell's host, else nobody). The reporter, or nobody:
  // the report is dropped, since the reporter's engine ran the waking or no
  // engine runs the actor. Another seat (a dialogue's claimant, ADR-052; a
  // pass-margin follow into the reporter's cell; a thrall's commander once
  // ADR-060's row lands): the activation goes to that seat's game alone, the
  // one engine that runs the actor, within the reporter's budget. An exterior
  // ambush whose actor stands in a cell another seat hosts never reaches
  // here: the client reports a linked activation only when its seat hosts
  // the target's cell (activationService.ts), and the trigger's host does
  // not, so that case is open. A simulator with no
  // game connected counts as nobody, and an actor the server never loaded
  // has no simulator it knows of. Before this rule the pair read
  // E_TRAP_UNLINKED (the activation-parent table is filled for non-actor
  // references alone, MpObjectReference::Init) or E_TRAP_NO_REF (an actor
  // the server never loaded, judged here by its game-file record).
  MpActor* targetActor = targetPtr ? targetPtr->AsActor() : nullptr;
  const bool targetIsActor = targetPtr
    ? targetActor != nullptr
    : (partOne.HasEspm() &&
       partOne.GetEspm().GetBrowser().LookupById(targetId).rec &&
       partOne.GetEspm().GetBrowser().LookupById(targetId).rec->GetType() ==
         espm::ACHR::kType);
  if (targetIsActor) {
    MpActor* simulator =
      targetActor ? partOne.worldState.HostOf(*targetActor) : nullptr;
    if (simulator && simulator != &reporter &&
        partOne.serverState.UserByActor(simulator) !=
          Networking::InvalidUserId) {
      // the relay runs another seat's engine, so the report meets the cell
      // path's two consistency checks first: the reporter is its
      // firing's owner in the cell its trigger stands in (ADR-068
      // and wire-rules trigger_entry's firing_source: that cell's host, or
      // a game with it loaded one of whose actors stands by the trigger, so
      // a guest's press of a family trigger wakes the host's own actor and
      // any other guest's report is refused), and the actor's own
      // activation parents, read from its game-file record as
      // MpObjectReference::Init reads a non-actor's (its XAPR, which the
      // table skips for actors), name the trigger. A trigger the server
      // never loads (a marker, OnActivate's record path) has no cell the
      // server knows: refused by that name
      std::optional<uint32_t> casterCell;
      if (casterRef) {
        casterCell = partOne.worldState.CellOf(
          casterRef->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles),
          casterRef->GetPos());
      }
      if (!casterCell) {
        spdlog::info("[verb:traps] E_TRAP_NO_CELL: {:x} reports {:x} "
                     "activating actor {:x}, its trigger's cell is unknown",
                     reporter.GetFormId(), casterId, targetId);
        return;
      }
      const auto firing = skymp::rules::trigger_firing_source(
        GatherFiringFacts(partOne, reporter, casterRef, *casterCell));
      if (firing.code != skymp::rules::TriggerFiringCode::Host &&
          firing.code != skymp::rules::TriggerFiringCode::Loader) {
        spdlog::info("[verb:traps] {}: {:x} reports {:x} activating actor "
                     "{:x}, its trigger in cell {:x}, {}",
                     std::string(firing.name), reporter.GetFormId(), casterId,
                     targetId, *casterCell, std::string(firing.why));
        return;
      }
      bool linked = false;
      if (partOne.HasEspm()) {
        try {
          const auto lookup =
            partOne.GetEspm().GetBrowser().LookupById(targetId);
          const auto data =
            espm::GetData<espm::ACHR>(targetId, &partOne.worldState);
          for (const auto& info : data.activationParents) {
            if (lookup.ToGlobalId(info.refrId) == casterId) {
              linked = true;
              break;
            }
          }
        } catch (std::exception&) {
          linked = false;
        }
      }
      if (!linked) {
        spdlog::info("[verb:traps] E_TRAP_UNLINKED: {:x} reports {:x} "
                     "activating actor {:x}, whose activation parents do not "
                     "name it",
                     reporter.GetFormId(), casterId, targetId);
        return;
      }
      if (!withinBudget()) {
        return;
      }
      RelayedActivationMessage relay;
      relay.target = targetActor->GetFormId();
      relay.caster = casterId;
      simulator->SendToUser(relay, true);
      spdlog::info("[verb:traps] {:x} reports {:x} activating actor {:x}: its "
                   "simulator {:x} is another seat's, relayed to it",
                   reporter.GetFormId(), casterId, targetId,
                   simulator->GetFormId());
      return;
    }
    spdlog::info("[verb:traps] {:x} reports {:x} activating actor {:x}: the "
                 "actor's simulator's (the NPC stream carries it), not "
                 "relayed",
                 reporter.GetFormId(), casterId, targetId);
    return;
  }
  if (!targetPtr) {
    // a target the server never loads (a marker) is no world object of the
    // server's; its own consequence arrives as its own linked activation
    spdlog::info("[verb:traps] E_TRAP_NO_REF: {:x} reports {:x} activating "
                 "{:x}, no such reference",
                 reporter.GetFormId(), casterId, targetId);
    return;
  }
  const auto cell = partOne.worldState.CellOf(
    targetPtr->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles),
    targetPtr->GetPos());
  if (!cell) {
    spdlog::info("[verb:traps] E_TRAP_NO_CELL: {:x} reports {:x} activating "
                 "{:x}, whose cell is unknown",
                 reporter.GetFormId(), casterId, targetId);
    return;
  }
  // ADR-068 (wire-rules trigger_entry's firing_source): the pair
  // is its firing's owner's, the seat that owns the trigger's presser: the
  // cell's host as before, or a game with the cell loaded one of whose
  // actors (its player, or an actor it simulates) stands within the
  // trigger's activation reach plus the firing's slack. The server cannot
  // tell a trap family trigger's pair from a mechanism's (the family is the
  // platform's walk of the VM's class chain, and the server reads no script
  // archive in the lab), so a loader's pair is R2, the reporter's word that
  // its engine fired the trigger, bounded by the link below, the budget and
  // the reach, every one taken logged with its reporter. The traps' phase
  // 2's player-only read of the trigger's VMAD retires into it: a
  // player-only trigger is a family trigger fired on its player's own seat.
  // A caster the server never loads (a marker) stands nowhere it can
  // measure, so only the host's word on it is taken
  const auto firing = skymp::rules::trigger_firing_source(
    GatherFiringFacts(partOne, reporter, casterRef, *cell));
  if (firing.code != skymp::rules::TriggerFiringCode::Host &&
      firing.code != skymp::rules::TriggerFiringCode::Loader) {
    spdlog::info("[verb:traps] {}: {:x} reports {:x} activating {:x} in cell "
                 "{:x}, {}",
                 std::string(firing.name), reporter.GetFormId(), casterId,
                 targetId, *cell, std::string(firing.why));
    return;
  }
  // a link is the target's XAPR naming the caster, or the caster's script
  // naming the target as an object property
  const auto names = [&](const auto& table) {
    const auto links = table.find(casterId);
    return links != table.end() &&
      links->second.count(targetPtr->GetFormId()) > 0;
  };
  if (!names(partOne.worldState.activationChildsByActivationParent) &&
      !names(partOne.worldState.scriptActivationLinks)) {
    spdlog::info("[verb:traps] E_TRAP_UNLINKED: {:x} reports {:x} activating "
                 "{:x}, whose activation parents do not name it",
                 reporter.GetFormId(), casterId, targetId);
    return;
  }
  if (!withinBudget()) {
    return;
  }
  NoteActivation(*targetPtr, std::chrono::steady_clock::now(), true);
  try {
    constexpr bool kDefaultProcessingOnlyFalse = false;
    constexpr bool kNotASecondActivation = false;
    constexpr bool kReportedByHost = true;
    if (casterRef) {
      targetPtr->Activate(*casterRef, kDefaultProcessingOnlyFalse,
                          kNotASecondActivation, kReportedByHost);
    }
  } catch (std::exception& e) {
    spdlog::info("[verb:traps] E_TRAP_ACTIVATE: {:x} reports {:x} activating "
                 "{:x}: {}",
                 reporter.GetFormId(), casterId, targetId, e.what());
    return;
  }
  RelayedActivationMessage relay;
  relay.target = targetPtr->GetFormId();
  relay.caster = casterId;
  // the target's owner, whose engine runs its scripts, wherever its player
  // stands, and its other listeners
  const size_t sent =
    targetPtr
      ->SendToOwnerAndActorListeners(
        &reporter, true,
        [&](MpActor& to, bool) { to.SendToUser(relay, true); })
      .sent;
  if (firing.code == skymp::rules::TriggerFiringCode::Loader) {
    spdlog::info("[verb:traps] {:x} activates {:x} in cell {:x} ({:x} reports "
                 "with the cell loaded, its firing): relayed to {} game(s)",
                 casterId, targetPtr->GetFormId(), *cell, reporter.GetFormId(),
                 sent);
    return;
  }
  spdlog::info("[verb:traps] {:x} activates {:x} in cell {:x} (its host {:x} "
               "reports): relayed to {} game(s)",
               casterId, targetPtr->GetFormId(), *cell, reporter.GetFormId(),
               sent);
}

// M4: a player's report on a lock. The rule
// (wire-rules locks) judges it against the record's lock, the activation
// reach (the rule an open passes), the Lockpicks the player holds and the
// gap since its last report on this lock; an accepted pick unlocks the
// record (the `lock` property to every listener), accepted broken picks
// leave the record's inventory, a refusal is logged by name.
void ActionListener::OnLockReport(const RawMessageData& rawMsgData,
                                  const LockReportMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return;
  }
  if (msg.outcome == LockReportMessage::kEngineWrite) {
    return OnLockEngineWrite(*actor, msg);
  }
  const auto form = partOne.worldState.LookupFormByIdNoLoad(msg.refr);
  MpObjectReference* ref = form ? form->AsObjectReference() : nullptr;
  if (!ref) {
    spdlog::warn("[verb:locks] E_LOCK_NO_REF: {:x} reports on {:x}, no such "
                 "reference",
                 actor->GetFormId(), msg.refr);
    return;
  }
  const auto lock = ref->GetLock();
  if (!lock) {
    spdlog::info("[verb:locks] E_LOCK_OPEN: {:x} reports on {:x}, which has "
                 "no lock",
                 actor->GetFormId(), msg.refr);
    return;
  }
  bool withinReach = actor->GetCellOrWorld() == ref->GetCellOrWorld();
  if (withinReach) {
    const float distance = (actor->GetPos() - ref->GetPos()).Length();
    withinReach = skymp::rules::activation_within_reach(
                    distance, ActivationTargetSize(*ref))
                    .allowed;
  }
  const uint32_t picksHeld = actor->GetInventory().GetItemCount(kLockpick);
  const auto key = std::make_pair(actor->GetFormId(), ref->GetFormId());
  const uint64_t now = MonotonicMs();
  uint64_t sinceLast = UINT64_MAX;
  if (const auto it = lastLockReportMs.find(key);
      it != lastLockReportMs.end()) {
    sinceLast = now - it->second;
  }
  skymp::rules::LockStateRow row{};
  row.level = lock->level;
  row.key = lock->key;
  row.locked = lock->locked;
  row.broken = lock->broken;
  const auto verdict = skymp::rules::lock_report(
    row, static_cast<uint8_t>(std::min<uint32_t>(msg.outcome, 255)),
    static_cast<uint8_t>(std::min<uint32_t>(msg.broken, 255)), withinReach,
    picksHeld, sinceLast);
  if (!verdict.accepted) {
    static const char* const kWhy[] = { "accepted",       "E_LOCK_OPEN",
                                        "E_LOCK_REACH",   "E_LOCK_KEY",
                                        "E_LOCK_NO_PICK", "E_LOCK_RANGE",
                                        "E_LOCK_RATE" };
    spdlog::warn("[verb:locks] {}: {:x} reports outcome {} ({} broken) on "
                 "{:x} (level {}, {} picks held, reach {}); refused",
                 verdict.why < 7 ? kWhy[verdict.why] : "E_LOCK_UNKNOWN",
                 actor->GetFormId(), msg.outcome, msg.broken, ref->GetFormId(),
                 lock->level, picksHeld, withinReach);
    return;
  }
  lastLockReportMs[key] = now;
  MpChangeFormREFR::Lock after;
  after.level = verdict.state.level;
  after.key = verdict.state.key;
  after.locked = verdict.state.locked;
  after.broken = verdict.state.broken;
  switch (verdict.change) {
    case 1:
      spdlog::info("[verb:locks] {:x} picks {:x} open (level {})",
                   actor->GetFormId(), ref->GetFormId(), lock->level);
      ref->SetLock(after);
      break;
    case 2:
      spdlog::info("[verb:locks] {:x} breaks {} pick(s) on {:x} (level {}, "
                   "{} held)",
                   actor->GetFormId(), verdict.picks, ref->GetFormId(),
                   lock->level, picksHeld);
      actor->RemoveItem(kLockpick, verdict.picks, nullptr);
      ref->SetLock(after);
      break;
    default:
      spdlog::info("[verb:locks] {:x} leaves {:x} locked", actor->GetFormId(),
                   ref->GetFormId());
      break;
  }
}

namespace {
// ADR-073 decision 7: true at a count's 1st, 2nd, 4th, 8th and so on
bool LockLineDue(uint64_t& count)
{
  ++count;
  return (count & (count - 1)) == 0;
}
}

namespace {
// how long after its prompt on a lock no game wrote a player's
// engine word on that lock is taken (the client reports at the prompt's
// update, LockService.prompt; lab seats' clocks and the wire inside it)
constexpr uint64_t kLockPromptWindowMs = 10'000;
}

void ActionListener::OnLockEngineWrite(MpActor& actor,
                                       const LockReportMessage& msg)
{
  auto& worldState = partOne.worldState;
  if (!worldState.locksEnabled) {
    // the switch off: no lock is the server's, every engine keeps its own
    return;
  }
  if (!msg.locked || !msg.level) {
    // the edge refuses this shape (wire-validate check_lock_report); a
    // message from any other path is said and dropped
    if (LockLineDue(lockEngineWrites[4])) {
      spdlog::warn("[verb:locks] E_LOCK_RANGE: {:x}'s engine write on {:x} "
                   "names no lock ({} so far)",
                   actor.GetFormId(), msg.refr, lockEngineWrites[4]);
    }
    return;
  }
  // the reference the engine named: one the server holds, else a game-file
  // placement (a REFR record) loaded for the write, as a destruction's is
  // (an interior door whose cell nobody has loaded, named by the lock's
  // holder in the engine's event)
  MpObjectReference* ref = nullptr;
  if (const auto& held = worldState.LookupFormByIdNoLoad(msg.refr)) {
    ref = held->AsObjectReference();
  } else if (msg.refr < 0xff000000 && worldState.HasEspm()) {
    const auto rec =
      worldState.GetEspm().GetBrowser().LookupById(msg.refr).rec;
    if (rec && rec->GetType() == espm::REFR::kType) {
      const auto& loaded = worldState.LookupFormById(msg.refr);
      ref = loaded ? loaded->AsObjectReference() : nullptr;
    }
  }
  if (!ref) {
    if (LockLineDue(lockEngineWrites[3])) {
      spdlog::warn("[verb:locks] E_LOCK_NO_REF: {:x}'s engine wrote {:x}, no "
                   "such reference ({} so far)",
                   actor.GetFormId(), msg.refr, lockEngineWrites[3]);
    }
    return;
  }
  // the owner: the host of the reference's cell, or of its load door's
  // other side's when the two share the engine's one lock
  const MpActor* host = worldState.HostOf(*ref);
  bool owns = host == &actor;
  uint32_t pairHost = 0;
  if (const auto pair = ref->LockPairId()) {
    const auto& pairForm = worldState.LookupFormById(*pair);
    if (MpObjectReference* pairRef =
          pairForm ? pairForm->AsObjectReference() : nullptr) {
      const MpActor* other = worldState.HostOf(*pairRef);
      pairHost = other ? other->GetFormId() : 0;
      owns = owns || other == &actor;
    }
  }
  // ADR-073 decision 6: what nobody hosts is the world streamer's, the one
  // seat elected to run what no host owns (wire-rules world_streamer). A
  // reference whose cell and whose pair's cell nobody hosts takes its lock
  // from the streamer's engine, whose low process runs the owners' schedules
  // there (a shop's door locked at night and unlocked by day)
  if (!host && pairHost == 0 && !owns &&
      partOne.WorldStreamer().first == actor.GetFormId()) {
    owns = true;
  }
  // a lock no game has written (the game file's seed) on which
  // this player was just prompted at its activation: its engine's word is
  // the lock's, since no owner's write stands against it (R2, recorded as
  // its engine reports it, the shape bounded; the same trust a pick report
  // has). A recorded lock keeps its owners
  bool prompted = false;
  if (!owns && !ref->LockRecorded() &&
      ref->PromptedOnUnrecordedLock(actor.GetFormId(), kLockPromptWindowMs)) {
    owns = true;
    prompted = true;
  }
  const auto lock = ref->GetLock();
  skymp::rules::LockStateRow row{};
  if (lock) {
    row.level = lock->level;
    row.key = lock->key;
    row.locked = lock->locked;
    row.broken = lock->broken;
  }
  const bool locked = *msg.locked;
  const auto level = static_cast<uint8_t>(std::min<uint32_t>(*msg.level, 255));
  const auto verdict =
    skymp::rules::lock_owner_write(row, lock.has_value(), locked, level, owns);
  if (!verdict.accepted) {
    // E_LOCK_OWNER (why 7), the one refusal the rule gives a write
    if (LockLineDue(lockEngineWrites[2])) {
      spdlog::info(
        "[verb:locks] E_LOCK_OWNER: {:x}'s engine wrote {:x} {} "
        "(level {}), and it hosts neither side (host {:x}, the "
        "pair's {:x}); the record goes back to it ({} so far)",
        actor.GetFormId(), ref->GetFormId(), locked ? "locked" : "unlocked",
        level, host ? host->GetFormId() : 0, pairHost, lockEngineWrites[2]);
    }
    ref->SendLockTo(actor);
    return;
  }
  if (verdict.change == 0) {
    if (LockLineDue(lockEngineWrites[0])) {
      spdlog::info("[verb:locks] {:x}'s engine wrote {:x} {} (level {}), the "
                   "record's already: folded ({} so far)",
                   actor.GetFormId(), ref->GetFormId(),
                   locked ? "locked" : "unlocked", level, lockEngineWrites[0]);
    }
    return;
  }
  ++lockEngineWrites[1];
  spdlog::info("[verb:locks] {:x}'s engine wrote {:x} {} (level {}): {} "
               "({} so far)",
               actor.GetFormId(), ref->GetFormId(),
               locked ? "locked" : "unlocked", level,
               prompted ? "the prompted player's engine word on a lock no "
                          "game wrote, recorded"
                        : "the owner's write recorded",
               lockEngineWrites[1]);
  MpChangeFormREFR::Lock after;
  after.level = verdict.state.level;
  after.key = verdict.state.key;
  after.locked = verdict.state.locked;
  after.broken = verdict.state.broken;
  ref->SetLock(after);
}

// traps follow the interaction, ADR-068's DestructionStage row: a seat's
// report of a
// reference's destruction stage rise or its destruction, which its engine
// caused or saw first. Every seat runs the trap family itself, so one firing
// is reported by more than one seat: the rule (wire-rules destruction) keeps
// the first report of each step (the stage only rises, destroyed only goes
// true) and an equal or a lower report changes nothing. Its checks first: a
// game-file reference the server holds or loads (LookupFormById: a trap's
// lamp may stand outside the chunks loaded around the players), no actor
// (an actor's death is the NPC fate's; an ACHR is refused by its record
// before the lookup could load it), a world body (PropKindOf: the lamp and
// the tripwire are ACTIs; a door, a container, furniture or an item is no
// trap's result, whatever a seat reports, a review's finding
// 1, and since physics rung 4 nor is a static the server attached by its
// record, DEF-4f), and the reference's cell loaded in the reporter's game
// (PartOne::GetCellLoaders): the seat whose engine reached the step reports
// it, the cell's host or a guest alike (R2: the engine computed it, the
// server records it, nothing of it validated beyond these checks). A
// recorded step goes onto the reference's record (saved)
// and at once to its other listeners (served false); a late subscriber, or
// any after a restart, hears the record behind the reference's create word
// (PartOne's onSubscribe, served true).
void ActionListener::OnDestructionStage(const RawMessageData& rawMsgData,
                                        const DestructionStageMessage& msg)
{
  MpActor* reporter = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!reporter) {
    return;
  }
  const auto refuse = [&](const char* code, const std::string& why) {
    spdlog::info("[verb:traps] {}: {:x} reports {:x} at stage {}, destroyed "
                 "{}: {}",
                 code, reporter->GetFormId(), msg.refr, msg.stage,
                 msg.destroyed, why);
  };
  if (msg.refr == 0 || msg.refr >= 0xff000000) {
    // a server-made reference's destruction is the server's own (the edge
    // refuses the id first, E_VAL_RANGE)
    return refuse("E_DESTRUCTION_NO_REF", "not a game-file reference");
  }
  // an actor's record is refused by its type before any load (the review of
  // its espm record): the lookup below would load the NPC the id names,
  // one the server never held, for a report it then refuses
  // (OnLinkedActivation's targetIsActor reads the same type)
  if (partOne.HasEspm()) {
    const auto record = partOne.GetEspm().GetBrowser().LookupById(msg.refr);
    if (record.rec && record.rec->GetType() == espm::ACHR::kType) {
      return refuse("E_DESTRUCTION_ACTOR",
                    "an actor, whose death is the NPC fate's");
    }
  }
  auto refrPtr = std::dynamic_pointer_cast<MpObjectReference>(
    partOne.worldState.LookupFormById(msg.refr));
  if (!refrPtr) {
    return refuse("E_DESTRUCTION_NO_REF", "no such reference");
  }
  if (refrPtr->AsActor()) {
    return refuse("E_DESTRUCTION_ACTOR",
                  "an actor, whose death is the NPC fate's");
  }
  if (PropKindOf(*refrPtr) != PropKind::WorldBody) {
    return refuse("E_DESTRUCTION_KIND",
                  "not a trap or destructible world body");
  }
  const auto cell = partOne.worldState.CellOf(*refrPtr);
  if (!cell) {
    return refuse("E_DESTRUCTION_CELL", "the reference's cell is unknown");
  }
  const auto loaders = partOne.GetCellLoaders(*cell);
  if (std::find(loaders.begin(), loaders.end(), reporter->GetFormId()) ==
      loaders.end()) {
    return refuse("E_DESTRUCTION_CELL",
                  fmt::format("its game does not have the reference's cell "
                              "{:x} loaded",
                              *cell));
  }
  // the record, or the game files' state for a reference nobody reported
  const auto before =
    refrPtr->GetDestruction().value_or(MpChangeFormREFR::Destruction{});
  skymp::rules::DestructionRow record{};
  record.stage = before.stage;
  record.destroyed = before.destroyed;
  const auto verdict = skymp::rules::destruction_report(
    record, static_cast<uint8_t>(std::min<uint32_t>(msg.stage, 255)),
    msg.destroyed);
  if (verdict.verdict == 2) {
    // the edge refuses a stage past the bound first (E_VAL_RANGE)
    return refuse(
      "E_DESTRUCTION_RANGE",
      fmt::format("a stage past {}",
                  static_cast<int>(skymp::rules::destruction_max_stage())));
  }
  if (verdict.verdict != 0) {
    spdlog::info("[verb:traps] {:x} reports {:x} at stage {}, destroyed {}: "
                 "the record stands (stage {}, destroyed {}); dropped",
                 reporter->GetFormId(), msg.refr, msg.stage, msg.destroyed,
                 static_cast<int>(verdict.record.stage),
                 verdict.record.destroyed);
    return;
  }
  MpChangeFormREFR::Destruction after;
  after.stage = verdict.record.stage;
  after.destroyed = verdict.record.destroyed;
  refrPtr->SetDestruction(after);
  // a recorded step of a trap or a
  // destructible (a lamp's fall, a pool's burn) is a hazard death's evidence
  // beside it, the trap's own record now that its pair is never reported.
  // ADR-048's B: a trap's script names the actor that set it off as its cause
  // (SetActorCause) on the game that set it off alone, so the player whose
  // report takes the trap from rest is its setter, whoever reports its later
  // stages, and a death its note backs credits that player
  if (before.stage == 0 && !before.destroyed) {
    trapSetters[refrPtr->GetFormId()] = reporter->GetFormId();
  }
  const auto setter = trapSetters.find(refrPtr->GetFormId());
  NoteActivation(*refrPtr, std::chrono::steady_clock::now(), true,
                 setter == trapSetters.end() ? 0u : setter->second);
  DestructionStageMessage relay;
  relay.refr = msg.refr;
  relay.stage = after.stage;
  relay.destroyed = after.destroyed;
  relay.served = false;
  // the reference's owner, whose engine runs its scripts (a destructible's
  // OnDestructionStageChanged), wherever its player stands, and its other
  // listeners
  const size_t relayed =
    refrPtr
      ->SendToOwnerAndActorListeners(
        reporter, true, [&](MpActor& to, bool) { to.SendToUser(relay, true); })
      .sent;
  spdlog::info("[verb:traps] {:x} reports {:x} at stage {}, destroyed {}: "
               "recorded (the first report), relayed to {} game(s)",
               reporter->GetFormId(), msg.refr, msg.stage, msg.destroyed,
               relayed);
}

// ADR-068 rung 4 (AliasFill 79; amendment B; the notes on
// rung 4's state rows): a seat's own ForceRefTo or
// Clear of a quest's reference alias. The quest's record is read here (a
// QUST, a reference alias of that id among its ALST entries, libespm
// QUST::GetQuestAliases with ALLS set apart), the fill's form a REFR or an
// ACHR of the game files (or the clear), and the rule (wire-rules
// alias_fills) judges it against the journal's fills: the latest fill per
// (quest, alias) recorded, an equal one folded. A recorded fill goes at once
// to every other seat (served false), never the deferred queue.
void ActionListener::OnAliasFill(const RawMessageData& rawMsgData,
                                 const AliasFillMessage& msg)
{
  MpActor* reporter = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!reporter) {
    return;
  }
  if (!partOne.HasEspm()) {
    return spdlog::warn("OnAliasFill - no master files");
  }
  const auto& files = partOne.worldState.espmFiles;
  const auto& browser = partOne.GetEspm().GetBrowser();
  // ADR-068 rung 5 (section 8(a)): a player-class quest's alias is its
  // player's own (the werewolf's Alias_Player), never the world's: refused
  // E_QUEST_PLAYER while the quest scope acts, nothing recorded or relayed
  try {
    if (partOne.CheckSharedQuest(FormDesc::FromFormId(msg.quest, files)) ==
        3) {
      RefuseStateRow(stateRowRefusals, reporter->GetFormId(), "E_QUEST_PLAYER",
                     fmt::format("[verb:quest-stage] E_QUEST_PLAYER: {:x} "
                                 "fills alias {:x}/{} with {:x}: a quest of "
                                 "the player class, each player's own",
                                 reporter->GetFormId(), msg.quest, msg.alias,
                                 msg.refr));
      return;
    }
  } catch (const std::exception&) {
    // a quest in no loaded plugin: the rule's E_ALIASFILL_ refusal says so
  }
  skymp::rules::AliasFillFacts facts{};
  const auto* qust =
    espm::Convert<espm::QUST>(browser.LookupById(msg.quest).rec);
  facts.is_quest = qust != nullptr;
  if (qust) {
    for (const auto& alias :
         qust->GetQuestAliases(partOne.worldState.GetEspmCache())) {
      if (!alias.locationAlias && alias.aliasID == msg.alias) {
        facts.has_alias = true;
        break;
      }
    }
  }
  if (msg.refr == 0) {
    facts.refr_is_ref = true;
  } else {
    const auto* refrRec = browser.LookupById(msg.refr).rec;
    facts.refr_is_ref = refrRec &&
      (refrRec->GetType() == "REFR" || refrRec->GetType() == "ACHR");
  }

  // the journal's fills as the rule reads them (the ref half's entries)
  auto fills = partOne.GetAliasFills();
  const auto record = JournalFillEntries(fills, files);
  skymp::rules::AliasFillEntry reported{};
  reported.quest = msg.quest;
  reported.alias = msg.alias;
  reported.refr = msg.refr;
  const auto verdict = skymp::rules::alias_fill_judge(
    rust::Slice<const skymp::rules::AliasFillEntry>(record.data(),
                                                    record.size()),
    reported, facts);
  if (verdict.code == 2) {
    RefuseStateRow(
      stateRowRefusals, reporter->GetFormId(), std::string(verdict.name),
      fmt::format("[verb:quest-stage] {}: {:x} fills alias "
                  "{:x}/{} with {:x}: {}",
                  std::string(verdict.name), reporter->GetFormId(), msg.quest,
                  msg.alias, msg.refr, std::string(verdict.why)));
    return;
  }
  if (verdict.code == 1) {
    return spdlog::debug("[verb:quest-stage] {:x} fills alias {:x}/{} with "
                         "{:x}: the record holds it already",
                         reporter->GetFormId(), msg.quest, msg.alias,
                         msg.refr);
  }

  // the journal's entry for (quest, alias) takes the fill, beside any
  // created item's mark it carries
  FormDesc questDesc;
  FormDesc refrDesc;
  try {
    questDesc = FormDesc::FromFormId(msg.quest, files);
    refrDesc = msg.refr ? FormDesc::FromFormId(msg.refr, files) : FormDesc();
  } catch (const std::exception& e) {
    return spdlog::warn("[verb:quest-stage] {:x} fills alias {:x}/{} with "
                        "{:x}: {}; not recorded",
                        reporter->GetFormId(), msg.quest, msg.alias, msg.refr,
                        e.what());
  }
  auto entry = std::find_if(fills.begin(), fills.end(), [&](const auto& f) {
    return f.quest == questDesc && f.alias == msg.alias;
  });
  if (entry == fills.end()) {
    MpChangeFormREFR::AliasFill fill;
    fill.quest = questDesc;
    fill.alias = msg.alias;
    fills.push_back(std::move(fill));
    entry = std::prev(fills.end());
  }
  entry->refr = refrDesc;
  partOne.SetAliasFills(std::move(fills));
  // ADR-073 decision 6: the quest released whoever its lead
  // read this alias on, unless the fill names it again
  partOne.AliasFilled(msg.quest, msg.alias, msg.refr);

  AliasFillMessage relay;
  relay.quest = msg.quest;
  relay.alias = msg.alias;
  relay.refr = msg.refr;
  relay.served = false;
  size_t relayed = 0;
  for (size_t i = 0, n = partOne.serverState.maxConnectedId; i <= n; ++i) {
    const auto userId = static_cast<Networking::UserId>(i);
    if (userId == rawMsgData.userId ||
        !partOne.serverState.ActorByUser(userId)) {
      continue;
    }
    partOne.GetSendTarget().Send(userId, relay, true);
    ++relayed;
  }
  spdlog::info("[verb:quest-stage] {:x} fills alias {:x}/{} with {:x}: "
               "recorded, relayed to {} game(s)",
               reporter->GetFormId(), msg.quest, msg.alias, msg.refr, relayed);
}

void ActionListener::SendAliasFills(MpActor& actor)
{
  const auto& files = partOne.worldState.espmFiles;
  size_t sent = 0;
  for (const auto& fill : partOne.GetAliasFills()) {
    // ADR-068 rung 5: an older record's fill of a player-class quest
    // stays unsent, as its stages do
    if (!fill.refr || partOne.CheckSharedQuest(fill.quest) == 3) {
      continue;
    }
    AliasFillMessage message;
    try {
      message.quest = fill.quest.ToFormId(files);
      message.refr =
        IsClearedFill(*fill.refr) ? 0 : fill.refr->ToFormId(files);
    } catch (const std::exception&) {
      continue; // a fill whose plugin this load order lacks
    }
    message.alias = fill.alias;
    message.served = true;
    actor.SendToUser(message, true);
    ++sent;
  }
  if (sent > 0) {
    spdlog::info("[verb:quest-stage] {} alias fill(s) served to {:x} after "
                 "its login",
                 sent, actor.GetFormId());
  }
}

// ADR-068 rung 4 (WorldGlobal 80; amendment B; the notes on
// rung 4's state rows): the world streamer's report.
// The whole message is the streamer's at its epoch or nothing (ADR-066
// decision 4, the epoch first); each entry is then judged alone against the
// game files (a GLOB, not constant) and the settings (not on the
// playerGlobals list), the clock's six by number (wire-rules world_globals),
// and the accepted entries merge into the journal's record, the latest value
// winning and an equal one folded; what moved goes at once to every other
// seat (served false).
void ActionListener::OnWorldGlobal(const RawMessageData& rawMsgData,
                                   const WorldGlobalMessage& msg)
{
  MpActor* reporter = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!reporter) {
    return;
  }
  const uint8_t judgement =
    partOne.JudgeWorldGlobalReport(reporter->GetFormId(), msg.epoch);
  if (judgement != 0) {
    const auto [streamer, epoch] = partOne.WorldStreamer();
    const uint8_t code = judgement == 3 ? 5 : 6;
    const std::string name(skymp::rules::world_global_code_name(code));
    std::string why;
    if (judgement == 1) {
      why = fmt::format("the stream stands at epoch {}, the report's is "
                        "behind it",
                        epoch);
    } else if (judgement == 2) {
      why = fmt::format("the stream stands at epoch {}, the report's is "
                        "ahead of it",
                        epoch);
    } else if (streamer == 0) {
      why = "nobody streams";
    } else {
      why = fmt::format("{:x} streams at epoch {}, not the reporter", streamer,
                        epoch);
    }
    RefuseStateRow(stateRowRefusals, reporter->GetFormId(), name,
                   fmt::format("[verb:world-globals] {}: {:x} reports {} "
                               "global(s) at epoch {}: {}",
                               name, reporter->GetFormId(), msg.entries.size(),
                               msg.epoch, why));
    return;
  }

  const auto watch = partOne.PlayerGlobalsWatch();
  std::vector<skymp::rules::WorldGlobalValue> accepted;
  std::map<std::string, size_t> refused;
  for (const auto& entry : msg.entries) {
    skymp::rules::WorldGlobalFacts facts{};
    facts.global = entry.global;
    if (partOne.HasEspm()) {
      const auto* rec =
        partOne.GetEspm().GetBrowser().LookupById(entry.global).rec;
      facts.is_glob = rec && rec->GetType() == "GLOB";
      facts.constant = rec && (rec->GetFlags() & kGlobalConstantFlag) != 0;
    }
    facts.player_listed =
      std::find(watch.begin(), watch.end(), entry.global) != watch.end();
    const uint8_t code = skymp::rules::world_global_entry(facts);
    if (code != 0) {
      ++refused[std::string(skymp::rules::world_global_code_name(code))];
      continue;
    }
    accepted.push_back({ entry.global, entry.value });
  }

  // the journal's record by form id; an entry whose plugin this load order
  // lacks stays as it is
  const auto& files = partOne.worldState.espmFiles;
  auto globals = partOne.GetWorldGlobals();
  std::vector<skymp::rules::WorldGlobalValue> record;
  for (const auto& global : globals) {
    try {
      record.push_back({ global.global.ToFormId(files), global.value });
    } catch (const std::exception&) {
    }
  }
  const auto merged = skymp::rules::world_globals_merge(
    rust::Slice<const skymp::rules::WorldGlobalValue>(record.data(),
                                                      record.size()),
    rust::Slice<const skymp::rules::WorldGlobalValue>(accepted.data(),
                                                      accepted.size()));
  WorldGlobalMessage relay;
  relay.epoch = msg.epoch;
  relay.served = false;
  for (const auto& moved : merged.changed) {
    FormDesc desc;
    try {
      desc = FormDesc::FromFormId(moved.global, files);
    } catch (const std::exception&) {
      continue;
    }
    auto it = std::find_if(globals.begin(), globals.end(),
                           [&](const auto& g) { return g.global == desc; });
    if (it == globals.end()) {
      globals.push_back({ desc, moved.value });
    } else {
      it->value = moved.value;
    }
    relay.entries.push_back({ moved.global, moved.value });
  }
  size_t relayed = 0;
  if (!relay.entries.empty()) {
    partOne.SetWorldGlobals(std::move(globals));
    for (size_t i = 0, n = partOne.serverState.maxConnectedId; i <= n; ++i) {
      const auto userId = static_cast<Networking::UserId>(i);
      if (userId == rawMsgData.userId ||
          !partOne.serverState.ActorByUser(userId)) {
        continue;
      }
      partOne.GetSendTarget().Send(userId, relay, true);
      ++relayed;
    }
  }
  std::string refusals;
  for (const auto& [name, count] : refused) {
    refusals += fmt::format(", {} x{}", name, count);
  }
  spdlog::info("[verb:world-globals] {:x} reports {} global(s) at epoch {}: "
               "{} recorded, relayed to {} game(s){}",
               reporter->GetFormId(), msg.entries.size(), msg.epoch,
               relay.entries.size(), relayed, refusals);
}

namespace {
// ADR-068 rung 5: ScriptVariables 81's rows (wire-rules
// script_variables through the bridge) and the change forms' records
skymp::rules::ScriptVarRow ScriptVarRowOf(
  const MpChangeFormREFR::ScriptVariable& v, bool own)
{
  skymp::rules::ScriptVarRow row{};
  row.short_id = v.form.shortFormId;
  row.file = rust::String(v.form.file);
  row.script = rust::String(v.script);
  row.var = rust::String(v.var);
  row.own = own;
  row.k = static_cast<uint8_t>(v.k);
  row.i = v.i.value_or(0);
  row.f = v.f.value_or(0.f);
  row.b = v.b.value_or(false);
  row.seq = v.seq;
  return row;
}

std::vector<skymp::rules::ScriptVarRow> ScriptVarRows(
  const std::vector<MpChangeFormREFR::ScriptVariable>& record, bool own)
{
  std::vector<skymp::rules::ScriptVarRow> rows;
  rows.reserve(record.size());
  for (const auto& v : record) {
    rows.push_back(ScriptVarRowOf(v, own));
  }
  return rows;
}

template <class Rows>
std::vector<MpChangeFormREFR::ScriptVariable> ScriptVariablesOf(
  const Rows& rows)
{
  std::vector<MpChangeFormREFR::ScriptVariable> record;
  record.reserve(rows.size());
  for (const auto& row : rows) {
    MpChangeFormREFR::ScriptVariable v;
    v.form = FormDesc(row.short_id, std::string(row.file));
    v.script = std::string(row.script);
    v.var = std::string(row.var);
    v.k = row.k;
    if (row.k == 3) {
      v.i = row.i;
    } else if (row.k == 4) {
      v.f = row.f;
    } else if (row.k == 5) {
      v.b = row.b;
    }
    v.seq = row.seq;
    record.push_back(std::move(v));
  }
  return record;
}

// a recorded row as the message's entry, its form in this load order
ScriptVariablesMessage::Entry EntryOfRow(const skymp::rules::ScriptVarRow& row,
                                         uint32_t formId)
{
  ScriptVariablesMessage::Entry e;
  e.form = formId;
  e.script = std::string(row.script);
  e.var = std::string(row.var);
  e.own = row.own;
  e.k = row.k;
  if (row.k == 3) {
    e.i = row.i;
  } else if (row.k == 4) {
    e.f = row.f;
  } else if (row.k == 5) {
    e.b = row.b;
  }
  e.seq = row.seq;
  return e;
}

// the wire's cap on one message's keys and its entries (wire-schema
// cap::SCRIPT_VARIABLES)
constexpr size_t kScriptVariablesPerMessage = 256;

// the two reserved names of a form's game-time registration (the
// platform's kGameTimeHours and kGameTimeRepeat), compared without case as
// the platform compares them
bool IsGameTimeName(const std::string& var)
{
  const auto same = [&](const char* name) {
    const std::string n(name);
    return var.size() == n.size() &&
      std::equal(var.begin(), var.end(), n.begin(), [](char a, char b) {
             return std::tolower(static_cast<unsigned char>(a)) ==
               std::tolower(static_cast<unsigned char>(b));
           });
  };
  return same("<OnUpdateGameTime>") || same("<OnUpdateGameTime:repeat>");
}

// the served entries in messages of at most kScriptVariablesPerMessage, in
// order, a form's two registration entries side by side and never split
// across two messages (the client reads them as one registration)
std::vector<std::vector<ScriptVariablesMessage::Entry>> ServedChunks(
  std::vector<ScriptVariablesMessage::Entry> entries)
{
  std::vector<ScriptVariablesMessage::Entry> ordered;
  ordered.reserve(entries.size());
  std::vector<bool> placed(entries.size(), false);
  for (size_t i = 0; i < entries.size(); ++i) {
    if (placed[i]) {
      continue;
    }
    placed[i] = true;
    ordered.push_back(entries[i]);
    if (!IsGameTimeName(entries[i].var)) {
      continue;
    }
    for (size_t j = i + 1; j < entries.size(); ++j) {
      if (!placed[j] && entries[j].form == entries[i].form &&
          IsGameTimeName(entries[j].var)) {
        placed[j] = true;
        ordered.push_back(entries[j]);
        break;
      }
    }
  }
  std::vector<std::vector<ScriptVariablesMessage::Entry>> chunks;
  for (size_t i = 0; i < ordered.size(); ++i) {
    const bool pairStarts = IsGameTimeName(ordered[i].var) &&
      i + 1 < ordered.size() && ordered[i + 1].form == ordered[i].form &&
      IsGameTimeName(ordered[i + 1].var);
    const size_t room = pairStarts ? 2 : 1;
    if (chunks.empty() ||
        chunks.back().size() + room > kScriptVariablesPerMessage) {
      chunks.emplace_back();
    }
    chunks.back().push_back(ordered[i]);
    if (pairStarts) {
      chunks.back().push_back(ordered[++i]);
    }
  }
  return chunks;
}
}

// ADR-068 rung 5 (ScriptVariables 81; docs/
// rung 5's quests): a seat's
// report of the condition-read variables its game changed. Any seat may
// report (a topic info's fragment runs on the talking seat alone): each
// entry is judged by wire-rules script_variables against its record, the
// journal's for a world key, the reporter's own player's change form for
// one flagged own (the player cut: a player-class quest's key, its scalar
// variables and its game-time registration). A world key's write is
// recorded as the latest by the server's order with the key's next
// sequence and relayed at once to every other seat (served false); an own
// key's is recorded on the player's change form and relayed to nobody. An
// equal value folds. R2: the reporting engine's value, recorded, never
// judged. Refusals by name: E_SCRIPTVAR_UNLISTED, _PLAYER, _KIND, _FULL, one
// line a minute per seat and code, every report's counts in its line.
void ActionListener::OnScriptVariables(const RawMessageData& rawMsgData,
                                       const ScriptVariablesMessage& msg)
{
  MpActor* reporter = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!reporter) {
    return;
  }
  if (!msg.watch.empty() || msg.served) {
    return spdlog::info("ScriptVariables: user {} actor {:x} report refused "
                        "(the watch and the served record are the server's)",
                        rawMsgData.userId, reporter->GetFormId());
  }
  auto& rules = partOne.GetScriptVariableRules();
  const auto& files = partOne.worldState.espmFiles;
  ScriptVariablesMessage relay;
  relay.served = false;
  size_t ownRecorded = 0;
  size_t folded = 0;
  std::map<std::string, size_t> refused;
  // the entries whose forms this load order names, judged whole in one
  // bridge call, each against its record as
  // the entries before it left it
  std::vector<skymp::rules::ScriptVarRow> rows;
  std::vector<size_t> rowEntry;
  rows.reserve(msg.entries.size());
  rowEntry.reserve(msg.entries.size());
  for (size_t i = 0; i < msg.entries.size(); ++i) {
    const auto& entry = msg.entries[i];
    skymp::rules::ScriptVarRow row{};
    try {
      const FormDesc form = FormDesc::FromFormId(entry.form, files);
      row.short_id = form.shortFormId;
      row.file = rust::String(form.file);
    } catch (const std::exception&) {
      ++refused["E_SCRIPTVAR_UNLISTED"]; // no plugin of this load order
      continue;
    }
    row.script = rust::String(entry.script);
    row.var = rust::String(entry.var);
    row.own = entry.own;
    row.k = static_cast<uint8_t>(entry.k);
    row.i = entry.i.value_or(0);
    row.f = entry.f.value_or(0.f);
    row.b = entry.b.value_or(false);
    row.seq = 0;
    rows.push_back(std::move(row));
    rowEntry.push_back(i);
  }
  const auto world = ScriptVarRows(partOne.GetScriptVariables(), false);
  const auto own = ScriptVarRows(reporter->GetScriptVariables(), true);
  const auto report = rules.script_variables_report(
    rust::Slice<const skymp::rules::ScriptVarRow>(world.data(), world.size()),
    rust::Slice<const skymp::rules::ScriptVarRow>(own.data(), own.size()),
    rust::Slice<const skymp::rules::ScriptVarRow>(rows.data(), rows.size()));
  for (size_t r = 0; r < rows.size() && r < report.verdicts.size(); ++r) {
    const auto& verdict = report.verdicts[r];
    const auto& entry = msg.entries[rowEntry[r]];
    if (verdict.code == 1) {
      ++folded;
      continue;
    }
    if (verdict.code != 0) {
      const std::string name(verdict.name);
      ++refused[name];
      uint32_t since = 0;
      if (QuestLineDue(questLines, reporter->GetFormId(), name, since)) {
        spdlog::info("{}: {:x} reports script variable {:x} {}.{}: {}; "
                     "refused, {} since the last line",
                     name, reporter->GetFormId(), entry.form, entry.script,
                     entry.var, std::string(verdict.why), since);
      }
      continue;
    }
    if (entry.own) {
      ++ownRecorded;
      continue;
    }
    auto out = entry;
    out.seq = r < report.seqs.size() ? report.seqs[r] : 0;
    relay.entries.push_back(std::move(out));
  }
  if (ownRecorded > 0) {
    reporter->SetScriptVariables(ScriptVariablesOf(report.own));
  }
  size_t relayed = 0;
  if (!relay.entries.empty()) {
    partOne.SetScriptVariables(ScriptVariablesOf(report.world));
    for (size_t i = 0, n = partOne.serverState.maxConnectedId; i <= n; ++i) {
      const auto userId = static_cast<Networking::UserId>(i);
      if (userId == rawMsgData.userId ||
          !partOne.serverState.ActorByUser(userId)) {
        continue;
      }
      partOne.GetSendTarget().Send(userId, relay, true);
      ++relayed;
    }
  }
  std::string refusals;
  for (const auto& [name, count] : refused) {
    refusals += fmt::format(", {} x{}", name, count);
  }
  spdlog::info("[verb:quest-stage] {:x} reports {} script variable(s): {} "
               "recorded, {} of its own, {} folded, relayed to {} game(s){}",
               reporter->GetFormId(), msg.entries.size(), relay.entries.size(),
               ownRecorded, folded, relayed, refusals);
}

void ActionListener::SendScriptVariables(MpActor& actor)
{
  auto& rules = partOne.GetScriptVariableRules();
  const auto& files = partOne.worldState.espmFiles;
  std::vector<ScriptVariablesMessage::Key> watch;
  size_t ownWatched = 0;
  for (const auto& key : rules.script_variables_watch()) {
    ScriptVariablesMessage::Key k;
    try {
      k.form = FormDesc(key.short_id, std::string(key.file)).ToFormId(files);
    } catch (const std::exception&) {
      continue; // a listed key whose plugin this load order lacks
    }
    k.script = std::string(key.script);
    k.var = std::string(key.var);
    k.own = key.own;
    ownWatched += key.own ? 1 : 0;
    watch.push_back(std::move(k));
  }
  const auto served = [&](const std::vector<skymp::rules::ScriptVarRow>& rows,
                          bool own) {
    std::vector<ScriptVariablesMessage::Entry> entries;
    for (const auto& row : rules.script_variables_at_login(
           rust::Slice<const skymp::rules::ScriptVarRow>(rows.data(),
                                                         rows.size()),
           own)) {
      try {
        entries.push_back(EntryOfRow(
          row, FormDesc(row.short_id, std::string(row.file)).ToFormId(files)));
      } catch (const std::exception&) {
        // a recorded key whose plugin this load order lacks
      }
    }
    return entries;
  };
  const auto world =
    served(ScriptVarRows(partOne.GetScriptVariables(), false), false);
  const auto own =
    served(ScriptVarRows(actor.GetScriptVariables(), true), true);
  if (watch.empty() && world.empty() && own.empty()) {
    return;
  }
  size_t messages = 0;
  for (size_t at = 0; at < watch.size(); at += kScriptVariablesPerMessage) {
    ScriptVariablesMessage message;
    message.served = true;
    const size_t end = std::min(watch.size(), at + kScriptVariablesPerMessage);
    message.watch.assign(watch.begin() + at, watch.begin() + end);
    actor.SendToUser(message, true);
    ++messages;
  }
  for (const auto* half : { &world, &own }) {
    for (auto& chunk : ServedChunks(*half)) {
      ScriptVariablesMessage message;
      message.served = true;
      message.entries = std::move(chunk);
      actor.SendToUser(message, true);
      ++messages;
    }
  }
  spdlog::info("[verb:quest-stage] script variables served to {:x} after its "
               "login: {} key(s) to watch ({} its own), {} world value(s), {} "
               "of its own, in {} message(s)",
               actor.GetFormId(), watch.size(), ownWatched, world.size(),
               own.size(), messages);
}

// The world's kept writes to forms nobody owns, each run on the player's
// game as the native its script called, in the order they were made, once
// its world is up (the first movement after a login, with its map markers)
void ActionListener::SendWorldForms(MpActor& actor)
{
  size_t served = 0;
  for (const auto& write : WorldFormsOf(partOne)) {
    const auto [cls, fn] = WorldFormNative(write.call);
    if (!cls || write.form == 0) {
      continue;
    }
    SpSnippet(cls, fn, WorldFormArgs(write), write.form).Serve(&actor);
    ++served;
  }
  if (served > 0) {
    spdlog::info("[verb:scripts] {} write(s) to forms nobody owns served to "
                 "{:x} after its login",
                 served, actor.GetFormId());
  }
}

void ActionListener::SendWorldGlobals(MpActor& actor)
{
  if (!partOne.WorldGlobalsEnabled()) {
    return;
  }
  const auto& files = partOne.worldState.espmFiles;
  std::vector<WorldGlobalMessage::Entry> entries;
  for (const auto& global : partOne.GetWorldGlobals()) {
    try {
      entries.push_back({ global.global.ToFormId(files), global.value });
    } catch (const std::exception&) {
      // a recorded global whose plugin this load order lacks
    }
  }
  if (entries.empty()) {
    return;
  }
  const uint32_t epoch = partOne.WorldStreamer().second;
  for (size_t at = 0; at < entries.size(); at += kWorldGlobalsPerMessage) {
    WorldGlobalMessage message;
    message.epoch = epoch;
    message.served = true;
    const size_t end = std::min(entries.size(), at + kWorldGlobalsPerMessage);
    message.entries.assign(entries.begin() + at, entries.begin() + end);
    actor.SendToUser(message, true);
  }
  spdlog::info("[verb:world-globals] {} world global(s) served to {:x} after "
               "its login, epoch {}",
               entries.size(), actor.GetFormId(), epoch);
}

// ADR-058 decision 2, A4, A5 and A7 of
// ADR-071 decision 2, physics rung 2's v2, ADR-071 decision 6, physics rung
// 4: a simulator's sample of a prop, an item or a
// world body (PropKindOf; E_PROP_KIND for neither). Since rung 4 a world
// body's sample may carry bones, the poses of its parts in its seat's walk
// order, and an item's may not (E_PROP_KIND: its body is one part); more
// bones than the wire's cap (kPropBonesMax) or a value that is not a number,
// the sample's or a bone's, is refused (E_PROP_RANGE) before any arithmetic
// on it. The bones are relayed and never recorded or budgeted (DEF-4c):
// the record keeps the sample's pos and rot, the root's (a hinged sign's
// anchor), and the rule judges those alone. A world body joins the stream
// by any touch or by its host's own wake (DEF-4a: the epoch-0 refusal of
// a world body retires, so a resting one the host's engine
// moved is A7's
// Woken, as an item is).
// The record takes a sample by the rule (wire-rules props): never at a point
// in no cell (E_PROP_OUTSIDE) nor for a resting prop in a cell nobody hosts
// (E_PROP_FROZEN) nor a wake from a game that unloaded the cell
// (E_PROP_AWAY); then by its epoch first (one below the prop's E_PROP_STALE,
// above it E_PROP_FUTURE, ADR-066 decision 4), then from the prop's owner
// alone at that epoch (the toucher while awake or held, else the host of the
// cell the RECORD stands in; E_PROP_NOT_OWNER), then in order (a sequence not
// newer than the last at the epoch is Late: dropped and counted, with no line
// and no answer), then within the step budget, refilled by the owner's clock
// bounded by the server's (E_PROP_STEP for an awake sample past it), a
// world body within kWorldBodyTether of its game-file position (E_PROP_FAR),
// landing in the cell the sample's position
// names in the prop's own world or cell (assuming a prop never changes
// world or interior by physics, so the record's worldOrCell stands; a kick
// through a load door is a later read); the same bytes then go to the prop's
// other listeners, unreliable while awake and reliable at sleep (the
// record's final sample). The write is the movement path's
// (OnUpdateMovement's SetPos and SetAngle): saved from time to time while
// the body moves, at once when it rests. Every asleep sample returns the
// prop to the cell's host at once with the word (player 0) to every listener
// (A4), the host's own and a holder's included; one past the step budget is
// clamped (the record moves the budget's distance toward it, every other
// listener hears that rest re-encoded, its bones moved rigidly with it,
// DEF-4g, and the sender hears the record), so every seat ends at one
// record; the host's own wake of a resting prop is a word naming it by id
// (A7), and a wake from a game that is no listener of the prop is refused
// (E_PROP_UNSEEN). A refused sample (stale, future, not the owner's, past the
// step budget, outside, frozen) is answered with the current word and the
// record, once per prop per second per seat, so a
// divergent word and copy heal (A5; ADR-071 decision 6), but for the live
// owner's own stale sample, whose word is on its way and whose body is ahead
// of the record. Refusals are logged once per 10 s per seat, with the seat's
// refused claims (PropRefusalLineDue).
void ActionListener::OnPropTransform(const RawMessageData& rawMsgData,
                                     const PropTransformMessage& msg)
{
  MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!myActor) {
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  const auto refuse = [&](const char* code, const char* why) {
    partOne.serverState.CountStream(
      rawMsgData.userId, static_cast<uint8_t>(MsgType::PropTransform), false);
    if (PropRefusalLineDue(partOne.serverState, rawMsgData.userId, now)) {
      spdlog::warn("[verb:prop-physics] {}: {:x} moves prop {:x}; {}", code,
                   myActor->GetFormId(), msg.refr, why);
    }
  };
  const auto& form = partOne.worldState.LookupFormByIdNoLoad(msg.refr);
  MpObjectReference* prop = form ? form->AsObjectReference() : nullptr;
  if (!prop) {
    return refuse("E_PROP_UNKNOWN", "no such reference");
  }
  // physics rung 4: a world body's samples are judged as an
  // item's from its first, its host's own wake included (DEF-4a); rung 5's
  // body (a dead NPC's ragdoll) as a world body's, with no tether
  const PropKind kind = PropKindOf(*prop);
  if (kind == PropKind::None) {
    return refuse("E_PROP_KIND",
                  "neither an item, a world body nor an NPC's or a player's "
                  "body");
  }
  // physics rung 2's bones: the parts of a body of several, a world body's
  // since rung 4 and a dead actor's at rung 5; an item's body is
  // one part, so its sample with bones moves nothing and reaches nobody
  // a player's body streams from its own game alone, as it is claimed: the
  // cell's host, the owner of a prop with no live row, takes no other
  // player's body; a gripper's granted
  // hold (OnPropClaim's touch 1) is the live row that
  // lets its samples through, until its rest returns the body
  if (kind == PropKind::LiveBody && prop != myActor &&
      partOne.PropLiveOwner(*prop) != myActor->GetFormId()) {
    const auto* propActor = prop->AsActor();
    if (propActor && propActor->GetUserId() != Networking::InvalidUserId) {
      return refuse("E_PROP_KIND",
                    "a player's body, which its own game simulates (ADR-063)");
    }
  }
  if (!msg.bones.empty() && kind == PropKind::Item) {
    return refuse("E_PROP_KIND",
                  "a sample with bones on an item, whose body is one part");
  }
  // DEF-4h: the Rust edge caps the bones at decode (wire-schema
  // cap::PROP_BONES); the legacy path's JSON is held to the same cap here
  if (msg.bones.size() > kPropBonesMax) {
    return refuse("E_PROP_RANGE", "more bones than the wire carries");
  }
  // the Rust edge refuses a non-finite transform (wire-validate); the legacy
  // path parses JSON, where 1e999 reads as infinity, so the check stands
  // here too before any arithmetic on it or any message built from it, each
  // bone's pose among it (DEF-4h)
  for (int i = 0; i < 3; ++i) {
    if (!std::isfinite(msg.pos[i]) || !std::isfinite(msg.rot[i]) ||
        !std::isfinite(msg.lin[i]) || !std::isfinite(msg.ang[i])) {
      return refuse("E_PROP_RANGE", "a transform that is not a number");
    }
  }
  for (const auto& bone : msg.bones) {
    const bool finite =
      std::all_of(bone.pos.begin(), bone.pos.end(),
                  [](float v) { return std::isfinite(v); }) &&
      std::all_of(bone.quat.begin(), bone.quat.end(),
                  [](float v) { return std::isfinite(v); });
    if (!finite) {
      return refuse("E_PROP_RANGE", "a transform that is not a number");
    }
  }
  const NiPoint3 pos{ msg.pos[0], msg.pos[1], msg.pos[2] };
  const NiPoint3 rot{ msg.rot[0], msg.rot[1], msg.rot[2] };
  // a world body's
  // sample lands within kWorldBodyTether of the body's game-file position
  // (its REFR record's, PlacementOfRecord), whoever owns it, before the rule
  // judges or spends anything; one with no game-file placement (no REFR
  // record of the load order) has nothing to be held to and takes no sample
  // (a server-made reference is no world body at all, DEF-4e)
  if (kind == PropKind::WorldBody) {
    const auto placement =
      PlacementOfRecord(partOne.worldState, prop->GetFormId());
    if (!placement) {
      return refuse("E_PROP_FAR", "a world body with no game-file position");
    }
    if ((pos - placement->pos).Length() > kWorldBodyTether) {
      return refuse("E_PROP_FAR",
                    "farther from its game-file position than the tether "
                    "allows");
    }
  }
  // a sender with no live row of its own (a host's wake, a non-owner) is a
  // listener of the prop or has no copy to stream; a live owner's own stream
  // passes wherever its samples land (the record follows them)
  if (partOne.PropLiveOwner(*prop) != myActor->GetFormId() &&
      !IsPropListener(*prop, *myActor)) {
    return refuse("E_PROP_UNSEEN",
                  "the sender is no listener of the prop and streams no live "
                  "row of its own");
  }
  const uint32_t worldOrCell =
    prop->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles);
  const auto cell = partOne.worldState.CellOf(worldOrCell, pos);
  const auto recordCell = partOne.worldState.CellOf(*prop);
  const float moved = (pos - prop->GetPos()).Length();
  const auto outcome = partOne.PropTransform(
    *myActor, *prop, cell.value_or(0), recordCell.value_or(0), msg.epoch,
    msg.seq, msg.tMs, msg.asleep, msg.held, moved);
  // the record takes the sample and the bytes go to the other listeners
  const auto applyAndRelay = [&]() -> size_t {
    const auto mode =
      msg.asleep ? SetPosMode::Other : SetPosMode::CalledByUpdateMovement;
    prop->SetPos(pos, mode);
    prop->SetAngle(rot, mode);
    // the prop's owner, whose engine runs what it lands on (a pressure
    // plate's trigger), wherever its player stands, and its other listeners
    const size_t sent = prop
                          ->SendToOwnerAndActorListeners(
                            myActor, true,
                            [&](MpActor& to, bool) {
                              partOne.GetSendTarget().Send(
                                to.GetUserId(), rawMsgData.unparsed,
                                rawMsgData.unparsedLength, msg.asleep);
                            })
                          .sent;
    partOne.serverState.CountStream(
      rawMsgData.userId, static_cast<uint8_t>(MsgType::PropTransform), true);
    return sent;
  };
  switch (outcome.verdict) {
    case PartOne::PropTransformVerdict::Accepted: {
      const auto sent = applyAndRelay();
      spdlog::trace(
        "[verb:prop-physics] prop {:x} by {:x} at ({:.0f}, {:.0f}, "
        "{:.0f}){} in cell {:x}; relayed to {} listener(s)",
        prop->GetFormId(), myActor->GetFormId(), pos.x, pos.y, pos.z,
        msg.asleep ? ", asleep" : "", cell.value_or(0), sent);
      break;
    }
    case PartOne::PropTransformVerdict::Returned: {
      // A4: ownership returns to the host only at rest on the owner's
      // screen, by the owner's own final sample, and the return is a word
      // (player 0, the host by default), never a timer's silent lapse
      // (a blasted prop's owner refused while it still flew);
      // a holder's rest ends its hold here too (a held body never
      // rests on the wire)
      const auto sent = applyAndRelay();
      const auto told =
        partOne.SendPropOwnerWord(prop->GetFormId(), 0, outcome.epoch);
      spdlog::info("[verb:prop-physics] prop {:x} rests on {:x}'s screen at "
                   "({:.0f}, {:.0f}, {:.0f}): the host's again at epoch {}; "
                   "the sample relayed to {} listener(s), the word to {}",
                   prop->GetFormId(), myActor->GetFormId(), pos.x, pos.y,
                   pos.z, outcome.epoch, sent, told);
      break;
    }
    case PartOne::PropTransformVerdict::NotOwner:
      refuse("E_PROP_NOT_OWNER", "another seat simulates it");
      // the answer: the current word and the record to the sender, once per
      // prop per second (A5; ADR-071 decision 6: a seat whose word diverged
      // hears who owns the prop and where it stands instead of streaming
      // into refusals)
      partOne.AnswerPropRecord(rawMsgData.userId, *prop);
      break;
    case PartOne::PropTransformVerdict::Clamped: {
      // ADR-071 decision 6: a live owner's rest past the step budget is
      // clamped and taken. The rule knows no position, so the record moves
      // the budget's distance from where it stands toward the sample here;
      // every other listener hears that rest re-encoded (never the sender's
      // bytes, which name the far point), relay first, as at any rest, then
      // the word; the prop is the host's again; and the sender hears the
      // record, unlimited (one clamp an epoch, the outcome of its own rest,
      // not a refusal's answer), so every seat ends at one record. Rung 1's
      // RestRefused left the record standing and the sender's copy apart
      const NiPoint3 from = prop->GetPos();
      const NiPoint3 toward = pos - from;
      const float length = toward.Length();
      NiPoint3 rest = from;
      if (std::isfinite(length) && length > 0.f) {
        rest = from + toward * (outcome.allowed / length);
      }
      prop->SetPos(rest, SetPosMode::Other);
      prop->SetAngle(rot, SetPosMode::Other);
      PropTransformMessage relay = msg;
      relay.pos = { rest.x, rest.y, rest.z };
      // physics rung 4 (DEF-4g): a world body's parts move rigidly with the
      // record, each bone shifted by the clamp's own delta, so every bone
      // stays where it stood from the root (within the edge's 512, which the
      // outbound validator holds, wire-validate lib.rs:83 and validate_server;
      // how often a clamped rest would otherwise miss it is not measured)
      const NiPoint3 shift = rest - pos;
      for (auto& bone : relay.bones) {
        bone.pos = { bone.pos[0] + shift.x, bone.pos[1] + shift.y,
                     bone.pos[2] + shift.z };
      }
      const size_t sent =
        prop
          ->SendToOwnerAndActorListeners(
            myActor, true,
            [&](MpActor& to, bool) { to.SendToUser(relay, true); })
          .sent;
      partOne.serverState.CountStream(
        rawMsgData.userId, static_cast<uint8_t>(MsgType::PropTransform), true);
      const auto told =
        partOne.SendPropOwnerWord(prop->GetFormId(), 0, outcome.epoch);
      partOne.SendPropRecord(rawMsgData.userId, *prop);
      spdlog::info("[verb:prop-physics] prop {:x} rests on {:x}'s screen at "
                   "({:.0f}, {:.0f}, {:.0f}): the host's again at epoch {}; "
                   "the sample relayed to {} listener(s), the word to {}, "
                   "clamped from ({:.0f}, {:.0f}, {:.0f})",
                   prop->GetFormId(), myActor->GetFormId(), rest.x, rest.y,
                   rest.z, outcome.epoch, sent, told, pos.x, pos.y, pos.z);
      break;
    }
    case PartOne::PropTransformVerdict::Woken: {
      // A7: the host's own engine moved a prop that was not its live row (a
      // resting prop kicked): the row is the host's at a new epoch and every
      // listener hears the word NAMING THE HOST, so the seat that streams is
      // the seat every word names and a host change leaves it streaming
      // until its rest (a word of player 0 over a
      // row naming the host left a prop nobody simulated after a host change)
      const auto sent = applyAndRelay();
      const auto told = partOne.SendPropOwnerWord(
        prop->GetFormId(), myActor->GetFormId(), outcome.epoch);
      spdlog::info("[verb:prop-physics] prop {:x} woken by its host {:x} at "
                   "({:.0f}, {:.0f}, {:.0f}): the host's by name at epoch {}; "
                   "the sample relayed to {} listener(s), the word to {}",
                   prop->GetFormId(), myActor->GetFormId(), pos.x, pos.y,
                   pos.z, outcome.epoch, sent, told);
      break;
    }
    case PartOne::PropTransformVerdict::Outside:
      // ADR-071 decision 6's conservation: no record outside a cell, whoever
      // streams it; the sender hears where the record stands
      refuse("E_PROP_OUTSIDE", "no cell at the sample's point");
      partOne.AnswerPropRecord(rawMsgData.userId, *prop);
      break;
    case PartOne::PropTransformVerdict::Frozen:
      // the design law's freeze: an unhosted cell's resting prop stands at
      // its record until a host or a toucher takes it, and the sender's copy
      // goes back to it
      refuse("E_PROP_FROZEN", "a resting prop in a cell nobody hosts");
      partOne.AnswerPropRecord(rawMsgData.userId, *prop);
      break;
    case PartOne::PropTransformVerdict::TooFast:
      refuse("E_PROP_STEP",
             "farther from the record than the step budget allows");
      partOne.AnswerPropRecord(rawMsgData.userId, *prop);
      break;
    case PartOne::PropTransformVerdict::Away:
      // a wake by an unloading host still in its grace: refused until its load
      // report or the cell's return
      // to its reach, the record standing, and not answered (its game's 3D
      // of the prop went with the cell); a live owner's own stream passes
      refuse("E_PROP_AWAY",
             "its game unloaded the cell and has not loaded or reached it "
             "since");
      break;
    case PartOne::PropTransformVerdict::Stale:
      // ADR-066 decision 4: a sample of an earlier tenure (an old owner's in
      // flight, a woken host's sent before its wake's word reached it) is
      // never read as a pass or a move. Its sender hears the word and the
      // record, unless it is the prop's live owner itself (a woken host, a
      // grabber whose grant is on its way): its newer word is already on the
      // reliable channel and the record lags the body it simulates, which
      // the answer would only rewind, so a record answer is always a place
      // its receiver puts its copy
      refuse("E_PROP_STALE",
             "an epoch below the prop's: a sample of an earlier tenure");
      if (partOne.PropLiveOwner(*prop) != myActor->GetFormId()) {
        partOne.AnswerPropRecord(rawMsgData.userId, *prop);
      }
      break;
    case PartOne::PropTransformVerdict::Future:
      refuse("E_PROP_FUTURE",
             "an epoch above the prop's, a word the server never said");
      partOne.AnswerPropRecord(rawMsgData.userId, *prop);
      break;
    case PartOne::PropTransformVerdict::Late:
      // a repeat, or an unreliable sample overtaken in flight: no fault, so
      // counted with no line and no answer
      partOne.serverState.CountStream(
        rawMsgData.userId, static_cast<uint8_t>(MsgType::PropTransform),
        false);
      break;
  }
}

void ActionListener::OnChangeForm(const RawMessageData& rawMsgData,
                                  const ChangeFormMessage& msg)
{
  MpActor* sender = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!sender) {
    spdlog::warn("ActionListener::OnChangeForm - user {} has no actor; its "
                 "record for {:x} ignored",
                 rawMsgData.userId, msg.formId);
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  // one warn line a minute per sender and form, the rest counted
  // (OnActorDeath's shape): a host reports a record at most once a frame per
  // actor, and a wrong premise would repeat it at every change
  const auto refuse = [&](const char* code, const std::string& why,
                          bool foreign) {
    static std::map<std::pair<uint32_t, uint32_t>,
                    std::pair<std::chrono::steady_clock::time_point, uint32_t>>
      refusals;
    auto& [since, count] = refusals[{ sender->GetFormId(), msg.formId }];
    ++count;
    partOne.serverState.CountStream(rawMsgData.userId,
                                    static_cast<uint8_t>(MsgType::ChangeForm),
                                    false, foreign);
    if (since.time_since_epoch().count() != 0 &&
        now - since < std::chrono::minutes(1)) {
      return;
    }
    spdlog::warn("[verb:change-form] {}: {:x} reports {:x} (type {}, flags "
                 "{:#x}, {} bytes, fnv {:08x}, epoch {}): {}; refused, {} "
                 "since the last line",
                 code, sender->GetFormId(), msg.formId, msg.formType,
                 msg.flags, msg.body.size() / 2, msg.fnv1a, msg.epoch, why,
                 count);
    since = now;
    count = 0;
  };
  // the wire refused these shapes already (wire-validate check_change_form);
  // the core keeps the two it stores by, so a record it holds is never a
  // player's or empty
  if (msg.formId == 0 || msg.formId >= 0xff000000) {
    refuse("E_CHANGEFORM_RANGE",
           "a form id of 0 or a player's: a change form names a game-file "
           "actor alone",
           false);
    return;
  }
  if (msg.body.size() < 8 || msg.body.size() % 2 != 0) {
    refuse("E_CHANGEFORM_SIZE", "a body too short for any record header",
           false);
    return;
  }
  // no load: an actor the server never held is nobody's to report
  auto& form = partOne.worldState.LookupFormByIdNoLoad(msg.formId);
  MpActor* actor = form ? form->AsActor() : nullptr;
  if (!actor) {
    refuse("E_CHANGEFORM_RANGE", "the server holds no such actor", false);
    return;
  }
  const auto cell = partOne.worldState.CellOf(*actor);
  if (!cell) {
    refuse("E_CHANGEFORM_OWNER", "the actor's cell is unknown to the server",
           true);
    return;
  }
  // physics rung 5 (ADR-071 decision 6: "ChangeForm 72 from a body's prop
  // owner"): a dead NPC's body records from the seat
  // whose stream moved it, at the prop's epoch, as well as from its cell's
  // host at the cell's. The owner sends the record before its asleep sample
  // on the one reliable ordered channel, so the row is still its own here;
  // a record after the return is the host's again
  const bool bodyOwner = actor->IsDead() &&
    partOne.PropLiveOwner(*actor) == sender->GetFormId() &&
    msg.epoch == partOne.PropEpochOf(*actor);
  // and the one writer of a body another seat's row holds live is that
  // seat: the host's own settle record of its copy is refused meanwhile
  const uint32_t bodyLiveOwner =
    actor->IsDead() ? partOne.PropLiveOwner(*actor) : 0u;
  if (bodyLiveOwner != 0 && bodyLiveOwner != sender->GetFormId()) {
    refuse("E_CHANGEFORM_OWNER",
           fmt::format("{:x} holds the body's prop row", bodyLiveOwner), true);
    return;
  }
  const auto host = partOne.GetCellHost(*cell);
  if (!bodyOwner && (!host.hosted || host.player != sender->GetFormId())) {
    refuse("E_CHANGEFORM_OWNER",
           host.hosted ? fmt::format("{:x} hosts cell {:x}, not the reporter",
                                     host.player, *cell)
                       : fmt::format("nobody hosts cell {:x}", *cell),
           true);
    return;
  }
  if (!bodyOwner && msg.epoch != host.epoch) {
    refuse("E_CHANGEFORM_EPOCH",
           fmt::format("cell {:x} stands at epoch {}, the report names {}",
                       *cell, host.epoch, msg.epoch),
           true);
    return;
  }

  ChangeFormRecord record;
  record.epoch = msg.epoch;
  record.flags = msg.flags;
  record.version = static_cast<uint8_t>(msg.version);
  record.formType = static_cast<uint8_t>(msg.formType);
  record.bodyHex = msg.body;
  record.fnv1a = msg.fnv1a;
  record.remap = msg.remap;
  record.sender = sender->GetFormId();
  record.atMs = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now().time_since_epoch())
      .count());
  actor->SetChangeFormRecord(std::move(record));
  partOne.serverState.CountStream(
    rawMsgData.userId, static_cast<uint8_t>(MsgType::ChangeForm), true);

  // the receipt to the owner: its compare baseline (amendment A)
  ChangeFormAckMessage ack;
  ack.formId = msg.formId;
  ack.fnv1a = msg.fnv1a;
  sender->SendToUser(ack, true);

  // the record at once to every other game listening to the actor (the
  // watcher present at the death); a seat that subscribes or loads the cell
  // later hears it with the create word or at the load (PartOne)
  size_t served = 0;
  for (MpActor* listener : actor->GetActorListeners()) {
    if (listener == sender ||
        partOne.serverState.UserByActor(listener) ==
          Networking::InvalidUserId) {
      continue;
    }
    actor->SendChangeFormRecordTo(*listener);
    ++served;
  }
  // one info line a minute per form with the count, the rest at debug: a
  // moving actor's host reports at every changed frame
  static std::unordered_map<
    uint32_t, std::pair<std::chrono::steady_clock::time_point, uint32_t>>
    accepted;
  auto& [since, count] = accepted[msg.formId];
  ++count;
  if (since.time_since_epoch().count() == 0 ||
      now - since >= std::chrono::minutes(1)) {
    spdlog::info("[verb:change-form] recorded {:x} from {:x}: type {}, flags "
                 "{:#x}, {} bytes, fnv {:08x}, {} remap row(s), epoch {}, "
                 "served to {} listener(s); {} record(s) since the last line",
                 msg.formId, sender->GetFormId(), msg.formType, msg.flags,
                 msg.body.size() / 2, msg.fnv1a, msg.remap.size(), msg.epoch,
                 served, count);
    since = now;
    count = 0;
  } else {
    spdlog::debug("[verb:change-form] recorded {:x} from {:x}: flags {:#x}, "
                  "{} bytes, fnv {:08x}, served to {}",
                  msg.formId, sender->GetFormId(), msg.flags,
                  msg.body.size() / 2, msg.fnv1a, served);
  }
}

void ActionListener::OnCellLoaded(const RawMessageData& rawMsgData,
                                  const CellLoadedMessage& msg)
{
  // a game's loaded set, the fact the
  // election runs on (wire-rules cells, through PartOne)
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    spdlog::warn("ActionListener::OnCellLoaded - user {} has no actor; cell "
                 "{:x} ignored",
                 rawMsgData.userId, msg.cell);
    return;
  }
  spdlog::info("ActionListener::OnCellLoaded - {:x} {} cell {:x}",
               actor->GetFormId(), msg.loaded ? "loaded" : "unloaded",
               msg.cell);
  partOne.OnCellLoaded(*actor, msg.cell, msg.loaded);
}

void ActionListener::OnActorSightings(const RawMessageData& rawMsgData,
                                      const ActorSightingsMessage& msg)
{
  MpActor* reporter = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!reporter) {
    spdlog::warn("ActionListener::OnActorSightings - user {} has no actor; "
                 "{} sighting(s) ignored",
                 rawMsgData.userId, msg.sightings.size());
    return;
  }
  // the roster's arrival itself, once in ten seconds per reporter: every
  // entry may be dropped silently (already standing where its host has it)
  static std::unordered_map<uint32_t, std::chrono::steady_clock::time_point>
    lastRosterLog;
  const auto now = std::chrono::steady_clock::now();
  auto& last = lastRosterLog[reporter->GetFormId()];
  if (last == std::chrono::steady_clock::time_point{} ||
      now - last >= std::chrono::seconds(10)) {
    last = now;
    // every id, so a resident the roster never names can be told from one
    // the server drops silently (the host's rosters
    // named the animals and not the residents, and only the first id showed)
    std::string ids;
    for (const auto& s : msg.sightings) {
      ids += fmt::format("{}{:x}", ids.empty() ? "" : " ", s.refrId);
    }
    spdlog::info(
      "ActionListener::OnActorSightings - roster from {:x}: {} "
      "sighting(s), first {:x} in {:x}; ids [{}]",
      reporter->GetFormId(), msg.sightings.size(),
      msg.sightings.empty() ? 0u : msg.sightings.front().refrId,
      msg.sightings.empty() ? 0u : msg.sightings.front().worldOrCell, ids);
  }
  for (const auto& s : msg.sightings) {
    partOne.OnActorSighting(*reporter, s.refrId, s.worldOrCell,
                            NiPoint3{ s.pos[0], s.pos[1], s.pos[2] },
                            NiPoint3{ s.rot[0], s.rot[1], s.rot[2] });
  }
}

namespace {
// ADR-048's B: the bounds a death report is
// checked within. The windows are the host's reporting lags with room: a
// hit the server numbered within kDeathHitWindow of the report, a drop of
// kDeathFallUnits in the host's samples within MpActor::kHeightWindow, an
// activation within kDeathHazardUnits of the body within
// kDeathHazardWindow. A body farther than kDeathBodyUnits from the record
// is refused (a ragdoll's flight fits; another cell does not). The fall
// bound is a plausibility floor, not the engine's damage rule (that ran on
// the host): an assumption, not a read of the drop the engine
// kills at.
constexpr auto kDeathHitWindow = std::chrono::milliseconds(3000);
constexpr auto kDeathHazardWindow = std::chrono::milliseconds(5000);
// a trap stays deadly
// after its report (a swinging blade's loop, a pool's burn over its stages),
// and since ADR-068 a family pair is fired on every seat and never
// reported, so a trap's evidence is its trigger's own firing, the trigger's
// activation children, a host's linked report or a destruction record, kept
// this long (UNMEASURED; 47's blade kill came 17.8 s after its trigger's
// report, E_DEATH_UNCHECKED on 9bcb9)
constexpr auto kDeathTrapWindow = std::chrono::milliseconds(30000);
constexpr float kDeathFallUnits = 200.f;
constexpr float kDeathHazardUnits = 512.f;
constexpr float kDeathBodyUnits = 2048.f;

const char* DeathCauseName(uint32_t cause)
{
  switch (cause) {
    case 0:
      return "unknown";
    case 1:
      return "a fall";
    case 2:
      return "a hazard";
    case 3:
      return "a script";
    case 4:
      return "an actor's hit";
    default:
      return "a code the contract does not name";
  }
}
}

void ActionListener::NoteActivation(const MpObjectReference& target,
                                    std::chrono::steady_clock::time_point now,
                                    bool trap, uint32_t setter)
{
  constexpr size_t kActivationsKept = 256;
  recentActivations.push_back(
    RecentActivation{ now, target.GetCellOrWorld(), target.GetPos(),
                      target.GetFormId(), trap, setter });
  while (recentActivations.size() > kActivationsKept ||
         (!recentActivations.empty() &&
          now - recentActivations.front().at > kDeathTrapWindow)) {
    recentActivations.pop_front();
  }
}

// a trap's hit on an actor its simulator reports (OnScriptCall's kept
// ProcessTrapHit), kept beside the trap notes for the same kDeathTrapWindow
// and bounded as they are
void ActionListener::NoteTrapHit(const MpActor& actor, uint32_t trapId,
                                 std::chrono::steady_clock::time_point now)
{
  constexpr size_t kTrapHitsKept = 256;
  recentTrapHits.push_back(RecentTrapHit{ now, actor.GetFormId(), trapId });
  while (recentTrapHits.size() > kTrapHitsKept ||
         (!recentTrapHits.empty() &&
          now - recentTrapHits.front().at > kDeathTrapWindow)) {
    recentTrapHits.pop_front();
  }
}

std::optional<ActionListener::RecentTrapHit> ActionListener::TrapHitOn(
  const MpActor& actor, std::chrono::steady_clock::time_point now) const
{
  std::optional<RecentTrapHit> newest;
  for (const auto& hit : recentTrapHits) {
    if (hit.actorId != actor.GetFormId() || now - hit.at > kDeathTrapWindow) {
      continue;
    }
    if (!newest || hit.at > newest->at) {
      newest = hit;
    }
  }
  return newest;
}

// a trigger's own firing, and where it lands: the trigger's activation
// children and theirs (a plate's wall, a box's blades, a wire's linker and
// its rocks), the references the game files name with the trigger as their
// activate parent (WorldState::activationChildsByActivationParent, filled
// as the server loads them); two levels, bounded
void ActionListener::NoteTrapFiring(const MpObjectReference& trigger,
                                    std::chrono::steady_clock::time_point now)
{
  constexpr size_t kChildrenNoted = 32;
  NoteActivation(trigger, now, true);
  auto& children = partOne.worldState.activationChildsByActivationParent;
  std::vector<uint32_t> level{ trigger.GetFormId() };
  size_t noted = 0;
  for (int depth = 0; depth < 2 && noted < kChildrenNoted; ++depth) {
    std::vector<uint32_t> next;
    for (const uint32_t parent : level) {
      const auto it = children.find(parent);
      if (it == children.end()) {
        continue;
      }
      for (const auto& entry : it->second) {
        const uint32_t childId = entry.first;
        auto& childForm = partOne.worldState.LookupFormByIdNoLoad(childId);
        MpObjectReference* child =
          childForm ? childForm->AsObjectReference() : nullptr;
        if (!child || noted >= kChildrenNoted) {
          continue;
        }
        NoteActivation(*child, now, true);
        next.push_back(childId);
        ++noted;
      }
    }
    level = std::move(next);
  }
}

std::optional<ActionListener::RecentActivation>
ActionListener::ActivationSeenNear(
  const MpObjectReference& where, const NiPoint3& pos,
  std::chrono::steady_clock::time_point now) const
{
  std::optional<RecentActivation> newest;
  for (const auto& activation : recentActivations) {
    const auto window =
      activation.trap ? kDeathTrapWindow : kDeathHazardWindow;
    if (now - activation.at > window) {
      continue;
    }
    if (activation.cellOrWorld != where.GetCellOrWorld()) {
      continue;
    }
    if ((activation.pos - pos).Length() <= kDeathHazardUnits) {
      newest = activation;
    }
  }
  return newest;
}

void ActionListener::OnActorDeath(const RawMessageData& rawMsgData,
                                  const ActorDeathMessage& reported)
{
  // A dying actor named as its own killer is no killer: such a report is read
  // as naming none (its cause, a hit, read as unnamed), so the evidence for an
  // unnamed cause (a trap beside the body, a fall, an activation) decides it.
  ActorDeathMessage msg = reported;
  if (msg.killer != 0 && msg.killer == msg.refrId) {
    msg.killer = 0;
    if (msg.cause == 4) {
      msg.cause = 0;
    }
  }
  MpActor* reporter = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!reporter) {
    spdlog::warn("ActionListener::OnActorDeath - user {} has no actor; its "
                 "report for {:x} ignored",
                 rawMsgData.userId, msg.refrId);
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  const NiPoint3 pos{ msg.pos[0], msg.pos[1], msg.pos[2] };
  // one warn line a minute per actor, the rest counted (OnUpdateMovement's
  // refusals' shape): a host reports a death once, but a wrong premise
  // would repeat it at every death the engine deals
  const auto refuse = [&](const char* code, const std::string& why) {
    static std::unordered_map<
      uint32_t, std::pair<std::chrono::steady_clock::time_point, uint32_t>>
      refusals;
    auto& [since, count] = refusals[msg.refrId];
    ++count;
    if (since.time_since_epoch().count() != 0 &&
        now - since < std::chrono::minutes(1)) {
      return;
    }
    spdlog::warn("[verb:npc-fate] death report {}: {:x} says {:x} died of {} "
                 "(cause {}, killer {:x}) at ({:.0f}, {:.0f}, {:.0f}): {}; "
                 "refused, {} since the last line",
                 code, reporter->GetFormId(), msg.refrId,
                 DeathCauseName(msg.cause), msg.cause, msg.killer, pos.x,
                 pos.y, pos.z, why, count);
    since = now;
    count = 0;
  };
  if (!partOne.worldState.npcDeathReports) {
    refuse("E_DEATH_OFF", "npcDeathReports is false (ADR-048's A)");
    return;
  }
  // no load: an actor the server never held is nobody's to report dead
  auto& form = partOne.worldState.LookupFormByIdNoLoad(msg.refrId);
  MpActor* actor = form ? form->AsActor() : nullptr;
  if (!actor) {
    refuse("E_DEATH_NO_ACTOR", "the server holds no such actor");
    return;
  }
  if (!actor->IsFateRespawned()) {
    refuse("E_DEATH_PLAYER",
           "a player's actor: its deaths are the server's own numbers");
    return;
  }
  const uint32_t simulator = partOne.SimulatorOf(*actor);
  if (simulator != reporter->GetFormId()) {
    refuse("E_DEATH_NOT_HOST",
           fmt::format("{:x} simulates it, not the reporter", simulator));
    return;
  }
  // the host's reliable report of the death is its dead-sample stamp too,
  // already dead here or not (the hosted state's zero is sent once,
  // unreliable)
  actor->NoteHostSampledDead(reporter->GetFormId(),
                             reporter->LoginGeneration(),
                             std::chrono::steady_clock::now());
  if (actor->IsDead()) {
    // the server's own kill reached the host first, or a second report:
    // nothing to do and no warning, the race is the expected one. A command
    // on the body ends with its commander's report all the same (ADR-060;
    // the command follows its thrall): a raise its engine never stood
    // would leave the command on the corpse, and on the actor its respawn
    // stands
    const bool commandEnds =
      partOne.CommanderOf(*actor) == reporter->GetFormId();
    if (commandEnds) {
      partOne.ReleaseAnyClaim(*actor);
    }
    spdlog::info("[verb:npc-fate] death report: {:x} says {:x} died of {}; "
                 "already dead here, {}",
                 reporter->GetFormId(), msg.refrId, DeathCauseName(msg.cause),
                 commandEnds
                   ? fmt::format("its command ends, {:x} simulates it "
                                 "(ADR-060)",
                                 partOne.SimulatorOf(*actor))
                   : std::string("nothing to do"));
    return;
  }
  MpActor* killer = nullptr;
  if (msg.killer != 0) {
    auto& killerForm = partOne.worldState.LookupFormByIdNoLoad(msg.killer);
    killer = killerForm ? killerForm->AsActor() : nullptr;
  }
  // ADR-062 decision 2 and ADR-063 decision 4: a
  // host-run script's kill (cause 3) is the host's word, R2; the engine's
  // essential rule (KillEssential clears the flag before its Kill, the
  // server's base still reads it) and the body's distance to a record the
  // host itself streams are checks on the owner, not on consistency, so
  // they do not apply to it
  const bool scripted = msg.cause == 3;
  // ADR-060: a thrall's end its commander reports (cause 0) is the
  // command's end, the commander's word (R2); the essential and protected
  // rules are a check on the owner there too, so they never refuse it (a
  // protected base's thrall had no other end once its lease was gone); the
  // body's place is still checked
  const bool commandEnd =
    msg.cause == 0 && partOne.CommanderOf(*actor) == reporter->GetFormId();
  if (!scripted && !commandEnd && !actor->MayDie(killer)) {
    refuse("E_DEATH_IMMORTAL",
           "an essential or protected base (the engine's rule, "
           "MpActor::MayDie)");
    return;
  }
  const float away = (pos - actor->GetPos()).Length();
  if (!scripted && !(away <= kDeathBodyUnits)) {
    refuse("E_DEATH_FAR",
           fmt::format("the body {:.0f} units from the record (bound {:.0f})",
                       away, kDeathBodyUnits));
    return;
  }

  // the evidence: the cause named is checked against what the server saw
  const auto hitAgo = actor->HitByAgo(killer ? killer->GetFormId() : 0u, now);
  const bool hitSeen = hitAgo && *hitAgo <= kDeathHitWindow;
  const auto drop = actor->DropTo(std::min(pos.z, actor->GetPos().z), now);
  const bool fallSeen = drop && *drop >= kDeathFallUnits;
  const std::optional<RecentActivation> hazard =
    ActivationSeenNear(*actor, pos, now);
  const bool hazardSeen = hazard.has_value();
  // its host's word that a trap
  // hit this very actor within the trap window, whenever the trap was set
  // off (NoteTrapHit); read last of an unnamed cause's evidence (after the
  // place's notes and the reanimation's end), so a death today's rules
  // explain keeps their line. The trap it names is recorded as reported,
  // never checked against the body's place (R2, unvalidated)
  const std::optional<RecentTrapHit> trapHit = TrapHitOn(*actor, now);
  const auto trapHitEvidence = [&]() {
    const auto ago =
      std::chrono::duration_cast<std::chrono::milliseconds>(now - trapHit->at)
        .count();
    return fmt::format("a trap's evidence beside the body ({:x} hit it {} ms "
                       "before, its host's word)",
                       trapHit->trapId, ago);
  };
  const auto hazardEvidence = [&]() {
    const auto ago =
      std::chrono::duration_cast<std::chrono::milliseconds>(now - hazard->at)
        .count();
    if (hazard->trap) {
      return fmt::format("a trap's evidence beside the body ({:x}, {} ms "
                         "before)",
                         hazard->refId, ago);
    }
    return fmt::format("an activation beside the body ({:x}, {} ms before)",
                       hazard->refId, ago);
  };
  std::string evidence;
  switch (msg.cause) {
    case 4:
      if (!killer) {
        refuse("E_DEATH_NO_KILLER",
               "the killer named is no actor the server holds");
        return;
      }
      if (!hitSeen) {
        refuse("E_DEATH_UNCHECKED",
               fmt::format("the server saw no hit by {:x} within {} ms",
                           killer->GetFormId(), kDeathHitWindow.count()));
        return;
      }
      evidence = fmt::format("{:x} hit it {} ms before (the engine's number "
                             "outran the server's)",
                             killer->GetFormId(), hitAgo->count());
      break;
    case 1:
      if (!fallSeen) {
        refuse("E_DEATH_UNCHECKED",
               fmt::format("the host's samples show {} of a drop, {:.0f} "
                           "units needed",
                           drop ? fmt::format("{:.0f} units", *drop)
                                : std::string("nothing"),
                           kDeathFallUnits));
        return;
      }
      evidence =
        fmt::format("a drop of {:.0f} units in the host's samples", *drop);
      break;
    case 2:
      if (!hazardSeen && !trapHit) {
        refuse("E_DEATH_UNCHECKED",
               fmt::format("no activation within {:.0f} units in {} ms, nor "
                           "a trap's evidence in {} ms",
                           kDeathHazardUnits, kDeathHazardWindow.count(),
                           kDeathTrapWindow.count()));
        return;
      }
      evidence = hazardSeen ? hazardEvidence() : trapHitEvidence();
      break;
    case 0:
      if (hitSeen) {
        evidence = fmt::format("a hit the server numbered {} ms before",
                               hitAgo->count());
        // after a lethal
        // single blow the engine's deathStart names no killer and the host
        // reports cause 0 (52's gate's rest, 153601 and 160510); the
        // server's own number knows who struck, so the latest hitter it
        // recorded within the window is credited (R0: the server computes
        // the death, the report is its evidence)
        if (!killer) {
          if (const auto by = actor->LastHitBy(now, kDeathHitWindow)) {
            auto& byForm = partOne.worldState.LookupFormByIdNoLoad(*by);
            killer = byForm ? byForm->AsActor() : nullptr;
            if (killer) {
              evidence += fmt::format(", the killer {:x} credited from the "
                                      "server's own number",
                                      killer->GetFormId());
            }
          }
        }
      } else if (fallSeen) {
        evidence =
          fmt::format("a drop of {:.0f} units in the host's samples", *drop);
      } else if (hazardSeen) {
        evidence = hazardEvidence();
        // ADR-048's B: the trap's setter, its cause actor, is the killer
        if (!killer && hazard->trap && hazard->setter) {
          auto& setterForm =
            partOne.worldState.LookupFormByIdNoLoad(hazard->setter);
          killer = setterForm ? setterForm->AsActor() : nullptr;
          if (killer) {
            evidence += fmt::format(", the killer {:x} credited as the "
                                    "trap's setter",
                                    killer->GetFormId());
          }
        }
      } else if (partOne.CommanderOf(*actor) == reporter->GetFormId()) {
        // ADR-060: a
        // commanded thrall dies when its commander's engine ends the effect,
        // on that engine's own timer (dual casting, perks, the spell's
        // level), which no window of the server's bounds; its commander's
        // report of the death is the effect's end, at any time (R2,
        // recorded: the thrall is the commander's, ADR-063)
        evidence = "the command's end: its commander's engine ended the "
                   "effect (ADR-060)";
      } else if (const auto stoodUp = actor->HostStoodUpAgo(now); stoodUp &&
                 actor->ReanimateAcceptedAgo(now) &&
                 stoodUp->count() <=
                   static_cast<int64_t>(MpActor::kReanimatedEndMs)) {
        // a reanimated body
        // dies again when its spell ends, the engine's own death with no hit,
        // drop or activation behind it; the server stood this body up on its
        // host's sample after an accepted reanimate, so the host's report
        // within the reanimation's span is the spell's end
        evidence = fmt::format("the reanimation's end: its host's engine "
                               "stood it up {} s ago after an accepted "
                               "reanimate",
                               stoodUp->count() / 1000);
      } else if (trapHit) {
        // the last evidence read: a death every earlier rule
        // explains keeps its line, the reanimation's end among them
        evidence = trapHitEvidence();
      } else {
        refuse("E_DEATH_UNCHECKED",
               "no hit, drop, activation or trap hit the server saw");
        return;
      }
      break;
    case 3:
      // ADR-062 decision 2: a host-run script's Kill, reported by the
      // host whose engine ran it (the platform's hook on Actor.Kill marks
      // the actor, DeathReportService names cause 3 within its window), is
      // the host's word, R2 (recorded, not
      // validated); before ADR-062 it was refused as the server's to run,
      // and the server's own scripted kills stay its
      // own
      evidence = "a host-run script's kill (ADR-062, R2, unvalidated)";
      if (killer) {
        evidence += fmt::format(", the killer {:x} the script named",
                                killer->GetFormId());
      }
      break;
    default:
      refuse("E_DEATH_CAUSE", "a cause the contract does not name");
      return;
  }
  spdlog::info("[verb:npc-fate] death report: {:x} died of {} at ({:.0f}, "
               "{:.0f}, {:.0f}), host {:x}, killer {:x}: {}; the server "
               "records the death",
               msg.refrId, DeathCauseName(msg.cause), pos.x, pos.y, pos.z,
               reporter->GetFormId(), killer ? killer->GetFormId() : 0u,
               evidence);
  actor->Kill(killer);
}

void ActionListener::SendPlayerGlobals(MpActor& actor)
{
  PlayerGlobalsMessage message;
  message.watch = partOne.PlayerGlobalsWatch();
  if (message.watch.empty()) {
    return;
  }
  for (const auto& entry :
       partOne.PlayerGlobalsAtLogin(actor.GetPlayerGlobals())) {
    try {
      message.values.push_back(
        { entry.global.ToFormId(partOne.worldState.espmFiles), entry.value });
    } catch (const std::exception&) {
      // a recorded global whose plugin this load order lacks
    }
  }
  actor.SendToUser(message, true);
  spdlog::info("PlayerGlobals: actor {:x} sent {} to watch, {} values after "
               "a login",
               actor.GetFormId(), message.watch.size(), message.values.size());
}

namespace {
// the wire's cap on the login list's player class (wire-schema
// cap::SHARED_QUESTS, the list's own)
constexpr size_t kPlayerClassPerList = 256;
}

void ActionListener::SendQuestStages(MpActor& actor)
{
  // the login's first message names the sharing mode and its list: in mode
  // list the shared quests, and nothing at all when none is
  // listed; in mode all the quests a seat never reports, the denied and,
  // while the quest scope acts, the player class (ADR-068 rung 5), sent
  // even when none is, so the seat learns the mode
  const uint8_t mode = partOne.SharedQuestsMode();
  const auto listed = partOne.SharedQuestsListed();
  if (mode == 0 && listed.empty()) {
    return;
  }
  QuestStageMessage list;
  list.mode = mode;
  for (const auto& quest : listed) {
    try {
      list.shared.push_back(quest.ToFormId(partOne.worldState.espmFiles));
    } catch (const std::exception&) {
      // a listed quest whose plugin this load order lacks
    }
  }
  if (mode == 0 && list.shared.empty()) {
    return;
  }
  // ADR-068 rung 5 (the ownership rule): the player-class quests, whose
  // scripts each seat runs for its own player (the platform admits their
  // events past its gate), named while the quest scope acts
  std::vector<uint32_t> player;
  for (const auto& quest : partOne.PlayerClassQuests()) {
    try {
      const uint32_t id = quest.ToFormId(partOne.worldState.espmFiles);
      if (player.size() < kPlayerClassPerList &&
          std::find(player.begin(), player.end(), id) == player.end()) {
        player.push_back(id);
      }
    } catch (const std::exception&) {
      // a marked quest whose plugin this load order lacks
    }
  }
  if (!player.empty()) {
    list.player = std::move(player);
  }
  actor.SendToUser(list, true);

  // ADR-068 rung 5 (the replay is a load, served true): the
  // quests recorded running ahead of the stages, so a stage's quest runs
  // when its stage applies, and those recorded stopped behind them; a quest
  // the world no longer shares (denied, the player class, off a list) or a
  // seat's churn stays unsent, as its stages do. A quest recorded stopped
  // whose stages the login replays is started ahead of them too (wire-rules
  // quest_runs at_login): the seat would start it for its first stage
  // anyway, and only a start word names the start-up stages whose fragments
  // the seat must not run again, so each quest reads start, stages, stop
  const auto sendWord = [&](const FormDesc& quest, uint32_t word) {
    QuestStageMessage message;
    try {
      message.quest = quest.ToFormId(partOne.worldState.espmFiles);
    } catch (const std::exception&) {
      return false; // a recorded quest whose plugin this load order lacks
    }
    message.stage = 0;
    message.word = word;
    message.served = true;
    StampWordStages(partOne, message);
    actor.SendToUser(message, true);
    return true;
  };
  const auto [starts, stops] = partOne.QuestRunsAtLogin();
  // a start of a quest the stops name too is a stopped quest's, for its
  // stages
  const std::set<FormDesc> stopping(stops.begin(), stops.end());
  size_t running = 0;
  size_t staged = 0;
  for (const auto& quest : starts) {
    if (!sendWord(quest, 1)) {
      continue;
    }
    if (stopping.count(quest) != 0) {
      ++staged;
    } else {
      ++running;
    }
  }
  size_t stages = 0;
  for (const auto& entry : partOne.SharedQuestsAtLogin()) {
    QuestStageMessage message;
    try {
      message.quest = entry.quest.ToFormId(partOne.worldState.espmFiles);
    } catch (const std::exception&) {
      continue; // a recorded quest whose plugin this load order lacks
    }
    message.stage = entry.stage;
    message.served = true;
    actor.SendToUser(message, true);
    ++stages;
  }
  size_t stopped = 0;
  for (const auto& quest : stops) {
    stopped += sendWord(quest, 2) ? 1 : 0;
  }
  spdlog::info("QuestStage: actor {:x} sent mode {} with {} {} quests, {} "
               "stages after a login",
               actor.GetFormId(), mode, list.shared.size(),
               mode == 0 ? "shared" : "denied", stages);
  spdlog::info("QuestStage: actor {:x} sent {} running and {} stopped "
               "quest(s) around the stages after a login, {} of the stopped "
               "started ahead of their stages",
               actor.GetFormId(), running, stopped, staged);
}

// "A for both": the server cures the
// listed spells on a player at its login and every minute after, through the
// engine's own RemoveSpell (the shrine's cure in one line), so nobody turns
// from a seat-side disease until the vampirism slice is built (its script
// turns the player
// three game days later with no server record). A spell the player's game
// does not carry is a no-op there. One info line per send.
void ActionListener::SendCures(MpActor& actor)
{
  const auto& spells = partOne.CureSpells();
  if (spells.empty()) {
    return;
  }
  const uint32_t actorId = actor.GetFormId();
  size_t sent = 0;
  for (const auto& desc : spells) {
    uint32_t formId = 0;
    try {
      formId = desc.ToFormId(partOne.worldState.espmFiles);
    } catch (const std::exception&) {
      continue; // a listed spell whose plugin this load order lacks
    }
    SendSpellSnippet(actor, "RemoveSpell", formId);
    ++sent;
  }
  if (sent == 0) {
    return;
  }
  spdlog::info("[verb:magic-effects] cure: actor {:x} told to drop {} listed "
               "spell(s)",
               actorId, sent);
  // the minute chain: one per login, the newer login's chain the one that
  // goes on (the epoch)
  const uint32_t epoch = ++cureEpochs[actorId];
  partOne.worldState.SetTimer(std::chrono::seconds(60))
    .Then([this, actorId, epoch](Viet::Void) {
      auto it = cureEpochs.find(actorId);
      if (it == cureEpochs.end() || it->second != epoch) {
        return;
      }
      const auto& form = partOne.worldState.LookupFormById(actorId);
      MpActor* target = form ? form->AsActor() : nullptr;
      if (!target ||
          partOne.serverState.UserByActor(target) ==
            Networking::InvalidUserId) {
        cureEpochs.erase(it);
        return;
      }
      // the same epoch goes on: SendCures bumps it, so the chain is one
      --it->second;
      SendCures(*target);
    });
}

void ActionListener::KillByPlayerGlobals(
  MpActor& actor, const std::vector<PlayerGlobal>& merged)
{
  if (actor.IsDead()) {
    return;
  }
  const auto lethal = partOne.LethalPlayerGlobals(merged);
  if (lethal.empty()) {
    return;
  }
  spdlog::info("PlayerGlobals: user {} actor {:x} dies by the server's "
               "word: global {} at {} reached its killAt",
               partOne.serverState.UserByActor(&actor), actor.GetFormId(),
               lethal.front().global.ToString(), lethal.front().value);
  actor.Kill(nullptr, false);
}

bool ActionListener::RecordPlayerGlobals(
  MpActor& actor, const std::vector<PlayerGlobal>& values, const char* why)
{
  const auto merged =
    PartOne::MergePlayerGlobals(actor.GetPlayerGlobals(), values);
  const bool changed = actor.SetPlayerGlobals(merged);
  PlayerGlobalsMessage message;
  message.watch = partOne.PlayerGlobalsWatch();
  for (const auto& entry : values) {
    try {
      message.values.push_back(
        { entry.global.ToFormId(partOne.worldState.espmFiles), entry.value });
    } catch (const std::exception&) {
      // a global whose plugin this load order lacks
    }
  }
  if (!message.values.empty()) {
    actor.SendToUser(message, true);
  }
  spdlog::info("PlayerGlobals: actor {:x} {}: {} values written by the "
               "server's word, {} sent to its game{}",
               actor.GetFormId(), why, values.size(), message.values.size(),
               changed ? "" : ", the record unchanged");
  KillByPlayerGlobals(actor, merged);
  return changed;
}

// the player globals' needs (816 climbing). In the
// game the Survival Mode Creation (ccQDRSSE001-SurvivalMode.esl) overrides
// 115 food records with one of Update.esm's Survival_FoodRestoreHunger
// effects (2ee1 VerySmall to 2ee4 Large) and its twelve hot soups with
// Survival_FoodRestoreCold (2ee5) too; the esl's overrides of those effects
// carry Survival_HungerRestoreEffectScript or
// Survival_FoodColdRestoreEffectScript, whose OnEffectStart lowers the need
// by a GLOB's amount (Survival_HungerRestore{VerySmall,Small,Medium,Large}
// Amount 2, 18, 220, 380; Survival_ColdRestoreMediumAmount 200) through
// Survival_NeedBase.DecrementNeed, which clamps to a floor (hunger's
// NeedMinValue 0; cold's stage 1 value 50). That script never runs on a
// seat, so the server does the arithmetic from the record: the eaten
// record's effects against server-settings.json's `survivalFood`, while the
// mode's switch (828, the toggle) is recorded on, as the effects' own
// condition on 826 (GetGlobalValue == 1) gates them in the game. The game's
// next need tick reads the written value and recomputes the stage.
void ActionListener::ApplySurvivalFood(MpActor& actor, uint32_t baseId)
{
  WorldState& worldState = partOne.worldState;
  const auto lookup = worldState.GetEspm().GetBrowser().LookupById(baseId);
  if (!lookup.rec || !(lookup.rec->GetType() == "ALCH")) {
    return;
  }
  const auto effects = MpActor::EffectsOf(&worldState, baseId);
  if (effects.empty()) {
    return;
  }
  try {
    if (espm::GetData<espm::ALCH>(baseId, &worldState).isPoison) {
      return; // on a weapon, never eaten
    }
  } catch (std::exception& e) {
    spdlog::warn("ApplySurvivalFood {:x} - {:x}: {}", actor.GetFormId(),
                 baseId, e.what());
    return;
  }
  auto& cache = worldState.GetEspmCache();
  const auto& files = worldState.espmFiles;
  // a listed global as the game holds it: the value written here, else the
  // record's (with the settings' default where the record is silent), else
  // the GLOB record's own, the game's start value
  const auto record = partOne.PlayerGlobalsAtLogin(actor.GetPlayerGlobals());
  std::vector<PlayerGlobal> written;
  const auto valueOf = [&](const FormDesc& global) -> std::optional<float> {
    for (const auto& g : written) {
      if (g.global == global) {
        return g.value;
      }
    }
    for (const auto& g : record) {
      if (g.global == global) {
        return g.value;
      }
    }
    try {
      return espm::GetData<espm::GLOB>(global.ToFormId(files), &worldState)
        .value;
    } catch (std::exception&) {
      return std::nullopt;
    }
  };
  if (const auto switchGlobal = partOne.SurvivalFoodSwitch()) {
    const auto on = valueOf(*switchGlobal);
    if (!on || *on != 1.f) {
      spdlog::debug("ApplySurvivalFood {:x} ate {:x} with the mode's switch "
                    "{} not on: nothing moves",
                    actor.GetFormId(), baseId, switchGlobal->ToString());
      return;
    }
  }
  const char* itemEditorId = lookup.rec->GetEditorId(cache);
  for (const auto& effect : effects) {
    const auto entry = partOne.SurvivalFoodOf(effect.effectId);
    if (!entry) {
      continue;
    }
    const auto before = valueOf(entry->need);
    if (!before) {
      spdlog::warn("ApplySurvivalFood {:x} ate {:x}: the need {} is in no "
                   "record and no loaded plugin",
                   actor.GetFormId(), baseId, entry->need.ToString());
      continue;
    }
    const float after = std::max(entry->floor, *before - entry->amount);
    std::string effectName = fmt::format("{:x}", effect.effectId);
    const auto effectLookup =
      worldState.GetEspm().GetBrowser().LookupById(effect.effectId);
    if (effectLookup.rec && effectLookup.rec->GetEditorId(cache)) {
      effectName = effectLookup.rec->GetEditorId(cache);
    }
    spdlog::info("[verb:player-globals] {:x} ate {:x} {} ({}): {} {} -> {}",
                 actor.GetFormId(), baseId, itemEditorId ? itemEditorId : "",
                 effectName, entry->need.ToString(), *before, after);
    if (after == *before) {
      continue; // at the floor already
    }
    bool replaced = false;
    for (auto& g : written) {
      if (g.global == entry->need) {
        g.value = after; // two effects on one need add up
        replaced = true;
      }
    }
    if (!replaced) {
      written.push_back({ entry->need, after });
    }
  }
  if (written.empty()) {
    return;
  }
  // the record holds listed globals only (wire-rules player_globals)
  if (const uint8_t refusal = partOne.CheckPlayerGlobals(written)) {
    spdlog::warn("ApplySurvivalFood {:x} ate {:x}: a need is no listed "
                 "player global ({})",
                 actor.GetFormId(), baseId, refusal);
    return;
  }
  RecordPlayerGlobals(actor, written, "ate");
}

void ActionListener::SendActorValues(MpActor& actor)
{
  const auto record = actor.GetActorValueRecord();
  if (!record) {
    return;
  }
  actor.SetActorValuesLoginPending(true);
  actor.SendActorValueRecord();
  spdlog::info("ActorValues: actor {:x} sent {} bases, level {} after a "
               "login",
               actor.GetFormId(), record->bases.size(), record->level);
}

// SkyMP's client blocks the game's own Papyrus
// events, so the script that grants a sleep's bonus never runs. The server
// grants Rested, and takes it back after its eight game hours unless a later
// sleep granted it again.
void ActionListener::GrantRested(MpActor& actor, uint64_t durationMs)
{
  const uint64_t grant = actor.NextRestedGrant();
  SendSpellSnippet(actor, "AddSpell", espm::SPEL::kRested);
  WorldState& worldState = partOne.worldState;
  const uint32_t actorId = actor.GetFormId();
  worldState.SetTimer(std::chrono::milliseconds(durationMs))
    .Then([&worldState, actorId, grant](Viet::Void) {
      const auto& form = worldState.LookupFormById(actorId);
      MpActor* target = form ? form->AsActor() : nullptr;
      if (!target || target->GetRestedGrant() != grant) {
        return;
      }
      SendSpellSnippet(*target, "RemoveSpell", espm::SPEL::kRested);
    });
}

void ActionListener::OnDropItem(const RawMessageData& rawMsgData,
                                const DropItemMessage& msg)
{
  uint32_t baseId = FormIdCasts::LongToNormal(msg.baseId);
  MpActor* ac = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!ac) {
    return spdlog::error("Unable to drop an item from user with id: {}.",
                         rawMsgData.userId);
  }

  auto worldState = ac->GetParent();
  if (!worldState) {
    return spdlog::error("No WorldState attached");
  }

  // The drop names its stack with its extras and created forms, normalized
  // as a craft report's rows are, so a brewed or enchanted item drops as the
  // record holds it; the worn flags are not the drop's
  Inventory::Entry entry(baseId, msg.count, msg);
  entry.worn_.reset();
  entry.wornLeft.reset();
  CraftService::NormalizeCreated(partOne.worldState, entry);

  ac->DropItem(baseId, entry);
}

void ActionListener::OnPlayerBowShot(const RawMessageData& rawMsgData,
                                     const PlayerBowShotMessage& msg)
{
  MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!myActor) {
    return spdlog::error("Unable to shot from user with id: {}.",
                         rawMsgData.userId);
  }
  // ADR-050: a hosted archer's
  // shot comes from its host's game under the actor's idx (the host's own
  // shot carries the host's own idx); the host rule gates it as it gates
  // every hosted report
  const bool hosted = msg.idx != myActor->GetIdx();
  MpActor* ac = hosted
    ? ActorUpdatableBy(msg.idx, rawMsgData.userId, MsgType::PlayerBowShot)
    : myActor;
  if (!ac) {
    return;
  }

  auto worldState = ac->GetParent();
  if (!worldState) {
    return;
  }

  auto ammoLookupRes =
    worldState->GetEspm().GetBrowser().LookupById(msg.ammoId);
  if (!ammoLookupRes.rec) {
    return spdlog::error("ActionListener::OnPlayerBowShot {:x} - unable to "
                         "find espm record for {:x}",
                         ac->GetFormId(), msg.ammoId);
  }

  if (ammoLookupRes.rec->GetType().ToString() != "AMMO") {
    return spdlog::error("ActionListener::OnPlayerBowShot {:x} - unable to "
                         "shot not an ammo {:x}",
                         ac->GetFormId(), msg.ammoId);
  }

  // a shot from the bow the player holds with
  // an arrow it has equipped, as the server records its equipment. The
  // record's hands are the client's last accepted report and lag it
  // (a report refused for one entry,
  // the hands a login re-dresses; 32 arrows that did nothing), so a bow or
  // an arrow the hands lack is judged by the inventory, the server's own
  // (R0): held there, the shot is plausible and accepted, said once per
  // shooter per ten seconds; absent there, refused (E_SHOT_NO_BOW,
  // E_SHOT_NO_ARROW)
  const auto worn = [&](uint32_t baseId) {
    for (auto& entry : ac->GetEquipment().inv.entries) {
      if (entry.baseId == baseId && entry.GetWorn() != Inventory::Worn::None) {
        return true;
      }
    }
    return false;
  };
  // a hosted actor's quiver is its engine's (the host's hands report lists
  // no ammo, and an NPC's arrows come from lists the server does not walk):
  // its bow is checked against the record, its ammo recorded (R2)
  const bool bowInHands = worn(msg.weaponId);
  const bool arrowInHands = hosted || worn(msg.ammoId);
  if (!bowInHands || !arrowInHands) {
    const auto& inventory = ac->GetInventory();
    if (inventory.GetItemCount(msg.weaponId) < 1) {
      return spdlog::warn("ActionListener::OnPlayerBowShot - E_SHOT_NO_BOW: "
                          "{:x} shot {:x} from {:x}, which its inventory does "
                          "not hold; refused",
                          ac->GetFormId(), msg.ammoId, msg.weaponId);
    }
    if (!hosted && inventory.GetItemCount(msg.ammoId) < 1) {
      return spdlog::warn("ActionListener::OnPlayerBowShot - E_SHOT_NO_ARROW: "
                          "{:x} shot {:x} from {:x}, an arrow its inventory "
                          "does not hold; refused",
                          ac->GetFormId(), msg.ammoId, msg.weaponId);
    }
    static std::unordered_map<uint32_t, std::chrono::steady_clock::time_point>
      lastStaleHandsLog;
    const auto now = std::chrono::steady_clock::now();
    auto& last = lastStaleHandsLog[ac->GetFormId()];
    if (last == std::chrono::steady_clock::time_point() ||
        now - last >= std::chrono::seconds(10)) {
      last = now;
      spdlog::info("ActionListener::OnPlayerBowShot - hands stale: shot from "
                   "{:x} accepted on the inventory ({:x}'s record's hands "
                   "lack {})",
                   msg.weaponId, ac->GetFormId(),
                   bowInHands       ? "the arrow"
                     : arrowInHands ? "the bow"
                                    : "the bow and the arrow");
    }
  }

  // the launch each neighbour's game replays
  // leaves from the shooter's bow, near where the server has the shooter;
  // one from farther off changes nothing, as a shot from a bow it does not
  // hold. The origin is in the frame of the cell or worldspace the shooter's
  // game held it in (worldOrCell, absent from an older client: the
  // record's), and is measured only against a recorded place in that frame:
  // a shot whose game has the shooter in another frame than the record (a
  // cell its game entered before its next movement reached the server) is
  // recorded with the disagreement logged, never refused (ADR-079)
  if (msg.hasLaunch) {
    const NiPoint3 origin(msg.originX, msg.originY, msg.originZ);
    const NiPoint3 place = ac->GetPos();
    const uint32_t recordedFrame =
      ac->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles);
    const uint32_t shotFrame = msg.worldOrCell.value_or(recordedFrame);
    const auto recordedAt = ac->LastPositionAt();
    const long long ageMs = recordedAt
      ? static_cast<long long>(
          std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - *recordedAt)
            .count())
      : -1;
    if (shotFrame != recordedFrame) {
      spdlog::warn("ActionListener::OnPlayerBowShot - E_SHOT_FRAME: {:x} "
                   "launched at ({:.0f}, {:.0f}, {:.0f}) in {:x}, while the "
                   "server has it at ({:.0f}, {:.0f}, {:.0f}) in {:x}, "
                   "recorded {} ms before; not measured, recorded (ADR-079)",
                   ac->GetFormId(), origin.x, origin.y, origin.z, shotFrame,
                   place.x, place.y, place.z, recordedFrame, ageMs);
    } else {
      const float distance = (origin - place).Length();
      if (distance > kMaxLaunchOffsetUnits) {
        return spdlog::warn(
          "ActionListener::OnPlayerBowShot - E_SHOT_ORIGIN: {:x} launched "
          "{:.0f} units from its position: at ({:.0f}, {:.0f}, {:.0f}) in "
          "{:x}, the server's place ({:.0f}, {:.0f}, {:.0f}), recorded {} ms "
          "before; refused",
          ac->GetFormId(), distance, origin.x, origin.y, origin.z, shotFrame,
          place.x, place.y, place.z, ageMs);
      }
    }
  }

  if (hosted) {
    // a hosted NPC's arrows (seen on
    // the hands pair): the engine spends none of an NPC's arrows at its
    // shot (the host's copy of the archer's body held 16 after one shot
    // while this record had spent one to 15, and the take of 16 was
    // refused E_TAKE_NOT_IN_RECORD; UESP's Ammunition: a follower given one
    // arrow of a kind shoots it without end), so the record spends none
    // either, R2 as the engine, and the body's loot is what the host sees
    spdlog::info("[verb:npc-stream] E_SHOT_QUIVER: {:x}'s shot of {:x} by "
                 "{:x} spends no record arrow (the engine spends none of an "
                 "NPC's; its quiver is recorded, never depleted)",
                 ac->GetFormId(), msg.ammoId, myActor->GetFormId());
  } else if (!ac->IsGodMode()) {
    // TGM, unlimited arrows
    ac->RemoveItem(msg.ammoId, 1, nullptr);
  }

  // the shot waits for its hit (one), and each neighbour's game draws the
  // arrow from the shooter's figure
  partOne.RecordShot(ac->GetFormId(), msg.weaponId, msg.power, ac->GetPos());
  // the engine's bow release ends its
  // shooter's concealment after the shot (ArrowReleaseHandler 42859 calls
  // DispelAlteredStates with no exception; assumed)
  EndConcealment(partOne, *ac);
  ArrowShotMessage relay;
  relay.idx = ac->GetIdx();
  relay.weaponId = msg.weaponId;
  relay.ammoId = msg.ammoId;
  relay.power = msg.power;
  relay.aimAngle = msg.aimAngle;
  relay.aimHeading = msg.aimHeading;
  relay.hasLaunch = msg.hasLaunch;
  relay.originX = msg.originX;
  relay.originY = msg.originY;
  relay.originZ = msg.originZ;
  relay.launchAngleX = msg.launchAngleX;
  relay.launchAngleZ = msg.launchAngleZ;
  // every listener with a user but the sender (OnHostedActorState's loop):
  // an offline listener's GetActorToSendTo hands a message to its host, so
  // a loop over them all would send a host near a shot one ArrowShot per NPC
  // it hosted among the shooter's listeners (one arrow drawn per hosted
  // neighbour; never seen in a lab run, which
  // shot with no hosted cell near)
  for (auto listener : ac->GetActorListeners()) {
    if (listener == myActor ||
        listener->GetUserId() == Networking::InvalidUserId) {
      continue;
    }
    listener->SendToUser(relay, true);
  }
  spdlog::info("ActionListener::OnPlayerBowShot - {:x} shot {:x} from {:x}, "
               "power {:.2f}, aim {:.3f} heading {:.3f}{}",
               ac->GetFormId(), msg.ammoId, msg.weaponId, msg.power,
               msg.aimAngle, msg.aimHeading,
               hosted ? fmt::format(", by its host {:x}", myActor->GetFormId())
                      : std::string());
}

void ActionListener::OnFinishSpSnippet(const RawMessageData& rawMsgData,
                                       const FinishSpSnippetMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    throw std::runtime_error(
      "Unable to finish SpSnippet: No Actor found for user " +
      std::to_string(rawMsgData.userId));
  }

  actor->ResolveSnippet(
    static_cast<uint32_t>(msg.snippetIdx),
    SpSnippet::VarValueFromSpSnippetReturnValue(msg.returnValue));
}

void ActionListener::OnEquip(const RawMessageData& rawMsgData,
                             const OnEquipMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    throw std::runtime_error(
      "Unable to finish SpSnippet: No Actor found for user " +
      std::to_string(rawMsgData.userId));
  }

  // A brewed potion or poison names its template and its definition; its
  // stack is the record's row of that definition, and a template is no food
  if (msg.createdBase) {
    (void)actor->OnEquipCreated(msg.baseId, *msg.createdBase);
    return;
  }

  if (actor->OnEquip(msg.baseId)) {
    ApplySurvivalFood(*actor, msg.baseId);
  }
}

void ActionListener::OnConsoleCommand(const RawMessageData& rawMsgData,
                                      const ConsoleCommandMessage& msg)
{
  MpActor* me = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (me) {
    std::vector<ConsoleCommands::Argument> consoleArgs;
    consoleArgs.resize(msg.data.args.size());
    for (size_t i = 0; i < msg.data.args.size(); i++) {
      consoleArgs[i] = ConsoleCommands::Argument(msg.data.args[i]);
    }
    ConsoleCommands::Execute(partOne, *me, msg.data.commandName, consoleArgs);
  }
}

// The sender's game skipped a script's PushActorAway onto an actor it does
// not simulate (a puppet there: skyrim-platform ScriptNatives.cpp's push
// hook) and reported it; the script keeps running on the caster's seat, and
// the push goes to the pushed actor's own simulator. Consistency alone is
// checked: the caster is the sender's own actor or one it hosts
// (E_PUSH_CASTER); the target a live actor no player owns, its host some
// other seat (E_PUSH_TARGET, E_PUSH_HOST); a hit of the caster's on the
// target that a cast of its claimed, still within the cast's window, since a
// script pushes from the effect that hit put on the target, and a hit the
// server refused puts none there (E_PUSH_NO_HIT); the two in one cell or
// worldspace within kPushReach (E_PUSH_FAR); the force bounded by the wire
// (PUSH_FORCE_MAX). Then the target's host runs
// ObjectReference.PushActorAway(target, force) with the caster's figure as
// self (an SpSnippet, DeliverSpellLanding's shape), its engine's own throw,
// which its live-body stream carries to every other screen
void ActionListener::OnPushActor(const RawMessageData& rawMsgData,
                                 const PushActorMessage& msg)
{
  constexpr float kPushReach = 10000.f;
  MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!myActor) {
    return;
  }
  auto& worldState = partOne.worldState;
  auto* caster = msg.caster == myActor->GetFormId()
    ? myActor
    : dynamic_cast<MpActor*>(worldState.LookupFormById(msg.caster).get());
  if (!caster ||
      (caster != myActor && worldState.HostOf(*caster) != myActor)) {
    spdlog::warn("[verb:push] E_PUSH_CASTER: {:x} reports a push by {:x}, "
                 "neither its own actor nor one it hosts; refused",
                 myActor->GetFormId(), msg.caster);
    return;
  }
  auto* target =
    dynamic_cast<MpActor*>(worldState.LookupFormById(msg.target).get());
  if (!target || target->IsDead() ||
      partOne.serverState.UserByActor(target) != Networking::InvalidUserId) {
    spdlog::warn("[verb:push] E_PUSH_TARGET: {:x} reports {:x} pushing "
                 "{:x}, which is no live actor or is a player's (a player's "
                 "throw is its own game's); refused",
                 myActor->GetFormId(), caster->GetFormId(), msg.target);
    return;
  }
  MpActor* host = target->HostedBy();
  if (!host || host == myActor) {
    spdlog::warn("[verb:push] E_PUSH_HOST: {:x} reports {:x} pushing {:x}, "
                 "which {}; refused",
                 myActor->GetFormId(), caster->GetFormId(),
                 target->GetFormId(),
                 host ? "its own game simulates" : "no game simulates");
    return;
  }
  if (!partOne.ClaimedHit(caster->GetFormId(), target->GetFormId())) {
    spdlog::warn("[verb:push] E_PUSH_NO_HIT: {:x} reports {:x} pushing {:x} "
                 "with no hit of the caster's on it that the server took; "
                 "refused",
                 myActor->GetFormId(), caster->GetFormId(),
                 target->GetFormId());
    return;
  }
  const auto& a = caster->GetPos();
  const auto& b = target->GetPos();
  const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
  if (!(caster->GetCellOrWorld() == target->GetCellOrWorld()) ||
      dx * dx + dy * dy + dz * dz > kPushReach * kPushReach) {
    spdlog::warn("[verb:push] E_PUSH_FAR: {:x} reports {:x} pushing {:x}, "
                 "not within {} units in one cell or worldspace; refused",
                 myActor->GetFormId(), caster->GetFormId(),
                 target->GetFormId(), kPushReach);
    return;
  }
  SpSnippetObjectArgument pushed;
  pushed.formId = target->GetFormId();
  pushed.type = "Actor";
  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    args{ pushed, static_cast<double>(msg.force) };
  SpSnippet("ObjectReference", "PushActorAway", args, caster->GetFormId())
    .Execute(host, SpSnippetMode::kNoReturnResult);
  spdlog::info("[verb:push] {:x} pushes {:x} (force {}) in {:x}'s game: its "
               "host {:x}'s game throws it",
               caster->GetFormId(), target->GetFormId(), msg.force,
               myActor->GetFormId(), host->GetFormId());
}

void ActionListener::OnCraftReport(const RawMessageData& rawMsgData,
                                   const CraftReportMessage& msg)
{
  craftService->OnCraftReport(rawMsgData, msg);
}

void ActionListener::OnCraftItem(const RawMessageData& rawMsgData,
                                 const CraftItemMessage& msg)
{
  craftService->OnCraftItem(rawMsgData, msg.data.craftInputObjects,
                            msg.data.workbench, msg.data.resultObjectId);
}

void ActionListener::OnHostAttempt(const RawMessageData& rawMsgData,
                                   const HostMessage& msg)
{
  // ADR-035: the server elects a cell's host
  // from the games' CellLoaded reports; a game's own claim on one actor (the
  // M0 shape, Host 14) is read and ignored, nothing sent back
  spdlog::debug("ActionListener::OnHostAttempt - Host for {:x} from user {} "
                "ignored: cells are hosted by the server's election",
                msg.remoteId, rawMsgData.userId);
}

void ActionListener::OnCustomEvent(const RawMessageData& rawMsgData,
                                   const CustomEventMessage& msg)
{
  auto ac = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!ac) {
    return;
  }
  if (msg.eventName.empty() || msg.eventName[0] != '_') {
    return;
  }

  nlohmann::json jsonArray = nlohmann::json::array();

  for (auto& arg : msg.argsJsonDumps) {
    jsonArray.push_back(nlohmann::json::parse(arg));
  }

  const std::string jsonArrayDump = jsonArray.dump();

  for (auto& listener : partOne.GetListeners()) {
    CustomEvent customEvent(ac->GetFormId(), msg.eventName, jsonArrayDump);
    listener->OnMpApiEvent(customEvent);
  }
}

void ActionListener::OnChangeValues(const RawMessageData& rawMsgData,
                                    const ChangeValuesMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return spdlog::error(
      "ActionListener::OnChangeValues - no Actor attached to userId {}",
      rawMsgData.userId);
  }

  const auto now = std::chrono::steady_clock::now();
  const float timeAfterRegeneration = CropPeriodAfterLastRegen(
    actor->GetDurationOfAttributesPercentagesUpdate(now).count());

  const auto& currentValues = actor->GetActorValues();

  ChangeValuesMessage outMsg;
  outMsg.idx = actor->GetIdx();
  bool sendOutMsg = false;

  auto process = [&](espm::ActorValue av, std::optional<float> inputVal,
                     float currentVal, std::optional<float>& outVal) {
    if (!inputVal.has_value()) {
      return;
    }

    // a report below a value the server raised predates it: dropped until
    // one reaches the value. Asked before
    // the equality below: the report that carries the raise equals the
    // server's value and must still end the hold
    if (!actor->TakeReportedPercentage(av, *inputVal)) {
      spdlog::debug("OnChangeValues - {:x} reported {} {:.3f} below a value "
                    "the server raised; dropped",
                    actor->GetFormId(), static_cast<int>(av), *inputVal);
      return;
    }

    if (MathUtils::IsNearlyEqual(currentVal, *inputVal)) {
      return;
    }

    float newVal = *inputVal;

    if (av == espm::ActorValue::Health) {
      newVal = CropHealthRegeneration(newVal, timeAfterRegeneration, actor);
    } else if (av == espm::ActorValue::Magicka) {
      newVal = CropMagickaRegeneration(newVal, timeAfterRegeneration, actor);
    }

    if (!MathUtils::IsNearlyEqual(newVal, *inputVal)) {
      outVal = newVal;
      sendOutMsg = true;
    }

    actor->SetPercentage(av, newVal);
  };

  process(espm::ActorValue::Health, msg.data.health,
          currentValues.healthPercentage, outMsg.data.health);
  process(espm::ActorValue::Magicka, msg.data.magicka,
          currentValues.magickaPercentage, outMsg.data.magicka);
  process(espm::ActorValue::Stamina, msg.data.stamina,
          currentValues.staminaPercentage, outMsg.data.stamina);

  if (sendOutMsg) {
    actor->SendToUser(outMsg, true);
  }
}

namespace {

bool IsUnarmedAttack(const uint32_t sourceFormId)
{
  return sourceFormId == 0x1f4;
}

float CalculateCurrentHealthPercentage(const MpActor& actor, float damage,
                                       float healthPercentage,
                                       float* outBaseHealth)
{
  const uint32_t baseId = actor.GetBaseId();
  const uint32_t raceId = actor.GetRaceId();
  WorldState* espmProvider = actor.GetParent();

  // the actor's recorded maximum when it has one (a player's base health,
  // raised by
  // level-ups), the race's and the base NPC's otherwise
  float baseHealth =
    GetBaseActorValues(espmProvider, baseId, raceId, actor.GetTemplateChain())
      .health;
  if (auto recorded = actor.GetRecordedActorValueBase(24);
      recorded && std::isfinite(*recorded) && *recorded > 0.f) {
    baseHealth = *recorded;
  }

  if (outBaseHealth) {
    *outBaseHealth = baseHealth;
  }

  if (!std::isfinite(baseHealth) || baseHealth <= 0.f ||
      !std::isfinite(damage)) {
    return healthPercentage;
  }
  const float damagePercentage = damage / baseHealth;
  const float currentHealthPercentage = healthPercentage - damagePercentage;

  return currentHealthPercentage <= 0.f ? 0.f : currentHealthPercentage;
}

float GetReach(const MpActor& actor, const uint32_t source,
               float reachHotfixMult)
{
  auto espmProvider = actor.GetParent();
  if (IsUnarmedAttack(source)) {
    uint32_t raceId = actor.GetRaceId();
    return reachHotfixMult *
      espm::GetData<espm::RACE>(raceId, espmProvider).unarmedReach;
  }
  auto weapDNAM = espm::GetData<espm::WEAP>(source, espmProvider).weapDNAM;
  float fCombatDistance =
    espm::GetData<espm::GMST>(espm::GMST::kFCombatDistance, espmProvider)
      .value;
  float weaponReach = weapDNAM ? weapDNAM->reach : 0;
  return reachHotfixMult * weaponReach * fCombatDistance;
}

NiPoint3 RotateZ(const NiPoint3& point, float angle)
{
  static const float kPi = std::acos(-1.f);
  static const float kAngleToRadians = kPi / 180.f;
  float cos = std::cos(angle * kAngleToRadians);
  float sin = std::sin(angle * kAngleToRadians);

  return { point.x * cos - point.y * sin, point.x * sin + point.y * cos,
           point.z };
}

float GetSqrDistanceToBounds(const MpActor& actor, const MpActor& target)
{
  // TODO(#491): Figure out where to take the missing reach component
  constexpr float kPatch = 15.f;

  auto bounds = actor.GetBounds();
  auto targetBounds = target.GetBounds();

  // "Y" is "face" of character
  const float angleZ = 90.f - target.GetAngle().z;
  float direction = actor.GetAngle().z;

  // vector from target to the actor
  NiPoint3 position = actor.GetPos() - target.GetPos();
  position += RotateZ(
    NiPoint3(kPatch + bounds.pos2[1], 0.f, 0.f + bounds.pos2[2]), direction);

  NiPoint3 pos = RotateZ(position, angleZ);

  bool isProjectionInside[3] = {
    (targetBounds.pos1[0] <= pos.x && pos.x <= targetBounds.pos2[0]),
    (targetBounds.pos1[1] <= pos.y && pos.y <= targetBounds.pos2[1]),
    (targetBounds.pos1[2] <= pos.z && pos.z <= targetBounds.pos2[2])
  };

  NiPoint3 nearestCorner = {
    pos[0] > 0 ? 0.f + targetBounds.pos2[0] : 0.f + targetBounds.pos1[0],
    pos[1] > 0 ? 0.f + targetBounds.pos2[1] : 0.f + targetBounds.pos1[1],
    pos[2] > 0 ? 0.f + targetBounds.pos2[2] : 0.f + targetBounds.pos1[2],
  };

  return NiPoint3(isProjectionInside[0] ? 0.f : pos.x - nearestCorner.x,
                  isProjectionInside[1] ? 0.f : pos.y - nearestCorner.y,
                  isProjectionInside[2] ? 0.f : pos.z - nearestCorner.z)
    .SqrLength();
}

bool IsBowOrCrossbowShot(const HitData& hitData, WorldState* worldState)
{
  if (!worldState || !worldState->HasEspm()) {
    return false;
  }

  if (hitData.isBashAttack) {
    return false;
  }

  auto sourceLookupRes =
    worldState->GetEspm().GetBrowser().LookupById(hitData.source);
  if (!sourceLookupRes.rec) {
    return false;
  }

  auto source = espm::Convert<espm::WEAP>(sourceLookupRes.rec);
  if (!source) {
    return false;
  }

  auto weapDNAM = source->GetData(worldState->GetEspmCache()).weapDNAM;

  if (weapDNAM->animType != espm::WEAP::AnimType::Bow &&
      weapDNAM->animType != espm::WEAP::AnimType::Crossbow) {
    return false;
  }

  return true;
}

bool IsDistanceValid(const MpActor& actor, const MpActor& targetActor,
                     const HitData& hitData)
{
  float sqrDistance = GetSqrDistanceToBounds(actor, targetActor);

  // TODO: fix bounding boxes for creatures such as chicken, mudcrab, etc
  float reachPveHotfixMult =
    (actor.GetBaseId() <= 0x7 && targetActor.GetBaseId() <= 0x7)
    ? 1.f
    : std::numeric_limits<float>::infinity();

  float reach = GetReach(actor, hitData.source, reachPveHotfixMult);

  // For bow/crossbow shots we don't want to check melee radius
  if (IsBowOrCrossbowShot(hitData, actor.GetParent())) {
    constexpr float kExteriorCellWidthUnits = 4096.f;
    reach = kExteriorCellWidthUnits * 2;
  }

  return reach * reach > sqrDistance;
}

bool CanHit(const MpActor& actor, const HitData& hitData,
            const std::chrono::duration<float>& timePassed)
{
  WorldState* espmProvider = actor.GetParent();
  auto weapDNAM =
    espm::GetData<espm::WEAP>(hitData.source, espmProvider).weapDNAM;

  if (weapDNAM) {
    float speedMult = weapDNAM->speed;
    return timePassed.count() >= (1.1 * (1 / speedMult)) -
      (1.1 * (1 / speedMult) * (speedMult <= 0.75 ? 0.45 : 0.3));
  }

  throw std::runtime_error(
    fmt::format("Cannot get weapon speed from source: {0:x}", hitData.source));
}

// the game's block settings as the engine
// reads them (ID 26425): Skyrim.esm's
// GMSTs, and fPlayerMaxResistance's executable default, 85, which the
// masters do not set
skymp::rules::BlockSettings BlockSettingsOf(WorldState& worldState)
{
  const auto setting = [&](uint32_t id) {
    return espm::GetData<espm::GMST>(id, &worldState).value;
  };
  constexpr float kPlayerMaxResistance = 85.f;
  skymp::rules::BlockSettings s{};
  s.shield_base = setting(espm::GMST::kFShieldBaseFactor);
  s.shield_scaling = setting(espm::GMST::kFShieldScalingFactor);
  s.weapon_base = setting(espm::GMST::kFBlockWeaponBase);
  s.weapon_scaling = setting(espm::GMST::kFBlockWeaponScaling);
  s.rating_base = setting(espm::GMST::kFArmorRatingBase);
  s.rating_max = setting(espm::GMST::kFArmorRatingMax);
  s.power_attack_mult = setting(espm::GMST::kFBlockPowerAttackMult);
  s.max_share = kPlayerMaxResistance / 100.f;
  return s;
}

// The base armor rating of the shield the target holds, if it holds one: a
// worn ARMO with the shield's biped slot (BGSBipedObjectForm::
// BipedObjectSlot::kShield, 1 << 9, CommonLibSSE-NG
// include/RE/B/BGSBipedObjectForm.h:22; BOD2, else BODT). The record's
// equip slot is no shield test.
std::optional<float> HeldShieldRating(const MpActor& target,
                                      WorldState& worldState)
{
  constexpr uint32_t kShieldSlot = 1u << 9;
  auto& browser = worldState.GetEspm().GetBrowser();
  for (const auto& entry : target.GetEquipment().inv.entries) {
    if (entry.GetWorn() == Inventory::Worn::None) {
      continue;
    }
    const auto res = browser.LookupById(entry.baseId);
    if (!res.rec || res.rec->GetType() != espm::ARMO::kType) {
      continue;
    }
    const auto data = espm::GetData<espm::ARMO>(entry.baseId, &worldState);
    const uint32_t slots =
      data.bod2.present ? data.bod2.bodyPartFlags : data.bodt.bodyPartFlags;
    if (slots & kShieldSlot) {
      return static_cast<float>(data.baseRatingX100) / 100.f;
    }
  }
  return std::nullopt;
}

// the share of the hit's damage the target's
// block stops, from the server's own records (R0, wire-rules block): its
// recorded block, its heading against the attacker's position (the engine
// tests the block's cone in yaw only), an arrow or a bolt (a bow's bash is
// a melee hit), a shield, the attacker's weapon damage, the target's Block
// and ShieldPerks (the actor-values record; 0 without one), the power
// attack damage-flags backed
float BlockedShare(const MpActor& aggressor, const MpActor& target,
                   const HitData& hitData, WorldState& worldState)
{
  skymp::rules::BlockFacts f{};
  f.blocking = target.IsBlockActive();
  if (!f.blocking) {
    return 0.f;
  }
  f.heading = target.GetAngle().z;
  f.dx = aggressor.GetPos().x - target.GetPos().x;
  f.dy = aggressor.GetPos().y - target.GetPos().y;
  const auto source =
    worldState.GetEspm().GetBrowser().LookupById(hitData.source);
  if (source.rec && source.rec->GetType() == espm::WEAP::kType) {
    const auto weap = espm::GetData<espm::WEAP>(hitData.source, &worldState);
    if (weap.weapDNAM) {
      const auto anim = weap.weapDNAM->animType;
      f.ranged = (anim == espm::WEAP::AnimType::Bow ||
                  anim == espm::WEAP::AnimType::Crossbow) &&
        !hitData.isBashAttack;
    }
    if (weap.weapData) {
      f.weapon_damage = static_cast<float>(weap.weapData->damage);
    }
  }
  if (const auto rating = HeldShieldRating(target, worldState)) {
    f.shield = true;
    f.shield_rating = *rating;
  }
  f.block_skill =
    target
      .GetRecordedActorValueBase(static_cast<uint8_t>(espm::ActorValue::Block))
      .value_or(0.f);
  // ShieldPerks, actor value 66 (CommonLibSSE-NG
  // include/RE/A/ActorValues.h:74), the engine's term beside the skill
  constexpr uint8_t kShieldPerks = 66;
  f.shield_perks =
    target.GetRecordedActorValueBase(kShieldPerks).value_or(0.f);
  f.power = hitData.isPowerAttack;
  return skymp::rules::blocked_share(BlockSettingsOf(worldState), f);
}

// the game's stagger settings as the engine
// reads them (the block formula's notes): Skyrim.esm's GMSTs, and
// the executable's defaults where the masters set none (the notes' table:
// fStaggerMassMult 1, fStaggerMassBase 0, fStaggerMassOffsetMult 0.15,
// fStaggerAttackBase 0.5, fStaggerAttackMult 0.01, fStaggerShieldMult 1,
// fStagger1WeapMult 0.2, fStagger2WeapMult 0.5, fStaggerRunningMult 1.5,
// fStaggerRecoilingMult 1.5); bPlayerAlwaysStaggered:Combat is an INI
// setting, true by default, and the server's here
skymp::rules::StaggerSettings StaggerSettingsOf(WorldState& worldState)
{
  const auto setting = [&](uint32_t id) {
    return espm::GetData<espm::GMST>(id, &worldState);
  };
  skymp::rules::StaggerSettings s{};
  s.mass_mult = 1.f;
  s.mass_base = 0.f;
  s.mass_offset_base = setting(espm::GMST::kFStaggerMassOffsetBase).value;
  s.mass_offset_mult = 0.15f;
  s.player_mass_mult = setting(espm::GMST::kFStaggerPlayerMassMult).value;
  s.bash_base = 0.5f;
  s.bash_mult = 0.01f;
  s.shield_mult = 1.f;
  s.one_hand_mult = 0.2f;
  s.two_hand_mult = 0.5f;
  s.running_mult = 1.5f;
  s.recoiling_mult = 1.5f;
  s.blocking_mult = setting(espm::GMST::kFStaggerBlockingMult).value;
  s.block_base = setting(espm::GMST::kFStaggerBlockBase).value;
  s.block_mult = setting(espm::GMST::kFStaggerBlockMult).value;
  s.block_shield_base =
    setting(espm::GMST::kFStaggerBlockAttackShieldBase).value;
  s.block_shield_mult =
    setting(espm::GMST::kFStaggerBlockAttackShieldMult).value;
  s.min = setting(espm::GMST::kFStaggerMin).value;
  s.attack_chance = static_cast<uint8_t>(
    std::clamp(setting(espm::GMST::kIStaggerAttackChance).intValue, 0, 100));
  s.player_always_staggered = true;
  return s;
}

// The weapon worn in the actor's right hand, if any: MpActor's own hand read
// (GetEquippedWeapon's right, a two-hander reported worn and wornLeft
// included: MpActor::WornHand)
std::optional<espm::WEAP::Data> RightHandWeapon(const MpActor& actor,
                                                WorldState& worldState)
{
  const auto right = actor.GetEquippedWeapon()[1];
  if (!right) {
    return std::nullopt;
  }
  return espm::GetData<espm::WEAP>(right->baseId, &worldState);
}

// A drawn weapon's value against a stagger when its holder blocks without a
// shield (ID 18093, the executable's defaults: fStagger1WeapAR 10 for a
// one-handed sword, axe or mace, fStaggerDaggerAR 5, fStagger2WeapAR 15,
// fStaggerBowAR 5 for a bow or a crossbow, else 0)
float DrawnWeaponStaggerValue(const MpActor& actor, WorldState& worldState)
{
  if (!actor.GetAnimationVariableBool("_skymp_isWeapDrawn")) {
    return 0.f;
  }
  const auto weapon = RightHandWeapon(actor, worldState);
  if (!weapon || !weapon->weapDNAM) {
    return 0.f;
  }
  switch (weapon->weapDNAM->animType) {
    case espm::WEAP::AnimType::OneHandSword:
    case espm::WEAP::AnimType::OneHandAxe:
    case espm::WEAP::AnimType::OneHandMace:
      return 10.f;
    case espm::WEAP::AnimType::OneHandDagger:
      return 5.f;
    case espm::WEAP::AnimType::TwoHandSword:
    case espm::WEAP::AnimType::TwoHandAxe:
      return 15.f;
    case espm::WEAP::AnimType::Bow:
    case espm::WEAP::AnimType::Crossbow:
      return 5.f;
    default:
      return 0.f;
  }
}

// the facts the stagger rule needs, from the
// server's records: the attacker's weapon and the attack it started (its
// race's ATKD by name), the victim's race's mass, block and Block (the
// actor-values record; 0 without one, as blocking's), whether it is a
// player. The victim's running and recoiling are not recorded (false).
skymp::rules::StaggerFacts StaggerFactsOf(
  const MpActor& aggressor, const MpActor& target, const HitData& hitData,
  const std::string& attackName, bool targetIsPlayer, bool dealtDamage,
  WorldState& worldState)
{
  skymp::rules::StaggerFacts f{};
  f.bash = hitData.isBashAttack;
  f.weapon_stagger = 1.f;
  bool twoHanded = false;
  bool armed = false;
  auto& browser = worldState.GetEspm().GetBrowser();
  const auto source = browser.LookupById(hitData.source);
  if (source.rec && source.rec->GetType() == espm::WEAP::kType) {
    const auto weap = espm::GetData<espm::WEAP>(hitData.source, &worldState);
    f.weapon_stagger = weap.stagger;
    if (weap.weapDNAM) {
      const auto anim = weap.weapDNAM->animType;
      armed = anim != espm::WEAP::AnimType::Other;
      twoHanded = anim == espm::WEAP::AnimType::TwoHandSword ||
        anim == espm::WEAP::AnimType::TwoHandAxe ||
        anim == espm::WEAP::AnimType::Bow ||
        anim == espm::WEAP::AnimType::Crossbow;
      f.ranged = (anim == espm::WEAP::AnimType::Bow ||
                  anim == espm::WEAP::AnimType::Crossbow) &&
        !hitData.isBashAttack;
    }
  }
  const auto race =
    espm::GetData<espm::RACE>(aggressor.GetRaceId(), &worldState);
  const auto offset = race.attackStaggerOffsets.find(attackName);
  f.stagger_offset =
    offset == race.attackStaggerOffsets.end() ? 0.f : offset->second;
  // BowStaggerBonus, actor value 87 (CommonLibSSE-NG
  // include/RE/A/ActorValues.h:95)
  constexpr uint8_t kBowStaggerBonus = 87;
  f.bow_stagger_bonus =
    aggressor.GetRecordedActorValueBase(kBowStaggerBonus).value_or(0.f);
  f.attacker_block =
    aggressor
      .GetRecordedActorValueBase(static_cast<uint8_t>(espm::ActorValue::Block))
      .value_or(0.f);
  f.attacker_shield = HeldShieldRating(aggressor, worldState).has_value();
  f.attacker_two_handed = twoHanded;
  f.attacker_unarmed = !armed && !f.attacker_shield;

  // Mass, actor value 36 (include/RE/A/ActorValues.h:44): the record's,
  // else the race's base
  constexpr uint8_t kMass = 36;
  f.victim_mass = target.GetRecordedActorValueBase(kMass).value_or(
    espm::GetData<espm::RACE>(target.GetRaceId(), &worldState).baseMass);
  f.victim_is_player = targetIsPlayer;
  f.victim_running = false;
  f.victim_recoiling = false;
  f.victim_blocking = target.IsBlockActive();
  f.victim_block =
    target
      .GetRecordedActorValueBase(static_cast<uint8_t>(espm::ActorValue::Block))
      .value_or(0.f);
  if (const auto rating = HeldShieldRating(target, worldState)) {
    f.victim_block_rating = *rating;
  } else {
    f.victim_block_rating = DrawnWeaponStaggerValue(target, worldState);
  }
  f.blocked = hitData.isHitBlocked;
  f.dealt_damage = dealtDamage;
  return f;
}
}

namespace {
// the facts the melee reach rule needs; the
// rule is Rust's (skymp-wire wire-rules melee, ADR-020). A player's scale is
// its race's height for its sex (refScale and the base record's height are 1
// for player characters).
float PlayerScale(const MpActor& actor, WorldState& worldState)
{
  auto appearance = actor.GetAppearance();
  const bool isFemale = appearance && appearance->isFemale;
  return espm::GetData<espm::RACE>(actor.GetRaceId(), &worldState)
    .height[isFemale ? 1 : 0];
}

// A humanoid (a player, or an NPC of a playable race, RACE DATA flag 0x1)
// swings in the cone the rule holds; a creature's attack cones (a sweep, a
// tail) are not read, so the cone judges a humanoid's hit on a humanoid
// alone. Reach judges every hit (ADR-093 item 6, ForwardExtent).
bool HumanoidNpc(const MpActor& actor, WorldState& worldState)
{
  if (actor.IsCreatedAsPlayer() || actor.GetRaceId() == 0) {
    return false;
  }
  try {
    return (espm::GetData<espm::RACE>(actor.GetRaceId(), &worldState).flags &
            espm::RACE::kPlayable) != 0;
  } catch (std::exception&) {
    return false;
  }
}

// ADR-093 item 6: half an NPC's bound's length (its base's OBND, before
// scale), 0 for a player or a base with no bounds, whose extent is the rule's
// humanoid one
// ADR-096: the fastest an actor's body moves, units a second: the largest
// linear speed among the movement types its race names (MOVT SPED; a
// deer's 833, a dragon's flight 7400). A race that names none (the playable
// races) moves by the engine's default types, a sprint of 500 at most, and
// is held to the fastest a player's movement allows (wire-rules movement
// MAX_SPEED, 660), as is an actor whose records can't be read. Read once
// per race
float TopSpeed(const MpActor& actor, WorldState& worldState)
{
  static std::unordered_map<uint32_t, float> byRace;
  constexpr float kFallback = 660.f;
  const uint32_t raceId = actor.GetRaceId();
  if (auto it = byRace.find(raceId); it != byRace.end()) {
    return it->second;
  }
  float top = 0.f;
  try {
    auto& browser = worldState.GetEspm().GetBrowser();
    auto& cache = worldState.GetEspmCache();
    const auto race = browser.LookupById(raceId);
    if (auto record = espm::Convert<espm::RACE>(race.rec)) {
      for (const uint32_t local : record->GetData(cache).movementTypes) {
        if (local == 0) {
          continue;
        }
        const auto type = browser.LookupById(race.ToGlobalId(local));
        if (auto movt = espm::Convert<espm::MOVT>(type.rec)) {
          top = std::max(top, movt->GetData(cache).TopSpeed());
        }
      }
    }
  } catch (std::exception& e) {
    spdlog::warn("TopSpeed - race {:x}: {}", raceId, e.what());
  }
  if (!(top > 0.f)) {
    top = kFallback;
  }
  byRace[raceId] = top;
  return top;
}

float ForwardExtent(const MpActor& actor)
{
  if (actor.IsCreatedAsPlayer()) {
    return 0.f;
  }
  const auto bounds = actor.GetBounds();
  return (static_cast<float>(bounds.pos2[1]) - bounds.pos1[1]) / 2.f;
}

// `targetPos`: the target's position the hit is judged at, the nearest of its
// recorded positions within the tolerance (ADR-093 item 6)
std::optional<skymp::rules::MeleeFacts> MeleeFacts(const MpActor& aggressor,
                                                   const MpActor& target,
                                                   const NiPoint3& targetPos,
                                                   WorldState& worldState)
{
  try {
    auto& browser = worldState.GetEspm().GetBrowser();
    auto& cache = worldState.GetEspmCache();
    skymp::rules::MeleeFacts facts{};
    for (const auto& entry : aggressor.GetEquipment().inv.entries) {
      if (entry.GetWorn() == Inventory::Worn::None) {
        continue;
      }
      auto weapon =
        espm::Convert<espm::WEAP>(browser.LookupById(entry.baseId).rec);
      auto dnam = weapon ? weapon->GetData(cache).weapDNAM : nullptr;
      if (dnam) {
        facts.weapon_reach = std::max(facts.weapon_reach, dnam->reach);
      }
    }
    facts.distance = (aggressor.GetPos() - targetPos).Length();
    facts.combat_distance =
      espm::GetData<espm::GMST>(espm::GMST::kFCombatDistance, &worldState)
        .value;
    facts.bash_reach =
      espm::GetData<espm::GMST>(espm::GMST::kFCombatBashReach, &worldState)
        .value;
    facts.unarmed_reach =
      espm::GetData<espm::RACE>(aggressor.GetRaceId(), &worldState)
        .unarmedReach;
    facts.aggressor_scale = PlayerScale(aggressor, worldState);
    facts.target_scale = PlayerScale(target, worldState);
    facts.aggressor_extent = ForwardExtent(aggressor);
    facts.target_extent = ForwardExtent(target);
    return facts;
  } catch (std::exception& e) {
    spdlog::warn("MeleeFacts - {:x} on {:x}: {}; reach not checked",
                 aggressor.GetFormId(), target.GetFormId(), e.what());
    return std::nullopt;
  }
}

// the facts the hit cone rule needs; the rule
// is Rust's (skymp-wire wire-rules melee, ADR-020). Headings are degrees, as
// the core records them.
skymp::rules::ConeFacts ConeFacts(const MpActor& aggressor,
                                  const MpActor& target,
                                  const NiPoint3& targetPos, bool power,
                                  WorldState& worldState)
{
  skymp::rules::ConeFacts facts{};
  facts.heading = aggressor.GetAngle().z;
  const NiPoint3 offset = targetPos - aggressor.GetPos();
  facts.dx = offset.x;
  facts.dy = offset.y;
  facts.power = power;
  facts.target_dead = target.IsDead();
  try {
    facts.widest_strike_angle =
      espm::GetData<espm::RACE>(aggressor.GetRaceId(), &worldState)
        .widestStrikeAngle;
  } catch (std::exception& e) {
    spdlog::warn("ConeFacts - {:x}: {}; the race's attacks not read",
                 aggressor.GetFormId(), e.what());
  }
  return facts;
}
}

void ActionListener::OnHit(const RawMessageData& rawMsgData,
                           const HitMessage& msg)
{
  MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);

  if (!myActor) {
    return spdlog::error(
      "ActionListener::OnHit - no Actor attached to userId {}",
      rawMsgData.userId);
  }

  MpActor* aggressor = nullptr;

  HitData hitData = msg.data;
  if (hitData.aggressor == 0x14) {
    aggressor = myActor;
    hitData.aggressor = aggressor->GetFormId();
  } else {
    aggressor = &partOne.worldState.GetFormAt<MpActor>(hitData.aggressor);
    // a hosted aggressor is its cell's
    // host's; an actor a user plays is nobody's to report for
    if (partOne.serverState.UserByActor(aggressor) !=
          Networking::InvalidUserId ||
        partOne.worldState.HostOf(*aggressor) != myActor) {
      spdlog::error("SendToNeighbours - No permission to send OnHit with "
                    "aggressor actor {:x}",
                    aggressor->GetFormId());
      return;
    }
  }

  if (hitData.target == 0x14) {
    hitData.target = myActor->GetFormId();
  }

  MpForm* targetForm = partOne.worldState.LookupFormById(hitData.target).get();
  MpObjectReference* targetRef =
    targetForm ? targetForm->AsObjectReference() : nullptr;
  if (!targetRef) {
    // a hit on nothing the server holds: the ground (target 0, every
    // teleport cast's own landing) or a world
    // reference outside the server's forms (an arrow in a wall); nothing to
    // judge, nothing wrong
    spdlog::info("ActionListener::OnHit - MpObjectReference not found for "
                 "hitData.target {:x}: a hit on nothing the server holds",
                 hitData.target);
    return;
  }

  const FormDesc& aggressorCellOrWorld = aggressor->GetCellOrWorld();
  const FormDesc& targetCellOrWorld = targetRef->GetCellOrWorld();

  if (aggressorCellOrWorld != targetCellOrWorld) {
    const std::vector<std::string>& files = partOne.worldState.espmFiles;
    spdlog::error("ActionListener::OnHit - aggressor and targetRef are in "
                  "different cells "
                  "or world. Aggressor: {:x}, targetRef: {:x}, cellOrWorld "
                  "of aggressor: "
                  "{:x}, cellOrWorld of targetRef: {:x}",
                  aggressor->GetFormId(), targetRef->GetFormId(),
                  aggressorCellOrWorld.ToFormId(files),
                  targetCellOrWorld.ToFormId(files));
    return;
  }

  // TODO: repair IsDistanceValid instead
  if (!IsBowOrCrossbowShot(hitData, &partOne.worldState)) {
    const NiPoint3& aggressorPos = aggressor->GetPos();
    const NiPoint3& targetPos = targetRef->GetPos();
    constexpr float kExteriorCellWidthUnits = 4096.f;
    if ((aggressorPos - targetPos).SqrLength() >
        kExteriorCellWidthUnits * kExteriorCellWidthUnits) {
      spdlog::error("ActionListener::OnHit - aggressor and targetRef are too "
                    "distant. Aggressor: {:x}, targetRef: {:x}",
                    aggressor->GetFormId(), targetRef->GetFormId());
      return;
    }
  }

  if (aggressor->IsDead()) {
    // ADR-050 decision 3: the respawn that fixes a dead
    // player's state is a player's rule; a dead NPC's late swing is dropped
    // and it stands again at its cell's reset alone
    spdlog::debug(fmt::format(
      "{:x} actor is dead and can't attack{}", aggressor->GetFormId(),
      aggressor->IsCreatedAsPlayer() ? ". requesting respawn in order to fix "
                                       "death state"
                                     : ""));
    if (aggressor->IsCreatedAsPlayer()) {
      aggressor->RespawnWithDelay(true);
    }
    return;
  }

  auto sourceInEspm =
    partOne.GetEspm().GetBrowser().LookupById(hitData.source);

  // a staff's hit names its enchantment (ENCH, the cast the staff makes),
  // claimed against that cast as a spell's hit is
  const bool isSourceSpell = sourceInEspm.rec &&
    (sourceInEspm.rec->GetType() == espm::SPEL::kType ||
     sourceInEspm.rec->GetType() == espm::ENCH::kType);

  const auto equipment = aggressor->GetEquipment();

  // a player's shout hits with its variation's spell, claimed against the
  // shout the server accepted
  // a hosted actor's spell hit
  // claims its recorded cast whether or not its record's hands hold the
  // spell (the hands are the host's engine's, recorded; the cast is the
  // server's record); one its casts do not cover falls to the reach rule
  // below (a cloak's damage), which refuses it when nothing reaches
  const bool hostedSpellHit = isSourceSpell && aggressor != myActor;
  // a staff's hit names its enchantment, which no spell slot holds: it
  // claims the cast the staff made, as an equipped spell's hit does
  // (HoldsStaff, OnSpellCast's staff rule)
  const bool staffHit = sourceInEspm.rec &&
    sourceInEspm.rec->GetType() == espm::ENCH::kType &&
    (HoldsStaff(equipment, partOne.worldState, Inventory::Worn::Right) ||
     HoldsStaff(equipment, partOne.worldState, Inventory::Worn::Left));
  bool castClaimed = false;
  if (isSourceSpell &&
      (equipment.IsSpellEquipped(hitData.source) ||
       IsVoiceVariation(equipment, hitData.source, partOne.worldState) ||
       hostedSpellHit || staffHit)) {
    // a spell hits only as a cast the server
    // recorded: a fire-and-forget cast once (an area spell's targets once
    // each), a stream by the time it held its target. A hosted actor's casts
    // are recorded under its own id from its host's reports (ADR-050, train
    // 53), so its hits are claimed and scaled the same way, and one with no
    // cast behind it is refused
    float magnitudeScale = 1.f;
    bool dualCast = false;
    {
      const auto claim =
        partOne.ClaimCast(aggressor->GetFormId(), hitData.source,
                          targetRef->GetFormId(), targetRef->GetPos());
      if (claim.check != PartOne::CastCheck::Claimed) {
        if (hostedSpellHit && claim.check == PartOne::CastCheck::NoCast &&
            !equipment.IsSpellEquipped(hitData.source)) {
          // nothing claimed, nothing spent: the reach rule below decides
        } else {
          spdlog::warn(
            "ActionListener::OnHit - {}: {:x} hits {:x} with spell "
            "{:x} {:.0f} units away; refused",
            claim.check == PartOne::CastCheck::TooFar ? "E_SPELL_RANGE"
                                                      : "E_SPELL_NO_CAST",
            aggressor->GetFormId(), targetRef->GetFormId(), hitData.source,
            (targetRef->GetPos() - aggressor->GetPos()).Length());
          return;
        }
      } else {
        castClaimed = true;
      }
      magnitudeScale = claim.scale;
      dualCast = claim.dual;
      // a bond spell's claimed hit bonds
      // the two until either acts, or the spell's duration ends
      if (castClaimed && targetRef->GetFormId() != aggressor->GetFormId() &&
          partOne.IsBondSpell(hitData.source)) {
        partOne.RecordBond(aggressor->GetFormId(), targetRef->GetFormId(),
                           hitData.source);
      }
      if (castClaimed && claim.relay) {
        // the first hit of a cast delivered to its target: the cast goes
        // to the other games now, at the target this hit names
        for (auto it = pendingCastRelays.begin();
             it != pendingCastRelays.end(); ++it) {
          if (it->first.first == aggressor->GetFormId() &&
              it->second.spell == hitData.source) {
            SpellCastData relayed = it->second;
            relayed.target = targetRef->GetFormId();
            spdlog::info("ActionListener::OnHit - {:x} cast {:x} relayed at "
                         "its first hit, on {:x}",
                         aggressor->GetFormId(), hitData.source,
                         targetRef->GetFormId());
            RelayCast(*aggressor, *myActor, relayed);
            pendingCastRelays.erase(it);
            break;
          }
        }
      }
    }
    if (castClaimed) {
      OnSpellHit(aggressor, targetRef, hitData, magnitudeScale, dualCast);
      return;
    }
  }

  // a player's hit by a spell it neither
  // holds nor shouted counts only as one that a cast the server recorded
  // for it reaches through the records (a cloak's spell, a proc its
  // effects' scripts cast), from where the server has the caster now; any
  // other is refused where the log shows it (it fell to the weapon path's
  // debug lines before)
  // the shooter's game reports a head hit as
  // the mod's instant death spell on the victim (Core Impact Framework casts
  // it from the shooter at the victim); the server kills when a bow hit it
  // claimed on that victim came moments before and the records agree (a
  // bare head, a named race, the shooter's Archery), once per hit. The head
  // hit itself is the shooter's game's word (R1).
  if (isSourceSpell && aggressor == myActor &&
      partOne.IsHeadshotSpell(hitData.source)) {
    auto* victim = dynamic_cast<MpActor*>(targetRef);
    if (!victim) {
      return;
    }
    const auto check = partOne.ClaimHeadshot(*aggressor, *victim);
    if (check == PartOne::HeadshotCheck::Killed) {
      spdlog::info("ActionListener::OnHit - headshot: {:x} kills {:x} with "
                   "{:x} on a claimed bow hit",
                   aggressor->GetFormId(), victim->GetFormId(),
                   hitData.source);
      return;
    }
    const char* code = check == PartOne::HeadshotCheck::Helmeted
      ? "E_HEADSHOT_HELMET"
      : check == PartOne::HeadshotCheck::Race    ? "E_HEADSHOT_RACE"
      : check == PartOne::HeadshotCheck::Archery ? "E_HEADSHOT_ARCHERY"
                                                 : "E_HEADSHOT_NO_SHOT";
    spdlog::warn("ActionListener::OnHit - {}: {:x} reports a headshot on "
                 "{:x} with {:x}; refused",
                 code, aggressor->GetFormId(), victim->GetFormId(),
                 hitData.source);
    return;
  }

  if (isSourceSpell) {
    auto claim = partOne.ClaimReached(
      aggressor->GetFormId(), hitData.source, targetRef->GetFormId(),
      targetRef->GetPos(), aggressor->GetPos());
    // a cloak's hit (a flame
    // atronach): a creature's cloak is a constant-effect ability
    // of its base or race (Skyrim.esm's AbFlameAtronach 0x2f3b5,
    // AtronachFlameRace's one spell, whose effect AbAtronachCloakFire
    // 0x64459 reaches crAtronachCloakFlameDmg 0x6445b, as read on
    // the server), which its host's engine runs from the actor's birth and
    // never casts, so no cast of its lingered for the reach rule and every
    // cloak hit was refused
    // ("which it holds not"). The ability the record holds stands as a cast
    // of its own when its cloak's hit arrives (the records say the actor
    // bears it, R1; the distance bound and the cadence are the reach
    // rule's), and the hit claims it as a player's cloak hit claims the
    // cloak's cast; a spell no ability of the record reaches stays refused
    if (hostedSpellHit && claim.check == PartOne::CastCheck::NoCast) {
      if (const auto ability =
            partOne.AbilityReaching(*aggressor, hitData.source)) {
        partOne.StartCast(aggressor->GetFormId(), *ability, uint8_t{ 3 },
                          aggressor->GetPos(), false);
        claim = partOne.ClaimReached(aggressor->GetFormId(), hitData.source,
                                     targetRef->GetFormId(),
                                     targetRef->GetPos(), aggressor->GetPos());
        spdlog::info("[verb:npc-stream] ability cloak: {:x} hits {:x} with "
                     "{:x}, the cloak of ability {:x} its record holds; the "
                     "ability stands as its cast{}",
                     aggressor->GetFormId(), targetRef->GetFormId(),
                     hitData.source, *ability,
                     claim.check == PartOne::CastCheck::Claimed
                       ? ""
                       : ", the hit outside its reach");
      }
    }
    if (claim.check != PartOne::CastCheck::Claimed) {
      const char* code = claim.check == PartOne::CastCheck::TooFar
        ? "E_SPELL_RANGE"
        : claim.check == PartOne::CastCheck::Throttled ? "E_SPELL_TICK"
                                                       : "E_SPELL_NO_CAST";
      spdlog::warn("ActionListener::OnHit - {}: {:x} hits {:x} with spell "
                   "{:x}, which it holds not and no cast of its reaches "
                   "within {:.0f} units; refused",
                   code, aggressor->GetFormId(), targetRef->GetFormId(),
                   hitData.source,
                   (targetRef->GetPos() - aggressor->GetPos()).Length());
      return;
    }
    spdlog::info("ActionListener::OnHit - {:x} hits {:x} with spell {:x}, "
                 "claimed as a spell its cast reaches",
                 aggressor->GetFormId(), targetRef->GetFormId(),
                 hitData.source);
    OnSpellHit(aggressor, targetRef, hitData, claim.scale, claim.dual, true);
    return;
  }

  const bool isUnarmed = IsUnarmedAttack(hitData.source);
  // an arrow's hit
  // is judged below by the shot the server recorded, not by the record's
  // hands, which lag the client's report; a bow the hands lack but the
  // inventory holds passes to that claim (OnPlayerBowShot's allowance, the
  // same shape), and the claim refuses what no recorded shot covers
  const bool bowShot = IsBowOrCrossbowShot(hitData, &partOne.worldState);
  const bool bowHeld =
    bowShot && aggressor->GetInventory().GetItemCount(hitData.source) > 0;

  if (equipment.inv.HasItem(hitData.source) || isUnarmed || bowHeld) {
    // the facts the flag rule needs; the
    // rule is Rust's (skymp-wire wire-rules damage, ADR-020)
    if (aggressor == myActor &&
        (hitData.isPowerAttack || hitData.isSneakAttack ||
         hitData.isBashAttack)) {
      const auto lastPowerStart =
        partOne.animationSystem.GetLastPowerAttackStartTime(*aggressor);
      const auto lastBashStart =
        partOne.animationSystem.GetLastBashStartTime(*aggressor);
      const auto sinceMs = [](std::chrono::steady_clock::time_point t) {
        return static_cast<uint64_t>(
          std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t)
            .count());
      };
      skymp::rules::FlagFacts facts{};
      facts.claims_power = hitData.isPowerAttack;
      facts.claims_sneak = hitData.isSneakAttack;
      facts.saw_power_start =
        lastPowerStart != std::chrono::steady_clock::time_point();
      facts.since_power_start_ms = facts.saw_power_start
        ? static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::steady_clock::now() - lastPowerStart)
              .count())
        : 0;
      facts.is_sneaking = aggressor->GetAnimationVariableBool("IsSneaking");
      // a bash as a power attack is, by its
      // start among the attacker's animation events
      facts.claims_bash = hitData.isBashAttack;
      facts.saw_bash_start =
        lastBashStart != std::chrono::steady_clock::time_point();
      facts.since_bash_start_ms =
        facts.saw_bash_start ? sinceMs(lastBashStart) : 0;
      const auto kept = skymp::rules::backed_flags(facts);
      if (hitData.isPowerAttack && !kept.power) {
        spdlog::warn("ActionListener::OnHit - E_HIT_POWER: {:x} claims a "
                     "power attack it did not start; its engine's number "
                     "stands (ADR-093)",
                     aggressor->GetFormId());
      }
      if (hitData.isSneakAttack && !kept.sneak) {
        spdlog::warn("ActionListener::OnHit - E_HIT_SNEAK: {:x} claims a "
                     "sneak attack while not sneaking; its engine's number "
                     "stands (ADR-093)",
                     aggressor->GetFormId());
      }
      if (hitData.isBashAttack && !kept.bash) {
        spdlog::warn("ActionListener::OnHit - E_HIT_BASH: {:x} claims a bash "
                     "it did not start; its engine's number stands (ADR-093)",
                     aggressor->GetFormId());
      }
      hitData.isPowerAttack = kept.power;
      hitData.isSneakAttack = kept.sneak;
      hitData.isBashAttack = kept.bash;
    }

    // ADR-096, one rule for every melee hit: a player's own and an NPC's its
    // host reports, on any actor, count when the defender, placed where the
    // reporting game saw it, stands within the attacker's reach. The
    // defender's positions are stamped as they arrive, so what the reporting
    // game showed at the strike is the defender as recorded that game's
    // round trip (the server's measured one) and its figures' smoothing
    // (hitInterpolationMs) before the report came, capped at
    // kMaxHitRewindMs; the defender is interpolated there. The bound is the
    // engine's edge, each actor's body extent its bound's (ForwardExtent),
    // plus the samples' own motion: the defender's travel across one report
    // spacing around that time and the attacker's since its newest record.
    // A humanoid's hit on a humanoid is also within its cone (HumanoidNpc)
    MpActor* targetActor = targetRef->AsActor();
    const bool playerSwing = aggressor == myActor;
    const bool hostedSwing =
      !playerSwing && partOne.worldState.HostOf(*aggressor) == myActor;
    if ((playerSwing || hostedSwing) && targetActor &&
        !IsBowOrCrossbowShot(hitData, &partOne.worldState)) {
      const auto now = std::chrono::steady_clock::now();
      const int64_t roundTripMs = partOne.RoundTripMs(rawMsgData.userId);
      const int64_t smoothingMs = partOne.worldState.hitInterpolationMs;
      const int64_t rewindMs =
        std::min<int64_t>(std::max<int64_t>(roundTripMs, 0) + smoothingMs,
                          WorldState::kMaxHitRewindMs);
      const auto seenAt = now - std::chrono::milliseconds(rewindMs);
      const auto halfSpacing =
        std::chrono::milliseconds(WorldState::kPositionSpacingMs / 2);
      const float targetTop = TopSpeed(*targetActor, partOne.worldState);
      const float aggressorTop = TopSpeed(*aggressor, partOne.worldState);
      const NiPoint3 targetPos = targetActor->PositionAt(seenAt, targetTop);
      const float tolerance =
        targetActor->TravelBetween(seenAt - halfSpacing, seenAt + halfSpacing,
                                   targetTop) +
        aggressor->TravelSinceRecord(
          now, std::chrono::milliseconds(WorldState::kPositionSpacingMs),
          aggressorTop);
      if (auto facts = MeleeFacts(*aggressor, *targetActor, targetPos,
                                  partOne.worldState)) {
        facts->tolerance = tolerance;
        const auto verdict = skymp::rules::melee_within_reach(*facts);
        const std::string line = fmt::format(
          "{:x} hits {:x}, judged by {:x}'s game (round trip {} ms, smoothing "
          "{} ms, rewind {} ms): the defender then at ({:.0f}, {:.0f}, "
          "{:.0f}), {:.0f} units off, edge {:.0f}, tolerance {:.0f}",
          aggressor->GetFormId(), targetActor->GetFormId(),
          myActor->GetFormId(), roundTripMs, smoothingMs, rewindMs,
          targetPos.x, targetPos.y, targetPos.z, facts->distance,
          verdict.bound - tolerance, tolerance);
        if (!verdict.allowed) {
          spdlog::warn("ActionListener::OnHit - E_HIT_REACH: {}; refused",
                       line);
          return;
        }
        spdlog::info("ActionListener::OnHit - within reach: {}", line);
      }
      const bool humanoids =
        (playerSwing || HumanoidNpc(*aggressor, partOne.worldState)) &&
        (partOne.serverState.UserByActor(targetActor) !=
           Networking::InvalidUserId ||
         HumanoidNpc(*targetActor, partOne.worldState));
      const auto cone = ConeFacts(*aggressor, *targetActor, targetPos,
                                  hitData.isPowerAttack, partOne.worldState);
      const auto coneVerdict = skymp::rules::melee_within_cone(cone);
      if (humanoids && !coneVerdict.allowed) {
        spdlog::warn("ActionListener::OnHit - E_HIT_CONE: {:x} hits {:x} "
                     "outside {:.0f} degrees of its heading {:.0f}; refused",
                     aggressor->GetFormId(), targetActor->GetFormId(),
                     coneVerdict.bound, cone.heading);
        return;
      }
    }
    // an arrow hits only as a shot the server
    // recorded, and once (a hosted actor's shots are its host's game's
    // reports under the actor's own id, claimed the same way); the engine
    // scales the arrow's damage by its draw at launch (Projectile::Launch),
    // so the number the hitter's engine reports holds the draw (ADR-093)
    if (bowShot) {
      const auto claim = partOne.ClaimShot(
        aggressor->GetFormId(), hitData.source, targetRef->GetPos());
      if (claim.check != PartOne::ShotCheck::Claimed) {
        spdlog::warn(
          "ActionListener::OnHit - {}: {:x} hits {:x} with {:x} "
          "{:.0f} units away; refused",
          claim.check == PartOne::ShotCheck::TooFar ? "E_HIT_RANGE"
                                                    : "E_HIT_NO_SHOT",
          aggressor->GetFormId(), targetRef->GetFormId(), hitData.source,
          (targetRef->GetPos() - aggressor->GetPos()).Length());
        return;
      }
      // a headshot may ride this hit
      partOne.NoteBowHit(aggressor->GetFormId(), targetRef->GetFormId());
    }
    OnWeaponHit(aggressor, targetRef, hitData, isUnarmed);
    return;
  }

  if (aggressor != myActor) {
    // a hosted
    // actor's hit with a weapon its record's hands lack ended here at debug
    // level, silent in the lab's log, and two server-made bandits in Bleak
    // Falls Temple never landed a hit on the server: the host's engine
    // dresses a server-made copy from the base's own roll (npc-puppet's Rule
    // A) while the record holds the server's, and nothing pins the two the
    // way a game-file actor's fate pins its hands. The hit stays dropped
    // (the server's number needs the server's weapon); the drop is said
    // once a minute per actor
    static std::unordered_map<uint32_t, std::chrono::steady_clock::time_point>
      lastWeaponDropLog;
    const auto now = std::chrono::steady_clock::now();
    auto& last = lastWeaponDropLog[aggressor->GetFormId()];
    if (last == std::chrono::steady_clock::time_point() ||
        now - last >= std::chrono::minutes(1)) {
      last = now;
      spdlog::info("ActionListener::OnHit - E_HIT_WEAPON: hosted {:x} hits "
                   "{:x} with {:x}, which its record's hands lack ({} in its "
                   "inventory); dropped",
                   aggressor->GetFormId(), hitData.target, hitData.source,
                   aggressor->GetInventory().HasItem(hitData.source)
                     ? "held unequipped"
                     : "absent");
    }
    return;
  }

  if (aggressor->GetInventory().HasItem(hitData.source) == false) {
    spdlog::debug("{:x} actor has no {:x} weapon and can't attack",
                  hitData.aggressor, hitData.source);
  }

  spdlog::debug("{:x} weapon is not equipped by {:x} actor and cannot be used",
                hitData.source, hitData.aggressor);
}

void ActionListener::OnUpdateAnimVariables(
  const RawMessageData& rawMsgData, const UpdateAnimVariablesMessage& msg)
{
  const MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!myActor) {
    throw std::runtime_error("Unable to change values without Actor attached");
  }

  SendToNeighbours(myActor->idx, rawMsgData);
}

void ActionListener::OnSpellCast(const RawMessageData& rawMsgData,
                                 const SpellCastMessage& msg)
{
  MpActor* myActor = partOne.serverState.ActorByUser(rawMsgData.userId);

  if (!myActor) {
    throw std::runtime_error("Unable to change values without Actor attached");
  }

  MpActor* caster = nullptr;

  SpellCastData spellCastData = msg.data;

  if (spellCastData.caster == 0x14 ||
      spellCastData.caster == myActor->GetFormId()) {
    caster = myActor;
    spellCastData.caster = caster->GetFormId();
  } else {
    caster = &partOne.worldState.GetFormAt<MpActor>(spellCastData.caster);
    // a hosted caster is its cell's host's;
    // an actor a user plays is nobody's to report for
    if (partOne.serverState.UserByActor(caster) != Networking::InvalidUserId ||
        partOne.worldState.HostOf(*caster) != myActor) {
      spdlog::error(
        "SendToNeighbours - No permission to send OnSpellCast with "
        "caster actor {:x}",
        caster->GetFormId());
      return;
    }
  }

  if (spellCastData.target == 0x14) {
    spellCastData.target = myActor->GetFormId();
  }

  if (caster->IsDead()) {
    // ADR-050 decision 3: a player's rule, as OnHit's
    spdlog::info(fmt::format(
      "{:x} actor is dead and can't spell cast{}", caster->GetFormId(),
      caster->IsCreatedAsPlayer() ? ". requesting respawn in order to fix "
                                    "death state"
                                  : ""));
    if (caster->IsCreatedAsPlayer()) {
      caster->RespawnWithDelay(true);
    }
    return;
  }

  // the launch a target-location cast
  // carries is the point the caster's game picked along its aim, which each
  // neighbour's game launches the spell at (R1). Its game picks no farther
  // than the spell's ray from the caster's magic node (LaunchRay), a node
  // within kMaxLaunchOffsetUnits of where the server has the caster, as a
  // bow's launch is; a point beyond the two goes to no other game. The cast
  // itself stands, and every relay below carries it without the launch, so
  // the neighbours place it as they did before casts carried one
  if (spellCastData.hasLaunch) {
    const auto ray = LaunchRay(partOne.worldState, spellCastData.spell);
    const float distance =
      (NiPoint3(spellCastData.originX, spellCastData.originY,
                spellCastData.originZ) -
       caster->GetPos())
        .Length();
    if (!ray || distance > *ray + kMaxLaunchOffsetUnits) {
      spdlog::warn("ActionListener::OnSpellCast - E_SPELL_ORIGIN: {:x} "
                   "launched {:x} {:.0f} units from its position, its ray "
                   "{:.0f}; relayed without the launch",
                   caster->GetFormId(), spellCastData.spell, distance,
                   ray.value_or(0.f));
      spellCastData.hasLaunch = false;
      spellCastData.originX = 0.f;
      spellCastData.originY = 0.f;
      spellCastData.originZ = 0.f;
      spellCastData.launchAngleX = 0.f;
      spellCastData.launchAngleZ = 0.f;
      // the launch's surface goes with the launch (the rune's glyph)
      spellCastData.decal.reset();
    }
  }

  // the hand the cast comes from (the
  // validator holds castingSource to 0 to 3)
  const auto hand =
    static_cast<uint8_t>(std::clamp(spellCastData.castingSource, 0, 3));

  // A cast's end ends that hand's stream whatever the hand holds by now (it
  // used to need the spell still equipped, so a changed hand lost the stop),
  // and reaches every other screen (reliable: a lost end left an observer's
  // figure casting). Every relay below is the cast as
  // resolved (RelayCast): the client's bytes named their caster 0x14 when
  // the client chose, which each neighbour's game reads as its own player
  if (spellCastData.interruptCast) {
    EndSelfStream(partOne.worldState, *caster, spellCastData.spell);
    partOne.EndCast(caster->GetFormId(), hand);
    // a stream delivered to its target that ended before any hit: its start
    // never reached the other games, so neither does its end
    if (pendingCastRelays.erase({ caster->GetFormId(), hand }) > 0) {
      spdlog::info("ActionListener::OnSpellCast - {:x} ended {:x} in hand "
                   "{} before it hit anyone; not relayed",
                   caster->GetFormId(), spellCastData.spell, hand);
      return;
    }
    // the one line for a relayed end, as a relayed start has its own below:
    // without it, the log could not tell an end the server relayed
    // from one it never received
    const size_t games = RelayCast(*caster, *myActor, spellCastData);
    spdlog::info("ActionListener::OnSpellCast - {:x} ended {:x} in hand "
                 "{}{}; relayed to {} game(s)",
                 caster->GetFormId(), spellCastData.spell, hand,
                 caster == myActor ? "" : " (hosted, by its host's report)",
                 games);
    return;
  }

  const auto equipment = caster->GetEquipment();

  // a player's shout comes from the voice with
  // a shout in the voice slot, and the shouts rule judges it against the
  // server's record. An accepted one starts its recovery and waits for its
  // hits as a cast does, and every screen draws it as a spell's cast: the
  // animation relay plays the figure's shoutStart, and the cast launches
  // the breath from the figure's voice (without it the shouter moved
  // as though shouting with no breath on the other screen). Its damage
  // stays the server's, from the shouter's own hits
  if (const auto shout = VoiceShout(equipment, partOne.worldState);
      shout && hand == 2 && caster == myActor) {
    const auto facts =
      VoiceFactsOf(*caster, *shout, spellCastData.spell, partOne.worldState);
    // ADR-063, ownership, not permission: the voice's
    // recovery is its player's own game's, whose engine gates the voice and
    // whose wait or sleep ends a recovery the server's wall clock never sees
    // end (a shout after a rest the server refused was
    // refused here on that count, never relayed, and the other screen saw no
    // throw). A shout inside the server's count stands; the count is said
    // where it disagrees and starts again from this shout
    const uint64_t countedMs =
      partOne.VoiceRecoveryLeftMs(caster->GetFormId());
    const auto check = partOne.Shout(caster->GetFormId(), facts);
    if (check == PartOne::VoiceCheck::Early) {
      spdlog::info("ActionListener::OnSpellCast - {:x} shouts {:x} with spell "
                   "{:x} with {:.1f} s of the server's count of its last "
                   "recovery left; its game's word stands",
                   caster->GetFormId(), *shout, spellCastData.spell,
                   countedMs / 1000.0);
    } else if (check != PartOne::VoiceCheck::Accepted) {
      spdlog::warn("ActionListener::OnSpellCast - {}: {:x} shouts {:x} "
                   "with spell {:x} (variation {}, words unlocked {:#b}); "
                   "refused",
                   VoiceRefusalCode(check), caster->GetFormId(), *shout,
                   spellCastData.spell, facts.variation, facts.wordsUnlocked);
      return;
    }
    partOne.StartCast(caster->GetFormId(), spellCastData.spell, hand,
                      caster->GetPos(), spellCastData.isDualCasting);
    spdlog::info("ActionListener::OnSpellCast - {:x} shouts {:x}, variation "
                 "{} (spell {:x}); recovers in {:.1f} s",
                 caster->GetFormId(), *shout, facts.variation,
                 spellCastData.spell,
                 partOne.VoiceRecoveryLeftMs(caster->GetFormId()) / 1000.0);
    EndConcealment(partOne, *caster, spellCastData.spell);
    RunSelfSpell(partOne.worldState, *caster, spellCastData.spell);
    RelayCast(*caster, *myActor, spellCastData);
    return;
  }

  // A staff's cast names the staff's enchantment, an ENCH no hand slot
  // holds. It is the cast of the hand whose worn weapon in the caster's
  // record is a staff (libespm WEAP DNAM's animType Staff) with the form an
  // ENCH of the files: taken and relayed, recorded unvalidated, as the
  // caster's game owns its cast. The form is held to an enchantment, not to
  // the staff record's own EITM. The caster's platform sends a staff's cast
  // with the staff's enchantment (EventHandler.cpp)
  const bool staffCast = [&]() {
    if (hand > 1 || !partOne.HasEspm()) {
      return false;
    }
    const auto rec =
      partOne.GetEspm().GetBrowser().LookupById(spellCastData.spell).rec;
    if (!rec || rec->GetType() != espm::ENCH::kType) {
      return false;
    }
    return HoldsStaff(equipment, partOne.worldState,
                      hand == 1 ? Inventory::Worn::Right
                                : Inventory::Worn::Left);
  }();
  if (staffCast) {
    spdlog::info("[verb:spell-cast] {:x} casts {:x} from the staff in its {} "
                 "hand: taken unvalidated (R2) and relayed",
                 caster->GetFormId(), spellCastData.spell,
                 hand == 1 ? "right" : "left");
  }

  if (!staffCast && equipment.IsSpellEquipped(spellCastData.spell) == false) {
    if (caster == myActor) {
      spdlog::info("ActionListener::OnSpellCast - spell {0:x} not "
                   "found in equipment",
                   spellCastData.spell);
      return;
    }
    // ADR-050: a hosted caster's
    // spell its record's hands lack is its host's engine's (a template's or
    // a leveled list's the server does not walk, or a power cast from no
    // slot): recorded unvalidated (R2) when the form is a spell at
    // all, so its hits are claimed against this cast as any cast's are
    const auto rec = partOne.HasEspm()
      ? partOne.GetEspm().GetBrowser().LookupById(spellCastData.spell).rec
      : nullptr;
    if (!rec || rec->GetType() != espm::SPEL::kType) {
      spdlog::warn("ActionListener::OnSpellCast - E_CAST_FORM: {:x} by {:x} "
                   "casts {:x}, which is no spell; refused",
                   caster->GetFormId(), myActor->GetFormId(),
                   spellCastData.spell);
      return;
    }
    spdlog::info("[verb:npc-stream] E_CAST_UNKNOWN: {:x} by {:x} casts {:x}, "
                 "which its record's hands lack; recorded unvalidated (the "
                 "host's engine's list)",
                 caster->GetFormId(), myActor->GetFormId(),
                 spellCastData.spell);
  }

  // the cast waits for its hit (a stream stays open until its end), and
  // every screen draws it; one delivered to its target (touch, target
  // actor) is drawn there only once its first hit names the target (playtest
  // twenty-three: the caster's guess at
  // the target was 0 at every Shadowbond and Azure Reconstruction cast)
  const auto started =
    partOne.StartCast(caster->GetFormId(), spellCastData.spell, hand,
                      caster->GetPos(), spellCastData.isDualCasting);
  if (started == PartOne::CastStart::Continued) {
    // the stream already open in this hand, reported again (a
    // hosted vampire's drain about every 0.17 s): it keeps its count, and
    // nothing is relayed, run or raised again (wire-rules
    // casts::Casts::continues)
    spdlog::debug("ActionListener::OnSpellCast - {:x} cast {:x} in hand {}: "
                  "its open stream, reported again; continued",
                  caster->GetFormId(), spellCastData.spell, hand);
    return;
  }
  const bool relayAtFirstHit = started == PartOne::CastStart::RelayAtFirstHit;
  EndConcealment(partOne, *caster, spellCastData.spell);
  RunSelfSpell(partOne.worldState, *caster, spellCastData.spell);

  // a spell the server names as a
  // teleport moves its caster in the caster's own game (the engine places
  // its marker, a mod's script moves the player), and the server takes that
  // one jump within its reach of where the caster stood, for the entry's
  // wait. Its cast reaches no other game unless the entry relays it: a
  // neighbour's figure would launch it there, and the marker's script would
  // move that game's own player. A return (reach 0,
  // back where it cast) is relayed: its Self cast makes the figure
  // invisible, and the figure's effect script is blanked there.
  const float teleportReach = partOne.TeleportReach(spellCastData.spell);
  const bool teleport = teleportReach >= 0.f;
  if (teleport && caster == myActor) {
    const uint64_t waitMs = partOne.TeleportWaitMs(spellCastData.spell);
    partOne.PermitCastJump(
      caster->GetFormId(),
      caster->GetCellOrWorld().ToFormId(partOne.worldState.espmFiles),
      caster->GetPos(), teleportReach, waitMs);
    // the look on other screens: the mod's script plays the teleport's
    // effects in the caster's game alone, so the entry's look plays its
    // vanish on the caster's figure in every other game until the landing
    // (MovementValidation, PartOne::PlayTeleportLanding)
    partOne.PlayTeleportVanish(*caster, spellCastData.spell, waitMs);
  }
  if (teleport && !partOne.TeleportRelays(spellCastData.spell)) {
    spdlog::info("ActionListener::OnSpellCast - {:x} cast teleport {:x}, "
                 "reach {}; not relayed",
                 caster->GetFormId(), spellCastData.spell, teleportReach);
  } else {
    if (teleport) {
      spdlog::info("ActionListener::OnSpellCast - {:x} cast teleport {:x}, "
                   "reach {}; relayed",
                   caster->GetFormId(), spellCastData.spell, teleportReach);
    }
    if (relayAtFirstHit) {
      pendingCastRelays[{ caster->GetFormId(), hand }] = spellCastData;
      spdlog::info("ActionListener::OnSpellCast - {:x} cast {:x} in hand {}, "
                   "delivered to its target; relay waits for its first hit",
                   caster->GetFormId(), spellCastData.spell, hand);
    } else {
      // the one info line for an accepted aimed or self cast relayed at
      // once; the target-delivered, teleport, shout and ended casts have
      // their own lines above. The lab counts a hosted caster's casts by it
      // (a creature's casts were countable only from
      // the watcher's puppet casts before)
      spdlog::info("ActionListener::OnSpellCast - {:x} cast {:x} in hand {} "
                   "at {:x}{}; relayed",
                   caster->GetFormId(), spellCastData.spell, hand,
                   spellCastData.target,
                   caster == myActor ? "" : " (hosted, by its host's report)");
      RelayCast(*caster, *myActor, spellCastData);
    }
  }

  auto& browser = partOne.worldState.GetEspm().GetBrowser();

  const std::array<VarValue, 1> args{ VarValue(
    std::make_shared<EspmGameObject>(
      browser.LookupById(spellCastData.spell))) };

  caster->SendPapyrusEvent("OnSpellCast", args.data(), args.size());

  const auto targetRef = std::dynamic_pointer_cast<MpObjectReference>(
    partOne.worldState.LookupFormById(spellCastData.target));

  if (!targetRef) {
    spdlog::info(
      "ActionListener::OnSpellCast - MpObjectReference not found for "
      "spellCastData.target {:x}",
      spellCastData.target);
    return;
  }

  // TODO: apply magic effects if this is not a fireball-like spell.
  // Previous attempt was not successful, so it was deleted.
}

void ActionListener::OnUnknown(const RawMessageData& rawMsgData)
{
  spdlog::warn("ActionListener::OnUnknown - Got unhandled message");
}

namespace {
// Whether `effect` changes Health, Magicka or Stamina, by the same reading as
// skyrim-platform Hooks.cpp's PlayerAddTarget::ChangesServerValue: a value,
// peak value, accumulate or value-and-parts modifier by its primary actor
// value, a dual modifier or an absorb by either
bool MovesServerValue(WorldState* worldState,
                      const espm::Effects::Effect& effect)
{
  try {
    const auto data =
      espm::GetData<espm::MGEF>(effect.effectId, worldState).data;
    auto server = [](espm::ActorValue av) {
      return av == espm::ActorValue::Health ||
        av == espm::ActorValue::Magicka || av == espm::ActorValue::Stamina;
    };
    using Type = espm::MGEF::EffectType;
    switch (data.effectType) {
      case Type::ValueMod:
      case Type::PeakValueMod:
      case Type::AccumulateMagnitude:
      case Type::ValueAndParts:
        return server(data.primaryAV);
      case Type::Dual:
      case Type::Absorb:
        return server(data.primaryAV) || server(data.secondaryAV);
      default:
        return false;
    }
  } catch (std::exception&) {
    return false;
  }
}
}

void ActionListener::OnSpellHit(MpActor* aggressor,
                                MpObjectReference* targetRef,
                                const HitData& hitData, float magnitudeScale,
                                bool dualCast, bool reached)
{
  SendPapyrusOnHitEvent(aggressor, targetRef, hitData);

  auto* targetActorPtr = targetRef ? targetRef->AsActor() : nullptr;
  if (!targetActorPtr) {
    return; // Not an actor, damage calculation is not needed
  }

  // the spell's effects run through the
  // effect rule at the claim's scale: a stream's hit counts its seconds at
  // once (spell-cast's claim), a fire-and-forget spell's effects by their
  // records; every value they touch, not Health alone (shock's Magicka,
  // frost's Stamina), and the ones with a duration keep running
  std::vector<espm::Effects::Effect> effects;
  bool stream = false;
  try {
    // a spell's cast type (SPIT), or a staff's enchantment's (ENIT)
    if (IsSpellRecord(partOne.worldState, hitData.source)) {
      const auto spell =
        espm::GetData<espm::SPEL>(hitData.source, &partOne.worldState);
      stream = spell.spellItem &&
        spell.spellItem->castType == espm::SPEL::CastType::Concentration;
    } else {
      stream = espm::GetData<espm::ENCH>(hitData.source, &partOne.worldState)
                 .castType == espm::ENCH::kCastConcentration;
    }
    effects = MpActor::EffectsOf(&partOne.worldState, hitData.source);
  } catch (std::exception& e) {
    spdlog::warn("OnSpellHit - spell {:x}: {}", hitData.source, e.what());
    return;
  }
  const float scale = std::isfinite(magnitudeScale) && magnitudeScale > 0.f
    ? magnitudeScale
    : 0.f;
  // an ethereal target takes nothing from
  // another's spell (a heal from another included, for now)
  if (aggressor != targetActorPtr &&
      targetActorPtr->HasRunningEffectOfType(
        espm::MGEF::EffectType::Etherealize)) {
    spdlog::info("OnSpellHit - {:x}'s {:x} reaches {:x}, which is ethereal: "
                 "nothing applied",
                 aggressor->GetFormId(), hitData.source,
                 targetActorPtr->GetFormId());
    return;
  }
  // ADR-029's first
  // allowlist entry: a spell the server names as a scripted kill has its
  // script's arithmetic run here, from the claimed hit, before the record's
  // other effects, as the script runs at its effect's start with the
  // target's Health as it stands; the target dies in every game or in none
  if (aggressor != targetActorPtr &&
      partOne.IsScriptedKillSpell(hitData.source)) {
    partOne.ClaimScriptedKill(*aggressor, *targetActorPtr, hitData.source,
                              effects);
  }
  const float healthBefore = targetActorPtr->GetActorValues().healthPercentage;
  targetActorPtr->ApplyEffects(hitData.source, effects, scale,
                               aggressor->GetFormId(), stream, dualCast, 0.f,
                               reached);
  // ADR-048's B: the hit the server
  // numbered, a death report's evidence (a self cast is no hit taken)
  if (aggressor != targetActorPtr) {
    const auto hitTime = std::chrono::steady_clock::now();
    targetActorPtr->NoteHitBy(aggressor->GetFormId(), hitTime);
    // the server lowered the target's Health by the spell's own number, as
    // OnWeaponHit does by the weapon's: a host's higher report inside the
    // hold (wire-rules hosted_state.rs, LOWERED_HOLD_MS) is its engine
    // before the hit, or its regeneration since, and is dropped
    if (targetActorPtr->GetActorValues().healthPercentage < healthBefore) {
      targetActorPtr->SetLastHitTakenTime(hitTime);
    }
  }
  // "Reanimation is any player's, on any
  // body", ADR-060: a reanimate's accepted hit on a dead body hands the
  // body to the caster's seat, whose engine ran the spell and runs the
  // effect; its samples stand the record up (the hosted-state rule). The
  // claim asks the Reanimate effect's conditions first (ADR-039,
  // ClaimReanimated)
  if (targetActorPtr->IsDead() &&
      ReanimateEffectOf(&partOne.worldState, effects).has_value()) {
    // the stamp a placed corpse's stand-up is read against
    // (OnHostedActorState), with the spell and its caster,
    // whose effects the stand-up applies
    targetActorPtr->NoteReanimateAccepted(std::chrono::steady_clock::now(),
                                          hitData.source,
                                          aggressor->GetFormId());
    ClaimReanimated(*aggressor, *targetActorPtr, hitData.source, effects);
  }

  // a spell's Stagger effect (Unrelenting
  // Force's push) staggers its target by the effect's magnitude, played in
  // the target's game as a weapon's stagger is, since the server decides a
  // player's staggers (assuming the engine's stagger at
  // Unrelenting Force's 1.5
  // knocks the target down, to read on the lab)
  float spellStagger = 0.f;
  bool anyHostileEffectHeld = false;
  for (const auto& effect : effects) {
    // a perk's rider (the Impact perk's stagger on every Firebolt, read in
    // the lab's logs: 67 of 91 hits staggered with no perk) is judged by its
    // conditions as ApplyEffects' effects are (ADR-039: HasPerk is
    // unknown to the server before M5, so it refuses and logs)
    const bool gated = aggressor != targetActorPtr
      ? !MpActor::EffectConditionsHold(&partOne.worldState, effect,
                                       hitData.source, *targetActorPtr,
                                       *aggressor)
      : MpActor::IsConditionGated(&partOne.worldState, effect);
    if (gated) {
      continue;
    }
    // a hit begins
    // a fight only through an effect whose record is hostile or
    // detrimental. A heal held on another player (Healing Hands) begins
    // nothing, as the engine's neighbours only remark on a non-hostile
    // spell (SayOnHitByMagicEffectScript's non-hostile topic). An effect
    // whose record the server cannot read counts as hostile, as every held
    // effect did before
    try {
      const auto mgef =
        espm::GetData<espm::MGEF>(effect.effectId, &partOne.worldState);
      if (mgef.data.IsFlagSet(espm::MGEF::Flags::Hostile) ||
          mgef.data.IsFlagSet(espm::MGEF::Flags::Detrimental)) {
        anyHostileEffectHeld = true;
      }
      if (mgef.data.effectType == espm::MGEF::EffectType::Stagger) {
        spellStagger = std::max(spellStagger, effect.magnitude * scale);
      }
    } catch (std::exception&) {
      anyHostileEffectHeld = true;
    }
  }
  if (spellStagger > 0.f && aggressor != targetActorPtr &&
      targetActorPtr->GetChangeForm().actorValues.healthPercentage > 0.f) {
    PlayStagger(*aggressor, *targetActorPtr, spellStagger,
                fmt::format("spell {:x}", hitData.source));
  }

  spdlog::info("OnSpellHit - Target {0:x} is hit by {1:x} spell at {2} times "
               "its magnitudes ({3}). By caster: {4:x}",
               targetActorPtr->GetFormId(), hitData.source, scale,
               stream ? "a stream's seconds" : "once", aggressor->GetFormId());

  // a spell hit begins a fight as a weapon's does (ADR-023), once a hostile
  // effect of it held: a hit whose every effect its conditions refuse (a
  // cloak's proc on a peaceful neighbour, which the engine itself never
  // reports) begins nothing (ADR-039), and neither does a heal
  if (anyHostileEffectHeld) {
    NotifyHostility(*aggressor, *targetActorPtr,
                    std::chrono::steady_clock::now());
  }

  // another actor's spell whose every
  // effect moves Health, Magicka or Stamina has its numbers here (R0,
  // ADR-028), but its effects' scripts run only where an effect lands, in the
  // victim's own game (ADR-031): a vampire's drain's
  // VampireAbsorbHealthScript rolls Sanguinare Vampiris at OnEffectStart. An
  // aimed cast's relay carries no target, so the victim's game is told the
  // spell landed: the caster's figure applies it to that game's player,
  // whose EffectAdded zeroes its numbers (skyrim-platform Hooks.cpp
  // PlayerEffectAdded) and runs its scripts. Once a contact: a stream's hits
  // within a second of the last delivery are the same contact (assuming
  // the engine starts a concentration effect once a contact, not once a
  // hit)
  if (aggressor != targetActorPtr && !aggressor->IsCreatedAsPlayer() &&
      partOne.serverState.UserByActor(targetActorPtr) !=
        Networking::InvalidUserId &&
      !effects.empty() &&
      std::all_of(effects.begin(), effects.end(), [&](const auto& effect) {
        return MovesServerValue(&partOne.worldState, effect);
      })) {
    DeliverSpellLanding(*aggressor, *targetActorPtr, hitData.source);
  }
}

void ActionListener::DeliverSpellLanding(MpActor& caster, MpActor& target,
                                         uint32_t spell)
{
  static std::map<std::tuple<uint32_t, uint32_t, uint32_t>,
                  std::chrono::steady_clock::time_point>
    lastDelivery;
  // the victim's own game runs the caster: its engine's own hit already
  // lands on its player, zeroed, scripts run
  if (WorldState* worldState = caster.GetParent();
      worldState && worldState->HostOf(caster) == &target) {
    return;
  }
  // an aimed fire-and-forget spell's relay already flies its
  // bolt at the victim in the victim's own game (RemoteServer's cast on the
  // puppet, castSpellImmediate's projectile branch with the caster's launch,
  // skyrim-platform MagicApi.cpp), and that bolt is the landing there. The
  // engine's DoCombatSpellApply launches a second one from the caster: on
  // the victim's seat each of three hitting firebolts 0x7e882
  // launched twice, the second within 10 ms of this function's delivery
  // (the client's log read against the server's,
  // c2's clock 2.99 s behind), and the two that missed launched once. Such
  // a spell gets no delivery. The code assumes the relayed bolt's hit on the
  // victim's player runs that game's AddTarget, its numbers zeroed at the
  // effect's add (skyrim-platform Hooks.cpp PlayerEffectAdded) and its
  // scripts run; a stream's relayed missiles follow the copy's aim instead,
  // so a stream keeps the delivery. A
  // form that is no
  // spell (a staff's enchantment) is never relayed as a cast (E_CAST_FORM)
  // and keeps it too
  if (WorldState* worldState = caster.GetParent(); worldState) {
    try {
      const auto record = espm::GetData<espm::SPEL>(spell, worldState);
      if (record.spellItem &&
          record.spellItem->castType == espm::SPEL::CastType::FireAndForget &&
          record.spellItem->delivery == espm::SPEL::Delivery::Aimed) {
        spdlog::info("[verb:magic-effects] {:x}'s {:x} landed on {:x}: no "
                     "delivery, its relayed bolt is the landing in that "
                     "game",
                     caster.GetFormId(), spell, target.GetFormId());
        return;
      }
    } catch (const std::exception& e) {
      spdlog::warn("[verb:magic-effects] {:x}'s {:x}: its record unread for "
                   "the landing ({}); delivered as before",
                   caster.GetFormId(), spell, e.what());
    }
  }
  const auto now = std::chrono::steady_clock::now();
  // contacts older than the window are forgotten
  for (auto it = lastDelivery.begin(); it != lastDelivery.end();) {
    if (now - it->second >= std::chrono::seconds(1)) {
      it = lastDelivery.erase(it);
    } else {
      ++it;
    }
  }
  auto& last = lastDelivery[{ caster.GetFormId(), spell, target.GetFormId() }];
  const bool sameContact = last.time_since_epoch().count() != 0 &&
    now - last < std::chrono::seconds(1);
  last = now;
  if (sameContact) {
    return;
  }
  SpSnippetObjectArgument spellArg;
  spellArg.formId = spell;
  spellArg.type = "Spell";
  SpSnippetObjectArgument player;
  player.formId = 0x14;
  player.type = "ObjectReference";
  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    args{ spellArg, player };
  SpSnippet("Actor", "DoCombatSpellApply", args, caster.GetFormId())
    .Execute(&target, SpSnippetMode::kNoReturnResult);
  spdlog::info("[verb:magic-effects] {:x}'s {:x} landed on {:x}: applied in "
               "its own game, numbers zeroed there, scripts run (playtest "
               "51's infection)",
               caster.GetFormId(), spell, target.GetFormId());
}

void ActionListener::OnWeaponHit(MpActor* aggressor,
                                 MpObjectReference* targetRef, HitData hitData,
                                 [[maybe_unused]] bool isUnarmed)
{
  const auto currentHitTime = std::chrono::steady_clock::now();

  auto* targetActorPtr = targetRef ? targetRef->AsActor() : nullptr;

  // whether the hit was blocked is the
  // server's, from its own records (wire-rules block), never the attacker's
  // game's verdict, which saw the target's block a round trip late; scripts
  // hear the server's (OnHit's abHitBlocked)
  const float blockedShare = targetActorPtr
    ? BlockedShare(*aggressor, *targetActorPtr, hitData, partOne.worldState)
    : 0.f;
  if (hitData.isHitBlocked != (blockedShare > 0.f)) {
    spdlog::info("OnWeaponHit - {:x} hits {:x}: blocked {} in the attacker's "
                 "game, {} by the server's records",
                 aggressor->GetFormId(), hitData.target, hitData.isHitBlocked,
                 blockedShare > 0.f);
  }
  hitData.isHitBlocked = blockedShare > 0.f;

  SendPapyrusOnHitEvent(aggressor, targetRef, hitData);

  if (!targetActorPtr) {
    return; // Not an actor, damage calculation is not needed
  }

  auto& targetActor = *targetActorPtr;

  const auto lastHitTimeAnyTarget = aggressor->GetLastHitTime(std::nullopt);
  const std::chrono::duration<float> timePassedAnyTarget =
    currentHitTime - lastHitTimeAnyTarget;

  constexpr float kSplashTimeWindow = 0.1f;
  constexpr size_t kMaxSplashTargets = 4;

  // Splash attack detection. Non-vanilla feature, fixes anticheat-vs-mod
  // issues
  const bool isSplash = timePassedAnyTarget.count() < kSplashTimeWindow;

  if (isSplash) {
    spdlog::info("Splash attack detected from aggressor {:x} to target {:x}",
                 aggressor->GetFormId(), targetActor.GetFormId());

    // Check if THIS specific target was hit recently
    auto lastHitSpecific = aggressor->GetLastHitTime(targetActor.GetFormId());
    std::chrono::duration<float> timeSinceSpecific =
      currentHitTime - lastHitSpecific;

    // If the specific target was hit faster than the splash window
    if (timeSinceSpecific.count() < kSplashTimeWindow) {
      spdlog::warn("Splash attack from {:x} to {:x} ignored, target hit "
                   "too recently",
                   aggressor->GetFormId(), targetActor.GetFormId());
      return;
    }

    if (aggressor->CountRecentHits(std::chrono::duration<float>(
          kSplashTimeWindow)) >= kMaxSplashTargets) {
      spdlog::warn("Splash attack from {:x} to {:x} ignored, too many "
                   "targets hit recently",
                   aggressor->GetFormId(), targetActor.GetFormId());
      return;
    }
  } else if (!CanHit(*aggressor, hitData, timePassedAnyTarget)) {
    WorldState* espmProvider = targetActor.GetParent();
    auto weapDNAM =
      espm::GetData<espm::WEAP>(hitData.source, espmProvider).weapDNAM;
    float expectedAttackTime = (1.1 * (1 / weapDNAM->speed)) -
      (1.1 * (1 / weapDNAM->speed) * (weapDNAM->speed <= 0.75 ? 0.45 : 0.3));
    spdlog::debug(
      "OnWeaponHit - Target {0:x} is not available for attack due to fast "
      "attack speed. Weapon: {1:x}. Elapsed time: {2}. Expected attack "
      "time: "
      "{3}",
      hitData.target, hitData.source, timePassedAnyTarget.count(),
      expectedAttackTime);
    return;
  }

  // if (IsDistanceValid(*aggressor, targetActor, hitData) == false) {
  //   float distance =
  //     std::sqrt(GetSqrDistanceToBounds(*aggressor, targetActor));

  //   // TODO: fix bounding boxes for creatures such as chicken, mudcrab,
  //   etc float reachPveHotfixMult =
  //     (aggressor->GetBaseId() <= 0x7 && targetActor.GetBaseId() <= 0x7)
  //     ? 1.f
  //     : std::numeric_limits<float>::infinity();

  //   float reach = GetReach(*aggressor, hitData.source,
  //   reachPveHotfixMult); uint32_t aggressorId = aggressor->GetFormId();
  //   uint32_t targetId = targetActor.GetFormId();
  //   spdlog::debug(
  //     fmt::format("{:x} actor can't reach {:x} target because distance {}
  //     is
  //     "
  //                 "greater then first actor attack radius {}",
  //                 aggressorId, targetId, distance, reach));
  //   return;
  // }

  ActorValues currentActorValues = targetActor.GetChangeForm().actorValues;

  float healthPercentage = currentActorValues.healthPercentage;

  // ADR-093: the damage is the number the hitter's
  // engine computed, its HitData.totalDamage (an arrow's draw, the power and
  // sneak multipliers and the perks are in it); the server checks above that
  // the hit happened and computes no number of its own. The block is the
  // victim's own: the share of the hit the hitter's engine saw blocked,
  // carried beside the number, is taken back out of it and the share the
  // victim's block stops by the server's records (blockedShare above)
  // applied, by the block rule (wire-rules block). The wire refuses a
  // negative or non-finite number and a share outside 0 to 1
  float damage = 0.f;
  if (hitData.damage) {
    const float seen = hitData.blockedShare.value_or(0.f);
    if (seen >= 1.f) {
      spdlog::warn("OnWeaponHit - E_HIT_WHOLE_BLOCK: {:x}'s engine saw its "
                   "hit on {:x} wholly blocked; its number {} holds nothing "
                   "to take the block back out of and stands",
                   aggressor->GetFormId(), hitData.target, *hitData.damage);
    }
    damage = skymp::rules::blocked_damage(*hitData.damage, seen, blockedShare);
  } else {
    spdlog::warn("OnWeaponHit - E_HIT_NO_NUMBER: {:x} hits {:x} with {:x} "
                 "and no damage of its engine's; it takes nothing",
                 aggressor->GetFormId(), hitData.target, hitData.source);
  }
  damage = damage < 0.f || !std::isfinite(damage) ? 0.f : damage;
  if (targetActor.IsGodMode()) {
    // TGM, no damage taken; the fight still
    // begins below
    damage = 0.f;
  }
  // an attack ends its attacker's
  // invisibility and ethereal state, and an ethereal target takes nothing
  // (no damage, no poison's dose, no stagger)
  EndConcealment(partOne, *aggressor);
  const bool ethereal =
    targetActor.HasRunningEffectOfType(espm::MGEF::EffectType::Etherealize);
  if (ethereal) {
    spdlog::info("OnWeaponHit - {:x} hits {:x}, which is ethereal: no damage",
                 aggressor->GetFormId(), targetActor.GetFormId());
    damage = 0.f;
  }
  float outBaseHealth = 0.f;
  currentActorValues.healthPercentage = CalculateCurrentHealthPercentage(
    targetActor, damage, healthPercentage, &outBaseHealth);

  currentActorValues.healthPercentage =
    currentActorValues.healthPercentage < 0.f
    ? 0.f
    : currentActorValues.healthPercentage;

  targetActor.NetSetPercentages(
    currentActorValues, aggressor,
    std::vector<espm::ActorValue>{ espm::ActorValue::Health });
  aggressor->SetLastHitTime(targetActor.GetFormId(), currentHitTime);
  targetActor.SetLastHitTakenTime(currentHitTime);
  // ADR-048's B: the hit the server numbered,
  // the evidence a death report naming this aggressor is checked against
  targetActor.NoteHitBy(aggressor->GetFormId(), currentHitTime);

  // the damage recorded for every weapon hit, at info as OnSpellHit's, so a
  // lab run can tell it from what the victim's game shows afterwards; the
  // blocked share is the server's own verdict, the victim's block, applied
  // to the number and heard by scripts
  spdlog::info("OnWeaponHit - {:x} hits {:x} with {:x} for {} damage "
               "(blocked share {}): health {} -> {} of base {}",
               aggressor->GetFormId(), hitData.target, hitData.source, damage,
               blockedShare, healthPercentage,
               currentActorValues.healthPercentage, outBaseHealth);

  NotifyHostility(*aggressor, targetActor, currentHitTime);

  // A poisoned weapon's hit runs the poison's effects on the target through
  // the effect rule, the attacker as caster, and spends a dose; the
  // attacker's game is told its inventory, so its ExtraPoison agrees. Assumes
  // the game spends a dose on a blocked hit as well. A brewed poison's mark
  // runs its definition's effects, the weapon as their source (the record
  // names no template for it)
  std::optional<CreatedForm> brewed;
  if (const auto poison = ethereal
        ? std::nullopt
        : aggressor->SpendPoisonDose(hitData.source, &brewed)) {
    const uint32_t source = brewed ? hitData.source : *poison;
    const auto effects = brewed
      ? MpActor::EffectsOfCreated(*brewed)
      : MpActor::EffectsOf(&partOne.worldState, *poison);
    targetActor.ApplyEffects(source, effects, 1.f, aggressor->GetFormId(),
                             false);
    spdlog::info("OnWeaponHit - {:x}'s {:x} carried poison {:x}{}: its "
                 "effects run on {:x}, a dose spent",
                 aggressor->GetFormId(), hitData.source, *poison,
                 brewed ? " (brewed)" : "", targetActor.GetFormId());
  }

  if (!ethereal) {
    RunEnchantedHit(*aggressor, targetActor, hitData);
  }

  // the engine's reaction skips a hit that killed, and one on an ethereal
  // target
  if (currentActorValues.healthPercentage > 0.f && !ethereal) {
    NotifyStagger(*aggressor, targetActor, hitData, damage > 0.f);
  }
}

// The weapon a hit names, worn in the aggressor's equipment with an
// enchantment (a file ENCH by id, a made one by its definition), runs that
// enchantment's effects on the target through the effect rule (as a poisoned
// hit does above: the server's numbers, the aggressor as caster), and the
// struck actor's own game is told to cast it from the aggressor's figure at
// its target (SpellCast, the instant slot, a made enchantment by createdSpell
// with spell 0): the victim's own game for a player, the host's for an NPC,
// so the effect plays where the target is simulated. The aggressor's own game
// ran the enchantment at its hit and is not told; a host that is the
// aggressor's game is skipped the same way. Assumes a relayed cast on a
// player lands with its Health number zeroed and its shader shown (Hooks.cpp
// PlayerEffectAdded), that the cast lands on an NPC its host simulates
// (MagicApi.cpp castSpellImmediate's touch branch), that on either it makes
// one effect with that game's engine add of the same hit from the
// aggressor's figure (Hooks.cpp EnchantedHitAdds), and that a host's engine
// number for an NPC is reconciled to the server's record. A game-file
// enchanted weapon runs its record's own
// enchantment (libespm WEAP's EITM) the same way
void ActionListener::RunEnchantedHit(MpActor& aggressor, MpActor& target,
                                     const HitData& hitData)
{
  const Equipment equipment = aggressor.GetEquipment();
  const Inventory::Entry* weapon = nullptr;
  for (const auto& e : equipment.inv.entries) {
    if (e.baseId != hitData.source || e.GetWorn() == Inventory::Worn::None) {
      continue;
    }
    if (!weapon || e.GetWorn() == Inventory::Worn::Right) {
      weapon = &e;
    }
  }
  if (!weapon) {
    return;
  }
  // the stack's own enchantment (made at the enchanter, or a file one an
  // enchanter put on it), else the weapon record's EITM (a game-file
  // enchanted weapon; libespm WEAP, its id read in the record's own
  // numbering)
  std::optional<uint32_t> fileEnchantment = weapon->enchantmentId;
  if (!weapon->createdEnchantment && !fileEnchantment && partOne.HasEspm()) {
    const auto lookup =
      partOne.GetEspm().GetBrowser().LookupById(hitData.source);
    if (const auto weap = espm::Convert<espm::WEAP>(lookup.rec)) {
      const uint32_t eitm =
        weap->GetData(partOne.worldState.GetEspmCache()).enchantmentFormId;
      if (eitm) {
        fileEnchantment = lookup.ToGlobalId(eitm);
      }
    }
  }
  if (!weapon->createdEnchantment && !fileEnchantment) {
    return;
  }

  const auto effects = weapon->createdEnchantment
    ? MpActor::EffectsOfCreated(*weapon->createdEnchantment)
    : MpActor::EffectsOf(&partOne.worldState, *fileEnchantment);
  if (effects.empty()) {
    return;
  }
  target.ApplyEffects(weapon->createdEnchantment ? hitData.source
                                                 : *fileEnchantment,
                      effects, 1.f, aggressor.GetFormId(), false);

  MpActor* owner = nullptr;
  if (partOne.serverState.UserByActor(&target) != Networking::InvalidUserId) {
    owner = &target;
  } else if (MpActor* host = target.HostedBy(); host && host != &aggressor) {
    owner = host;
  }
  const bool told = owner && owner != &aggressor;
  if (told) {
    SpellCastMessage relay;
    relay.data.caster = aggressor.GetFormId();
    relay.data.target = target.GetFormId();
    relay.data.spell = weapon->createdEnchantment ? 0u : *fileEnchantment;
    relay.data.createdSpell = weapon->createdEnchantment;
    relay.data.castingSource = 3;
    owner->SendToUser(relay, true);
  }
  spdlog::info(
    "[verb:magic-effects] {:x}'s hit with {:x} carried enchantment "
    "{}: {} effect(s) run on {:x}{}",
    aggressor.GetFormId(), hitData.source,
    weapon->createdEnchantment ? std::string("(made at the enchanter)")
                               : fmt::format("{:x}", *fileEnchantment),
    effects.size(), target.GetFormId(),
    told ? fmt::format(", its cast told to {:x}'s game", owner->GetFormId())
         : std::string(", no other game to tell"));
}

// the stagger the engine's own rule gives the
// hit (wire-rules stagger), played in the victim's game through the engine's
// start (TESModPlatform.Stagger, ID 37710) with the server's magnitude and
// the attacker's figure as its source; the victim's client relays the
// stagger's animation as any of its events. The victim's game never sees the
// hit, so it cannot stagger by itself.
void ActionListener::NotifyStagger(MpActor& aggressor, MpActor& target,
                                   const HitData& hitData, bool dealtDamage)
{
  const auto targetUser = partOne.serverState.UserByActor(&target);
  if (targetUser == Networking::InvalidUserId) {
    // ADR-050 decision 2: a hosted actor's
    // host game reacts to its own hits; a hit by another player's hand
    // reaches that game only as the server's cause, so the stagger is sent
    // to the host, whose engine is assumed to play it on the actor
    MpActor* host = target.HostedBy();
    if (!host || host == &aggressor || !partOne.worldState.npcEngineDeaths) {
      return;
    }
  }
  const std::string attackName =
    partOne.animationSystem.GetLastAttackStartName(aggressor);
  thread_local std::mt19937 rng{ std::random_device{}() };
  const auto roll =
    static_cast<uint8_t>(std::uniform_int_distribution<int>(0, 99)(rng));
  const float magnitude = skymp::rules::stagger_magnitude(
    StaggerSettingsOf(partOne.worldState),
    StaggerFactsOf(aggressor, target, hitData, attackName, true, dealtDamage,
                   partOne.worldState),
    roll);
  if (magnitude <= 0.f) {
    return;
  }
  PlayStagger(aggressor, target, magnitude,
              attackName.empty() ? std::string("hit") : attackName);
}

void ActionListener::PlayStagger(MpActor& aggressor, MpActor& target,
                                 float magnitude, const std::string& what)
{
  // the game that plays it: the victim's own, or its host's for a hosted
  // NPC (ADR-050 decision 2; the snippet runs on a player's actor alone,
  // SpSnippet::Execute)
  MpActor* executor = &target;
  if (partOne.serverState.UserByActor(&target) == Networking::InvalidUserId) {
    executor = target.HostedBy();
    if (!executor || executor == &aggressor) {
      return; // a hosted actor's host game reacts to its own hits
    }
  }
  SpSnippetObjectArgument player;
  player.formId = executor == &target ? 0x14 : target.GetFormId();
  player.type = "Actor";
  SpSnippetObjectArgument source;
  source.formId = aggressor.GetFormId();
  source.type = "Actor";
  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    args{ player, static_cast<double>(magnitude), source };
  SpSnippet("TESModPlatform", "Stagger", args, 0)
    .Execute(executor, SpSnippetMode::kNoReturnResult);
  if (executor != &target) {
    // the host's engine plays it and its relay carries the event to the
    // puppets (npc-stream); no second relay from here
    return;
  }

  // every game that sees the victim plays the stagger on its figure: the
  // engine's stagger in the victim's own game is an action its client never
  // hears as an animation event (IsStaggering in
  // that game, no staggerStart among its events), so the server relays the
  // event as the victim's own (deathService lets a relayed staggerStart
  // through; the victim's client draws no figure of itself). Its numChanges
  // stays clear of the victim's own counter, which a figure compares for
  // equality only (sync/animation.ts applyAnimation).
  static uint32_t serverAnimations = 0x40000000;
  UpdateAnimationMessage stagger;
  stagger.idx = target.GetIdx();
  stagger.data.animEventName = "staggerStart";
  stagger.data.numChanges = ++serverAnimations;
  for (auto* listener : target.GetActorListeners()) {
    listener->SendToUser(stagger, true);
  }
  spdlog::info("ActionListener::OnWeaponHit - stagger: {:x}'s {} on {:x} "
               "staggers it by {}",
               aggressor.GetFormId(), what, target.GetFormId(), magnitude);
}

namespace {
// a summon or thrall whose host names no target is told
// its fight again at most this often, a policy of the server's (TickFights'
// own period, as for a rejoin), not an engine number
constexpr uint64_t kMinionRetellMs = 1000;

// ADR-023, the players' notice: `victim`'s game starts combat between
// its figure of `aggressor` and its own player, Actor.StartCombat on the
// attacker's server id (the client maps it to its figure) aimed at 0x14,
// that client's player. A player struck (NotifyHostility's two players) and
// a minion's owner (ADR-077) hear the same notice
void TellPlayerOfFight(MpActor& aggressor, MpActor& victim)
{
  SpSnippetObjectArgument player;
  player.formId = 0x14;
  player.type = "Actor";
  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    args{ player };
  SpSnippet("Actor", "StartCombat", args, aggressor.GetFormId())
    .Execute(&victim, SpSnippetMode::kNoReturnResult);
}

// ADR-077 decision 4: a
// fight between two players is a fight between their two sides, each player
// with their summons and thralls (PartOne::SideOf, the one mapping). Every
// hit between the two sides, player to player, minion to player, player to
// minion and minion to minion, keeps the two players' pair in the fights
// table, so their fight ends only when no member of either side has struck
// the other for the quiet window (wire-rules hostility.rs FIGHT_QUIET_MS),
// and a minion still fighting the other side keeps it on. The table keeps
// actors' pairs and no sides (hostility.rs Fights), so the players' pair is
// hit here, beside the actors' own pair NotifyHostility goes on to hit. A hit
// between the two players themselves is their own pair, hit and told below
// as ADR-023 has it. An NPC, an NPC's summon or raise, a dead
// minion and a minion whose owner left are on no side, and a hit within one
// side is its own engine's. Two minions are two NPCs, which the fight rule
// never counts as a pair of their own (hostility.rs counted), so this runs
// ahead of that rule.
//
// A pair begun here tells both players' games, since neither engine saw a
// hit between the two players (ADR-023 tells one side only because the
// attacker's engine saw its own hit): each game StartCombat on its figure of
// the other player, aimed at its own player (the notice for a player's hit
// on a minion; the same notice since decision 4 for a minion's hit on a
// player or on a minion). The pair is a players' fight from then on:
// TickFights runs design A on it each tick (KeepThrallsInFight sends both
// players' thralls at the other player), stands the thralls down at its end,
// and the server refuses both players a wait until then (wire-rules rest.rs
// in_fight). On a player's first hit on a
// minion the owner's game gets a second StartCombat on the same figure in the
// same tick, aimed at the minion; whether the engine's StartCombat on
// an actor already in combat (39359, ghidra/notes/hostility-1-7-104.md) adds
// a target to its CombatGroup's targets (CommonLibSSE-NG
// include/RE/C/CombatGroup.h) or replaces the first is unread; if it
// replaces, the second undoes the owner's notice on the owner's seat. The read
// that settles it: after turbo-srv, the owner seat's self.combat and the
// attacker figure's combat target in the recorder trace, beside the music
// and compass dot
//
// ADR-077 decision 5 ("tolerated. we
// havent built a friends/faction/party thing yet though."): while both
// sides fight one enemy (PartOne::SharedEnemyOf) and no fight between them
// stands, a minion's hit on the other player or that player's minion is a
// stray one, tolerated as the engine tolerates the player's friendly fire
// in combat (assumed; PartOne::CountFriendHit: the
// masters' iFriendHitCombatAllowed inside fFriendHitTimer): it begins no
// pair and tells no game, and true is
// returned so NotifyHostility stops. A hit past the allowed count begins
// the sides' fight as decision 4 has it. A player's own hit is never a
// stray one, and a standing sides' fight is kept by every hit as before.
// No party system names an ally yet; when one is built, it decides who is
// one and this reads it
bool HitAcrossSides(PartOne& partOne, MpActor& aggressor, MpActor& target,
                    uint64_t nowMs)
{
  MpActor* aggressorSide = partOne.SideOf(aggressor);
  MpActor* targetSide = partOne.SideOf(target);
  if (!aggressorSide || !targetSide || aggressorSide == targetSide ||
      (aggressorSide == &aggressor && targetSide == &target)) {
    return false;
  }
  if (aggressorSide != &aggressor &&
      !partOne.GetFights().between(aggressorSide->GetFormId(),
                                   targetSide->GetFormId())) {
    const uint32_t enemy = partOne.SharedEnemyOf(aggressor, target);
    if (enemy != 0) {
      const auto hits = partOne.CountFriendHit(aggressor.GetFormId(),
                                               target.GetFormId(), nowMs);
      if (hits.tolerated) {
        spdlog::info("ActionListener::OnWeaponHit - hostility: minion {:x}'s "
                     "stray hit on {:x}, while the sides of {:x} and {:x} "
                     "both fight {:x}, is tolerated: {} of {} allowed in {} "
                     "s; no fight begins and no game is told (ADR-077 "
                     "decision 5)",
                     aggressor.GetFormId(), target.GetFormId(),
                     aggressorSide->GetFormId(), targetSide->GetFormId(),
                     enemy, hits.count, hits.allowed,
                     PartOne::FriendHitWindowSeconds());
        return true;
      }
      spdlog::info("ActionListener::OnWeaponHit - hostility: minion {:x}'s "
                   "hit on {:x}, while the sides of {:x} and {:x} both fight "
                   "{:x}, is past the allowed count: {} of {} allowed in {} "
                   "s (ADR-077 decision 5)",
                   aggressor.GetFormId(), target.GetFormId(),
                   aggressorSide->GetFormId(), targetSide->GetFormId(), enemy,
                   hits.count, hits.allowed,
                   PartOne::FriendHitWindowSeconds());
    }
  }
  if (!partOne.GetFights().hit(aggressorSide->GetFormId(),
                               targetSide->GetFormId(), nowMs)) {
    return false;
  }
  TellPlayerOfFight(*aggressorSide, *targetSide);
  TellPlayerOfFight(*targetSide, *aggressorSide);
  spdlog::info("ActionListener::OnWeaponHit - hostility: {:x} hit {:x}, "
               "between the sides of {:x} and {:x}: a fight between the two "
               "players begins, and both games are told (ADR-077 "
               "decision 4)",
               aggressor.GetFormId(), target.GetFormId(),
               aggressorSide->GetFormId(), targetSide->GetFormId());
  return false;
}
}

void ActionListener::TellHostOfFight(MpActor& aggressor, MpActor& target,
                                     MpActor& host)
{
  // the NPC's own engine: `host`'s game, Actor.StartCombat on the NPC aimed
  // at that game's figure of the attacker (the attacker's server id, which
  // SpSnippet keeps for an argument; the client maps it to the figure,
  // spSnippetService.ts deserializeArg)
  SpSnippetObjectArgument attacker;
  attacker.formId = aggressor.GetFormId();
  attacker.type = "Actor";
  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    attackerArgs{ attacker };
  SpSnippet("Actor", "StartCombat", attackerArgs, target.GetFormId())
    .Execute(&host, SpSnippetMode::kNoReturnResult);
  // the fight is made mutual in the host's engine, its figure of the
  // attacker starting combat with the NPC too, so the attacker is the
  // NPC's enemy as an NPC that struck it would be. The game
  // showed the NPC's StartCombat alone leaves a summon with no
  // target. The figure's own combat is the
  // ADR-023 notice's native on the same reference. Assumed until
  // a lab run reads it: the engine's target selection keeps a
  // target whose combat group targets the NPC (ghidra/notes/
  // hostility-1-7-104.md: IsHostileToActor reads the combat group, 38571)
  SpSnippetObjectArgument victim;
  victim.formId = target.GetFormId();
  victim.type = "Actor";
  const std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    victimArgs{ victim };
  SpSnippet("Actor", "StartCombat", victimArgs, aggressor.GetFormId())
    .Execute(&host, SpSnippetMode::kNoReturnResult);
}

// ADR-023: the attacker's engine marks
// the victim an enemy when its hit lands, but the victim's engine never sees
// that hit. When a hit begins a fight (the Rust rule's fights table), the
// victim's game starts combat between its figure of the attacker and its own
// player (0x14 on that client). The engine then refuses the victim a wait or
// a sleep with the attacker near, as it does the attacker;
// PartOne::TickFights ends the fight on both games. A
// hosted NPC is a party too: the table is
// what IsHostileToActor reads for an effect between its two ends, and it
// never held a creature, so an atronach's cloak burnt no player server-side
// however long the two fought. The host's engine fights for its NPC by
// itself (its AI is the host's, R2), but only against what it saw: a
// player's hit on an NPC another game hosts lands on that player's own copy,
// a puppet (AI off), and the host's engine never sees it ("a fight begins; no
// notice", server.log
// :2197 to :2206, and the thrall never struck back,
// the owner's own notice being the players' below). So the host's game is
// told as a victim player's is, its NPC starting combat with its figure of
// the attacker; the host's own hit is its engine's already and tells nothing.
void ActionListener::NotifyHostility(MpActor& aggressor, MpActor& target,
                                     std::chrono::steady_clock::time_point now)
{
  const auto nowMs = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      now.time_since_epoch())
      .count());
  // ADR-077 decision 4: the two players'
  // pair first, for any hit between their two sides; a minion's stray hit
  // while both sides fight one enemy begins nothing (decision 5)
  if (HitAcrossSides(partOne, aggressor, target, nowMs)) {
    return;
  }
  skymp::rules::HostilityFacts facts{};
  facts.aggressor_is_player =
    partOne.serverState.UserByActor(&aggressor) != Networking::InvalidUserId;
  facts.aggressor_is_hosted = !facts.aggressor_is_player &&
    partOne.worldState.HostOf(aggressor) != nullptr;
  facts.target_is_player =
    partOne.serverState.UserByActor(&target) != Networking::InvalidUserId;
  facts.target_is_hosted =
    !facts.target_is_player && partOne.worldState.HostOf(target) != nullptr;
  facts.same_actor = &aggressor == &target;
  if (!skymp::rules::hostility_counted(facts)) {
    return;
  }
  if (!partOne.GetFights().hit(aggressor.GetFormId(), target.GetFormId(),
                               nowMs)) {
    // a hit in a fight going on tells nothing, but a
    // summon or thrall another game simulates can lose its target in that
    // game while the pair stands (server.log:5575).
    // So when its host's state stream names no target (the "state <id> by
    // <host>: ... target" reports, GetHostedCombatTarget), the host is told
    // the fight again, both ways, at most once a second per actor
    if (facts.aggressor_is_player && facts.target_is_hosted &&
        (target.IsSummon() || partOne.CommanderOf(target) != 0) &&
        target.GetHostedCombatTarget() == 0) {
      MpActor* host = partOne.worldState.HostOf(target);
      auto& last = minionRetellMs[target.GetFormId()];
      if (host && host != &aggressor &&
          partOne.serverState.UserByActor(host) != Networking::InvalidUserId &&
          (last == 0 || nowMs >= last + kMinionRetellMs)) {
        last = nowMs;
        TellHostOfFight(aggressor, target, *host);
        spdlog::info("ActionListener::OnWeaponHit - hostility: {:x} hit {:x} "
                     "again and its host {:x}'s state names no target: told "
                     "again, both ways",
                     aggressor.GetFormId(), target.GetFormId(),
                     host->GetFormId());
      }
    }
    return;
  }
  if (facts.aggressor_is_player && facts.target_is_hosted) {
    // the NPC's own engine: its host's game, Actor.StartCombat on the NPC
    // aimed at that game's figure of the attacker (the attacker's server id,
    // which SpSnippet keeps for an argument; the client maps it to the
    // figure, spSnippetService.ts deserializeArg). Assumed until a probe
    // reads it: the host's engine then fights the figure as it fights an
    // attacker it saw (the players' notice's native, ADR-023)
    MpActor* host = partOne.worldState.HostOf(target);
    if (!host || host == &aggressor ||
        partOne.serverState.UserByActor(host) == Networking::InvalidUserId) {
      spdlog::info("ActionListener::OnWeaponHit - hostility: {:x} hit {:x}, "
                   "a fight begins; no notice, its host's own engine saw "
                   "the hit",
                   aggressor.GetFormId(), target.GetFormId());
      return;
    }
    TellHostOfFight(aggressor, target, *host);
    spdlog::info("ActionListener::OnWeaponHit - hostility: {:x} hit {:x}, a "
                 "fight begins; its host {:x}'s game is told (the hit landed "
                 "on the attacker's own copy, which its host's engine never "
                 "sees), both ways (its figure of {:x} "
                 "fights it too)",
                 aggressor.GetFormId(), target.GetFormId(), host->GetFormId(),
                 aggressor.GetFormId());
    return;
  }
  if (!facts.target_is_player || !facts.aggressor_is_player) {
    // the StartCombat notice to a player victim stays between players
    // (ADR-023): a player's copy of a hosted creature has its AI off, so a
    // StartCombat on it would do nothing the engine means; the server's
    // rest refusal (in_fight) is what a player attacked by a hosted
    // creature keeps
    spdlog::info("ActionListener::OnWeaponHit - hostility: {:x} hit {:x}, a "
                 "fight begins; no notice, the pair is not two players",
                 aggressor.GetFormId(), target.GetFormId());
    return;
  }

  TellPlayerOfFight(aggressor, target);
  spdlog::info("ActionListener::OnWeaponHit - hostility: {:x} hit {:x}, a "
               "fight begins; the victim's game is told",
               aggressor.GetFormId(), target.GetFormId());
}

// "Reanimation is any player's, on any body", ADR-060: the engine's Reanimate
// effect runs
// in the caster's own game, the one that knows what the commander wants, so
// the accepted hit makes that game the body's simulator until its engine
// ends the effect (the cells rule's commanded claim, no lease; UpdateHoster
// to every listening game): its engine stands the body and runs the get-up
// and the commanded packages, and its samples stand the record
// (OnHostedActorState: inside MpActor::kReanimateWindowMs of the hit, or
// after its own dead sample). The
// caster's game is its user's for a player and its host's for a hosted
// caster (a necromancer's cast at a body in another game's cell). The claim
// is R0, the thrall's behaviour R2 (ADR-060's H1 to H3 open until
// a lab run reads them).
void ActionListener::ClaimReanimated(
  MpActor& caster, MpActor& body, uint32_t spell,
  const std::vector<espm::Effects::Effect>& effects)
{
  // ADR-060 commands an NPC: a player's body is its own seat's (ADR-063;
  // OnActorClaim's E_CLAIM_NPC), so it takes no command and no hoster word
  if (body.IsCreatedAsPlayer() ||
      partOne.serverState.UserByActor(&body) != Networking::InvalidUserId) {
    spdlog::info("[verb:npc-fate] reanimate {:x} by {:x} on {:x}: a player's "
                 "body is nobody's to command (ADR-063)",
                 spell, caster.GetFormId(), body.GetFormId());
    return;
  }
  // ADR-039, the stand-up's gate at the claim: the spell's Reanimate
  // effect commands the body only where that effect's own conditions hold on
  // it, read as the stand-up's ApplyEffects reads them (this caster, no dual
  // cast; OnHostedActorState), so no command stands where the record can
  // take no Reanimate state (pipeline 5939: Dead Thrall's 0x7e8e0 wants
  // HasKeyword ActorTypeNPC, and at the forest's predator, an animal, the
  // command was a full thrall's, 86,313,600 s, while the record held no
  // state for the departure's rule or the return to read). The rows are the
  // engine's own data in the server's load order (the lab's Odin override
  // of 0x7e8e0 drops its ActorTypeNPC row), and in the masters keyword rows
  // alone (MagicNoReanimate, ActorTypeNPC; section 1 there), which answer on
  // the dead body here as on the living one at the stand-up. The caller's
  // accepted stamp stays: a stand-up it admits comes from the body's
  // simulator alone (ActorUpdatableBy), which a refusal leaves where it was.
  // The engine is assumed also to refuse a Reanimate effect whose conditions
  // fail on its target (Dead Thrall at an animal under the masters' record
  // stands nothing; UESP's Skyrim:Dead_Thrall says "Only works on
  // people"), unread on the lab
  const auto effectId = ReanimateEffectOf(&partOne.worldState, effects);
  for (const auto& effect : effects) {
    if (!effectId || effect.effectId != *effectId) {
      continue;
    }
    std::string failing;
    if (!MpActor::EffectConditionsHold(&partOne.worldState, effect, spell,
                                       body, caster, false, &failing)) {
      spdlog::info(
        "[verb:npc-fate] reanimate {:x} by {:x} on {:x}: its "
        "Reanimate effect {:x}'s conditions fail on the body ({}); "
        "no command, the body stays its cell's (ADR-039)",
        spell, caster.GetFormId(), body.GetFormId(), effect.effectId,
        failing.empty() ? std::string("EffectConditionsHold's line names why")
                        : "failing: " + failing);
      return;
    }
  }
  // the seat whose engine ran the spell: the caster when a user plays it,
  // else the caster's host (a hosted necromancer's thrall is its host's)
  MpActor* commander =
    partOne.serverState.UserByActor(&caster) != Networking::InvalidUserId
    ? &caster
    : partOne.worldState.HostOf(caster);
  if (!commander) {
    spdlog::info("[verb:npc-fate] reanimate {:x} by {:x} on {:x}: no seat "
                 "runs the caster; the body stays its cell's",
                 spell, caster.GetFormId(), body.GetFormId());
    return;
  }
  // the gate's own shape (no command stands where the
  // record can take no Reanimate state): a body this server turned to ash
  // at its present death on the commander's game takes no command there.
  // Without it, a host change killed Hilde
  // and the server's ash reached c1 (server.log:1579, :1584, :1636); c1's
  // engine, running the necromancer now, raised her 2 s after the kill and
  // the record took a player as her commander (:1642), naming one for
  // 45 s of a body that never stood (c1's npc-state dead at 20 s and 45 s).
  // The ash is the server's own word, so the record keeps whom it reached
  // (MpActor::IsAshOn); a game that loads the body later, a relog included,
  // sees a plain corpse and may raise it, assuming the engine stands no
  // body it has turned to ash (that run's stand never came, its hit landing
  // before the ash's last moment, :1653)
  if (body.IsAshOn(*commander, std::chrono::steady_clock::now())) {
    spdlog::info("[verb:npc-fate] reanimate {:x} by {:x} on {:x}: the body "
                 "is ash on {:x}'s game since its death (the server's ash, "
                 "MpActor::KillThrall); no command, the body stays its "
                 "cell's",
                 spell, caster.GetFormId(), body.GetFormId(),
                 commander->GetFormId());
    return;
  }
  // no lease: the command lasts until the commander's
  // engine ends the effect, the thrall's death, which its seat reports
  // (OnActorDeath's command's end, OnDeathState's release), or its
  // commander's departure, at which the thrall dies, a full one (Dead
  // Thrall's 86,313,600 s) as a timed one (wire-rules cells.rs gone,
  // MpActor::KillThrall; ADR-060 as amended). The record's
  // duration (its EFIT, seconds) is named for the lab alone; dual casting,
  // perks and the spell's level set the engine's own timer
  uint32_t recordSeconds = 0;
  for (const auto& effect : effects) {
    if (effectId && effect.effectId == *effectId) {
      recordSeconds = effect.duration;
    }
  }
  const auto verdict = partOne.ClaimCommanded(*commander, body, recordSeconds);
  switch (verdict) {
    case PartOne::ClaimVerdict::Granted:
    case PartOne::ClaimVerdict::Reclaimed:
      spdlog::info(
        "[verb:npc-fate] reanimate {:x} by {:x} on {:x}: {:x} "
        "commands it until its engine ends the effect (the record's {} s) "
        "(ADR-060){}",
        spell, caster.GetFormId(), body.GetFormId(), commander->GetFormId(),
        recordSeconds,
        verdict == PartOne::ClaimVerdict::Reclaimed ? ", renewed" : "");
      break;
    case PartOne::ClaimVerdict::Unloaded:
      spdlog::warn("[verb:npc-fate] E_COMMAND_UNLOADED: reanimate {:x} by "
                   "{:x} on {:x}: {:x} has not loaded the body's cell; the "
                   "body stays its cell's",
                   spell, caster.GetFormId(), body.GetFormId(),
                   commander->GetFormId());
      break;
    case PartOne::ClaimVerdict::Held:
      break;
  }
}

void ActionListener::SendPapyrusOnHitEvent(MpActor* aggressor,
                                           MpObjectReference* target,
                                           const HitData& hitData)
{
  // a hit on a scripted world object: its owner's engine runs the object's
  // OnHit (a web's, a destructible's) as a script event; a form the hit has
  // none of (a swing's projectile) is absent, as the wire takes it
  if (aggressor && target && !target->AsActor()) {
    RelayedActivationMessage event;
    event.event = RelayedActivationMessage::kEventHit;
    if (hitData.source != 0) {
      event.source = hitData.source;
    }
    if (hitData.projectile != 0) {
      event.projectile = hitData.projectile;
    }
    event.flags = (hitData.isPowerAttack ? 1u : 0u) |
      (hitData.isSneakAttack ? 2u : 0u) | (hitData.isBashAttack ? 4u : 0u) |
      (hitData.isHitBlocked ? 8u : 0u);
    SendScriptEventToOwner(*aggressor, *target, event, "OnHit");
  }
  auto& browser = partOne.worldState.GetEspm().GetBrowser();
  std::array<VarValue, 7> args;
  args[0] = VarValue(aggressor->ToGameObject()); // akAggressor
  args[1] = VarValue(std::make_shared<EspmGameObject>(
    browser.LookupById(hitData.source)));    // akSource
  args[2] = VarValue::None();                // akProjectile
  args[3] = VarValue(hitData.isPowerAttack); // abPowerAttack
  args[4] = VarValue(hitData.isSneakAttack); // abSneakAttack
  args[5] = VarValue(hitData.isBashAttack);  // abBashAttack
  args[6] = VarValue(hitData.isHitBlocked);  // abHitBlocked
  target->SendPapyrusEvent("OnHit", args.data(), args.size());
}

// The arrested player's own game reports its arrest; the server records the
// term and takes the strip and the outfit as that game's. Every refusal is
// logged by name in PartOne::OnArrest and nothing of a refused report lands.
void ActionListener::OnArrest(const RawMessageData& rawMsgData,
                              const ArrestMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return;
  }
  std::vector<std::pair<uint32_t, int32_t>> outfit;
  if (msg.outfit) {
    for (const auto& item : *msg.outfit) {
      outfit.emplace_back(item.item, item.count);
    }
  }
  partOne.OnArrest(*actor, msg.faction, msg.days, outfit);
}

// The escape the prisoner's own game ran (SetEscaping's escape, fn 40660): the
// term its record holds for that faction ends (ADR-079 decision 8)
void ActionListener::OnJailEscape(const RawMessageData& rawMsgData,
                                  const JailEscapeMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return;
  }
  partOne.OnJailEscape(*actor, msg.faction);
}

// One hold's bounty as the player's own game holds it, the server's record
// (R0)
void ActionListener::OnCrimeGold(const RawMessageData& rawMsgData,
                                 const CrimeGoldMessage& msg)
{
  MpActor* actor = partOne.serverState.ActorByUser(rawMsgData.userId);
  if (!actor) {
    return;
  }
  partOne.OnCrimeGold(*actor, msg.faction, msg.violent, msg.nonViolent,
                      msg.paidGold);
}
