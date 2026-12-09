#include "ActionListener.h"
#include "Messages.h"
#include "MsgType.h"
#include "SpSnippet.h"
#include "TestUtils.hpp"
#include "wire_bridge_cxx/rules.h"
#include <algorithm>
#include <catch2/catch_all.hpp>
#include <chrono>

PartOne& GetPartOne();

// The word a wall teaches is the word its script teaches (ADR-063, the one
// script channel): the wall's WordWallTriggerScript picks a word by the
// shout's count of words found and calls Game.TeachWord, which the learner's
// own game runs and reports as its own write; the record keeps that word.
// The bound for a script on a reference: the reference the call's cause
// names carries the calling script, in a cell the reporter's game has
// loaded, with the reporter within that reference's reach (its trigger's
// bounds, else the game's activation reach). Fire Breath's second word Toor
// 0x20e18.
namespace {
using Arg = std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>;

constexpr uint32_t kLearner = 0xff000fe1;
constexpr uint32_t kToor = 0x20e18;
// Dustman's Cairn 0x2a03a's wall trigger 0x70a02 (base 0x5095e), a wall of
// Fire Breath's three words, its primitive a sphere of 2064.78 (XPRM), placed
// at
// (-2673.4, -1066.6, -1408.8); Toor is its myWord02, Yol its myWord01
constexpr uint32_t kDustman = 0x2a03a;
constexpr uint32_t kDustmanTrigger = 0x70a02;
constexpr uint32_t kYol = 0x20e17;
const NiPoint3 kByDustmanTrigger{ -2673.4f, -1066.6f, -1408.8f };
const NiPoint3 kPastDustmanReach{ -2673.4f + 3000.f, -1066.6f, -1408.8f };

void Enter(PartOne& p, const NiPoint3& pos, uint32_t cell)
{
  DoConnect(p, 0);
  p.CreateActor(kLearner, pos, 0, cell);
  p.SetUserActor(0, kLearner);
  RawMessageData raw;
  raw.userId = 0;
  CellLoadedMessage loaded;
  loaded.cell = cell;
  loaded.loaded = true;
  p.GetActionListener().OnCellLoaded(raw, loaded);
  p.Messages().clear();
}

void Leave(PartOne& p)
{
  DoDisconnect(p, 0);
  p.DestroyActor(kLearner);
}

constexpr uint32_t kHost = 0xff000fe2;
constexpr uint32_t kGuest = 0xff000fe3;

uint64_t NowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

void Loaded(PartOne& p, Networking::UserId user, uint32_t cell)
{
  RawMessageData raw;
  raw.userId = user;
  CellLoadedMessage msg;
  msg.cell = cell;
  msg.loaded = true;
  p.GetActionListener().OnCellLoaded(raw, msg);
}

// the host (user 0) hosting the sanctum by the trigger and a guest (user 1)
// at `guestAt`, both games reporting it loaded; returns the grant's epoch
uint32_t EnterTwo(PartOne& p, const NiPoint3& hostAt, const NiPoint3& guestAt,
                  uint32_t cell)
{
  DoConnect(p, 0);
  p.CreateActor(kHost, hostAt, 0, cell);
  p.SetUserActor(0, kHost);
  DoConnect(p, 1);
  p.CreateActor(kGuest, guestAt, 0, cell);
  p.SetUserActor(1, kGuest);
  const auto past = NowMs() + skymp::rules::host_grace_ms() + 2'000;
  p.TickCellHosts(past);
  Loaded(p, 0, cell);
  p.TickCellHosts(past);
  Loaded(p, 1, cell);
  REQUIRE(p.GetCellHost(cell).hosted);
  REQUIRE(p.GetCellHost(cell).player == kHost);
  p.Messages().clear();
  return p.GetCellHost(cell).epoch;
}

void LeaveTwo(PartOne& p)
{
  DoDisconnect(p, 0);
  DoDisconnect(p, 1);
  p.DestroyActor(kHost);
  p.DestroyActor(kGuest);
}

// the host forwards the wall script's Game.TeachWord(word) it ran in the
// guest's acting scope, its engine having skipped it, the cause naming the
// trigger the guest's entry set off and the entry's own number (a cause is
// delivered once: each walk-in is a new entry)
void Forwarded(PartOne& p, uint32_t epoch, uint32_t word, uint32_t entry)
{
  SpSnippetObjectArgument object;
  object.formId = word;
  object.type = "WordOfPower";
  ScriptCallMessage msg;
  msg.epoch = epoch;
  msg.selfId =
    0x14; // the seat's own player, as the seam sends it (OwnRow::kPlayer)
  msg.cls = "Game";
  msg.fn = "TeachWord";
  msg.args = { Arg{ object } };
  msg.caller = "WordWallTriggerScript";
  msg.handler = "StartFX";
  msg.latent = false;
  msg.forward = true;
  msg.acting = kGuest;
  msg.cause = ScriptCallMessage::Cause{ 6, kDustmanTrigger, entry };
  RawMessageData raw;
  raw.userId = 0;
  p.GetActionListener().OnScriptCall(raw, msg);
}

// the learner's own game reports the wall script's Game.TeachWord(word) it
// ran, the cause naming the trigger its entry set off; `caused` false sends
// none, as a call from the script's update loop carries (a timer's stack)
void Taught(PartOne& p, uint32_t word, bool caused = true)
{
  SpSnippetObjectArgument object;
  object.formId = word;
  object.type = "WordOfPower";
  ScriptCallMessage msg;
  msg.epoch = 0;
  msg.selfId =
    0x14; // the seat's own player, as the seam sends it (OwnRow::kPlayer)
  msg.cls = "Game";
  msg.fn = "TeachWord";
  msg.args = { Arg{ object } };
  msg.caller = "WordWallTriggerScript";
  msg.handler = "StartFX";
  msg.latent = false;
  if (caused) {
    msg.cause = ScriptCallMessage::Cause{ 5, kDustmanTrigger, 0 };
  }
  RawMessageData raw;
  raw.userId = 0;
  p.GetActionListener().OnScriptCall(raw, msg);
}
}

TEST_CASE("A wall script's TeachWord, reported by the learner's own game, "
          "records the word the script taught within the trigger's reach and "
          "nothing from beyond it",
          "[WallWord][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p, kPastDustmanReach, kDustman);
  auto& learner = p.worldState.GetFormAt<MpActor>(kLearner);
  // from past the trigger's bounds and the activation reach: not the wall's
  Taught(p, kToor);
  REQUIRE_FALSE(learner.HasShoutEntry(MpActor::ShoutEntry::WordKnown, kToor));
  learner.SetPos(kByDustmanTrigger);
  Taught(p, kToor);
  REQUIRE(learner.HasShoutEntry(MpActor::ShoutEntry::WordKnown, kToor));
  // the record holds the script's word, not the trigger's first
  REQUIRE_FALSE(learner.HasShoutEntry(MpActor::ShoutEntry::WordKnown, kYol));
  Leave(p);
}

TEST_CASE("A wall script's TeachWord from its update loop, reported by the "
          "learner's own game with no cause, records the word the script "
          "taught within the trigger's reach and nothing from beyond it",
          "[WallWord][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p, kPastDustmanReach, kDustman);
  auto& learner = p.worldState.GetFormAt<MpActor>(kLearner);
  // from past the trigger's bounds and the activation reach: no reference
  // that carries the script stands within the player's reach
  Taught(p, kToor, false);
  REQUIRE_FALSE(learner.HasShoutEntry(MpActor::ShoutEntry::WordKnown, kToor));
  learner.SetPos(kByDustmanTrigger);
  Taught(p, kToor, false);
  REQUIRE(learner.HasShoutEntry(MpActor::ShoutEntry::WordKnown, kToor));
  REQUIRE_FALSE(learner.HasShoutEntry(MpActor::ShoutEntry::WordKnown, kYol));
  Leave(p);
}

TEST_CASE("The host's forward of a wall script's TeachWord in a guest's "
          "acting scope records the word for the guest within the trigger's "
          "reach and nothing from beyond it",
          "[WallWord][espm]")
{
  PartOne& p = GetPartOne();
  const uint32_t epoch =
    EnterTwo(p, kByDustmanTrigger, kPastDustmanReach, kDustman);
  auto& guest = p.worldState.GetFormAt<MpActor>(kGuest);
  auto& host = p.worldState.GetFormAt<MpActor>(kHost);
  // the guest past the trigger's bounds and the activation reach
  Forwarded(p, epoch, kToor, 214);
  REQUIRE_FALSE(guest.HasShoutEntry(MpActor::ShoutEntry::WordKnown, kToor));
  guest.SetPos(kByDustmanTrigger);
  p.Messages().clear();
  Forwarded(p, epoch, kToor, 215);
  // the guest's game is sent the word to run, as every forward is
  p.Tick();
  REQUIRE(std::any_of(
    p.Messages().begin(), p.Messages().end(), [](PartOne::Message& m) {
      return m.userId == 1 && m.j["t"] == MsgType::SpSnippet &&
        m.j["function"] == "TeachWord";
    }));
  REQUIRE(guest.HasShoutEntry(MpActor::ShoutEntry::WordKnown, kToor));
  // the act was the guest's: the host's own record is left alone
  REQUIRE_FALSE(host.HasShoutEntry(MpActor::ShoutEntry::WordKnown, kToor));
  LeaveTwo(p);
}
