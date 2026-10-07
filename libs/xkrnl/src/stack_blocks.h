#pragma once
// A guest thread's stack block (spec M4b-D13, M14-D8), laid out the same on every host:
//
//   block: [guard, no access][host stack][guard, no access][guest stack]
//          low addresses                      high addresses
//
// The hybrid host (x86/stack_switch.cpp) runs host code on the host stack and guest code on the guest stack, in
// deterministic mode. A native host runs only translated guest code on the guest stack (its host code stays on the
// OS thread's stack), but it allocates the same block, at the same moment, so the arena's layout, and every guest
// address on a guest stack, is the same as the hybrid host's (spec M14-D10).
#include <cstdint>

namespace xkrnl::detail {

struct KernelState;
struct ThreadContext;
struct ThreadStacks;

// Whether a guest thread of `k` runs on a stack block: in deterministic mode on a host that switches stacks (spec
// M4b-D13), and in every mode on a native host (Config::guest_stack_blocks, spec M14-D8).
bool uses_stack_blocks(const KernelState& k);

// Allocates `t`'s block from the arena for a guest stack of `guest_stack_bytes` (rounded up to 64 KB), commits the
// host and guest stacks, and fills t.stacks: block, block_size, sw.host_low, sw.host_high and sw.guest_sp (the guest
// stack's first ESP, kGuestStackTopGap below the block's top). Guest addresses throughout. Stops the process when the
// arena is full: a thread without a stack cannot run.
void allocate_thread_stack_block(ThreadContext& t, uint32_t guest_stack_bytes);

// Readies a block for translated guest code (a native host, spec M14-D8): writes the terminal SEH record (Next = -1,
// no handler) and points the thread's fs:[0], its KPCR's NT_TIB.ExceptionList, at it, as the hybrid host's guest code
// finds it in deterministic mode.
void start_native_guest_stack(ThreadContext& t);

// The guest address of the block's terminal SEH record, 16 bytes below the top of its host stack: the hybrid host
// puts its first exception registration there (Next = -1), so it is where fs:[0] points when guest code starts.
uint32_t terminal_seh_record(const ThreadStacks& s);

}  // namespace xkrnl::detail
