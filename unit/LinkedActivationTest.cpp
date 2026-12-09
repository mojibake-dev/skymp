#include "ActionListener.h"
#include "Messages.h"
#include "TestUtils.hpp"
#include "wire_bridge_cxx/rules.h"
#include <catch2/catch_all.hpp>
#include <chrono>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>
#include <sstream>

PartOne& GetPartOne();

// ADR-068: a trap trigger's firing is its
// presser's owner's, so the server takes the trigger's own activation and
// its first links from the cell's host as before and from a game with the
// cell loaded one of whose actors (its player, or an actor it simulates)
// stands within the trigger's activation reach plus the firing's slack
// (wire-rules trigger_entry's firing_source); the earlier player-only
// read retired into it. The stage is TrapRelayTest's: Bleak Falls Temple
// 0x371de, the plate 0x567f2 at (8589, -5338, -2054) and the spike wall
// 0x54b15 its activation parent names (unit/ActivateParentTest), the trigger
// box 0x86018 (TrapTriggerBox, its own VMAD playerOnlyTrigger true) at
// (8211.7, -6621.7, -2112.0) and the swinging blade 0x3ac33 at (6464, -7168,
// -2304) whose XAPR names it, the portcullis 0x3b9f1 at (4992, -1408, -768),
// some five thousand units off the plate, whose XAPR names the puzzle marker
// 0x3e728 the server never loads, and the draugr 0x380b3 at (8657, -5215,
// -2055) beside the plate (Skyrim.esm).
namespace {
constexpr uint32_t kHostActor = 0xff000ff1;
constexpr uint32_t kGuestActor = 0xff000ff2;
constexpr uint32_t kTemple = 0x371de;
constexpr uint32_t kPlate = 0x567f2;
constexpr uint32_t kWall = 0x54b15;
constexpr uint32_t kBox = 0x86018;
constexpr uint32_t kBlade = 0x3ac33;
constexpr uint32_t kPortcullis = 0x3b9f1;
constexpr uint32_t kMarker = 0x3e728;
constexpr uint32_t kDraugr = 0x380b3;
const NiPoint3 kByThePlate{ 8589.f, -5438.f, -2054.f };
const NiPoint3 kByTheBox{ 8211.7f, -6571.7f, -2112.f };
const NiPoint3 kByTheBlade{ 6464.f, -7068.f, -2304.f };
const NiPoint3 kByThePortcullis{ 4992.f, -1508.f, -768.f };

uint64_t NowMs()
{
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch())
      .count());
}

// `user`'s game reports `cell` loaded
void Loaded(PartOne& p, Networking::UserId user, uint32_t cell)
{
  RawMessageData raw;
  raw.userId = user;
  CellLoadedMessage loaded;
  loaded.cell = cell;
  loaded.loaded = true;
  p.GetActionListener().OnCellLoaded(raw, loaded);
}

// `user` hosts `cell` (TrapRelayTest's shape): any earlier host's grace
// passes first, then the loaded report grants the cell
void Host(PartOne& p, Networking::UserId user, uint32_t cell)
{
  const auto past = NowMs() + skymp::rules::host_grace_ms() + 2'000;
  p.TickCellHosts(past);
  Loaded(p, user, cell);
  p.TickCellHosts(past);
}

// one actor at `pos`, the loaded references around it subscribed
void Place(PartOne& p, uint32_t id, const NiPoint3& pos)
{
  auto& actor = p.worldState.GetFormAt<MpActor>(id);
  actor.SetPos(pos);
  actor.ForceSubscriptionsUpdate();
}

// both players by the plate, the host's game hosting the temple; the
// guest's game has not reported it loaded
void Enter(PartOne& p)
{
  DoConnect(p, 0);
  p.CreateActor(kHostActor, kByThePlate, 0, kTemple);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  p.CreateActor(kGuestActor, kByThePlate, 0, kTemple);
  p.SetUserActor(1, kGuestActor);
  // the triggers and the targets loaded (the targets' activation parents
  // fill the table at Init)
  for (uint32_t id : { kPlate, kWall, kBox, kBlade, kPortcullis }) {
    p.worldState.GetFormAt<MpObjectReference>(id);
  }
  Place(p, kHostActor, kByThePlate);
  Place(p, kGuestActor, kByThePlate);
  Host(p, 0, kTemple);
  p.Messages().clear();
}

void Leave(PartOne& p)
{
  DoDisconnect(p, 0);
  DoDisconnect(p, 1);
  p.DestroyActor(kHostActor);
  p.DestroyActor(kGuestActor);
}

// a game's report of its engine's activation of `target` by `caster`
// (activationService): a linked pair, or a trigger's own activation when
// the two are the same
void Activation(PartOne& p, Networking::UserId user, uint32_t caster,
                uint32_t target)
{
  ActivateMessage msg;
  msg.data.caster = caster;
  msg.data.target = target;
  msg.data.isSecondActivation = false;
  RawMessageData raw;
  raw.userId = user;
  p.GetActionListener().OnActivate(raw, msg);
}

std::vector<RelayedActivationMessage> RelayedTo(PartOne& p,
                                                Networking::UserId user)
{
  std::vector<RelayedActivationMessage> out;
  for (auto& m : p.Messages()) {
    auto typed = dynamic_cast<RelayedActivationMessage*>(m.message.get());
    if (m.userId == user && typed) {
      out.push_back(*typed);
    }
  }
  return out;
}

// the default logger's lines at info and above while the guard lives
// (TrapRelayTest's shape), restored at its end
struct LogCapture
{
  std::shared_ptr<spdlog::logger> old = spdlog::default_logger();
  std::ostringstream oss;
  LogCapture()
  {
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(oss);
    auto logger =
      std::make_shared<spdlog::logger>("linked-activation-test", sink);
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

TEST_CASE("A guest's firing in the host's cell is taken from its game with "
          "the cell loaded and relayed to the host",
          "[Traps][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);

  // the guest's game has not reported the temple loaded: neither the host
  // nor a loader
  {
    LogCapture log;
    Activation(p, 1, kPlate, kWall);
    REQUIRE(log.Count("[verb:traps] E_TRAP_NOT_HOST: ff000ff2 reports 567f2 "
                      "activating 54b15 in cell 371de, which it neither "
                      "hosts nor has loaded") == 1);
  }
  REQUIRE(RelayedTo(p, 0).empty());
  REQUIRE(RelayedTo(p, 1).empty());

  // it reports the temple loaded and presses the plate: the root is taken
  // from it and relayed to the host, whose engine plays it
  Loaded(p, 1, kTemple);
  REQUIRE(p.GetCellHost(kTemple).player == kHostActor);
  {
    LogCapture log;
    Activation(p, 1, kPlate, kWall);
    REQUIRE(log.Count("[verb:traps] 567f2 activates 54b15 in cell 371de "
                      "(ff000ff2 reports with the cell loaded, its firing): "
                      "relayed to 1 game(s)") == 1);
    REQUIRE(log.Count("E_TRAP_") == 0);
  }
  REQUIRE(RelayedTo(p, 0).size() == 1);
  REQUIRE(RelayedTo(p, 0)[0].target == kWall);
  REQUIRE(RelayedTo(p, 0)[0].caster == kPlate);
  REQUIRE(RelayedTo(p, 1).empty());

  // the player-only box the same way, its blade some 1,800 units off it:
  // the reach is the box's, its presser's owner's word (the player-only read
  // retired into the rule)
  Place(p, kGuestActor, kByTheBox);
  Place(p, kHostActor, kByTheBlade);
  p.Messages().clear();
  {
    LogCapture log;
    Activation(p, 1, kBox, kBlade);
    REQUIRE(log.Count("[verb:traps] 86018 activates 3ac33 in cell 371de "
                      "(ff000ff2 reports with the cell loaded, its firing): "
                      "relayed to 1 game(s)") == 1);
    REQUIRE(log.Count("E_TRAP_") == 0);
  }
  REQUIRE(RelayedTo(p, 0).size() == 1);
  REQUIRE(RelayedTo(p, 0)[0].target == kBlade);
  REQUIRE(RelayedTo(p, 0)[0].caster == kBox);

  // a loader's unlinked pair is the link's refusal (the plate is no
  // activation parent of the portcullis)
  Place(p, kGuestActor, kByThePlate);
  Place(p, kHostActor, kByThePlate);
  p.Messages().clear();
  {
    LogCapture log;
    Activation(p, 1, kPlate, kPortcullis);
    REQUIRE(log.Count("[verb:traps] E_TRAP_UNLINKED: ff000ff2 reports 567f2 "
                      "activating 3b9f1, whose activation parents do not "
                      "name it") == 1);
    REQUIRE(log.Count("E_TRAP_NOT_HOST") == 0);
    REQUIRE(log.Count("E_TRAP_FAR") == 0);
  }
  REQUIRE(RelayedTo(p, 0).empty());

  // the host's own report keeps its line and goes to the guest
  {
    LogCapture log;
    Activation(p, 0, kPlate, kWall);
    REQUIRE(log.Count("[verb:traps] 567f2 activates 54b15 in cell 371de (its "
                      "host ff000ff1 reports): relayed to 1 game(s)") == 1);
  }
  REQUIRE(RelayedTo(p, 1).size() == 1);
  REQUIRE(RelayedTo(p, 1)[0].caster == kPlate);
  Leave(p);
}

TEST_CASE("A loader none of whose actors stands by the trigger is refused "
          "E_TRAP_FAR, and an actor it simulates there counts",
          "[Traps][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  Loaded(p, 1, kTemple);
  auto& guest = p.worldState.GetFormAt<MpActor>(kGuestActor);

  // the guest's player across the temple, by the portcullis
  Place(p, kGuestActor, kByThePortcullis);
  p.Messages().clear();
  {
    LogCapture log;
    Activation(p, 1, kPlate, kWall);
    REQUIRE(log.Count("[verb:traps] E_TRAP_FAR: ff000ff2 reports 567f2 "
                      "activating 54b15 in cell 371de, its nearest actor ") ==
            1);
    REQUIRE(log.Count("activates 54b15") == 0);
  }
  REQUIRE(RelayedTo(p, 0).empty());

  // a caster the server never loads (the marker) stands nowhere it can
  // measure: a loader's word on it is refused, the host's taken
  {
    LogCapture log;
    Activation(p, 1, kMarker, kPortcullis);
    REQUIRE(log.Count("[verb:traps] E_TRAP_FAR: ff000ff2 reports 3e728 "
                      "activating 3b9f1 in cell 371de, none of its actors "
                      "stands where the trigger does") == 1);
  }
  REQUIRE(RelayedTo(p, 0).empty());
  Activation(p, 0, kMarker, kPortcullis);
  REQUIRE(RelayedTo(p, 1).size() == 1);
  REQUIRE(RelayedTo(p, 1)[0].caster == kMarker);

  // the guest claims the draugr by the plate (ADR-052, TrapRelayTest's
  // claim) and walks back across the temple: its game simulates the
  // draugr, which stands by the plate, so its press of the plate is the
  // presser's owner's
  p.worldState.npcEnabled = true;
  auto& draugr = p.worldState.GetFormAt<MpActor>(kDraugr);
  draugr.ForceSubscriptionsUpdate();
  guest.SetPos(draugr.GetPos() + NiPoint3{ 80.f, 0.f, 0.f });
  const auto setClaim = [&](bool on) {
    static uint8_t unparsed[] = { Networking::MinPacketId, '{', '}' };
    RawMessageData raw;
    raw.userId = 1;
    raw.unparsed = unparsed;
    raw.unparsedLength = sizeof(unparsed);
    ActorClaimMessage msg;
    msg.idx = draugr.GetIdx();
    msg.claim = on;
    p.GetActionListener().OnActorClaim(raw, msg);
  };
  setClaim(true);
  REQUIRE(p.worldState.HostOf(draugr) == &guest);
  Place(p, kGuestActor, kByThePortcullis);
  REQUIRE(p.worldState.HostOf(draugr) == &guest);
  p.Messages().clear();
  {
    LogCapture log;
    Activation(p, 1, kPlate, kWall);
    REQUIRE(log.Count("[verb:traps] 567f2 activates 54b15 in cell 371de "
                      "(ff000ff2 reports with the cell loaded, its firing): "
                      "relayed to 1 game(s)") == 1);
    REQUIRE(log.Count("E_TRAP_") == 0);
  }
  REQUIRE(RelayedTo(p, 0).size() == 1);
  REQUIRE(RelayedTo(p, 0)[0].target == kWall);

  // released, the draugr is the host's again: the guest's word is far
  setClaim(false);
  REQUIRE(p.worldState.HostOf(draugr) ==
          &p.worldState.GetFormAt<MpActor>(kHostActor));
  p.Messages().clear();
  {
    LogCapture log;
    Activation(p, 1, kPlate, kWall);
    REQUIRE(log.Count("[verb:traps] E_TRAP_FAR: ff000ff2 reports 567f2 "
                      "activating 54b15 in cell 371de, its nearest actor ") ==
            1);
  }
  REQUIRE(RelayedTo(p, 0).empty());
  Leave(p);
}

TEST_CASE("A trigger's own activation is noted from its firing's owner, the "
          "host or a loader by the trigger, and refused by name from "
          "another game",
          "[Traps][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  auto& plate = p.worldState.GetFormAt<MpObjectReference>(kPlate);
  const auto noted = [&] {
    const auto seen = p.GetActionListener().ActivationSeenNear(
      plate, plate.GetPos(), std::chrono::steady_clock::now());
    return seen.has_value() && seen->trap;
  };

  // the guest's game has not loaded the temple: dropped by name, nothing
  // noted
  {
    LogCapture log;
    Activation(p, 1, kPlate, kPlate);
    REQUIRE(log.Count("[verb:npc-fate] E_TRAP_NOT_HOST: ff000ff2 reports "
                      "trigger 567f2 firing itself in cell 371de, which it "
                      "neither hosts nor has loaded; dropped") == 1);
    REQUIRE(log.Count("fired itself") == 0);
  }
  REQUIRE_FALSE(noted());

  // loaded, but its player across the temple: far, nothing noted
  Loaded(p, 1, kTemple);
  Place(p, kGuestActor, kByThePortcullis);
  {
    LogCapture log;
    Activation(p, 1, kPlate, kPlate);
    REQUIRE(
      log.Count("[verb:npc-fate] E_TRAP_FAR: ff000ff2 reports trigger "
                "567f2 firing itself in cell 371de, its nearest actor ") == 1);
    REQUIRE(log.Count("fired itself") == 0);
  }
  REQUIRE_FALSE(noted());

  // by the plate: its press is its own firing, noted as a hazard death's
  // evidence
  Place(p, kGuestActor, kByThePlate);
  {
    LogCapture log;
    Activation(p, 1, kPlate, kPlate);
    REQUIRE(log.Count("[verb:npc-fate] trigger 567f2 fired itself in cell "
                      "371de (ff000ff2 reports with the cell loaded, its "
                      "firing): noted as a hazard death's evidence") == 1);
    REQUIRE(log.Count("E_TRAP_") == 0);
  }
  REQUIRE(noted());

  // the host's own report keeps its line; a firing is noted, never relayed
  {
    LogCapture log;
    Activation(p, 0, kPlate, kPlate);
    REQUIRE(log.Count("[verb:npc-fate] trigger 567f2 fired itself in cell "
                      "371de (its host ff000ff1 reports): noted as a hazard "
                      "death's evidence") == 1);
  }
  REQUIRE(RelayedTo(p, 0).empty());
  REQUIRE(RelayedTo(p, 1).empty());
  Leave(p);
}

// the ambush trigger defaultActivateSelfTRIG 0x38098 at (7921, -4613, -1795)
// and its ACHR child 0x380b3, whose XAPR names it (TrapRelayTest's): the
// relay's guest case. A guest's press of a trigger whose first
// link is an actor the host simulates goes to the host's game, whose engine
// wakes the actor, when the guest's game has the cell loaded and its player
// stands by the trigger; one across the temple is refused E_TRAP_FAR
TEST_CASE("A guest's firing whose first link is an actor the host simulates "
          "is relayed to the host from a loader by the trigger",
          "[Traps][espm]")
{
  constexpr uint32_t kAmbushTrigger = 0x38098;
  const NiPoint3 kByTheAmbush{ 7921.f, -4713.f, -1795.f };
  PartOne& p = GetPartOne();
  Enter(p);
  p.worldState.GetFormAt<MpObjectReference>(kAmbushTrigger);
  p.worldState.npcEnabled = true;
  auto& draugr = p.worldState.GetFormAt<MpActor>(kDraugr);
  REQUIRE(p.worldState.HostOf(draugr) ==
          &p.worldState.GetFormAt<MpActor>(kHostActor));
  Loaded(p, 1, kTemple);

  // the guest's player across the temple: far, nothing relayed
  Place(p, kGuestActor, kByThePortcullis);
  p.Messages().clear();
  {
    LogCapture log;
    REQUIRE_NOTHROW(Activation(p, 1, kAmbushTrigger, kDraugr));
    REQUIRE(log.Count("[verb:traps] E_TRAP_FAR: ff000ff2 reports 38098 "
                      "activating actor 380b3, its trigger in cell 371de, its "
                      "nearest actor ") == 1);
    REQUIRE(log.Count("relayed to it") == 0);
  }
  REQUIRE(RelayedTo(p, 0).empty());
  REQUIRE(RelayedTo(p, 1).empty());

  // by the trigger: its press is the presser's owner's, the waking goes to
  // the draugr's simulator, the host, alone
  Place(p, kGuestActor, kByTheAmbush);
  p.Messages().clear();
  {
    LogCapture log;
    REQUIRE_NOTHROW(Activation(p, 1, kAmbushTrigger, kDraugr));
    REQUIRE(log.Count("[verb:traps] ff000ff2 reports 38098 activating actor "
                      "380b3: its simulator ff000ff1 is another seat's, "
                      "relayed to it") == 1);
    REQUIRE(log.Count("E_TRAP_") == 0);
  }
  REQUIRE(RelayedTo(p, 0).size() == 1);
  REQUIRE(RelayedTo(p, 0)[0].target == kDraugr);
  REQUIRE(RelayedTo(p, 0)[0].caster == kAmbushTrigger);
  REQUIRE(RelayedTo(p, 1).empty());

  // the plate is no activation parent of the draugr: the XAPR check still
  // refuses a loader's pair by the plate
  Place(p, kGuestActor, kByThePlate);
  p.Messages().clear();
  {
    LogCapture log;
    REQUIRE_NOTHROW(Activation(p, 1, kPlate, kDraugr));
    REQUIRE(log.Count("[verb:traps] E_TRAP_UNLINKED: ff000ff2 reports 567f2 "
                      "activating actor 380b3, whose activation parents do "
                      "not name it") == 1);
  }
  REQUIRE(RelayedTo(p, 0).empty());
  Leave(p);
}

// Bleak Falls Temple's puzzle lever 0xaa8c3 (FURN 0xb7db4) carries
// defaultPillarPuzzleLever, whose doorOrDarts activates refActOnSuccess01,
// the portcullis 0x3b9f1 (through the marker 0x3e728, its activate parent),
// on a solved puzzle, or refActOnFailure01..04, the dart ports 0x39fdd,
// 0x3720f, 0x2ad49 and 0x2ad43, on a failed one. No XAPR names the lever:
// the engine fires those targets only from the script, on the game that
// runs it, which reports each activation. The portcullis is parent-only
// (XAPD 1), its parents the lever 0x6a9e2 and the marker. The scene's
// bandit 0x39fe1 pulls the lever on the host's game (as read in
// Skyrim.esm).
namespace {
constexpr uint32_t kPuzzleLever = 0xaa8c3;
constexpr uint32_t kPuzzleBandit = 0x39fe1;
constexpr uint32_t kDartPorts[] = { 0x39fdd, 0x3720f, 0x2ad49, 0x2ad43 };

// the gamemode's onActivate events, by the activated reference
class ActivationCounter : public PartOneListener
{
public:
  void OnConnect(Networking::UserId) override {}
  void OnDisconnect(Networking::UserId) override {}
  void OnCustomPacket(Networking::UserId,
                      const simdjson::dom::element&) override
  {
  }
  bool OnMpApiEvent(const GameModeEvent& event) override
  {
    if (event.GetName() == std::string("onActivate")) {
      auto args = nlohmann::json::parse(event.GetArgumentsJsonArray());
      ++activated[args[0].get<uint32_t>()];
    }
    return true;
  }

  std::map<uint32_t, uint32_t> activated;
};
}

TEST_CASE("A pull of Bleak Falls Temple's puzzle lever makes the server "
          "activate none of its script's targets, and the host's report of "
          "the script's activation of a dart port is a link it knows",
          "[Traps][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p);
  auto counter = std::make_shared<ActivationCounter>();
  p.AddListener(counter);
  p.worldState.npcSettings["Skyrim.esm"].spawnInInterior = true;
  p.worldState.npcEnabled = true;

  auto& lever = p.worldState.GetFormAt<MpObjectReference>(kPuzzleLever);
  for (uint32_t port : kDartPorts) {
    p.worldState.GetFormAt<MpObjectReference>(port);
  }
  auto& bandit = p.worldState.GetFormAt<MpActor>(kPuzzleBandit);
  bandit.SetPos(lever.GetPos() + NiPoint3{ 0.f, 40.f, 0.f });
  Place(p, kHostActor, lever.GetPos() + NiPoint3{ 60.f, 0.f, 0.f });
  Place(p, kGuestActor, lever.GetPos() + NiPoint3{ -60.f, 0.f, 0.f });

  // the host's game reports its bandit's pull: the lever's own XAPR
  // children are the server's to fire with it, and it has none; the
  // script's targets wait for the script's own activations
  constexpr bool kDefaultProcessingOnly = false;
  constexpr bool kSecondActivation = false;
  constexpr bool kReportedByHost = true;
  lever.Activate(bandit, kDefaultProcessingOnly, kSecondActivation,
                 kReportedByHost);
  REQUIRE_NOTHROW(p.Tick());
  REQUIRE(counter->activated[kPuzzleLever] == 1);
  REQUIRE(counter->activated[kPortcullis] == 0);
  for (uint32_t port : kDartPorts) {
    REQUIRE(counter->activated[port] == 0);
  }

  // the script's activation of a dart port on a failed pull, reported by
  // the host: a link the server knows, taken and activated once
  p.Messages().clear();
  {
    LogCapture log;
    REQUIRE_NOTHROW(Activation(p, 0, kPuzzleLever, kDartPorts[0]));
    REQUIRE(log.Count("[verb:traps] aa8c3 activates 39fdd in cell 371de (its "
                      "host ff000ff1 reports)") == 1);
    REQUIRE(log.Count("E_TRAP_") == 0);
  }
  REQUIRE(counter->activated[kDartPorts[0]] == 1);
  Leave(p);
}

// Ansilvund's puzzle lever 0xf13ad (ACTI 0xf13ac) carries another pillar
// lever script than Bleak Falls Temple's, its object properties
// refActOnFailure01 and refActOnFailure02 the dart ports 0xb726c and
// 0xb7271 its doorOrDarts activates on a failed pull, refActOnSuccess01 and
// puzzleDoorActivator both the portcullis 0x3d78d. No XAPR names the lever.
// All of them stand in the interior Ansilvund01 0x152c0 (Skyrim.esm).
namespace {
constexpr uint32_t kAnsilvund = 0x152c0;
constexpr uint32_t kAnsilvundLever = 0xf13ad;
constexpr uint32_t kAnsilvundDarts[] = { 0xb726c, 0xb7271 };
const NiPoint3 kByTheAnsilvundLever{ 1751.f, 2048.f, -911.f };
}

TEST_CASE("The host's report of another pillar lever script's activation "
          "of a dart port its object property names is a link the server "
          "knows",
          "[Traps][espm]")
{
  PartOne& p = GetPartOne();
  auto counter = std::make_shared<ActivationCounter>();
  p.AddListener(counter);
  DoConnect(p, 0);
  p.CreateActor(kHostActor, kByTheAnsilvundLever, 0, kAnsilvund);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  p.CreateActor(kGuestActor, kByTheAnsilvundLever, 0, kAnsilvund);
  p.SetUserActor(1, kGuestActor);
  p.worldState.GetFormAt<MpObjectReference>(kAnsilvundLever);
  for (uint32_t port : kAnsilvundDarts) {
    p.worldState.GetFormAt<MpObjectReference>(port);
  }
  Place(p, kHostActor, kByTheAnsilvundLever);
  Place(p, kGuestActor, kByTheAnsilvundLever);
  Host(p, 0, kAnsilvund);
  p.Messages().clear();

  {
    LogCapture log;
    REQUIRE_NOTHROW(Activation(p, 0, kAnsilvundLever, kAnsilvundDarts[1]));
    REQUIRE(log.Count("[verb:traps] f13ad activates b7271 in cell 152c0 "
                      "(its host ff000ff1 reports)") == 1);
    REQUIRE(log.Count("E_TRAP_") == 0);
  }
  REQUIRE(counter->activated[kAnsilvundDarts[1]] == 1);
  REQUIRE(counter->activated[kAnsilvundDarts[0]] == 0);
  Leave(p);
}

TEST_CASE("The host's report of its engine's activation of a parent-only "
          "reference through a script link is recorded and relayed, never "
          "refused by the player's parent-only rule",
          "[Traps][espm]")
{
  // the lever's script names the portcullis as refActOnSuccess01; the
  // portcullis is parent-only (XAPD 1) and its XAPR names the marker and the
  // lever 0x6a9e2, not the puzzle lever. The host's engine ran the activation
  // and its own checks, so the server's player-only parent rule refuses
  // nothing the host reports
  PartOne& p = GetPartOne();
  Enter(p);
  auto& lever = p.worldState.GetFormAt<MpObjectReference>(kPuzzleLever);
  Place(p, kHostActor, lever.GetPos() + NiPoint3{ 60.f, 0.f, 0.f });
  Place(p, kGuestActor, lever.GetPos() + NiPoint3{ -60.f, 0.f, 0.f });
  p.Messages().clear();
  {
    LogCapture log;
    REQUIRE_NOTHROW(Activation(p, 0, kPuzzleLever, kPortcullis));
    REQUIRE(log.Count("[verb:traps] aa8c3 activates 3b9f1 in cell 371de (its "
                      "host ff000ff1 reports)") == 1);
    REQUIRE(log.Count("E_TRAP_") == 0);
  }
  REQUIRE(RelayedTo(p, 1).size() == 1);
  REQUIRE(RelayedTo(p, 1)[0].target == kPortcullis);
  REQUIRE(RelayedTo(p, 1)[0].caster == kPuzzleLever);
  Leave(p);
}

// a script's own Activate of a reference its game owns is no linked pair of
// the game files: an iron vein (the ACTI reference 0x10d4c0, MineOreScript)
// activates the mining furniture its linked reference names (the FURN
// reference 0x10d4bf) when it is spent, and the furniture's activation
// parents name nothing. The furniture's script ran on the reporting host,
// its owner, so the server records and relays nothing of it
TEST_CASE("A host's report of its script's Activate of a linked furniture "
          "relays nothing: the furniture's activation parents do not name "
          "the vein",
          "[Traps][espm]")
{
  constexpr uint32_t kVein = 0x10d4c0;
  constexpr uint32_t kMiningFurniture = 0x10d4bf;
  PartOne& p = GetPartOne();
  Enter(p);
  Loaded(p, 1, kTemple);
  for (uint32_t id : { kVein, kMiningFurniture }) {
    p.worldState.GetFormAt<MpObjectReference>(id);
  }
  p.Messages().clear();
  {
    LogCapture log;
    Activation(p, 0, kVein, kMiningFurniture);
    REQUIRE(log.Count("[verb:traps] E_TRAP_UNLINKED: ff000ff1 reports 10d4c0 "
                      "activating 10d4bf, whose activation parents do not "
                      "name it") == 1);
    REQUIRE(log.Count("activates 10d4bf") == 0);
  }
  REQUIRE(RelayedTo(p, 1).empty());
  REQUIRE(RelayedTo(p, 0).empty());
  Leave(p);
}

// Geirmund's Hall 0xa5a71 (Skyrim.esm): the lever 0xa5df2 (NorLever01SCRIPT)
// is the one activation parent its secret wall 0xa5ada's XAPR names, with no
// delay and no parent-only flag; (-1480, 1340, -28) stands by the lever. A
// door that leads nowhere toggles its isOpen at each activation
// (MpObjectReference::ProcessActivateNormal). The cell's host's engine runs a
// press it hosts or is relayed (RelayActivationToHost) and activates the
// lever's linked references itself, reporting each (OnLinkedActivation)
namespace {
constexpr uint32_t kHall = 0xa5a71;
constexpr uint32_t kHallLever = 0xa5df2;
constexpr uint32_t kHallWall = 0xa5ada;
const NiPoint3 kByTheHallLever{ -1480.f, 1340.f, -28.f };

// both players by the lever and the wall shut, the host's game hosting the
// hall, or no game when `hosted` is false
MpObjectReference& EnterHall(PartOne& p, bool hosted = true)
{
  DoConnect(p, 0);
  p.CreateActor(kHostActor, kByTheHallLever, 0, kHall);
  p.SetUserActor(0, kHostActor);
  DoConnect(p, 1);
  p.CreateActor(kGuestActor, kByTheHallLever, 0, kHall);
  p.SetUserActor(1, kGuestActor);
  p.worldState.GetFormAt<MpObjectReference>(kHallLever);
  auto& wall = p.worldState.GetFormAt<MpObjectReference>(kHallWall);
  wall.SetOpen(false);
  Place(p, kHostActor, kByTheHallLever);
  Place(p, kGuestActor, kByTheHallLever);
  if (hosted) {
    Host(p, 0, kHall);
  } else {
    p.TickCellHosts(NowMs() + skymp::rules::host_grace_ms() + 2'000);
  }
  p.Messages().clear();
  return wall;
}
}

TEST_CASE("A guest's pull of a lever moves the door its activation parents "
          "name once: the host's report of its engine's activation of the "
          "door is the record",
          "[Traps][espm]")
{
  PartOne& p = GetPartOne();
  auto& wall = EnterHall(p);
  REQUIRE_NOTHROW(Activation(p, 1, 0x14, kHallLever));
  p.worldState.Tick();
  REQUIRE(RelayedTo(p, 0).size() == 1);
  REQUIRE(RelayedTo(p, 0)[0].target == kHallLever);
  // the press alone leaves the wall to the host's engine
  REQUIRE_FALSE(wall.IsOpen());
  REQUIRE_NOTHROW(Activation(p, 0, kHallLever, kHallWall));
  p.worldState.Tick();
  REQUIRE(wall.IsOpen());
  Leave(p);
}

TEST_CASE("The host's own pull of a lever moves the door its activation "
          "parents name once: its report of its engine's activation of the "
          "door is the record",
          "[Traps][espm]")
{
  PartOne& p = GetPartOne();
  auto& wall = EnterHall(p);
  REQUIRE_NOTHROW(Activation(p, 0, 0x14, kHallLever));
  p.worldState.Tick();
  REQUIRE_FALSE(wall.IsOpen());
  REQUIRE_NOTHROW(Activation(p, 0, kHallLever, kHallWall));
  p.worldState.Tick();
  REQUIRE(wall.IsOpen());
  Leave(p);
}

TEST_CASE("With no game hosting the hall, a player's pull of a lever moves "
          "the door its activation parents name through the server's own "
          "activation of the lever's linked references",
          "[Traps][espm]")
{
  PartOne& p = GetPartOne();
  constexpr bool kHosted = false;
  auto& wall = EnterHall(p, kHosted);
  REQUIRE_FALSE(p.GetCellHost(kHall).hosted);
  REQUIRE_NOTHROW(Activation(p, 1, 0x14, kHallLever));
  p.worldState.Tick();
  REQUIRE(wall.IsOpen());
  Leave(p);
}
