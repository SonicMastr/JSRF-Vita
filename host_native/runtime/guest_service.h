#pragma once
// game::guest's service on the native host (game/include/game/guest.h, spec M20-D2): decompiled code's calls to guest
// functions it cannot name at compile time (virtual calls, callbacks, functions not decompiled yet).
//
// The registry holds every decompiled row: its address, the compile-time bridge its slot runs when the row is the one
// selected there, and its word invoker (xkrnl/adapter.h), which calls the function from dwords. A call goes:
//   - directly to the row, with no guest stack touched, when the target is a row's address, that row's bridge is what
//     the target's slot holds now (the row is selected and no other override owns the slot), and the call's
//     convention and stack dwords are the row's: decompiled code calling decompiled code, no bridge;
//   - otherwise to whatever the target's slot or externals entry runs, on the calling thread's Cpu: the arguments and
//     native::kHostReturnAddress pushed on its guest stack, ECX and EDX loaded, EAX the target and EBX, ESI, EDI and
//     EBP 0 (what the hybrid host's switch starts a routine with, spec M14-D10, as native::call_guest does), and
//     afterwards ESP and the caller's EBX, ESI, EDI and EBP put back. A row reached this way runs through its bridge.
#include <game/recomp/runtime.h>
#include <xkrnl/adapter.h>

#include <cstdint>
#include <vector>

namespace native {

struct GuestServiceRow {
    uint32_t address = 0;
    game::recomp::Function bridge = nullptr;   // what the target's slot holds when this row is selected there
    xkrnl::WordInvoker direct = nullptr;
    xkrnl::CallConv convention = xkrnl::CallConv::None;
    uint32_t stack_bytes = 0;   // the row's stack argument bytes (its call shape)
    bool host_library = false;  // an XDK replacement (not a decompiled game row): the split worker may not run it
};

// Installs game::guest's service with `rows` as the registry (replacing an earlier one).
void install_guest_service(const std::vector<GuestServiceRow>& rows);
// The registry of every row of the override lists (game_overrides.h) and `extra` (the XDK replacements, spec M20-D3,
// each with what its slot holds once it is installed): the boot's.
void install_guest_service_for_game_rows(const std::vector<GuestServiceRow>& extra = {});
void uninstall_guest_service();

// How the calls went: run directly, or through the translation (or an adapter).
struct GuestServiceCounts {
    uint64_t direct = 0;
    uint64_t translated = 0;
};
GuestServiceCounts guest_service_counts();

}  // namespace native
