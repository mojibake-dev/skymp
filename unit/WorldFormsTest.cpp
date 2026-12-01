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

Arg FactionArg(uint32_t formId)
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
         { FactionArg(kPlayers), Arg(false), Arg(false) },
         "WinterholdJailTriggerScript", "OnTriggerEnter");
}

// the guard's line on the arrested player's game: the two allied again
void Arrest(PartOne& p, Networking::UserId user)
{
  Report(p, user, "Faction", "SetAlly", kJail,
         { FactionArg(kPlayers), Arg(false), Arg(false) }, "TIF__00020F99",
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

TEST_CASE("An escape's enemy and an arrest's ally, each reported by the game "
          "whose script made it, are the world's: the later replaces the "
          "earlier, and a repeat goes nowhere",
          "[WorldForms][espm]")
{
  PartOne& p = GetPartOne();
  Both(p);

  // a prisoner walks out of the Chill, which the host's game runs: its
  // trigger's script makes the jail's faction the players' enemy there
  Escape(p, 0);
  REQUIRE(p.GetWorldForms() ==
          std::vector<Write>{ Kept(p, kJail, 2, kPlayers) });
  REQUIRE(RunOn(p, 1) == std::vector<std::string>{ kEnemyRun });
  REQUIRE(RunOn(p, 0).empty());

  // the same player is arrested in Winterhold again: the guard's line runs
  // on that player's own game and allies the two; the host's game, whose
  // atronachs guard the Chill, is told
  p.Messages().clear();
  Arrest(p, 1);
  REQUIRE(p.GetWorldForms() ==
          std::vector<Write>{ Kept(p, kJail, 1, kPlayers) });
  REQUIRE(RunOn(p, 0) == std::vector<std::string>{ kAllyRun });

  // the record ends with it: a second report changes nothing and goes to
  // nobody, from either game
  p.Messages().clear();
  Arrest(p, 1);
  Arrest(p, 0);
  REQUIRE(p.GetWorldForms() ==
          std::vector<Write>{ Kept(p, kJail, 1, kPlayers) });
  REQUIRE(RunOn(p, 0).empty());
  REQUIRE(RunOn(p, 1).empty());

  LeaveBoth(p);
}

TEST_CASE("The world's writes to forms nobody owns survive a restart through "
          "the journal's record, and a login after it runs them in their "
          "order at its first movement",
          "[WorldForms][espm]")
{
  PartOne& running = GetPartOne();
  Both(running);
  // the Reach's arrest after the ambush makes Thonar killable; the escape
  // and a one-way reaction stand beside it
  Report(running, 0, "ActorBase", "SetEssential", kThonar, { Arg(false) },
         "QF_MS02_00040A5E", "Fragment_47");
  Escape(running, 0);
  Report(running, 1, "Faction", "SetReaction", kPlayers,
         { FactionArg(kJail), Arg(3.0) }, "WinterholdJailTriggerScript",
         "OnTriggerEnter");
  const std::vector<Write> kept = {
    Kept(running, kThonar, 4, 0), Kept(running, kJail, 2, kPlayers),
    Kept(running, kPlayers, 3, kJail, false, false, 3)
  };
  REQUIRE(running.GetWorldForms() == kept);
  const MpChangeForm saved = running.WorldJournal().GetChangeForm();
  REQUIRE(saved.worldForms == kept);
  LeaveBoth(running);

  // The restarted server: a fresh world reading the saved record
  PartOne& restarted = GetPartOne();
  restarted.worldState.LoadChangeForm(saved, restarted.CreateFormCallbacks());
  REQUIRE(restarted.GetWorldForms() == kept);

  // nothing at the login itself; at the player's first movement, each
  // write as its native, in the order they were made
  auto& player = Join(restarted, 0, kHost);
  restarted.Messages().clear();
  REQUIRE(RunOn(restarted, 0).empty());
  Stand(restarted, 0, player);
  REQUIRE(
    RunOn(restarted, 0) ==
    std::vector<std::string>{
      R"(ActorBase.SetEssential 133ba [false])", kEnemyRun,
      R"(Faction.SetReaction db1 [{"formId":3752,"type":"Faction"},3.0])" });
  // once: a second movement runs nothing again
  restarted.Messages().clear();
  Stand(restarted, 0, player);
  REQUIRE(RunOn(restarted, 0).empty());

  restarted.SetWorldForms({});
  restarted.DestroyActor(kHost);
  DoDisconnect(restarted, 0);
}

TEST_CASE("A write on a form that is no record of the native's class, toward "
          "a form that is no faction, or with a reaction the engine has "
          "none of, is refused by name and recorded nowhere",
          "[WorldForms][espm]")
{
  PartOne& p = GetPartOne();
  Both(p);
  {
    LogCapture log;
    // a faction's native on an actor base, and a base's on a faction: one
    // from each game, since a game's refusals of one name are logged once
    // in their window
    Report(p, 0, "Faction", "SetAlly", kThonar,
           { FactionArg(kPlayers), Arg(false), Arg(false) }, "TIF__00020F99",
           "Fragment_0");
    Report(p, 1, "ActorBase", "SetEssential", kJail, { Arg(false) },
           "QF_MS02_00040A5E", "Fragment_47");
    REQUIRE(log.Count("is no record of the native's class by the master "
                      "files") == 2);
    // toward the frost atronach's base, which is no faction
    Report(p, 0, "Faction", "SetEnemy", kJail,
           { FactionArg(kAtronach), Arg(false), Arg(false) },
           "WinterholdJailTriggerScript", "OnTriggerEnter");
    REQUIRE(log.Count("E_WORLDFORM_OTHER") == 1);
    Report(p, 1, "Faction", "SetReaction", kJail,
           { FactionArg(kPlayers), Arg(7.0) }, "WinterholdJailTriggerScript",
           "OnTriggerEnter");
    REQUIRE(log.Count("E_WORLDFORM_VALUE") == 1);
  }
  REQUIRE(p.GetWorldForms().empty());
  REQUIRE(RunOn(p, 0).empty());
  REQUIRE(RunOn(p, 1).empty());
  // a fitting write is taken right after them
  Arrest(p, 1);
  REQUIRE(p.GetWorldForms() ==
          std::vector<Write>{ Kept(p, kJail, 1, kPlayers) });

  LeaveBoth(p);
}

TEST_CASE("A write that replaces a kept write is run on its own game too, "
          "behind the relay of the write it replaced",
          "[WorldForms][espm]")
{
  PartOne& p = GetPartOne();
  Both(p);

  // the host's trigger and the guest's arrest in one moment: the escape
  // reaches the server first and is relayed to the guest, whose game has
  // made its ally already and runs the relayed enemy over it
  Escape(p, 0);
  REQUIRE(RunOn(p, 1) == std::vector<std::string>{ kEnemyRun });
  // the guest's ally arrives and replaces the enemy: the host runs it, and
  // the guest's game is told its own ally again, behind that enemy
  p.Messages().clear();
  Arrest(p, 1);
  REQUIRE(p.GetWorldForms() ==
          std::vector<Write>{ Kept(p, kJail, 1, kPlayers) });
  REQUIRE(RunOn(p, 0) == std::vector<std::string>{ kAllyRun });
  REQUIRE(RunOn(p, 1) == std::vector<std::string>{ kAllyRun });

  // a write that replaces none is its reporter's already: the others alone
  p.Messages().clear();
  Report(p, 1, "ActorBase", "SetEssential", kThonar, { Arg(false) },
         "QF_MS02_00040A5E", "Fragment_47");
  REQUIRE(
    RunOn(p, 0) ==
    std::vector<std::string>{ R"(ActorBase.SetEssential 133ba [false])" });
  REQUIRE(RunOn(p, 1).empty());

  LeaveBoth(p);
}
