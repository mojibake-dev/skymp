#include "ActionListener.h"
#include "Messages.h"
#include "MsgType.h"
#include "SpSnippet.h"
#include "TestUtils.hpp"
#include "libespm/SHOU.h"
#include <catch2/catch_all.hpp>

PartOne& GetPartOne();

// A word wall's word into the shout record: the word is the wall's own
// script's Game.TeachWord, the player's own record (WallWordTest), and the
// shout it belongs to joins the record with it. Bleak Falls Sanctum 0x371dd:
// the trigger 0x709d2 (its script's myWord01 the WOOP WordFus 0x13e22, its
// wordWall01 the wall 0x709d1, which names no word) at (-7601, -154, 674).
namespace {
constexpr uint32_t kReader = 0xff000fd1;
constexpr uint32_t kSanctum = 0x371dd;
constexpr uint32_t kTrigger = 0x709d2;
constexpr uint32_t kWallItself = 0x709d1;
constexpr uint32_t kWord = 0x13e22;
// the shout the word belongs to, UnrelentingForceShout
// SHOU 0x13e07, its first word WOOP 0x13e22 (ShoutsTest.cpp's
// read of Skyrim.esm; to read it again: `find
// Skyrim.esm SHOU UnrelentingForce`, each SNAM[12]'s first four
// bytes a word; EspmTest.cpp's "SHOU variations" reads the same SNAMs); the
// case below reads it through the test's own espm before it relies on it
constexpr uint32_t kShout = 0x13e07;
// the other shouts the two players' records hold (profile 1's
// 3f9ea, profile 2's 32920): FireBreathShout 0x3f9ea and BecomeEtherealShout
// 0x32920
constexpr uint32_t kFireBreath = 0x3f9ea;
constexpr uint32_t kBecomeEthereal = 0x32920;
// a word two shouts name (read with a walk over SHOU
// in the game files; PartOne.cpp's ShoutOfWordIndexOf
// cites it): MarkedforDeathShout 0x7097c's first word 0x60297 is also the
// first word of Dawnguard's DLC1DragonDrainVitalityShout06, 0x02008442 in
// the test's load order (Dawnguard.esm third, unit/main.cpp)
constexpr uint32_t kMarkedForDeath = 0x7097c;
constexpr uint32_t kDrainVitality06 = 0x02008442;
constexpr uint32_t kSharedWord = 0x60297;
// 100 units off the trigger
const NiPoint3 kByTheTrigger{ -7601.f, -254.f, 674.f };
// about 100 units off the word's mark and 90 off the wall
const NiPoint3 kByTheWord{ -7800.f, 150.f, 600.f };

void Enter(PartOne& p, const NiPoint3& pos, uint32_t cell)
{
  DoConnect(p, 0);
  p.CreateActor(kReader, pos, 0, cell);
  p.SetUserActor(0, kReader);
  p.Messages().clear();
}

void Leave(PartOne& p)
{
  DoDisconnect(p, 0);
  p.DestroyActor(kReader);
}

// the Game.TeachWord snippets sent to the reader (deferred to a tick)
int TeachWordsTold(PartOne& p)
{
  p.Tick();
  int n = 0;
  for (auto& m : p.Messages()) {
    if (m.userId == 0 && m.j["t"] == MsgType::SpSnippet &&
        m.j["class"] == "Game" && m.j["function"] == "TeachWord") {
      ++n;
    }
  }
  return n;
}

// the reader's own game reports the wall script's Game.TeachWord of `word`,
// the cause naming the trigger its entry set off, the sanctum loaded there:
// the record keeps the word the script teaches (WallWordTest)
void TaughtByTheWall(PartOne& p, uint32_t word)
{
  RawMessageData raw;
  raw.userId = 0;
  CellLoadedMessage loaded;
  loaded.cell = kSanctum;
  loaded.loaded = true;
  p.GetActionListener().OnCellLoaded(raw, loaded);
  SpSnippetObjectArgument object;
  object.formId = word;
  object.type = "WordOfPower";
  ScriptCallMessage msg;
  msg.epoch = 0;
  msg.selfId = 0x14;
  msg.cls = "Game";
  msg.fn = "TeachWord";
  msg.args = { std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>{
    object } };
  msg.caller = "WordWallTriggerScript";
  msg.handler = "StartFX";
  msg.latent = false;
  msg.cause = ScriptCallMessage::Cause{ 5, kTrigger, 0 };
  p.GetActionListener().OnScriptCall(raw, msg);
}

// the Actor.AddShout snippets naming the shout sent to the reader
int ShoutsAddedTold(PartOne& p, uint32_t shout)
{
  p.Tick();
  int n = 0;
  for (auto& m : p.Messages()) {
    if (m.userId == 0 && m.j["t"] == MsgType::SpSnippet &&
        m.j["class"] == "Actor" && m.j["function"] == "AddShout" &&
        m.j["arguments"].size() == 1 &&
        m.j["arguments"][0]["formId"] == shout) {
      ++n;
    }
  }
  return n;
}
}

TEST_CASE("A word learned at a wall records the shout it belongs to, and the "
          "game, which ran the word itself, is told the shout",
          "[WordWall][espm]")
{
  PartOne& p = GetPartOne();
  // the premise, read through the test's espm: the shout's first variation
  // (its first SNAM) names the wall's word, and the index finds it there
  const auto shou = p.worldState.GetEspm().GetBrowser().LookupById(kShout);
  REQUIRE(shou.rec != nullptr);
  const auto data = espm::GetData<espm::SHOU>(kShout, &p.worldState);
  REQUIRE(data.count >= 1);
  REQUIRE(shou.ToGlobalId(data.variations[0].word) == kWord);
  REQUIRE(p.ShoutOfWord(kWord).value_or(0) == kShout);
  REQUIRE_FALSE(p.ShoutOfWord(kWallItself).has_value());
  // and every word of each shout the two players' records hold maps back to
  // that shout alone, so the login's pass records none but its own
  for (const uint32_t shout : { kShout, kFireBreath, kBecomeEthereal }) {
    CAPTURE(shout);
    const auto lookup = p.worldState.GetEspm().GetBrowser().LookupById(shout);
    REQUIRE(lookup.rec != nullptr);
    const auto words = espm::GetData<espm::SHOU>(shout, &p.worldState);
    REQUIRE(words.count == 3);
    for (uint32_t i = 0; i < words.count; ++i) {
      CAPTURE(i);
      REQUIRE(words.variations[i].word != 0);
      REQUIRE(p.ShoutOfWord(lookup.ToGlobalId(words.variations[i].word))
                .value_or(0) == shout);
    }
  }

  // by the word: a report from farther out only arms the wall
  Enter(p, kByTheWord, kSanctum);
  auto& reader = p.worldState.GetFormAt<MpActor>(kReader);
  REQUIRE_FALSE(reader.HasShoutEntry(MpActor::ShoutEntry::Shout, kShout));
  TaughtByTheWall(p, kWord);
  REQUIRE(reader.HasShoutEntry(MpActor::ShoutEntry::WordKnown, kWord));
  REQUIRE(reader.HasShoutEntry(MpActor::ShoutEntry::Shout, kShout));
  REQUIRE(reader.GetShoutRecord().shouts.size() == 1);
  REQUIRE(ShoutsAddedTold(p, kShout) == 1);
  // the game ran the word itself: it is told the shout alone
  REQUIRE(TeachWordsTold(p) == 0);
  // the record as saved holds both, so a relaunch gives back both
  REQUIRE(reader.GetChangeForm().shoutRecord.has_value());
  REQUIRE(reader.GetChangeForm().shoutRecord->shouts.size() == 1);
  // again: known already, nothing more recorded or told
  TaughtByTheWall(p, kWord);
  REQUIRE(reader.GetShoutRecord().shouts.size() == 1);
  REQUIRE(ShoutsAddedTold(p, kShout) == 1);
  Leave(p);
}

TEST_CASE("A word two shouts name maps to no shout and is left out",
          "[WordWall][espm]")
{
  PartOne& p = GetPartOne();
  // the premise, read through the test's espm: both shouts' first variation
  // names the same word
  for (const uint32_t shout : { kMarkedForDeath, kDrainVitality06 }) {
    CAPTURE(shout);
    const auto lookup = p.worldState.GetEspm().GetBrowser().LookupById(shout);
    REQUIRE(lookup.rec != nullptr);
    const auto words = espm::GetData<espm::SHOU>(shout, &p.worldState);
    REQUIRE(words.count >= 1);
    REQUIRE(lookup.ToGlobalId(words.variations[0].word) == kSharedWord);
  }
  // no record field tells the player's shout from a creature's, so the word
  // keeps none: a login's pass or a wall records nothing for it
  REQUIRE_FALSE(p.ShoutOfWord(kSharedWord).has_value());
}

TEST_CASE("A wall read of a word known without its shout records the shout "
          "and tells only the shout",
          "[WordWall][espm]")
{
  PartOne& p = GetPartOne();
  Enter(p, kByTheTrigger, kSanctum);
  auto& reader = p.worldState.GetFormAt<MpActor>(kReader);
  // the word known with no shout, as the console's teachword or a script's
  // Game.TeachWord records it during a session
  REQUIRE(reader.RecordShoutEntry(
    MpActor::ShoutEntry::WordKnown,
    FormDesc::FromFormId(kWord, p.worldState.espmFiles)));
  TaughtByTheWall(p, kWord);
  REQUIRE(reader.HasShoutEntry(MpActor::ShoutEntry::Shout, kShout));
  REQUIRE(reader.GetShoutRecord().wordsKnown.size() == 1);
  REQUIRE(reader.GetShoutRecord().shouts.size() == 1);
  REQUIRE(ShoutsAddedTold(p, kShout) == 1);
  // the word was known already: the game is not taught it again
  REQUIRE(TeachWordsTold(p) == 0);
  Leave(p);
}
