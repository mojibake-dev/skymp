#pragma once
#include "libespm/Combiner.h"
#include "libespm/espm.h"
#include <cstdint>
#include <map>
#include <vector>

class LeveledListUtils
{
public:
  struct Entry
  {
    uint32_t formId = 0;
    uint32_t count = 0;
  };

  // It seems that pcLevel=0 makes it thinking that pcLevel=maximum possible pc
  // level
  static std::vector<Entry> EvaluateList(
    const espm::CombineBrowser& br, const espm::LookupResult& lookupRes,
    uint32_t pcLevel = 0, uint8_t* chanceNoneOverride = nullptr);

  static std::map<uint32_t, uint32_t> EvaluateListRecurse(
    const espm::CombineBrowser& br, const espm::LookupResult& lookupRes,
    uint32_t countMult = 1, uint32_t pcLevel = 0,
    uint8_t* chanceNoneOverride = nullptr);

  static std::vector<uint32_t> EvaluateTemplateChain(
    const espm::CombineBrowser& br, const espm::LookupResult& headNpc,
    uint32_t pcLevel);

  // ADR-049: the NPC_ a chain's first LVLN
  // template resolved to (the element after the first element whose base
  // template is an LVLN), the pick an engine's leveled roll is pinned to;
  // 0 when no template in the chain is leveled.
  static uint32_t FirstLeveledPick(const espm::CombineBrowser& br,
                                   const std::vector<uint32_t>& chain);

  // every base the leveled
  // list can roll, whatever the player's level, the chance of none or the
  // list's flags: each entry's form made global as EvaluateList makes it, a
  // nested leveled list followed (to kReachDepth levels below the list, each
  // list once, so a cycle ends), an entry no record answers skipped; each
  // base once, never a list. Empty for a form that is no leveled list.
  static constexpr size_t kReachDepth = 16;
  static std::vector<uint32_t> Reach(const espm::CombineBrowser& br,
                                     const espm::LookupResult& lookupRes);

  // the most of `baseId` one roll of the list can give, whatever the
  // player's level or the chance of none: an entry gives its count times
  // what its form gives (one for the base itself, a nested list's own most,
  // followed to kReachDepth levels below the list; a list already on the
  // walk's path gives nothing, so a cycle ends); under the list's UseAll flag
  // its entries' sum, else its largest entry's. 0 for a form that is no
  // leveled list or cannot give that base; at most UINT32_MAX
  static uint32_t MostOf(const espm::CombineBrowser& br,
                         const espm::LookupResult& lookupRes, uint32_t baseId);

  // ADR-049: whether every roll of the leveled list at a level of 1 or more
  // gives exactly one item, a count of one (a placed leveled item the server
  // rolls, whose fate names one base): no chance of none and no chance-none
  // global, no UseAll, every entry's count 1 and its form a record, and at
  // every level a roll can reach a list at, an entry at or under it (the
  // list's own lowest entry at level 1 or under; a nested list's at or
  // under the level of the entry that names it), each nested list walked the
  // same, to kReachDepth levels below the list; a list already on the walk's
  // path, a cycle, gives false. False for a form that is no leveled list
  static bool RollsOneItem(const espm::CombineBrowser& br,
                           const espm::LookupResult& lookupRes);

private:
  static const espm::NPC_* ConvertToNpc(
    const espm::LookupResult& lookupResult);

  static uint32_t GetBaseTemplateId(const espm::NPC_* cursor, uint32_t fileIdx,
                                    const espm::CombineBrowser& browser);

  static void UpdateCursorAndResult(uint32_t templateId,
                                    espm::LookupResult& templateResult,
                                    const espm::NPC_*& cursor,
                                    uint32_t& cursorFileIdx,
                                    std::vector<uint32_t>& result,
                                    const espm::CombineBrowser& browser,
                                    uint32_t pcLevel);

  static uint32_t EvaluateAndSelectNpcId(
    const espm::CombineBrowser& browser,
    const espm::LookupResult& templateResult, uint32_t pcLevel);
};
