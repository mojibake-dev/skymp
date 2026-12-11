#include "ActionListener.h"
#include "Messages.h"
#include "MpChangeForms.h"
#include "SpSnippet.h"
#include "TestUtils.hpp"
#include "UpdateMovementMessage.h"
#include "wire_bridge_cxx/rules.h"
#include <catch2/catch_all.hpp>
#include <chrono>
#include <fmt/format.h>
#include <functional>
#include <simdjson.h>
#include <string>
#include <vector>

PartOne& GetPartOne();

// A faction's relation to the player's faction is each player's own: one
// engine holds one relation, toward its own player, so a write a script made
// for one player and ran on another player's game turned that game's faction
// on its own player. Such a write is kept on the player's own record with the
// shared clock's day, run on that player's own game alone and on no other,
// and served to it at its login; a forward of one from a script another game
// ran for that player (the trigger it walked into, in a cell that game hosts)
// is that player's too. Skyrim.esm: FACT WinterholdJailFaction 0xea8, the
// Chill's frost atronachs' own; FACT PlayerFaction 0xdb1, which the player's
// base NPC_ 0x7 lists; NPC_ Thonar 0x133ba; the Chill's trigger 0xeaa in
// WinterholdJail 0x961ff; Whiterun's crime faction 0x267ea, whose jail
// lands in WhiterunDragonsreachBasement 0x4a376, and a cell door there,
// 0xa7618 (DOOR WRJailDoor01, its XLOC level 50, key 0x5aec4), and the
// cell's loose grate 0xa577d (DOOR WRPrisonCellFloorGrate01Door, its XLOC
// level 0, no key).
namespace {
using Write = MpChangeFormREFR::WorldFormWrite;
using Arg = std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>;

constexpr uint32_t kHost = 0xff000b51;
constexpr uint32_t kGuest = 0xff000b52;
constexpr uint32_t kJail = 0xea8;
constexpr uint32_t kPlayers = 0xdb1;
constexpr uint32_t kThonar = 0x133ba;
constexpr uint32_t kChill = 0x961ff;
constexpr uint32_t kChillTrigger = 0xeaa;
constexpr uint32_t kWhiterunCrime = 0x267ea;
constexpr uint32_t kWhiterunJail = 0x4a376;
constexpr uint32_t kCellDoor = 0xa7618;
constexpr uint32_t kGrate = 0xa577d;
const NiPoint3 kSpot{ 133093, -55272, 9103 };

const char* const kEnemyRun =
  R"(Faction.SetEnemy ea8 [{"formId":3505,"type":"Faction"},false,false])";
const char* const kAllyRun =
  R"(Faction.SetAlly ea8 [{"formId":3505,"type":"Faction"},false,false])";

uint64_t NowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

// the shared clock pinned at a day for the test's length
struct PinnedClock
{
  PinnedClock(PartOne& p_, float day)
    : p(p_)
    , old(p_.worldState.gameTime)
  {
    Set(day);
  }
  ~PinnedClock() { p.worldState.gameTime = old; }
  void Set(float day)
  {
    p.worldState.gameTime = [day] {
      GameTimeNow t;
      t.daysPassed = day;
      t.timeScale = 20.f;
      return t;
    };
  }
  PartOne& p;
  std::function<GameTimeNow()> old;
};

Arg FactionArg(uint32_t formId)
{
  SpSnippetObjectArgument object;
  object.formId = formId;
  object.type = "Faction";
  return Arg(object);
}

ScriptCallMessage Call(const char* fn, uint32_t self,
                       const char* caller = "TIF__00020F99",
                       const char* handler = "Fragment_0")
{
  ScriptCallMessage msg;
  msg.epoch = 0;
  msg.selfId = self;
  msg.cls = "Faction";
  msg.fn = fn;
  msg.args = { FactionArg(kPlayers), Arg(false), Arg(false) };
  msg.caller = caller;
  msg.handler = handler;
  return msg;
}

void Send(PartOne& p, Networking::UserId user, const ScriptCallMessage& msg)
{
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

// `user`'s game's own write of `fn`(PlayerFaction) on the jail's faction
void Own(PartOne& p, Networking::UserId user, const char* fn)
{
  Send(p, user, Call(fn, kJail));
}

void Report(PartOne& p, Networking::UserId user, MpActor& me,
            uint32_t worldOrCell, const NiPoint3& pos)
{
  static uint8_t unparsed[] = { Networking::MinPacketId, '{', '}' };
  RawMessageData raw;
  raw.userId = user;
  raw.unparsed = unparsed;
  raw.unparsedLength = sizeof(unparsed);
  UpdateMovementMessage msg;
  msg.idx = me.GetIdx();
  msg.data.pos = { pos.x, pos.y, pos.z };
  msg.data.rot = { 0, 0, 0 };
  msg.data.isInJumpState = false;
  msg.data.isWeapDrawn = false;
  msg.data.isBlocking = false;
  msg.data.worldOrCell = worldOrCell;
  msg.data.runMode = "Standing";
  p.GetActionListener().OnUpdateMovement(raw, msg);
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

MpActor& Join(PartOne& p, Networking::UserId user, uint32_t actor,
              const NiPoint3& at = kSpot, uint32_t cell = 0x3c)
{
  DoConnect(p, user);
  p.CreateActor(actor, at, 0, cell);
  p.SetUserActor(user, actor);
  return p.worldState.GetFormAt<MpActor>(actor);
}

void Leave(PartOne& p)
{
  p.SetWorldForms({});
  p.DestroyActor(kGuest);
  DoDisconnect(p, 1);
  p.DestroyActor(kHost);
  DoDisconnect(p, 0);
}

// the Faction and ActorBase natives `user`'s game was told to run since the
// last clear, each as "Class.Function self arguments", in order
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

// whether `user`'s game was told Actor.StopCombatAlarm on `actor` since the
// last clear, its self as that game's engine numbers it: its own player is
// 0x14 there (SpSnippet::ClientFormId)
bool StopSent(PartOne& p, Networking::UserId user, uint32_t actor)
{
  const uint32_t self =
    SpSnippet::ClientFormId(actor, p.serverState.ActorByUser(user));
  for (auto& m : p.Messages()) {
    if (m.userId == user && m.j.contains("t") &&
        m.j["t"] == MsgType::SpSnippet && m.j["class"] == "Actor" &&
        m.j["function"] == "StopCombatAlarm" && m.j["selfId"] == self) {
      return true;
    }
  }
  return false;
}

// whether `user`'s game was sent `ref`'s property `name` with a value
// `holds` accepts since the last clear
template <class Holds>
bool PropertySent(PartOne& p, Networking::UserId user, MpObjectReference& ref,
                  const char* name, Holds holds)
{
  for (auto& m : p.Messages()) {
    auto prop = dynamic_cast<UpdatePropertyMessage*>(m.message.get());
    if (m.userId == user && prop && prop->idx == ref.GetIdx() &&
        prop->propName == name && holds(prop->dataDump)) {
      return true;
    }
  }
  return false;
}

// the player's own relation writes as its stored record writes them
nlohmann::json OwnRelations(MpActor& actor)
{
  const nlohmann::json j = MpChangeForm::ToJson(actor.GetChangeForm());
  return j.contains("playerRelations") ? j["playerRelations"]
                                       : nlohmann::json();
}

Write Kept(PartOne& p, uint32_t form, uint8_t call, uint32_t other)
{
  Write write;
  write.form = FormDesc::FromFormId(form, p.worldState.espmFiles);
  write.call = call;
  if (call != 4) {
    write.other = FormDesc::FromFormId(other, p.worldState.espmFiles);
  }
  return write;
}
}

TEST_CASE("Inside another player's acting scope, the host's run of a "
          "trigger's relation write with the player's faction is that "
          "player's own: forwarded, run on that player's game alone and kept "
          "on its record, the world's record untouched",
          "[PlayerRelations][espm]")
{
  PartOne& p = GetPartOne();
  p.SetWorldForms({});
  auto& trigger = p.worldState.GetFormAt<MpObjectReference>(kChillTrigger);
  const NiPoint3 by = trigger.GetPos() + NiPoint3{ 100.f, 0.f, 0.f };
  auto& host = Join(p, 0, kHost, by, kChill);
  auto& guest = Join(p, 1, kGuest, by, kChill);
  for (MpActor* actor : { &host, &guest }) {
    actor->SetPos(by);
    actor->ForceSubscriptionsUpdate();
  }
  const auto past = NowMs() + skymp::rules::host_grace_ms() + 2'000;
  p.TickCellHosts(past);
  Loaded(p, 0, kChill);
  p.TickCellHosts(past);
  REQUIRE(p.GetCellHost(kChill).player == kHost);
  p.Messages().clear();

  // the guest walks out through the trigger the host's game runs: the
  // host's run of its script for the guest forwards the enemy
  ScriptCallMessage msg =
    Call("SetEnemy", kJail, "WinterholdJailTriggerScript", "OnTriggerEnter");
  msg.forward = true;
  msg.acting = kGuest;
  msg.cause = ScriptCallMessage::Cause{ 6, kChillTrigger, 1 };
  Send(p, 0, msg);

  REQUIRE(RunOn(p, 1) == std::vector<std::string>{ kEnemyRun });
  REQUIRE(RunOn(p, 0).empty());
  REQUIRE(p.GetWorldForms().empty());
  REQUIRE(OwnRelations(guest).dump().find("\"call\":2") != std::string::npos);
  REQUIRE(OwnRelations(host).is_null());

  Leave(p);
}

TEST_CASE("A player's own game's relation write with the player's faction is "
          "its own: kept on its record and run on no other game, the world's "
          "record untouched; a write that names no player's faction stays "
          "the world's",
          "[PlayerRelations][espm]")
{
  PartOne& p = GetPartOne();
  p.SetWorldForms({});
  Join(p, 0, kHost);
  auto& guest = Join(p, 1, kGuest);
  p.Tick();
  p.Messages().clear();

  // the guard's line on the arrested player's own game
  Own(p, 1, "SetAlly");
  REQUIRE(RunOn(p, 0).empty());
  REQUIRE(p.GetWorldForms().empty());
  REQUIRE(OwnRelations(guest).dump().find("\"call\":1") != std::string::npos);

  Leave(p);
}

TEST_CASE("A player's own relation writes are kept on its stored record with "
          "the shared clock's day, and older records read as none",
          "[PlayerRelations]")
{
  nlohmann::json stored = MpChangeForm::ToJson(MpChangeForm());
  stored["recType"] = MpChangeForm::ACHR;
  stored["playerRelations"] = { { "entries",
                                  nlohmann::json::array(
                                    { { { "formDesc", "ea8:Skyrim.esm" },
                                        { "call", 1 },
                                        { "first", false },
                                        { "second", false },
                                        { "value", 0 },
                                        { "other", "db1:Skyrim.esm" },
                                        { "day", 1.5 } },
                                      { { "formDesc", "ea8:Skyrim.esm" },
                                        { "call", 2 },
                                        { "first", false },
                                        { "second", false },
                                        { "value", 0 },
                                        { "other", "db1:Skyrim.esm" },
                                        { "day", 2.25 } } }) } };
  simdjson::dom::parser parser;
  const std::string dump = stored.dump();
  auto element = parser.parse(dump).value();
  const nlohmann::json written =
    MpChangeForm::ToJson(MpChangeForm::JsonToChangeForm(element));
  REQUIRE(written.contains("playerRelations"));
  REQUIRE(written["playerRelations"] == stored["playerRelations"]);

  nlohmann::json older = MpChangeForm::ToJson(MpChangeForm());
  const std::string olderDump = older.dump();
  auto olderElement = parser.parse(olderDump).value();
  REQUIRE(!MpChangeForm::ToJson(MpChangeForm::JsonToChangeForm(olderElement))
             .contains("playerRelations"));
}

TEST_CASE("The world's kept writes with the player's faction, from before "
          "they were each player's own, leave the world's record at its "
          "load; the rest stay",
          "[PlayerRelations][espm]")
{
  PartOne& running = GetPartOne();
  const std::vector<Write> before = { Kept(running, kThonar, 4, 0),
                                      Kept(running, kJail, 2, kPlayers),
                                      Kept(running, kPlayers, 3, kJail) };
  running.SetWorldForms(before);
  const MpChangeForm saved = running.WorldJournal().GetChangeForm();
  running.SetWorldForms({});

  PartOne& restarted = GetPartOne();
  restarted.worldState.LoadChangeForm(saved, restarted.CreateFormCallbacks());
  REQUIRE(restarted.GetWorldForms() ==
          std::vector<Write>{ Kept(restarted, kThonar, 4, 0) });
  restarted.SetWorldForms({});
}

TEST_CASE("An arrest tells every game to stop its fight with the prisoner, "
          "as the engine's own arrest does on the prisoner's game alone",
          "[PlayerRelations][Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 10.f);
  Join(p, 0, kHost);
  Join(p, 1, kGuest);
  p.Tick();
  p.Messages().clear();

  DoMessage(p, 1,
            nlohmann::json{ { "t", MsgType::Arrest },
                            { "faction", kWhiterunCrime },
                            { "days", 1 } });
  REQUIRE(p.worldState.GetFormAt<MpActor>(kGuest).GetCrimeRecord().jail);
  REQUIRE(StopSent(p, 0, kGuest));
  REQUIRE(StopSent(p, 1, kGuest));

  Leave(p);
}

TEST_CASE("A prisoner killed outside its jail's cell respawns where any "
          "player does, its term kept",
          "[PlayerRelations][Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 10.f);
  auto& prisoner = Join(p, 0, kHost);
  const auto& files = p.worldState.espmFiles;
  const auto spawn = prisoner.GetSpawnPoint();
  DoMessage(p, 0,
            nlohmann::json{ { "t", MsgType::Arrest },
                            { "faction", kWhiterunCrime },
                            { "days", 1 } });
  const auto term = prisoner.GetCrimeRecord().jail;
  REQUIRE(term.has_value());

  // killed out on the street, its term still standing
  prisoner.Kill();
  prisoner.Respawn();
  REQUIRE(!prisoner.IsDead());
  REQUIRE(prisoner.GetCellOrWorld().ToFormId(files) ==
          spawn.cellOrWorldDesc.ToFormId(files));
  REQUIRE((prisoner.GetPos() - spawn.pos).Length() < 1.f);
  REQUIRE(prisoner.GetCrimeRecord().jail == term);

  p.DestroyActor(kHost);
  DoDisconnect(p, 0);
}

TEST_CASE("A prisoner killed in its jail's cell stands again there as its "
          "arrest left it: every game stops its fight with it, the cell's "
          "doors are shut and locked as the game files have them, and its "
          "own relation writes since its arrest are undone on its game",
          "[PlayerRelations][Jail][espm]")
{
  PartOne& p = GetPartOne();
  p.worldState.locksEnabled = true;
  PinnedClock clock(p, 10.f);
  p.SetWorldForms({});
  auto& prisoner = Join(p, 0, kHost);
  Join(p, 1, kGuest);
  p.Tick();

  // the arrest's line allies the jail's faction to the player before the
  // arrest; the escape's trigger makes them enemies after it
  Own(p, 0, "SetAlly");
  DoMessage(p, 0,
            nlohmann::json{ { "t", MsgType::Arrest },
                            { "faction", kWhiterunCrime },
                            { "days", 1 } });
  REQUIRE(prisoner.GetCrimeRecord().jail);
  clock.Set(10.25f);
  Own(p, 0, "SetEnemy");

  // the cell's door as the escape left it: picked and open
  auto& door = p.worldState.GetFormAt<MpObjectReference>(kCellDoor);
  MpChangeFormREFR::Lock picked;
  picked.level = 50;
  picked.key = 0x5aec4;
  picked.locked = false;
  door.SetLock(picked);
  door.SetOpen(true);

  // killed in its jail's cell
  const auto jail = p.JailOf(kWhiterunCrime);
  REQUIRE(jail.has_value());
  Report(p, 0, prisoner, jail->landingWorldOrCell,
         jail->landingPos + NiPoint3{ 50.f, 0.f, 0.f });
  prisoner.Kill();
  p.Messages().clear();
  prisoner.Respawn();
  REQUIRE(!prisoner.IsDead());
  REQUIRE(prisoner.GetCellOrWorld().ToFormId(p.worldState.espmFiles) ==
          kWhiterunJail);

  REQUIRE(StopSent(p, 0, kHost));
  REQUIRE(StopSent(p, 1, kHost));
  const auto lock = door.GetChangeForm().lock;
  REQUIRE(lock.has_value());
  REQUIRE(lock->locked);
  REQUIRE(lock->level == 50);
  REQUIRE_FALSE(door.IsOpen());
  REQUIRE(RunOn(p, 0) == std::vector<std::string>{ kAllyRun });
  REQUIRE(OwnRelations(prisoner).dump().find("\"call\":2") ==
          std::string::npos);

  door.SetOpen(false);
  p.worldState.locksEnabled = false;
  Leave(p);
}

TEST_CASE("A recorded arrest shuts every door of its jail's cell and returns "
          "each to the game files' lock, the cell door and the loose grate "
          "among them, sent to the game that hosts the cell",
          "[PlayerRelations][Jail][espm]")
{
  PartOne& p = GetPartOne();
  p.worldState.locksEnabled = true;
  PinnedClock clock(p, 10.f);
  p.SetWorldForms({});
  auto& door = p.worldState.GetFormAt<MpObjectReference>(kCellDoor);
  auto& grate = p.worldState.GetFormAt<MpObjectReference>(kGrate);
  // the host's player in the jail, hosting its cell; the guest on the street
  const NiPoint3 inJail = door.GetPos() + NiPoint3{ 100.f, 0.f, 0.f };
  auto& host = Join(p, 0, kHost, inJail, kWhiterunJail);
  host.SetPos(inJail);
  host.ForceSubscriptionsUpdate();
  Join(p, 1, kGuest);
  const auto past = NowMs() + skymp::rules::host_grace_ms() + 2'000;
  p.TickCellHosts(past);
  Loaded(p, 0, kWhiterunJail);
  p.TickCellHosts(past);
  REQUIRE(p.GetCellHost(kWhiterunJail).player == kHost);

  // the cell door and the grate as an escape left them: picked and open
  MpChangeFormREFR::Lock picked;
  picked.level = 50;
  picked.key = 0x5aec4;
  picked.locked = false;
  door.SetLock(picked);
  door.SetOpen(true);
  MpChangeFormREFR::Lock lifted;
  lifted.locked = false;
  grate.SetLock(lifted);
  grate.SetOpen(true);
  p.Messages().clear();

  // the guest is arrested in Whiterun: a recorded arrest of its own
  DoMessage(p, 1,
            nlohmann::json{ { "t", MsgType::Arrest },
                            { "faction", kWhiterunCrime },
                            { "days", 1 } });
  REQUIRE(p.worldState.GetFormAt<MpActor>(kGuest).GetCrimeRecord().jail);

  const auto doorLock = door.GetChangeForm().lock;
  REQUIRE(doorLock.has_value());
  REQUIRE(doorLock->locked);
  REQUIRE(doorLock->level == 50);
  REQUIRE(doorLock->key == 0x5aec4);
  REQUIRE_FALSE(door.IsOpen());
  const auto grateLock = grate.GetChangeForm().lock;
  REQUIRE(grateLock.has_value());
  REQUIRE(grateLock->locked);
  REQUIRE(grateLock->level == 0);
  REQUIRE_FALSE(grate.IsOpen());
  const auto locked = [](const std::string& dump) {
    const auto lock = nlohmann::json::parse(dump);
    return lock.is_object() && lock.value("locked", false);
  };
  const auto shut = [](const std::string& dump) { return dump == "false"; };
  REQUIRE(PropertySent(p, 0, door, "lock", locked));
  REQUIRE(PropertySent(p, 0, door, "isOpen", shut));
  REQUIRE(PropertySent(p, 0, grate, "lock", locked));

  door.SetOpen(false);
  grate.SetOpen(false);
  p.worldState.locksEnabled = false;
  Leave(p);
}

TEST_CASE("A jail cell's door reset drops each door's recorded graph state "
          "with its open state, so the cell's next host restores no open "
          "door, a door already shut with its graph still recorded among them",
          "[PlayerRelations][Jail][espm]")
{
  PartOne& p = GetPartOne();
  p.worldState.locksEnabled = true;
  PinnedClock clock(p, 10.f);
  p.SetWorldForms({});
  auto& door = p.worldState.GetFormAt<MpObjectReference>(kCellDoor);
  auto& grate = p.worldState.GetFormAt<MpObjectReference>(kGrate);
  auto& prisoner = Join(p, 0, kHost);
  p.Tick();

  // the cell door as a pick and an open left it, its owner's record holding
  // the open door's graph; the grate shut again, its graph still recorded
  MpChangeFormREFR::Lock picked;
  picked.level = 50;
  picked.key = 0x5aec4;
  picked.locked = false;
  door.SetLock(picked);
  door.SetOpen(true);
  ScriptStateRecord opened;
  opened.graph = "0011223344556677";
  door.SetScriptState(opened);
  grate.SetOpen(false);
  grate.SetScriptState(opened);

  DoMessage(p, 0,
            nlohmann::json{ { "t", MsgType::Arrest },
                            { "faction", kWhiterunCrime },
                            { "days", 1 } });
  REQUIRE(prisoner.GetCrimeRecord().jail);

  REQUIRE_FALSE(door.IsOpen());
  REQUIRE(door.GetScriptState().has_value());
  REQUIRE_FALSE(door.GetScriptState()->graph.has_value());
  REQUIRE(grate.GetScriptState().has_value());
  REQUIRE_FALSE(grate.GetScriptState()->graph.has_value());

  door.SetScriptState(std::nullopt);
  grate.SetScriptState(std::nullopt);
  door.SetOpen(false);
  p.worldState.locksEnabled = false;
  p.DestroyActor(kHost);
  DoDisconnect(p, 0);
}

TEST_CASE("A player killed outside any jail respawns with every game told to "
          "stop its fight with it, as the single game's reload ends every "
          "fight with its player",
          "[PlayerRelations][espm]")
{
  PartOne& p = GetPartOne();
  auto& player = Join(p, 0, kHost);
  Join(p, 1, kGuest);
  p.Tick();
  REQUIRE_FALSE(player.GetCrimeRecord().jail);

  player.Kill();
  p.Messages().clear();
  player.Respawn();
  REQUIRE(!player.IsDead());

  REQUIRE(StopSent(p, 0, kHost));
  REQUIRE(StopSent(p, 1, kHost));

  Leave(p);
}
