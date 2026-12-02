#pragma once

#include "NapiHelper.h"

namespace ObjectReferenceApi {

Napi::Value SetCollision(const Napi::CallbackInfo& info);
Napi::Value GetCollision(const Napi::CallbackInfo& info);
Napi::Value SetServerMirror(const Napi::CallbackInfo& info);

inline void Register(Napi::Env env, Napi::Object& exports)
{
  exports.Set(
    "setCollision",
    Napi::Function::New(env, NapiHelper::WrapCppExceptions(SetCollision)));
  exports.Set(
    "getCollision",
    Napi::Function::New(env, NapiHelper::WrapCppExceptions(GetCollision)));
  exports.Set(
    "setServerMirror",
    Napi::Function::New(env, NapiHelper::WrapCppExceptions(SetServerMirror)));
}
}
