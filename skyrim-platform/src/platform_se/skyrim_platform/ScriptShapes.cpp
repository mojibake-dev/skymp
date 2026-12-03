#include "ScriptShapes.h"
#include <RE/B/BSAtomic.h>
#include <RE/I/IObjectHandlePolicy.h>
#include <RE/O/Object.h>
#include <RE/O/ObjectTypeInfo.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESObjectREFR.h>
#include <RE/V/VirtualMachine.h>
#include <fstream>
#include <mutex>
#include <sstream>

namespace {
std::mutex g_tableMutex;
std::vector<ScriptShapes::Row> g_table;

std::vector<std::string> Words(const std::string& text)
{
  std::istringstream in(text);
  std::vector<std::string> out;
  std::string word;
  while (in >> word) {
    out.push_back(word);
  }
  return out;
}

// a class's own properties and named states (ObjectTypeInfo's PropertyInfo
// and NamedStateInfo, CommonLibSSE-NG include/RE/O/ObjectTypeInfo.h:70-121,
// their counts and iterators at :158-172); a parent's are its own
ScriptShapes::ClassShape ShapeOfClass(const RE::BSScript::ObjectTypeInfo* cls)
{
  ScriptShapes::ClassShape out;
  out.name = cls->GetName() ? cls->GetName() : "";
  const auto* properties = cls->GetPropertyIter();
  for (std::uint32_t i = 0; properties && i < cls->GetNumProperties(); ++i) {
    out.properties.emplace_back(properties[i].name.c_str());
  }
  const auto* states = cls->GetNamedStateIter();
  for (std::uint32_t i = 0; states && i < cls->GetNumNamedStates(); ++i) {
    out.states.emplace_back(states[i].name.c_str());
  }
  return out;
}
}

bool ScriptShapes::ParseRow(const std::string& line, Row& out)
{
  if (line.empty() || line[0] == '#') {
    return false;
  }
  const auto colon = line.find(": ");
  const auto bar =
    colon == std::string::npos ? colon : line.find(" | ", colon);
  if (colon == std::string::npos || bar == std::string::npos) {
    return false;
  }
  const auto shape = Words(line.substr(0, colon));
  if (shape.size() != 1) {
    return false;
  }
  out.shape = shape[0];
  out.properties = Words(line.substr(colon + 2, bar - colon - 2));
  out.states = Words(line.substr(bar + 3));
  return true;
}

// the reference by its id (TESForm::LookupByID, under the form table's own
// lock), its handle through the VM's handle policy and its attached scripts
// under the VM's lock, as TrapFamily::RoleOf reads them (TrapFamily.cpp)
std::vector<std::vector<ScriptShapes::ClassShape>> ScriptShapes::Of(
  uint32_t formId)
{
  std::vector<std::vector<ClassShape>> out;
  RE::TESForm* form = formId != 0 ? RE::TESForm::LookupByID(formId) : nullptr;
  RE::TESObjectREFR* ref = form ? form->AsReference() : nullptr;
  if (!ref) {
    return out;
  }
  auto* vm = VM::GetSingleton();
  auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
  if (!policy) {
    return out;
  }
  const RE::VMHandle handle =
    policy->GetHandleForObject(ref->GetFormType(), ref);
  RE::BSSpinLockGuard guard{ vm->attachedScriptsLock };
  const auto it = vm->attachedScripts.find(handle);
  if (it == vm->attachedScripts.end()) {
    return out;
  }
  auto& scripts = it->second;
  for (std::uint32_t i = 0; i < scripts.size(); ++i) {
    RE::BSScript::Object* script = scripts[i].get();
    const RE::BSScript::ObjectTypeInfo* cls =
      script ? script->GetTypeInfo() : nullptr;
    std::vector<ClassShape> chain;
    for (int depth = 0; cls && depth < 16; ++depth, cls = cls->GetParent()) {
      chain.push_back(ShapeOfClass(cls));
    }
    out.push_back(std::move(chain));
  }
  return out;
}

void ScriptShapes::Load()
{
  std::vector<Row> rows;
  std::ifstream file("Data/Platform/papyrus-shapes.txt");
  if (file.is_open()) {
    std::string line;
    while (std::getline(file, line)) {
      Row row;
      if (ParseRow(line, row)) {
        rows.push_back(std::move(row));
      }
    }
  }
  logger::info("[verb:papyrus-events] {} script shape(s) from "
               "Data/Platform/papyrus-shapes.txt{}",
               rows.size(),
               file.is_open() ? "" : " (no such file: no shape known)");
  std::lock_guard l(g_tableMutex);
  g_table = std::move(rows);
}

std::vector<ScriptShapes::Row> ScriptShapes::Table()
{
  std::lock_guard l(g_tableMutex);
  return g_table;
}
