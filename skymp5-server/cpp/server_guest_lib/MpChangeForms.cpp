#include "MpChangeForms.h"
#include "JsonUtils.h"
#include "archives/JsonOutputArchive.h"
#include "archives/SimdJsonInputArchive.h"
#include <algorithm>
#include <limits>
#include <spdlog/spdlog.h>

namespace {
std::vector<std::string> ToStringArray(const std::vector<FormDesc>& formDescs)
{
  std::vector<std::string> res(formDescs.size());
  std::transform(formDescs.begin(), formDescs.end(), res.begin(),
                 [](const FormDesc& v) { return v.ToString(); });
  return res;
}

std::vector<FormDesc> ToFormDescsArray(const std::vector<std::string>& strings)
{
  std::vector<FormDesc> res(strings.size());
  std::transform(strings.begin(), strings.end(), res.begin(),
                 [](const std::string& v) { return FormDesc::FromString(v); });
  return res;
}

// The record's forms as "<hex>:<plugin>" (ADR-043, shape b). The twelve raw
// fields are converted here, at the record boundary, so the wire and every
// runtime API keep their uint32: the inventory entries' baseId,
// enchantmentId and poisonId (under inv and under equipmentDump.inv), the
// equipment's four spell slots and learnedSpells in place; the appearance's
// race, head parts and texture set as the sibling `appearanceForms`, since
// appearanceDump is an Appearance's JSON as text, which MpActor and the
// legacy readers parse by the numbers: the dump keeps the numbers of the
// order it was saved under, the sibling carries the plugin-relative truth and
// overrides them on read.

// "<hex>:<plugin>" for a runtime id under an order; nullopt for an id no file
// of the order holds, which a record should not carry (the caller logs it)
std::optional<std::string> Describe(uint32_t formId, const EspmFileList& files)
{
  try {
    return FormDesc::FromFormId(formId, files).ToString();
  } catch (std::exception&) {
    return std::nullopt;
  }
}

// The runtime id of a stored form under an order; nullopt when its plugin is
// not in the order
std::optional<uint32_t> Resolve(const FormDesc& form,
                                const EspmFileList& files)
{
  try {
    return form.ToFormId(files);
  } catch (std::exception&) {
    return std::nullopt;
  }
}

const UnresolvedForm* FindUnresolved(
  const std::vector<UnresolvedForm>& unresolved, const char* field)
{
  for (const auto& entry : unresolved) {
    if (entry.field == field) {
      return &entry;
    }
  }
  return nullptr;
}

constexpr const char* kEntryForms[] = { "baseId", "enchantmentId",
                                        "poisonId" };
// An entry's created forms (CreatedForm.h); each effect's MGEF is a load
// order form id, described and resolved as the entry's own ids are
constexpr const char* kEntryCreated[] = { "createdBase", "createdEnchantment",
                                          "createdPoison" };

// The MGEF of every effect of an entry's created forms, each passed to
// `visit` (the effect's "mgef" value); false as soon as `visit` refuses one
template <class Visit>
bool VisitCreatedEffects(nlohmann::json& entry, Visit visit)
{
  for (const char* key : kEntryCreated) {
    auto form = entry.find(key);
    if (form == entry.end() || !form->is_object()) {
      continue;
    }
    auto effects = form->find("effects");
    if (effects == form->end() || !effects->is_array()) {
      continue;
    }
    for (auto& effect : *effects) {
      auto mgef = effect.find("mgef");
      if (mgef != effect.end() && !visit(key, *mgef)) {
        return false;
      }
    }
  }
  return true;
}
constexpr const char* kSpellSlots[] = { "leftSpell", "rightSpell",
                                        "voiceSpell", "instantSpell" };

// An inventory's JSON (Inventory::ToJson's shape) with its entries' forms
// described. An entry a file of the order does not hold is dropped with an
// error (a raw id in a record is a bug under ADR-043); the entries parked
// under `field` are written back after the live ones.
void DescribeInventory(nlohmann::json& inv, const EspmFileList& files,
                       const std::vector<UnresolvedForm>& unresolved,
                       const char* field, const std::string& record)
{
  auto kept = nlohmann::json::array();
  auto entries = inv.find("entries");
  if (entries != inv.end() && entries->is_array()) {
    for (auto& entry : *entries) {
      bool described = true;
      for (const char* key : kEntryForms) {
        auto value = entry.find(key);
        if (value == entry.end() || !value->is_number()) {
          continue;
        }
        const uint32_t formId = value->get<uint32_t>();
        const auto desc = Describe(formId, files);
        if (!desc) {
          spdlog::error("MpChangeForm::ToJson {} - {} entry's {} {:#x} "
                        "belongs to no loaded plugin, dropping the entry",
                        record, field, key, formId);
          described = false;
          break;
        }
        *value = *desc;
      }
      if (described) {
        described = VisitCreatedEffects(
          entry, [&](const char* key, nlohmann::json& mgef) {
            if (!mgef.is_number()) {
              return true;
            }
            const uint32_t formId = mgef.get<uint32_t>();
            const auto desc = Describe(formId, files);
            if (!desc) {
              spdlog::error("MpChangeForm::ToJson {} - {} entry's {} effect "
                            "{:#x} belongs to no loaded plugin, dropping the "
                            "entry",
                            record, field, key, formId);
              return false;
            }
            mgef = *desc;
            return true;
          });
      }
      if (described) {
        kept.push_back(std::move(entry));
      }
    }
  }
  for (const auto& parked : unresolved) {
    if (parked.field == field) {
      kept.push_back(nlohmann::json::parse(parked.entry));
    }
  }
  inv["entries"] = std::move(kept);
}

// The inverse: a stored inventory's entries resolved under the running
// order. An entry whose base, enchantment or poison names a plugin the order
// lacks is parked whole under `field`, as written.
void ResolveInventory(nlohmann::json& inv, const EspmFileList& files,
                      std::vector<UnresolvedForm>& unresolved,
                      const char* field)
{
  auto entries = inv.find("entries");
  if (entries == inv.end() || !entries->is_array()) {
    return;
  }
  auto kept = nlohmann::json::array();
  for (const auto& entry : *entries) {
    nlohmann::json resolved = entry;
    std::optional<FormDesc> missing;
    for (const char* key : kEntryForms) {
      auto value = resolved.find(key);
      if (value == resolved.end() || !value->is_string()) {
        continue;
      }
      const FormDesc form = FormDesc::FromString(value->get<std::string>());
      const auto formId = Resolve(form, files);
      if (!formId) {
        missing = form;
        break;
      }
      *value = *formId;
    }
    if (!missing) {
      VisitCreatedEffects(resolved, [&](const char*, nlohmann::json& mgef) {
        if (!mgef.is_string()) {
          return true;
        }
        const FormDesc form = FormDesc::FromString(mgef.get<std::string>());
        const auto formId = Resolve(form, files);
        if (!formId) {
          missing = form;
          return false;
        }
        mgef = *formId;
        return true;
      });
    }
    if (missing) {
      unresolved.push_back(UnresolvedForm{ field, *missing, entry.dump() });
    } else {
      kept.push_back(std::move(resolved));
    }
  }
  *entries = std::move(kept);
}

// A scalar form field described: the runtime value when it holds one, else
// the form parked under `field` if any; absent (an empty spell slot) or
// unplaceable, the key is left out
void DescribeScalar(nlohmann::json& object, const char* field,
                    std::optional<uint32_t> value, const EspmFileList& files,
                    const std::vector<UnresolvedForm>& unresolved,
                    const std::string& record)
{
  if (!value || *value == 0) {
    if (const auto* parked = FindUnresolved(unresolved, field)) {
      object[field] = parked->form.ToString();
      return;
    }
    if (!value) {
      object.erase(field);
      return;
    }
  }
  if (const auto desc = Describe(*value, files)) {
    object[field] = *desc;
    return;
  }
  spdlog::error("MpChangeForm::ToJson {} - {} {:#x} belongs to no loaded "
                "plugin, writing none",
                record, field, *value);
  object.erase(field);
}

// A stored scalar form under the running order: its runtime id, or 0 with
// the form parked under `field`
uint32_t ResolveScalar(const nlohmann::json& object, const char* field,
                       const EspmFileList& files,
                       std::vector<UnresolvedForm>& unresolved)
{
  auto it = object.find(field);
  if (it == object.end() || !it->is_string()) {
    return 0;
  }
  const FormDesc form = FormDesc::FromString(it->get<std::string>());
  if (const auto formId = Resolve(form, files)) {
    return *formId;
  }
  unresolved.push_back(UnresolvedForm{ field, form, "" });
  return 0;
}

void DescribeAppearance(nlohmann::json& res, const MpChangeForm& changeForm,
                        const EspmFileList& files, const std::string& record)
{
  if (changeForm.appearanceDump.empty()) {
    return;
  }
  const nlohmann::json dump =
    nlohmann::json::parse(changeForm.appearanceDump, nullptr, false);
  if (!dump.is_object()) {
    return;
  }

  auto forms = nlohmann::json::object();
  for (const char* field : { "raceId", "headTextureSetId" }) {
    std::optional<uint32_t> value;
    if (auto it = dump.find(field); it != dump.end() && it->is_number()) {
      value = it->get<uint32_t>();
    }
    if (value) {
      DescribeScalar(forms, field, value, files, changeForm.unresolved,
                     record);
    } else if (const auto* parked =
                 FindUnresolved(changeForm.unresolved, field)) {
      forms[field] = parked->form.ToString();
    }
  }

  auto parts = nlohmann::json::array();
  if (auto it = dump.find("headpartIds"); it != dump.end() && it->is_array()) {
    for (const auto& part : *it) {
      if (!part.is_number()) {
        continue;
      }
      const uint32_t formId = part.get<uint32_t>();
      if (const auto desc = Describe(formId, files)) {
        parts.push_back(*desc);
      } else {
        spdlog::error("MpChangeForm::ToJson {} - head part {:#x} belongs to "
                      "no loaded plugin, dropping it",
                      record, formId);
      }
    }
  }
  for (const auto& parked : changeForm.unresolved) {
    if (parked.field == "headpartIds") {
      parts.push_back(parked.form.ToString());
    }
  }
  forms["headpartIds"] = std::move(parts);
  res["appearanceForms"] = std::move(forms);
}

// appearanceForms resolved under the running order into the dump's numbers;
// the dump is rewritten only when a number moves, so a record read under the
// order it was saved in keeps its text byte for byte
void ResolveAppearance(MpChangeForm& res, const nlohmann::json& forms,
                       const EspmFileList& files)
{
  if (res.appearanceDump.empty() || !forms.is_object()) {
    return;
  }
  nlohmann::json dump =
    nlohmann::json::parse(res.appearanceDump, nullptr, false);
  if (!dump.is_object()) {
    return;
  }
  const nlohmann::json before = dump;

  dump["raceId"] = ResolveScalar(forms, "raceId", files, res.unresolved);
  dump["headTextureSetId"] =
    ResolveScalar(forms, "headTextureSetId", files, res.unresolved);

  auto parts = nlohmann::json::array();
  if (auto it = forms.find("headpartIds");
      it != forms.end() && it->is_array()) {
    for (const auto& part : *it) {
      if (!part.is_string()) {
        continue;
      }
      const FormDesc form = FormDesc::FromString(part.get<std::string>());
      if (const auto formId = Resolve(form, files)) {
        parts.push_back(*formId);
      } else {
        res.unresolved.push_back(UnresolvedForm{ "headpartIds", form, "" });
      }
    }
  }
  dump["headpartIds"] = std::move(parts);

  if (dump != before) {
    res.appearanceDump = dump.dump();
  }
}

void DescribeLearnedSpells(nlohmann::json& res, const MpChangeForm& changeForm,
                           const EspmFileList& files,
                           const std::string& record)
{
  auto spells = nlohmann::json::array();
  for (const uint32_t formId : changeForm.learnedSpells.GetLearnedSpells()) {
    if (const auto desc = Describe(formId, files)) {
      spells.push_back(*desc);
    } else {
      spdlog::error("MpChangeForm::ToJson {} - learned spell {:#x} belongs "
                    "to no loaded plugin, dropping it",
                    record, formId);
    }
  }
  for (const auto& parked : changeForm.unresolved) {
    if (parked.field == "learnedSpells") {
      spells.push_back(parked.form.ToString());
    }
  }
  res["learnedSpells"] = std::move(spells);
}

// skill books: the read books as the spells
// are written, each a form of the running order
void DescribeReadBooks(nlohmann::json& res, const MpChangeForm& changeForm,
                       const EspmFileList& files, const std::string& record)
{
  auto books = nlohmann::json::array();
  for (const uint32_t formId : changeForm.readBooks.GetReadBooks()) {
    if (const auto desc = Describe(formId, files)) {
      books.push_back(*desc);
    } else {
      spdlog::error("MpChangeForm::ToJson {} - read book {:#x} belongs to "
                    "no loaded plugin, dropping it",
                    record, formId);
    }
  }
  for (const auto& parked : changeForm.unresolved) {
    if (parked.field == "readBooks") {
      books.push_back(parked.form.ToString());
    }
  }
  res["readBooks"] = std::move(books);
}

// Every stored form of the written record as "<hex>:<plugin>" under `files`,
// and the version mark that says so
void DescribeForms(nlohmann::json& res, const MpChangeForm& changeForm,
                   const EspmFileList& files)
{
  const std::string record = changeForm.formDesc.ToString();
  res["formVersion"] = MpChangeForm::kFormVersion;

  DescribeInventory(res["inv"], files, changeForm.unresolved, "inv", record);

  nlohmann::json& equipment = res["equipmentDump"];
  DescribeInventory(equipment["inv"], files, changeForm.unresolved,
                    "equipment.inv", record);
  for (const char* slot : kSpellSlots) {
    std::optional<uint32_t> value;
    if (auto it = equipment.find(slot);
        it != equipment.end() && it->is_number()) {
      value = it->get<uint32_t>();
    }
    DescribeScalar(equipment, slot, value, files, changeForm.unresolved,
                   record);
  }

  DescribeLearnedSpells(res, changeForm, files, record);
  DescribeReadBooks(res, changeForm, files, record);
  DescribeAppearance(res, changeForm, files, record);
}

// The stored equipment resolved under the running order: its inventory and
// its four spell slots; a slot naming a plugin the order lacks is parked and
// left empty
void ResolveEquipment(nlohmann::json& equipment, const EspmFileList& files,
                      std::vector<UnresolvedForm>& unresolved)
{
  if (auto it = equipment.find("inv");
      it != equipment.end() && it->is_object()) {
    ResolveInventory(*it, files, unresolved, "equipment.inv");
  }
  for (const char* slot : kSpellSlots) {
    auto it = equipment.find(slot);
    if (it == equipment.end() || !it->is_string()) {
      continue;
    }
    const FormDesc form = FormDesc::FromString(it->get<std::string>());
    if (const auto formId = Resolve(form, files)) {
      *it = *formId;
    } else {
      unresolved.push_back(UnresolvedForm{ slot, form, "" });
      equipment.erase(it);
    }
  }
}
}

nlohmann::json MpChangeForm::ToJson(const MpChangeForm& changeForm,
                                    const EspmFileList* files)
{
  auto res = nlohmann::json::object();
  res["recType"] = static_cast<int>(changeForm.recType);
  res["formDesc"] = changeForm.formDesc.ToString();
  res["baseDesc"] = changeForm.baseDesc.ToString();
  res["position"] = { changeForm.position[0], changeForm.position[1],
                      changeForm.position[2] };
  res["angle"] = { changeForm.angle[0], changeForm.angle[1],
                   changeForm.angle[2] };
  res["worldOrCellDesc"] = changeForm.worldOrCellDesc.ToString();
  res["inv"] = changeForm.inv.ToJson();
  res["isHarvested"] = changeForm.isHarvested;
  res["isOpen"] = changeForm.isOpen;
  res["baseContainerAdded"] = changeForm.baseContainerAdded;
  res["nextRelootDatetime"] = changeForm.nextRelootDatetime;
  res["isDisabled"] = changeForm.isDisabled;
  res["profileId"] = changeForm.profileId;
  res["isDeleted"] = changeForm.isDeleted;
  res["count"] = changeForm.count;
  res["isRaceMenuOpen"] = changeForm.isRaceMenuOpen;
  res["dynamicFields"] = changeForm.dynamicFields.GetAsJson();

  if (changeForm.appearanceDump.empty()) {
    res["appearanceDump"] = nullptr;
  } else {
    res["appearanceDump"] = nlohmann::json::parse(changeForm.appearanceDump);
  }

  res["equipmentDump"] = changeForm.equipment.ToJson();

  res["learnedSpells"] = changeForm.learnedSpells.GetLearnedSpells();
  res["readBooks"] = changeForm.readBooks.GetReadBooks();

  res["healthPercentage"] = changeForm.actorValues.healthPercentage;
  res["magickaPercentage"] = changeForm.actorValues.magickaPercentage;
  res["staminaPercentage"] = changeForm.actorValues.staminaPercentage;

  res["healthRespawnPercentage"] = changeForm.healthRespawnPercentage;
  res["magickaRespawnPercentage"] = changeForm.magickaRespawnPercentage;
  res["staminaRespawnPercentage"] = changeForm.staminaRespawnPercentage;

  res["isDead"] = changeForm.isDead;

  res["consoleCommandsAllowed"] = changeForm.consoleCommandsAllowed;

  res["spawnPoint_pos"] = { changeForm.spawnPoint.pos[0],
                            changeForm.spawnPoint.pos[1],
                            changeForm.spawnPoint.pos[2] };
  res["spawnPoint_rot"] = { changeForm.spawnPoint.rot[0],
                            changeForm.spawnPoint.rot[1],
                            changeForm.spawnPoint.rot[2] };
  res["spawnPoint_cellOrWorldDesc"] =
    changeForm.spawnPoint.cellOrWorldDesc.ToString();

  res["spawnDelay"] = changeForm.spawnDelay;
  res["effects"] = changeForm.activeMagicEffects.ToJson();

  // ADR-049; absent in older records
  if (changeForm.fateLevel.has_value()) {
    res["fateLevel"] = *changeForm.fateLevel;
  }
  // a FormDesc already, written as "<hex>:<plugin>" whatever `files` says
  if (changeForm.leveledPick.has_value()) {
    res["leveledPick"] = changeForm.leveledPick->ToString();
  }
  if (changeForm.fateDiedAt.has_value()) {
    res["fateDiedAt"] = *changeForm.fateDiedAt;
  }
  if (changeForm.vendorResetDay.has_value()) {
    res["vendorResetDay"] = *changeForm.vendorResetDay;
  }

  if (!changeForm.templateChain.empty()) {
    res["templateChain"] = ToStringArray(changeForm.templateChain);
  }

  // TODO: uncomment when add script vars save feature
  // if (changeForm.lastAnimation.has_value()) {
  //   res["lastAnimation"] = *changeForm.lastAnimation;
  // }

  if (changeForm.setNodeTextureSet.has_value()) {
    res["setNodeTextureSet"] = *changeForm.setNodeTextureSet;
  }

  if (changeForm.setNodeScale.has_value()) {
    res["setNodeScale"] = *changeForm.setNodeScale;
  }

  if (changeForm.displayName.has_value()) {
    res["displayName"] = *changeForm.displayName;
  }

  // ADR-068 rung 4 (the standing): written once loaded, an emptied
  // list included (RemoveFromAllFactions, the last RemoveFromFaction), so a
  // removal survives a restart; MpActor::LoadFactions reads the base's SNAM
  // rows only into a record that holds no list
  if (changeForm.factions.has_value()) {
    auto factionsJson = nlohmann::json::array();
    for (int i = 0; i < static_cast<int>(changeForm.factions.value().size());
         ++i) {
      nlohmann::json obj = {
        { "formDesc", changeForm.factions.value()[i].formDesc.ToString() },
        { "rank", (uint32_t)changeForm.factions.value()[i].rank }
      };
      factionsJson.push_back(obj);
    }
    res["factions"] = { { "entries", factionsJson } };
  }

  // map markers; absent in older records, read as none
  if (changeForm.mapMarkers.has_value() && !changeForm.mapMarkers->empty()) {
    auto mapMarkersJson = nlohmann::json::array();
    for (const auto& marker : *changeForm.mapMarkers) {
      mapMarkersJson.push_back({ { "formDesc", marker.refr.ToString() },
                                 { "canTravel", marker.canTravel } });
    }
    res["mapMarkers"] = { { "entries", mapMarkersJson } };
  }

  // learned ingredient effects; absent in older records, read as
  // none
  if (changeForm.ingredientEffects.has_value() &&
      !changeForm.ingredientEffects->empty()) {
    auto effectsJson = nlohmann::json::array();
    for (const auto& entry : *changeForm.ingredientEffects) {
      effectsJson.push_back({ { "formDesc", entry.ingredient.ToString() },
                              { "mask", static_cast<uint32_t>(entry.mask) } });
    }
    res["ingredientEffects"] = { { "entries", effectsJson } };
  }

  // absent in older records, read as none
  if (changeForm.knownEnchantments.has_value() &&
      !changeForm.knownEnchantments->empty()) {
    res["knownEnchantments"] = ToStringArray(*changeForm.knownEnchantments);
  }

  // the player's globals; absent in older records, read as
  // none
  if (changeForm.playerGlobals.has_value() &&
      !changeForm.playerGlobals->empty()) {
    auto globalsJson = nlohmann::json::array();
    for (const auto& entry : *changeForm.playerGlobals) {
      globalsJson.push_back(
        { { "formDesc", entry.global.ToString() }, { "value", entry.value } });
    }
    res["playerGlobals"] = { { "entries", globalsJson } };
  }

  // quest stages (ADR-056); absent in older records, read
  // as none
  if (changeForm.questStages.has_value() && !changeForm.questStages->empty()) {
    auto stagesJson = nlohmann::json::array();
    for (const auto& entry : *changeForm.questStages) {
      stagesJson.push_back(
        { { "quest", entry.quest.ToString() },
          { "stage", static_cast<uint32_t>(entry.stage) } });
    }
    res["questStages"] = { { "entries", stagesJson } };
  }

  // a spell's placed object (ADR-057); absent in older
  // records, read as none
  if (changeForm.placedBySpell.has_value()) {
    res["placedBySpell"] = changeForm.placedBySpell->ToString();
  }

  // the lock; absent in older records, read as the game
  // files' lock
  if (changeForm.lock.has_value()) {
    res["lock"] = nlohmann::json{ { "level", changeForm.lock->level },
                                  { "key", changeForm.lock->key },
                                  { "locked", changeForm.lock->locked },
                                  { "broken", changeForm.lock->broken } };
  }

  // ADR-068's DestructionStage row; absent in older records and
  // on references nobody reported, read as the game files' state
  if (changeForm.destruction.has_value()) {
    res["destruction"] =
      nlohmann::json{ { "stage", changeForm.destruction->stage },
                      { "destroyed", changeForm.destruction->destroyed } };
  }

  // ADR-065: the owner's latest change
  // form, its body the sender's hex as received, its rows raw
  // (ChangeFormRecord.h says why); absent in older records and on actors
  // nobody reported, read as none
  if (changeForm.changeFormRecord.has_value()) {
    const auto& record = *changeForm.changeFormRecord;
    auto rows = nlohmann::json::array();
    for (const auto& row : record.remap) {
      rows.push_back({ { "offset", row.offset },
                       { "formId", row.formId },
                       { "index", row.index } });
    }
    res["changeFormRecord"] =
      nlohmann::json{ { "epoch", record.epoch },
                      { "flags", record.flags },
                      { "version", static_cast<uint32_t>(record.version) },
                      { "formType", static_cast<uint32_t>(record.formType) },
                      { "body", record.bodyHex },
                      { "fnv1a", record.fnv1a },
                      { "remap", std::move(rows) },
                      { "sender", record.sender },
                      { "at", record.atMs } };
  }

  // ADR-068 rung 3 (the script record): the owner's last record of the
  // reference's scripts, with the sequence and the view the server stamped,
  // by the record's own field list (ScriptStateRecord.h says why its forms
  // stay raw); absent in older records and on references nobody reported,
  // read as none
  if (changeForm.scriptState.has_value()) {
    JsonOutputArchive archive;
    archive.Serialize("scriptState", *changeForm.scriptState);
    res["scriptState"] = std::move(archive.j["scriptState"]);
  }

  // ADR-068 rung 4 (the state rows): the ref state's recorded mark,
  // the standing's crime faction and relationships, a script set's placement
  // and the journal's alias fills and world globals; each absent in older
  // records and where nothing moved it, read as none. Their forms are
  // FormDescs already, written as "<hex>:<plugin>" whatever `files` says
  if (changeForm.refStateSeq.has_value()) {
    res["refStateSeq"] = *changeForm.refStateSeq;
  }
  if (changeForm.crimeFaction.has_value()) {
    res["crimeFaction"] = changeForm.crimeFaction->ToString();
  }
  if (changeForm.relationships.has_value()) {
    auto entries = nlohmann::json::array();
    for (const auto& entry : *changeForm.relationships) {
      entries.push_back({ { "other", entry.other.ToString() },
                          { "rank", static_cast<int32_t>(entry.rank) } });
    }
    res["relationships"] = { { "entries", std::move(entries) } };
  }
  // ADR-062's SetAV row as amended: an NPC's AI variables by index, absent
  // where no script moved one
  if (changeForm.aiVariables.has_value()) {
    auto entries = nlohmann::json::array();
    for (const auto& entry : *changeForm.aiVariables) {
      entries.push_back({ { "index", static_cast<int32_t>(entry.index) },
                          { "value", entry.value } });
    }
    res["aiVariables"] = { { "entries", std::move(entries) } };
  }
  if (changeForm.placedByScript.has_value()) {
    res["placedByScript"] =
      nlohmann::json{ { "self", changeForm.placedByScript->self.ToString() },
                      { "base", changeForm.placedByScript->base.ToString() } };
  }
  if (changeForm.aliasFills.has_value() && !changeForm.aliasFills->empty()) {
    auto entries = nlohmann::json::array();
    for (const auto& entry : *changeForm.aliasFills) {
      nlohmann::json j = { { "quest", entry.quest.ToString() },
                           { "alias", entry.alias },
                           { "added", entry.added } };
      if (entry.refr) {
        j["refr"] = entry.refr->ToString();
      }
      if (entry.created) {
        j["created"] = entry.created->ToString();
      }
      if (entry.container) {
        j["container"] = entry.container->ToString();
      }
      entries.push_back(std::move(j));
    }
    res["aliasFills"] = { { "entries", std::move(entries) } };
  }
  if (changeForm.worldGlobals.has_value() &&
      !changeForm.worldGlobals->empty()) {
    auto entries = nlohmann::json::array();
    for (const auto& entry : *changeForm.worldGlobals) {
      entries.push_back(
        { { "formDesc", entry.global.ToString() }, { "value", entry.value } });
    }
    res["worldGlobals"] = { { "entries", std::move(entries) } };
  }
  if (changeForm.worldForms.has_value() && !changeForm.worldForms->empty()) {
    auto entries = nlohmann::json::array();
    for (const auto& write : *changeForm.worldForms) {
      nlohmann::json j{ { "formDesc", write.form.ToString() },
                        { "call", write.call },
                        { "first", write.first },
                        { "second", write.second },
                        { "value", write.value } };
      // SetEssential names no other faction
      if (write.call != 4) {
        j["other"] = write.other.ToString();
      }
      entries.push_back(std::move(j));
    }
    res["worldForms"] = { { "entries", std::move(entries) } };
  }
  if (changeForm.playerRelations.has_value() &&
      !changeForm.playerRelations->empty()) {
    auto entries = nlohmann::json::array();
    for (const auto& entry : *changeForm.playerRelations) {
      const auto& write = entry.write;
      nlohmann::json j{ { "formDesc", write.form.ToString() },
                        { "call", write.call },
                        { "first", write.first },
                        { "second", write.second },
                        { "value", write.value },
                        { "day", entry.day } };
      if (write.call != 4) {
        j["other"] = write.other.ToString();
      }
      entries.push_back(std::move(j));
    }
    res["playerRelations"] = { { "entries", std::move(entries) } };
  }
  if (changeForm.cellLeftHours.has_value() &&
      !changeForm.cellLeftHours->empty()) {
    auto entries = nlohmann::json::array();
    for (const auto& entry : *changeForm.cellLeftHours) {
      entries.push_back(
        { { "formDesc", entry.cell.ToString() }, { "hour", entry.hour } });
    }
    res["cellLeftHours"] = { { "entries", std::move(entries) } };
  }

  // ADR-068 rung 5: the world's quest runs and the condition-read
  // script variables (the journal's world keys, a player's own); absent in
  // older records and where none was recorded, read as none
  if (changeForm.questRuns.has_value() && !changeForm.questRuns->empty()) {
    auto entries = nlohmann::json::array();
    for (const auto& entry : *changeForm.questRuns) {
      entries.push_back({ { "quest", entry.quest.ToString() },
                          { "running", entry.running },
                          { "seq", entry.seq } });
    }
    res["questRuns"] = { { "entries", std::move(entries) } };
  }
  if (changeForm.scriptVariables.has_value() &&
      !changeForm.scriptVariables->empty()) {
    auto entries = nlohmann::json::array();
    for (const auto& entry : *changeForm.scriptVariables) {
      nlohmann::json j = { { "form", entry.form.ToString() },
                           { "script", entry.script },
                           { "var", entry.var },
                           { "k", entry.k },
                           { "seq", entry.seq } };
      if (entry.i) {
        j["i"] = *entry.i;
      }
      if (entry.f) {
        j["f"] = *entry.f;
      }
      if (entry.b) {
        j["b"] = *entry.b;
      }
      entries.push_back(std::move(j));
    }
    res["scriptVariables"] = { { "entries", std::move(entries) } };
  }

  // the graph variables a script set,
  // each with its kind, its one value and its sequence; absent in older
  // records and where no script set one, read as none
  if (changeForm.graphVariables.has_value() &&
      !changeForm.graphVariables->empty()) {
    auto entries = nlohmann::json::array();
    for (const auto& entry : *changeForm.graphVariables) {
      nlohmann::json j = { { "name", entry.name },
                           { "k", entry.k },
                           { "seq", entry.seq } };
      if (entry.i) {
        j["i"] = *entry.i;
      }
      if (entry.f) {
        j["f"] = *entry.f;
      }
      if (entry.b) {
        j["b"] = *entry.b;
      }
      entries.push_back(std::move(j));
    }
    res["graphVariables"] = { { "entries", std::move(entries) } };
  }

  // shouts; absent in older records, read as none
  if (changeForm.shoutRecord.has_value() && !changeForm.shoutRecord->Empty()) {
    res["shoutRecord"] = {
      { "shouts", ToStringArray(changeForm.shoutRecord->shouts) },
      { "wordsKnown", ToStringArray(changeForm.shoutRecord->wordsKnown) },
      { "wordsUnlocked", ToStringArray(changeForm.shoutRecord->wordsUnlocked) }
    };
  }

  // the crime record (CrimeRecord.h); absent in older records, read as none
  if (changeForm.crimeRecord.has_value() && !changeForm.crimeRecord->Empty()) {
    auto gold = nlohmann::json::array();
    for (const auto& g : changeForm.crimeRecord->crimeGold) {
      gold.push_back({ { "faction", g.faction.ToString() },
                       { "violent", g.violent },
                       { "nonViolent", g.nonViolent } });
    }
    nlohmann::json crime = { { "crimeGold", std::move(gold) } };
    if (changeForm.crimeRecord->jail.has_value()) {
      const auto& jail = *changeForm.crimeRecord->jail;
      crime["jail"] = { { "faction", jail.faction.ToString() },
                        { "days", jail.days },
                        { "releaseAt", jail.releaseAt } };
    }
    // the player's own stacks in each hold's belongings chest, kept across
    // terms; written only when it holds some
    if (!changeForm.crimeRecord->belongings.empty()) {
      auto held = nlohmann::json::array();
      for (const auto& b : changeForm.crimeRecord->belongings) {
        held.push_back({ { "faction", b.faction.ToString() },
                         { "entries", b.entries.ToJson() } });
      }
      crime["belongings"] = std::move(held);
    }
    res["crimeRecord"] = std::move(crime);
  }

  // running effects; absent in older records, read as
  // none. A caster is written only when there is one, a server's first
  // player (0xff000000, "0") included: an
  // older server reads "0" as none, as it wrote it
  if (changeForm.runningEffects.has_value() &&
      !changeForm.runningEffects->empty()) {
    auto entries = nlohmann::json::array();
    for (const auto& e : *changeForm.runningEffects) {
      nlohmann::json j = { { "effect", e.effect.ToString() },
                           { "source", e.source.ToString() },
                           { "kind", e.kind },
                           { "av", e.av },
                           { "secondAv", e.secondAv },
                           { "secondWeight", e.secondWeight },
                           { "magnitude", e.magnitude },
                           { "durationS", e.durationS },
                           { "elapsedS", e.elapsedS },
                           { "asOf", e.asOfMs },
                           { "recover", e.recover },
                           { "detrimental", e.detrimental },
                           { "noDuration", e.noDuration } };
      if (e.caster.has_value()) {
        j["caster"] = e.caster->ToString();
      }
      // a thrall's reanimate state, written only when it is one (so
      // a server that predates the key reads kind 3, a plain state)
      if (e.reanimate) {
        j["reanimate"] = true;
      }
      entries.push_back(j);
    }
    res["runningEffects"] = { { "entries", entries } };
  }

  // favorites; absent in older records, read as none
  if (changeForm.favorites.has_value() && !changeForm.favorites->empty()) {
    auto favoritesJson = nlohmann::json::array();
    for (const auto& entry : *changeForm.favorites) {
      favoritesJson.push_back(
        { { "formDesc", entry.form.ToString() },
          { "hotkey", static_cast<int>(entry.hotkey) } });
    }
    res["favorites"] = { { "entries", favoritesJson } };
  }

  // the staff rank; absent in older records
  if (changeForm.staffRank.has_value()) {
    res["staffRank"] = *changeForm.staffRank;
  }

  // the race menu preset; absent in older records, read as none
  if (changeForm.raceMenuPreset.has_value() &&
      !changeForm.raceMenuPreset->empty()) {
    res["raceMenuPreset"] = *changeForm.raceMenuPreset;
  }

  // the actor value record; absent in older records, read as none
  if (changeForm.actorValueRecord.has_value()) {
    const auto& record = *changeForm.actorValueRecord;
    auto bases = nlohmann::json::array();
    for (const auto& [av, base] : record.bases) {
      bases.push_back({ { "av", av }, { "base", base } });
    }
    auto skills = nlohmann::json::array();
    for (const auto& skill : record.skills) {
      skills.push_back({ { "skill", skill.skill },
                         { "level", skill.level },
                         { "xp", skill.xp },
                         { "threshold", skill.threshold } });
    }
    auto legendary = nlohmann::json::array();
    for (const auto& [skill, count] : record.legendary) {
      legendary.push_back({ { "skill", skill }, { "count", count } });
    }
    res["actorValueRecord"] = { { "bases", bases },
                                { "skills", skills },
                                { "xp", record.xp },
                                { "threshold", record.threshold },
                                { "level", record.level },
                                { "legendary", legendary },
                                { "perks",
                                  record.perks }, // the record's perk ids
                                { "perkPicks", record.perkPicks } };
  }

  // ADR-043: with the running order every stored form goes plugin-relative
  if (files) {
    DescribeForms(res, changeForm, *files);
  }

  return res;
}

MpChangeForm MpChangeForm::JsonToChangeForm(simdjson::dom::element& element,
                                            const EspmFileList* files,
                                            const EspmFileList* rawOrder)
{
  static const JsonPointer recType("recType");
  static const JsonPointer formVersion("formVersion");
  static const JsonPointer appearanceForms("appearanceForms");
  static const JsonPointer formDesc("formDesc");
  static const JsonPointer baseDesc("baseDesc");
  static const JsonPointer position("position");
  static const JsonPointer angle("angle");
  static const JsonPointer worldOrCellDesc("worldOrCellDesc");
  static const JsonPointer inv("inv");
  static const JsonPointer isHarvested("isHarvested");
  static const JsonPointer isOpen("isOpen");
  static const JsonPointer baseContainerAdded("baseContainerAdded");
  static const JsonPointer nextRelootDatetime("nextRelootDatetime");
  static const JsonPointer isDisabled("isDisabled");
  static const JsonPointer profileId("profileId");
  static const JsonPointer isDeleted("isDeleted");
  static const JsonPointer count("count");
  static const JsonPointer isRaceMenuOpen("isRaceMenuOpen");
  static const JsonPointer appearanceDump("appearanceDump");
  static const JsonPointer equipmentDump("equipmentDump");
  static const JsonPointer learnedSpells("learnedSpells");
  static const JsonPointer readBooks("readBooks");
  static const JsonPointer dynamicFields("dynamicFields");
  static const JsonPointer healthPercentage("healthPercentage");
  static const JsonPointer magickaPercentage("magickaPercentage");
  static const JsonPointer staminaPercentage("staminaPercentage");
  static const JsonPointer isDead("isDead");
  static const JsonPointer consoleCommandsAllowed("consoleCommandsAllowed");
  static const JsonPointer spawnPointPos("spawnPoint_pos");
  static const JsonPointer spawnPointRot("spawnPoint_rot");
  static const JsonPointer spawnPointCellOrWorldDesc(
    "spawnPoint_cellOrWorldDesc");
  static const JsonPointer spawnDelay("spawnDelay");
  static const JsonPointer effects("effects");
  static const JsonPointer templateChain("templateChain");
  static const JsonPointer fateLevel("fateLevel");
  static const JsonPointer leveledPick("leveledPick");
  static const JsonPointer fateDiedAt("fateDiedAt");
  static const JsonPointer vendorResetDay("vendorResetDay");
  static const JsonPointer lastAnimation("lastAnimation");
  static const JsonPointer setNodeTextureSet("setNodeTextureSet");
  static const JsonPointer setNodeScale("setNodeScale");
  static const JsonPointer displayName("displayName");
  static const JsonPointer factions("factions");
  static const JsonPointer mapMarkers("mapMarkers");
  static const JsonPointer ingredientEffects("ingredientEffects");
  static const JsonPointer shoutRecord("shoutRecord");
  static const JsonPointer crimeRecord("crimeRecord");
  static const JsonPointer playerGlobals("playerGlobals");
  static const JsonPointer knownEnchantments("knownEnchantments");
  static const JsonPointer questStages("questStages");
  static const JsonPointer placedBySpell("placedBySpell");
  static const JsonPointer lockLevel("lock/level");
  static const JsonPointer lockKey("lock/key");
  static const JsonPointer lockLocked("lock/locked");
  static const JsonPointer lockBroken("lock/broken");
  static const JsonPointer destructionStage("destruction/stage");
  static const JsonPointer destructionDestroyed("destruction/destroyed");
  static const JsonPointer changeFormRecord("changeFormRecord");
  static const JsonPointer scriptState("scriptState");
  static const JsonPointer refStateSeq("refStateSeq");
  static const JsonPointer crimeFaction("crimeFaction");
  static const JsonPointer relationships("relationships");
  static const JsonPointer aiVariables("aiVariables");
  static const JsonPointer placedByScript("placedByScript");
  static const JsonPointer aliasFills("aliasFills");
  static const JsonPointer worldGlobals("worldGlobals");
  static const JsonPointer worldForms("worldForms");
  static const JsonPointer playerRelations("playerRelations");
  static const JsonPointer cellLeftHours("cellLeftHours");
  static const JsonPointer questRuns("questRuns");
  static const JsonPointer scriptVariables("scriptVariables");
  static const JsonPointer graphVariables("graphVariables");
  static const JsonPointer favorites("favorites");
  static const JsonPointer raceMenuPreset("raceMenuPreset");
  static const JsonPointer staffRank("staffRank");
  static const JsonPointer runningEffects("runningEffects");
  static const JsonPointer actorValueRecord("actorValueRecord");
  static const JsonPointer healthRespawnPercentage("healthRespawnPercentage");
  static const JsonPointer magickaRespawnPercentage(
    "magickaRespawnPercentage");
  static const JsonPointer staminaRespawnPercentage(
    "staminaRespawnPercentage");

  MpChangeForm res;
  ReadEx(element, recType, &res.recType);

  const char* tmp;
  simdjson::dom::element jTmp;

  ReadEx(element, formDesc, &tmp);
  res.formDesc = FormDesc::FromString(tmp);

  ReadEx(element, baseDesc, &tmp);
  res.baseDesc = FormDesc::FromString(tmp);

  // ADR-043 decision 2: the version mark; a record without it is the raw
  // shape, written before the mark existed
  res.formVersion = 1;
  if (element.at_pointer(formVersion.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, formVersion, &res.formVersion);
  }
  const bool pluginRelative = res.formVersion >= kFormVersion;
  if (pluginRelative && !files) {
    throw std::runtime_error(
      fmt::format("{} is plugin-relative (formVersion {}) and needs the load "
                  "order to read",
                  res.formDesc.ToString(), res.formVersion));
  }

  ReadEx(element, position, &jTmp);
  for (int i = 0; i < 3; ++i) {
    ReadEx(jTmp, i, &res.position[i]);
  }

  ReadEx(element, angle, &jTmp);
  for (int i = 0; i < 3; ++i) {
    ReadEx(jTmp, i, &res.angle[i]);
  }

  ReadEx(element, worldOrCellDesc, &tmp);
  res.worldOrCellDesc = FormDesc::FromString(tmp);

  ReadEx(element, inv, &jTmp);
  if (pluginRelative) {
    nlohmann::json invJson =
      nlohmann::json::parse(static_cast<std::string>(simdjson::minify(jTmp)));
    ResolveInventory(invJson, *files, res.unresolved, "inv");
    res.inv = Inventory::FromJson(invJson);
  } else {
    res.inv = Inventory::FromJson(jTmp);
  }

  ReadEx(element, isHarvested, &res.isHarvested);
  ReadEx(element, isOpen, &res.isOpen);
  ReadEx(element, baseContainerAdded, &res.baseContainerAdded);
  ReadEx(element, nextRelootDatetime, &res.nextRelootDatetime);
  ReadEx(element, isDisabled, &res.isDisabled);
  ReadEx(element, profileId, &res.profileId);

  if (element.at_pointer(isDeleted.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, isDeleted, &res.isDeleted);
  }

  if (element.at_pointer(count.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, count, &res.count);
  }

  ReadEx(element, isRaceMenuOpen, &res.isRaceMenuOpen);

  ReadEx(element, appearanceDump, &jTmp);
  res.appearanceDump = simdjson::minify(jTmp);
  if (res.appearanceDump == "null") {
    res.appearanceDump.clear();
  }

  if (pluginRelative &&
      element.at_pointer(appearanceForms.GetData()).error() ==
        simdjson::error_code::SUCCESS) {
    ReadEx(element, appearanceForms, &jTmp);
    const nlohmann::json forms =
      nlohmann::json::parse(static_cast<std::string>(simdjson::minify(jTmp)));
    ResolveAppearance(res, forms, *files);
  }

  ReadEx(element, equipmentDump, &jTmp);
  std::string eqDump = simdjson::minify(jTmp);
  if (eqDump == "null") {
    eqDump.clear();
  } else {
    auto equipment = nlohmann::json::parse(eqDump);
    if (!equipment.contains("numChanges")) {
      equipment["numChanges"] = 0;
      eqDump = equipment.dump();
      spdlog::info("MpChangeForm::JsonToChangeForm {} - Missing 'numChanges' "
                   "key, setting to 0",
                   res.formDesc.ToString());
    }
  }

  if (eqDump.size() > 0) {
    nlohmann::json equipmentJson = nlohmann::json::parse(eqDump);
    if (pluginRelative) {
      ResolveEquipment(equipmentJson, *files, res.unresolved);
    }
    res.equipment = Equipment::FromJson(equipmentJson);
  } else {
    res.equipment = Equipment();
  }

  if (element.at_pointer(learnedSpells.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    if (pluginRelative) {
      std::vector<std::string> stored;
      ReadVector(element, learnedSpells, &stored);
      for (const auto& text : stored) {
        const FormDesc form = FormDesc::FromString(text);
        if (const auto spellId = Resolve(form, *files)) {
          res.learnedSpells.LearnSpell(*spellId);
        } else {
          res.unresolved.push_back(
            UnresolvedForm{ "learnedSpells", form, "" });
        }
      }
    } else {
      std::vector<LearnedSpells::Data::key_type> learnedSpellsData;

      ReadVector(element, learnedSpells, &learnedSpellsData);

      for (const auto spellId : learnedSpellsData) {
        res.learnedSpells.LearnSpell(spellId);
      }
    }
  }

  // skill books: absent in records written
  // before the field, which read as no book read
  if (element.at_pointer(readBooks.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    if (pluginRelative) {
      std::vector<std::string> stored;
      ReadVector(element, readBooks, &stored);
      for (const auto& text : stored) {
        const FormDesc form = FormDesc::FromString(text);
        if (const auto bookId = Resolve(form, *files)) {
          res.readBooks.MarkRead(*bookId);
        } else {
          res.unresolved.push_back(UnresolvedForm{ "readBooks", form, "" });
        }
      }
    } else {
      std::vector<ReadBooks::Data::key_type> readBooksData;
      ReadVector(element, readBooks, &readBooksData);
      for (const auto bookId : readBooksData) {
        res.readBooks.MarkRead(bookId);
      }
    }
  }

  ReadEx(element, healthPercentage, &res.actorValues.healthPercentage);
  ReadEx(element, magickaPercentage, &res.actorValues.magickaPercentage);
  ReadEx(element, staminaPercentage, &res.actorValues.staminaPercentage);

  if (element.at_pointer(healthRespawnPercentage.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, healthRespawnPercentage, &res.healthRespawnPercentage);
  }

  if (element.at_pointer(magickaRespawnPercentage.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, magickaRespawnPercentage, &res.magickaRespawnPercentage);
  }

  if (element.at_pointer(staminaRespawnPercentage.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, staminaRespawnPercentage, &res.staminaRespawnPercentage);
  }

  ReadEx(element, isDead, &res.isDead);

  if (element.at_pointer(consoleCommandsAllowed.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, consoleCommandsAllowed, &res.consoleCommandsAllowed);
  }

  simdjson::dom::element jDynamicFields;
  ReadEx(element, dynamicFields, &jDynamicFields);
  res.dynamicFields = DynamicFields::FromJson(nlohmann::json::parse(
    static_cast<std::string>(simdjson::minify(jDynamicFields))));

  ReadEx(element, spawnPointPos, &jTmp);
  for (int i = 0; i < 3; ++i) {
    ReadEx(jTmp, i, &res.spawnPoint.pos[i]);
  }

  ReadEx(element, spawnPointRot, &jTmp);
  for (int i = 0; i < 3; ++i) {
    ReadEx(jTmp, i, &res.spawnPoint.rot[i]);
  }

  ReadEx(element, spawnPointCellOrWorldDesc, &tmp);
  res.spawnPoint.cellOrWorldDesc = FormDesc::FromString(tmp);

  ReadEx(element, spawnDelay, &res.spawnDelay);

  if (element.at_pointer(effects.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, effects, &jTmp);
    res.activeMagicEffects = ActiveMagicEffectsMap::FromJson(jTmp);
  }

  if (element.at_pointer(fateLevel.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    uint64_t level = 0;
    ReadEx(element, fateLevel, &level);
    res.fateLevel = static_cast<uint16_t>(std::min<uint64_t>(level, 65535));
  }

  if (element.at_pointer(leveledPick.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    const char* pickTmp = "";
    ReadEx(element, leveledPick, &pickTmp);
    res.leveledPick = FormDesc::FromString(pickTmp);
  }

  if (element.at_pointer(fateDiedAt.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    float day = 0.f;
    ReadEx(element, fateDiedAt, &day);
    res.fateDiedAt = day;
  }

  if (element.at_pointer(vendorResetDay.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    uint64_t day = 0;
    ReadEx(element, vendorResetDay, &day);
    res.vendorResetDay = static_cast<uint32_t>(
      std::min<uint64_t>(day, std::numeric_limits<uint32_t>::max()));
  }

  if (element.at_pointer(templateChain.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    std::vector<std::string> data;
    ReadVector(element, templateChain, &data);
    res.templateChain = ToFormDescsArray(data);
  }

  if (element.at_pointer(lastAnimation.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    const char* tmp;
    ReadEx(element, lastAnimation, &tmp);
    res.lastAnimation = tmp;
  }

  if (element.at_pointer(setNodeTextureSet.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    simdjson::dom::element data;
    ReadEx(element, setNodeTextureSet, &data);

    if (res.setNodeTextureSet == std::nullopt) {
      res.setNodeTextureSet = std::map<std::string, std::string>();
    }

    for (auto [key, value] : data.get_object()) {
      std::string keyStr = key.data();
      std::string valueStr = value.get_string().value().data();
      res.setNodeTextureSet->emplace(keyStr, valueStr);
    }
  }

  if (element.at_pointer(setNodeScale.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    simdjson::dom::element data;
    ReadEx(element, setNodeScale, &data);

    if (res.setNodeScale == std::nullopt) {
      res.setNodeScale = std::map<std::string, float>();
    }

    for (auto [key, value] : data.get_object()) {
      std::string keyStr = key.data();
      float valueFloat = static_cast<float>(value.get_double().value());
      res.setNodeScale->emplace(keyStr, valueFloat);
    }
  }

  if (element.at_pointer(displayName.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    const char* tmp;
    ReadEx(element, displayName, &tmp);
    res.displayName = tmp;
  }

  if (element.at_pointer(factions.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, factions, &jTmp);
    static const JsonPointer entries("entries");

    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);

    std::vector<Faction> factions = std::vector<Faction>(parsedEntries.size());

    for (size_t i = 0; i != parsedEntries.size(); ++i) {
      auto& jEntry = parsedEntries[i];

      static JsonPointer rank("rank");
      Faction fact = Faction();
      const char* tmp;
      ReadEx(jEntry, formDesc, &tmp);
      fact.formDesc = FormDesc::FromString(tmp);

      uint32_t rankTemp = 0;
      ReadEx(jEntry, rank, &rankTemp);
      fact.rank = rankTemp;

      factions[i] = fact;
    }

    res.factions = factions;
  }

  if (element.at_pointer(mapMarkers.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, mapMarkers, &jTmp);
    static const JsonPointer entries("entries");
    static const JsonPointer canTravel("canTravel");

    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);

    std::vector<MapMarker> markers(parsedEntries.size());
    for (size_t i = 0; i != parsedEntries.size(); ++i) {
      const char* tmp;
      ReadEx(parsedEntries[i], formDesc, &tmp);
      markers[i].refr = FormDesc::FromString(tmp);
      ReadEx(parsedEntries[i], canTravel, &markers[i].canTravel);
    }
    res.mapMarkers = markers;
  }

  if (element.at_pointer(ingredientEffects.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, ingredientEffects, &jTmp);
    static const JsonPointer entries("entries");
    static const JsonPointer mask("mask");

    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);

    std::vector<IngredientEffects> effects(parsedEntries.size());
    for (size_t i = 0; i != parsedEntries.size(); ++i) {
      const char* tmp;
      ReadEx(parsedEntries[i], formDesc, &tmp);
      effects[i].ingredient = FormDesc::FromString(tmp);
      uint32_t maskTmp = 0;
      ReadEx(parsedEntries[i], mask, &maskTmp);
      effects[i].mask = static_cast<uint8_t>(maskTmp & 0x0f);
    }
    res.ingredientEffects = effects;
  }

  // a record without the key reads as none
  if (element.at_pointer(knownEnchantments.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    std::vector<std::string> data;
    ReadVector(element, knownEnchantments, &data);
    res.knownEnchantments = ToFormDescsArray(data);
  }

  if (element.at_pointer(playerGlobals.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, playerGlobals, &jTmp);
    static const JsonPointer entries("entries");
    static const JsonPointer value("value");

    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);

    std::vector<PlayerGlobal> globals(parsedEntries.size());
    for (size_t i = 0; i != parsedEntries.size(); ++i) {
      const char* tmp;
      ReadEx(parsedEntries[i], formDesc, &tmp);
      globals[i].global = FormDesc::FromString(tmp);
      ReadEx(parsedEntries[i], value, &globals[i].value);
    }
    res.playerGlobals = globals;
  }

  if (element.at_pointer(questStages.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, questStages, &jTmp);
    static const JsonPointer entries("entries");
    static const JsonPointer quest("quest");
    static const JsonPointer stage("stage");

    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);

    std::vector<QuestStageDone> stages(parsedEntries.size());
    for (size_t i = 0; i != parsedEntries.size(); ++i) {
      const char* tmp;
      ReadEx(parsedEntries[i], quest, &tmp);
      stages[i].quest = FormDesc::FromString(tmp);
      uint32_t stageTmp = 0;
      ReadEx(parsedEntries[i], stage, &stageTmp);
      stages[i].stage = static_cast<uint16_t>(stageTmp);
    }
    res.questStages = stages;
  }

  if (element.at_pointer(placedBySpell.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    const char* placedTmp;
    ReadEx(element, placedBySpell, &placedTmp);
    res.placedBySpell = FormDesc::FromString(placedTmp);
  }

  if (element.at_pointer(lockLevel.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    MpChangeFormREFR::Lock lockTmp;
    int64_t level = 0;
    int64_t key = 0;
    int64_t broken = 0;
    ReadEx(element, lockLevel, &level);
    ReadEx(element, lockKey, &key);
    ReadEx(element, lockLocked, &lockTmp.locked);
    ReadEx(element, lockBroken, &broken);
    lockTmp.level = static_cast<uint8_t>(level);
    lockTmp.key = static_cast<uint32_t>(key);
    lockTmp.broken = static_cast<uint32_t>(broken);
    res.lock = lockTmp;
  }

  if (element.at_pointer(destructionStage.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    MpChangeFormREFR::Destruction destructionTmp;
    int64_t stage = 0;
    ReadEx(element, destructionStage, &stage);
    ReadEx(element, destructionDestroyed, &destructionTmp.destroyed);
    destructionTmp.stage = static_cast<uint8_t>(stage);
    res.destruction = destructionTmp;
  }

  // ADR-065: the record as ToJson writes
  // it, the body's hex kept as the string it is (the wire validated it once;
  // the server never decodes it)
  if (element.at_pointer(changeFormRecord.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, changeFormRecord, &jTmp);
    static const JsonPointer recordEpoch("epoch"), recordFlags("flags"),
      recordVersion("version"), recordFormType("formType"), recordBody("body"),
      recordFnv("fnv1a"), recordRemap("remap"), recordSender("sender"),
      recordAt("at"), rowOffset("offset"), rowFormId("formId"),
      rowIndex("index");
    ChangeFormRecord record;
    ReadEx(jTmp, recordEpoch, &record.epoch);
    ReadEx(jTmp, recordFlags, &record.flags);
    uint32_t versionTmp = 0;
    uint32_t formTypeTmp = 0;
    ReadEx(jTmp, recordVersion, &versionTmp);
    ReadEx(jTmp, recordFormType, &formTypeTmp);
    record.version = static_cast<uint8_t>(versionTmp);
    record.formType = static_cast<uint8_t>(formTypeTmp);
    ReadEx(jTmp, recordFnv, &record.fnv1a);
    ReadEx(jTmp, recordSender, &record.sender);
    int64_t atTmp = 0;
    ReadEx(jTmp, recordAt, &atTmp);
    record.atMs = static_cast<uint64_t>(atTmp);
    const char* bodyTmp = "";
    ReadEx(jTmp, recordBody, &bodyTmp);
    std::vector<simdjson::dom::element> rows;
    ReadVector(jTmp, recordRemap, &rows);
    for (auto& row : rows) {
      ChangeFormRemapRow parsed;
      ReadEx(row, rowOffset, &parsed.offset);
      ReadEx(row, rowFormId, &parsed.formId);
      ReadEx(row, rowIndex, &parsed.index);
      record.remap.push_back(parsed);
    }
    record.bodyHex = bodyTmp;
    res.changeFormRecord = std::move(record);
  }

  // ADR-068 rung 3 (the script record): the record as ToJson writes
  // it, read by the same field list (ScriptStateRecord::Serialize)
  if (element.at_pointer(scriptState.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, scriptState, &jTmp);
    SimdJsonInputArchive archive(jTmp);
    ScriptStateRecord record;
    record.Serialize(archive);
    res.scriptState = std::move(record);
  }

  // ADR-068 rung 4 (the state rows): the keys as ToJson writes them,
  // each read only where present (the migration: an older record reads
  // as none and keeps its formVersion)
  if (element.at_pointer(refStateSeq.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    int64_t seqTmp = 0;
    ReadEx(element, refStateSeq, &seqTmp);
    res.refStateSeq = static_cast<uint32_t>(seqTmp);
  }

  if (element.at_pointer(crimeFaction.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    const char* crimeTmp = "";
    ReadEx(element, crimeFaction, &crimeTmp);
    res.crimeFaction = FormDesc::FromString(crimeTmp);
  }

  if (element.at_pointer(relationships.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, relationships, &jTmp);
    static const JsonPointer entries("entries"), other("other"), rank("rank");
    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);
    std::vector<MpChangeFormREFR::Relationship> parsed;
    for (auto& entry : parsedEntries) {
      MpChangeFormREFR::Relationship relationship;
      const char* otherTmp = "";
      ReadEx(entry, other, &otherTmp);
      relationship.other = FormDesc::FromString(otherTmp);
      int64_t rankTmp = 0;
      ReadEx(entry, rank, &rankTmp);
      relationship.rank = static_cast<int8_t>(rankTmp);
      parsed.push_back(std::move(relationship));
    }
    res.relationships = std::move(parsed);
  }

  if (element.at_pointer(aiVariables.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, aiVariables, &jTmp);
    static const JsonPointer entries("entries"), index("index"),
      value("value");
    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);
    std::vector<MpChangeFormREFR::AiVariable> parsed;
    for (auto& entry : parsedEntries) {
      int64_t indexTmp = 0;
      ReadEx(entry, index, &indexTmp);
      double valueTmp = 0.0;
      ReadEx(entry, value, &valueTmp);
      // a stored index outside Variable01 to Variable10 is no AI variable
      if (indexTmp < 1 || indexTmp > 10) {
        continue;
      }
      parsed.push_back(
        { static_cast<uint8_t>(indexTmp), static_cast<float>(valueTmp) });
    }
    res.aiVariables = std::move(parsed);
  }

  if (element.at_pointer(placedByScript.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, placedByScript, &jTmp);
    static const JsonPointer self("self"), base("base");
    MpChangeFormREFR::PlacedByScript placed;
    const char* selfTmp = "";
    const char* baseTmp = "";
    ReadEx(jTmp, self, &selfTmp);
    ReadEx(jTmp, base, &baseTmp);
    placed.self = FormDesc::FromString(selfTmp);
    placed.base = FormDesc::FromString(baseTmp);
    res.placedByScript = std::move(placed);
  }

  if (element.at_pointer(aliasFills.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, aliasFills, &jTmp);
    static const JsonPointer entries("entries"), quest("quest"),
      alias("alias"), refr("refr"), created("created"), container("container"),
      added("added");
    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);
    std::vector<MpChangeFormREFR::AliasFill> parsed;
    for (auto& entry : parsedEntries) {
      MpChangeFormREFR::AliasFill fill;
      const char* questTmp = "";
      ReadEx(entry, quest, &questTmp);
      fill.quest = FormDesc::FromString(questTmp);
      int64_t aliasTmp = 0;
      ReadEx(entry, alias, &aliasTmp);
      fill.alias = static_cast<uint32_t>(aliasTmp);
      ReadEx(entry, added, &fill.added);
      const auto optionalDesc = [&](const JsonPointer& key) {
        std::optional<FormDesc> out;
        if (entry.at_pointer(key.GetData()).error() ==
            simdjson::error_code::SUCCESS) {
          const char* descTmp = "";
          ReadEx(entry, key, &descTmp);
          out = FormDesc::FromString(descTmp);
        }
        return out;
      };
      fill.refr = optionalDesc(refr);
      fill.created = optionalDesc(created);
      fill.container = optionalDesc(container);
      parsed.push_back(std::move(fill));
    }
    res.aliasFills = std::move(parsed);
  }

  if (element.at_pointer(worldGlobals.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, worldGlobals, &jTmp);
    static const JsonPointer entries("entries"), value("value");
    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);
    std::vector<PlayerGlobal> globals(parsedEntries.size());
    for (size_t i = 0; i != parsedEntries.size(); ++i) {
      const char* globalTmp = "";
      ReadEx(parsedEntries[i], formDesc, &globalTmp);
      globals[i].global = FormDesc::FromString(globalTmp);
      ReadEx(parsedEntries[i], value, &globals[i].value);
    }
    res.worldGlobals = std::move(globals);
  }

  // read only where present: an older record reads as none
  if (element.at_pointer(worldForms.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, worldForms, &jTmp);
    static const JsonPointer entries("entries"), call("call"), other("other"),
      first("first"), second("second"), value("value");
    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);
    std::vector<MpChangeFormREFR::WorldFormWrite> writes;
    for (auto& entry : parsedEntries) {
      MpChangeFormREFR::WorldFormWrite write;
      const char* formTmp = "";
      ReadEx(entry, formDesc, &formTmp);
      write.form = FormDesc::FromString(formTmp);
      int64_t callTmp = 0;
      ReadEx(entry, call, &callTmp);
      write.call = static_cast<uint8_t>(callTmp);
      if (entry.at_pointer(other.GetData()).error() ==
          simdjson::error_code::SUCCESS) {
        const char* otherTmp = "";
        ReadEx(entry, other, &otherTmp);
        write.other = FormDesc::FromString(otherTmp);
      }
      ReadEx(entry, first, &write.first);
      ReadEx(entry, second, &write.second);
      int64_t valueTmp = 0;
      ReadEx(entry, value, &valueTmp);
      write.value = static_cast<int32_t>(valueTmp);
      writes.push_back(std::move(write));
    }
    res.worldForms = std::move(writes);
  }

  // read only where present: an older record reads as none
  if (element.at_pointer(playerRelations.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, playerRelations, &jTmp);
    static const JsonPointer entries("entries"), call("call"), other("other"),
      first("first"), second("second"), value("value"), day("day");
    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);
    std::vector<MpChangeFormREFR::PlayerRelation> relations;
    for (auto& entry : parsedEntries) {
      MpChangeFormREFR::PlayerRelation relation;
      auto& write = relation.write;
      const char* formTmp = "";
      ReadEx(entry, formDesc, &formTmp);
      write.form = FormDesc::FromString(formTmp);
      int64_t callTmp = 0;
      ReadEx(entry, call, &callTmp);
      write.call = static_cast<uint8_t>(callTmp);
      if (entry.at_pointer(other.GetData()).error() ==
          simdjson::error_code::SUCCESS) {
        const char* otherTmp = "";
        ReadEx(entry, other, &otherTmp);
        write.other = FormDesc::FromString(otherTmp);
      }
      ReadEx(entry, first, &write.first);
      ReadEx(entry, second, &write.second);
      int64_t valueTmp = 0;
      ReadEx(entry, value, &valueTmp);
      write.value = static_cast<int32_t>(valueTmp);
      ReadEx(entry, day, &relation.day);
      relations.push_back(std::move(relation));
    }
    res.playerRelations = std::move(relations);
  }

  // read only where present: an older record reads as none
  if (element.at_pointer(cellLeftHours.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, cellLeftHours, &jTmp);
    static const JsonPointer entries("entries"), hour("hour");
    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);
    std::vector<MpChangeFormREFR::CellLeftHour> hours;
    for (auto& entry : parsedEntries) {
      MpChangeFormREFR::CellLeftHour kept;
      const char* cellTmp = "";
      ReadEx(entry, formDesc, &cellTmp);
      kept.cell = FormDesc::FromString(cellTmp);
      int64_t hourTmp = 0;
      ReadEx(entry, hour, &hourTmp);
      kept.hour = static_cast<uint32_t>(hourTmp);
      hours.push_back(std::move(kept));
    }
    res.cellLeftHours = std::move(hours);
  }

  // ADR-068 rung 5: the keys as ToJson writes them, read only where
  // present (the migration: an older record reads as none and keeps its
  // formVersion)
  if (element.at_pointer(questRuns.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, questRuns, &jTmp);
    static const JsonPointer entries("entries"), quest("quest"),
      running("running"), seq("seq");
    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);
    std::vector<MpChangeFormREFR::QuestRun> parsed;
    for (auto& entry : parsedEntries) {
      MpChangeFormREFR::QuestRun run;
      const char* questTmp = "";
      ReadEx(entry, quest, &questTmp);
      run.quest = FormDesc::FromString(questTmp);
      ReadEx(entry, running, &run.running);
      ReadEx(entry, seq, &run.seq);
      parsed.push_back(std::move(run));
    }
    res.questRuns = std::move(parsed);
  }

  if (element.at_pointer(scriptVariables.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, scriptVariables, &jTmp);
    static const JsonPointer entries("entries"), form("form"),
      script("script"), var("var"), k("k"), i("i"), f("f"), b("b"), seq("seq");
    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);
    std::vector<MpChangeFormREFR::ScriptVariable> parsed;
    for (auto& entry : parsedEntries) {
      MpChangeFormREFR::ScriptVariable variable;
      const char* formTmp = "";
      ReadEx(entry, form, &formTmp);
      variable.form = FormDesc::FromString(formTmp);
      const char* scriptTmp = "";
      ReadEx(entry, script, &scriptTmp);
      variable.script = scriptTmp;
      const char* varTmp = "";
      ReadEx(entry, var, &varTmp);
      variable.var = varTmp;
      ReadEx(entry, k, &variable.k);
      ReadEx(entry, seq, &variable.seq);
      if (entry.at_pointer(i.GetData()).error() ==
          simdjson::error_code::SUCCESS) {
        int32_t iTmp = 0;
        ReadEx(entry, i, &iTmp);
        variable.i = iTmp;
      }
      if (entry.at_pointer(f.GetData()).error() ==
          simdjson::error_code::SUCCESS) {
        float fTmp = 0.f;
        ReadEx(entry, f, &fTmp);
        variable.f = fTmp;
      }
      if (entry.at_pointer(b.GetData()).error() ==
          simdjson::error_code::SUCCESS) {
        bool bTmp = false;
        ReadEx(entry, b, &bTmp);
        variable.b = bTmp;
      }
      parsed.push_back(std::move(variable));
    }
    res.scriptVariables = std::move(parsed);
  }

  // graphVariables: the key as ToJson writes it, read
  // only where present (the migration: an older record reads as none
  // and keeps its formVersion)
  if (element.at_pointer(graphVariables.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, graphVariables, &jTmp);
    static const JsonPointer entries("entries"), name("name"), k("k"), i("i"),
      f("f"), b("b"), seq("seq");
    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);
    std::vector<MpChangeFormREFR::GraphVariable> parsed;
    for (auto& entry : parsedEntries) {
      MpChangeFormREFR::GraphVariable variable;
      const char* nameTmp = "";
      ReadEx(entry, name, &nameTmp);
      variable.name = nameTmp;
      ReadEx(entry, k, &variable.k);
      ReadEx(entry, seq, &variable.seq);
      if (entry.at_pointer(i.GetData()).error() ==
          simdjson::error_code::SUCCESS) {
        int32_t iTmp = 0;
        ReadEx(entry, i, &iTmp);
        variable.i = iTmp;
      }
      if (entry.at_pointer(f.GetData()).error() ==
          simdjson::error_code::SUCCESS) {
        float fTmp = 0.f;
        ReadEx(entry, f, &fTmp);
        variable.f = fTmp;
      }
      if (entry.at_pointer(b.GetData()).error() ==
          simdjson::error_code::SUCCESS) {
        bool bTmp = false;
        ReadEx(entry, b, &bTmp);
        variable.b = bTmp;
      }
      parsed.push_back(std::move(variable));
    }
    res.graphVariables = std::move(parsed);
  }

  if (element.at_pointer(shoutRecord.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, shoutRecord, &jTmp);
    static const JsonPointer shouts("shouts"), wordsKnown("wordsKnown"),
      wordsUnlocked("wordsUnlocked");
    ShoutRecord record;
    std::vector<std::string> data;
    ReadVector(jTmp, shouts, &data);
    record.shouts = ToFormDescsArray(data);
    data.clear();
    ReadVector(jTmp, wordsKnown, &data);
    record.wordsKnown = ToFormDescsArray(data);
    data.clear();
    ReadVector(jTmp, wordsUnlocked, &data);
    record.wordsUnlocked = ToFormDescsArray(data);
    res.shoutRecord = record;
  }

  // the crime record, read only where present: an older record reads as
  // none
  if (element.at_pointer(crimeRecord.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, crimeRecord, &jTmp);
    static const JsonPointer crimeGold("crimeGold"), faction("faction"),
      violent("violent"), nonViolent("nonViolent"), jail("jail"), days("days"),
      releaseAt("releaseAt"), belongings("belongings"), entries("entries");
    CrimeRecord record;
    std::vector<simdjson::dom::element> golds;
    ReadVector(jTmp, crimeGold, &golds);
    for (const auto& g : golds) {
      CrimeGold entry;
      const char* tmp;
      ReadEx(g, faction, &tmp);
      entry.faction = FormDesc::FromString(tmp);
      ReadEx(g, violent, &entry.violent);
      ReadEx(g, nonViolent, &entry.nonViolent);
      record.crimeGold.push_back(std::move(entry));
    }
    if (jTmp.at_pointer(jail.GetData()).error() ==
        simdjson::error_code::SUCCESS) {
      simdjson::dom::element jailTmp;
      ReadEx(jTmp, jail, &jailTmp);
      JailTerm term;
      const char* tmp;
      ReadEx(jailTmp, faction, &tmp);
      term.faction = FormDesc::FromString(tmp);
      ReadEx(jailTmp, days, &term.days);
      ReadEx(jailTmp, releaseAt, &term.releaseAt);
      // the migration: a term written before the record kept its player's
      // stacks per hold carries them as its own; they load as the player's
      // in the term's hold, and the term is written without them
      if (jailTmp.at_pointer(belongings.GetData()).error() ==
          simdjson::error_code::SUCCESS) {
        simdjson::dom::element belongingsTmp;
        ReadEx(jailTmp, belongings, &belongingsTmp);
        const Inventory onTerm = Inventory::FromJson(belongingsTmp);
        if (!onTerm.IsEmpty()) {
          record.AddBelongings(term.faction, onTerm.entries);
        }
      }
      // a term written while the server judged an escape by the prisoner's
      // cell carries that test's "arrived" mark: read past, and written no
      // more (the escape is the prisoner's own game's report, JailEscape)
      record.jail = std::move(term);
    }
    // the player's own stacks in each hold's belongings chest, read only
    // where present: an older record reads as none
    if (jTmp.at_pointer(belongings.GetData()).error() ==
        simdjson::error_code::SUCCESS) {
      std::vector<simdjson::dom::element> helds;
      ReadVector(jTmp, belongings, &helds);
      for (const auto& h : helds) {
        const char* tmp;
        ReadEx(h, faction, &tmp);
        simdjson::dom::element entriesTmp;
        ReadEx(h, entries, &entriesTmp);
        const Inventory held = Inventory::FromJson(entriesTmp);
        if (!held.IsEmpty()) {
          record.AddBelongings(FormDesc::FromString(tmp), held.entries);
        }
      }
    }
    res.crimeRecord = std::move(record);
  }

  if (element.at_pointer(runningEffects.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, runningEffects, &jTmp);
    static const JsonPointer entries("entries"), effect("effect"),
      source("source"), caster("caster"), kind("kind"), av("av"),
      secondAv("secondAv"), secondWeight("secondWeight"),
      magnitude("magnitude"), durationS("durationS"), elapsedS("elapsedS"),
      asOf("asOf"), recover("recover"), detrimental("detrimental"),
      noDuration("noDuration"), reanimate("reanimate");

    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);

    std::vector<RunningEffect> running(parsedEntries.size());
    for (size_t i = 0; i != parsedEntries.size(); ++i) {
      auto& e = running[i];
      const char* tmp;
      ReadEx(parsedEntries[i], effect, &tmp);
      e.effect = FormDesc::FromString(tmp);
      ReadEx(parsedEntries[i], source, &tmp);
      e.source = FormDesc::FromString(tmp);
      if (parsedEntries[i].at_pointer(caster.GetData()).error() ==
          simdjson::error_code::SUCCESS) {
        ReadEx(parsedEntries[i], caster, &tmp);
        e.caster = FormDesc::FromString(tmp);
      }
      ReadEx(parsedEntries[i], kind, &e.kind);
      ReadEx(parsedEntries[i], av, &e.av);
      ReadEx(parsedEntries[i], secondAv, &e.secondAv);
      ReadEx(parsedEntries[i], secondWeight, &e.secondWeight);
      ReadEx(parsedEntries[i], magnitude, &e.magnitude);
      ReadEx(parsedEntries[i], durationS, &e.durationS);
      ReadEx(parsedEntries[i], elapsedS, &e.elapsedS);
      // absent in records written before it was kept
      if (parsedEntries[i].at_pointer(asOf.GetData()).error() ==
          simdjson::error_code::SUCCESS) {
        ReadEx(parsedEntries[i], asOf, &e.asOfMs);
      }
      ReadEx(parsedEntries[i], recover, &e.recover);
      ReadEx(parsedEntries[i], detrimental, &e.detrimental);
      ReadEx(parsedEntries[i], noDuration, &e.noDuration);
      // absent in records written before it was kept, and in every effect
      // but a thrall's reanimate
      if (parsedEntries[i].at_pointer(reanimate.GetData()).error() ==
          simdjson::error_code::SUCCESS) {
        ReadEx(parsedEntries[i], reanimate, &e.reanimate);
      }
    }
    res.runningEffects = running;
  }

  if (element.at_pointer(favorites.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, favorites, &jTmp);
    static const JsonPointer entries("entries");
    static const JsonPointer hotkey("hotkey");

    std::vector<simdjson::dom::element> parsedEntries;
    ReadVector(jTmp, entries, &parsedEntries);

    std::vector<Favorite> kept(parsedEntries.size());
    for (size_t i = 0; i != parsedEntries.size(); ++i) {
      const char* tmp;
      ReadEx(parsedEntries[i], formDesc, &tmp);
      kept[i].form = FormDesc::FromString(tmp);
      int32_t hotkeyTmp = -1;
      ReadEx(parsedEntries[i], hotkey, &hotkeyTmp);
      kept[i].hotkey =
        hotkeyTmp >= 0 && hotkeyTmp <= 7 ? static_cast<int8_t>(hotkeyTmp) : -1;
    }
    res.favorites = kept;
  }

  if (element.at_pointer(staffRank.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    uint32_t tmp = 0;
    ReadEx(element, staffRank, &tmp);
    res.staffRank = static_cast<uint8_t>(tmp > 3 ? 3 : tmp);
  }

  if (element.at_pointer(raceMenuPreset.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    const char* tmp;
    ReadEx(element, raceMenuPreset, &tmp);
    res.raceMenuPreset = tmp;
  }

  if (element.at_pointer(actorValueRecord.GetData()).error() ==
      simdjson::error_code::SUCCESS) {
    ReadEx(element, actorValueRecord, &jTmp);
    static const JsonPointer bases("bases"), skills("skills"),
      legendary("legendary"), av("av"), base("base"), skill("skill"),
      level("level"), xp("xp"), threshold("threshold"), count("count"),
      perks("perks"), perkPicks("perkPicks");
    ActorValueRecord record;

    std::vector<simdjson::dom::element> parsed;
    ReadVector(jTmp, bases, &parsed);
    for (auto& entry : parsed) {
      uint32_t avTmp = 0;
      double baseTmp = 0;
      ReadEx(entry, av, &avTmp);
      ReadEx(entry, base, &baseTmp);
      record.bases.emplace_back(static_cast<uint8_t>(avTmp),
                                static_cast<float>(baseTmp));
    }
    parsed.clear();
    ReadVector(jTmp, skills, &parsed);
    for (auto& entry : parsed) {
      uint32_t skillTmp = 0;
      double levelTmp = 0, xpTmp = 0, thresholdTmp = 0;
      ReadEx(entry, skill, &skillTmp);
      ReadEx(entry, level, &levelTmp);
      ReadEx(entry, xp, &xpTmp);
      ReadEx(entry, threshold, &thresholdTmp);
      record.skills.push_back(ActorValueRecord::Skill{
        static_cast<uint8_t>(skillTmp), static_cast<float>(levelTmp),
        static_cast<float>(xpTmp), static_cast<float>(thresholdTmp) });
    }
    parsed.clear();
    ReadVector(jTmp, legendary, &parsed);
    for (auto& entry : parsed) {
      uint32_t skillTmp = 0, countTmp = 0;
      ReadEx(entry, skill, &skillTmp);
      ReadEx(entry, count, &countTmp);
      record.legendary.emplace_back(static_cast<uint8_t>(skillTmp),
                                    static_cast<uint16_t>(countTmp));
    }
    // the perks held: absent in older records
    if (jTmp.at_pointer(perks.GetData()).error() ==
        simdjson::error_code::SUCCESS) {
      ReadVector(jTmp, perks, &record.perks);
      // sorted and unique, as HasPerk's binary search reads them (a
      // hand-edited record is the one way they would not be)
      std::sort(record.perks.begin(), record.perks.end());
      record.perks.erase(std::unique(record.perks.begin(), record.perks.end()),
                         record.perks.end());
    }
    double xpTmp = 0, thresholdTmp = 0;
    uint32_t levelTmp = 1;
    ReadEx(jTmp, xp, &xpTmp);
    ReadEx(jTmp, threshold, &thresholdTmp);
    ReadEx(jTmp, level, &levelTmp);
    record.xp = static_cast<float>(xpTmp);
    record.threshold = static_cast<float>(thresholdTmp);
    record.level = static_cast<uint16_t>(levelTmp);
    // the picks the server granted: absent in a
    // record from before the counter, which counted every perk held against
    // the points; read as the perks held capped at the points the level
    // earned, so such a record keeps the points it showed
    if (jTmp.at_pointer(perkPicks.GetData()).error() ==
        simdjson::error_code::SUCCESS) {
      uint32_t picksTmp = 0;
      ReadEx(jTmp, perkPicks, &picksTmp);
      record.perkPicks = static_cast<uint16_t>(
        std::min<uint32_t>(picksTmp, std::numeric_limits<uint16_t>::max()));
    } else {
      const size_t earned = record.level > 0 ? record.level - 1 : 0;
      record.perkPicks =
        static_cast<uint16_t>(std::min(earned, record.perks.size()));
    }
    res.actorValueRecord = record;
  }

  // ADR-043 decision 2: a raw-shape record under a known order is written
  // plugin-relative under the order it was saved in (rawOrder, else the
  // running one) and read back under the running one. The migration is a
  // save and a load, the one conversion path for both; the result keeps
  // formVersion 1 so the driver writes it back as version 2.
  if (files && !pluginRelative) {
    const std::string described =
      ToJson(res, rawOrder ? rawOrder : files).dump();
    simdjson::dom::parser parser;
    simdjson::dom::element rebased = parser.parse(described).value();
    MpChangeForm migrated = JsonToChangeForm(rebased, files, nullptr);
    migrated.formVersion = 1;
    return migrated;
  }

  return res;
}

void LearnedSpells::LearnSpell(const Data::key_type spellId)
{
  _learnedSpellIds.emplace(spellId);
}

void LearnedSpells::ForgetSpell(const Data::key_type spellId)
{
  _learnedSpellIds.erase(spellId);
}

size_t LearnedSpells::Count() const noexcept
{
  return _learnedSpellIds.size();
}

bool LearnedSpells::IsSpellLearned(const Data::key_type spellId) const
{
  return _learnedSpellIds.count(spellId) != 0;
}

std::vector<LearnedSpells::Data::key_type> LearnedSpells::GetLearnedSpells()
  const
{
  return std::vector(_learnedSpellIds.begin(), _learnedSpellIds.end());
}

void ReadBooks::MarkRead(const Data::key_type baseId)
{
  _bookIds.emplace(baseId);
}

bool ReadBooks::IsRead(const Data::key_type baseId) const
{
  return _bookIds.count(baseId) != 0;
}

size_t ReadBooks::Count() const noexcept
{
  return _bookIds.size();
}

std::vector<ReadBooks::Data::key_type> ReadBooks::GetReadBooks() const
{
  return std::vector(_bookIds.begin(), _bookIds.end());
}
