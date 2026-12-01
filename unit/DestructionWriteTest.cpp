#include "ActionListener.h"
#include "Messages.h"
#include "MpChangeForms.h"
#include "SpSnippet.h"
#include "TestUtils.hpp"
#include "wire_bridge_cxx/rules.h"
#include <catch2/catch_all.hpp>
#include <chrono>
#include <simdjson.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>
#include <sstream>

PartOne& GetPartOne();

// A reference's destruction record moves forward by any game's report of a
// step its engine reached (DestructionStageTest) and back by its owner's
// script alone: the cell's host's ClearDestruction takes the stage to none
// and its SetDestroyed sets or lifts the destroyed flag, as an ore vein's
// script does when it resets. The record after is kept on the reference, the
// call goes to the reference's other listeners as the same native with the
// object's sequence, and a game that subscribes later is served the record
// as it stands. The stage is DestructionStageTest's: Bleak Falls Temple
// 0x371de's oil lamp 0x9b0fb, a destructible world body (an ACTI); the
// temple's draugr 0x380b3 (an ACHR). The players stand by the lamp where
// the loaded reference stands.
namespace {
using Arg = std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>;
using Destruction = MpChangeFormREFR::Destruction;

constexpr uint32_t kHostActor = 0xff000d71;
constexpr uint32_t kGuestActor = 0xff000d72;
constexpr uint32_t kLateActor = 0xff000d73;
constexpr uint32_t kTemple = 0x371de;
constexpr uint32_t kLamp = 0x9b0fb;
constexpr uint32_t kDraugr = 0x380b3;

uint64_t NowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

void Loaded(PartOne& p, Networking::UserId user, uint32_t cell, bool loaded)
{
  RawMessageData raw;
  raw.userId = user;
  CellLoadedMessage msg;
  msg.cell = cell;
  msg.loaded = loaded;
  p.GetActionListener().OnCellLoaded(raw, msg);
}

// the host (user 0) and the guest (user 1) beside the lamp, the host hosting
// the temple and both games reporting it loaded; returns the grant's epoch
uint32_t Enter(PartOne& p)
{
  auto& lamp = p.worldState.GetFormAt<MpObjectReference>(kLamp);
  const NiPoint3 by = lamp.GetPos() + NiPoint3{ 100.f, 0.f, 0.f };
  DoConnect(p, 0);
  p.CreateActor(kHostActor, by, 0, kTemple);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  p.CreateActor(kGuestActor, by, 0, kTemple);
  p.SetUserActor(1, kGuestActor);
  for (uint32_t id : { kHostActor, kGuestActor }) {
    auto& actor = p.worldState.GetFormAt<MpActor>(id);
    actor.SetPos(by);
    actor.ForceSubscriptionsUpdate();
  }
  const auto past = NowMs() + skymp::rules::host_grace_ms() + 2'000;
  p.TickCellHosts(past);
  Loaded(p, 0, kTemple, true);
  p.TickCellHosts(past);
  Loaded(p, 1, kTemple, true);
  REQUIRE(p.GetCellHost(kTemple).hosted);
  REQUIRE(p.GetCellHost(kTemple).player == kHostActor);
  REQUIRE(lamp.GetActorListeners().size() >= 2);
  p.Messages().clear();
  return p.GetCellHost(kTemple).epoch;
}

void Leave(PartOne& p)
{
  DoDisconnect(p, 0);
  DoDisconnect(p, 1);
  p.DestroyActor(kHostActor);
  p.DestroyActor(kGuestActor);
}

// `user`'s game reports the script call ObjectReference.`fn`(args) on
// `selfId`, from the ore vein's reset handler
void Call(PartOne& p, Networking::UserId user, uint32_t epoch, uint32_t selfId,
          const char* fn, std::vector<Arg> args)
{
  ScriptCallMessage msg;
  msg.epoch = epoch;
  msg.selfId = selfId;
  msg.cls = "ObjectReference";
  msg.fn = fn;
  msg.args = std::move(args);
  msg.caller = "MineOreScript";
  msg.handler = "OnReset";
  msg.latent = false;
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

// `user`'s game reports the lamp at `stage`, `destroyed`: a step its engine
// reached
void Report(PartOne& p, Networking::UserId user, uint32_t stage,
            bool destroyed)
{
  DestructionStageMessage msg;
  msg.refr = kLamp;
  msg.stage = stage;
  msg.destroyed = destroyed;
  msg.served = false;
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnDestructionStage(raw, msg);
}

// the natives `user`'s game was told to run on the lamp since the last
// clear, each as "Function arguments seq", in order
std::vector<std::string> RunOn(PartOne& p, Networking::UserId user)
{
  std::vector<std::string> out;
  for (auto& m : p.Messages()) {
    auto typed = dynamic_cast<SpSnippetMessage*>(m.message.get());
    if (m.userId != user || !typed || typed->selfId != kLamp ||
        typed->class_ != "ObjectReference") {
      continue;
    }
    out.push_back(fmt::format(
      "{} {} seq {}", typed->function, m.j["arguments"].dump(),
      typed->seq ? std::to_string(*typed->seq) : std::string("none")));
  }
  return out;
}

// the record's words `user`'s game got about the lamp since the last clear
std::vector<DestructionStageMessage> WordsTo(PartOne& p,
                                             Networking::UserId user)
{
  std::vector<DestructionStageMessage> out;
  for (auto& m : p.Messages()) {
    auto typed = dynamic_cast<DestructionStageMessage*>(m.message.get());
    if (m.userId == user && typed && typed->refr == kLamp) {
      out.push_back(*typed);
    }
  }
  return out;
}

struct LogCapture
{
  std::shared_ptr<spdlog::logger> old = spdlog::default_logger();
  std::ostringstream oss;
  LogCapture()
  {
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(oss);
    auto logger =
      std::make_shared<spdlog::logger>("destruction-write-test", sink);
    logger->set_pattern("%v");
    logger->set_level(spdlog::level::info);
    spdlog::set_default_logger(logger);
  }
  ~LogCapture() { spdlog::set_default_logger(old); }
  size_t Count(const std::string& line) const
  {
    const std::string log = oss.str();
    size_t n = 0;
    for (size_t at = log.find(line); at != std::string::npos;
         at = log.find(line, at + line.size())) {
      ++n;
    }
    return n;
  }
};
}

TEST_CASE("The cell's host's ClearDestruction and SetDestroyed take a "
          "reference's recorded destruction back, each run on the other "
          "game as the same native with the object's sequence; a write the "
          "record holds already goes nowhere",
          "[DestructionWrite][espm]")
{
  auto& p = GetPartOne();
  auto& lamp = p.worldState.GetFormAt<MpObjectReference>(kLamp);
  const uint32_t epoch = Enter(p);

  // spent: the guest's engine reached the stage and the destroyed flag
  Report(p, 1, 1, true);
  REQUIRE(lamp.GetDestruction() == Destruction{ 1, true });
  p.Messages().clear();

  // the owner's script resets it: the destruction cleared, the flag kept
  Call(p, 0, epoch, kLamp, "ClearDestruction", {});
  REQUIRE(lamp.GetDestruction() == Destruction{ 0, true });
  REQUIRE(RunOn(p, 1) ==
          std::vector<std::string>{ "ClearDestruction [] seq 1" });
  // then the flag lifted
  Call(p, 0, epoch, kLamp, "SetDestroyed", { Arg(false) });
  REQUIRE(lamp.GetDestruction() == Destruction{ 0, false });
  REQUIRE(RunOn(p, 1) ==
          std::vector<std::string>{ "ClearDestruction [] seq 1",
                                    "SetDestroyed [false] seq 2" });
  // the owner's own game ran both already; no record word goes out for them
  REQUIRE(RunOn(p, 0).empty());
  REQUIRE(WordsTo(p, 0).empty());
  REQUIRE(WordsTo(p, 1).empty());

  // the record says so already: nothing recorded, nothing relayed
  p.Messages().clear();
  Call(p, 0, epoch, kLamp, "ClearDestruction", {});
  Call(p, 0, epoch, kLamp, "SetDestroyed", { Arg(false) });
  REQUIRE(lamp.GetDestruction() == Destruction{ 0, false });
  REQUIRE(RunOn(p, 1).empty());

  // spent a second time: the same rise is recorded and relayed again
  Report(p, 1, 1, false);
  REQUIRE(lamp.GetDestruction() == Destruction{ 1, false });
  const auto words = WordsTo(p, 0);
  REQUIRE(words.size() == 1);
  REQUIRE(words[0].stage == 1);
  REQUIRE(!words[0].destroyed);
  // the owner's script marks it: the flag set by its word too
  p.Messages().clear();
  Call(p, 0, epoch, kLamp, "SetDestroyed", { Arg(true) });
  REQUIRE(lamp.GetDestruction() == Destruction{ 1, true });
  REQUIRE(RunOn(p, 1).size() == 1);
  REQUIRE(RunOn(p, 1)[0].rfind("SetDestroyed [true] seq ", 0) == 0);

  Leave(p);
}

TEST_CASE("A guest's write to a reference's destruction, and a write on an "
          "actor, are refused by name and change no record",
          "[DestructionWrite][espm]")
{
  auto& p = GetPartOne();
  auto& lamp = p.worldState.GetFormAt<MpObjectReference>(kLamp);
  const uint32_t epoch = Enter(p);
  Report(p, 0, 1, true);
  REQUIRE(lamp.GetDestruction() == Destruction{ 1, true });
  p.Messages().clear();
  {
    LogCapture log;
    // the guest's game is no owner of the lamp
    Call(p, 1, epoch, kLamp, "ClearDestruction", {});
    REQUIRE(log.Count("[verb:scripts] E_SCRIPTCALL_OWNER: ff000d72 reports "
                      "ObjectReference.ClearDestruction on 9b0fb") == 1);
    // an actor has no destruction record
    Call(p, 0, epoch, kDraugr, "SetDestroyed", { Arg(false) });
    REQUIRE(log.Count("[verb:scripts] E_SCRIPTCALL_ROW: ff000d71 reports "
                      "ObjectReference.SetDestroyed on 380b3") == 1);
  }
  REQUIRE(lamp.GetDestruction() == Destruction{ 1, true });
  REQUIRE(RunOn(p, 0).empty());
  REQUIRE(RunOn(p, 1).empty());

  Leave(p);
}

TEST_CASE("A game that subscribes after a reference's destruction was cleared "
          "is served the record as it stands, and the cleared record "
          "survives the change form",
          "[DestructionWrite][espm]")
{
  auto& p = GetPartOne();
  auto& lamp = p.worldState.GetFormAt<MpObjectReference>(kLamp);
  const uint32_t epoch = Enter(p);
  Report(p, 1, 2, true);
  Call(p, 0, epoch, kLamp, "ClearDestruction", {});
  Call(p, 0, epoch, kLamp, "SetDestroyed", { Arg(false) });
  REQUIRE(lamp.GetDestruction() == Destruction{ 0, false });

  // a third game comes into range: one served word, the record whole
  p.Messages().clear();
  DoConnect(p, 2);
  const NiPoint3 by = lamp.GetPos() + NiPoint3{ 100.f, 0.f, 0.f };
  p.CreateActor(kLateActor, by, 0, kTemple);
  p.SetUserActor(2, kLateActor);
  auto& late = p.worldState.GetFormAt<MpActor>(kLateActor);
  late.SetPos(by);
  late.ForceSubscriptionsUpdate();
  const auto served = WordsTo(p, 2);
  REQUIRE(served.size() == 1);
  REQUIRE(served[0].served);
  REQUIRE(served[0].stage == 0);
  REQUIRE(!served[0].destroyed);

  // the saved record keeps the cleared destruction, so a restarted server
  // serves the same word
  simdjson::dom::parser parser;
  const std::string dump = MpChangeForm::ToJson(lamp.GetChangeForm()).dump();
  auto element = parser.parse(dump).value();
  const MpChangeForm restored = MpChangeForm::JsonToChangeForm(element);
  REQUIRE(restored.destruction == std::optional<Destruction>({ 0, false }));

  DoDisconnect(p, 2);
  p.DestroyActor(kLateActor);
  Leave(p);
}
