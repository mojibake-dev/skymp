#include "WorldFormsBinding.h"

Napi::Value WorldFormsBinding::Get(Napi::Env env, ScampServer& scampServer,
                                   uint32_t)
{
  auto& partOne = scampServer.GetPartOne();
  auto arr = Napi::Array::New(env);
  uint32_t k = 0;
  for (const auto& write : partOne->GetWorldForms()) {
    uint32_t form = 0;
    uint32_t other = 0;
    try {
      form = write.form.ToFormId(partOne->worldState.espmFiles);
      if (write.call != 4) {
        other = write.other.ToFormId(partOne->worldState.espmFiles);
      }
    } catch (const std::exception&) {
      continue;
    }
    auto row = Napi::Object::New(env);
    row.Set("form", Napi::Number::New(env, form));
    row.Set("call", Napi::Number::New(env, write.call));
    row.Set("other", Napi::Number::New(env, other));
    row.Set("first", Napi::Boolean::New(env, write.first));
    row.Set("second", Napi::Boolean::New(env, write.second));
    row.Set("value", Napi::Number::New(env, write.value));
    arr.Set(k++, row);
  }
  return arr;
}
