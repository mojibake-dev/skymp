#pragma once
#include "MpChangeForms.h"
#include "SpSnippetMessage.h" // SpSnippetObjectArgument
#include "wire_bridge_cxx/rules.h"
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

class WorldState;

// A script's write to a faction's relation or a base's essential flag
// (wire-rules world_forms) as the core runs and serves it, and a faction's
// relation to a players' faction, which is each player's own (wire-rules
// player_relations): the engine holds one relation per pair of factions,
// and on a game a faction every player is in is that game's own player alone.

// The players' factions by the master files: the factions (SNAM) of the
// player's base, NPC_ 0x7 (Skyrim.esm's PlayerFaction 0xdb1 among them),
// each a FACT; none without the files
std::vector<uint32_t> PlayersFactions(WorldState& worldState);

// Whether a kept write names one of the players' factions, its self or its
// other
bool NamesPlayersFaction(WorldState& worldState,
                         const MpChangeFormREFR::WorldFormWrite& write);

// The arguments a kept write's native takes, as a receiver runs it
std::vector<std::optional<
  std::variant<bool, double, std::string, SpSnippetObjectArgument>>>
WorldFormArgs(const skymp::rules::WorldFormWrite& write);

// The class and the name of a kept write's native; null for a code no build
// writes
std::pair<const char*, const char*> WorldFormNative(uint8_t call);

// A kept write by the ids of the running load order; none when a plugin it
// names is not in it
std::optional<skymp::rules::WorldFormWrite> WorldFormIds(
  WorldState& worldState, const MpChangeFormREFR::WorldFormWrite& write);

// A rule's write as the record keeps it; none when a form names no plugin of
// the running load order
std::optional<MpChangeFormREFR::WorldFormWrite> WorldFormDescs(
  WorldState& worldState, const skymp::rules::WorldFormWrite& write);
