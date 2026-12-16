#pragma once

#include <cstdint>

// Where an act on the player runs: a native the scoped column runs on the
// acting player's seat alone (a word taught, a screen effect, a message, a
// crime standing), called by a script this game runs inside another
// player's acting scope (ScriptNatives.cpp, OnStaged). The player it acts on
// is the acting player, whose own game alone may change it, so this game
// never runs it. From a press or a trigger entry this game runs for its
// presser (the scope's root kTrigger), the acting player's own game never
// ran the script, so the call is forwarded for the server to run there
// (wire-rules natives' Audience::Acting). From a stage or a word another
// game set (the root kRelayed), that game ran the same script and made the
// act itself, so the call is skipped here and sent nowhere. A quest stage's
// fragment that such a press chained (the stage set inside the scope, its
// fragment's stack the scope's) is a shared step, the world's and no one
// player's (ADR-063), which acts on each game's own player in the step's
// place: the player such a fragment acts on is this game's own
// (ActsForOther), so its call on the acting seat alone (a lock, a fade, a
// message, a word taught), its reward, its player's own global and its
// relation to the players' faction run here, on this game's own player, as
// they run on every game in the place, while an act on the acting player's
// figure itself (a reference the press put in an alias, the player named
// as another object's argument, that figure's use of a seat) is skipped and
// sent nowhere, since the acting player's own game gets the stage stamped
// with its own player and runs its own copy of the fragment. Outside such a
// scope, or for any other row, the call runs here. A native the scoped
// column puts on the acting player (an item given, an idle played, a move:
// any state or action row whose owner is asked) takes the same route when
// its subject, its self or its first argument, is the acting player's
// figure here: a player's own game owns that player, so the call never runs
// on the figure. On any other subject such a row runs here, with one
// exception: a script's Activate of a reference with the acting player's
// figure as the activator and default processing only is the engine's own
// use of that reference by the player's body (a furniture's seat), which is
// that player's own game's too. It takes the same route, its self the
// reference, and the server runs it as that player's own use. A write to a
// player's own global (GlobalVariable.SetValue on one of the server's listed
// globals) takes the same route as well: the value is the acting player's,
// which that player's own game holds and reports. So does a faction's
// relation write naming a players' faction (Faction.SetAlly, SetEnemy or
// SetReaction, its self or its other faction one the player's base lists,
// PlayerFaction among them): one engine holds one relation per pair, toward
// its own player, so the relation is the acting player's own, which that
// player's own game holds.
namespace ActRoute {

enum class Route
{
  kRun,
  kSkip,
  kForward
};

struct Facts
{
  // the row's scoped column is the acting seat alone
  bool actingSeatAlone = false;
  // the row's scoped column is on the acting player, and the call's subject
  // (its self, or its first argument) is that player's figure here
  bool onActingPlayer = false;
  // the call runs inside another player's acting scope (ActingScope::Swaps)
  bool otherPlayerActs = false;
  // the scope's root is a press or an entry this game runs for its presser
  bool pressRoot = false;
  // the call is ObjectReference.Activate with default processing only, and
  // its activator is the acting player's figure here: the engine's own use
  // of the subject (a furniture's seat) by that player
  bool usesAsActingPlayer = false;
  // the call is GlobalVariable.SetValue on a player's own global (the
  // server's list, ActingScope::PlayerGlobals): the acting player's value,
  // which that player's own game holds
  bool ownGlobal = false;
  // the call is a faction's relation write naming a faction the player's
  // base lists: the acting player's own relation, which that player's own
  // game holds
  bool playerRelation = false;
  // the call's stack's root frame is a quest stage's fragment (QuestCause's
  // kStageFragment): inside a press's scope, a stage the press set
  bool stageFragment = false;
};

// Whether a call this game runs inside another player's acting scope acts
// for that player: the player it acts on, its own self or Game.GetPlayer's
// answer, is that player's figure (ScriptNatives.cpp SwapPlayer, the return
// swap), its reads of a player's own value are that player's
// (ReadsActingPlayers) and a player's own row (OwnRow.h) is that player's.
// Every such call does but one in a quest stage's fragment a press or an
// entry set, a shared step, which acts on this game's own player as it does
// on every game in the step's place. There the player named as another
// object's argument (an NPC's target, an alias's fill) is still the acting
// player's figure: a world write names the player who acted
inline bool ActsForOther(bool otherPlayerActs, bool pressRoot,
                         bool stageFragment)
{
  return otherPlayerActs && !(pressRoot && stageFragment);
}

inline Route Of(const Facts& f)
{
  const bool onFigure = f.onActingPlayer || f.usesAsActingPlayer;
  const bool onActingPlayer = onFigure || f.ownGlobal || f.playerRelation;
  if ((!f.actingSeatAlone && !onActingPlayer) || !f.otherPlayerActs) {
    return Route::kRun;
  }
  if (f.pressRoot && f.stageFragment) {
    return onFigure ? Route::kSkip : Route::kRun;
  }
  return f.pressRoot ? Route::kForward : Route::kSkip;
}

// Whether a script's registration for an animation event on the acting
// player's figure (Form.RegisterForAnimationEvent, and its unregistration)
// is also sent for that player's own game to make. The figure's graph here
// follows the player and raises none of its own animation's events, so a
// registration on it alone hears nothing: the event comes from the player's
// own game's graph. From a press or an entry this game runs for that player
// the player's game never ran the script, so the registration goes to it;
// from a stage that game set it ran the same script and registered itself.
// The call runs here as written either way.
inline bool ForwardsListen(bool otherPlayerActs, bool pressRoot)
{
  return otherPlayerActs && pressRoot;
}

// Whether an OnAnimationEvent the Papyrus event gate blanks is reported to
// the server as heard: one to a world object in a cell this game does not
// host, whose source is this game's own player. The object's script runs on
// the cell's host and registered for the event on this player (the host
// forwarded that registration, ForwardsListen, and this game made it), and
// this player's graph is the only one that raises it. An event this game's
// own script takes, another actor's, and one to a quest's, an effect's or
// an actor's script are not: their scripts' games hear their own.
inline bool ReportsHeard(bool worldObject, bool hostedHere, bool fromOwnPlayer)
{
  return worldObject && !hostedHere && fromOwnPlayer;
}

// Whether a script's read of a global (GlobalVariable.GetValue) answers the
// acting player's value in place of this game's own: a player's own global
// (a shout's count of words found, a progress value) read inside another
// player's acting scope. Each game's engine holds one value of a global, its
// own player's, so the script this game runs for the acting player would
// read this game's player's. The acting player's values reach this game with
// its figure (ActingScope::FigureGlobals), and the read answers from them.
// Any other global, and any read outside such a scope, is this game's own.
inline bool ReadsActingPlayers(bool otherPlayerActs, bool ownGlobal)
{
  return otherPlayerActs && ownGlobal;
}

// The self a forwarded act names: the player (0x14, which the server reads
// as the acting player) for a static on no object or for a method on the
// acting player's figure, where the script named the player; the frame's
// self otherwise (a form's: an image space modifier, a faction)
inline uint32_t SelfOf(bool staticRow, uint32_t frameSelf, uint32_t figure)
{
  if (staticRow || (figure != 0 && frameSelf == figure)) {
    return 0x14;
  }
  return frameSelf;
}

}
