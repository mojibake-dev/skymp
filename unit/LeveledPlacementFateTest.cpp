#include "ActorFateMessage.h"
#include "ActorValueRecord.h"
#include "LeveledListUtils.h"
#include "MpChangeForms.h"
#include "TestUtils.hpp"
#include "ZoneLevel.h"
#include "libespm/Loader.h"
#include "libespm/espm.h"
#include <algorithm>
#include <catch2/catch_all.hpp>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <set>
#include <simdjson.h>
#include <string>
#include <vector>

PartOne& GetPartOne();

// ADR-049: the server's roll is the one roll, for a placed leveled item as
// for a leveled actor. A placement whose REFR names a leveled item list
// (XLIB) is rolled once by the server, at the encounter zone's level for the
// level of the player whose arrival loads it, kept on its record, and sent
// in the ActorFate entry of the pass ahead of each engine's own roll: the
// placement, the item the roll chose, the loader's level, no worn and no
// inventory rows. Dustman's Cairn 0x1528c (Skyrim.esm): REFR 0x5b27d, base
// DummyHelmet 0x6a0af (ARMO), XLIB LItemArmorHelmetAny 0x16743; its zone
// 0x3ec11 has a minimum of 6. Each engine rolls it once per session at its
// first load (InitItemImpl from 19507, the roll wrapper 14752, GetCalcLevel
// 20205 answering 6, CalculateCurrentFormList 14751), so two games roll it
// apart: an IronHelmet 0x12e4d on one and a HideHelmet 0x13913 on the other.
// The door's landing in the cell is (320, -2816, 127).

namespace {
constexpr uint32_t kCairn = 0x1528c;
constexpr uint32_t kHelmet = 0x5b27d;
constexpr uint32_t kDummyHelmet = 0x6a0af;
constexpr uint32_t kHelmetList = 0x16743;
constexpr uint32_t kCairnZone = 0x3ec11;
constexpr uint32_t kIronHelmet = 0x12e4d;
constexpr uint32_t kHideHelmet = 0x13913;
const NiPoint3 kLanding{ 320.f, -2816.f, 127.f };

constexpr uint32_t kFirst = 0xff000f61;
constexpr uint32_t kSecond = 0xff000f62;

uint64_t NowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

// every fate entry for `refrId` sent to `user`, in order
std::vector<ActorFateMessage::Fate> FatesOf(PartOne& p,
                                            Networking::UserId user,
                                            uint32_t refrId)
{
  std::vector<ActorFateMessage::Fate> out;
  for (auto& m : p.Messages()) {
    if (m.userId != user) {
      continue;
    }
    if (auto fate = dynamic_cast<ActorFateMessage*>(m.message.get())) {
      for (const auto& f : fate->fates) {
        if (f.refrId == refrId) {
          out.push_back(f);
        }
      }
    }
  }
  return out;
}

// `user`'s player at `level` logs in at `pos` in the cairn
MpActor& Enters(PartOne& p, Networking::UserId user, uint32_t id,
                const NiPoint3& pos, uint16_t level)
{
  DoConnect(p, user);
  p.CreateActor(id, pos, 0, kCairn);
  auto& actor = p.worldState.GetFormAt<MpActor>(id);
  ActorValueRecord record;
  record.level = level;
  actor.SetActorValueRecord(record);
  p.SetUserActor(user, id);
  return actor;
}

// the games that entered leave, the first alone or both
void Leaves(PartOne& p, bool both)
{
  DoDisconnect(p, 0);
  p.DestroyActor(kFirst);
  if (both) {
    DoDisconnect(p, 1);
    p.DestroyActor(kSecond);
  }
}

// the helmet's placement, loaded from the game files
MpObjectReference& Helmet(PartOne& p)
{
  const auto& form = p.worldState.LookupFormById(kHelmet);
  REQUIRE(form);
  auto* helmet = form->AsObjectReference();
  REQUIRE(helmet);
  return *helmet;
}

// every base the list's roll gives at `level` over many rolls (the server's
// own pick, LeveledListUtils::EvaluateListRecurse)
std::set<uint32_t> RollsAt(PartOne& p, uint32_t level)
{
  auto& br = p.worldState.GetEspm().GetBrowser();
  const auto list = br.LookupById(kHelmetList);
  REQUIRE(list.rec);
  std::set<uint32_t> out;
  for (int i = 0; i < 2000; ++i) {
    for (const auto& [baseId, count] :
         LeveledListUtils::EvaluateListRecurse(br, list, 1, level)) {
      out.insert(baseId);
    }
  }
  return out;
}

std::vector<uint32_t> ReachOf(PartOne& p)
{
  auto& br = p.worldState.GetEspm().GetBrowser();
  return LeveledListUtils::Reach(br, br.LookupById(kHelmetList));
}
}

TEST_CASE("A placed leveled helmet is rolled once by the server at its "
          "zone's level, and each game that enters is sent that one roll",
          "[LeveledPlacementFate][espm]")
{
  auto& p = GetPartOne();

  // the premises: the placement, its zone at the engine's level, the two
  // helmets the games rolled within the server's roll at that level, and
  // the placement within the pass's ring of the landing's square
  auto& helmet = Helmet(p);
  REQUIRE_FALSE(helmet.AsActor());
  REQUIRE(helmet.GetBaseId() == kDummyHelmet);
  REQUIRE(helmet.GetCellOrWorld().ToFormId(p.worldState.espmFiles) == kCairn);
  const NiPoint3 at = helmet.GetPos();
  INFO("the helmet at (" << at.x << ", " << at.y << ", " << at.z << ")");
  REQUIRE(std::abs(static_cast<int>(at.x / 4096) -
                   static_cast<int>(kLanding.x / 4096)) <= PartOne::kFateRing);
  REQUIRE(std::abs(static_cast<int>(at.y / 4096) -
                   static_cast<int>(kLanding.y / 4096)) <= PartOne::kFateRing);
  const auto zone = p.worldState.EncounterZoneOf(kHelmet, kCairn, at);
  REQUIRE(zone.has_value());
  REQUIRE(zone->zoneId == kCairnZone);
  REQUIRE(zone->minLevel == 6);
  REQUIRE(ZoneRollLevel(1, *zone) == 6);
  const auto atSix = RollsAt(p, 6);
  REQUIRE(atSix.count(kIronHelmet) == 1);
  REQUIRE(atSix.count(kHideHelmet) == 1);
  const auto reach = ReachOf(p);

  // the first game enters at level 1: its pass sends the helmet's roll
  p.Messages().clear();
  Enters(p, 0, kFirst, kLanding, 1);
  p.TickCellHosts(NowMs());
  const auto toFirst = FatesOf(p, 0, kHelmet);
  REQUIRE(toFirst.size() == 1);
  const uint32_t pick = toFirst[0].baseId;
  REQUIRE(pick != 0);
  REQUIRE(pick != kDummyHelmet);
  REQUIRE(std::find(reach.begin(), reach.end(), pick) != reach.end());
  REQUIRE(toFirst[0].level == 1);
  REQUIRE(toFirst[0].worn.empty());
  REQUIRE(toFirst[0].inv.empty());

  // the same squares again: nothing new
  p.Messages().clear();
  p.TickCellHosts(NowMs() + 1'000);
  REQUIRE(FatesOf(p, 0, kHelmet).empty());

  // the second game enters at level 30: the same roll, never its own
  Enters(p, 1, kSecond, kLanding + NiPoint3{ 60.f, 0.f, 0.f }, 30);
  p.TickCellHosts(NowMs() + 2'000);
  const auto toSecond = FatesOf(p, 1, kHelmet);
  REQUIRE(toSecond.size() == 1);
  REQUIRE(toSecond[0].baseId == pick);
  REQUIRE(toSecond[0].level == 1);
  REQUIRE(FatesOf(p, 0, kHelmet).empty());

  Leaves(p, true);
}

TEST_CASE("A game that leaves the cairn's server and comes back is sent the "
          "placed leveled helmet's same roll",
          "[LeveledPlacementFate][espm]")
{
  auto& p = GetPartOne();
  p.Messages().clear();
  Enters(p, 0, kFirst, kLanding, 1);
  p.TickCellHosts(NowMs());
  const auto first = FatesOf(p, 0, kHelmet);
  REQUIRE(first.size() == 1);
  const uint32_t pick = first[0].baseId;

  // the reconnect forgets the squares its pass fated: the pass runs again
  DoDisconnect(p, 0);
  DoConnect(p, 0);
  p.SetUserActor(0, kFirst);
  p.Messages().clear();
  p.TickCellHosts(NowMs() + 1'000);
  const auto again = FatesOf(p, 0, kHelmet);
  REQUIRE(again.size() == 1);
  REQUIRE(again[0].baseId == pick);
  REQUIRE(again[0].level == 1);

  Leaves(p, false);
}

TEST_CASE("A placed leveled helmet's roll is kept on its record and sent "
          "after a restart before anything rolls it again",
          "[LeveledPlacementFate][espm]")
{
  nlohmann::json saved;
  {
    auto& p = GetPartOne();
    p.Messages().clear();
    Enters(p, 0, kFirst, kLanding, 1);
    p.TickCellHosts(NowMs());
    const auto sent = FatesOf(p, 0, kHelmet);
    saved = MpChangeForm::ToJson(Helmet(p).GetChangeForm());
    INFO(saved.dump());
    REQUIRE(saved.contains("leveledPick"));
    REQUIRE(sent.size() == 1);
    REQUIRE(
      saved["leveledPick"] ==
      FormDesc::FromFormId(sent[0].baseId, p.worldState.espmFiles).ToString());
    REQUIRE(saved["fateLevel"] == 1);
    Leaves(p, false);
  }

  // the record as the database keeps it, its roll a HideHelmet
  saved["leveledPick"] = "13913:Skyrim.esm";
  simdjson::dom::parser parser;
  const std::string dump = saved.dump();
  auto element = parser.parse(dump).value();
  const MpChangeForm record = MpChangeForm::JsonToChangeForm(element);

  // the restarted server: a fresh world reading the record; a game at
  // another level enters and is sent the recorded roll, nothing rolled
  auto& restarted = GetPartOne();
  restarted.worldState.LoadChangeForm(record, restarted.CreateFormCallbacks());
  restarted.Messages().clear();
  Enters(restarted, 0, kFirst, kLanding, 30);
  restarted.TickCellHosts(NowMs());
  const auto sent = FatesOf(restarted, 0, kHelmet);
  REQUIRE(sent.size() == 1);
  REQUIRE(sent[0].baseId == kHideHelmet);
  REQUIRE(sent[0].level == 1);
  const auto reloaded =
    MpChangeForm::ToJson(Helmet(restarted).GetChangeForm());
  REQUIRE(reloaded["leveledPick"] == "13913:Skyrim.esm");
  REQUIRE(reloaded["fateLevel"] == 1);
  Leaves(restarted, false);
}
