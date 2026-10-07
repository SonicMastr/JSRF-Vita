#pragma once
// Where the KernelState object lives (spec M4b-D12). In deterministic mode it is placement-constructed in the slot the
// host reserved at a fixed address (Config::state_slot, 0x0A000000 in jsrf.exe) instead of on the host heap.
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

// A new KernelState: in `config.state_slot` when `config.deterministic` and a slot is given, otherwise on the host
// heap. There is no fallback between the two: a slot that cannot be committed ends the process (like the pool and
// the arena, nothing the guest could be given would exist without it); the host checks the slot before it starts.
KernelState* create_state(Config config, HostHooks hooks);

}  // namespace xkrnl::detail
