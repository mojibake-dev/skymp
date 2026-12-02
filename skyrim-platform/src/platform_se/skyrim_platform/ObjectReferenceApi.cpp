#include "ObjectReferenceApi.h"

#include "NullPointerException.h"
#include "ResetVisit.h"

namespace {
RE::TESObjectREFR* GetArgObjectReference(const Napi::Value& arg)
{
  auto formId = NapiHelper::ExtractUInt32(arg, "refrFormId");
  auto refr = RE::TESForm::LookupByID<RE::TESObjectREFR>(formId);

  if (!refr) {
    throw NullPointerException("refr");
  }

  return refr;
}
}

Napi::Value ObjectReferenceApi::SetCollision(const Napi::CallbackInfo& info)
{
  auto refr = GetArgObjectReference(info[0]);
  refr->SetCollision(NapiHelper::ExtractBoolean(info[1], "collision"));
  return info.Env().Undefined();
}

// Whether the reference collides: its kCollisionsDisabled record flag
// (CommonLibSSE-NG include/RE/T/TESObjectREFR.h:169) clear, the bit
// SetCollision writes (src/RE/T/TESObjectREFR.cpp:848-855)
Napi::Value ObjectReferenceApi::GetCollision(const Napi::CallbackInfo& info)
{
  auto refr = GetArgObjectReference(info[0]);
  const bool disabled =
    (refr->GetFormFlags() &
     RE::TESObjectREFR::RecordFlags::kCollisionsDisabled) != 0;
  return Napi::Boolean::New(info.Env(), !disabled);
}

// A created reference this game's view placed as the server's copy, marked or
// unmarked for the cell reset pass's visit (ResetVisit.h): the form id alone,
// no lookup, so a copy already deleted is unmarked all the same
Napi::Value ObjectReferenceApi::SetServerMirror(const Napi::CallbackInfo& info)
{
  ResetVisit::SetMirror(NapiHelper::ExtractUInt32(info[0], "refrFormId"),
                        NapiHelper::ExtractBoolean(info[1], "mirror"));
  return info.Env().Undefined();
}
