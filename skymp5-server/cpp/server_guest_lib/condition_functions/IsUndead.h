#pragma once
#include "ConditionFunction.h"

namespace ConditionFunctions {
// ADR-039, UESP "Skyrim Mod:Function Indices" 715:
// the engine's IsUndead is the ActorTypeUndead keyword on the actor
// (Skyrim.esm 0x13796, the vampire races carry it); a player's
// vampirism is undeclared state until its M5 verb, so a vampire player
// reads undead only through its race
class IsUndead : public ConditionFunction
{
public:
  const char* GetName() const override;

  uint16_t GetFunctionIndex() const override;

  float Execute(MpActor& actor, uint32_t parameter1, uint32_t parameter2,
                const ConditionEvaluatorContext& context) override;
};
}
