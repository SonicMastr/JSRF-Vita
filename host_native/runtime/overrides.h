#pragma once
// Overrides (spec M14-D11): a host function in place of a function's translation, for every call of it, direct or
// indirect. An XDK replacement must be one (the translation of a D3D or DSOUND function would drive hardware that is
// not there), and so are the decompiled rows and M16's hand-optimized hot paths.
//
// A translation's slot holds a plain game::recomp::Function, and an adapter is a different shape (xkrnl::NativeEntry
// over a GuestFrame), so each override gets a bridge: one of a fixed set of functions, bridge<I>, that runs the
// adapter stored at index I.
#include <game/recomp/cpu.h>
#include <xkrnl/adapter.h>

#include <cstddef>
#include <cstdint>

namespace native {

// How many overrides a run can hold: the XDK replacements (154 rows today) and the decompiled rows (about 300), with
// room to grow.
constexpr size_t kMaxOverrides = 2048;

// Makes every translated call of the function at `address` run `entry`. False when the translation has no entry
// there (nothing calls it); stops the process when kMaxOverrides are in use.
bool override_with_adapter(uint32_t address, xkrnl::NativeEntry entry);
// Puts every translation back (tests).
void clear_overrides();

// Runs `entry` on `c`'s registers through a GuestFrame (call_external and the bridges both do).
void run_adapter(game::recomp::Cpu& c, xkrnl::NativeEntry entry);

}  // namespace native
