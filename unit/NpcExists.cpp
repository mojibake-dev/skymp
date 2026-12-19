#include "TestUtils.hpp"
#include "libespm/ACHR.h"
#include "libespm/CompressedFieldsCache.h"
#include "libespm/GroupUtils.h"
#include "libespm/REFR.h"
#include "wire_bridge_cxx/rules.h"
#include <catch2/catch_all.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

PartOne& GetPartOne();

static constexpr uint32_t cowId = 0x10ebaf;
// an actor from the game files travels under
// its own form id (upstream sent id + 0x100000000 for a client-side copy)
static constexpr uint64_t cowRefrId = 0x10ebaf;

TEST_CASE("Whiterun cow 0x10ebaf exists", "[NpcExists][espm]")
{
  auto& partOne = GetPartOne();
  partOne.worldState.npcEnabled = true;
  auto& cow = partOne.worldState.GetFormAt<MpActor>(cowId);
}

TEST_CASE("Whiterun cow 0x10ebaf is visible to players", "[NpcExists][espm]")
{
  uint32_t cell = ToUnderlying(Constants::kWhiterunCell);
  auto& partOne = GetPartOne();
  partOne.worldState.npcEnabled = true;
  auto& messages = partOne.Messages();

  auto& cow = partOne.worldState.GetFormAt<MpActor>(cowId);

  DoConnect(partOne, 0);
  partOne.CreateActor(0xff000000, cow.GetPos(), 0, cell);
  partOne.SetUserActor(0, 0xff000000);

  {
    auto it = std::find_if(
      messages.begin(), messages.end(),
      [&](PartOne::Message& msg) { return msg.j["refrId"] == cowRefrId; });

    REQUIRE(it != messages.end());
  }

  {
    auto it = std::find_if(messages.begin(), messages.end(),
                           [&](PartOne::Message& msg) {
                             // the flag sits under props, explicit for a
                             // game-file actor too: nobody hosts its cell
                             // here, so hosted by other (per
                             // ADR-045 point 2 as revised)
                             return msg.j["refrId"] == cowRefrId &&
                               msg.j["props"]["isHostedByOther"] == true;
                           });
    REQUIRE(it != messages.end());
  }

  partOne.DestroyActor(0xff000000);
  partOne.DestroyActor(cowId);
  DoDisconnect(partOne, 0);
}

TEST_CASE("Whiterun cow is disallowed to be loaded because of overriden npc "
          "settings, provided enabled npcs",
          "[NpcExists][espm]")
{
  PartOne& partOne = GetPartOne();
  partOne.worldState.npcEnabled = true;
  std::unordered_map<std::string, WorldState::NpcSettingsEntry> settings = {
    { "DragonBorn.esm", { true, true } }
  };
  partOne.worldState.SetNpcSettings(std::move(settings));

  REQUIRE_THROWS_WITH(partOne.worldState.GetFormAt<MpActor>(cowId),
                      Catch::Matchers::ContainsSubstring("Form with id"));
}

TEST_CASE(
  "Whiterun cow is not loaded because only npcs within interior are allowed",
  "[NpcExists][espm]")
{
  PartOne& partOne = GetPartOne();
  partOne.worldState.npcEnabled = true;
  bool spawnInInterior = true, spawnInExterior = false;
  std::unordered_map<std::string, WorldState::NpcSettingsEntry> settings = {
    { "Skyrim.esm", { spawnInInterior, spawnInExterior } }
  };
  partOne.worldState.SetNpcSettings(std::move(settings));

  REQUIRE_THROWS_WITH(partOne.worldState.GetFormAt<MpActor>(cowId),
                      Catch::Matchers::ContainsSubstring("Form with id"));
}

TEST_CASE("Whiterun cow is successfully loaded, because only exterior npc "
          "from Skyrim.esm are allowed",
          "[NpcExists][espm]")
{
  PartOne& partOne = GetPartOne();
  partOne.worldState.npcEnabled = true;
  bool spawnInInterior = false, spawnInExterior = true;
  std::unordered_map<std::string, WorldState::NpcSettingsEntry> settings = {
    { "Skyrim.esm", { spawnInInterior, spawnInExterior } }
  };
  partOne.worldState.SetNpcSettings(std::move(settings));

  REQUIRE_NOTHROW(partOne.worldState.GetFormAt<MpActor>(cowId));
}

TEST_CASE(
  "Whiterun cow is loaded because all npc are allowed by default setting",
  "[NpcExists][espm]")
{
  PartOne& partOne = GetPartOne();
  partOne.worldState.npcEnabled = true;
  partOne.worldState.defaultSetting.spawnInInterior = true;
  partOne.worldState.defaultSetting.spawnInExterior = true;
  partOne.worldState.defaultSetting.overriden = true;
  REQUIRE_NOTHROW(partOne.worldState.GetFormAt<MpActor>(cowId));
}

TEST_CASE("Riverwood's Alvor 0x13482, a unique Nord in an interior, loads "
          "under npcEnabled: the essential, unique, crime-faction and race "
          "bans are lifted",
          "[NpcExists][espm]")
{
  PartOne& partOne = GetPartOne();
  partOne.worldState.npcEnabled = true;
  REQUIRE_NOTHROW(partOne.worldState.GetFormAt<MpActor>(0x13482));
}

// Riverwood's Sigrid 0x13483: placed in
// RiverwoodAlvorsHouse (CELL 0x133c8, interior coordinates) and walked
// outside by her schedule, like every named resident. The server loads a
// game-file actor by its placement square, so a player landing at Riverwood
// loads no resident, and no word for
// one can reach a host (the probe
// read her record in 0x133c8). The host's roster
// (ActorSightings, CellHostTest) is the fix this case is the reason for.
TEST_CASE("Riverwood's Sigrid 0x13483 is placed in her house, not at "
          "Riverwood's squares, so a landing there loads no resident",
          "[NpcExists][espm]")
{
  constexpr uint32_t kSigrid = 0x13483;
  constexpr uint32_t kAlvorsHouse = 0x133c8;
  constexpr uint32_t kTamriel = 0x3c;
  auto& partOne = GetPartOne();
  partOne.worldState.npcEnabled = true;
  auto& br = partOne.worldState.GetEspm().GetBrowser();

  // her record's cell is the house, and the index files her nowhere around
  // Riverwood under Tamriel
  const auto rec = br.LookupById(kSigrid);
  REQUIRE(rec.rec);
  REQUIRE(rec.rec->GetType() == "ACHR");
  REQUIRE(espm::GetWorldOrCell(br, rec.rec) == kAlvorsHouse);
  int filedAt = 0;
  for (int16_t x = 3; x <= 6; ++x) {
    for (int16_t y = -13; y <= -10; ++y) {
      for (auto vec : br.GetRecordsAtPos(kTamriel, x, y)) {
        for (auto r : *vec) {
          if (r->GetId() == kSigrid) {
            ++filedAt;
          }
        }
      }
    }
  }
  REQUIRE(filedAt == 0);

  // the landing's chunk pass loads nothing of her
  DoConnect(partOne, 0);
  partOne.CreateActor(0xff000000, { 17225.f, -47204.f, -128.f }, 0, kTamriel);
  partOne.SetUserActor(0, 0xff000000);
  auto& player = partOne.worldState.GetFormAt<MpActor>(0xff000000);
  player.SetPos(player.GetPos());
  REQUIRE(partOne.worldState.LookupFormByIdNoLoad(kSigrid) == nullptr);

  partOne.DestroyActor(0xff000000);
  DoDisconnect(partOne, 0);
}

// Riverwood's E3 demo thief 0xe93d2 (base NPC_ 0xe93d3 E3demoThief) is placed
// at (14184.8, -51974.4, 631.1) under the enable parent 0x93638, a marker the
// files leave initially disabled (XESP flags 0: the child follows it), so no
// game started from the files ever shows him. Before, the
// server loaded him at the landing's chunk pass, both seats held a puppet
// with no 3D, and his hosted word flapped with the cell. A host's sighting,
// its engine having him attached and enabled, loads him regardless.
TEST_CASE("Riverwood's E3 demo thief 0xe93d2, enabled by a disabled marker, "
          "stays out of the landing's chunk pass; a host's sighting loads him",
          "[NpcExists][espm]")
{
  constexpr uint32_t kThief = 0xe93d2;
  constexpr uint32_t kMarker = 0x93638;
  constexpr uint32_t kTamriel = 0x3c;
  const NiPoint3 kThiefPos{ 14184.8f, -51974.4f, 631.1f };
  auto& partOne = GetPartOne();
  partOne.worldState.npcEnabled = true;
  auto& br = partOne.worldState.GetEspm().GetBrowser();
  auto& cache = partOne.worldState.GetEspmCache();

  // the record's enable parent and the marker's flag, as the files say
  const auto rec = br.LookupById(kThief);
  REQUIRE(rec.rec);
  REQUIRE(rec.rec->GetType() == "ACHR");
  const auto data =
    reinterpret_cast<const espm::REFR*>(rec.rec)->GetData(cache);
  REQUIRE(data.enableParentId == kMarker);
  REQUIRE((data.enableParentFlags & 1) == 0);
  const auto marker = br.LookupById(kMarker);
  REQUIRE(marker.rec);
  REQUIRE((marker.rec->GetFlags() & 0x800) != 0);

  // the landing's chunk pass holds his square and loads him no more
  DoConnect(partOne, 0);
  partOne.CreateActor(0xff000000, { 17225.f, -47204.f, -128.f }, 0, kTamriel);
  partOne.SetUserActor(0, 0xff000000);
  auto& player = partOne.worldState.GetFormAt<MpActor>(0xff000000);
  player.SetPos(player.GetPos());
  REQUIRE(partOne.worldState.LookupFormByIdNoLoad(kThief) == nullptr);

  // the host's sighting (its engine shows him, a quest's doing) loads him
  // where the engine has him
  const auto cell = partOne.worldState.CellOf(kTamriel, kThiefPos);
  REQUIRE(cell.has_value());
  partOne.OnCellLoaded(player, *cell, true);
  REQUIRE(partOne.GetCellHost(*cell).player == 0xff000000);
  partOne.OnActorSighting(player, kThief, kTamriel, kThiefPos,
                          NiPoint3{ 0.f, 0.f, 90.f });
  const auto& form = partOne.worldState.LookupFormByIdNoLoad(kThief);
  REQUIRE(form != nullptr);
  REQUIRE(form->AsActor() != nullptr);
  REQUIRE(partOne.worldState.CellOf(*form->AsActor()) == cell);

  partOne.DestroyActor(0xff000000);
}

TEST_CASE("A game-file actor whose ChangeForm the save holds is loaded onto "
          "the grid before any lookup names it, and a player in reach gets "
          "its CreateActor",
          "[NpcExists][espm]")
{
  // Riverwood's
  // residents placed indoors by the game files sat deferred from the restore
  // until the host's own activation looked one up; both seats ran them by
  // their own engines meanwhile. Hod 0x1348a, saved outdoors.
  auto& p = GetPartOne();
  p.worldState.npcEnabled = true;
  constexpr uint32_t kHod = 0x1348a;
  const NiPoint3 kAt{ 19277.f, -44313.f, 89.f };
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kHod) == nullptr);

  // the base the game files give the placement, as a save would carry it:
  // an actor's placement is an ACHR record, read with the REFR layout as
  // WorldState::AttachEspmRecord reads it (espm::Convert refuses the type)
  auto lookupRes = p.GetEspm().GetBrowser().LookupById(kHod);
  REQUIRE(lookupRes.rec);
  REQUIRE(lookupRes.rec->GetType() == espm::ACHR::kType);
  auto* refrRecord = reinterpret_cast<const espm::REFR*>(lookupRes.rec);
  espm::CompressedFieldsCache cache;
  const uint32_t baseId =
    lookupRes.ToGlobalId(refrRecord->GetData(cache).baseId);
  REQUIRE(baseId != 0);

  MpChangeForm saved;
  saved.recType = MpChangeForm::ACHR;
  saved.formDesc = FormDesc::FromFormId(kHod, p.worldState.espmFiles);
  saved.baseDesc = FormDesc::FromFormId(baseId, p.worldState.espmFiles);
  saved.worldOrCellDesc = FormDesc::Tamriel();
  saved.position = kAt;
  saved.angle = { 0.f, 0.f, 45.f };

  // deferred: the form is not loaded, so the save's record waits
  p.worldState.LoadChangeForm(saved, p.CreateFormCallbacks());
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kHod) == nullptr);

  // the eager load: on the grid at the saved position
  p.worldState.LoadDeferredActors();
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kHod) != nullptr);
  auto& hod = p.worldState.GetFormAt<MpActor>(kHod);
  REQUIRE(hod.GetPos().x == Catch::Approx(kAt.x));
  REQUIRE(hod.GetPos().y == Catch::Approx(kAt.y));

  // a player arriving in reach is told of it at once
  p.Messages().clear();
  DoConnect(p, 0);
  p.CreateActor(0xff000e01, kAt + NiPoint3{ 100.f, 0.f, 0.f }, 0, 0x3c);
  p.SetUserActor(0, 0xff000e01);
  auto& messages = p.Messages();
  auto it =
    std::find_if(messages.begin(), messages.end(), [&](PartOne::Message& msg) {
      return msg.userId == 0 && msg.j.is_object() &&
        msg.j.contains("refrId") &&
        msg.j["refrId"] == static_cast<uint64_t>(kHod);
    });
  REQUIRE(it != messages.end());

  p.DestroyActor(0xff000e01);
  DoDisconnect(p, 0);
  p.DestroyActor(kHod);
}

// "there is a bandit
// that has different items on each screen. not one we killed, one you find
// dead": Bleak Falls Temple's floor bodies, ACHR 0x3b9ea among them (a
// skeever that starts dead, header flag 0x200, in BleakFallsBarrow01
// 0x371de), load as the server's corpses: dead on the record, no respawn
// scheduled by a load or a death word, so every seat loots the one roll
TEST_CASE("A placement that starts dead loads as a dead record with no "
          "respawn",
          "[NpcExists][espm]")
{
  auto& partOne = GetPartOne();
  partOne.worldState.npcEnabled = true;
  constexpr uint32_t kFloorBody = 0x3b9ea;
  REQUIRE_NOTHROW(partOne.worldState.GetFormAt<MpActor>(kFloorBody));
  auto& body = partOne.worldState.GetFormAt<MpActor>(kFloorBody);
  REQUIRE(body.IsDead());
  REQUIRE(body.IsPlacedDead());
  REQUIRE_FALSE(body.IsRespawning());
  REQUIRE(body.GetChangeForm().actorValues.healthPercentage == 0.f);
  // a load's or a death word's respawn never stands it
  body.RespawnWithDelay();
  REQUIRE_FALSE(body.IsRespawning());
  REQUIRE(body.IsDead());
  partOne.DestroyActor(kFloorBody);
}

// the restart: the save holds the floor
// body's ChangeForm (dead, its loot as the seats left it), and the loader
// applies it over the attach. MarkPlacedDead runs inside the attach, before
// the saved form applies, so ApplyChangeForm's respawn of a dead record
// (RespawnWithDelay) yields: the record stays the placed corpse with no
// respawn due
TEST_CASE("A placement that starts dead whose ChangeForm the save holds "
          "loads dead with no respawn due (the restart)",
          "[NpcExists][espm]")
{
  auto& p = GetPartOne();
  p.worldState.npcEnabled = true;
  constexpr uint32_t kFloorBody = 0x3b9ea;
  constexpr uint32_t kBarrow = 0x371de;
  const NiPoint3 kAt{ 100.f, 200.f, 0.f };
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kFloorBody) == nullptr);

  // the base the game files give the placement, as a save would carry it
  // (the Hod case above)
  auto lookupRes = p.GetEspm().GetBrowser().LookupById(kFloorBody);
  REQUIRE(lookupRes.rec);
  REQUIRE(lookupRes.rec->GetType() == espm::ACHR::kType);
  auto* refrRecord = reinterpret_cast<const espm::REFR*>(lookupRes.rec);
  espm::CompressedFieldsCache cache;
  const uint32_t baseId =
    lookupRes.ToGlobalId(refrRecord->GetData(cache).baseId);
  REQUIRE(baseId != 0);

  MpChangeForm saved;
  saved.recType = MpChangeForm::ACHR;
  saved.formDesc = FormDesc::FromFormId(kFloorBody, p.worldState.espmFiles);
  saved.baseDesc = FormDesc::FromFormId(baseId, p.worldState.espmFiles);
  saved.worldOrCellDesc =
    FormDesc::FromFormId(kBarrow, p.worldState.espmFiles);
  saved.position = kAt;
  saved.angle = { 0.f, 0.f, 0.f };
  saved.isDead = true;
  saved.actorValues.healthPercentage = 0.f;
  saved.actorValues.magickaPercentage = 0.f;
  saved.actorValues.staminaPercentage = 0.f;

  // deferred, then the eager load applies the save over the attach
  p.worldState.LoadChangeForm(saved, p.CreateFormCallbacks());
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kFloorBody) == nullptr);
  p.worldState.LoadDeferredActors();
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kFloorBody) != nullptr);
  auto& body = p.worldState.GetFormAt<MpActor>(kFloorBody);
  REQUIRE(body.GetPos().x == Catch::Approx(kAt.x));
  REQUIRE(body.GetPos().y == Catch::Approx(kAt.y));
  REQUIRE(body.IsDead());
  REQUIRE(body.IsPlacedDead());
  REQUIRE_FALSE(body.IsRespawning());
  REQUIRE(body.GetChangeForm().actorValues.healthPercentage == 0.f);
  // a load's or a death word's respawn never stands it
  body.RespawnWithDelay();
  REQUIRE_FALSE(body.IsRespawning());
  REQUIRE(body.IsDead());
  p.DestroyActor(kFloorBody);
}

// the save holds the same floor body's ChangeForm alive (its health at the one
// point a host's dead samples are floored to on a living record): the mark the
// attach set holds through ApplyChangeForm, so the record loads as the
// server's corpse and its word agrees with every seat's engine, whose
// Resurrect refuses a reference that starts dead; the record's own inventory
// and position stand
TEST_CASE("A placement that starts dead whose ChangeForm the save holds "
          "alive loads dead with its saved loot",
          "[NpcExists][espm]")
{
  auto& p = GetPartOne();
  p.worldState.npcEnabled = true;
  constexpr uint32_t kFloorBody = 0x3b9ea;
  constexpr uint32_t kBarrow = 0x371de;
  constexpr uint32_t kGold = 0xf;
  const NiPoint3 kAt{ 300.f, 400.f, 0.f };
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kFloorBody) == nullptr);

  auto lookupRes = p.GetEspm().GetBrowser().LookupById(kFloorBody);
  REQUIRE(lookupRes.rec);
  REQUIRE(lookupRes.rec->GetType() == espm::ACHR::kType);
  auto* refrRecord = reinterpret_cast<const espm::REFR*>(lookupRes.rec);
  espm::CompressedFieldsCache cache;
  const uint32_t baseId =
    lookupRes.ToGlobalId(refrRecord->GetData(cache).baseId);
  REQUIRE(baseId != 0);

  MpChangeForm saved;
  saved.recType = MpChangeForm::ACHR;
  saved.formDesc = FormDesc::FromFormId(kFloorBody, p.worldState.espmFiles);
  saved.baseDesc = FormDesc::FromFormId(baseId, p.worldState.espmFiles);
  saved.worldOrCellDesc =
    FormDesc::FromFormId(kBarrow, p.worldState.espmFiles);
  saved.position = kAt;
  saved.angle = { 0.f, 0.f, 0.f };
  saved.isDead = false;
  saved.actorValues.healthPercentage = 0.02f;
  saved.actorValues.magickaPercentage = 1.f;
  saved.actorValues.staminaPercentage = 1.f;
  saved.baseContainerAdded = true;
  saved.inv.entries.push_back(Inventory::Entry(kGold, 7));

  p.worldState.LoadChangeForm(saved, p.CreateFormCallbacks());
  p.worldState.LoadDeferredActors();
  REQUIRE(p.worldState.LookupFormByIdNoLoad(kFloorBody) != nullptr);
  auto& body = p.worldState.GetFormAt<MpActor>(kFloorBody);
  REQUIRE(body.IsPlacedDead());
  REQUIRE(body.IsDead());
  REQUIRE_FALSE(body.IsRespawning());
  REQUIRE(body.GetChangeForm().actorValues.healthPercentage == 0.f);
  REQUIRE(body.GetChangeForm().actorValues.magickaPercentage == 0.f);
  REQUIRE(body.GetChangeForm().actorValues.staminaPercentage == 0.f);
  REQUIRE(body.GetInventory().GetItemCount(kGold) == 7);
  REQUIRE(body.GetPos().x == Catch::Approx(kAt.x));
  REQUIRE(body.GetPos().y == Catch::Approx(kAt.y));
  body.RespawnWithDelay();
  REQUIRE_FALSE(body.IsRespawning());
  REQUIRE(body.IsDead());
  p.DestroyActor(kFloorBody);
}
