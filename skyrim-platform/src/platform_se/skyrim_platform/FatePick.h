#pragma once

#include <cstdint>

// A row the fate writes into the engine's leveled or container picks
// (CALCED_OBJECT, CommonLibSSE-NG include/RE/T/TESLeveledList.h:27-37): its
// form, its count, the two pads zeroed, and the engine's empty container
// extra. A value-built row's ContainerItemExtra holds healthMult 100
// (src/RE/C/ContainerItemExtra.cpp:14-19). The container adder 16128 takes
// a row's extra as empty only with no owner and a healthMult of 1.0 (11520)
// and applies any other (11535), which gives a weapon or an armor
// ExtraHealth from healthMult: a condition of 100, far past any tempering,
// whose term in the weapon damage function (26410, through 26498) adds
// about 1781 to each hit (1.6.1170). The header
// is std only, the picks a template, so the server's unit build reaches it by
// path (ADR-093: a hit's number is the registering engine's).
namespace FatePick {

// the engine's condition of an untouched item (11520's empty test)
inline constexpr float kNoCondition = 1.0f;

template <class Picks, class Form, class Count>
void Append(Picks& picks, Form* form, Count count)
{
  auto& pick = picks.emplace_back();
  pick.form = form;
  pick.count = static_cast<decltype(pick.count)>(count);
  pick.pad0A = 0;
  pick.pad0C = 0;
  pick.containerItem.owner = nullptr;
  pick.containerItem.healthMult = kNoCondition;
}

}
