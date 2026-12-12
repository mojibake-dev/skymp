#pragma once
#include <cstddef>
#include <cstdint>
#include <unordered_map>

// Whom a quest's NPC follows or faces (ADR-063: a quest's step is its acting
// player's). The engine turns a package's target into a reference handle for
// the actor running the package (Address Library 29846; the PackageTarget,
// CommonLibSSE-NG include/RE/T/TESPackage.h:158-187, its type at +0 and its
// stored target at +8). A target that names the player, a reference target
// of PlayerRef or a quest alias the player fills, resolves to this game's own
// player. On the game that runs a quest's NPC while the quest's acting player
// is another player (the priest that player persuaded, walking after the
// player who talked to him), that other player's figure here is the player
// the package means, so the hook (Hooks.cpp) writes the figure's handle in
// place of this game's player's. The quest's acting player's figure is
// skymp5-client's word (sync/questActing.ts, setQuestActingFigure), crossed
// once per change into the table below. A package with no quest, a quest
// whose acting player is this game's own or unknown, an actor that is a
// player (this game's own or another player's figure), a target of any
// other type, a resolve to anyone but this game's player, and a figure whose
// handle this game does not hold are the engine's own. Std only, so the
// server's T0 build reaches it by path.
namespace PackageTargetRoute {

// the quests held at most: skymp5-client's table's own cap
// (QUEST_ACTING_MAX), which never crosses more
constexpr std::size_t kMaxQuests = 512;

// this game's own player's form id
constexpr std::uint32_t kPlayer = 0x14;

// the package target types that name one reference: a reference (0) and a
// quest alias (4), the record's PTDA codes
constexpr std::int8_t kReference = 0;
constexpr std::int8_t kQuestAlias = 4;

struct Facts
{
  // the package target's type (PackageTarget::targType)
  std::int8_t targetType = -1;
  // the handle the engine wrote for the target, and this game's player's
  std::uint32_t written = 0;
  std::uint32_t playerHandle = 0;
  // the actor running the package is this game's player, or another
  // player's figure here
  bool actorIsPlayer = false;
  bool actorIsFigure = false;
  // the package's quest's acting player's figure here, from the table (0:
  // no quest, or none held for it)
  std::uint32_t actingFigure = 0;
};

// whether the resolve is the acting player's figure's in place of this
// game's player's: a target naming one reference, resolved to this game's
// player, for an actor no player is, in a quest whose acting player is
// another player
inline bool Swaps(const Facts& f)
{
  const bool namesOne =
    f.targetType == kReference || f.targetType == kQuestAlias;
  return namesOne && f.written != 0 && f.written == f.playerHandle &&
    !f.actorIsPlayer && !f.actorIsFigure && f.actingFigure != 0 &&
    f.actingFigure != kPlayer;
}

// the handle the target resolves to: the figure's when Swaps and its handle
// is held here, the engine's own otherwise
inline std::uint32_t Target(const Facts& f, std::uint32_t figureHandle)
{
  return Swaps(f) && figureHandle != 0 ? figureHandle : f.written;
}

// each quest's acting player's figure here, by the quest's form id
class ActingFigures
{
public:
  // the quest's figure held (0 lets it go); false, nothing stored, for a
  // quest of 0, this game's own player as the figure, and a new quest past
  // kMaxQuests
  bool Set(std::uint32_t quest, std::uint32_t figure)
  {
    if (quest == 0 || figure == kPlayer) {
      return false;
    }
    if (figure == 0) {
      figures.erase(quest);
      return true;
    }
    if (figures.count(quest) == 0 && figures.size() >= kMaxQuests) {
      return false;
    }
    figures[quest] = figure;
    return true;
  }
  std::uint32_t Of(std::uint32_t quest) const
  {
    const auto it = figures.find(quest);
    return it == figures.end() ? 0 : it->second;
  }
  std::size_t Size() const { return figures.size(); }

private:
  std::unordered_map<std::uint32_t, std::uint32_t> figures;
};
}
