#include "PlayerRelations.h"
#include "WorldState.h"
#include "libespm/Convert.h"
#include "libespm/Loader.h"
#include "libespm/NPC_.h"
#include <exception>

namespace {
// the player's base, as the engine names it (the player's reference is 0x14)
constexpr uint32_t kPlayerBase = 0x7;
}

std::vector<uint32_t> PlayersFactions(WorldState& worldState)
{
  std::vector<uint32_t> factions;
  if (!worldState.HasEspm()) {
    return factions;
  }
  const auto& browser = worldState.GetEspm().GetBrowser();
  const auto base = browser.LookupById(kPlayerBase);
  const auto* npc = espm::Convert<espm::NPC_>(base.rec);
  if (!npc) {
    return factions;
  }
  for (const auto& faction :
       npc->GetData(worldState.GetEspmCache()).factions) {
    const uint32_t id = base.ToGlobalId(faction.formId);
    const auto* rec = browser.LookupById(id).rec;
    if (rec && rec->GetType() == "FACT") {
      factions.push_back(id);
    }
  }
  return factions;
}

bool NamesPlayersFaction(WorldState& worldState,
                         const MpChangeFormREFR::WorldFormWrite& write)
{
  const auto ids = WorldFormIds(worldState, write);
  const auto [cls, fn] = WorldFormNative(write.call);
  const auto players = PlayersFactions(worldState);
  return ids && cls &&
    skymp::rules::player_relation_names(
           cls, fn, ids->form, ids->other,
           rust::Slice<const uint32_t>(players.data(), players.size()));
}

std::vector<std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
WorldFormArgs(const skymp::rules::WorldFormWrite& write)
{
  std::vector<std::optional<
    std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
    args;
  SpSnippetObjectArgument other;
  other.formId = write.other;
  other.type = "Faction";
  switch (write.call) {
    case 1:
    case 2:
      args = { other, write.first, write.second };
      break;
    case 3:
      args = { other, static_cast<double>(write.value) };
      break;
    default:
      args = { write.first };
      break;
  }
  return args;
}

std::pair<const char*, const char*> WorldFormNative(uint8_t call)
{
  switch (call) {
    case 1:
      return { "Faction", "SetAlly" };
    case 2:
      return { "Faction", "SetEnemy" };
    case 3:
      return { "Faction", "SetReaction" };
    case 4:
      return { "ActorBase", "SetEssential" };
    default:
      return { nullptr, nullptr };
  }
}

std::optional<skymp::rules::WorldFormWrite> WorldFormIds(
  WorldState& worldState, const MpChangeFormREFR::WorldFormWrite& write)
{
  skymp::rules::WorldFormWrite ids{};
  ids.call = write.call;
  ids.first = write.first;
  ids.second = write.second;
  ids.value = write.value;
  try {
    ids.form = write.form.ToFormId(worldState.espmFiles);
    ids.other =
      write.call != 4 ? write.other.ToFormId(worldState.espmFiles) : 0;
  } catch (const std::exception&) {
    return std::nullopt;
  }
  return ids;
}

std::optional<MpChangeFormREFR::WorldFormWrite> WorldFormDescs(
  WorldState& worldState, const skymp::rules::WorldFormWrite& write)
{
  MpChangeFormREFR::WorldFormWrite descs;
  try {
    descs.form = FormDesc::FromFormId(write.form, worldState.espmFiles);
    if (write.call != 4) {
      descs.other = FormDesc::FromFormId(write.other, worldState.espmFiles);
    }
  } catch (const std::exception&) {
    return std::nullopt;
  }
  descs.call = write.call;
  descs.first = write.first;
  descs.second = write.second;
  descs.value = write.value;
  return descs;
}
