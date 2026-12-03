#pragma once

// An interrupt package: a procedure the engine puts on an actor for its own
// reaction (an alarm, a steal warning, a flee, a dialogue in the world) and
// keeps through an evaluation with no reset. EvaluatePackage (Address Library
// 37401) asks 29581 of the running package, which answers yes for the
// procedures from kActivate to kReactToDead, kDoNothing, kInGameDialogue,
// kSurface and from kAvoidPlayer to kCannibal, and then keeps it and picks no
// new package (read from Ghidra's decompile). The types are
// CommonLibSSE-NG's PACKAGE_PROCEDURE_TYPE (include/RE/T/TESPackage.h:34-83),
// taken by name; std only, so the server's T0 build reaches it by path.
namespace InterruptPackage {
template <class Procedure>
bool Is(Procedure procedure)
{
  (void)procedure;
  return false;
}
}
