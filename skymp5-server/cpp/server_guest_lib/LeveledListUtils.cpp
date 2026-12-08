#include "LeveledListUtils.h"
#include "EvaluateTemplate.h"
#include <algorithm>
#include <limits>
#include <optional>
#include <random>
#include <set>
#include <spdlog/spdlog.h>
#include <stdexcept>

namespace {
// The entries a single pick chooses among, from those at or under the
// level: every one when the list has "all levels" (LVLF AllLevels, 0x01) or
// the roll has no level (0); otherwise only those at the highest level among
// them, as the engine's pick (fn 14750) takes them
std::vector<const espm::LeveledListBase::Entry*> PickableAt(
  std::vector<const espm::LeveledListBase::Entry*> allowed, uint8_t flags,
  uint32_t level)
{
  if (level == 0 || (flags & espm::LeveledListBase::AllLevels) ||
      allowed.empty()) {
    return allowed;
  }
  uint32_t highest = 0;
  for (const auto* entry : allowed) {
    highest = std::max(highest, entry->level);
  }
  std::vector<const espm::LeveledListBase::Entry*> out;
  for (const auto* entry : allowed) {
    if (entry->level == highest) {
      out.push_back(entry);
    }
  }
  return out;
}

bool IsLeveledType(const espm::LookupResult& lookupRes) noexcept
{
  espm::Type type = lookupRes.rec->GetType();
  return type == espm::LVLI::kType || type == espm::LVLN::kType ||
    type == "LVSP" /* for the future leveled spell implementation */;
}
}

std::vector<LeveledListUtils::Entry> LeveledListUtils::EvaluateList(
  const espm::CombineBrowser& br, const espm::LookupResult& lookupRes,
  uint32_t pcLevel, uint8_t* chanceNoneOverride)
{
  espm::CompressedFieldsCache dummyCache;

  const espm::LeveledListBase* leveledList = nullptr;
  if (IsLeveledType(lookupRes)) {
    leveledList =
      reinterpret_cast<const espm::LeveledListBase*>(lookupRes.rec);
  }
  if (!leveledList) {
    return {};
  }
  auto data = leveledList->GetData(dummyCache);

  std::vector<Entry> res;

  int chanceNone = data.chanceNoneGlobalId ? 100 : data.chanceNone;
  if (chanceNoneOverride) {
    chanceNone = *chanceNoneOverride;
  }

  std::uniform_real_distribution<double> dist(0.0, 100.0);

  std::random_device rd;
  std::mt19937 mt(rd());
  bool none = dist(mt) < chanceNone;
  if (!none) {
    std::vector<const espm::LeveledListBase::Entry*> entriesAllowed;
    for (size_t i = 0; i < data.numEntries; ++i) {
      if (!pcLevel || data.entries[i].level <= pcLevel) {
        entriesAllowed.push_back(&data.entries[i]);
      }
    }

    bool useRandomEntry =
      !(data.leveledItemFlags & espm::LeveledListBase::UseAll);
    if (useRandomEntry && !entriesAllowed.empty()) {
      const auto pickable =
        PickableAt(entriesAllowed, data.leveledItemFlags, pcLevel);
      std::uniform_int_distribution<int> dist(0, pickable.size() - 1);
      auto entry = pickable[dist(mt)];

      uint32_t formId = lookupRes.ToGlobalId(entry->formId);
      res.push_back({ formId, entry->count });
    } else {
      for (auto entry : entriesAllowed) {
        uint32_t formId = lookupRes.ToGlobalId(entry->formId);
        res.push_back({ formId, entry->count });
      }
    }
  }
  return res;
}

std::map<uint32_t, uint32_t> LeveledListUtils::EvaluateListRecurse(
  const espm::CombineBrowser& br, const espm::LookupResult& lookupRes,
  uint32_t countMult, uint32_t pcLevel, uint8_t* chanceNoneOverride)
{
  espm::CompressedFieldsCache dummyCache;

  const espm::LeveledListBase* leveledList = nullptr;
  if (IsLeveledType(lookupRes)) {
    leveledList =
      reinterpret_cast<const espm::LeveledListBase*>(lookupRes.rec);
  }

  bool calcForEach = leveledList &&
    (leveledList->GetData(dummyCache).leveledItemFlags &
     espm::LeveledListBase::Each);

  if (calcForEach && countMult != 1) {
    std::map<uint32_t, uint32_t> res;
    for (uint32_t i = 0; i < countMult; ++i) {
      auto stepRes = EvaluateListRecurse(br, lookupRes, 1, pcLevel);
      for (auto& p : stepRes) {
        res[p.first] += p.second;
      }
    }
    return res;
  }

  std::map<uint32_t, uint32_t> res;
  auto firstEvalRes = EvaluateList(br, lookupRes, pcLevel, chanceNoneOverride);
  for (auto& e : firstEvalRes) {
    auto eLookupRes = br.LookupById(e.formId);
    if (!eLookupRes.rec) {
      continue;
    }
    if (IsLeveledType(eLookupRes)) {
      // the entry's count is the nested list's multiplier (UESP, LVLO:
      // count; a child with "calculate for each item in count" rolls once
      // per count, else once times the count): LItemBanditWeaponArrows
      // names BaseArrowIron75 x20, which gave one arrow at most while the
      // count was dropped here
      auto childRes = EvaluateListRecurse(
        br, eLookupRes, std::max<uint32_t>(1, e.count), pcLevel);
      for (auto& p : childRes) {
        res[p.first] += p.second;
      }

    } else {
      res[e.formId] += e.count;
    }
  }

  if (countMult != 1 && !calcForEach) {
    for (auto& p : res) {
      p.second *= countMult;
    }
  }

  return res;
}

std::vector<uint32_t> LeveledListUtils::EvaluateTemplateChain(
  const espm::CombineBrowser& browser, const espm::LookupResult& headNpc,
  uint32_t pcLevel)
{
  std::vector<uint32_t> result;
  auto npcCursor = ConvertToNpc(headNpc);
  if (!npcCursor) {
    spdlog::error("EvaluateTemplateChain: NPC_ expected");
    return result;
  }

  uint32_t cursorFileIdx = headNpc.fileIdx;
  result.push_back(headNpc.ToGlobalId(headNpc.rec->GetId()));

  while (true) {
    uint32_t templateId = GetBaseTemplateId(npcCursor, cursorFileIdx, browser);
    if (templateId == 0) {
      break; // End if no base template
    }

    espm::LookupResult templateResult = browser.LookupById(templateId);

    if (!templateResult.rec) {
      spdlog::error("EvaluateTemplateChain: Not found template record");
      return result;
    }

    UpdateCursorAndResult(templateId, templateResult, npcCursor, cursorFileIdx,
                          result, browser, pcLevel);
  }

  return result;
}

const espm::NPC_* LeveledListUtils::ConvertToNpc(
  const espm::LookupResult& lookupResult)
{
  return espm::Convert<espm::NPC_>(lookupResult.rec);
}

uint32_t LeveledListUtils::FirstLeveledPick(const espm::CombineBrowser& br,
                                            const std::vector<uint32_t>& chain)
{
  for (size_t i = 0; i + 1 < chain.size(); ++i) {
    const auto lookupRes = br.LookupById(chain[i]);
    const auto* npc = ConvertToNpc(lookupRes);
    if (!npc) {
      return 0;
    }
    const uint32_t templateId = GetBaseTemplateId(npc, lookupRes.fileIdx, br);
    if (templateId == 0) {
      return 0;
    }
    const auto templateRes = br.LookupById(templateId);
    if (templateRes.rec && templateRes.rec->GetType() == espm::LVLN::kType) {
      return chain[i + 1];
    }
  }
  return 0;
}

namespace {
// Reach's walk over one list: its entries' bases appended once each, a
// nested list followed while it lies within the depth and was not walked
// before. Each list reads its record through a cache of its own, so a
// nested read never moves the entries the outer loop still holds.
void ReachInto(const espm::CombineBrowser& br, const espm::LookupResult& list,
               size_t depth, std::set<uint32_t>& lists,
               std::vector<uint32_t>& bases)
{
  espm::CompressedFieldsCache cache;
  const auto* leveled =
    reinterpret_cast<const espm::LeveledListBase*>(list.rec);
  const auto data = leveled->GetData(cache);
  for (size_t i = 0; i < data.numEntries; ++i) {
    const uint32_t formId = list.ToGlobalId(data.entries[i].formId);
    const auto entry = br.LookupById(formId);
    if (!entry.rec) {
      continue;
    }
    if (IsLeveledType(entry)) {
      if (depth < LeveledListUtils::kReachDepth &&
          lists.insert(formId).second) {
        ReachInto(br, entry, depth + 1, lists, bases);
      }
      continue;
    }
    if (std::find(bases.begin(), bases.end(), formId) == bases.end()) {
      bases.push_back(formId);
    }
  }
}
}

namespace {
constexpr uint64_t kMostCap = std::numeric_limits<uint32_t>::max();

// MostOf's walk over one list, `path` the lists above it
uint64_t MostOfInto(const espm::CombineBrowser& br,
                    const espm::LookupResult& list, uint32_t baseId,
                    size_t depth, std::vector<uint32_t>& path)
{
  espm::CompressedFieldsCache cache;
  const auto* leveled =
    reinterpret_cast<const espm::LeveledListBase*>(list.rec);
  const auto data = leveled->GetData(cache);
  const bool useAll =
    (data.leveledItemFlags & espm::LeveledListBase::UseAll) != 0;
  uint64_t most = 0;
  for (size_t i = 0; i < data.numEntries; ++i) {
    const uint32_t formId = list.ToGlobalId(data.entries[i].formId);
    const uint64_t count = data.entries[i].count;
    uint64_t gives = 0;
    if (formId == baseId) {
      gives = 1;
    } else {
      const auto entry = br.LookupById(formId);
      if (entry.rec && IsLeveledType(entry) &&
          depth < LeveledListUtils::kReachDepth &&
          std::find(path.begin(), path.end(), formId) == path.end()) {
        path.push_back(formId);
        gives = MostOfInto(br, entry, baseId, depth + 1, path);
        path.pop_back();
      }
    }
    const uint64_t entryMost = std::min(gives * count, kMostCap);
    most = useAll ? std::min(most + entryMost, kMostCap)
                  : std::max(most, entryMost);
  }
  return most;
}
}

uint32_t LeveledListUtils::MostOf(const espm::CombineBrowser& br,
                                  const espm::LookupResult& lookupRes,
                                  uint32_t baseId)
{
  if (!lookupRes.rec || !IsLeveledType(lookupRes)) {
    return 0;
  }
  std::vector<uint32_t> path = { lookupRes.ToGlobalId(
    lookupRes.rec->GetId()) };
  return static_cast<uint32_t>(MostOfInto(br, lookupRes, baseId, 0, path));
}

namespace {
// RollsOneItem's walk over one list reached at `level`, `path` the lists
// above it
bool RollsOneItemInto(const espm::CombineBrowser& br,
                      const espm::LookupResult& list, uint32_t level,
                      size_t depth, std::vector<uint32_t>& path)
{
  espm::CompressedFieldsCache cache;
  const auto* leveled =
    reinterpret_cast<const espm::LeveledListBase*>(list.rec);
  const auto data = leveled->GetData(cache);
  if (data.chanceNone != 0 || data.chanceNoneGlobalId != 0 ||
      (data.leveledItemFlags & espm::LeveledListBase::UseAll) ||
      data.numEntries == 0) {
    return false;
  }
  bool reachable = false;
  for (size_t i = 0; i < data.numEntries; ++i) {
    const auto& entry = data.entries[i];
    if (entry.count != 1) {
      return false;
    }
    reachable = reachable || entry.level <= level;
    const uint32_t formId = list.ToGlobalId(entry.formId);
    const auto form = br.LookupById(formId);
    if (!form.rec) {
      return false;
    }
    if (!IsLeveledType(form)) {
      continue;
    }
    if (depth >= LeveledListUtils::kReachDepth ||
        std::find(path.begin(), path.end(), formId) != path.end()) {
      return false;
    }
    path.push_back(formId);
    const bool one = RollsOneItemInto(
      br, form, std::max<uint32_t>(level, entry.level), depth + 1, path);
    path.pop_back();
    if (!one) {
      return false;
    }
  }
  return reachable;
}
}

bool LeveledListUtils::RollsOneItem(const espm::CombineBrowser& br,
                                    const espm::LookupResult& lookupRes)
{
  if (!lookupRes.rec || !IsLeveledType(lookupRes)) {
    return false;
  }
  std::vector<uint32_t> path = { lookupRes.ToGlobalId(
    lookupRes.rec->GetId()) };
  return RollsOneItemInto(br, lookupRes, 1, 0, path);
}

std::vector<uint32_t> LeveledListUtils::Reach(
  const espm::CombineBrowser& br, const espm::LookupResult& lookupRes)
{
  std::vector<uint32_t> bases;
  if (!lookupRes.rec || !IsLeveledType(lookupRes)) {
    return bases;
  }
  std::set<uint32_t> lists = { lookupRes.ToGlobalId(lookupRes.rec->GetId()) };
  ReachInto(br, lookupRes, 0, lists, bases);
  return bases;
}

uint32_t LeveledListUtils::GetBaseTemplateId(
  const espm::NPC_* cursor, uint32_t fileIdx,
  const espm::CombineBrowser& browser)
{
  espm::CompressedFieldsCache dummyCache;
  auto data = cursor->GetData(dummyCache);
  if (!data.baseTemplate) {
    return 0; // Indicates there's no base template
  }

  auto lookupRes = espm::LookupResult(&browser, cursor, fileIdx);
  return lookupRes.ToGlobalId(data.baseTemplate);
}

void LeveledListUtils::UpdateCursorAndResult(
  uint32_t templateId, espm::LookupResult& templateResult,
  const espm::NPC_*& cursor, uint32_t& cursorFileIdx,
  std::vector<uint32_t>& result, const espm::CombineBrowser& browser,
  uint32_t pcLevel)
{
  if (auto npc = espm::Convert<espm::NPC_>(templateResult.rec)) {
    result.push_back(templateId);
    cursor = npc;
    cursorFileIdx = templateResult.fileIdx;
  } else if (auto lvln = espm::Convert<espm::LVLN>(templateResult.rec)) {
    auto selectedNpcId =
      EvaluateAndSelectNpcId(browser, templateResult, pcLevel);
    if (selectedNpcId == 0) {
      return;
    }

    auto npcLookupRes = browser.LookupById(selectedNpcId);
    cursor = espm::Convert<espm::NPC_>(npcLookupRes.rec);
    result.push_back(selectedNpcId);
    cursorFileIdx = npcLookupRes.fileIdx;
  } else {
    spdlog::error("EvaluateTemplateChain: Not found template record");
  }
}

uint32_t LeveledListUtils::EvaluateAndSelectNpcId(
  const espm::CombineBrowser& browser,
  const espm::LookupResult& templateResult, uint32_t pcLevel)
{
  auto countByFormId =
    LeveledListUtils::EvaluateListRecurse(browser, templateResult, 1, pcLevel);

  if (countByFormId.empty()) {
    spdlog::error(
      "EvaluateTemplateChain: EvaluateListRecurse returned empty map");
    return 0;
  }

  if (countByFormId.size() > 1) {
    spdlog::warn("EvaluateTemplateChain: EvaluateListRecurse returned more "
                 "than 1 result, omitting other results");
  }

  // Return the id of the first npc in the map
  return countByFormId.begin()->first;
}
