#pragma once
#include "ScriptStateTypes.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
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
  return std::find(oneTime.doneFor.begin(), oneTime.doneFor.end(), player) !=
    oneTime.doneFor.end();
}

namespace Detail {
inline ScriptStateImageScript* ScriptOf(ScriptStateImage& image,
                                        const std::string& type)
{
  for (auto& script : image.scripts) {
    if (script.type == type) {
      return &script;
    }
  }
  return nullptr;
}

inline const ScriptStateObject* RecordOf(
  const std::vector<ScriptStateObject>& scripts, const std::string& type)
{
  for (const auto& script : scripts) {
    if (script.type == type) {
      return &script;
    }
  }
  return nullptr;
}
}

// a visit's marked record taken into the object's one-time record: the
// visit's pre-image adds each field the record does not hold yet with its
// value before the visit (a field an earlier marked visit holds keeps its
// earlier pre-image value, the one before the first visit that changed it);
// `made` is rebuilt as every held field's value in the marked record
// (`scripts`, the scripts as the owner read them at the visit's end, matched
// by exact type and a variable by its index; the object's own disabled flag
// as `disabledNow` when the pre-image holds one); the player joins
// `doneFor` once, while the record names fewer than kDoneForMax. Always true:
// a marked record is taken whole
inline bool Merge(std::optional<ScriptOneTime>& oneTime,
                  const ScriptStateImage& pre,
                  const std::vector<ScriptStateObject>& scripts,
                  bool disabledNow, uint32_t player)
{
  if (!oneTime) {
    oneTime.emplace();
  }
  auto& kept = oneTime->pre;
  for (const auto& script : pre.scripts) {
    ScriptStateImageScript* into = Detail::ScriptOf(kept, script.type);
    if (!into) {
      kept.scripts.push_back(script);
      continue;
    }
    if (!into->state && script.state) {
      into->state = script.state;
    }
    for (const auto& var : script.vars) {
      const bool held = std::any_of(
        into->vars.begin(), into->vars.end(),
        [&](const ScriptStateImageVar& v) { return v.at == var.at; });
      if (!held) {
        into->vars.push_back(var);
      }
    }
  }
  if (!kept.disabled && pre.disabled) {
    kept.disabled = pre.disabled;
  }
  ScriptStateImage made;
  for (const auto& field : kept.scripts) {
    const ScriptStateObject* read = Detail::RecordOf(scripts, field.type);
    if (!read) {
      continue;
    }
    ScriptStateImageScript script;
    script.type = field.type;
    if (field.state) {
      script.state = read->state;
    }
    for (const auto& var : field.vars) {
      if (var.at < read->vars.size()) {
        ScriptStateImageVar value;
        value.at = var.at;
        value.v = read->vars[var.at];
        script.vars.push_back(std::move(value));
      }
    }
    made.scripts.push_back(std::move(script));
  }
  if (kept.disabled) {
    made.disabled = disabledNow;
  }
  oneTime->made = std::move(made);
  if (!Done(*oneTime, player) && oneTime->doneFor.size() < kDoneForMax) {
    oneTime->doneFor.push_back(player);
  }
  return true;
}

// whether the object's own on and off is each player's: a marked visit
// changed it
inline bool OnOffPerPlayer(const std::optional<ScriptOneTime>& oneTime)
{
  return oneTime && oneTime->pre.disabled.has_value();
}

// the object's own disabled flag as `player`'s game is to hold it: the
// record's (`disabled`) for a player in `doneFor` and wherever no marked
// visit changed it, the pre-image's for a player outside `doneFor`
inline bool DisabledFor(const std::optional<ScriptOneTime>& oneTime,
                        bool disabled, uint32_t player)
{
  if (!OnOffPerPlayer(oneTime) || Done(*oneTime, player)) {
    return disabled;
  }
  return *oneTime->pre.disabled;
}
}
