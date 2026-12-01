#pragma once

#include <cstdint>

// A row the fate writes into the engine's leveled or container picks
// (CALCED_OBJECT, CommonLibSSE-NG include/RE/T/TESLeveledList.h:27-37): its
// form, its count and the two pads zeroed, the rest as the row was built.
// The header is std only, the picks a template, so the server's unit build
// reaches it by path.
namespace FatePick {

template <class Picks, class Form, class Count>
void Append(Picks& picks, Form* form, Count count)
{
  auto& pick = picks.emplace_back();
  pick.form = form;
  pick.count = static_cast<decltype(pick.count)>(count);
  pick.pad0A = 0;
  pick.pad0C = 0;
}

}
