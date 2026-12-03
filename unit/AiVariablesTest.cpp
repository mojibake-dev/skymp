#include "ActionListener.h"
#include "Messages.h"
#include "SpSnippet.h"
#include "TestUtils.hpp"
#include "wire_bridge_cxx/rules.h"
#include <algorithm>
#include <catch2/catch_all.hpp>
#include <chrono>
#include <simdjson.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>
#include <sstream>

PartOne& GetPartOne();

// ADR-062's SetAV row as amended (ADR-068 rung 4's state rows): an
// NPC's simulator reports its scripts' SetActorValue as a batched state row
// (ScriptCall 75, wire-rules natives Keep::Record(AiVariables)); the server
// records an AI variable (Variable01 to Variable10, wire-rules ai_variables)
// on the NPC's change form, relays SetActorValue with the variable's own
// spelling to every other listener at once with the object's sequence
// (SpSnippet::Relay), and serves a late seat the record behind the NPC's
// create word. The stage is StandingTest's: Bleak Falls Temple 0x371de and
// its Arvel, the ACHR 0x39655 (MS13ArvelREF) at (3822, -3336, -1779),
// simulated by the host. The web that holds him, MS13WebDestructibleSCRIPT
// on 0x1fc43, sets SetAV("Variable03", 5) on him at its destroyed stage, and
// his exit from the web, IDLE WebIdleExit 0x4a592, plays only while
// GetActorValue(Variable03) == 5 (Skyrim.esm, the manifest of 0x1fc43 and
// 0x4a592), on whichever game simulates him by then.
namespace {
using Arg = std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>;

constexpr uint32_t kHostActor = 0xff000c80;
constexpr uint32_t kGuestActor = 0xff000c81;
constexpr uint32_t kLateActor = 0xff000c82;
constexpr uint32_t kTemple = 0x371de;
constexpr uint32_t kArvel = 0x39655;
const NiPoint3 kByArvel{ 3822.f, -3236.f, -1779.f };

uint64_t NowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

// the host (user 0) and the guest (user 1) by Arvel, the host hosting the
// temple and both games reporting it loaded; NPCs on and Arvel loaded,
// simulated by the host
MpActor& Enter(PartOne& p)
{
  p.worldState.npcEnabled = true;
  DoConnect(p, 0);
  p.CreateActor(kHostActor, kByArvel, 0, kTemple);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  p.CreateActor(kGuestActor, kByArvel, 0, kTemple);
  p.SetUserActor(1, kGuestActor);
  for (uint32_t id : { kHostActor, kGuestActor }) {
    auto& actor = p.worldState.GetFormAt<MpActor>(id);
    actor.SetPos(kByArvel);
    actor.ForceSubscriptionsUpdate();
  }
  const auto past = NowMs() + skymp::rules::host_grace_ms() + 2'000;
  p.TickCellHosts(past);
  for (Networking::UserId user : { 0u, 1u }) {
    RawMessageData raw;
    raw.userId = user;
    CellLoadedMessage loaded;
    loaded.cell = kTemple;
    loaded.loaded = true;
    p.GetActionListener().OnCellLoaded(raw, loaded);
  }
  p.TickCellHosts(past);
  REQUIRE(p.GetCellHost(kTemple).hosted);
  REQUIRE(p.GetCellHost(kTemple).player == kHostActor);
  auto& arvel = p.worldState.GetFormAt<MpActor>(kArvel);
  REQUIRE(p.SimulatorOf(arvel) == kHostActor);
  p.Messages().clear();
  return arvel;
}

void Leave(PartOne& p)
{
  DoDisconnect(p, 0);
  DoDisconnect(p, 1);
  p.DestroyActor(kHostActor);
  p.DestroyActor(kGuestActor);
}

// SetActorValue(`name`, `value`) a script called on Arvel, reported by
// `user`'s game
void SetAV(PartOne& p, Networking::UserId user, const std::string& name,
           double value)
{
  ScriptCallMessage msg;
  msg.epoch = 0;
  msg.selfId = kArvel;
  msg.cls = "Actor";
  msg.fn = "SetActorValue";
  msg.args = { Arg(name), Arg(value) };
  msg.caller = "MS13WebDestructibleSCRIPT";
  msg.handler = "OnDestructionStageChanged";
  msg.latent = false;
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

// the SetActorValue appliers on Arvel that went to `user` since the last
// clear
std::vector<SpSnippetMessage> AppliersTo(PartOne& p, Networking::UserId user)
{
  const uint64_t self = SpSnippet::MakeLongFormId(&p.worldState, kArvel);
  std::vector<SpSnippetMessage> out;
  for (auto& m : p.Messages()) {
    auto typed = dynamic_cast<SpSnippetMessage*>(m.message.get());
    if (m.userId == user && typed && typed->selfId == self &&
        typed->class_ == "Actor" && typed->function == "SetActorValue") {
      out.push_back(*typed);
    }
  }
  return out;
}

std::string NameOf(const SpSnippetMessage& m)
{
  REQUIRE(m.arguments.size() == 2);
  REQUIRE(m.arguments[0].has_value());
  const auto* name = std::get_if<std::string>(&*m.arguments[0]);
  REQUIRE(name);
  return *name;
}

double ValueOf(const SpSnippetMessage& m)
{
  REQUIRE(m.arguments.size() == 2);
  REQUIRE(m.arguments[1].has_value());
  const auto* value = std::get_if<double>(&*m.arguments[1]);
  REQUIRE(value);
  return *value;
}

// a change form's AI variables as the save writes them, (index, value) in
// the record's order; none for a record without them
std::vector<std::pair<int, float>> Saved(const MpChangeForm& changeForm)
{
  std::vector<std::pair<int, float>> out;
  const auto json = MpChangeForm::ToJson(changeForm);
  if (!json.contains("aiVariables")) {
    return out;
  }
  for (const auto& entry : json["aiVariables"]["entries"]) {
    out.push_back({ entry["index"].get<int>(), entry["value"].get<float>() });
  }
  return out;
}

std::vector<std::pair<int, float>> Record(MpActor& npc)
{
  return Saved(npc.GetChangeForm());
}

struct LogCapture
{
  std::shared_ptr<spdlog::logger> old = spdlog::default_logger();
  std::ostringstream oss;
  LogCapture()
  {
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(oss);
    auto logger = std::make_shared<spdlog::logger>("ai-variables-test", sink);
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

TEST_CASE("An NPC's simulator's SetActorValue on an AI variable is recorded "
          "and relayed at once to its copies as SetActorValue with the "
          "variable's spelling; a repeat folds, another actor value is not "
          "recorded, a value outside the engine's float is refused, and a "
          "guest's is no owner's",
          "[AiVariables][espm]")
{
  auto& p = GetPartOne();
  auto& arvel = Enter(p);
  REQUIRE(Record(arvel).empty());

  {
    LogCapture log;
    SetAV(p, 0, "variable03", 5.0);
    REQUIRE(log.Count("[verb:scripts] ff000c80 reports Actor.SetActorValue "
                      "on 39655 (from "
                      "MS13WebDestructibleSCRIPT.OnDestructionStageChanged): "
                      "its AI variable Variable03 recorded at 5, seq 1, "
                      "relayed to 1 game(s)") == 1);
  }
  REQUIRE(Record(arvel) == std::vector<std::pair<int, float>>{ { 3, 5.f } });
  auto relayed = AppliersTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(NameOf(relayed[0]) == "Variable03");
  REQUIRE(ValueOf(relayed[0]) == 5.0);
  REQUIRE(relayed[0].seq == std::optional<uint32_t>(1));
  // the reporter's own engine set it
  REQUIRE(AppliersTo(p, 0).empty());

  // the same value again: folded, nothing relayed
  p.Messages().clear();
  SetAV(p, 0, "Variable03", 5.0);
  REQUIRE(AppliersTo(p, 1).empty());

  // another actor value runs on the simulator alone
  SetAV(p, 0, "Aggression", 0.0);
  REQUIRE(AppliersTo(p, 1).empty());
  REQUIRE(Record(arvel) == std::vector<std::pair<int, float>>{ { 3, 5.f } });

  {
    LogCapture log;
    SetAV(p, 0, "Variable01", 1e39);
    REQUIRE(log.Count("[verb:scripts] E_AIVAR_VALUE: ff000c80 reports "
                      "Actor.SetActorValue on 39655") == 1);
  }
  REQUIRE(AppliersTo(p, 1).empty());

  // the guest's engine does not simulate Arvel
  {
    LogCapture log;
    SetAV(p, 1, "Variable03", 1.0);
    REQUIRE(log.Count("[verb:scripts] E_SCRIPTCALL_OWNER: ff000c81 reports "
                      "Actor.SetActorValue on 39655") == 1);
  }
  REQUIRE(Record(arvel) == std::vector<std::pair<int, float>>{ { 3, 5.f } });
  REQUIRE(AppliersTo(p, 0).empty());

  // a second variable joins the record in its order, relayed alone
  p.Messages().clear();
  SetAV(p, 0, "Variable01", 1.0);
  REQUIRE(Record(arvel) ==
          std::vector<std::pair<int, float>>{ { 1, 1.f }, { 3, 5.f } });
  relayed = AppliersTo(p, 1);
  REQUIRE(relayed.size() == 1);
  REQUIRE(NameOf(relayed[0]) == "Variable01");
  Leave(p);
}

TEST_CASE("A late seat is served an NPC's recorded AI variables behind its "
          "create word, and a restart keeps them",
          "[AiVariables][espm]")
{
  MpChangeForm saved;
  {
    auto& p = GetPartOne();
    auto& arvel = Enter(p);
    SetAV(p, 0, "Variable03", 5.0);
    SetAV(p, 0, "Variable01", 1.0);

    DoConnect(p, 2);
    p.CreateActor(kLateActor, kByArvel, 0, kTemple);
    p.SetUserActor(2, kLateActor);
    auto late = AppliersTo(p, 2);
    REQUIRE(late.size() == 2);
    REQUIRE(NameOf(late[0]) == "Variable01");
    REQUIRE(ValueOf(late[0]) == 1.0);
    REQUIRE(NameOf(late[1]) == "Variable03");
    REQUIRE(ValueOf(late[1]) == 5.0);
    REQUIRE(!late[0].seq.has_value());
    saved = arvel.GetChangeForm();
    DoDisconnect(p, 2);
    p.DestroyActor(kLateActor);
    Leave(p);
  }

  // the record through the save's own JSON
  simdjson::dom::parser parser;
  const std::string dump = MpChangeForm::ToJson(saved).dump();
  auto element = parser.parse(dump).value();
  const MpChangeForm loaded = MpChangeForm::JsonToChangeForm(element);
  REQUIRE(Saved(loaded) ==
          std::vector<std::pair<int, float>>{ { 1, 1.f }, { 3, 5.f } });

  // an older record holds none, read as none
  auto olderJson = MpChangeForm::ToJson(saved);
  olderJson.erase("aiVariables");
  const std::string olderDump = olderJson.dump();
  auto olderElement = parser.parse(olderDump).value();
  REQUIRE(Saved(MpChangeForm::JsonToChangeForm(olderElement)).empty());

  // the restarted server: Arvel attaches with the saved record and holds it
  auto& p = GetPartOne();
  p.worldState.npcEnabled = true;
  p.worldState.LoadChangeForm(loaded, p.CreateFormCallbacks());
  auto& arvel = p.worldState.GetFormAt<MpActor>(kArvel);
  REQUIRE(Record(arvel) ==
          std::vector<std::pair<int, float>>{ { 1, 1.f }, { 3, 5.f } });
}
