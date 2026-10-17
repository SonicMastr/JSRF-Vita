#pragma once
#include <string>

namespace native {
// Installs the native collision gather (collision_gather.h) at 0x000163D0, once at startup, after the game rows are
// selected and before guest threads start (spec M16, native overrides).
//
// It is skipped (true, installed = false) when any of the four matrix rows it calls (0x001BA9C0 push, 0x001BA8F0 load,
// 0x001BABA0 transform_points, 0x001BAA50 pop) is not the selected game row, as with the model walker and the
// material record: so --replacements none keeps every translation (the M15 null comparison). It is also skipped when
// another override already owns 0x000163D0. Unlike its siblings it installs whatever the write hook: the body tracks
// every write (fold ruling R2). Fails (false, with `error`) when the translation has no 0x000163D0 entry with a slot
// and RET 0, or no slot for one of its six helpers. A second call with the body installed reports installed = true.
// The helpers are called through their slots, read at each call; clear_overrides puts the translation back.
bool install_collision_gather(bool& installed, std::string& error);
}  // namespace native
