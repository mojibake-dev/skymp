#pragma once
#include "PropertyBinding.h"

// mp.get(0, "worldForms"): the world's kept writes to forms nobody owns as
// the server keeps them on its journal, in their order:
// [{form, call, other, first, second, value}], the form and the other form
// ids of the running load order (a plugin the order lacks leaves its row
// out; other is 0 for an essential flag), call the native's code (1
// Faction.SetAlly, 2 SetEnemy, 3 SetReaction, 4 ActorBase.SetEssential);
// read-only, for the lab's claims (labState's worldForms)
class WorldFormsBinding : public PropertyBinding
{
public:
  std::string GetPropertyName() const override { return "worldForms"; }
  Napi::Value Get(Napi::Env env, ScampServer& scampServer,
                  uint32_t formId) override;
};
