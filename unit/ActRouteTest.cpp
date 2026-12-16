#include "../skyrim-platform/src/platform_se/skyrim_platform/ActRoute.h"
#include <catch2/catch_all.hpp>

// Where an act on the player runs (ActRoute.h, OnStaged's rule): a native
// the scoped column runs on the acting player's seat alone, called by a
// script this game runs for another player, never runs here. From a press or
// an entry this game runs for its presser it is forwarded to the acting
// player's own game; from a stage or a word another game set it is that
// game's own already. The header is std only, so the server's T0 build
// reaches it by path, as PushRouteTest.cpp reaches PushRoute.h
namespace {
ActRoute::Route Route(bool actingSeatAlone, bool otherPlayerActs,
                      bool pressRoot)
{
  ActRoute::Facts f;
  f.actingSeatAlone = actingSeatAlone;
  f.otherPlayerActs = otherPlayerActs;
  f.pressRoot = pressRoot;
  return ActRoute::Of(f);
}

// a call of a row scoped on the acting player, its subject that player's
// figure or another reference
ActRoute::Route RouteOnPlayer(bool onActingPlayer, bool otherPlayerActs,
                              bool pressRoot)
{
  ActRoute::Facts f;
  f.onActingPlayer = onActingPlayer;
  f.otherPlayerActs = otherPlayerActs;
  f.pressRoot = pressRoot;
  return ActRoute::Of(f);
}

constexpr uint32_t kFigure = 0xff000d2f;
constexpr uint32_t kLearnWordFade = 0x4e77b;
}

TEST_CASE("The host's run of a wall the guest entered forwards the wall's "
          "teach to the guest's own game and never teaches the host's player",
          "[ActRoute]")
{
  REQUIRE(Route(true, true, true) == ActRoute::Route::kForward);
}

TEST_CASE("A stage the acting player's own game set and relayed here skips "
          "its act: that game made it already",
          "[ActRoute]")
{
  REQUIRE(Route(true, true, false) == ActRoute::Route::kSkip);
}

TEST_CASE("Outside another player's acting scope an act runs on this game's "
          "own player, and a row run anywhere runs here",
          "[ActRoute]")
{
  REQUIRE(Route(true, false, false) == ActRoute::Route::kRun);
  REQUIRE(Route(true, false, true) == ActRoute::Route::kRun);
  REQUIRE(Route(false, true, true) == ActRoute::Route::kRun);
  REQUIRE(Route(false, true, false) == ActRoute::Route::kRun);
}

TEST_CASE("A forwarded act names the player for a static or the acting "
          "player's figure, and a form as itself",
          "[ActRoute]")
{
  // Game.TeachWord, a static on no object: no self of its own
  REQUIRE(ActRoute::SelfOf(true, 0, kFigure) == 0x14);
  // Actor.SetPlayerResistingArrest on the player, swapped to the figure here
  REQUIRE(ActRoute::SelfOf(false, kFigure, kFigure) == 0x14);
  // ImageSpaceModifier.Apply on the wall's fade
  REQUIRE(ActRoute::SelfOf(false, kLearnWordFade, kFigure) == kLearnWordFade);
  // a scope with no figure here names nothing as the figure
  REQUIRE(ActRoute::SelfOf(false, 0, 0) == 0);
}

TEST_CASE("The host's run of a vein the guest struck forwards the ore's "
          "AddItem on the guest's figure to the guest's own game, and runs "
          "the same row here on a chest or outside a scope",
          "[ActRoute]")
{
  // ObjectReference.AddItem on the figure, from the guest's hit this game
  // runs for it
  REQUIRE(RouteOnPlayer(true, true, true) == ActRoute::Route::kForward);
  // the same row on another reference, in the scope or out of it
  REQUIRE(RouteOnPlayer(false, true, true) == ActRoute::Route::kRun);
  REQUIRE(RouteOnPlayer(false, false, false) == ActRoute::Route::kRun);
  // a figure named outside any scope: no player acts, the call runs here
  REQUIRE(RouteOnPlayer(true, false, true) == ActRoute::Route::kRun);
  REQUIRE(RouteOnPlayer(true, false, false) == ActRoute::Route::kRun);
  // the forward names the player, the figure the script's call was made on
  REQUIRE(ActRoute::SelfOf(false, kFigure, kFigure) == 0x14);
}

TEST_CASE("A call on the acting player's figure from a stage that player's "
          "own game set is skipped here: that game made it already",
          "[ActRoute]")
{
  REQUIRE(RouteOnPlayer(true, true, false) == ActRoute::Route::kSkip);
}

TEST_CASE("A furniture's seat of the acting player's figure, from a press "
          "this game runs for that player, is forwarded as that player's "
          "own use; from a stage that player's own game set it is skipped, "
          "and outside a scope it runs here",
          "[ActRoute]")
{
  ActRoute::Facts seat;
  seat.usesAsActingPlayer = true;
  // the mining furniture's self.Activate(akActionRef, True), reached from
  // the guest's press of the vein: never run on the figure here
  seat.otherPlayerActs = true;
  seat.pressRoot = true;
  REQUIRE(ActRoute::Of(seat) == ActRoute::Route::kForward);
  seat.pressRoot = false;
  REQUIRE(ActRoute::Of(seat) == ActRoute::Route::kSkip);
  // this game's own player sits by its own engine
  seat.otherPlayerActs = false;
  seat.pressRoot = true;
  REQUIRE(ActRoute::Of(seat) == ActRoute::Route::kRun);
  // the forward names the furniture, the call's own subject
  REQUIRE(ActRoute::SelfOf(false, 0x10d4bf, 0xff000e3a) == 0x10d4bf);
}

TEST_CASE("A script's registration for an animation event on the acting "
          "player's figure, from a press this game runs for that player, is "
          "sent for that player's own game to make too; from a stage that "
          "player's own game set, and outside a scope, it stays here",
          "[ActRoute]")
{
  // the mining furniture's RegisterForAnimationEvent(Game.GetPlayer(),
  // "AddToInventory"), reached from the guest's press of the vein: the
  // guest's own graph is the one that mines
  REQUIRE(ActRoute::ForwardsListen(true, true));
  // that player's own game ran the stage's script and registered itself
  REQUIRE(!ActRoute::ForwardsListen(true, false));
  // this game's own player: the registration is this game's alone
  REQUIRE(!ActRoute::ForwardsListen(false, true));
  REQUIRE(!ActRoute::ForwardsListen(false, false));
}

TEST_CASE("An animation event this game's own player's graph raised for a "
          "script another game runs is reported as heard; one this game "
          "runs itself, another actor's, and one to no world object are "
          "not",
          "[ActRoute]")
{
  // the mining furniture in a cell this game does not host hears
  // "AddToInventory" from this game's own player: the host's script is the
  // one that gives the ore
  REQUIRE(ActRoute::ReportsHeard(true, false, true));
  // this game hosts the cell: its own script takes the event
  REQUIRE(!ActRoute::ReportsHeard(true, true, true));
  // another actor's graph (a figure, an NPC): its own game reports it
  REQUIRE(!ActRoute::ReportsHeard(true, false, false));
  // a quest's, an effect's or an actor's script: no world object's
  REQUIRE(!ActRoute::ReportsHeard(false, false, true));
}

namespace {
// a script's SetValue of a global, a player's own or not
ActRoute::Route RouteOfGlobal(bool ownGlobal, bool otherPlayerActs,
                              bool pressRoot)
{
  ActRoute::Facts f;
  f.ownGlobal = ownGlobal;
  f.otherPlayerActs = otherPlayerActs;
  f.pressRoot = pressRoot;
  return ActRoute::Of(f);
}
}

TEST_CASE("A wall's count of a shout's words, read by the host's run for the "
          "guest who walked in, answers the guest's own count",
          "[ActRoute]")
{
  // the wall's script picks the word by the count: the walker's own
  REQUIRE(ActRoute::ReadsActingPlayers(true, true));
  // a global that is no player's own (the game hour) is this game's
  REQUIRE(!ActRoute::ReadsActingPlayers(true, false));
  // the host's own player walks in: no other player acts, its own count
  REQUIRE(!ActRoute::ReadsActingPlayers(false, true));
  REQUIRE(!ActRoute::ReadsActingPlayers(false, false));
}

TEST_CASE("The wall's rise of the walker's count is forwarded to the walker's "
          "own game from an entry, skipped from a stage that game set, and "
          "runs here for the host's own player",
          "[ActRoute]")
{
  // the guest walked into the wall the host runs: its game never ran the
  // script, so the write goes to it
  REQUIRE(RouteOfGlobal(true, true, true) == ActRoute::Route::kForward);
  // a stage the guest's game set and relayed here: that game wrote its own
  REQUIRE(RouteOfGlobal(true, true, false) == ActRoute::Route::kSkip);
  // the host's own player at its own wall
  REQUIRE(RouteOfGlobal(true, false, true) == ActRoute::Route::kRun);
  // a global that is no player's own is written here, whoever acts
  REQUIRE(RouteOfGlobal(false, true, true) == ActRoute::Route::kRun);
  REQUIRE(RouteOfGlobal(false, true, false) == ActRoute::Route::kRun);
}

namespace {
// a relation write naming the player's faction, by the Facts field that
// names it where the header has one: a header without it routes no such
// write as an act on the acting player, so the call runs here
template <class F>
ActRoute::Route RouteRelation(bool otherPlayerActs, bool pressRoot)
{
  F f;
  if constexpr (requires(F x) { x.playerRelation = true; }) {
    f.playerRelation = true;
  }
  f.otherPlayerActs = otherPlayerActs;
  f.pressRoot = pressRoot;
  return ActRoute::Of(f);
}
}

TEST_CASE("The host's run of a trigger the guest walked into forwards the "
          "trigger's relation write with the player's faction to the guest's "
          "own game and never runs it on the host's, whose engine holds the "
          "relation toward the host's own player; a stage's run skips it; "
          "outside a scope it runs",
          "[ActRoute]")
{
  REQUIRE(RouteRelation<ActRoute::Facts>(true, true) ==
          ActRoute::Route::kForward);
  REQUIRE(RouteRelation<ActRoute::Facts>(true, false) ==
          ActRoute::Route::kSkip);
  REQUIRE(RouteRelation<ActRoute::Facts>(false, true) ==
          ActRoute::Route::kRun);
}

namespace {
// a call in a quest stage's fragment that a press this game runs for
// another player chained (the scope's root the press, the stack's root
// frame the stage's fragment), by the Facts field that names it where the
// header has one: a header without it reads the call as the press's own
template <class F>
F InChainedStage(F f)
{
  if constexpr (requires(F x) { x.stageFragment = true; }) {
    f.stageFragment = true;
  }
  f.otherPlayerActs = true;
  f.pressRoot = true;
  return f;
}
}

TEST_CASE("The host's run of a trigger the guest walked into sets a stage "
          "whose fragment locks the controls and fades the screen: the "
          "fragment's rows on the acting seat alone run on the host's own "
          "player, a step shared by everyone in the place, while the press's "
          "own script forwards them and a stage the guest's game relayed "
          "skips them",
          "[ActRoute]")
{
  ActRoute::Facts lock;
  lock.actingSeatAlone = true;
  // Game.DisablePlayerControls and ImageSpaceModifier.Apply in the chained
  // stage's fragment
  REQUIRE(ActRoute::Of(InChainedStage(lock)) == ActRoute::Route::kRun);
  // the trigger's own script, no stage between: the guest's act, forwarded
  REQUIRE(Route(true, true, true) == ActRoute::Route::kForward);
  // the same fragment from a stage the guest's game set and relayed here:
  // that game ran it on its own player
  ActRoute::Facts relayed = InChainedStage(lock);
  relayed.pressRoot = false;
  REQUIRE(ActRoute::Of(relayed) == ActRoute::Route::kSkip);
  // the host's own player's walk-in: no other player acts
  ActRoute::Facts own = InChainedStage(lock);
  own.otherPlayerActs = false;
  REQUIRE(ActRoute::Of(own) == ActRoute::Route::kRun);
}

TEST_CASE("The same chained stage's acts on the guest's figure (the reward "
          "given, a seat used, the guest's own global, a relation to the "
          "players' faction) are skipped on the host and sent nowhere: the "
          "guest's own game runs its own copy of the fragment from the "
          "stamped relay, while the press's own script forwards each",
          "[ActRoute]")
{
  ActRoute::Facts reward;
  reward.onActingPlayer = true;
  ActRoute::Facts seat;
  seat.usesAsActingPlayer = true;
  ActRoute::Facts global;
  global.ownGlobal = true;
  ActRoute::Facts relation;
  relation.playerRelation = true;
  const ActRoute::Facts acts[] = { reward, seat, global, relation };
  for (const ActRoute::Facts& act : acts) {
    REQUIRE(ActRoute::Of(InChainedStage(act)) == ActRoute::Route::kSkip);
    // the press's own script: forwarded to the guest's own game
    ActRoute::Facts press = act;
    press.otherPlayerActs = true;
    press.pressRoot = true;
    REQUIRE(ActRoute::Of(press) == ActRoute::Route::kForward);
    // a stage the guest's game relayed: skipped as before
    ActRoute::Facts relayed = InChainedStage(act);
    relayed.pressRoot = false;
    REQUIRE(ActRoute::Of(relayed) == ActRoute::Route::kSkip);
  }
  // the same row on another reference runs here, chained or not
  REQUIRE(ActRoute::Of(InChainedStage(ActRoute::Facts{})) ==
          ActRoute::Route::kRun);
}

TEST_CASE("The host's run of a stage a guest's walk-in set gives the "
          "fragment's reward to the host's own player: inside the shared step "
          "the player the script names is this game's own, never the guest's "
          "figure, while the press's own script and a stage the guest's game "
          "relayed act for the guest",
          "[ActRoute]")
{
  // Game.GetPlayer().AddPerk in the chained stage's fragment: the player it
  // names is the host's own
  REQUIRE(!ActRoute::ActsForOther(true, true, true));
  // the trigger's own script, no stage between: the guest's figure
  REQUIRE(ActRoute::ActsForOther(true, true, false));
  // the fragment from a stage the guest's game set and relayed here
  REQUIRE(ActRoute::ActsForOther(true, false, true));
  // the host's own player's walk-in: no other player acts
  REQUIRE(!ActRoute::ActsForOther(false, true, true));
  REQUIRE(!ActRoute::ActsForOther(false, false, false));
}

TEST_CASE("The shared step's write of a player's own global and its relation "
          "to the players' faction are the host's own player's, run on the "
          "host as on every game in the place, while the same write from the "
          "press's own script is forwarded to the guest's own game",
          "[ActRoute]")
{
  ActRoute::Facts global;
  global.ownGlobal = true;
  ActRoute::Facts relation;
  relation.playerRelation = true;
  const ActRoute::Facts acts[] = { global, relation };
  for (const ActRoute::Facts& act : acts) {
    REQUIRE(ActRoute::Of(InChainedStage(act)) == ActRoute::Route::kRun);
    ActRoute::Facts press = act;
    press.otherPlayerActs = true;
    press.pressRoot = true;
    REQUIRE(ActRoute::Of(press) == ActRoute::Route::kForward);
  }
}

TEST_CASE("The shared step's read of a player's own global answers the "
          "host's own player's value, the press's own script the guest's",
          "[ActRoute]")
{
  REQUIRE(!ActRoute::ReadsActingPlayers(
    ActRoute::ActsForOther(true, true, true), true));
  REQUIRE(ActRoute::ReadsActingPlayers(
    ActRoute::ActsForOther(true, true, false), true));
}
