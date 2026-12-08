#include "ActionListener.h"
#include "Messages.h"
#include "MpChangeForms.h"
#include "SpSnippet.h"
#include "TestUtils.hpp"
#include "save_storages/AsyncSaveStorage.h"
#include "wire_bridge_cxx/rules.h"
#include <algorithm>
#include <catch2/catch_all.hpp>
#include <chrono>
#include <cmath>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>
#include <sstream>

PartOne& GetPartOne();

// SaveStorageTest.cpp's helpers: a file-backed save storage under unit/data
// and a synchronous upsert into it (RefStateTest's declarations)
std::shared_ptr<
  Viet::ISaveStorage<MpChangeForm, FormDesc, std::vector<FormDesc>>>
MakeSaveStorageFile();
void UpsertSync(
  Viet::ISaveStorage<MpChangeForm, FormDesc, std::vector<FormDesc>>& st,
  std::vector<std::optional<MpChangeForm>> changeForms);

// A barter's hold of its merchant's container (ADR-063: a container's opener
// owns it). A merchant's barter fills its menu from the container its vendor
// faction names (FACT VENC), which the barterer's engine restocks at the
// barter's open; the barterer's game holds that container for the barter's
// length, its reset with the container's whole contents is the record, and
// the restock's day goes with it, once a day. Skyrim.esm: Belethor's General
// Goods 0x165b3, Belethor 0x1a672 (NPC_ 0x13ba1, whose factions
// ServicesWhiterunBelethorsGoods 0x9caf5 and WhiterunBelethorsGoodsFaction
// 0x93b17 name the chest 0x9caf9 by VENC), his chest 0x9caf9
// (MerchantWhiterunBelethorsGoodsChest 0x9caf8, flagged Respawn, 126 units
// from him) and the shop's drawers 0xc83b1 (NobleChestDrawers01), which none
// of his factions names. The host (user 0) and the guest (user 1) stand at
// his counter.
namespace {
using Arg = std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>;

constexpr uint32_t kHostActor = 0xff000e91;
constexpr uint32_t kGuestActor = 0xff000e92;
constexpr uint32_t kLaterActor = 0xff000e93;
constexpr uint32_t kShop = 0x165b3;
constexpr uint32_t kBelethor = 0x1a672;
constexpr uint32_t kChest = 0x9caf9;
constexpr uint32_t kDrawers = 0xc83b1;
// Skyrim.esm IronArrow and Gold001
constexpr uint32_t kArrows = 0x1397d;
constexpr uint32_t kGold = 0xf;
// by Belethor at his counter, within his reach, the chest's and the
// drawers'
const NiPoint3 kCounter = { 120.f, -120.f, 64.f };

// the server's log lines while it lives (ReferenceResetTest's idiom)
struct LogCapture
{
  std::shared_ptr<spdlog::logger> old = spdlog::default_logger();
  std::ostringstream oss;
  LogCapture()
  {
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(oss);
    auto logger = std::make_shared<spdlog::logger>("barter-hold-test", sink);
    logger->set_pattern("%v");
    logger->set_level(spdlog::level::debug);
    spdlog::set_default_logger(logger);
  }
  ~LogCapture() { spdlog::set_default_logger(old); }
  std::string Text() const { return oss.str(); }
};

// the shared clock pinned to a day (JailTest's idiom)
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

uint64_t NowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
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

// both players at the counter, the host hosting the shop and both games
// reporting it loaded, Belethor loaded from his placement; returns the
// grant's epoch
uint32_t Enter(PartOne& p)
{
  p.worldState.npcSettings["Skyrim.esm"].spawnInInterior = true;
  p.worldState.npcEnabled = true;
  DoConnect(p, 0);
  p.CreateActor(kHostActor, kCounter, 0, kShop);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  p.CreateActor(kGuestActor, kCounter, 0, kShop);
  p.SetUserActor(1, kGuestActor);
  for (uint32_t id : { kHostActor, kGuestActor }) {
    auto& actor = p.worldState.GetFormAt<MpActor>(id);
    actor.SetPos(kCounter);
    actor.ForceSubscriptionsUpdate();
  }
  const auto past = NowMs() + skymp::rules::host_grace_ms() + 2'000;
  p.TickCellHosts(past);
  Loaded(p, 0, kShop);
  p.TickCellHosts(past);
  Loaded(p, 1, kShop);
  REQUIRE(p.GetCellHost(kShop).hosted);
  REQUIRE(p.GetCellHost(kShop).player == kHostActor);
  const auto& merchant = p.worldState.LookupFormById(kBelethor);
  REQUIRE(merchant);
  REQUIRE(merchant->AsActor());
  p.Messages().clear();
  return p.GetCellHost(kShop).epoch;
}

void Leave(PartOne& p)
{
  DoDisconnect(p, 0);
  DoDisconnect(p, 1);
  p.DestroyActor(kHostActor);
  p.DestroyActor(kGuestActor);
}

MpActor& Actor(PartOne& p, uint32_t id)
{
  return p.worldState.GetFormAt<MpActor>(id);
}

MpObjectReference& Ref(PartOne& p, uint32_t id)
{
  const auto& form = p.worldState.LookupFormById(id);
  REQUIRE(form);
  REQUIRE(form->AsObjectReference());
  return *form->AsObjectReference();
}

// `user`'s game opens its barter with `merchant`: the hold of `target`
void Barter(PartOne& p, Networking::UserId user, uint32_t target = kChest,
            uint32_t merchant = kBelethor)
{
  DoMessage(p, user,
            nlohmann::json{ { "t", MsgType::Activate },
                            { "data",
                              { { "caster", 0x14 },
                                { "target", target },
                                { "isSecondActivation", false },
                                { "merchant", merchant } } } });
}

// `user`'s game closes its barter: the container's plain second activation
void Close(PartOne& p, Networking::UserId user, uint32_t target = kChest)
{
  DoMessage(p, user,
            nlohmann::json{ { "t", MsgType::Activate },
                            { "data",
                              { { "caster", 0x14 },
                                { "target", target },
                                { "isSecondActivation", true } } } });
}

// `user`'s game reports its engine's reset of the chest: ObjectReference.Reset
// on it, with its whole contents (`landed`, the restock at a barter's open)
// when `rows` is set, without them (the cell's reset pass) otherwise
void ReportReset(PartOne& p, Networking::UserId user, uint32_t epoch,
                 const std::vector<std::pair<uint32_t, int32_t>>* rows)
{
  ScriptCallMessage msg;
  msg.epoch = epoch;
  msg.selfId = kChest;
  msg.cls = "ObjectReference";
  msg.fn = "Reset";
  msg.args = { Arg{} };
  msg.caller = "BarterRestock";
  msg.handler = "Reset";
  msg.latent = true;
  if (rows) {
    std::vector<ScriptCallMessage::Landing> landed;
    for (const auto& [item, count] : *rows) {
      ScriptCallMessage::Landing landing;
      landing.item = item;
      landing.count = count;
      landed.push_back(landing);
    }
    msg.landed = landed;
  }
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnScriptCall(raw, msg);
}

void Restock(PartOne& p, Networking::UserId user, uint32_t epoch,
             const std::vector<std::pair<uint32_t, int32_t>>& rows)
{
  ReportReset(p, user, epoch, &rows);
}

void ResetPass(PartOne& p, Networking::UserId user, uint32_t epoch)
{
  ReportReset(p, user, epoch, nullptr);
}

bool SentTo(PartOne& p, Networking::UserId user, MsgType type)
{
  return std::any_of(
    p.Messages().begin(), p.Messages().end(),
    [&](PartOne::Message& m) { return m.userId == user && m.j["t"] == type; });
}

bool PropertySent(PartOne& p, MpObjectReference& ref, const char* name)
{
  return std::any_of(p.Messages().begin(), p.Messages().end(),
                     [&](PartOne::Message& m) {
                       return m.j["t"] == MsgType::UpdateProperty &&
                         m.j["idx"] == ref.GetIdx() && m.j["propName"] == name;
                     });
}

// the property `name` of `ref` as `user` heard it last, empty for none
std::string HeardProperty(PartOne& p, Networking::UserId user,
                          MpObjectReference& ref, const char* name)
{
  std::string heard;
  for (auto& m : p.Messages()) {
    if (m.userId == user && m.j["t"] == MsgType::UpdateProperty &&
        m.j["idx"] == ref.GetIdx() && m.j["propName"] == name) {
      heard = m.j["dataDump"].get<std::string>();
    }
  }
  return heard;
}

// the record's restock day as the database keeps it, -1 for none
int64_t RecordedDay(MpObjectReference& ref)
{
  const auto j = MpChangeForm::ToJson(ref.GetChangeForm());
  return j.contains("vendorResetDay") ? j["vendorResetDay"].get<int64_t>()
                                      : -1;
}

// a reference's reach as the server judges an activation (ActionListener's
// ActivationTargetSize, wire-rules activation): the pick, the body's slack
// and the base's bounds' farthest point
float Reach(PartOne& p, MpObjectReference& ref)
{
  auto& browser = p.GetEspm().GetBrowser();
  const auto bounds = espm::GetObjectBounds(
    browser.LookupById(ref.GetBaseId()).rec, p.worldState.GetEspmCache());
  REQUIRE(bounds.has_value());
  return skymp::rules::activation_within_reach(0.f,
                                               espm::BoundsRadius(*bounds))
    .bound;
}
}

TEST_CASE("A merchant's barter holds his chest for the barterer and opens no "
          "container menu",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  auto& chest = Ref(p, kChest);
  auto& guest = Actor(p, kGuestActor);
  p.Messages().clear();

  LogCapture log;
  Barter(p, 1);
  INFO(log.Text());
  REQUIRE(chest.IsContainerOccupant(&guest));
  // the barter's own menu is open: no container menu, no open state, no
  // contents sent
  REQUIRE_FALSE(chest.IsOpen());
  REQUIRE_FALSE(SentTo(p, 1, MsgType::OpenContainer));
  REQUIRE_FALSE(PropertySent(p, chest, "isOpen"));
  REQUIRE_FALSE(PropertySent(p, chest, "inventory"));
  REQUIRE(log.Text().find("[verb:barter]") != std::string::npos);

  Leave(p);
}

TEST_CASE("A barter naming a container none of the merchant's factions names "
          "takes no hold",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  auto& drawers = Ref(p, kDrawers);
  auto& guest = Actor(p, kGuestActor);

  LogCapture log;
  Barter(p, 1, kDrawers);
  INFO(log.Text());
  REQUIRE_FALSE(drawers.IsContainerOccupant(&guest));
  REQUIRE_FALSE(SentTo(p, 1, MsgType::OpenContainer));
  REQUIRE(log.Text().find("E_BARTER_NOT_MERCHANT") != std::string::npos);

  Leave(p);
}

TEST_CASE("A barter from beyond the merchant's reach takes no hold, though "
          "the chest stands within the barterer's",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  auto& chest = Ref(p, kChest);
  auto& belethor = Ref(p, kBelethor);
  auto& guest = Actor(p, kGuestActor);

  // on the line from Belethor through his chest, past the chest: within
  // the chest's reach, beyond his
  const NiPoint3 away = chest.GetPos() - belethor.GetPos();
  const float apart = away.Length();
  REQUIRE(apart > 0.f);
  const float fromChest = Reach(p, chest) - 8.f;
  const NiPoint3 spot = chest.GetPos() + away * (fromChest / apart);
  CAPTURE(apart, fromChest, Reach(p, belethor));
  REQUIRE((spot - belethor.GetPos()).Length() > Reach(p, belethor));
  guest.SetPos(spot);

  LogCapture log;
  Barter(p, 1);
  INFO(log.Text());
  REQUIRE_FALSE(chest.IsContainerOccupant(&guest));
  REQUIRE_FALSE(SentTo(p, 1, MsgType::OpenContainer));
  REQUIRE(log.Text().find("E_BARTER_REACH") != std::string::npos);

  Leave(p);
}

TEST_CASE("A barter of a chest another player holds is refused while the "
          "holder keeps it",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  auto& chest = Ref(p, kChest);
  auto& host = Actor(p, kHostActor);
  auto& guest = Actor(p, kGuestActor);

  Barter(p, 0);
  REQUIRE(chest.IsContainerOccupant(&host));
  LogCapture log;
  Barter(p, 1);
  INFO(log.Text());
  REQUIRE_FALSE(chest.IsContainerOccupant(&guest));
  REQUIRE(chest.IsContainerOccupant(&host));
  REQUIRE(log.Text().find("[verb:barter] E_CONTAINER_BUSY") !=
          std::string::npos);

  Leave(p);
}

TEST_CASE("The barter's close releases the chest and the next barter holds "
          "it",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  auto& chest = Ref(p, kChest);
  auto& host = Actor(p, kHostActor);
  auto& guest = Actor(p, kGuestActor);

  Barter(p, 1);
  REQUIRE(chest.IsContainerOccupant(&guest));
  Close(p, 1);
  REQUIRE_FALSE(chest.IsContainerOccupant(&guest));

  p.Messages().clear();
  Barter(p, 0);
  REQUIRE(chest.IsContainerOccupant(&host));
  REQUIRE_FALSE(SentTo(p, 0, MsgType::OpenContainer));
  REQUIRE_FALSE(chest.IsOpen());

  Leave(p);
}

TEST_CASE("The holder's reset with the chest's contents records them and "
          "the day, and every game hears both",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 4.5f);
  Enter(p);
  auto& chest = Ref(p, kChest);
  Barter(p, 1);
  p.Messages().clear();

  LogCapture log;
  Restock(p, 1, 0, { { kArrows, 20 }, { kGold, 750 } });
  INFO(log.Text());
  // exactly the holder's engine's restock
  REQUIRE(chest.GetInventory().entries.size() == 2);
  REQUIRE(chest.GetInventory().GetItemCount(kArrows) == 20);
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == 750);
  REQUIRE(RecordedDay(chest) == 4);
  const std::string rows = chest.GetInventory().ToJson().dump();
  for (const Networking::UserId user :
       { Networking::UserId{ 0 }, Networking::UserId{ 1 } }) {
    REQUIRE(HeardProperty(p, user, chest, "inventory") == rows);
    REQUIRE(HeardProperty(p, user, chest, "vendorResetDay") == "4");
  }

  Leave(p);
}

TEST_CASE("A second restock the same day leaves the first's record, and the "
          "next day's is recorded",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 4.5f);
  Enter(p);
  auto& chest = Ref(p, kChest);
  Barter(p, 1);

  Restock(p, 1, 0, { { kArrows, 20 }, { kGold, 750 } });
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == 750);
  REQUIRE(RecordedDay(chest) == 4);

  // the same day: the record stands
  clock.Set(4.9f);
  LogCapture log;
  Restock(p, 1, 0, { { kGold, 300 } });
  INFO(log.Text());
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == 750);
  REQUIRE(chest.GetInventory().GetItemCount(kArrows) == 20);
  REQUIRE(RecordedDay(chest) == 4);

  // the next day: the new restock is the record
  clock.Set(5.1f);
  Restock(p, 1, 0, { { kGold, 300 } });
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == 300);
  REQUIRE(chest.GetInventory().GetItemCount(kArrows) == 0);
  REQUIRE(RecordedDay(chest) == 5);

  Leave(p);
}

TEST_CASE("The cell's host's reset of a chest a barter holds is refused, its "
          "holder's alone",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 4.5f);
  const uint32_t epoch = Enter(p);
  auto& chest = Ref(p, kChest);
  Barter(p, 1);
  const std::string before = chest.GetInventory().ToJson().dump();

  LogCapture log;
  Restock(p, 0, epoch, { { kGold, 5 } });
  INFO(log.Text());
  REQUIRE(chest.GetInventory().GetItemCount(kGold) != 5);
  REQUIRE(RecordedDay(chest) == -1);
  REQUIRE(log.Text().find("holds it, not the reporter") != std::string::npos);
  // its reset pass's, without contents, the same
  ResetPass(p, 0, epoch);
  REQUIRE(chest.GetInventory().ToJson().dump() == before);

  Leave(p);
}

TEST_CASE("A game that loads the chest after its restock hears its restock "
          "day in the create word",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 4.5f);
  Enter(p);
  auto& chest = Ref(p, kChest);
  Barter(p, 1);
  Restock(p, 1, 0, { { kArrows, 20 }, { kGold, 750 } });
  REQUIRE(RecordedDay(chest) == 4);

  DoConnect(p, 2);
  p.Messages().clear();
  p.CreateActor(kLaterActor, kCounter, 0, kShop);
  p.SetUserActor(2, kLaterActor);
  Actor(p, kLaterActor).ForceSubscriptionsUpdate();
  const auto later = std::find_if(
    p.Messages().begin(), p.Messages().end(), [&](PartOne::Message& m) {
      return m.userId == 2 && m.j["t"] == MsgType::CreateActor &&
        m.j.contains("idx") && m.j["idx"] == chest.GetIdx();
    });
  REQUIRE(later != p.Messages().end());
  REQUIRE(later->j["props"].contains("vendorResetDay"));
  REQUIRE(later->j["props"]["vendorResetDay"] == 4);
  REQUIRE(later->j["props"]["inventory"] == chest.GetInventory().ToJson());
  p.DestroyActor(kLaterActor);
  DoDisconnect(p, 2);

  Leave(p);
}

TEST_CASE("The change form keeps a container's restock day, and an older "
          "record reads none",
          "[Barter]")
{
  simdjson::dom::parser parser;
  // the record as the database keeps it
  nlohmann::json saved = MpChangeForm::ToJson(MpChangeForm());
  REQUIRE(!saved.contains("vendorResetDay"));
  saved["vendorResetDay"] = 4;
  const std::string dump = saved.dump();
  auto element = parser.parse(dump).value();
  const nlohmann::json read =
    MpChangeForm::ToJson(MpChangeForm::JsonToChangeForm(element));
  REQUIRE(read.contains("vendorResetDay"));
  REQUIRE(read["vendorResetDay"] == 4);

  // an older record, without it, reads none
  const std::string olderDump = MpChangeForm::ToJson(MpChangeForm()).dump();
  auto olderElement = parser.parse(olderDump).value();
  REQUIRE(!MpChangeForm::ToJson(MpChangeForm::JsonToChangeForm(olderElement))
             .contains("vendorResetDay"));
}

// A far chest travels with its merchant, and a barter's move is judged by its
// merchant (ADR-063). Skyrim.esm: the Bannered Mare 0x1605e and Hulda 0x1a66e
// at (336, -416, 64) there (NPC_ 0x13ba3), one of whose factions,
// WhiterunBanneredMareFaction 0x9e1b4, names Belethor's chest 0x9caf9 in his
// shop 0x165b3 by VENC: a merchant's chest in another cell than the merchant
namespace {
constexpr uint32_t kInn = 0x1605e;
constexpr uint32_t kHulda = 0x1a66e;
constexpr uint32_t kInnPlayer = 0xff000e94;
// the Temple's torch room (ReferenceResetTest's), an interior with no
// merchant
constexpr uint32_t kTorchCell = 0x56c1b;
// by Hulda at her counter, within her reach
const NiPoint3 kHuldasCounter = { 336.f, -300.f, 64.f };

Inventory GoldRows(uint32_t count)
{
  Inventory rows;
  rows.AddItems({ Inventory::Entry(kGold, count) });
  return rows;
}

// Belethor's chest with a restock recorded: `count` gold on `day`
MpObjectReference& RecordedChest(PartOne& p, uint32_t count, uint32_t day)
{
  p.worldState.npcSettings["Skyrim.esm"].spawnInInterior = true;
  p.worldState.npcEnabled = true;
  auto& chest = Ref(p, kChest);
  chest.RecordRestock(GoldRows(count), day);
  return chest;
}

// user `user`'s player at Hulda's counter, Hulda loaded
MpActor& AtHulda(PartOne& p, Networking::UserId user, uint32_t id)
{
  p.worldState.npcSettings["Skyrim.esm"].spawnInInterior = true;
  p.worldState.npcEnabled = true;
  DoConnect(p, user);
  p.CreateActor(id, kHuldasCounter, 0, kInn);
  p.SetUserActor(user, id);
  const auto& hulda = p.worldState.LookupFormById(kHulda);
  REQUIRE(hulda);
  REQUIRE(hulda->AsActor());
  return Actor(p, id);
}

void LeaveInn(PartOne& p, Networking::UserId user, uint32_t id)
{
  DoDisconnect(p, user);
  p.DestroyActor(id);
}

bool Listens(MpObjectReference& ref, MpActor& actor)
{
  const auto& listeners = ref.GetActorListeners();
  return std::find(listeners.begin(), listeners.end(), &actor) !=
    listeners.end();
}

size_t WordsTo(PartOne& p, Networking::UserId user, MpObjectReference& ref,
               MsgType type)
{
  return static_cast<size_t>(std::count_if(
    p.Messages().begin(), p.Messages().end(), [&](PartOne::Message& m) {
      return m.userId == user && m.j["t"] == type && m.j.contains("idx") &&
        m.j["idx"] == ref.GetIdx();
    }));
}

const PartOne::Message* CreateWordTo(PartOne& p, Networking::UserId user,
                                     MpObjectReference& ref)
{
  for (auto& m : p.Messages()) {
    if (m.userId == user && m.j["t"] == MsgType::CreateActor &&
        m.j.contains("idx") && m.j["idx"] == ref.GetIdx()) {
      return &m;
    }
  }
  return nullptr;
}

// `user`'s game reports its take of `count` gold from Belethor's chest
void TakeGold(PartOne& p, Networking::UserId user, uint32_t count)
{
  DoMessage(p, user,
            nlohmann::json{ { "t", MsgType::TakeItem },
                            { "baseId", kGold },
                            { "count", count },
                            { "target", kChest } });
  p.Tick();
}
}

TEST_CASE("A player who sees a merchant whose chest stands in another cell "
          "hears the chest's record in its create word",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  auto& chest = RecordedChest(p, 100, 4);
  p.Messages().clear();

  LogCapture log;
  auto& player = AtHulda(p, 0, kInnPlayer);
  INFO(log.Text());
  const PartOne::Message* word = CreateWordTo(p, 0, chest);
  REQUIRE(word != nullptr);
  REQUIRE(word->j["props"]["vendorResetDay"] == 4);
  REQUIRE(word->j["props"]["inventory"] == chest.GetInventory().ToJson());
  REQUIRE(Listens(chest, player));

  LeaveInn(p, 0, kInnPlayer);
}

TEST_CASE("A restock recorded after a player sees the merchant reaches that "
          "player",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  auto& chest = RecordedChest(p, 100, 4);
  AtHulda(p, 0, kInnPlayer);
  p.Messages().clear();

  chest.RecordRestock(GoldRows(250), 5);
  REQUIRE(HeardProperty(p, 0, chest, "vendorResetDay") == "5");
  REQUIRE(HeardProperty(p, 0, chest, "inventory") ==
          chest.GetInventory().ToJson().dump());

  LeaveInn(p, 0, kInnPlayer);
}

TEST_CASE("The far chest's subscription ends with its merchant's",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  auto& chest = RecordedChest(p, 100, 4);
  auto& player = AtHulda(p, 0, kInnPlayer);
  REQUIRE(Listens(chest, player));
  p.Messages().clear();

  // the player walks out into a cell no merchant of the chest stands in
  player.SetCellOrWorld(
    FormDesc::FromFormId(kTorchCell, p.worldState.espmFiles));
  REQUIRE_FALSE(Listens(chest, player));
  REQUIRE(WordsTo(p, 0, chest, MsgType::DestroyActor) == 1);

  LeaveInn(p, 0, kInnPlayer);
}

TEST_CASE("A barterer at the merchant's counter takes from his chest in "
          "another cell, and the take is recorded",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  auto& chest = RecordedChest(p, 100, 4);
  auto& player = AtHulda(p, 0, kInnPlayer);
  Barter(p, 0, kChest, kHulda);
  REQUIRE(chest.IsContainerOccupant(&player));
  const uint32_t had = player.GetInventory().GetItemCount(kGold);

  LogCapture log;
  TakeGold(p, 0, 10);
  INFO(log.Text());
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == 90);
  REQUIRE(player.GetInventory().GetItemCount(kGold) == had + 10);

  LeaveInn(p, 0, kInnPlayer);
}

TEST_CASE("A barterer gone beyond the merchant's reach takes nothing, though "
          "the chest stands within its own",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  auto& chest = Ref(p, kChest);
  auto& belethor = Ref(p, kBelethor);
  auto& guest = Actor(p, kGuestActor);
  chest.RecordRestock(GoldRows(100), 4);
  Barter(p, 1);
  REQUIRE(chest.IsContainerOccupant(&guest));

  // past the chest on the line from Belethor through it: within the chest's
  // reach, beyond his
  const NiPoint3 away = chest.GetPos() - belethor.GetPos();
  const float apart = away.Length();
  REQUIRE(apart > 0.f);
  const NiPoint3 spot =
    chest.GetPos() + away * ((Reach(p, chest) - 8.f) / apart);
  REQUIRE((spot - belethor.GetPos()).Length() > Reach(p, belethor));
  guest.SetPos(spot);

  LogCapture log;
  TakeGold(p, 1, 10);
  INFO(log.Text());
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == 100);
  REQUIRE(log.Text().find("E_CONTAINER_REACH") != std::string::npos);

  Leave(p);
}

TEST_CASE("A merchant whose chest stands in the player's cell sends no "
          "second create word of it",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  auto& chest = RecordedChest(p, 100, 4);
  p.Messages().clear();

  DoConnect(p, 0);
  p.CreateActor(kHostActor, kCounter, 0, kShop);
  p.SetUserActor(0, kHostActor);
  const auto& belethor = p.worldState.LookupFormById(kBelethor);
  REQUIRE(belethor);
  REQUIRE(belethor->AsActor());
  REQUIRE(Listens(chest, Actor(p, kHostActor)));
  REQUIRE(WordsTo(p, 0, chest, MsgType::CreateActor) == 1);

  LeaveInn(p, 0, kHostActor);
}

TEST_CASE("A take from a merchant's far chest with no barter's hold is "
          "refused as before",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  auto& chest = RecordedChest(p, 100, 4);
  auto& player = AtHulda(p, 0, kInnPlayer);
  REQUIRE_FALSE(chest.IsContainerOccupant(&player));

  LogCapture log;
  TakeGold(p, 0, 10);
  INFO(log.Text());
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == 100);
  REQUIRE(log.Text().find("E_CONTAINER_CELL") != std::string::npos);

  LeaveInn(p, 0, kInnPlayer);
}

TEST_CASE("The cell's host's reset of a merchant chest nobody holds records "
          "its contents once a day",
          "[Barter][espm]")
{
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 4.5f);
  const uint32_t epoch = Enter(p);
  auto& chest = Ref(p, kChest);
  REQUIRE(chest.GetContainerHolder() == nullptr);

  LogCapture log;
  Restock(p, 0, epoch, { { kArrows, 20 }, { kGold, 750 } });
  INFO(log.Text());
  REQUIRE(chest.GetInventory().entries.size() == 2);
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == 750);
  REQUIRE(RecordedDay(chest) == 4);

  // the same day: the record stands
  clock.Set(4.9f);
  Restock(p, 0, epoch, { { kGold, 300 } });
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == 750);
  REQUIRE(RecordedDay(chest) == 4);

  // the next day, at the same grant: a merchant's chest is judged by its day
  clock.Set(5.1f);
  Restock(p, 0, epoch, { { kGold, 300 } });
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == 300);
  REQUIRE(chest.GetInventory().GetItemCount(kArrows) == 0);
  REQUIRE(RecordedDay(chest) == 5);

  Leave(p);
}

// A restart: the save's loader keeps a game-file reference's record for its
// later load, so the restock day is read from that record while the chest
// stands unloaded, and the load attaches the chest with its contents and day
TEST_CASE("A restarted server answers a chest's restock day from its saved "
          "record before anything loads the chest",
          "[Barter][espm]")
{
  MpChangeForm saved;
  {
    PartOne& p = GetPartOne();
    PinnedClock clock(p, 4.5f);
    Enter(p);
    auto& chest = Ref(p, kChest);
    Barter(p, 1);
    Restock(p, 1, 0, { { kArrows, 20 }, { kGold, 750 } });
    saved = chest.GetChangeForm();
    REQUIRE(saved.vendorResetDay == 4u);
    Leave(p);
  }
  // the restarted server reads the save as at start
  auto storage = MakeSaveStorageFile();
  UpsertSync(*storage, { saved });
  PartOne& p = GetPartOne();
  p.AttachSaveStorage(storage);
  REQUIRE_FALSE(p.worldState.LookupFormByIdNoLoad(kChest));

  REQUIRE(p.worldState.RecordedVendorResetDay(kChest) == 4u);
  // the read loaded nothing
  REQUIRE_FALSE(p.worldState.LookupFormByIdNoLoad(kChest));

  // the chest a load attaches holds the record's contents and day
  auto& chest = Ref(p, kChest);
  REQUIRE(chest.GetVendorResetDay() == 4u);
  REQUIRE(chest.GetInventory().entries.size() == 2);
  REQUIRE(chest.GetInventory().GetItemCount(kArrows) == 20);
  REQUIRE(chest.GetInventory().GetItemCount(kGold) == 750);
  REQUIRE(p.worldState.RecordedVendorResetDay(kChest) == 4u);
}

TEST_CASE("A loaded chest answers its restock day, and a container never "
          "restocked or a reference the server holds no record of answers "
          "none",
          "[Barter][espm]")
{
  {
    // a fresh world: the chest neither loaded nor saved
    PartOne& p = GetPartOne();
    REQUIRE_FALSE(p.worldState.RecordedVendorResetDay(kChest));
    REQUIRE_FALSE(p.worldState.LookupFormByIdNoLoad(kChest));
  }
  PartOne& p = GetPartOne();
  PinnedClock clock(p, 4.5f);
  Enter(p);
  Barter(p, 1);
  Restock(p, 1, 0, { { kArrows, 20 }, { kGold, 750 } });
  REQUIRE(p.worldState.RecordedVendorResetDay(kChest) == 4u);
  Ref(p, kDrawers);
  REQUIRE_FALSE(p.worldState.RecordedVendorResetDay(kDrawers));
  REQUIRE_FALSE(p.worldState.RecordedVendorResetDay(kBelethor));

  Leave(p);
}
