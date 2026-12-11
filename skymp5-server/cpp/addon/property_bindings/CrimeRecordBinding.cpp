#include "CrimeRecordBinding.h"

Napi::Value CrimeRecordBinding::Get(Napi::Env env, ScampServer& scampServer,
                                    uint32_t formId)
{
  auto& partOne = scampServer.GetPartOne();
  auto& actor = partOne->worldState.GetFormAt<MpActor>(formId);
  const auto record = actor.GetCrimeRecord();
  const auto& files = partOne->worldState.espmFiles;
  auto gold = Napi::Array::New(env, record.crimeGold.size());
  uint32_t i = 0;
  for (const auto& g : record.crimeGold) {
    auto entry = Napi::Object::New(env);
    entry.Set("faction", Napi::Number::New(env, g.faction.ToFormId(files)));
    entry.Set("violent", Napi::Number::New(env, g.violent));
    entry.Set("nonViolent", Napi::Number::New(env, g.nonViolent));
    gold.Set(i++, entry);
  }
  auto result = Napi::Object::New(env);
  result.Set("crimeGold", gold);
  // the player's own stacks in each hold's belongings chest, a term standing
  // or not: the hold's crime faction and how many items
  auto held = Napi::Array::New(env, record.belongings.size());
  uint32_t j = 0;
  for (const auto& b : record.belongings) {
    uint32_t count = 0;
    for (const auto& entry : b.entries.entries) {
      count += entry.count;
    }
    auto entry = Napi::Object::New(env);
    entry.Set("faction", Napi::Number::New(env, b.faction.ToFormId(files)));
    entry.Set("count", Napi::Number::New(env, count));
    held.Set(j++, entry);
  }
  result.Set("belongings", held);
  if (!record.jail) {
    result.Set("jail", env.Null());
    return result;
  }
  // the player's own stacks in the term's hold's belongings chest
  uint32_t belongings = 0;
  if (const Inventory* held = record.BelongingsIn(record.jail->faction)) {
    for (const auto& entry : held->entries) {
      belongings += entry.count;
    }
  }
  auto jail = Napi::Object::New(env);
  jail.Set("faction",
           Napi::Number::New(env, record.jail->faction.ToFormId(files)));
  jail.Set("days", Napi::Number::New(env, record.jail->days));
  jail.Set("releaseAt", Napi::Number::New(env, record.jail->releaseAt));
  jail.Set("belongings", Napi::Number::New(env, belongings));
  result.Set("jail", jail);
  return result;
}
