#pragma once
#include "PropertyBinding.h"

// mp.get(actor, "crimeRecord"): the player's standing with the law as the
// record holds it (CrimeRecord.h): {crimeGold: [{faction, violent,
// nonViolent}], jail: {faction, days, releaseAt, belongings} or null}, each
// faction a form id, releaseAt the shared clock's day the term ends and
// belongings the count of items the strip put into the faction's chest for it;
// read-only: the record changes by the player's own game's reports only.
class CrimeRecordBinding : public PropertyBinding
{
public:
  std::string GetPropertyName() const override { return "crimeRecord"; }
  Napi::Value Get(Napi::Env env, ScampServer& scampServer,
                  uint32_t formId) override;
};
