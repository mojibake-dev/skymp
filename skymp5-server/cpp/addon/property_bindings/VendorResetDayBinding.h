#pragma once
#include "PropertyBinding.h"

// mp.get(refrId, "vendorResetDay"): a merchant container's restock day as the
// server records it, the shared clock's whole days passed at the last reset
// its barter's holder reported with the container's contents (ADR-063); read
// from the record without loading the reference (WorldState's
// RecordedVendorResetDay), null for none. Read-only: the record changes by
// the holder's report alone.
class VendorResetDayBinding : public PropertyBinding
{
public:
  std::string GetPropertyName() const override { return "vendorResetDay"; }
  Napi::Value Get(Napi::Env env, ScampServer& scampServer,
                  uint32_t formId) override;
};
