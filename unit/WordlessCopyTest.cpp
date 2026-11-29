#include "ActionListener.h"
#include "Messages.h"
#include "TestUtils.hpp"
#include "wire_bridge_cxx/rules.h"
#include <catch2/catch_all.hpp>
#include <chrono>
#include <cmath>
#include <nlohmann/json.hpp>

PartOne& GetPartOne();

namespace {
constexpr uint32_t kWordlessHost = 0xff000c31;
constexpr uint32_t kWordlessGuest = 0xff000c32;
constexpr uint32_t kTamrielWorld = 0x3c;
constexpr uint32_t kWhiterunWorld = 0x1a26f;
// a resident another seat's engine walked through Whiterun's gate: his record
// stands inside the city's own worldspace, while a game that hosts nothing
// holds its own copy of him outside the gate, placed there by its engine's
// schedule, with no word (his record stands beyond that game's grid)
constexpr uint32_t kResident = 0x1a6a4;
const NiPoint3 kOutsideTheGate{ 19262.f, -7201.f, -3595.f };
const NiPoint3 kInsideTheGate{ 1500.f, -2600.f, -3200.5f };
}

TEST_CASE("A game that hosts nothing sights its wordless copy of a resident "
          "whose record stands in another worldspace, in a cell another game "
          "hosts, and is told to move the copy to the record",
          "[CellHost][espm]")
{
  auto& p = GetPartOne();
  p.worldState.npcEnabled = true;
  DoConnect(p, 0);
  p.CreateActor(kWordlessHost, kOutsideTheGate, 0, kTamrielWorld);
  p.SetUserActor(0, kWordlessHost);
  DoConnect(p, 1);
  p.CreateActor(kWordlessGuest, kOutsideTheGate, 0, kTamrielWorld);
  p.SetUserActor(1, kWordlessGuest);
  const auto gate = p.worldState.CellOf(kTamrielWorld, kOutsideTheGate);
  REQUIRE(gate.has_value());
  DoMessage(p, 0,
            nlohmann::json{ { "t", MsgType::CellLoaded },
                            { "cell", *gate },
                            { "loaded", true } });
  REQUIRE(p.GetCellHost(*gate).player == kWordlessHost);

  const auto& form = p.worldState.LookupFormById(kResident);
  REQUIRE(form != nullptr);
  MpActor* resident = form->AsActor();
  REQUIRE(resident != nullptr);
  resident->SetCellOrWorld(
    FormDesc::FromFormId(kWhiterunWorld, p.worldState.espmFiles));
  resident->SetPos(kInsideTheGate);
  p.Messages().clear();

  DoMessage(
    p, 1,
    nlohmann::json{
      { "t", MsgType::ActorSightings },
      { "sightings",
        nlohmann::json::array({ nlohmann::json{
          { "refrId", kResident },
          { "worldOrCell", kTamrielWorld },
          { "pos",
            { kOutsideTheGate.x, kOutsideTheGate.y, kOutsideTheGate.z } },
          { "rot", { 0.f, 0.f, 90.f } } } }) } });
  p.Tick(); // snippets are deferred (SpSnippet.cpp)

  bool moved = false;
  for (auto& m : p.Messages()) {
    if (!(m.j.is_object() && m.j.contains("t") &&
          m.j["t"] == static_cast<int>(MsgType::SpSnippet) &&
          m.j.contains("class") && m.j["class"] == "TESModPlatform" &&
          m.j["function"] == "moveRefrToPosition")) {
      continue;
    }
    REQUIRE(m.userId == 1);
    moved = true;
    const auto& args = m.j["arguments"];
    REQUIRE(args.size() == 9);
    REQUIRE(args[0]["formId"] == kResident);
    REQUIRE(args[2]["type"] == "WorldSpace");
    REQUIRE(args[2]["formId"] == kWhiterunWorld);
    REQUIRE(std::abs(args[3].get<double>() - kInsideTheGate.x) < 1.0);
    REQUIRE(std::abs(args[4].get<double>() - kInsideTheGate.y) < 1.0);
  }
  REQUIRE(moved);
  REQUIRE(p.worldState.CellOf(*resident) != gate);

  DoDisconnect(p, 0);
  DoDisconnect(p, 1);
  p.DestroyActor(kWordlessHost);
  p.DestroyActor(kWordlessGuest);
  p.DestroyActor(kResident);
  p.worldState.npcEnabled = false;
}

namespace {
// its own two players: the server tells a sighter's copy to move once a
// minute per sighter and actor (PartOne::OnActorSighting), so this case and
// the one above share no sighter
constexpr uint32_t kCityHost = 0xff000c33;
constexpr uint32_t kFarGuest = 0xff000c34;
// the resident's record where the host's engine runs him in the city, and
// the guest's own copy of him far out in Tamriel, where that game's schedule
// put him, in a cell its grid loads and nobody hosts
const NiPoint3 kInTheCity{ 24545.f, -7000.f, -3405.f };
const NiPoint3 kHostInTheCity{ 24400.f, -6900.f, -3405.f };
const NiPoint3 kOutInTamriel{ 28320.f, -10664.f, -4101.f };
}

TEST_CASE("A game sights its wordless copy of a resident in a cell nobody "
          "hosts: held while no engine runs the record, and told to move to "
          "the record, its hold dropped, once another game runs it in "
          "another worldspace",
          "[CellHost][espm]")
{
  auto& p = GetPartOne();
  p.worldState.npcEnabled = true;
  // an earlier case's held sightings expire first
  const auto nowMs = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
  p.SweepHeldSightings(nowMs + PartOne::kHeldSightingMs + 1);
  REQUIRE(p.HeldSightingsCount() == 0);

  DoConnect(p, 0);
  p.CreateActor(kCityHost, kHostInTheCity, 0, kWhiterunWorld);
  p.SetUserActor(0, kCityHost);
  DoConnect(p, 1);
  p.CreateActor(kFarGuest, kOutsideTheGate, 0, kTamrielWorld);
  p.SetUserActor(1, kFarGuest);

  const auto city = p.worldState.CellOf(kWhiterunWorld, kInTheCity);
  REQUIRE(city.has_value());
  REQUIRE_FALSE(p.GetCellHost(*city).hosted);
  const auto& form = p.worldState.LookupFormById(kResident);
  REQUIRE(form != nullptr);
  MpActor* resident = form->AsActor();
  REQUIRE(resident != nullptr);
  resident->SetCellOrWorld(
    FormDesc::FromFormId(kWhiterunWorld, p.worldState.espmFiles));
  resident->SetPos(kInTheCity);
  REQUIRE(p.worldState.CellOf(*resident) == city);
  REQUIRE(p.worldState.HostOf(*resident) == nullptr);

  const auto out = p.worldState.CellOf(kTamrielWorld, kOutInTamriel);
  REQUIRE(out.has_value());
  REQUIRE_FALSE(p.GetCellHost(*out).hosted);

  const auto sightOutInTamriel = [&] {
    p.Messages().clear();
    DoMessage(
      p, 1,
      nlohmann::json{
        { "t", MsgType::ActorSightings },
        { "sightings",
          nlohmann::json::array({ nlohmann::json{
            { "refrId", kResident },
            { "worldOrCell", kTamrielWorld },
            { "pos", { kOutInTamriel.x, kOutInTamriel.y, kOutInTamriel.z } },
            { "rot", { 0.f, 0.f, 90.f } } } }) } });
    p.Tick(); // snippets are deferred (SpSnippet.cpp)
  };
  const auto movesTo = [&](Networking::UserId user) {
    size_t n = 0;
    for (auto& m : p.Messages()) {
      if (!(m.j.is_object() && m.j.contains("t") &&
            m.j["t"] == static_cast<int>(MsgType::SpSnippet) &&
            m.j.contains("class") && m.j["class"] == "TESModPlatform" &&
            m.j["function"] == "moveRefrToPosition")) {
        continue;
      }
      REQUIRE(m.userId == user);
      const auto& args = m.j["arguments"];
      REQUIRE(args.size() == 9);
      REQUIRE(args[0]["formId"] == kResident);
      REQUIRE(args[2]["type"] == "WorldSpace");
      REQUIRE(args[2]["formId"] == kWhiterunWorld);
      REQUIRE(std::abs(args[3].get<double>() - kInTheCity.x) < 1.0);
      REQUIRE(std::abs(args[4].get<double>() - kInTheCity.y) < 1.0);
      ++n;
    }
    return n;
  };

  // no engine runs the record: the copy's place is held for a grant of its
  // cell, and the copy is not moved
  sightOutInTamriel();
  REQUIRE(movesTo(1) == 0);
  REQUIRE(p.HeldSightingsCount(*out) == 1);

  // the host's engine takes the city: the copy goes to the record, a
  // worldspace away, and its earlier hold goes too, so a grant of its cell
  // has nothing of it to replay over the record
  DoMessage(p, 0,
            nlohmann::json{ { "t", MsgType::CellLoaded },
                            { "cell", *city },
                            { "loaded", true } });
  REQUIRE(p.GetCellHost(*city).player == kCityHost);
  REQUIRE(p.worldState.HostOf(*resident) ==
          &p.worldState.GetFormAt<MpActor>(kCityHost));
  sightOutInTamriel();
  REQUIRE(movesTo(1) == 1);
  REQUIRE(p.HeldSightingsCount(*out) == 0);
  REQUIRE(p.worldState.CellOf(*resident) == city);
  REQUIRE(resident->GetPos().x == Catch::Approx(kInTheCity.x));

  DoDisconnect(p, 0);
  DoDisconnect(p, 1);
  p.DestroyActor(kCityHost);
  p.DestroyActor(kFarGuest);
  p.DestroyActor(kResident);
  p.worldState.npcEnabled = false;
}
