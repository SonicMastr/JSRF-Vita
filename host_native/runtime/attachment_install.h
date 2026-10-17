#pragma once
#include <string>

namespace native {
// Installs the native attachment simulation (attachment_simulation.h) at 0x00015520, once at startup, after the game
// rows are selected and before guest threads start (M16 native-hierarchy spec, "Native attachment simulation").
//
// It is skipped (true, installed = false) when a write observer is installed, when any of its nineteen helpers is not
// the selected game row (so --replacements none keeps every translation), or when another override already owns
// 0x00015520. Fails (false, with `error`) when the translation has no 0x00015520 entry with a function, a non-null
// slot and RET 0. A second call with the body installed reports installed = true. The selected helper rows and the
// null write hook must stay as they are until clear_overrides, which puts the translation back.
bool install_attachment(bool& installed, std::string& error);
}  // namespace native
