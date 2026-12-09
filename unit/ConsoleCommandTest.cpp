#include "TestUtils.hpp"
#include <catch2/catch_all.hpp>

#include "ConsoleCommandMessage.h"
#include "MpChangeForms.h"
#include "PacketParser.h"
#include "UpdateMovementMessage.h"
#include <simdjson.h>

using Catch::Matchers::ContainsSubstring;

PartOne& GetPartOne();

namespace {
// the ConsoleOutput lines user 0 received since the last clear
std::vector<std::pair<std::string, bool>> Lines(PartOne& p)
{
  std::vector<std::pair<std::string, bool>> out;
  for (auto& m : p.Messages()) {
    if (m.userId == 0 && m.j["t"] == MsgType::ConsoleOutput) {
      out.emplace_back(m.j["text"].get<std::string>(),
                       m.j["refused"].get<bool>());
    }
  }
  return out;
}

// every other message, in order
std::vector<nlohmann::json> Others(PartOne& p)
{
  std::vector<nlohmann::json> out;
  for (auto& m : p.Messages()) {
    if (m.j["t"] != MsgType::ConsoleOutput) {
      out.push_back(m.j);
    }
  }
  return out;
}

void Send(PartOne& p, const std::string& name,
          std::vector<std::variant<int64_t, std::string>> args)
{
  RawMessageData msgData;
  msgData.userId = 0;
  ConsoleCommandMessage msg;
  msg.data.commandName = name;
  msg.data.args = std::move(args);
  p.GetActionListener().OnConsoleCommand(msgData, msg);
}

// The player's own movement report from a cell or worldspace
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
}

TEST_CASE("ConsoleCommand packet is parsed", "[ConsoleCommand]")
{
  class MyActionListener : public ActionListener
  {
  public:
    MyActionListener()
      : ActionListener(GetPartOne())
    {
    }

    void OnConsoleCommand(const RawMessageData& rawMsgData_,
                          const ConsoleCommandMessage& msg_) override
    {
      rawMsgData = rawMsgData_;
      commandName = msg_.data.commandName;
      args = msg_.data.args;
    }

    RawMessageData rawMsgData;
    std::string commandName;
    std::vector<std::variant<int64_t, std::string>> args;
  };

  nlohmann::json j{ { "t", MsgType::ConsoleCommand },
                    { "data",
                      { { "commandName", "additem" },
                        { "args", { 0x14, 0x12eb7, 0x1 } } } } };

  auto msg = MakeMessage(j);

  MyActionListener listener;

  PacketParser p;
  p.TransformPacketIntoAction(
    122, reinterpret_cast<Networking::PacketData>(msg.data()), msg.size(),
    listener);

  REQUIRE(listener.args ==
          std::vector<std::variant<int64_t, std::string>>{
            int64_t(0x14), int64_t(0x12eb7), int64_t(0x1) });
  REQUIRE(listener.commandName == "additem");
  REQUIRE(listener.rawMsgData.userId == 122);
}

TEST_CASE("AddItem doesn't execute for non-privilleged users",
          "[ConsoleCommand]")
{
  PartOne& p = GetPartOne();

  DoConnect(p, 0);
  p.CreateActor(0xff000000, { 0, 0, 0 }, 0, 0x3c);
  p.SetUserActor(0, 0xff000000);
  auto& ac = p.worldState.GetFormAt<MpActor>(0xff000000);

  RawMessageData msgData;
  msgData.userId = 0;

  ConsoleCommandMessage msg;
  msg.data.commandName = "additem";
  msg.data.args = { int64_t(0x14), int64_t(0x12eb7), int64_t(0x108) };
  // the refusal is the caller's
  // console line, not an exception, and nothing is added (the shared test
  // world may hand this actor items an earlier test left: compare)
  const auto before = ac.GetInventory().GetItemCount(0x12eb7);
  p.Messages().clear();
  p.GetActionListener().OnConsoleCommand(msgData, msg);
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "Not enough permissions to use this command", true } });
  REQUIRE(ac.GetInventory().GetItemCount(0x12eb7) == before);

  p.DestroyActor(0xff000000);
  DoDisconnect(p, 0);
}

TEST_CASE("AddItem executes", "[ConsoleCommand][espm]")
{
  PartOne& p = GetPartOne();

  DoConnect(p, 0);
  p.CreateActor(0xff000000, { 0, 0, 0 }, 0, 0x3c);
  p.SetUserActor(0, 0xff000000);
  auto& ac = p.worldState.GetFormAt<MpActor>(0xff000000);
  ac.SetConsoleCommandsAllowedFlag(true);
  ac.RemoveAllItems();
  // the login's fate pass first (the placed leveled items around the
  // player, ADR-049), so the messages read below are the command's alone
  p.Tick();

  RawMessageData msgData;
  msgData.userId = 0;

  p.Messages().clear();
  ConsoleCommandMessage msg;
  msg.data.commandName = "additem";
  msg.data.args = { int64_t(0x14), int64_t(0x12eb7), int64_t(0x108) };
  p.GetActionListener().OnConsoleCommand(msgData, msg);

  p.Tick(); // send deferred messages

  nlohmann::json expectedInv{
    { "entries", { { { "baseId", 0x12eb7 }, { "count", 0x108 } } } }
  };
  // the inventory and the snippet as before, and the caller's console line
  REQUIRE(
    Others(p) ==
    std::vector<nlohmann::json>{
      nlohmann::json::parse(
        R"({"inventory":{"entries":[{"baseId":77495,"count":264}]},"t":28})"),
      nlohmann::json::parse(
        R"({"arguments":[{"formId":77495,"type":"weapon"},264,false],"class":"SkympHacks","function":"AddItem","selfId":0,"snippetIdx":4294967295,"t":30})") });
  REQUIRE(
    Lines(p) ==
    std::vector<std::pair<std::string, bool>>{ { "additem done", false } });

  p.DestroyActor(0xff000000);
  DoDisconnect(p, 0);
}

TEST_CASE("PlaceAtMe executes", "[ConsoleCommand][espm]")
{
  enum
  {
    EncGiant01 = 0x00023aae
  };

  PartOne& p = GetPartOne();

  DoConnect(p, 0);
  p.CreateActor(0xff000000, { 0, 0, 0 }, 0, 0x3c);
  p.SetUserActor(0, 0xff000000);
  auto& ac = p.worldState.GetFormAt<MpActor>(0xff000000);
  ac.SetConsoleCommandsAllowedFlag(true);

  RawMessageData msgData;
  msgData.userId = 0;

  p.Messages().clear();
  ConsoleCommandMessage msg2;
  msg2.data.commandName = "placeatme";
  msg2.data.args = { int64_t(0x14), int64_t(EncGiant01) };
  p.GetActionListener().OnConsoleCommand(msgData, msg2);

  auto& refr = p.worldState.GetFormAt<MpActor>(0xff000001);
  REQUIRE(refr.GetBaseId() == EncGiant01);
  REQUIRE(refr.GetPos() == ac.GetPos());
  REQUIRE(refr.GetAngle() == NiPoint3(0, 0, 0));
  REQUIRE(refr.GetCellOrWorld() == ac.GetCellOrWorld());
  p.worldState.DestroyForm(0xff000001);

  p.DestroyActor(0xff000000);
  DoDisconnect(p, 0);
}

// the server's table (wire-rules
// console) decides by the caller's staff rank; the record keeps the rank
TEST_CASE("Console commands follow the caller's staff rank",
          "[ConsoleCommand][espm]")
{
  PartOne& p = GetPartOne();
  p.worldState.enableConsoleCommandsForAll = false;
  DoConnect(p, 0);
  p.CreateActor(0xff000000, { 0, 0, 0 }, 0, 0x3c);
  p.SetUserActor(0, 0xff000000);
  auto& ac = p.worldState.GetFormAt<MpActor>(0xff000000);
  ac.RemoveAllItems();

  // older records: consoleCommandsAllowed reads as admin, else player
  REQUIRE(ac.GetStaffRank() == 0);
  ac.SetConsoleCommandsAllowedFlag(true);
  REQUIRE(ac.GetStaffRank() == 2);

  // a moderator may not add items
  ac.SetStaffRank(1);
  p.Messages().clear();
  Send(p, "additem", { int64_t(0x14), int64_t(0x12eb7), int64_t(1) });
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "Not enough permissions to use this command", true } });

  // an admin may; a save is nobody's; AdvSkill is listed, not run yet
  // (SetLevel runs since the perks verb); a name the
  // table does not know is unknown
  ac.SetStaffRank(2);
  p.Messages().clear();
  Send(p, "additem", { int64_t(0x14), int64_t(0x12eb7), int64_t(1) });
  Send(p, "save", { int64_t(0), std::string("x") });
  Send(p, "advskill", { int64_t(0), std::string("onehanded"), int64_t(5) });
  Send(p, "nosuchcommand", {});
  p.Tick();
  REQUIRE(
    Lines(p) ==
    std::vector<std::pair<std::string, bool>>{
      { "additem done", false },
      { "The server owns the world: this command is not available", true },
      { "The server does not run this command yet", true },
      { "Unknown command", true } });
  REQUIRE(ac.GetInventory().GetItemCount(0x12eb7) == 1);

  // with every player an owner by the server's setting, a rank the
  // gamemode recorded still wins
  p.worldState.enableConsoleCommandsForAll = true;
  ac.SetStaffRank(0);
  p.Messages().clear();
  Send(p, "additem", { int64_t(0x14), int64_t(0x12eb7), int64_t(1) });
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "Not enough permissions to use this command", true } });
  REQUIRE(ac.GetInventory().GetItemCount(0x12eb7) == 1);
  ac.SetStaffRank(2);

  // the rank survives in the change form
  simdjson::dom::parser parser;
  const std::string dump = MpChangeForm::ToJson(ac.GetChangeForm()).dump();
  auto element = parser.parse(dump).value();
  REQUIRE(MpChangeForm::JsonToChangeForm(element).staffRank ==
          std::optional<uint8_t>(2));

  p.DestroyActor(0xff000000);
  DoDisconnect(p, 0);
}

TEST_CASE("SetAV, ModAV and ForceAV run through the server's actor value "
          "natives",
          "[ConsoleCommand][espm]")
{
  PartOne& p = GetPartOne();
  p.worldState.enableConsoleCommandsForAll = true;
  DoConnect(p, 0);
  p.CreateActor(0xff000000, { 0, 0, 0 }, 0, 0x3c);
  p.SetUserActor(0, 0xff000000);
  auto& ac = p.worldState.GetFormAt<MpActor>(0xff000000);

  // the player's record (actor-values verb) before the commands
  ActorValueRecord record;
  record.bases = { { 8, 15.f } }; // Marksman (Archery)
  record.level = 1;
  record.threshold = 75.f;
  ac.SetActorValueRecord(record);

  p.Messages().clear();
  Send(p, "setav", { int64_t(0x14), std::string("Marksman"), int64_t(45) });
  Send(p, "modav",
       { int64_t(0x14), std::string("marksman"), std::string("2.5") });
  p.Tick();
  // SetAV sets the record's base (R0); ModAV changes a permanent modifier,
  // which the player's own game keeps, so the
  // base stays and the native runs there
  REQUIRE(ac.GetRecordedActorValueBase(8) == std::optional<float>(45.f));
  // and the leveling progress entry with it (the
  // base is the progress level shown; Marksman is skill 2): the level set,
  // no experience toward the next, the table's cost of the step from 45
  {
    const auto record = ac.GetActorValueRecord();
    REQUIRE(record.has_value());
    REQUIRE(record->skills.size() == 1);
    REQUIRE(record->skills[0].skill == 2);
    REQUIRE(record->skills[0].level == 45.f);
    REQUIRE(record->skills[0].xp == 0.f);
    REQUIRE(record->skills[0].threshold ==
            Catch::Approx(p.SkillLevelCost(8, 45)));
  }
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "setav done", false }, { "modav done", false } });
  std::vector<std::string> snippets;
  for (auto& m : p.Messages()) {
    if (m.userId == 0 && m.j["t"] == MsgType::SpSnippet) {
      snippets.push_back(m.j["function"].get<std::string>());
    }
  }
  REQUIRE(snippets == std::vector<std::string>{ "ModActorValue" });

  // a value that is no number, or not a finite one, fails with a line and
  // changes nothing
  p.Messages().clear();
  Send(p, "setav",
       { int64_t(0x14), std::string("Marksman"), std::string("lots") });
  Send(p, "forceav",
       { int64_t(0x14), std::string("Marksman"), std::string("nan") });
  Send(p, "modav",
       { int64_t(0x14), std::string("Marksman"), std::string("inf") });
  Send(p, "setav",
       { int64_t(0x14), std::string("Marksman"), std::string("12abc") });
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>(
            4, { "Failed: the value is not a number", true }));
  REQUIRE(ac.GetRecordedActorValueBase(8) == std::optional<float>(45.f));

  p.DestroyActor(0xff000000);
  DoDisconnect(p, 0);
}

TEST_CASE("RemoveItem, Enable, Kill, Resurrect, SetPos, SetAngle and MoveTo "
          "run through the server's own paths",
          "[ConsoleCommand][espm]")
{
  PartOne& p = GetPartOne();
  p.worldState.enableConsoleCommandsForAll = true;
  DoConnect(p, 0);
  p.CreateActor(0xff000000, { 0, 0, 0 }, 0, 0x3c);
  p.SetUserActor(0, 0xff000000);
  auto& ac = p.worldState.GetFormAt<MpActor>(0xff000000);
  p.CreateActor(0xff000001, { 500, 600, 70 }, 90, 0x3c);
  auto& other = p.worldState.GetFormAt<MpActor>(0xff000001);
  ac.RemoveAllItems();

  // RemoveItem takes back part of what AddItem gave
  p.Messages().clear();
  Send(p, "additem", { int64_t(0x14), int64_t(0x12eb7), int64_t(5) });
  Send(p, "removeitem", { int64_t(0x14), int64_t(0x12eb7), int64_t(3) });
  p.Tick();
  REQUIRE(ac.GetInventory().GetItemCount(0x12eb7) == 2);
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "additem done", false }, { "removeitem done", false } });

  // SetPos and SetAngle change one axis of the caller, through a teleport
  p.Messages().clear();
  Send(p, "setpos", { int64_t(0x14), std::string("X"), int64_t(100) });
  Send(p, "setangle",
       { int64_t(0x14), std::string("z"), std::string("45.5") });
  REQUIRE(ac.GetPos().x == 100.f);
  REQUIRE(ac.GetPos().y == 0.f);
  REQUIRE(ac.GetAngle().z == 45.5f);
  Send(p, "setpos", { int64_t(0x14), std::string("w"), int64_t(1) });
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "setpos done", false },
            { "setangle done", false },
            { "Failed: the axis is X, Y or Z", true } });
  REQUIRE(ac.GetPos().x == 100.f);

  // MoveTo goes to the named reference
  Send(p, "moveto", { int64_t(0x14), int64_t(0xff000001) });
  REQUIRE(ac.GetPos().x == 500.f);
  REQUIRE(ac.GetPos().y == 600.f);
  REQUIRE(ac.GetPos().z == 70.f);

  // `moveto player` with another reference selected brings it to the
  // caller: the console passes "player" as 0
  ac.Teleport(
    LocationalData{ { 10, 20, 30 }, { 0, 0, 0 }, ac.GetCellOrWorld() });
  Send(p, "moveto", { int64_t(0xff000001), int64_t(0) });
  REQUIRE(other.GetPos().x == 10.f);
  REQUIRE(other.GetPos().y == 20.f);
  REQUIRE(other.GetPos().z == 30.f);

  // Kill, then Resurrect where it fell; each refuses the state it needs
  p.Messages().clear();
  Send(p, "kill", { int64_t(0xff000001) });
  REQUIRE(other.IsDead());
  Send(p, "kill", { int64_t(0xff000001) });
  Send(p, "resurrect", { int64_t(0xff000001) });
  REQUIRE(!other.IsDead());
  Send(p, "resurrect", { int64_t(0xff000001) });
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "kill done", false },
            { "Failed: already dead", true },
            { "resurrect done", false },
            { "Failed: not dead", true } });

  // Enable after Disable, on a reference the server made
  Send(p, "disable", { int64_t(0xff000001) });
  REQUIRE(other.IsDisabled());
  Send(p, "enable", { int64_t(0xff000001) });
  REQUIRE(!other.IsDisabled());

  p.DestroyActor(0xff000001);
  p.DestroyActor(0xff000000);
  DoDisconnect(p, 0);
}

// COC (an admin's):
// the caller's own game goes to a cell the server knows, and the server
// takes that one jump and records where the game landed. Skyrim.esm:
// Riverwood is Tamriel's square (4, -12), its inn the interior 0x133c6
TEST_CASE("COC sends an admin's game to a cell the server knows and takes "
          "that one jump",
          "[ConsoleCommand][espm]")
{
  PartOne& p = GetPartOne();
  const bool forAll = p.worldState.enableConsoleCommandsForAll;
  p.worldState.enableConsoleCommandsForAll = false;
  DoConnect(p, 0);
  p.CreateActor(0xff000000, { 0, 0, 0 }, 0, 0x3c);
  p.SetUserActor(0, 0xff000000);
  auto& ac = p.worldState.GetFormAt<MpActor>(0xff000000);
  const auto& files = p.worldState.espmFiles;

  // the cells user 0's game was told to go to, and the times it was sent
  // back
  const auto sentTo = [&] {
    std::vector<std::string> out;
    for (auto& m : p.Messages()) {
      if (m.userId == 0 && m.j["t"] == MsgType::SpSnippet &&
          m.j["class"] == "Debug" && m.j["function"] == "CenterOnCell" &&
          m.j["selfId"] == 0) {
        out.push_back(m.j["arguments"][0].get<std::string>());
      }
    }
    return out;
  };
  const auto sentBack = [&] {
    int n = 0;
    for (auto& m : p.Messages()) {
      n += m.userId == 0 && m.j["t"] == MsgType::Teleport2;
    }
    return n;
  };

  // a moderator may not; an admin's COC needs a cell the server knows
  ac.SetStaffRank(1);
  p.Messages().clear();
  Send(p, "coc", { int64_t(0), std::string("riverwood") });
  ac.SetStaffRank(2);
  Send(p, "coc", { int64_t(0), std::string("nosuchcell") });
  Send(p, "coc", { int64_t(0), int64_t(0x3c) });
  Send(p, "coc", { int64_t(0) });
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "Not enough permissions to use this command", true },
            { "Failed: no cell named nosuchcell", true },
            { "Failed: no cell 3c", true },
            { "Failed: COC needs a cell's name", true } });
  REQUIRE(sentTo().empty());

  // Riverwood by its name, case aside: the game is told the name as the
  // file has it
  p.Messages().clear();
  Send(p, "coc", { int64_t(0), std::string("riverwood") });
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{ { "coc done", false } });
  REQUIRE(sentTo() == std::vector<std::string>{ "Riverwood" });

  // a report from the loading screen (no cell) is dropped, the player not
  // sent back; one far from Riverwood, in a cell Tamriel has, is the
  // player's own game's move and recorded while the permit waits; then the
  // landing is taken
  p.Messages().clear();
  Report(p, ac, 0, { 0, 0, 0 });
  REQUIRE(ac.GetPos() == NiPoint3{ 0, 0, 0 });
  REQUIRE(p.worldState.CellOf(0x3c, { 100000, 100000, 0 }).has_value());
  Report(p, ac, 0x3c, { 100000, 100000, 0 });
  REQUIRE(sentBack() == 0);
  REQUIRE(ac.GetPos() == NiPoint3{ 100000, 100000, 0 });
  Report(p, ac, 0x3c, { 18432, -47104, 500 });
  REQUIRE(ac.GetPos() == NiPoint3{ 18432, -47104, 500 });
  REQUIRE(ac.GetCellOrWorld() == FormDesc::Tamriel());
  REQUIRE(sentBack() == 0);

  // that was the one jump the server permitted; the next, its permit spent,
  // is the player's own game's move and recorded, never sent back
  Report(p, ac, 0x3c, { 0, 0, 0 });
  REQUIRE(sentBack() == 0);
  REQUIRE(ac.GetPos() == NiPoint3{ 0, 0, 0 });

  // the inn by the form id the game found for its name: the record moves
  // into the interior cell with the player
  p.Messages().clear();
  Send(p, "coc", { int64_t(0), int64_t(0x133c6) });
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{ { "coc done", false } });
  REQUIRE(sentTo() == std::vector<std::string>{ "RiverwoodSleepingGiantInn" });
  Report(p, ac, 0x133c6, { 10, 20, 30 });
  REQUIRE(ac.GetCellOrWorld().ToFormId(files) == 0x133c6);
  REQUIRE(ac.GetPos() == NiPoint3{ 10, 20, 30 });
  REQUIRE(sentBack() == 0);

  p.worldState.enableConsoleCommandsForAll = forAll;
  p.DestroyActor(0xff000000);
  DoDisconnect(p, 0);
}

// TCL (an admin's): the caller's
// own game toggles its collision, sent as COC's
// snippet is; the console sends the name alone, as for every command the
// client routes by name
TEST_CASE("TCL has an admin's own game toggle its collision",
          "[ConsoleCommand]")
{
  PartOne& p = GetPartOne();
  const bool forAll = p.worldState.enableConsoleCommandsForAll;
  p.worldState.enableConsoleCommandsForAll = false;
  DoConnect(p, 0);
  p.CreateActor(0xff000000, { 0, 0, 0 }, 0, 0x3c);
  p.SetUserActor(0, 0xff000000);
  auto& ac = p.worldState.GetFormAt<MpActor>(0xff000000);

  // the times user 0's game was told to toggle its collision
  const auto toggles = [&] {
    int n = 0;
    for (auto& m : p.Messages()) {
      n += m.userId == 0 && m.j["t"] == MsgType::SpSnippet &&
        m.j["class"] == "Debug" && m.j["function"] == "ToggleCollisions" &&
        m.j["selfId"] == 0 && m.j["arguments"].empty();
    }
    return n;
  };

  // a moderator may not
  ac.SetStaffRank(1);
  p.Messages().clear();
  Send(p, "tcl", {});
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "Not enough permissions to use this command", true } });
  REQUIRE(toggles() == 0);

  // an admin's, by the short name and the long one
  ac.SetStaffRank(2);
  p.Messages().clear();
  Send(p, "tcl", {});
  Send(p, "ToggleCollision", {});
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "tcl done", false }, { "ToggleCollision done", false } });
  REQUIRE(toggles() == 2);

  // god mode and immortality toggle no collision (GodModeTest)
  p.Messages().clear();
  Send(p, "tgm", {});
  Send(p, "tim", {});
  p.Tick();
  REQUIRE(toggles() == 0);
  ac.SetGodMode(false);
  ac.SetImmortal(false);

  p.worldState.enableConsoleCommandsForAll = forAll;
  p.DestroyActor(0xff000000);
  DoDisconnect(p, 0);
}

// TES3MP's player commands on SkyMP's
// `mp`: `mp list` names the players online by number (the
// profile id), `mp tp <n>` brings that player to the caller and `mp tpto
// <n>` takes the caller to it, through the server's teleport wherever the
// two are; the list is everyone's, the teleports a moderator's
TEST_CASE("mp list names the players online, mp tp brings one and mp tpto "
          "goes to one",
          "[ConsoleCommand][espm]")
{
  PartOne& p = GetPartOne();
  const bool forAll = p.worldState.enableConsoleCommandsForAll;
  p.worldState.enableConsoleCommandsForAll = false;
  DoConnect(p, 0);
  DoConnect(p, 1);
  p.CreateActor(0xff000000, { 0, 0, 0 }, 0, 0x3c, 1);
  p.SetUserActor(0, 0xff000000);
  p.CreateActor(0xff000001, { 50, 60, 7 }, 90, 0x133c6, 2);
  p.SetUserActor(1, 0xff000001);
  auto& ac = p.worldState.GetFormAt<MpActor>(0xff000000);
  auto& other = p.worldState.GetFormAt<MpActor>(0xff000001);
  const auto& files = p.worldState.espmFiles;

  // a player may list, not teleport
  ac.SetStaffRank(0);
  p.Messages().clear();
  Send(p, "mp", { int64_t(0), std::string("list") });
  Send(p, "mp", { int64_t(0), std::string("tp"), int64_t(2) });
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "1 (no name) (you) (ff000000) in 3c:Skyrim.esm", false },
            { "2 (no name) (ff000001) in 133c6:Skyrim.esm", false },
            { "mp list done", false },
            { "Not enough permissions to use this command", true } });
  REQUIRE(other.GetCellOrWorld().ToFormId(files) == 0x133c6);

  // a moderator goes to player 2, in another cell, and later brings it
  ac.SetStaffRank(1);
  p.Messages().clear();
  Send(p, "mp", { int64_t(0), std::string("tpto"), int64_t(2) });
  REQUIRE(ac.GetCellOrWorld().ToFormId(files) == 0x133c6);
  REQUIRE(ac.GetPos() == NiPoint3{ 50, 60, 7 });
  ac.Teleport(
    LocationalData{ { 300, 400, 5 }, { 0, 0, 0 }, FormDesc::Tamriel() });
  Send(p, "mp", { int64_t(0), std::string("tp"), std::string("2") });
  REQUIRE(other.GetCellOrWorld() == FormDesc::Tamriel());
  REQUIRE(other.GetPos() == NiPoint3{ 300, 400, 5 });
  // nobody by that number, or the caller's own
  Send(p, "mp", { int64_t(0), std::string("tp"), int64_t(9) });
  Send(p, "mp", { int64_t(0), std::string("tpto"), int64_t(1) });
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "mp tpto done", false },
            { "mp tp done", false },
            { "Failed: no player 9 online", true },
            { "Failed: that number is yours", true } });
  // the player brought hears who brought it
  bool told = false;
  for (auto& m : p.Messages()) {
    told |= m.userId == 1 && m.j["t"] == MsgType::ConsoleOutput &&
      m.j["text"] == "(no name) brought you to them";
  }
  REQUIRE(told);

  p.worldState.enableConsoleCommandsForAll = forAll;
  p.DestroyActor(0xff000001);
  p.DestroyActor(0xff000000);
  DoDisconnect(p, 1);
  DoDisconnect(p, 0);
}

// `mp racemenu`: any player opens its own
// race menu through the server, as the lab's
// open-race-menu does; asked again while the menu is open, it is said and
// nothing is sent
TEST_CASE("mp racemenu opens the caller's own race menu by the server's word",
          "[ConsoleCommand]")
{
  PartOne& p = GetPartOne();
  const bool forAll = p.worldState.enableConsoleCommandsForAll;
  p.worldState.enableConsoleCommandsForAll = false;
  DoConnect(p, 0);
  p.CreateActor(0xff000000, { 0, 0, 0 }, 0, 0x3c, 1);
  p.SetUserActor(0, 0xff000000);
  auto& ac = p.worldState.GetFormAt<MpActor>(0xff000000);
  ac.SetStaffRank(0);
  // a character with no look starts with the menu open (MpActor's
  // ApplyChangeForm); this one has chosen
  ac.SetRaceMenuOpen(false);
  // the SetRaceMenuOpen words user 0's game got since the last clear
  const auto opened = [&] {
    size_t n = 0;
    for (auto& m : p.Messages()) {
      if (m.userId == 0 && m.j["t"] == MsgType::SetRaceMenuOpen &&
          m.j["open"] == true) {
        ++n;
      }
    }
    return n;
  };

  p.Messages().clear();
  Send(p, "mp", { int64_t(0), std::string("racemenu") });
  p.Tick();
  REQUIRE(ac.IsRaceMenuOpen());
  REQUIRE(opened() == 1);
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "the race menu opens; closing it records your look (a race "
              "change resets the face)",
              false },
            { "mp racemenu done", false } });

  // again while it is open: said, and no second word
  p.Messages().clear();
  Send(p, "mp", { int64_t(0), std::string("racemenu") });
  p.Tick();
  REQUIRE(ac.IsRaceMenuOpen());
  REQUIRE(opened() == 0);
  REQUIRE(
    Lines(p) ==
    std::vector<std::pair<std::string, bool>>{
      { "the race menu is open already; close it to keep your look", false },
      { "mp racemenu done", false } });

  ac.SetRaceMenuOpen(false);
  p.worldState.enableConsoleCommandsForAll = forAll;
  p.DestroyActor(0xff000000);
  DoDisconnect(p, 0);
}

// A player's own game moving it into an interior cell with no permit (a jail,
// a Black Book's Apocrypha, a script's MoveTo) is recorded and never sent
// back; a loading screen's report (no cell) is dropped, nothing sent back;
// and the way out to Tamriel is recorded the same way
TEST_CASE("A player's own move into an interior cell and out again is "
          "recorded, never sent back, and a report with no cell is dropped",
          "[ConsoleCommand][espm]")
{
  PartOne& p = GetPartOne();
  DoConnect(p, 0);
  p.CreateActor(0xff000000, { 0, 0, 0 }, 0, 0x3c);
  p.SetUserActor(0, 0xff000000);
  auto& ac = p.worldState.GetFormAt<MpActor>(0xff000000);
  const auto& files = p.worldState.espmFiles;
  const auto sentBack = [&] {
    int n = 0;
    for (auto& m : p.Messages()) {
      n += m.userId == 0 && m.j["t"] == MsgType::Teleport2;
    }
    return n;
  };

  // the first report, where the player stands
  Report(p, ac, 0x3c, { 0, 0, 0 });
  p.Messages().clear();
  // into the Sleeping Giant Inn (RiverwoodSleepingGiantInn 0x133c6, the COC
  // case's interior), no permit
  Report(p, ac, 0x133c6, { 10, 20, 30 });
  REQUIRE(sentBack() == 0);
  REQUIRE(ac.GetCellOrWorld().ToFormId(files) == 0x133c6);
  REQUIRE(ac.GetPos() == NiPoint3{ 10, 20, 30 });
  // a loading screen's report: no cell, dropped
  Report(p, ac, 0, { 0, 0, 0 });
  REQUIRE(sentBack() == 0);
  REQUIRE(ac.GetCellOrWorld().ToFormId(files) == 0x133c6);
  REQUIRE(ac.GetPos() == NiPoint3{ 10, 20, 30 });
  // out to Riverwood in Tamriel
  Report(p, ac, 0x3c, { 18432, -47104, 500 });
  REQUIRE(sentBack() == 0);
  REQUIRE(ac.GetCellOrWorld() == FormDesc::Tamriel());
  REQUIRE(ac.GetPos() == NiPoint3{ 18432, -47104, 500 });

  p.DestroyActor(0xff000000);
  DoDisconnect(p, 0);
}

// arrivals: a teleport the server makes
// is not undone by the movement reports the player's game sent before it
// (or not at all)
TEST_CASE("A teleport the server makes is not undone by the reports sent "
          "before it",
          "[ConsoleCommand][espm]")
{
  PartOne& p = GetPartOne();
  DoConnect(p, 0);
  p.CreateActor(0xff000000, { 0, 0, 0 }, 0, 0x3c);
  p.SetUserActor(0, 0xff000000);
  auto& ac = p.worldState.GetFormAt<MpActor>(0xff000000);
  const auto sentBack = [&] {
    int n = 0;
    for (auto& m : p.Messages()) {
      n += m.userId == 0 && m.j["t"] == MsgType::Teleport2;
    }
    return n;
  };

  ac.Teleport(
    LocationalData{ { 800, 0, 0 }, { 0, 0, 0 }, FormDesc::Tamriel() });
  p.Messages().clear();
  // two reports from before the teleport, near enough to pass as moves
  Report(p, ac, 0x3c, { 10, 0, 0 });
  Report(p, ac, 0x3c, { 20, 0, 0 });
  REQUIRE(ac.GetPos() == NiPoint3{ 800, 0, 0 });
  REQUIRE(sentBack() == 0);
  // the arrival, and moves from there as ever
  Report(p, ac, 0x3c, { 805, 0, 0 });
  REQUIRE(ac.GetPos() == NiPoint3{ 805, 0, 0 });
  Report(p, ac, 0x3c, { 850, 0, 0 });
  REQUIRE(ac.GetPos() == NiPoint3{ 850, 0, 0 });
  REQUIRE(sentBack() == 0);

  p.DestroyActor(0xff000000);
  DoDisconnect(p, 0);
}

// arrivals through a load door (ADR-079
// decision 7): a player's load door is the server's teleport, so the
// movement reports its game sent from the door's side before the load are
// dropped, nothing sent back, and the record stays at the landing, where the
// other player's game keeps its figure; the report from the landing is the
// arrival and passes. The door is Whiterun's gate WRDoorMainGate01 0x1b1f3
// into Tamriel (PartOne_ActivateTest, "Activate WRDoorMainGate01 in
// Whiterun")
TEST_CASE("A player's load door is not undone by the movement reports its "
          "game sent before it",
          "[PartOne][espm]")
{
  constexpr uint32_t kGate = 0x1b1f3;
  constexpr uint32_t kWhiterun = 0x1a26f;
  constexpr uint32_t kTamriel = 0x3c;
  constexpr uint32_t kCrosser = 0xff000000;
  constexpr uint32_t kWatcher = 0xff000001;
  // the gate's side in Whiterun and its landing in Tamriel
  const NiPoint3 kAtGate{ 19367.3379f, -7433.0698f, -3547.4492f };
  const NiPoint3 kLanding{ 19243.53515625f, -7427.3427734375f,
                           -3595.4052734375f };
  PartOne& p = GetPartOne();
  const auto& files = p.worldState.espmFiles;

  DoConnect(p, 0);
  p.CreateActor(kCrosser, kAtGate, 0, kWhiterun);
  p.SetUserActor(0, kCrosser);
  auto& crosser = p.worldState.GetFormAt<MpActor>(kCrosser);
  crosser.SetPos(crosser.GetPos());
  // the other player, waiting at the landing
  DoConnect(p, 1);
  p.CreateActor(kWatcher, kLanding + NiPoint3{ 200.f, 0.f, 0.f }, 0, kTamriel);
  p.SetUserActor(1, kWatcher);
  auto& watcher = p.worldState.GetFormAt<MpActor>(kWatcher);
  watcher.SetPos(watcher.GetPos());
  REQUIRE(crosser.GetListeners().count(&watcher) == 0);

  // the messages of type `t` user `user` received since the last clear
  const auto sent = [&](Networking::UserId user, MsgType t) {
    std::vector<nlohmann::json> out;
    for (auto& m : p.Messages()) {
      if (m.userId == user && m.j.value("t", -1) == static_cast<int>(t)) {
        out.push_back(m.j);
      }
    }
    return out;
  };

  // the first report, where the player stands at the gate
  Report(p, crosser, kWhiterun, kAtGate);
  REQUIRE(crosser.GetCellOrWorld().ToFormId(files) == kWhiterun);

  // it takes the gate: its game is sent the landing once, and the other
  // player's game sees it there
  p.Messages().clear();
  DoMessage(p, 0,
            nlohmann::json{ { "t", MsgType::Activate },
                            { "data",
                              { { "caster", 0x14 },
                                { "target", kGate },
                                { "isSecondActivation", false } } } });
  REQUIRE(crosser.GetCellOrWorld().ToFormId(files) == kTamriel);
  REQUIRE((crosser.GetPos() - kLanding).Length() < 1.f);
  const auto landings = sent(0, MsgType::Teleport);
  REQUIRE(landings.size() == 1);
  REQUIRE(landings[0]["worldOrCell"] == kTamriel);
  REQUIRE(crosser.GetListeners().count(&watcher) == 1);

  // two reports its game sent from the gate's side before the load: the
  // record stays at the landing, the player is not sent back, and the other
  // player's game keeps the figure
  p.Messages().clear();
  Report(p, crosser, kWhiterun, kAtGate);
  REQUIRE(crosser.GetCellOrWorld().ToFormId(files) == kTamriel);
  REQUIRE((crosser.GetPos() - kLanding).Length() < 1.f);
  Report(p, crosser, kWhiterun, kAtGate + NiPoint3{ 10.f, 0.f, 0.f });
  REQUIRE(crosser.GetCellOrWorld().ToFormId(files) == kTamriel);
  REQUIRE((crosser.GetPos() - kLanding).Length() < 1.f);
  REQUIRE(sent(0, MsgType::Teleport2).empty());
  REQUIRE(crosser.GetListeners().count(&watcher) == 1);
  for (const auto& j : sent(1, MsgType::DestroyActor)) {
    REQUIRE(j["idx"] != crosser.GetIdx());
  }

  // the arrival, and moves from there as ever
  const NiPoint3 arrived = kLanding + NiPoint3{ 5.f, 0.f, 0.f };
  Report(p, crosser, kTamriel, arrived);
  REQUIRE(crosser.GetCellOrWorld().ToFormId(files) == kTamriel);
  REQUIRE(crosser.GetPos() == arrived);
  const NiPoint3 walked = kLanding + NiPoint3{ 50.f, 0.f, 0.f };
  Report(p, crosser, kTamriel, walked);
  REQUIRE(crosser.GetPos() == walked);
  REQUIRE(sent(0, MsgType::Teleport2).empty());

  p.DestroyActor(kWatcher);
  p.DestroyActor(kCrosser);
  DoDisconnect(p, 1);
  DoDisconnect(p, 0);
}

// AddSpell is an admin's, the spell in the
// target's learned spells on the server and the target's game told; Firebolt
// (Skyrim.esm 0x12FD0) is no new character's
TEST_CASE("AddSpell writes an admin's spell to the server's record and tells "
          "the player's game",
          "[ConsoleCommand][espm]")
{
  constexpr uint32_t kFirebolt = 0x12fd0;
  constexpr uint32_t kIronSword = 0x12eb7;
  PartOne& p = GetPartOne();
  const bool forAll = p.worldState.enableConsoleCommandsForAll;
  p.worldState.enableConsoleCommandsForAll = false;
  DoConnect(p, 0);
  p.CreateActor(0xff000000, { 0, 0, 0 }, 0, 0x3c);
  p.SetUserActor(0, 0xff000000);
  auto& ac = p.worldState.GetFormAt<MpActor>(0xff000000);
  REQUIRE(!ac.IsSpellLearned(kFirebolt));

  // the spells user 0's game was told to learn since the last clear
  const auto taught = [&] {
    std::vector<uint32_t> out;
    for (auto& m : p.Messages()) {
      if (m.userId == 0 && m.j["t"] == MsgType::SpSnippet &&
          m.j["class"] == "Actor" && m.j["function"] == "AddSpell") {
        out.push_back(m.j["arguments"][0]["formId"].get<uint32_t>());
      }
    }
    return out;
  };

  // a moderator may not
  ac.SetStaffRank(1);
  p.Messages().clear();
  Send(p, "addspell", { int64_t{ 0x14 }, int64_t{ kFirebolt } });
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "Not enough permissions to use this command", true } });
  REQUIRE(!ac.IsSpellLearned(kFirebolt));
  REQUIRE(taught().empty());

  // an admin's: recorded, and the game told
  ac.SetStaffRank(2);
  p.Messages().clear();
  Send(p, "AddSpell", { int64_t{ 0x14 }, int64_t{ kFirebolt } });
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "AddSpell done: 12fd0 recorded", false } });
  REQUIRE(ac.IsSpellLearned(kFirebolt));
  REQUIRE(taught() == std::vector<uint32_t>{ kFirebolt });

  // again: the record does not grow, and the game is told again
  p.Messages().clear();
  Send(p, "addspell", { int64_t{ 0x14 }, int64_t{ kFirebolt } });
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "addspell done: 12fd0 already recorded", false } });
  REQUIRE(taught() == std::vector<uint32_t>{ kFirebolt });

  // a form that is no spell is refused, and nothing is told
  p.Messages().clear();
  Send(p, "addspell", { int64_t{ 0x14 }, int64_t{ kIronSword } });
  p.Tick();
  REQUIRE(Lines(p) ==
          std::vector<std::pair<std::string, bool>>{
            { "Failed: 12eb7 is no spell", true } });
  REQUIRE(taught().empty());

  p.worldState.enableConsoleCommandsForAll = forAll;
  p.DestroyActor(0xff000000);
  DoDisconnect(p, 0);
}
