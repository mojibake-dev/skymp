#include "CellLeftHoursBinding.h"

Napi::Value CellLeftHoursBinding::Get(Napi::Env env, ScampServer& scampServer,
                                      uint32_t)
{
  auto& partOne = scampServer.GetPartOne();
  auto arr = Napi::Array::New(env);
  uint32_t k = 0;
  for (const auto& kept : partOne->GetCellLeftHours()) {
    uint32_t cell = 0;
    try {
      cell = kept.cell.ToFormId(partOne->worldState.espmFiles);
    } catch (const std::exception&) {
      continue;
    }
    auto row = Napi::Object::New(env);
    row.Set("cell", Napi::Number::New(env, cell));
    row.Set("hour", Napi::Number::New(env, kept.hour));
    arr.Set(k++, row);
  }
  return arr;
}
