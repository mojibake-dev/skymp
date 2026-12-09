#include "VendorResetDayBinding.h"
#include "WorldState.h"

Napi::Value VendorResetDayBinding::Get(Napi::Env env, ScampServer& scampServer,
                                       uint32_t formId)
{
  const auto day =
    scampServer.GetPartOne()->worldState.RecordedVendorResetDay(formId);
  if (!day) {
    return env.Null();
  }
  return Napi::Number::New(env, *day);
}
