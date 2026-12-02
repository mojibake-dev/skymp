#include "ActionListener.h"
#include "HostGrantMessage.h"
#include "Messages.h"
#include "MpChangeForms.h"
#include "TestUtils.hpp"
#include "wire_bridge_cxx/rules.h"
#include <catch2/catch_all.hpp>
#include <chrono>
#include <functional>
#include <simdjson.h>

PartOne& GetPartOne();

// A cell's reset is its host's engine's (ADR-063). The server remembers one
// number per cell, the Calendar hour at which its last host left it, on the
// world's journal, and the first grant after the cell stood unhosted carries
// it once: the new host's game hands it to its engine as the cell's detach
// time and the engine's own reset pass decides.

namespace {
using Hour = MpChangeFormREFR::CellLeftHour;

constexpr uint32_t kTamriel = 0x3c;
constexpr uint32_t kFirst = 0xff000ce1;
constexpr uint32_t kSecond = 0xff000ce2;
// the exterior grid square (2, 0) of Tamriel, as CellHostTest stands in it
const NiPoint3 kHere{ 9000.f, 500.f, 0.f };
// well past the grace a host keeps its cell after leaving it (CellHostTest
// says why a tick is taken well past the deadline)
constexpr uint64_t kPastMs = 2'000;

uint64_t NowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

MpActor& Player(PartOne& p, Networking::UserId user, uint32_t id)
{
  DoConnect(p, user);
  p.CreateActor(id, kHere, 0, kTamriel);
  p.SetUserActor(user, id);
  return p.worldState.GetFormAt<MpActor>(id);
}

void CellLoaded(PartOne& p, Networking::UserId user, uint32_t cell,
                bool loaded = true)
{
  DoMessage(p, user,
            nlohmann::json{ { "t", MsgType::CellLoaded },
                            { "cell", cell },
                            { "loaded", loaded } });
}

// `user`'s game unloads `cell` and its grace as the cell's host runs out
void Leaves(PartOne& p, Networking::UserId user, uint32_t cell)
{
  const auto now = NowMs();
  CellLoaded(p, user, cell, false);
  p.TickCellHosts(now + skymp::rules::host_grace_ms() + kPastMs);
}

std::vector<HostGrantMessage> GrantsTo(PartOne& p, Networking::UserId user)
{
  std::vector<HostGrantMessage> out;
  for (auto& m : p.Messages()) {
    if (m.userId != user) {
      continue;
    }
    if (auto typed = dynamic_cast<HostGrantMessage*>(m.message.get())) {
      out.push_back(*typed);
    }
  }
  return out;
}

// the server's clock at a count of days passed, for a case's length
struct ClockAt
{
  PartOne& p;
  std::function<GameTimeNow()> saved;
  float day;
  ClockAt(PartOne& partOne, float startDay)
    : p(partOne)
    , saved(partOne.worldState.gameTime)
    , day(startDay)
  {
    p.worldState.gameTime = [this] {
      GameTimeNow t;
      t.daysPassed = day;
      return t;
    };
  }
  ~ClockAt() { p.worldState.gameTime = saved; }
};

Hour Kept(PartOne& p, uint32_t cell, uint32_t hour)
{
  return { FormDesc::FromFormId(cell, p.worldState.espmFiles), hour };
}
}

TEST_CASE("A cell's last host leaving stamps the Calendar hour, and the "
          "cell's next grant carries it once",
          "[CellReset][espm]")
{
  auto& p = GetPartOne();
  ClockAt clock(p, 10.5f); // hour 252
  Player(p, 0, kFirst);
  const auto cell = p.worldState.CellOf(kTamriel, kHere);
  REQUIRE(cell.has_value());

  // the cell's first grant: nobody has left it, so no hour
  p.Messages().clear();
  CellLoaded(p, 0, *cell);
  auto grants = GrantsTo(p, 0);
  REQUIRE(grants.size() == 1);
  REQUIRE(grants.front().epoch == 1);
  REQUIRE_FALSE(grants.front().leftHour.has_value());
  REQUIRE(p.GetCellLeftHours().empty());

  // its game unloads the cell and the grace runs out: nobody hosts it, and
  // the hour is kept
  Leaves(p, 0, *cell);
  REQUIRE_FALSE(p.GetCellHost(*cell).hosted);
  REQUIRE(p.GetCellLeftHours() == std::vector<Hour>{ Kept(p, *cell, 252) });

  // 300 game hours on its game loads the cell again: the grant carries the
  // hour, and the server keeps it no longer
  clock.day = 23.f;
  p.Messages().clear();
  CellLoaded(p, 0, *cell);
  grants = GrantsTo(p, 0);
  REQUIRE(grants.size() == 1);
  REQUIRE(grants.front().epoch == 2);
  REQUIRE(grants.front().leftHour == 252u);
  REQUIRE(p.GetCellLeftHours().empty());

  // it leaves again at hour 552 and comes back the same hour: the new hour,
  // never the old one again
  Leaves(p, 0, *cell);
  REQUIRE(p.GetCellLeftHours() == std::vector<Hour>{ Kept(p, *cell, 552) });
  p.Messages().clear();
  CellLoaded(p, 0, *cell);
  grants = GrantsTo(p, 0);
  REQUIRE(grants.size() == 1);
  REQUIRE(grants.front().leftHour == 552u);

  DoDisconnect(p, 0);
  p.DestroyActor(kFirst);
}

TEST_CASE("A cell handed from one host to another was never left: the new "
          "host's grant carries no hour and none is kept",
          "[CellReset][espm]")
{
  auto& p = GetPartOne();
  ClockAt clock(p, 10.5f);
  Player(p, 0, kFirst);
  Player(p, 1, kSecond);
  const auto cell = p.worldState.CellOf(kTamriel, kHere);
  REQUIRE(cell.has_value());
  CellLoaded(p, 0, *cell);
  CellLoaded(p, 1, *cell);
  REQUIRE(p.GetCellHost(*cell).player == kFirst);

  // the host's game unloads the cell while the other still holds it loaded:
  // at the grace's end the other takes it
  clock.day = 30.f;
  p.Messages().clear();
  Leaves(p, 0, *cell);
  REQUIRE(p.GetCellHost(*cell).hosted);
  REQUIRE(p.GetCellHost(*cell).player == kSecond);
  const auto grants = GrantsTo(p, 1);
  REQUIRE(grants.size() == 1);
  REQUIRE(grants.front().epoch == 2);
  REQUIRE_FALSE(grants.front().leftHour.has_value());
  REQUIRE(p.GetCellLeftHours().empty());

  // the second host leaves too: now the cell stands unhosted, at hour 720
  Leaves(p, 1, *cell);
  REQUIRE_FALSE(p.GetCellHost(*cell).hosted);
  REQUIRE(p.GetCellLeftHours() == std::vector<Hour>{ Kept(p, *cell, 720) });

  DoDisconnect(p, 0);
  DoDisconnect(p, 1);
  p.DestroyActor(kFirst);
  p.DestroyActor(kSecond);
}

TEST_CASE("The hours cells were left survive a restart through the "
          "journal's record, and a grant after it carries the cell's",
          "[CellReset][espm]")
{
  PartOne& running = GetPartOne();
  uint32_t cellId = 0;
  MpChangeForm saved;
  {
    ClockAt clock(running, 10.5f);
    Player(running, 0, kFirst);
    const auto cell = running.worldState.CellOf(kTamriel, kHere);
    REQUIRE(cell.has_value());
    cellId = *cell;
    CellLoaded(running, 0, cellId);
    Leaves(running, 0, cellId);
    const std::vector<Hour> kept = { Kept(running, cellId, 252) };
    REQUIRE(running.GetCellLeftHours() == kept);
    saved = running.WorldJournal().GetChangeForm();
    REQUIRE(saved.cellLeftHours == kept);
    DoDisconnect(running, 0);
    running.DestroyActor(kFirst);
  }

  // the record as the database keeps it, and an older record without it
  simdjson::dom::parser parser;
  const std::string dump = MpChangeForm::ToJson(saved).dump();
  auto element = parser.parse(dump).value();
  const MpChangeForm read = MpChangeForm::JsonToChangeForm(element);
  REQUIRE(read.cellLeftHours == saved.cellLeftHours);
  nlohmann::json older = MpChangeForm::ToJson(MpChangeForm());
  REQUIRE(!older.contains("cellLeftHours"));
  const std::string olderDump = older.dump();
  auto olderElement = parser.parse(olderDump).value();
  REQUIRE(!MpChangeForm::JsonToChangeForm(olderElement).cellLeftHours);

  // the restarted server: a fresh world reading the saved record
  PartOne& restarted = GetPartOne();
  restarted.worldState.LoadChangeForm(saved, restarted.CreateFormCallbacks());
  REQUIRE(restarted.GetCellLeftHours() == *saved.cellLeftHours);
  ClockAt later(restarted, 30.f);
  Player(restarted, 0, kFirst);
  restarted.Messages().clear();
  CellLoaded(restarted, 0, cellId);
  const auto grants = GrantsTo(restarted, 0);
  REQUIRE(grants.size() == 1);
  REQUIRE(grants.front().leftHour == 252u);
  REQUIRE(restarted.GetCellLeftHours().empty());

  DoDisconnect(restarted, 0);
  restarted.DestroyActor(kFirst);
}
