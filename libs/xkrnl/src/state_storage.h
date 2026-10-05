#pragma once
// Where the KernelState object lives (spec M4b-D12). In deterministic mode on the host's fixed arena it is placed at
// a fixed address, 16 MB below the arena (0x0F000000 for the arena at 0x10000000), instead of on the host heap.
// Why: every kernel function reads the current KernelState through state(), so its address ends up as a stale value
// in the stack words that host frames leave below a guest thread's stack pointer. The guest runs on the same stack,
// and a game that copies an uninitialised struct (the lighting code at 0x00150A70 copies a D3DLIGHT8 whose Specular
// alpha it never sets) copies that stale word into guest memory, where the lockstep hash sees a different host-heap
// address in every run (survey section 10.0: 0x12160CCC).
#include <cstddef>
#include <cstdint>

#include "kernel_state.h"
#include "xkrnl/kernel.h"

namespace xkrnl::detail {

constexpr uintptr_t kStateSlotBelowArena = 0x01000000;

// A new KernelState: in the fixed slot when `config.deterministic` and the config names a fixed arena and the slot is
// free; otherwise on the host heap (and a warning through hooks.log when it was wanted but unavailable).
KernelState* create_state(Config config, HostHooks hooks);

}  // namespace xkrnl::detail
