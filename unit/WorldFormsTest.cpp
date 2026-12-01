#include "ActionListener.h"
#include "Messages.h"
#include "MpChangeForms.h"
#include "TestUtils.hpp"
#include "UpdateMovementMessage.h"
#include <catch2/catch_all.hpp>
#include <simdjson.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>
#include <sstream>

PartOne& GetPartOne();

// A script's write to a form nobody owns is the world's: a faction's
// relation to another faction and an actor base's essential flag, reported
// by the game whose script made the write, kept on the world's journal and
// run on every other game, at once and after a later login.

namespace {
using Write = MpChangeFormREFR::WorldFormWrite;
using Arg = std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>;

constexpr uint32_t kHost = 0xff000ac1;
constexpr uint32_t kGuest = 0xff000ac2;
const NiPoint3 kSpot{ 133093, -55272, 9103 };

// Skyrim.esm's records: FACT WinterholdJailFaction 0xea8, whose members are
// the Chill's frost atronachs, and FACT PlayerFaction 0xdb1; NPC_ Thonar
// 0x133ba, whom Cidhna Mine's start makes killable; NPC_
// WinterholdJailFrostAtronach 0xea6
constexpr uint32_t kJail = 0x00000ea8;
constexpr uint32_t kPlayers = 0x00000db1;
constexpr uint32_t kThonar = 0x000133ba;
constexpr uint32_t kAtronach = 0x00000ea6;

MpActor& Join(PartOne& p, Networking::UserId user, uint32_t actor)
{
  DoConnect(p, user);
  p.CreateActor(actor, kSpot, 0, 0x3c);
  p.SetUserActor(user, actor);
  return p.worldState.GetFormAt<MpActor>(actor);
}

void Both(PartOne& p)
{
  p.SetWorldForms({});
  Join(p, 0, kHost);
  Join(p, 1, kGuest);
  p.Tick();
  p.Messages().clear();
}

void LeaveBoth(PartOne& p)
{
  p.SetWorldForms({});
  p.DestroyActor(kGuest);
  DoDisconnect(p, 1);
  p.DestroyActor(kHost);
  DoDisconnect(p, 0);
}

Arg Faction(uint32_t formId)
{
  SpSnippetObjectArgument object;
  object.formId = formId;
  object.type = "Faction";
  return Arg(object);
}

// `user`'s game reports the script call `cls`.`fn`(args) on `self`
void Report(PartOne& p, Networking::UserId user, const char* cls,
            const char* fn, uint32_t self, std::vector<Arg> args,
            const char* caller, const char* handler)
{
  ScriptCallMessage msg;
  msg.epoch = 0;
  msg.selfId = self;
  msg.cls = cls;
  msg.fn = fn;
  msg.args = std::move(args);
  msg.caller = caller;
  msg.handler = handler;
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

// the Chill's trigger on its host: the jail's faction and the player's made
// enemies as a prisoner walks out
void Escape(PartOne& p, Networking::UserId user)
{
  Report(p, user, "Faction", "SetEnemy", kJail,
         { Faction(kPlayers), Arg(false), Arg(false) },
         "WinterholdJailTriggerScript", "OnTriggerEnter");
}

// the guard's line on the arrested player's game: the two allied again
void Arrest(PartOne& p, Networking::UserId user)
{
  Report(p, user, "Faction", "SetAlly", kJail,
         { Faction(kPlayers), Arg(false), Arg(false) }, "TIF__00020F99",
         "Fragment_0");
}

// the writes `user`'s game was told to run since the last clear, each as
// "Class.Function self arguments", in order
std::vector<std::string> RunOn(PartOne& p, Networking::UserId user)
{
  p.Tick();
  std::vector<std::string> out;
  for (auto& m : p.Messages()) {
    if (m.userId != user || m.j["t"] != MsgType::SpSnippet) {
      continue;
    }
    const std::string cls = m.j["class"].get<std::string>();
    if (cls != "Faction" && cls != "ActorBase") {
      continue;
    }
    out.push_back(
      fmt::format("{}.{} {:x} {}", cls, m.j["function"].get<std::string>(),
                  m.j["selfId"].get<uint32_t>(), m.j["arguments"].dump()));
  }
  return out;
}

Write Kept(PartOne& p, uint32_t form, uint8_t call, uint32_t other,
           bool first = false, bool second = false, int32_t value = 0)
{
  Write write;
  write.form = FormDesc::FromFormId(form, p.worldState.espmFiles);
  write.call = call;
  if (call != 4) {
    write.other = FormDesc::FromFormId(other, p.worldState.espmFiles);
  }
  write.first = first;
  write.second = second;
  write.value = value;
  return write;
}

// `user`'s own movement report, standing at the spot: a login's first
void Stand(PartOne& p, Networking::UserId user, MpActor& actor)
{
  static uint8_t unparsed[] = { Networking::MinPacketId, '{', '}' };
  RawMessageData raw;
  raw.userId = user;
  raw.unparsed = unparsed;
  raw.unparsedLength = sizeof(unparsed);
  UpdateMovementMessage msg;
  msg.idx = actor.GetIdx();
  msg.data.pos = { kSpot.x, kSpot.y, kSpot.z };
  msg.data.rot = { 0, 0, 0 };
  msg.data.isInJumpState = false;
  msg.data.isWeapDrawn = false;
  msg.data.isBlocking = false;
  msg.data.worldOrCell = 0x3c;
  msg.data.runMode = "Standing";
  p.GetActionListener().OnUpdateMovement(raw, msg);
}

struct LogCapture
{
  std::shared_ptr<spdlog::logger> old = spdlog::default_logger();
  std::ostringstream oss;
  LogCapture()
  {
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(oss);
    auto logger = std::make_shared<spdlog::logger>("world-forms-test", sink);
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
         at = log.find(line, at + 1)) {
      ++n;
    }
    return n;
  }
};

const char* const kEnemyRun =
  R"(Faction.SetEnemy ea8 [{"formId":3505,"type":"Faction"},false,false])";
const char* const kAllyRun =
  R"(Faction.SetAlly ea8 [{"formId":3505,"type":"Faction"},false,false])";
}

TEST_CASE("The change form keeps the world's writes to forms nobody owns in "
          "their order, and older records read as none",
          "[WorldForms]")
{
  MpChangeForm changeForm;
  changeForm.recType = MpChangeForm::REFR;
  Write ally;
  ally.form = FormDesc::FromString("ea8:Skyrim.esm");
  ally.call = 1;
  ally.other = FormDesc::FromString("db1:Skyrim.esm");
  ally.second = true;
  Write reaction = ally;
  reaction.call = 3;
  reaction.second = false;
  reaction.value = 3;
  Write essential;
  essential.form = FormDesc::FromString("133ba:Skyrim.esm");
  essential.call = 4;
  changeForm.worldForms = std::vector<Write>{ ally, reaction, essential };

  simdjson::dom::parser parser;
  const std::string dump = MpChangeForm::ToJson(changeForm).dump();
  auto element = parser.parse(dump).value();
  const MpChangeForm restored = MpChangeForm::JsonToChangeForm(element);
  REQUIRE(restored.worldForms == changeForm.worldForms);

  nlohmann::json older = MpChangeForm::ToJson(MpChangeForm());
  REQUIRE(!older.contains("worldForms"));
  const std::string olderDump = older.dump();
  auto olderElement = parser.parse(olderDump).value();
  REQUIRE(!MpChangeForm::JsonToChangeForm(olderElement).worldForms);
}
