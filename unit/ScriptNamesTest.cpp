#include "TestUtils.hpp"
#include "papyrus-vm/Utils.h" // stricmp
#include "script_storages/IScriptStorage.h"
#include <catch2/catch_all.hpp>
#include <cstring>
#include <set>
#include <string>

PartOne& GetPartOne();

namespace {
// A storage that holds one script, its pex never read: the virtual machine
// asks for it only when a reference's record attaches it, and the ask throws,
// so the case reads whether the reference kept the script
class OneScriptStorage : public IScriptStorage
{
public:
  explicit OneScriptStorage(const char* name)
    : names{ CIString(name, name + strlen(name)) }
    , name(name)
  {
  }

  std::vector<uint8_t> GetScriptPex(const char* scriptName) override
  {
    if (!Utils::stricmp(scriptName, name.data())) {
      throw std::runtime_error("attached");
    }
    return {};
  }

  const std::set<CIString>& ListScripts(bool) override { return names; }

private:
  std::set<CIString> names;
  std::string name;
};

std::string AttachedOnLoad(uint32_t refId, const char* scriptName)
{
  PartOne& p = GetPartOne();
  p.worldState.AttachScriptStorage(
    std::make_shared<OneScriptStorage>(scriptName));
  try {
    p.worldState.GetFormAt<MpObjectReference>(refId).SendPapyrusEvent(
      "OnLoad");
  } catch (std::exception& e) {
    return e.what();
  }
  return "";
}
}

// A reference keeps every script its record attaches that the storage holds,
// whatever the script's name and wherever the reference stands: no name list
// decides what the virtual machine runs (ADR-068: a script runs on its
// object's owner)
TEST_CASE("An exterior reference of the game files keeps a script its record "
          "attaches that the storage holds",
          "[ScriptNames]")
{
  // a weapon rack in Riverwood (Tamriel), its activator's script
  REQUIRE(AttachedOnLoad(0xacd81, "WeaponRackActivateSCRIPT") == "attached");
}

TEST_CASE("A reference keeps DA06PreRitualSceneTriggerScript when the storage "
          "holds it",
          "[ScriptNames]")
{
  // the trigger in Largashbur's longhouse
  REQUIRE(AttachedOnLoad(0xeab2b, "DA06PreRitualSceneTriggerScript") ==
          "attached");
}
