#pragma once
#include "ScriptStateTypes.h"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <tuple>
#include <vector>

// ADR-097 decision 2 (a world object's one-time work is the player's whose
// visit taught it): the one-time record the server keeps beside an
// object's script record (ScriptStateRecord::oneTime). A visit is a player's
// stay at the object, from the walk-up whose stack teaches that player
// something it keeps (Game.TeachWord, Actor.AddSpell, Actor.AddShout on that
// player) to that player's walk-out; an activation's visit is its own
// stacks. The owner's record at the visit's end names the player (madeFor)
// and carries the visit's pre-image, the values the fields the visit changed
// held at its walk-up. The record keeps, per field the marked visits
// changed (a script's state, a variable by its index, the object's own
// disabled flag):
// - `pre`, the field's value before the first visit that changed it, the
//   image a player outside `doneFor` gets
// - `made`, the field's value as the latest marked record left it, the
//   image a player in `doneFor` gets
// - `doneFor`, the players whose visits marked the object, each once
// Anything changed outside a marked visit stays the world's. R2 with a
// consistency check (wire-rules script_state::made_for): the owner's word,
// taken for its own player or a player whose act on the object the server
// relayed to it. Header only and std only past the message shapes, so T0
// reaches it by path.
struct ScriptOneTime
{
  template <class Archive>
  void Serialize(Archive& archive)
  {
    archive.Serialize("pre", pre)
      .Serialize("made", made)
      .Serialize("doneFor", doneFor);
  }
  auto ToTuple() const { return std::make_tuple(pre, made, doneFor); }
  friend bool operator==(const ScriptOneTime& lhs, const ScriptOneTime& rhs)
  {
    return lhs.ToTuple() == rhs.ToTuple();
  }
  friend bool operator<(const ScriptOneTime& lhs, const ScriptOneTime& rhs)
  {
    return lhs.ToTuple() < rhs.ToTuple();
  }

  ScriptStateImage pre;
  ScriptStateImage made;
  std::vector<uint32_t> doneFor; // players' server ids, each once
};

namespace OneTime {

// the players one record names at most (wire-schema cap::DONE_FOR)
constexpr size_t kDoneForMax = 256;

// whether `player`'s visit marked the object
inline bool Done(const ScriptOneTime& oneTime, uint32_t player)
{
  (void)oneTime;
  (void)player;
  return false;
}

// a visit's marked record taken into the object's one-time record: true
// when it was
inline bool Merge(std::optional<ScriptOneTime>& oneTime,
                  const ScriptStateImage& pre,
                  const std::vector<ScriptStateObject>& scripts,
                  bool disabledNow, uint32_t player)
{
  (void)oneTime;
  (void)pre;
  (void)scripts;
  (void)disabledNow;
  (void)player;
  return false;
}

// the object's own disabled flag as `player`'s game is to hold it
inline bool DisabledFor(const std::optional<ScriptOneTime>& oneTime,
                        bool disabled, uint32_t player)
{
  (void)oneTime;
  (void)player;
  return disabled;
}

// whether the object's own on and off is each player's: a marked visit
// changed it
inline bool OnOffPerPlayer(const std::optional<ScriptOneTime>& oneTime)
{
  (void)oneTime;
  return false;
}
}
