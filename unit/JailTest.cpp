#include "ActionListener.h"
#include "ConsoleCommandMessage.h"
#include "MpChangeForms.h"
#include "TestUtils.hpp"
#include "UpdateMovementMessage.h"
#include <algorithm>
#include <catch2/catch_all.hpp>
#include <chrono>
#include <functional>
#include <optional>
#include <simdjson.h>
#include <thread>

PartOne& GetPartOne();

// A player's bounty per hold and its jail term, the server's record; an
// arrest the arrested player's own game reports. Falkreath's records
// (Skyrim.esm): the crime faction CrimeFactionFalkreath 0x28170 names its
// jail marker 0x3ef17 (JAIL), a REFR in Tamriel 0x3c whose XTEL lands by door
// 0x3ef07, its stolen-goods chest 0xef436 (STOL), its prisoner-belongings
// chest 0xef437 (PLCN) and the jail outfit BeggarOutfit 0x28b60 (JOUT). The
// chest stands in FalkreathBarracksJail 0xef324, the cell the jail's
// teleport loads, and the outfit's items are ClothesBeggarRobes 0x13105 and
// ClothesBeggarBoots 0x13106.
namespace {
constexpr uint32_t kPrisoner = 0xff000f97;
constexpr uint32_t kFalkreath = 0x28170;
constexpr uint32_t kMarker = 0x3ef17;
constexpr uint32_t kTamriel = 0x3c;
constexpr uint32_t kJailCell = 0xef324;
constexpr uint32_t kStolenGoods = 0xef436;
constexpr uint32_t kBelongings = 0xef437;
constexpr uint32_t kRobes = 0x13105;
constexpr uint32_t kBoots = 0x13106;
// IronDagger, an item to strip
constexpr uint32_t kDagger = 0x1397e;
// PlayerFaction 0xdb1: a faction with no crime data, so no jail
constexpr uint32_t kPlayerFaction = 0xdb1;
// Falkreath's street, outside the barracks
const NiPoint3 kInFalkreath{ -28000.f, -48000.f, -2000.f };

MpActor& Arrive(PartOne& p)
{
  DoConnect(p, 0);
  p.CreateActor(kPrisoner, kInFalkreath, 0, kTamriel);
  p.SetUserActor(0, kPrisoner);
  p.Messages().clear();
  return p.worldState.GetFormAt<MpActor>(kPrisoner);
}

void Leave(PartOne& p)
{
  DoDisconnect(p, 0);
  p.DestroyActor(kPrisoner);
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

// the player's own stacks in its standing term's hold's belongings chest
Inventory OwnBelongings(const MpActor& actor)
{
  const auto record = actor.GetCrimeRecord();
  REQUIRE(record.jail);
  const Inventory* held = record.BelongingsIn(record.jail->faction);
  return held ? *held : Inventory();
}
}

TEST_CASE("The change form keeps a player's bounty and jail term, and older "
          "records read as none",
          "[Jail]")
{
  MpChangeForm changeForm;
  changeForm.recType = MpChangeForm::ACHR;
  CrimeRecord record;
  record.Set(FormDesc::FromString("28170:Skyrim.esm"), 1000, 40);
  record.Set(FormDesc::FromString("267ea:Skyrim.esm"), 0, 5);
  JailTerm term;
  term.faction = FormDesc::FromString("28170:Skyrim.esm");
  term.days = 7;
  term.releaseAt = 12.5;
  record.AddBelongings(term.faction, { Inventory::Entry(kDagger, 2) });
  record.jail = term;
  changeForm.crimeRecord = record;

  simdjson::dom::parser parser;
  const std::string dump = MpChangeForm::ToJson(changeForm).dump();
  auto element = parser.parse(dump).value();
  REQUIRE(MpChangeForm::JsonToChangeForm(element).crimeRecord ==
          changeForm.crimeRecord);

  // the migration: a record from before the key reads as none, and a record
  // with none writes no key
  nlohmann::json older = MpChangeForm::ToJson(MpChangeForm());
  REQUIRE(!older.contains("crimeRecord"));
  const std::string olderDump = older.dump();
  auto olderElement = parser.parse(olderDump).value();
  REQUIRE(!MpChangeForm::JsonToChangeForm(olderElement).crimeRecord);
}

TEST_CASE("A hold's bounty is set as the game holds it, and a paid one leaves "
          "the record",
          "[Jail]")
{
  CrimeRecord record;
  const auto falkreath = FormDesc::FromString("28170:Skyrim.esm");
  record.Set(falkreath, 1000, 0);
  REQUIRE(record.Find(falkreath)->violent == 1000);
  record.Set(falkreath, 1000, 25);
  REQUIRE(record.crimeGold.size() == 1);
  REQUIRE(record.Find(falkreath)->nonViolent == 25);
  record.Set(falkreath, 0, 0);
  REQUIRE(record.crimeGold.empty());
  REQUIRE(record.Empty());
  // a zero bounty for a hold with none is no entry
  record.Set(falkreath, 0, 0);
  REQUIRE(record.Empty());
}

TEST_CASE("A hold's jail is read from its crime faction's records",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  REQUIRE(jail->marker == kMarker);
  REQUIRE(jail->markerWorldOrCell == kTamriel);
  REQUIRE(jail->landingWorldOrCell == kJailCell);
  REQUIRE(jail->landingInterior);
  // the release's spot: the far side of the jail's door, door 0x3ef07's own
  // XTEL landing beside the marker in Tamriel at (-29493.3, -87831.3,
  // -2979.68), the point itself as the engine's release fills it (the
  // player's own move raises it), not the marker's own spot (-29478.1,
  // -87742.2, -2961.7)
  REQUIRE(jail->releaseWorldOrCell == kTamriel);
  REQUIRE(
    (jail->releasePos - NiPoint3{ -29493.3f, -87831.3f, -2979.68f }).Length() <
    1.f);
  REQUIRE((jail->releasePos - jail->markerPos).Length() > 50.f);
  REQUIRE(jail->evidenceChest == kStolenGoods);
  REQUIRE(jail->belongingsChest == kBelongings);
  REQUIRE(std::find(jail->outfit.begin(), jail->outfit.end(), kRobes) !=
          jail->outfit.end());
  REQUIRE(std::find(jail->outfit.begin(), jail->outfit.end(), kBoots) !=
          jail->outfit.end());

  // a faction with no crime data names no jail
  REQUIRE(!p.JailOf(kPlayerFaction).has_value());
  // nor does a form that is no faction
  REQUIRE(!p.JailOf(kDagger).has_value());
}

namespace {
void Arrest(PartOne& p, uint32_t faction, uint32_t days)
{
  DoMessage(p, 0,
            nlohmann::json{ { "t", MsgType::Arrest },
                            { "faction", faction },
                            { "days", days } });
}

// the arrest's report with the jail outfit its engine put on the player
// (SCHEMA_VERSION 86): each item's base and count
void Arrest(PartOne& p, uint32_t faction, uint32_t days,
            const std::vector<std::pair<uint32_t, int32_t>>& outfit)
{
  nlohmann::json items = nlohmann::json::array();
  for (const auto& [item, count] : outfit) {
    items.push_back(nlohmann::json{ { "item", item }, { "count", count } });
  }
  DoMessage(p, 0,
            nlohmann::json{ { "t", MsgType::Arrest },
                            { "faction", faction },
                            { "days", days },
                            { "outfit", items } });
}

void Put(PartOne& p, uint32_t baseId, uint32_t count, uint32_t target,
         std::optional<float> health = std::nullopt,
         std::optional<uint32_t> owner = std::nullopt)
{
  nlohmann::json j{ { "t", MsgType::PutItem },
                    { "baseId", baseId },
                    { "count", count },
                    { "target", target } };
  if (health) {
    j["health"] = *health;
  }
  if (owner) {
    j["ownerId"] = *owner;
  }
  DoMessage(p, 0, j);
}

void Take(PartOne& p, uint32_t baseId, uint32_t count, uint32_t target)
{
  DoMessage(p, 0,
            nlohmann::json{ { "t", MsgType::TakeItem },
                            { "baseId", baseId },
                            { "count", count },
                            { "target", target } });
}

// the prisoner's game's movement report from a place (ConsoleCommandTest's
// Report)
void Report(PartOne& p, MpActor& me, uint32_t worldOrCell, const NiPoint3& pos)
{
  static uint8_t unparsed[] = { Networking::MinPacketId, '{', '}' };
  RawMessageData raw;
  raw.userId = 0;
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

// the arrest's window closed early (its 60 s are real time), as after the
// prisoner's arrival in the jail
void CloseWindow(MpActor& prisoner)
{
  MpActor::ArrestWindow closed;
  closed.until = std::chrono::steady_clock::now() - std::chrono::seconds(1);
  prisoner.OpenArrestWindow(closed);
}
}

TEST_CASE("An arrest records the term on the shared clock, keeps it against "
          "a second report and permits no jump, and its strip moves only what "
          "the record holds into the chest its report names",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 10.f);
  auto& prisoner = Arrive(p);
  // the player's base may bring daggers of its own, so the counts are read
  // against the start
  prisoner.AddItem(kDagger, 3);
  const uint32_t held = prisoner.GetInventory().GetItemCount(kDagger);
  REQUIRE(held >= 3);

  // the sentence's bounds: the game's 1 to 7 days
  REQUIRE(p.OnArrest(prisoner, kFalkreath, 0) ==
          PartOne::ArrestCheck::BadSentence);
  REQUIRE(p.OnArrest(prisoner, kFalkreath, 8) ==
          PartOne::ArrestCheck::BadSentence);
  REQUIRE(p.OnArrest(prisoner, kPlayerFaction, 3) ==
          PartOne::ArrestCheck::NoJail);
  REQUIRE(!prisoner.GetCrimeRecord().jail);
  REQUIRE(!prisoner.GetArrestWindow());

  // a put into the stolen-goods chest from the street before any arrest is
  // out of reach, as any put
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  const uint32_t inChest = chest.GetInventory().GetItemCount(kDagger);
  Put(p, kDagger, 1, kStolenGoods);
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == held);

  // the arrest's report, through the message
  Arrest(p, kFalkreath, 7);
  const auto term = prisoner.GetCrimeRecord().jail;
  REQUIRE(term.has_value());
  REQUIRE(term->faction.ToFormId(p.worldState.espmFiles) == kFalkreath);
  REQUIRE(term->days == 7);
  REQUIRE(term->releaseAt == Catch::Approx(17.0));

  // a second report while the term runs keeps the term
  REQUIRE(p.OnArrest(prisoner, kFalkreath, 2) ==
          PartOne::ArrestCheck::AlreadyJailed);
  REQUIRE(prisoner.GetCrimeRecord().jail->days == 7);

  // the engine's move into the jail is the prisoner's own game's, recorded
  // as any: the arrest permits no jump of its own
  REQUIRE(p.CheckJump(kPrisoner, kJailCell, 0.f, 0.f) ==
          PartOne::JumpCheck::NoPermit);

  // the strip from the street, the engine's move into the belongings chest
  // as its container event named it: recorded as the prisoner's own, no reach
  // asked
  Put(p, kDagger, 2, kBelongings);
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == held - 2);
  REQUIRE(chest.GetInventory().GetItemCount(kDagger) == inChest + 2);
  REQUIRE(OwnBelongings(prisoner).GetItemCount(kDagger) == 2);
  // more than the record holds moves nothing
  Put(p, kDagger, 50, kBelongings);
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == held - 2);
  // a take from the chest in the window is no part of the strip: the chest
  // is not open to the prisoner, so nothing moves
  Take(p, kDagger, 1, kBelongings);
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == held - 2);

  Leave(p);
}

namespace {
// MsgType::JailTerm: a player's jail term as the server's record holds it,
// told to that player's own game
constexpr int kJailTermType = 88;

// the jail terms the server told the prisoner's game (user 0) since the
// messages were last cleared
std::vector<nlohmann::json> JailTermsTold(PartOne& p)
{
  std::vector<nlohmann::json> told;
  for (const auto& m : p.Messages()) {
    if (m.userId == 0 && m.j.is_object() && m.j.contains("t") &&
        m.j["t"] == kJailTermType) {
      told.push_back(m.j);
    }
  }
  return told;
}

// the prisoner's game's report from its jail's cell, the arrest's jump, then
// the arrest's window closed
void ServeInCell(PartOne& p, MpActor& prisoner,
                 const PartOne::JailOfFaction& jail)
{
  Report(p, prisoner, jail.landingWorldOrCell, jail.landingPos);
  CloseWindow(prisoner);
  REQUIRE(prisoner.GetCrimeRecord().jail);
}
}

TEST_CASE("An arrest's record tells the prisoner's own game its term, its "
          "end on the shared clock, and a login while it stands tells it "
          "again",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 20.f);
  auto& prisoner = Arrive(p);
  Arrest(p, kFalkreath, 3);
  REQUIRE(prisoner.GetCrimeRecord().jail);
  auto told = JailTermsTold(p);
  REQUIRE(told.size() == 1);
  REQUIRE(told[0]["faction"] == kFalkreath);
  REQUIRE(told[0]["releaseAt"].get<double>() == Catch::Approx(23.0));
  REQUIRE(told[0]["served"] == false);

  // a login a day in, its first report from the cell: told again, still
  // serving
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  clock.Set(21.f);
  prisoner.SetMapMarkersPending(true);
  p.Messages().clear();
  Report(p, prisoner, jail->landingWorldOrCell, jail->landingPos);
  told = JailTermsTold(p);
  REQUIRE(told.size() == 1);
  REQUIRE(told[0]["releaseAt"].get<double>() == Catch::Approx(23.0));
  REQUIRE(told[0]["served"] == false);
  REQUIRE(prisoner.GetCrimeRecord().jail);
  Leave(p);
}

TEST_CASE("A served term is its prisoner's own game's to release: told "
          "served once while the prisoner stays in its cell, the server "
          "moving nothing and giving nothing back",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 20.f);
  auto& prisoner = Arrive(p);
  prisoner.AddItem(kDagger, 1);
  const uint32_t held = prisoner.GetInventory().GetItemCount(kDagger);
  Arrest(p, kFalkreath, 1);
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  Put(p, kDagger, 1, kBelongings);
  const uint32_t inChest = chest.GetInventory().GetItemCount(kDagger);
  ServeInCell(p, prisoner, *jail);

  // half a day in: still serving, nothing told
  clock.Set(20.5f);
  p.Messages().clear();
  REQUIRE(!p.ReleaseIfServed(prisoner));
  REQUIRE(JailTermsTold(p).empty());

  // the day passed on the shared clock: its game is told the term is
  // served, and the record keeps it where its game has it, the term
  // standing and its belongings in the chest
  clock.Set(21.01f);
  REQUIRE(p.ReleaseIfServed(prisoner));
  const auto told = JailTermsTold(p);
  REQUIRE(told.size() == 1);
  REQUIRE(told[0]["faction"] == kFalkreath);
  REQUIRE(told[0]["releaseAt"].get<double>() == Catch::Approx(21.0));
  REQUIRE(told[0]["served"] == true);
  REQUIRE(prisoner.GetCrimeRecord().jail);
  REQUIRE(prisoner.GetCellOrWorld().ToFormId(p.worldState.espmFiles) ==
          jail->landingWorldOrCell);
  REQUIRE((prisoner.GetPos() - jail->landingPos).Length() < 1.f);
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == held - 1);
  REQUIRE(chest.GetInventory().GetItemCount(kDagger) == inChest);

  // told once: the tick's next pass tells nothing more
  p.Messages().clear();
  REQUIRE(!p.ReleaseIfServed(prisoner));
  REQUIRE(JailTermsTold(p).empty());
  Leave(p);
}

TEST_CASE("A served prisoner its own game moved out of the jail's cell is "
          "released on the record: its own belongings back, extras and all, "
          "the hold's bounty cleared, and it stays where its game put it",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 20.f);
  auto& prisoner = Arrive(p);
  prisoner.AddItem(kDagger, 2);
  Inventory::Entry tempered(kDagger, 1);
  tempered.health = 1.1f;
  prisoner.AddItems({ tempered });
  const uint32_t held = prisoner.GetInventory().GetItemCount(kDagger);
  REQUIRE(p.OnCrimeGold(prisoner, kFalkreath, 100, 0));
  Arrest(p, kFalkreath, 1);
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  const uint32_t inChestBefore = chest.GetInventory().GetItemCount(kDagger);
  Put(p, kDagger, 2, kBelongings);
  Put(p, kDagger, 1, kBelongings, 1.1f);
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == held - 3);
  ServeInCell(p, prisoner, *jail);
  clock.Set(21.01f);
  REQUIRE(p.ReleaseIfServed(prisoner));

  // its game's release: the engine's move to the far side of the jail's
  // door, its own move, a little off the door's own point as the engine's
  // settle leaves it. Out after the end is no escape
  const NiPoint3 outside = jail->releasePos + NiPoint3{ 40.f, 0.f, 0.f };
  Report(p, prisoner, jail->releaseWorldOrCell, outside);
  REQUIRE(prisoner.GetCrimeRecord().jail);

  // the release on the record: the term ends, its three daggers back, the
  // tempered one as it was, the hold's bounty cleared, the prisoner where
  // its own game moved it
  REQUIRE(p.ReleaseIfServed(prisoner));
  REQUIRE(!prisoner.GetCrimeRecord().jail);
  REQUIRE(!prisoner.GetCrimeRecord().Find(
    FormDesc::FromFormId(kFalkreath, p.worldState.espmFiles)));
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == held);
  bool temperedBack = false;
  for (const auto& e : prisoner.GetInventory().entries) {
    temperedBack |= e.EqualExceptCount(tempered);
  }
  REQUIRE(temperedBack);
  REQUIRE(chest.GetInventory().GetItemCount(kDagger) == inChestBefore);
  REQUIRE(prisoner.GetCellOrWorld().ToFormId(p.worldState.espmFiles) ==
          jail->releaseWorldOrCell);
  REQUIRE((prisoner.GetPos() - outside).Length() < 1.f);

  // nothing left to release
  REQUIRE(!p.ReleaseIfServed(prisoner));
  Leave(p);
}

// A prisoner whose sentence ended while it was away logs in where its record
// left it, in the jail's cell. Its own game runs the release once it is in
// the world, so the server tells it the term is served and moves nothing: a
// server placement at the login raced the login's own and lost.
TEST_CASE("A prisoner whose sentence ended while it was away is told so at "
          "its login and left where its login put it, its term standing "
          "until its own game releases it",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 20.f);
  auto& prisoner = Arrive(p);
  Arrest(p, kFalkreath, 1);
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  ServeInCell(p, prisoner, *jail);

  // away past the sentence's end; the next login marks its first movement
  // pass as SetUserActor does, and its game reports from the cell
  clock.Set(21.01f);
  prisoner.SetMapMarkersPending(true);
  p.Messages().clear();
  const NiPoint3 inCell = jail->landingPos + NiPoint3{ 10.f, 0.f, 0.f };
  Report(p, prisoner, jail->landingWorldOrCell, inCell);
  const auto told = JailTermsTold(p);
  REQUIRE(told.size() == 1);
  REQUIRE(told[0]["faction"] == kFalkreath);
  REQUIRE(told[0]["served"] == true);
  REQUIRE(prisoner.GetCrimeRecord().jail);
  REQUIRE(prisoner.GetCellOrWorld().ToFormId(p.worldState.espmFiles) ==
          jail->landingWorldOrCell);
  REQUIRE((prisoner.GetPos() - inCell).Length() < 1.f);

  // told at the login, so the tick's pass tells nothing more
  p.Messages().clear();
  REQUIRE(!p.ReleaseIfServed(prisoner));
  REQUIRE(JailTermsTold(p).empty());
  Leave(p);
}

// A served term is its prisoner's own game's to release, and that release
// clears the hold's bounty in its engine (the fine path, PayFine 40659). The
// login tells the term at once and each hold's bounty a tick later (an
// SpSnippet), so a game whose spawn had settled could release before the
// served hold's bounty landed, and the bounty would come back. The login
// tells every other hold's bounty and never the served hold's
TEST_CASE("A served prisoner's login tells its other holds' bounties and "
          "never the served hold's, which its own game's release clears",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 20.f);
  auto& prisoner = Arrive(p);
  Arrest(p, kFalkreath, 1);
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  ServeInCell(p, prisoner, *jail);
  const auto& files = p.worldState.espmFiles;
  prisoner.SetCrimeGold(FormDesc::FromFormId(kFalkreath, files), 1000, 25);
  prisoner.SetCrimeGold(FormDesc::FromFormId(kPlayerFaction, files), 0, 40);

  // away past the end; the login's first report from the cell
  clock.Set(21.01f);
  prisoner.SetMapMarkersPending(true);
  p.Messages().clear();
  Report(p, prisoner, jail->landingWorldOrCell, jail->landingPos);
  const auto told = JailTermsTold(p);
  REQUIRE(told.size() == 1);
  REQUIRE(told[0]["served"] == true);
  p.Tick(); // snippets are deferred
  std::vector<uint32_t> boundTo;
  for (const auto& m : p.Messages()) {
    if (m.userId == 0 && m.j.is_object() && m.j.contains("t") &&
        m.j["t"] == MsgType::SpSnippet &&
        (m.j["function"] == "SetCrimeGold" ||
         m.j["function"] == "SetCrimeGoldViolent")) {
      boundTo.push_back(m.j["selfId"].get<uint32_t>());
    }
  }
  REQUIRE(std::count(boundTo.begin(), boundTo.end(), kPlayerFaction) == 2);
  REQUIRE(std::count(boundTo.begin(), boundTo.end(), kFalkreath) == 0);
  // the record keeps the served hold's bounty until the release clears it
  REQUIRE(prisoner.GetCrimeRecord().Find(
            FormDesc::FromFormId(kFalkreath, files)) != nullptr);
  Leave(p);
}

namespace {
constexpr uint32_t kWhiterun = 0x267ea;
// JailEscape: the prisoner's own game's report that its engine ran the escape
// (PlayerCharacter::SetEscaping with a_escaped, fn 40660), by its faction
void Escape(PartOne& p, uint32_t faction)
{
  DoMessage(
    p, 0,
    nlohmann::json{ { "t", MsgType::JailEscape }, { "faction", faction } });
}

// a movement report into the hold's jail's cell, which also ends the login's
// pending pass, so the jails' tick reads the player
void ReportInJail(PartOne& p, MpActor& prisoner, uint32_t faction)
{
  const auto jail = p.JailOf(faction);
  REQUIRE(jail.has_value());
  Report(p, prisoner, jail->landingWorldOrCell, jail->landingPos);
}
}

TEST_CASE("A prisoner's own game's escape report ends its standing term in "
          "that hold, its belongings left in the jail's chest; a report "
          "naming another hold, or with no term, changes nothing",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 30.f);
  auto& prisoner = Arrive(p);
  prisoner.AddItem(kDagger, 1);
  Arrest(p, kFalkreath, 3);
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  Put(p, kDagger, 1, kBelongings);
  const uint32_t inChest = chest.GetInventory().GetItemCount(kDagger);
  const uint32_t held = prisoner.GetInventory().GetItemCount(kDagger);
  CloseWindow(prisoner);
  ReportInJail(p, prisoner, kFalkreath);
  REQUIRE(prisoner.GetCrimeRecord().jail);

  // another hold's escape is no escape from this term
  Escape(p, kWhiterun);
  REQUIRE(prisoner.GetCrimeRecord().jail);

  // its own hold's: the term ends, the belongings stay where the strip put
  // them, the prisoner's inventory as it was
  Escape(p, kFalkreath);
  REQUIRE(!prisoner.GetCrimeRecord().jail);
  REQUIRE(chest.GetInventory().GetItemCount(kDagger) == inChest);
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == held);

  // with no term, a report changes nothing, and the shared clock's end later
  // releases nothing
  Escape(p, kFalkreath);
  REQUIRE(!prisoner.GetCrimeRecord().jail);
  clock.Set(40.f);
  REQUIRE(!p.ReleaseIfServed(prisoner));
  REQUIRE(chest.GetInventory().GetItemCount(kDagger) == inChest);
  Leave(p);
}

TEST_CASE("An escape ends the term, not the prisoner's ownership of what "
          "its strip put in the hold's belongings chest: its own take after "
          "the escape comes off its own, and a later served term in that hold "
          "gives back the rest at its release, though its own strip put "
          "nothing",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 30.f);
  auto& prisoner = Arrive(p);
  prisoner.AddItem(kDagger, 3);
  const uint32_t held = prisoner.GetInventory().GetItemCount(kDagger);
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  const uint32_t inChestBefore = chest.GetInventory().GetItemCount(kDagger);

  // the first arrest strips three daggers into the chest; the prisoner
  // escapes, its term ended
  Arrest(p, kFalkreath, 3);
  Put(p, kDagger, 3, kBelongings);
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == held - 3);
  CloseWindow(prisoner);
  ReportInJail(p, prisoner, kFalkreath);
  Escape(p, kFalkreath);
  REQUIRE(!prisoner.GetCrimeRecord().jail);

  // free, it opens the chest and takes one of its daggers back
  const auto oldLock = chest.GetLock();
  chest.SetLock(MpChangeFormREFR::Lock{});
  Report(p, prisoner, jail->landingWorldOrCell,
         chest.GetPos() + NiPoint3{ 50.f, 0.f, 0.f });
  chest.Activate(prisoner);
  REQUIRE(chest.IsContainerOccupant(&prisoner));
  Take(p, kDagger, 1, kBelongings);
  chest.Activate(prisoner);
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == held - 2);

  // arrested again by the same hold with nothing on it to strip, served and
  // moved out by its own game: the two daggers still its own come back
  clock.Set(31.f);
  Arrest(p, kFalkreath, 1);
  ServeInCell(p, prisoner, *jail);
  clock.Set(32.01f);
  REQUIRE(p.ReleaseIfServed(prisoner));
  Report(p, prisoner, jail->releaseWorldOrCell,
         jail->releasePos + NiPoint3{ 40.f, 0.f, 0.f });
  REQUIRE(p.ReleaseIfServed(prisoner));
  REQUIRE(!prisoner.GetCrimeRecord().jail);
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == held);
  REQUIRE(chest.GetInventory().GetItemCount(kDagger) == inChestBefore);

  if (oldLock) {
    chest.SetLock(*oldLock);
  }
  Leave(p);
}

TEST_CASE("A crime record keeps a player's stacks in a hold's belongings "
          "chest apart from its term, with no term standing too, and a "
          "record stored with them on the term loads them as the player's in "
          "that hold",
          "[Jail]")
{
  simdjson::dom::parser parser;
  const auto reload = [&](const nlohmann::json& in) {
    const std::string dump = in.dump();
    auto element = parser.parse(dump).value();
    return MpChangeForm::ToJson(MpChangeForm::JsonToChangeForm(element));
  };
  nlohmann::json older = MpChangeForm::ToJson(MpChangeForm());
  older["crimeRecord"] = {
    { "crimeGold", nlohmann::json::array() },
    { "jail",
      { { "faction", "28170:Skyrim.esm" },
        { "days", 3 },
        { "releaseAt", 33.0 },
        { "belongings",
          Inventory().AddItems({ Inventory::Entry(kDagger, 2) }).ToJson() } } }
  };
  const nlohmann::json loaded = reload(older);
  REQUIRE(loaded.contains("crimeRecord"));
  const auto& crime = loaded["crimeRecord"];
  REQUIRE(crime["jail"]["faction"] == "28170:Skyrim.esm");
  REQUIRE(!crime["jail"].contains("belongings"));
  REQUIRE(crime["belongings"].size() == 1);
  REQUIRE(crime["belongings"][0]["faction"] == "28170:Skyrim.esm");
  REQUIRE(crime["belongings"][0]["entries"] ==
          Inventory().AddItems({ Inventory::Entry(kDagger, 2) }).ToJson());

  // the term ended (an escape), the stacks still the player's
  nlohmann::json escaped = loaded;
  escaped["crimeRecord"].erase("jail");
  const nlohmann::json kept = reload(escaped);
  REQUIRE(kept.contains("crimeRecord"));
  REQUIRE(!kept["crimeRecord"].contains("jail"));
  REQUIRE(kept["crimeRecord"]["belongings"] == crime["belongings"]);
}

TEST_CASE("A prisoner out of its jail's cell before its end with no escape "
          "reported has escaped at the jails' tick: its term ends and its "
          "game is told its term cleared",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 30.f);
  auto& prisoner = Arrive(p);
  Arrest(p, kFalkreath, 3);
  CloseWindow(prisoner);

  // in the jail's cell, read by the jails' tick
  ReportInJail(p, prisoner, kFalkreath);
  std::this_thread::sleep_for(std::chrono::milliseconds(1100));
  p.Tick(); // the jails' tick runs inside the server's
  REQUIRE(prisoner.GetCrimeRecord().jail);

  // out in Falkreath before its end, with no escape from its game: leaving
  // the cell is the escape (the tick runs once a second)
  Report(p, prisoner, kTamriel, kInFalkreath);
  std::this_thread::sleep_for(std::chrono::milliseconds(1100));
  p.Messages().clear();
  p.Tick(); // the jails' tick runs inside the server's
  REQUIRE_FALSE(prisoner.GetCrimeRecord().jail);
  const auto told = JailTermsTold(p);
  REQUIRE(told.size() == 1);
  REQUIRE(told[0]["faction"] == kFalkreath);
  REQUIRE(told[0]["cleared"] == true);
  Leave(p);
}

TEST_CASE("An arrest reported while a term stands keeps that term for the "
          "same hold, and another hold's arrest replaces it with that hold's",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 10.f);
  auto& prisoner = Arrive(p);
  Arrest(p, kFalkreath, 3);
  CloseWindow(prisoner);
  REQUIRE(prisoner.GetCrimeRecord().jail->releaseAt == Catch::Approx(13.0));

  // the same hold again (a guard's arrest inside the jail, a relaunched
  // game's re-arrest): the term already running
  clock.Set(11.f);
  Arrest(p, kFalkreath, 5);
  REQUIRE(prisoner.GetCrimeRecord().jail->faction.ToFormId(
            p.worldState.espmFiles) == kFalkreath);
  REQUIRE(prisoner.GetCrimeRecord().jail->days == 3);
  REQUIRE(prisoner.GetCrimeRecord().jail->releaseAt == Catch::Approx(13.0));

  // another hold's: its engine's prison faction is that hold's now, and so is
  // the record's term
  Arrest(p, kWhiterun, 2);
  const auto term = prisoner.GetCrimeRecord().jail;
  REQUIRE(term.has_value());
  REQUIRE(term->faction.ToFormId(p.worldState.espmFiles) == kWhiterun);
  REQUIRE(term->days == 2);
  REQUIRE(term->releaseAt == Catch::Approx(13.0));
  Leave(p);
}

namespace {
// a skill's progress entry by the engine's skill index (0 OneHanded to 17
// Enchanting), at level 20
ActorValueRecord::Skill Progress(uint8_t index, float xp)
{
  return ActorValueRecord::Skill{ index, 20.f, xp, 500.f };
}

float XpOf(const MpActor& actor, uint8_t index)
{
  const auto record = actor.GetActorValueRecord();
  REQUIRE(record.has_value());
  for (const auto& s : record->skills) {
    if (s.skill == index) {
      return s.xp;
    }
  }
  return -1.f;
}

float LevelOf(const MpActor& actor, uint8_t index)
{
  const auto record = actor.GetActorValueRecord();
  REQUIRE(record.has_value());
  for (const auto& s : record->skills) {
    if (s.skill == index) {
      return s.level;
    }
  }
  return -1.f;
}

constexpr uint8_t kOneHandedIndex = 0, kArcheryIndex = 2, kBlockIndex = 3,
                  kSneakIndex = 9;

void SetProgress(MpActor& prisoner)
{
  ActorValueRecord record;
  record.skills = { Progress(kOneHandedIndex, 5.f),
                    Progress(kArcheryIndex, 2.f), Progress(kBlockIndex, 0.f),
                    Progress(kSneakIndex, 9.f) };
  REQUIRE(prisoner.SetActorValueRecord(record));
}
}

TEST_CASE("A served term's end costs the prisoner the skill progress its "
          "engine's serve would: the hold's bounty times "
          "fCrimeGoldSkillPenaltyMult passes, each zeroing the least "
          "progress above 0, no level dropping, once; an escape costs none",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  p.SetLevelingEnabled(true);
  PinnedClock clock(p, 20.f);
  auto& prisoner = Arrive(p);
  SetProgress(prisoner);
  const auto falkreath =
    FormDesc::FromFormId(kFalkreath, p.worldState.espmFiles);
  prisoner.SetCrimeGold(falkreath, 0, 25);
  Arrest(p, kFalkreath, 1);
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  ServeInCell(p, prisoner, *jail);

  // the day passed: a bounty of 25 is two passes, the 2 and then the 5;
  // the 9 and the skill with none stay, and no level moves
  clock.Set(21.01f);
  REQUIRE(p.ReleaseIfServed(prisoner));
  REQUIRE(XpOf(prisoner, kArcheryIndex) == 0.f);
  REQUIRE(XpOf(prisoner, kOneHandedIndex) == 0.f);
  REQUIRE(XpOf(prisoner, kSneakIndex) == Catch::Approx(9.f));
  REQUIRE(XpOf(prisoner, kBlockIndex) == 0.f);
  REQUIRE(LevelOf(prisoner, kOneHandedIndex) == 20.f);
  REQUIRE(LevelOf(prisoner, kSneakIndex) == 20.f);
  // the bounty the passes spent is the hold's no more, as the engine's
  // release clears it after its serve
  REQUIRE(!prisoner.GetCrimeRecord().Find(falkreath));

  // a login before the release is told served again and costs nothing more
  p.TellJailTermAtLogin(prisoner);
  REQUIRE(XpOf(prisoner, kSneakIndex) == Catch::Approx(9.f));

  // an escape: its own game's report ends the next term before its end, and
  // no progress goes
  REQUIRE(p.OnJailEscape(prisoner, kFalkreath));
  SetProgress(prisoner);
  prisoner.SetCrimeGold(falkreath, 0, 25);
  Arrest(p, kFalkreath, 1);
  ServeInCell(p, prisoner, *jail);
  REQUIRE(p.OnJailEscape(prisoner, kFalkreath));
  clock.Set(23.f);
  REQUIRE(!p.ReleaseIfServed(prisoner));
  REQUIRE(XpOf(prisoner, kArcheryIndex) == Catch::Approx(2.f));
  REQUIRE(XpOf(prisoner, kOneHandedIndex) == Catch::Approx(5.f));
  p.SetLevelingEnabled(false);
  Leave(p);
}

TEST_CASE("A jail term stored with the old arrived mark loads, and is written "
          "without it",
          "[Jail]")
{
  MpChangeForm changeForm;
  changeForm.recType = MpChangeForm::ACHR;
  CrimeRecord record;
  JailTerm term;
  term.faction = FormDesc::FromString("28170:Skyrim.esm");
  term.days = 2;
  term.releaseAt = 4.5;
  record.AddBelongings(term.faction, { Inventory::Entry(kDagger, 1) });
  record.jail = term;
  changeForm.crimeRecord = record;

  // a record written before the escape became its game's own word carries
  // the cell test's mark
  nlohmann::json stored = MpChangeForm::ToJson(changeForm);
  stored["crimeRecord"]["jail"]["arrived"] = true;
  const std::string dump = stored.dump();
  simdjson::dom::parser parser;
  auto element = parser.parse(dump).value();
  const MpChangeForm loaded = MpChangeForm::JsonToChangeForm(element);
  REQUIRE(loaded.crimeRecord.has_value());
  REQUIRE(loaded.crimeRecord->jail.has_value());
  REQUIRE(loaded.crimeRecord->jail->days == 2);
  REQUIRE(loaded.crimeRecord->jail->releaseAt == Catch::Approx(4.5));
  const Inventory* held = loaded.crimeRecord->BelongingsIn(term.faction);
  REQUIRE(held);
  REQUIRE(held->GetItemCount(kDagger) == 1);

  const nlohmann::json written = MpChangeForm::ToJson(loaded);
  REQUIRE(written["crimeRecord"]["jail"].contains("faction"));
  REQUIRE(!written["crimeRecord"]["jail"].contains("arrived"));
}

// A stack's owner is the engine's stolen mark, recorded from the player's own
// game. Its owner here is Falkreath's crime faction 0x28170 (an owner is an
// NPC or a faction)
TEST_CASE("A stack's owner keeps it a stack apart and survives the record's "
          "JSON, and an older record reads none",
          "[Jail]")
{
  Inventory inv;
  Inventory::Entry stolen(kDagger, 1);
  stolen.ownerId = kFalkreath;
  inv.AddItems({ Inventory::Entry(kDagger, 2), stolen });
  REQUIRE(inv.entries.size() == 2);

  simdjson::dom::parser parser;
  const std::string dump = inv.ToJson().dump();
  REQUIRE(Inventory::FromJson(parser.parse(dump).value()) == inv);
  // a stack with none writes no key
  Inventory plain;
  plain.AddItems({ Inventory::Entry(kDagger, 1) });
  REQUIRE(!plain.ToJson()["entries"][0].contains("ownerId"));

  // the migration: a record from before the key reads as none
  const nlohmann::json olderEntry{ { "baseId", kDagger }, { "count", 1 } };
  const nlohmann::json older{ { "entries",
                                nlohmann::json::array({ olderEntry }) } };
  const auto olderInv = Inventory::FromJson(older);
  REQUIRE(olderInv.entries.size() == 1);
  REQUIRE(!olderInv.entries[0].ownerId);
}

TEST_CASE("A reported stolen stack moves the record's unmarked copy when the "
          "record never heard its owner",
          "[Jail]")
{
  Inventory inv;
  inv.AddItems({ Inventory::Entry(kDagger, 2) });
  Inventory::Entry stolen(kDagger, 1);
  stolen.ownerId = kFalkreath;

  // a pickup's or a shop chest's take: the record holds it unmarked
  const auto unmarked = inv.RecordedCopyOf(stolen);
  REQUIRE(!unmarked.ownerId);
  REQUIRE(unmarked.count == 1);
  REQUIRE(unmarked.EqualExceptCount(Inventory::Entry(kDagger, 1)));

  // the record holds it marked: the marked stack
  inv.AddItems({ stolen });
  REQUIRE(inv.RecordedCopyOf(stolen).ownerId == kFalkreath);

  // a plain report is itself
  REQUIRE(inv.RecordedCopyOf(Inventory::Entry(kDagger, 1)) ==
          Inventory::Entry(kDagger, 1));

  // more than either holds: the report, whose removal throws
  Inventory::Entry many = stolen;
  many.count = 5;
  REQUIRE(inv.RecordedCopyOf(many) == many);
}

TEST_CASE("A stolen stack the strip puts into the evidence chest stays there "
          "at the release, and the belongings come back",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 40.f);
  auto& prisoner = Arrive(p);
  const uint32_t held = prisoner.GetInventory().GetItemCount(kDagger);
  prisoner.AddItem(kDagger, 1);
  Inventory::Entry stolen(kDagger, 1);
  stolen.ownerId = kFalkreath;
  prisoner.AddItems({ stolen });
  auto& evidence = p.worldState.GetFormAt<MpObjectReference>(kStolenGoods);
  auto& belongings = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  const uint32_t inEvidence = evidence.GetInventory().GetItemCount(kDagger);
  const uint32_t inBelongings =
    belongings.GetInventory().GetItemCount(kDagger);

  Arrest(p, kFalkreath, 1);
  REQUIRE(prisoner.GetCrimeRecord().jail);
  // each move as its container event named its chest: the engine's walk
  // (16120) took the owned dagger into the evidence chest, its move (16121)
  // the plain one into the belongings chest
  Put(p, kDagger, 1, kStolenGoods, std::nullopt, kFalkreath);
  Put(p, kDagger, 1, kBelongings);
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == held);
  REQUIRE(evidence.GetInventory().GetItemCount(kDagger) == inEvidence + 1);
  REQUIRE(belongings.GetInventory().GetItemCount(kDagger) == inBelongings + 1);
  REQUIRE(OwnBelongings(prisoner).GetItemCount(kDagger) == 1);
  bool marked = false;
  for (const auto& e : evidence.GetInventory().entries) {
    marked |= e.EqualExceptCount(stolen);
  }
  REQUIRE(marked);

  // served: the plain dagger back, the stolen one kept in the evidence chest
  clock.Set(41.01f);
  REQUIRE(p.ReleaseIfServed(prisoner));
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == held + 1);
  for (const auto& e : prisoner.GetInventory().entries) {
    REQUIRE(!e.ownerId);
  }
  REQUIRE(evidence.GetInventory().GetItemCount(kDagger) == inEvidence + 1);
  Leave(p);
}

TEST_CASE("An arrest's strip lands each reported put in the chest its report "
          "names, an owned stack in the belongings chest included, and the "
          "belongings chest's puts alone are the prisoner's belongings",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 40.f);
  auto& prisoner = Arrive(p);
  const uint32_t held = prisoner.GetInventory().GetItemCount(kDagger);
  prisoner.AddItem(kDagger, 1);
  Inventory::Entry stolen(kDagger, 1);
  stolen.ownerId = kFalkreath;
  prisoner.AddItems({ stolen, stolen });
  auto& evidence = p.worldState.GetFormAt<MpObjectReference>(kStolenGoods);
  auto& belongings = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  const uint32_t inEvidence = evidence.GetInventory().GetItemCount(kDagger);
  const uint32_t inBelongings =
    belongings.GetInventory().GetItemCount(kDagger);

  Arrest(p, kFalkreath, 1);
  REQUIRE(prisoner.GetCrimeRecord().jail);
  // each move as its own container event reported it: the engine's walk
  // (16120) put one owned dagger into the stolen goods chest, and left one
  // for its move into the belongings chest (16121) with the plain one
  Put(p, kDagger, 1, kStolenGoods, std::nullopt, kFalkreath);
  Put(p, kDagger, 1, kBelongings, std::nullopt, kFalkreath);
  Put(p, kDagger, 1, kBelongings);
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == held);
  REQUIRE(evidence.GetInventory().GetItemCount(kDagger) == inEvidence + 1);
  REQUIRE(belongings.GetInventory().GetItemCount(kDagger) == inBelongings + 2);
  // the belongings chest's two are the prisoner's own, the owned one among
  // them; the stolen goods chest's is not
  REQUIRE(OwnBelongings(prisoner).GetItemCount(kDagger) == 2);
  Leave(p);
}

TEST_CASE(
  "An arrest's report adds the jail outfit its faction's JOUT names "
  "to the prisoner, one of each, and refuses an item the JOUT does not "
  "name or a count past one",
  "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 40.f);
  auto& prisoner = Arrive(p);
  const uint32_t daggers = prisoner.GetInventory().GetItemCount(kDagger);
  REQUIRE(prisoner.GetInventory().GetItemCount(kRobes) == 0);
  REQUIRE(prisoner.GetInventory().GetItemCount(kBoots) == 0);

  // Falkreath's JOUT, BeggarOutfit 0x28b60, names the robes and the boots;
  // a dagger is no part of it, and the engine adds one of each item
  Arrest(p, kFalkreath, 1, { { kRobes, 2 }, { kBoots, 1 }, { kDagger, 1 } });
  REQUIRE(prisoner.GetCrimeRecord().jail);
  REQUIRE(prisoner.GetInventory().GetItemCount(kRobes) == 0);
  REQUIRE(prisoner.GetInventory().GetItemCount(kBoots) == 1);
  REQUIRE(prisoner.GetInventory().GetItemCount(kDagger) == daggers);
  Leave(p);

  auto& again = Arrive(p);
  Arrest(p, kFalkreath, 1, { { kRobes, 1 }, { kBoots, 1 } });
  REQUIRE(again.GetInventory().GetItemCount(kRobes) == 1);
  REQUIRE(again.GetInventory().GetItemCount(kBoots) == 1);
  // a second report while the term runs adds nothing
  Arrest(p, kFalkreath, 1, { { kRobes, 1 }, { kBoots, 1 } });
  REQUIRE(again.GetInventory().GetItemCount(kRobes) == 1);
  REQUIRE(again.GetInventory().GetItemCount(kBoots) == 1);
  Leave(p);
}

TEST_CASE(
  "A prisoner arrested again in the jail outfit an earlier term gave keeps "
  "the outfit its engine puts on again: the strip's put of the old one into "
  "the belongings chest leaves the record one of each the JOUT gives",
  "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 40.f);
  auto& prisoner = Arrive(p);
  // the outfit an earlier term put on, worn out of that jail
  prisoner.AddItem(kRobes, 1);
  prisoner.AddItem(kBoots, 1);
  auto& belongings = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  const uint32_t robesIn = belongings.GetInventory().GetItemCount(kRobes);
  const uint32_t bootsIn = belongings.GetInventory().GetItemCount(kBoots);

  // the game's report counts no outfit: the strip took the old pieces and
  // the engine's outfit put the same bases back, so its gains net to none
  Arrest(p, kFalkreath, 1);
  REQUIRE(prisoner.GetCrimeRecord().jail);
  Put(p, kRobes, 1, kBelongings);
  Put(p, kBoots, 1, kBelongings);
  REQUIRE(belongings.GetInventory().GetItemCount(kRobes) == robesIn + 1);
  REQUIRE(belongings.GetInventory().GetItemCount(kBoots) == bootsIn + 1);
  REQUIRE(OwnBelongings(prisoner).GetItemCount(kRobes) == 1);
  // the pieces its engine dressed it in again are on the record, so its
  // equipment report wearing them is taken
  REQUIRE(prisoner.GetInventory().GetItemCount(kRobes) == 1);
  REQUIRE(prisoner.GetInventory().GetItemCount(kBoots) == 1);
  Leave(p);
}

namespace {
// the Lockpick, Skyrim.esm MISC 0xa: the one the arrest's strip (40746) adds
// to the prisoner after its move into the belongings chest
constexpr uint32_t kLockpick = 0xa;

// a fresh actor's starting kit holds lockpicks: taken off, so the case's
// own are all the prisoner carries
void EmptyLockpicks(MpActor& actor)
{
  actor.RemoveItem(kLockpick, actor.GetInventory().GetItemCount(kLockpick),
                   nullptr);
  REQUIRE(actor.GetInventory().GetItemCount(kLockpick) == 0);
}
}

TEST_CASE(
  "A prisoner whose strip puts its lockpicks into the belongings chest keeps "
  "on the record the one lockpick the strip gives it after that move",
  "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 40.f);
  auto& prisoner = Arrive(p);
  prisoner.AddItem(kLockpick, 10);
  const uint32_t carried = prisoner.GetInventory().GetItemCount(kLockpick);
  auto& belongings = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  const uint32_t inBelongings =
    belongings.GetInventory().GetItemCount(kLockpick);

  // the game's report counts no lockpick: the strip moved the ten and the
  // engine added one of the same base, so its gains net to a loss
  Arrest(p, kFalkreath, 1);
  REQUIRE(prisoner.GetCrimeRecord().jail);
  Put(p, kLockpick, carried, kBelongings);
  REQUIRE(belongings.GetInventory().GetItemCount(kLockpick) ==
          inBelongings + carried);
  REQUIRE(OwnBelongings(prisoner).GetItemCount(kLockpick) == carried);
  REQUIRE(prisoner.GetInventory().GetItemCount(kLockpick) == 1);
  Leave(p);
}

TEST_CASE(
  "A prisoner whose stolen lockpicks the strip puts into the stolen goods "
  "chest keeps on the record the one lockpick the strip gives it",
  "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 40.f);
  auto& prisoner = Arrive(p);
  EmptyLockpicks(prisoner);
  Inventory::Entry stolen(kLockpick, 3);
  stolen.ownerId = kFalkreath;
  prisoner.AddItems({ stolen });
  auto& evidence = p.worldState.GetFormAt<MpObjectReference>(kStolenGoods);
  const uint32_t inEvidence = evidence.GetInventory().GetItemCount(kLockpick);

  Arrest(p, kFalkreath, 1);
  REQUIRE(prisoner.GetCrimeRecord().jail);
  Put(p, kLockpick, 3, kStolenGoods, std::nullopt, kFalkreath);
  REQUIRE(evidence.GetInventory().GetItemCount(kLockpick) == inEvidence + 3);
  REQUIRE(prisoner.GetInventory().GetItemCount(kLockpick) == 1);
  Leave(p);
}

TEST_CASE(
  "An arrest's report of the one lockpick the strip gives a prisoner who "
  "carried none adds it to the record, and refuses a count past one",
  "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 40.f);
  auto& prisoner = Arrive(p);
  EmptyLockpicks(prisoner);

  // the strip's one lockpick is a gain the report counts, beside the outfit
  Arrest(p, kFalkreath, 1, { { kRobes, 1 }, { kBoots, 1 }, { kLockpick, 1 } });
  REQUIRE(prisoner.GetCrimeRecord().jail);
  REQUIRE(prisoner.GetInventory().GetItemCount(kLockpick) == 1);
  REQUIRE(prisoner.GetInventory().GetItemCount(kRobes) == 1);
  Leave(p);

  auto& again = Arrive(p);
  EmptyLockpicks(again);
  Arrest(p, kFalkreath, 1, { { kLockpick, 2 } });
  REQUIRE(again.GetCrimeRecord().jail);
  REQUIRE(again.GetInventory().GetItemCount(kLockpick) == 0);
  Leave(p);
}

TEST_CASE("A fine's confiscation: an owned stack's put into a hold's evidence "
          "chest is taken from the street, marked on the record or not, and "
          "an unowned one is any put",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  auto& player = Arrive(p);
  // the evidence chests are read from the FACT records, no hold named
  REQUIRE(p.CrimeFactionOfEvidenceChest(kStolenGoods) == kFalkreath);
  REQUIRE(p.CrimeFactionOfEvidenceChest(kBelongings) == 0);
  REQUIRE(p.CrimeFactionOfEvidenceChest(kDagger) == 0);

  const uint32_t held = player.GetInventory().GetItemCount(kDagger);
  Inventory::Entry stolen(kDagger, 1);
  stolen.ownerId = kFalkreath;
  player.AddItems({ stolen });
  // a pickup's: its game marked it, the record never heard the owner
  player.AddItem(kDagger, 1);
  auto& evidence = p.worldState.GetFormAt<MpObjectReference>(kStolenGoods);
  const uint32_t inEvidence = evidence.GetInventory().GetItemCount(kDagger);

  // no arrest, no window: the engine's walk at a fine paid with removeStolen
  Put(p, kDagger, 1, kStolenGoods, std::nullopt, kFalkreath);
  Put(p, kDagger, 1, kStolenGoods, std::nullopt, kFalkreath);
  REQUIRE(player.GetInventory().GetItemCount(kDagger) == held);
  REQUIRE(evidence.GetInventory().GetItemCount(kDagger) == inEvidence + 2);
  for (const auto& e : evidence.GetInventory().entries) {
    if (e.baseId == kDagger && e.ownerId) {
      REQUIRE(*e.ownerId == kFalkreath);
    }
  }
  // more than the record holds moves nothing (conservation)
  Put(p, kDagger, 50, kStolenGoods, std::nullopt, kFalkreath);
  REQUIRE(player.GetInventory().GetItemCount(kDagger) == held);

  // an unowned put into the evidence chest from the street is any put: out
  // of reach
  player.AddItem(kDagger, 1);
  Put(p, kDagger, 1, kStolenGoods);
  REQUIRE(player.GetInventory().GetItemCount(kDagger) == held + 1);
  REQUIRE(evidence.GetInventory().GetItemCount(kDagger) == inEvidence + 2);
  Leave(p);
}

TEST_CASE("A fine's gold leaves the record: the gold the player's engine "
          "paid as it set the bounty, at most the bounty recorded before and "
          "the gold the record holds; a bribe pays part of it the same way, "
          "and more than either is refused with the bounty still set",
          "[Jail][espm]")
{
  // Skyrim.esm's MISC Gold001
  constexpr uint32_t kGold001 = 0x0000000f;
  PartOne& p = GetPartOne();
  auto& player = Arrive(p);
  const auto falkreath =
    FormDesc::FromFormId(kFalkreath, p.worldState.espmFiles);
  const auto gold = [&] {
    return player.GetInventory().GetItemCount(kGold001);
  };
  const auto bounty = [&] {
    const auto record = player.GetCrimeRecord();
    const CrimeGold* held = record.Find(falkreath);
    return held ? held->violent + held->nonViolent : 0u;
  };
  player.AddItem(kGold001, 140);
  const uint32_t start = gold();

  // a fine: the whole bounty, in the game's own message
  REQUIRE(p.OnCrimeGold(player, kFalkreath, 0, 40));
  REQUIRE(bounty() == 40);
  DoMessage(p, 0,
            nlohmann::json{ { "t", MsgType::CrimeGold },
                            { "faction", kFalkreath },
                            { "violent", 0 },
                            { "nonViolent", 0 },
                            { "paidGold", 40 } });
  REQUIRE(gold() == start - 40);
  REQUIRE(bounty() == 0);

  // a bribe: part of the bounty
  REQUIRE(p.OnCrimeGold(player, kFalkreath, 0, 40));
  p.OnCrimeGold(player, kFalkreath, 0, 0, 20);
  REQUIRE(gold() == start - 60);
  REQUIRE(bounty() == 0);

  // more than the bounty recorded before the report: refused, the bounty
  // the game reports still recorded
  REQUIRE(p.OnCrimeGold(player, kFalkreath, 0, 10));
  p.OnCrimeGold(player, kFalkreath, 0, 0, 11);
  REQUIRE(gold() == start - 60);
  REQUIRE(bounty() == 0);

  // more than the record's gold: refused
  REQUIRE(p.OnCrimeGold(player, kFalkreath, 1000, 0));
  p.OnCrimeGold(player, kFalkreath, 0, 0, start);
  REQUIRE(gold() == start - 60);
  REQUIRE(bounty() == 0);

  Leave(p);
}

namespace {
// a second prisoner of the same hold, on its own game (user 1)
constexpr uint32_t kSecondPrisoner = 0xff000f98;

void ReportAs(PartOne& p, Networking::UserId user, MpActor& me,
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

// a take as a player's game reports it, its stack marked with an owner as
// the engine marks a take from an owned container (16059, kSteal)
void TakeAs(PartOne& p, Networking::UserId user, uint32_t baseId,
            uint32_t count, uint32_t target, uint32_t owner)
{
  DoMessage(p, user,
            nlohmann::json{ { "t", MsgType::TakeItem },
                            { "baseId", baseId },
                            { "count", count },
                            { "target", target },
                            { "ownerId", owner } });
}

void PutAs(PartOne& p, Networking::UserId user, uint32_t baseId,
           uint32_t count, uint32_t target,
           std::optional<float> health = std::nullopt)
{
  nlohmann::json j{ { "t", MsgType::PutItem },
                    { "baseId", baseId },
                    { "count", count },
                    { "target", target } };
  if (health) {
    j["health"] = *health;
  }
  DoMessage(p, user, j);
}
}

// ADR-079 decision 8: each player's confiscated items go back to that player
// alone. Two prisoners of one hold strip into its one belongings chest; each
// one's release gives back the stacks its own strip put, and the other's stay
// in the chest for that one's own release.
TEST_CASE("Two prisoners of one hold share its belongings chest, and each "
          "one's release gives back its own stacks alone, nothing of the "
          "other's",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 20.f);
  auto& first = Arrive(p);
  DoConnect(p, 1);
  p.CreateActor(kSecondPrisoner, kInFalkreath, 0, kTamriel);
  p.SetUserActor(1, kSecondPrisoner);
  auto& second = p.worldState.GetFormAt<MpActor>(kSecondPrisoner);
  p.Messages().clear();

  // the first holds two plain daggers; the second three plain and one
  // tempered
  first.AddItem(kDagger, 2);
  second.AddItem(kDagger, 3);
  Inventory::Entry tempered(kDagger, 1);
  tempered.health = 1.1f;
  second.AddItems({ tempered });
  const uint32_t firstHeld = first.GetInventory().GetItemCount(kDagger);
  const uint32_t secondHeld = second.GetInventory().GetItemCount(kDagger);
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  const uint32_t inChestBefore = chest.GetInventory().GetItemCount(kDagger);

  // both arrested by Falkreath, both stripped into its belongings chest
  REQUIRE(p.OnCrimeGold(first, kFalkreath, 100, 0));
  REQUIRE(p.OnCrimeGold(second, kFalkreath, 100, 0));
  Arrest(p, kFalkreath, 1);
  DoMessage(p, 1,
            nlohmann::json{ { "t", MsgType::Arrest },
                            { "faction", kFalkreath },
                            { "days", 1 } });
  Put(p, kDagger, 2, kBelongings);
  PutAs(p, 1, kDagger, 3, kBelongings);
  PutAs(p, 1, kDagger, 1, kBelongings, 1.1f);
  REQUIRE(first.GetInventory().GetItemCount(kDagger) == firstHeld - 2);
  REQUIRE(second.GetInventory().GetItemCount(kDagger) == secondHeld - 4);
  REQUIRE(chest.GetInventory().GetItemCount(kDagger) == inChestBefore + 6);

  // both in the jail's cell, served at the end of the day
  ServeInCell(p, first, *jail);
  ReportAs(p, 1, second, jail->landingWorldOrCell, jail->landingPos);
  CloseWindow(second);
  clock.Set(21.01f);
  REQUIRE(p.ReleaseIfServed(first));
  REQUIRE(p.ReleaseIfServed(second));
  const NiPoint3 outside = jail->releasePos + NiPoint3{ 40.f, 0.f, 0.f };

  // the first's own game moves it out: its two plain daggers back, not the
  // other's tempered one, and the other's four stay in the chest
  Report(p, first, jail->releaseWorldOrCell, outside);
  REQUIRE(p.ReleaseIfServed(first));
  REQUIRE(first.GetInventory().GetItemCount(kDagger) == firstHeld);
  for (const auto& e : first.GetInventory().entries) {
    REQUIRE(!e.EqualExceptCount(tempered));
  }
  REQUIRE(chest.GetInventory().GetItemCount(kDagger) == inChestBefore + 4);

  // then the second's: its own four, the tempered one as it was
  ReportAs(p, 1, second, jail->releaseWorldOrCell, outside);
  REQUIRE(p.ReleaseIfServed(second));
  REQUIRE(second.GetInventory().GetItemCount(kDagger) == secondHeld);
  bool temperedBack = false;
  for (const auto& e : second.GetInventory().entries) {
    temperedBack |= e.EqualExceptCount(tempered);
  }
  REQUIRE(temperedBack);
  REQUIRE(chest.GetInventory().GetItemCount(kDagger) == inChestBefore);

  DoDisconnect(p, 1);
  p.DestroyActor(kSecondPrisoner);
  Leave(p);
}

// Each player's confiscated items go back to that player alone, a prisoner's
// own take from the belongings chest included: what a prisoner takes back
// from the chest before its release comes off its own belongings first, so
// its release gives back what is still its own and the other prisoner's
// stays that one's.
TEST_CASE("A served term gives back every item the prisoner's arrests put in "
          "its belongings chest, an escaped arrest's included, and none of "
          "another prisoner's",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 40.f);
  auto& first = Arrive(p);
  DoConnect(p, 1);
  p.CreateActor(kSecondPrisoner, kInFalkreath, 0, kTamriel);
  p.SetUserActor(1, kSecondPrisoner);
  auto& second = p.worldState.GetFormAt<MpActor>(kSecondPrisoner);
  p.Messages().clear();

  first.AddItem(kDagger, 3);
  second.AddItem(kDagger, 2);
  const uint32_t firstHeld = first.GetInventory().GetItemCount(kDagger);
  const uint32_t secondHeld = second.GetInventory().GetItemCount(kDagger);
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  const uint32_t inChestBefore = chest.GetInventory().GetItemCount(kDagger);

  // the first is arrested, its three daggers stripped into the chest, and
  // escapes, its term ended
  Arrest(p, kFalkreath, 3);
  Put(p, kDagger, 3, kBelongings);
  CloseWindow(first);
  ReportInJail(p, first, kFalkreath);
  Escape(p, kFalkreath);
  REQUIRE(!first.GetCrimeRecord().jail);

  // the second is arrested by the same hold, its two daggers into the same
  // chest
  DoMessage(p, 1,
            nlohmann::json{ { "t", MsgType::Arrest },
                            { "faction", kFalkreath },
                            { "days", 3 } });
  PutAs(p, 1, kDagger, 2, kBelongings);
  REQUIRE(chest.GetInventory().GetItemCount(kDagger) == inChestBefore + 5);
  ReportAs(p, 1, second, jail->landingWorldOrCell, jail->landingPos);
  CloseWindow(second);

  // the first is arrested again with nothing on it to strip, serves its day
  // and is moved out by its own game: both arrests' daggers come back, the
  // second's stay in the chest
  clock.Set(41.f);
  Arrest(p, kFalkreath, 1);
  ServeInCell(p, first, *jail);
  clock.Set(42.01f);
  REQUIRE(p.ReleaseIfServed(first));
  const NiPoint3 outside = jail->releasePos + NiPoint3{ 40.f, 0.f, 0.f };
  Report(p, first, jail->releaseWorldOrCell, outside);
  REQUIRE(p.ReleaseIfServed(first));
  REQUIRE(!first.GetCrimeRecord().jail);
  REQUIRE(first.GetInventory().GetItemCount(kDagger) == firstHeld);
  REQUIRE(chest.GetInventory().GetItemCount(kDagger) == inChestBefore + 2);

  // the second's own release gives back its two
  clock.Set(43.01f);
  REQUIRE(p.ReleaseIfServed(second));
  ReportAs(p, 1, second, jail->releaseWorldOrCell, outside);
  REQUIRE(p.ReleaseIfServed(second));
  REQUIRE(second.GetInventory().GetItemCount(kDagger) == secondHeld);
  REQUIRE(chest.GetInventory().GetItemCount(kDagger) == inChestBefore);

  DoDisconnect(p, 1);
  p.DestroyActor(kSecondPrisoner);
  Leave(p);
}

TEST_CASE("A prisoner's own take from its hold's belongings chest comes off "
          "its own belongings, so the other prisoner's release still gives "
          "back that one's whole stack",
          "[Jail][espm]")
{
  constexpr uint32_t kGold = 0x0000000f;
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 20.f);
  auto& first = Arrive(p);
  DoConnect(p, 1);
  p.CreateActor(kSecondPrisoner, kInFalkreath, 0, kTamriel);
  p.SetUserActor(1, kSecondPrisoner);
  auto& second = p.worldState.GetFormAt<MpActor>(kSecondPrisoner);
  p.Messages().clear();

  first.AddItem(kGold, 100);
  second.AddItem(kGold, 100);
  const uint32_t firstHeld = first.GetInventory().GetItemCount(kGold);
  const uint32_t secondHeld = second.GetInventory().GetItemCount(kGold);
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  const uint32_t inChestBefore = chest.GetInventory().GetItemCount(kGold);

  // both arrested by Falkreath, each stripping its 100 gold into the one
  // chest, one stack of 200 there
  REQUIRE(p.OnCrimeGold(first, kFalkreath, 100, 0));
  REQUIRE(p.OnCrimeGold(second, kFalkreath, 100, 0));
  Arrest(p, kFalkreath, 1);
  DoMessage(p, 1,
            nlohmann::json{ { "t", MsgType::Arrest },
                            { "faction", kFalkreath },
                            { "days", 1 } });
  Put(p, kGold, 100, kBelongings);
  PutAs(p, 1, kGold, 100, kBelongings);
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == inChestBefore + 200);
  ServeInCell(p, first, *jail);
  ReportAs(p, 1, second, jail->landingWorldOrCell, jail->landingPos);
  CloseWindow(second);

  // the first picks its cell's lock, opens the chest and takes 100 gold
  // back, still inside the jail's cell
  const auto oldLock = chest.GetLock();
  chest.SetLock(MpChangeFormREFR::Lock{});
  Report(p, first, jail->landingWorldOrCell,
         chest.GetPos() + NiPoint3{ 50.f, 0.f, 0.f });
  chest.Activate(first);
  REQUIRE(chest.IsContainerOccupant(&first));
  Take(p, kGold, 100, kBelongings);
  REQUIRE(first.GetInventory().GetItemCount(kGold) == firstHeld);
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == inChestBefore + 100);
  chest.Activate(first);

  // both served and moved out by their own games: the first had its own
  // back already and gets nothing more, the second gets its own 100
  clock.Set(21.01f);
  REQUIRE(p.ReleaseIfServed(first));
  REQUIRE(p.ReleaseIfServed(second));
  const NiPoint3 outside = jail->releasePos + NiPoint3{ 40.f, 0.f, 0.f };
  Report(p, first, jail->releaseWorldOrCell, outside);
  REQUIRE(p.ReleaseIfServed(first));
  ReportAs(p, 1, second, jail->releaseWorldOrCell, outside);
  REQUIRE(p.ReleaseIfServed(second));
  REQUIRE(first.GetInventory().GetItemCount(kGold) == firstHeld);
  REQUIRE(second.GetInventory().GetItemCount(kGold) == secondHeld);
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == inChestBefore);

  if (oldLock) {
    chest.SetLock(*oldLock);
  }
  DoDisconnect(p, 1);
  p.DestroyActor(kSecondPrisoner);
  Leave(p);
}

TEST_CASE("A prisoner's own take back from its belongings chest, marked with "
          "the hold's faction as the engine marks it, comes off its own "
          "belongings",
          "[Jail][espm]")
{
  constexpr uint32_t kArrow = 0x1397d;
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 20.f);
  auto& first = Arrive(p);
  first.AddItem(kArrow, 10);
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBelongings);

  REQUIRE(p.OnCrimeGold(first, kFalkreath, 100, 0));
  Arrest(p, kFalkreath, 1);
  Put(p, kArrow, 10, kBelongings);
  REQUIRE(OwnBelongings(first).GetItemCount(kArrow) == 10);
  ServeInCell(p, first, *jail);

  // its lock picked, the chest opened in the cell: the engine's take marks
  // the ten with the chest's owner, Falkreath's crime faction
  const auto oldLock = chest.GetLock();
  chest.SetLock(MpChangeFormREFR::Lock{});
  Report(p, first, jail->landingWorldOrCell,
         chest.GetPos() + NiPoint3{ 50.f, 0.f, 0.f });
  chest.Activate(first);
  REQUIRE(chest.IsContainerOccupant(&first));
  TakeAs(p, 0, kArrow, 10, kBelongings, kFalkreath);
  chest.Activate(first);
  REQUIRE(OwnBelongings(first).GetItemCount(kArrow) == 0);

  if (oldLock) {
    chest.SetLock(*oldLock);
  }
  Leave(p);
}

TEST_CASE("Another player's take from a hold's belongings chest comes off the "
          "owning prisoner's belongings, so a later strip's stack of the same "
          "kind is not given to that prisoner at its release",
          "[Jail][espm]")
{
  constexpr uint32_t kArrow = 0x1397d;
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 20.f);
  auto& first = Arrive(p);
  DoConnect(p, 1);
  p.CreateActor(kSecondPrisoner, kInFalkreath, 0, kTamriel);
  p.SetUserActor(1, kSecondPrisoner);
  auto& second = p.worldState.GetFormAt<MpActor>(kSecondPrisoner);
  p.Messages().clear();
  first.AddItem(kArrow, 10);
  second.AddItem(kArrow, 10);
  const uint32_t firstHeld = first.GetInventory().GetItemCount(kArrow);
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  const uint32_t inChestBefore = chest.GetInventory().GetItemCount(kArrow);

  // the first is jailed, its ten arrows stripped into the chest
  REQUIRE(p.OnCrimeGold(first, kFalkreath, 100, 0));
  Arrest(p, kFalkreath, 1);
  Put(p, kArrow, 10, kBelongings);
  ServeInCell(p, first, *jail);
  REQUIRE(chest.GetInventory().GetItemCount(kArrow) == inChestBefore + 10);

  // the second, free, picks the chest's lock and takes the ten: its engine
  // marks them with the chest's owner; they are the second's now
  const auto oldLock = chest.GetLock();
  chest.SetLock(MpChangeFormREFR::Lock{});
  ReportAs(p, 1, second, jail->landingWorldOrCell,
           chest.GetPos() + NiPoint3{ 50.f, 0.f, 0.f });
  chest.Activate(second);
  REQUIRE(chest.IsContainerOccupant(&second));
  TakeAs(p, 1, kArrow, 10, kBelongings, kFalkreath);
  chest.Activate(second);
  REQUIRE(chest.GetInventory().GetItemCount(kArrow) == inChestBefore);
  REQUIRE(OwnBelongings(first).GetItemCount(kArrow) == 0);

  // then the second is jailed by the same hold, its own plain ten stripped
  // into the same chest (the marked ten go to the evidence chest, the
  // engine's walk's)
  REQUIRE(p.OnCrimeGold(second, kFalkreath, 100, 0));
  DoMessage(p, 1,
            nlohmann::json{ { "t", MsgType::Arrest },
                            { "faction", kFalkreath },
                            { "days", 1 } });
  PutAs(p, 1, kArrow, 10, kBelongings);
  REQUIRE(chest.GetInventory().GetItemCount(kArrow) == inChestBefore + 10);

  // the first, served and moved out by its own game, gets none of them
  clock.Set(21.01f);
  REQUIRE(p.ReleaseIfServed(first));
  const NiPoint3 outside = jail->releasePos + NiPoint3{ 40.f, 0.f, 0.f };
  Report(p, first, jail->releaseWorldOrCell, outside);
  REQUIRE(p.ReleaseIfServed(first));
  REQUIRE(first.GetInventory().GetItemCount(kArrow) == firstHeld - 10);
  REQUIRE(chest.GetInventory().GetItemCount(kArrow) == inChestBefore + 10);

  if (oldLock) {
    chest.SetLock(*oldLock);
  }
  DoDisconnect(p, 1);
  p.DestroyActor(kSecondPrisoner);
  Leave(p);
}

namespace {
// Skyrim.esm's Player, the player's base: the owner each game reads as its
// own player
constexpr uint32_t kPlayerBase = 0x7;

// the chest's record as `user`'s game last heard it (its inventory property)
Inventory HeardContents(PartOne& p, Networking::UserId user,
                        MpObjectReference& chest)
{
  std::string heard;
  for (const auto& m : p.Messages()) {
    if (m.userId == user && m.j.is_object() && m.j.contains("t") &&
        m.j["t"] == MsgType::UpdateProperty && m.j["idx"] == chest.GetIdx() &&
        m.j["propName"] == "inventory") {
      heard = m.j["dataDump"].get<std::string>();
    }
  }
  REQUIRE(!heard.empty());
  return Inventory::FromJson(nlohmann::json::parse(heard));
}

// how many of the base the inventory holds under the owner (none for
// unmarked)
uint32_t CountOwned(const Inventory& inventory, uint32_t baseId,
                    std::optional<uint32_t> owner)
{
  uint32_t n = 0;
  for (const auto& e : inventory.entries) {
    if (e.baseId == baseId && e.ownerId == owner) {
      n += e.count;
    }
  }
  return n;
}

// a take a player's game reports of a tempered stack, marked as its engine
// marked it
void TakeTemperedAs(PartOne& p, Networking::UserId user, uint32_t baseId,
                    uint32_t target, float health, uint32_t owner)
{
  DoMessage(p, user,
            nlohmann::json{ { "t", MsgType::TakeItem },
                            { "baseId", baseId },
                            { "count", 1 },
                            { "target", target },
                            { "health", health },
                            { "ownerId", owner } });
}

// both prisoners given their stacks, arrested by Falkreath and stripped of
// them into its belongings chest (the first's game is user 0, the second's
// user 1), both serving in its cell, the chest's lock open; the lock it had
std::optional<MpChangeFormREFR::Lock> StripBoth(
  PartOne& p, MpActor& first, MpActor& second,
  const PartOne::JailOfFaction& jail,
  const std::vector<Inventory::Entry>& firstStacks,
  const std::vector<Inventory::Entry>& secondStacks)
{
  first.AddItems(firstStacks);
  second.AddItems(secondStacks);
  REQUIRE(p.OnCrimeGold(first, kFalkreath, 100, 0));
  REQUIRE(p.OnCrimeGold(second, kFalkreath, 100, 0));
  Arrest(p, kFalkreath, 1);
  DoMessage(p, 1,
            nlohmann::json{ { "t", MsgType::Arrest },
                            { "faction", kFalkreath },
                            { "days", 1 } });
  for (const auto& e : firstStacks) {
    PutAs(p, 0, e.baseId, e.count, kBelongings, e.health);
  }
  for (const auto& e : secondStacks) {
    PutAs(p, 1, e.baseId, e.count, kBelongings, e.health);
  }
  ServeInCell(p, first, jail);
  ReportAs(p, 1, second, jail.landingWorldOrCell, jail.landingPos);
  CloseWindow(second);
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  const auto oldLock = chest.GetLock();
  chest.SetLock(MpChangeFormREFR::Lock{});
  return oldLock;
}

void SecondLeaves(PartOne& p, MpObjectReference& chest,
                  const std::optional<MpChangeFormREFR::Lock>& oldLock)
{
  if (oldLock) {
    chest.SetLock(*oldLock);
  }
  DoDisconnect(p, 1);
  p.DestroyActor(kSecondPrisoner);
  Leave(p);
}
}

// A hold's belongings chest: a player takes its own things back freely, and
// another player's things are the hold's, a theft to take. The engine marks
// a stack to steal when its owner is not its own player (the Container
// Menu's steal test), so each game hears the chest with its own stacks named
// by the player's base and every other stack named by the hold's crime
// faction: a stack with no owner would read as free.
TEST_CASE("A hold's belongings chest as each prisoner's game hears it names "
          "its own stacks as its own player's and every other stack as the "
          "hold's, to steal, and the record names none",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 20.f);
  auto& first = Arrive(p);
  DoConnect(p, 1);
  p.CreateActor(kSecondPrisoner, kInFalkreath, 0, kTamriel);
  p.SetUserActor(1, kSecondPrisoner);
  auto& second = p.worldState.GetFormAt<MpActor>(kSecondPrisoner);
  p.Messages().clear();
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  const uint32_t inChestBefore =
    CountOwned(chest.GetInventory(), kDagger, std::nullopt);

  const auto oldLock =
    StripBoth(p, first, second, *jail, { Inventory::Entry(kDagger, 2) },
              { Inventory::Entry(kDagger, 3) });
  REQUIRE(OwnBelongings(first).GetItemCount(kDagger) == 2);
  REQUIRE(OwnBelongings(second).GetItemCount(kDagger) == 3);
  const NiPoint3 byChest = chest.GetPos() + NiPoint3{ 50.f, 0.f, 0.f };

  // the first opens it: its two named as its own player's, the rest the
  // hold's
  Report(p, first, jail->landingWorldOrCell, byChest);
  chest.Activate(first);
  REQUIRE(chest.IsContainerOccupant(&first));
  const Inventory firstHears = HeardContents(p, 0, chest);
  REQUIRE(CountOwned(firstHears, kDagger, kPlayerBase) == 2);
  REQUIRE(CountOwned(firstHears, kDagger, kFalkreath) == inChestBefore + 3);
  REQUIRE(CountOwned(firstHears, kDagger, std::nullopt) == 0);
  chest.Activate(first, false, true);

  // the second opens it: its three its own, the first's two the hold's
  ReportAs(p, 1, second, jail->landingWorldOrCell, byChest);
  chest.Activate(second);
  REQUIRE(chest.IsContainerOccupant(&second));
  const Inventory secondHears = HeardContents(p, 1, chest);
  REQUIRE(CountOwned(secondHears, kDagger, kPlayerBase) == 3);
  REQUIRE(CountOwned(secondHears, kDagger, kFalkreath) == inChestBefore + 2);
  REQUIRE(CountOwned(secondHears, kDagger, std::nullopt) == 0);
  chest.Activate(second, false, true);

  // the record itself names nobody's player
  REQUIRE(CountOwned(chest.GetInventory(), kDagger, kPlayerBase) == 0);
  REQUIRE(CountOwned(chest.GetInventory(), kDagger, std::nullopt) ==
          inChestBefore + 5);

  SecondLeaves(p, chest, oldLock);
}

TEST_CASE("A prisoner's own stack taken back from its hold's belongings chest "
          "lands in its inventory with no mark, under the name the chest's "
          "view gave it or the hold's mark its engine's take gave it",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 20.f);
  auto& first = Arrive(p);
  DoConnect(p, 1);
  p.CreateActor(kSecondPrisoner, kInFalkreath, 0, kTamriel);
  p.SetUserActor(1, kSecondPrisoner);
  auto& second = p.worldState.GetFormAt<MpActor>(kSecondPrisoner);
  p.Messages().clear();
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBelongings);

  // the first also strips a tempered dagger, which the second has none of
  Inventory::Entry tempered(kDagger, 1);
  tempered.health = 1.1f;
  const auto oldLock = StripBoth(p, first, second, *jail,
                                 { Inventory::Entry(kDagger, 2), tempered },
                                 { Inventory::Entry(kDagger, 3) });
  REQUIRE(OwnBelongings(first).GetItemCount(kDagger) == 3);
  const uint32_t firstHeld = first.GetInventory().GetItemCount(kDagger);

  Report(p, first, jail->landingWorldOrCell,
         chest.GetPos() + NiPoint3{ 50.f, 0.f, 0.f });
  chest.Activate(first);
  REQUIRE(chest.IsContainerOccupant(&first));

  // a plain one, its engine's move keeping the view's name: no mark
  TakeAs(p, 0, kDagger, 1, kBelongings, kPlayerBase);
  // the tempered one, marked with the chest's owner by its engine's take:
  // no mark either
  TakeTemperedAs(p, 0, kDagger, kBelongings, 1.1f, kFalkreath);
  chest.Activate(first, false, true);

  REQUIRE(first.GetInventory().GetItemCount(kDagger) == firstHeld + 2);
  for (const auto& e : first.GetInventory().entries) {
    REQUIRE(!e.ownerId);
  }
  bool temperedBack = false;
  for (const auto& e : first.GetInventory().entries) {
    temperedBack |= e.EqualExceptCount(tempered);
  }
  REQUIRE(temperedBack);
  // both off its own belongings, none off the other's
  REQUIRE(OwnBelongings(first).GetItemCount(kDagger) == 1);
  REQUIRE(OwnBelongings(second).GetItemCount(kDagger) == 3);

  SecondLeaves(p, chest, oldLock);
}

TEST_CASE("Another prisoner's stack taken from a hold's belongings chest "
          "moves to the taker with the hold's mark, its engine's theft, and "
          "the owner's next look names its remaining stacks its own still",
          "[Jail][espm]")
{
  constexpr uint32_t kArrow = 0x1397d;
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 20.f);
  auto& first = Arrive(p);
  DoConnect(p, 1);
  p.CreateActor(kSecondPrisoner, kInFalkreath, 0, kTamriel);
  p.SetUserActor(1, kSecondPrisoner);
  auto& second = p.worldState.GetFormAt<MpActor>(kSecondPrisoner);
  p.Messages().clear();
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  auto& chest = p.worldState.GetFormAt<MpObjectReference>(kBelongings);
  const uint32_t daggersBefore =
    CountOwned(chest.GetInventory(), kDagger, std::nullopt);

  const auto oldLock =
    StripBoth(p, first, second, *jail, { Inventory::Entry(kDagger, 2) },
              { Inventory::Entry(kDagger, 3), Inventory::Entry(kArrow, 10) });
  const uint32_t stolenBefore =
    CountOwned(first.GetInventory(), kArrow, kFalkreath);
  const NiPoint3 byChest = chest.GetPos() + NiPoint3{ 50.f, 0.f, 0.f };

  // the first takes the second's ten arrows, which its view showed as the
  // chest's: its engine marks them with the chest's owner
  Report(p, first, jail->landingWorldOrCell, byChest);
  chest.Activate(first);
  REQUIRE(chest.IsContainerOccupant(&first));
  TakeAs(p, 0, kArrow, 10, kBelongings, kFalkreath);
  chest.Activate(first, false, true);
  REQUIRE(CountOwned(first.GetInventory(), kArrow, kFalkreath) ==
          stolenBefore + 10);
  REQUIRE(OwnBelongings(second).GetItemCount(kArrow) == 0);
  REQUIRE(OwnBelongings(first).GetItemCount(kDagger) == 2);
  REQUIRE(OwnBelongings(second).GetItemCount(kDagger) == 3);

  // the second's next look: its three daggers its own, the first's two
  // the hold's
  ReportAs(p, 1, second, jail->landingWorldOrCell, byChest);
  chest.Activate(second);
  REQUIRE(chest.IsContainerOccupant(&second));
  const Inventory secondHears = HeardContents(p, 1, chest);
  REQUIRE(CountOwned(secondHears, kDagger, kPlayerBase) == 3);
  REQUIRE(CountOwned(secondHears, kDagger, kFalkreath) == daggersBefore + 2);
  REQUIRE(CountOwned(secondHears, kDagger, std::nullopt) == 0);
  chest.Activate(second, false, true);

  SecondLeaves(p, chest, oldLock);
}

namespace {
// Skyrim.esm's CrimeFactionRift, a hold's crime faction no test above gives
// a bounty (PartOne::JailOf's comment names its jail)
constexpr uint32_t kRift = 0x2816b;

// `mp clearcrime` from the player's own console (user 0), as every console
// verb reaches the server (ConsoleCommandTest's Send)
void ClearCrime(PartOne& p)
{
  RawMessageData msgData;
  msgData.userId = 0;
  ConsoleCommandMessage msg;
  msg.data.commandName = "mp";
  msg.data.args = { int64_t(0), std::string("clearcrime") };
  p.GetActionListener().OnConsoleCommand(msgData, msg);
}

// the console lines user 0's game got since the messages were last cleared
std::vector<std::pair<std::string, bool>> ConsoleLines(PartOne& p)
{
  std::vector<std::pair<std::string, bool>> out;
  for (const auto& m : p.Messages()) {
    if (m.userId == 0 && m.j.is_object() && m.j.contains("t") &&
        m.j["t"] == MsgType::ConsoleOutput) {
      out.emplace_back(m.j["text"].get<std::string>(),
                       m.j["refused"].get<bool>());
    }
  }
  return out;
}

// one Papyrus call on a faction the server had user 0's game make
// (SpSnippet): the function, the faction it is bound to and its one argument
struct FactionCall
{
  std::string function;
  uint32_t faction = 0;
  nlohmann::json argument;
};

std::vector<FactionCall> FactionCalls(PartOne& p)
{
  std::vector<FactionCall> calls;
  for (const auto& m : p.Messages()) {
    if (m.userId == 0 && m.j.is_object() && m.j.contains("t") &&
        m.j["t"] == MsgType::SpSnippet && m.j["class"] == "Faction") {
      const auto& args = m.j["arguments"];
      calls.push_back(FactionCall{
        m.j["function"].get<std::string>(), m.j["selfId"].get<uint32_t>(),
        args.size() == 1 ? args[0] : nlohmann::json() });
    }
  }
  return calls;
}

size_t CountCalls(const std::vector<FactionCall>& calls,
                  const std::string& function, uint32_t faction)
{
  return static_cast<size_t>(
    std::count_if(calls.begin(), calls.end(), [&](const FactionCall& c) {
      return c.function == function && c.faction == faction;
    }));
}

// every call a clear: each bounty set to zero, each enemy mark set to false
void RequireOnlyClears(const std::vector<FactionCall>& calls)
{
  for (const auto& call : calls) {
    INFO(call.function << " on " << call.faction << ": " << call.argument);
    if (call.function == "SetPlayerEnemy") {
      REQUIRE(call.argument == false);
    } else {
      REQUIRE((call.function == "SetCrimeGold" ||
               call.function == "SetCrimeGoldViolent"));
      REQUIRE(call.argument.is_number());
      REQUIRE(call.argument.get<double>() == 0.0);
    }
  }
}

struct ConsoleForAll
{
  explicit ConsoleForAll(PartOne& p_)
    : p(p_)
    , old(p_.worldState.enableConsoleCommandsForAll)
  {
    p.worldState.enableConsoleCommandsForAll = false;
  }
  ~ConsoleForAll() { p.worldState.enableConsoleCommandsForAll = old; }
  PartOne& p;
  bool old;
};
}

TEST_CASE("mp clearcrime ends its caller's term and clears every bounty on "
          "the record, and tells its own game every recorded hold's and "
          "every crime faction's bounty zero, no enemy, and the term cleared",
          "[Jail][ConsoleCommand][espm]")
{
  PartOne& p = GetPartOne();
  ConsoleForAll console(p);
  PinnedClock clock(p, 30.f);
  auto& prisoner = Arrive(p);
  prisoner.SetStaffRank(2);
  Arrest(p, kFalkreath, 3);
  CloseWindow(prisoner);
  const auto& files = p.worldState.espmFiles;
  prisoner.SetCrimeGold(FormDesc::FromFormId(kFalkreath, files), 1000, 25);
  prisoner.SetCrimeGold(FormDesc::FromFormId(kWhiterun, files), 4000, 0);
  prisoner.SetCrimeGold(FormDesc::FromFormId(kPlayerFaction, files), 0, 40);
  REQUIRE(prisoner.GetCrimeRecord().jail);
  REQUIRE(prisoner.GetCrimeRecord().crimeGold.size() == 3);

  p.Messages().clear();
  ClearCrime(p);
  p.Tick(); // snippets are deferred

  // the record: no bounty and no term
  REQUIRE(prisoner.GetCrimeRecord().Empty());

  // its game: the term cleared, by its faction
  const auto told = JailTermsTold(p);
  REQUIRE(told.size() == 1);
  REQUIRE(told[0].value("cleared", false) == true);
  REQUIRE(told[0]["faction"] == kFalkreath);
  REQUIRE(told[0]["served"] == false);

  // each recorded hold's bounty zero, both kinds, once; each hold's crime
  // faction the same, a bounty or none on the record, and no enemy
  const auto calls = FactionCalls(p);
  for (uint32_t faction : { kFalkreath, kWhiterun, kRift, kPlayerFaction }) {
    INFO(faction);
    REQUIRE(CountCalls(calls, "SetCrimeGold", faction) == 1);
    REQUIRE(CountCalls(calls, "SetCrimeGoldViolent", faction) == 1);
  }
  for (uint32_t faction : { kFalkreath, kWhiterun, kRift }) {
    INFO(faction);
    REQUIRE(CountCalls(calls, "SetPlayerEnemy", faction) == 1);
  }
  RequireOnlyClears(calls);

  // the caller's console: what was cleared
  const auto lines = ConsoleLines(p);
  REQUIRE(lines.size() == 2);
  REQUIRE(!lines[0].second);
  REQUIRE_THAT(lines[0].first,
               Catch::Matchers::ContainsSubstring("3 recorded bounty"));
  REQUIRE_THAT(lines[0].first,
               Catch::Matchers::ContainsSubstring("the term by 28170 ended"));
  REQUIRE(lines[1] ==
          std::pair<std::string, bool>{ "mp clearcrime done", false });

  // nothing stands after it: the shared clock's end releases nothing, and a
  // login tells no bounty
  clock.Set(40.f);
  REQUIRE(!p.ReleaseIfServed(prisoner));
  REQUIRE(p.TellCrimeRecord(prisoner) == 0);
  Leave(p);
}

TEST_CASE("mp clearcrime is an admin's: below admin the record is kept and "
          "nothing is told",
          "[Jail][ConsoleCommand][espm]")
{
  PartOne& p = GetPartOne();
  ConsoleForAll console(p);
  PinnedClock clock(p, 30.f);
  auto& prisoner = Arrive(p);
  Arrest(p, kFalkreath, 3);
  CloseWindow(prisoner);
  const auto falkreath =
    FormDesc::FromFormId(kFalkreath, p.worldState.espmFiles);
  prisoner.SetCrimeGold(falkreath, 1000, 0);

  for (int rank : { 0, 1 }) {
    INFO(rank);
    prisoner.SetStaffRank(static_cast<uint8_t>(rank));
    p.Messages().clear();
    ClearCrime(p);
    p.Tick();
    REQUIRE(ConsoleLines(p) ==
            std::vector<std::pair<std::string, bool>>{
              { "Not enough permissions to use this command", true } });
    REQUIRE(prisoner.GetCrimeRecord().jail);
    REQUIRE(prisoner.GetCrimeRecord().Find(falkreath) != nullptr);
    REQUIRE(JailTermsTold(p).empty());
    REQUIRE(FactionCalls(p).empty());
  }

  // an admin's clears it
  prisoner.SetStaffRank(2);
  p.Messages().clear();
  ClearCrime(p);
  p.Tick();
  REQUIRE(prisoner.GetCrimeRecord().Empty());
  REQUIRE(JailTermsTold(p).size() == 1);
  Leave(p);
}

TEST_CASE("mp clearcrime on a clean record changes nothing there and still "
          "tells its caller's game every crime faction's bounty zero, no "
          "enemy, and no term",
          "[Jail][ConsoleCommand][espm]")
{
  PartOne& p = GetPartOne();
  ConsoleForAll console(p);
  PinnedClock clock(p, 30.f);
  auto& prisoner = Arrive(p);
  prisoner.SetStaffRank(3);
  REQUIRE(prisoner.GetCrimeRecord().Empty());

  ClearCrime(p);
  p.Tick();
  REQUIRE(prisoner.GetCrimeRecord().Empty());

  // the game's own state may hold what the record does not
  const auto told = JailTermsTold(p);
  REQUIRE(told.size() == 1);
  REQUIRE(told[0].value("cleared", false) == true);
  REQUIRE(told[0]["faction"] == 0);
  REQUIRE(told[0]["served"] == false);
  const auto calls = FactionCalls(p);
  for (uint32_t faction : { kFalkreath, kWhiterun, kRift }) {
    INFO(faction);
    REQUIRE(CountCalls(calls, "SetCrimeGold", faction) == 1);
    REQUIRE(CountCalls(calls, "SetCrimeGoldViolent", faction) == 1);
    REQUIRE(CountCalls(calls, "SetPlayerEnemy", faction) == 1);
  }
  RequireOnlyClears(calls);

  const auto lines = ConsoleLines(p);
  REQUIRE(lines.size() == 2);
  REQUIRE_THAT(lines[0].first,
               Catch::Matchers::ContainsSubstring("0 recorded bounty"));
  REQUIRE_THAT(lines[0].first,
               Catch::Matchers::ContainsSubstring("no term stood"));
  REQUIRE(lines[1] ==
          std::pair<std::string, bool>{ "mp clearcrime done", false });
  Leave(p);
}

TEST_CASE("A prisoner who dies in its jail's cell serving its term stands "
          "again at its jail's landing with the term kept, its own game sent "
          "there; a free player's death keeps its spawn point",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 10.f);
  auto& prisoner = Arrive(p);
  const auto& files = p.worldState.espmFiles;
  const auto spawn = prisoner.GetSpawnPoint();

  // free: the death's respawn is the spawn point's
  prisoner.Kill();
  prisoner.Respawn();
  REQUIRE(!prisoner.IsDead());
  REQUIRE(prisoner.GetCellOrWorld().ToFormId(files) ==
          spawn.cellOrWorldDesc.ToFormId(files));
  REQUIRE((prisoner.GetPos() - spawn.pos).Length() < 1.f);

  // serving, killed in its jail's cell, where the arrest's own move put it
  // (its game's report): the death's respawn is the jail's landing, and the
  // term stands
  Arrest(p, kFalkreath, 3);
  const auto term = prisoner.GetCrimeRecord().jail;
  REQUIRE(term.has_value());
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());
  ReportInJail(p, prisoner, kFalkreath);
  REQUIRE(prisoner.GetCellOrWorld().ToFormId(files) == kJailCell);

  prisoner.Kill();
  p.Messages().clear();
  prisoner.Respawn();
  REQUIRE(!prisoner.IsDead());
  REQUIRE(prisoner.GetCellOrWorld().ToFormId(files) == kJailCell);
  REQUIRE((prisoner.GetPos() - jail->landingPos).Length() < 1.f);

  // the respawn's teleport its own game is sent lands it in the jail's cell
  bool sentToJail = false;
  for (const auto& m : p.Messages()) {
    if (m.j.contains("t") && m.j["t"] == MsgType::DeathStateContainer &&
        m.j.contains("tTeleport") && !m.j["tTeleport"].is_null()) {
      sentToJail = m.j["tTeleport"]["worldOrCell"] == kJailCell;
    }
  }
  REQUIRE(sentToJail);

  const auto after = prisoner.GetCrimeRecord().jail;
  REQUIRE(after.has_value());
  REQUIRE(after->releaseAt == Catch::Approx(term->releaseAt));
  REQUIRE(after->faction.ToFormId(files) == kFalkreath);

  Leave(p);
}

TEST_CASE("A prisoner its own game moved out of its jail's cell before its "
          "term's end has escaped: the term ends on the record and its game "
          "is told its term cleared, its belongings left in the hold's "
          "chest; one never seen in its cell since the arrest has not, nor "
          "has a served one, whose release ends the term",
          "[Jail][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 20.f);
  auto& prisoner = Arrive(p);
  Arrest(p, kFalkreath, 1);
  const auto jail = p.JailOf(kFalkreath);
  REQUIRE(jail.has_value());

  // the arrest's move into the cell still on its way: no escape
  REQUIRE_FALSE(p.EscapeIfOut(prisoner));
  REQUIRE(prisoner.GetCrimeRecord().jail);

  // in its cell: serving
  ServeInCell(p, prisoner, *jail);
  REQUIRE_FALSE(p.EscapeIfOut(prisoner));
  REQUIRE(prisoner.GetCrimeRecord().jail);

  // half a day in, its own game moves it out (a jump no door made)
  clock.Set(20.5f);
  Report(p, prisoner, kTamriel, kInFalkreath);
  p.Messages().clear();
  REQUIRE(p.EscapeIfOut(prisoner));
  REQUIRE_FALSE(prisoner.GetCrimeRecord().jail);
  const auto told = JailTermsTold(p);
  REQUIRE(told.size() == 1);
  REQUIRE(told[0]["faction"] == kFalkreath);
  REQUIRE(told[0]["cleared"] == true);

  // arrested again and served: its move out is its release, no escape
  clock.Set(21.f);
  Arrest(p, kFalkreath, 1);
  REQUIRE(prisoner.GetCrimeRecord().jail);
  ServeInCell(p, prisoner, *jail);
  REQUIRE_FALSE(p.EscapeIfOut(prisoner));
  clock.Set(22.01f);
  Report(p, prisoner, kTamriel, kInFalkreath);
  REQUIRE_FALSE(p.EscapeIfOut(prisoner));
  REQUIRE(prisoner.GetCrimeRecord().jail);
  REQUIRE(p.ReleaseIfServed(prisoner));
  REQUIRE_FALSE(prisoner.GetCrimeRecord().jail);
  Leave(p);
}
