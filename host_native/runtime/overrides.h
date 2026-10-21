#pragma once
// Overrides (spec M14-D11): a host function in place of a function's translation, for every call of it, direct or
// indirect. An XDK replacement must be one (the translation of a D3D or DSOUND function would drive hardware that is
// not there), and so are the decompiled rows and M16's hand-optimized hot paths.
//
// A translation's slot holds a plain game::recomp::Function, and an adapter is a different shape (xkrnl::NativeEntry
// over a GuestFrame), so each override gets a bridge: one of a fixed set of functions, bridge<I>, that runs the
// adapter stored at index I.
#include <game/recomp/cpu.h>
#include <game/recomp/runtime.h>
#include <xkrnl/adapter.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace native {

// How many overrides a run can hold: the XDK replacements (154 rows today), the trapped XDK functions, the game
// patches and the decompiled rows (315), about 560 in all, with room for M16's hot paths.
constexpr size_t kMaxOverrides = 2048;

// Makes every translated call of the function at `address` run `entry`. False when the translation has no entry
// there (nothing calls it); stops the process when kMaxOverrides are in use.
bool override_with_adapter(uint32_t address, xkrnl::NativeEntry entry);
// The same for a decompiled game function (spec M14-D11), whose call leaves the guest stack and the registers as the
// hybrid host's register-keeping entry for it does (run_game_row): `shape` is what that entry copies and keeps.
bool override_with_game_row(uint32_t address, xkrnl::NativeEntry entry, const xkrnl::CallShape& shape);
// The same with the row's compile-time bridge in the slot (run_typed_game_row<F, C>, typed_game_row.h, for the F and C
// whose adapter and shape `entry` and `shape` are), which leaves what run_game_row leaves at a fraction of its cost
// (spec M18-D7 T5.1). game_row_matches knows the row by `entry` and `shape`, as for the generic bridge.
bool override_with_game_row(uint32_t address, xkrnl::NativeEntry entry, const xkrnl::CallShape& shape,
                            game::recomp::Function bridge);
// Whole native Cpu functions already implement the guest return/register contract.
// Track their slots for clear_overrides without inserting a second adapter bridge.
bool override_with_function(uint32_t address, game::recomp::Function entry);
// Startup ownership check for a fused caller: both the actual slot and its
// adapter/shape must still be the selected game row (M16 native-hierarchy).
bool game_row_matches(uint32_t address, xkrnl::NativeEntry entry, const xkrnl::CallShape& shape);
// Makes every translated call of the function at `address` stop the run, naming `name`: an XDK function the hybrid
// host traps (redirect=yes with no replacement, AGENTS "Working with Ghidra"), whose translation would drive hardware
// that is not there. False when the translation has no entry there.
bool override_with_trap(uint32_t address, const char* name);
// What a trap does. The default prints `native: the game called <name> at 0x<address>, which has no replacement` and
// stops the process; tests install a handler that records it (and returns, so the trapped call returns EAX as it was).
using TrapHandler = void (*)(const char* name, uint32_t address);
void set_trap_handler(TrapHandler handler);   // nullptr restores the default
// Puts every translation back (tests).
void clear_overrides();
// A counter that changes whenever an override changes what a slot holds (spec M20-D2's resolved calls hold while it
// keeps its value).
const uint32_t* slot_generation();

// Whether a host function of call shape `shape` pops what the original at `address` pops: its RET n, which the
// translation's dispatch table records (game::recomp::original_ret_bytes). A function of another count would leave the
// caller's stack wrong. True when the translation knows no RET n there. On false, `err` says what each pops.
bool pops_like_original(uint32_t address, const xkrnl::CallShape& shape, std::string& err);

// Runs `entry` on `c`'s registers through a GuestFrame (call_external and the bridges both do), leaving what the
// hybrid host's guest->host switch leaves (spec M14-D10).
void run_adapter(game::recomp::Cpu& c, xkrnl::NativeEntry entry);
// Runs a decompiled game function's adapter as the hybrid host's register-keeping entry runs the function
// (host/patch/register_keeper.cpp) through that switch, leaving what the two leave.
void run_game_row(game::recomp::Cpu& c, xkrnl::NativeEntry entry, const xkrnl::CallShape& shape);

}  // namespace native
