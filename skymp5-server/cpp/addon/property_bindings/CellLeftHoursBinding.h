#pragma once
#include "PropertyBinding.h"

// mp.get(0, "cellLeftHours"): the Calendar hour at which each unhosted
// cell's last host left it, as the server keeps them on its journal until
// the cell's next grant carries the hour (ADR-063): [{cell, hour}], the
// cell a form id of the running load order (a plugin the order lacks leaves
// its row out); read-only, for the lab's claims (labState's cellLeftHours)
class CellLeftHoursBinding : public PropertyBinding
{
public:
  std::string GetPropertyName() const override { return "cellLeftHours"; }
  Napi::Value Get(Napi::Env env, ScampServer& scampServer,
                  uint32_t formId) override;
};
