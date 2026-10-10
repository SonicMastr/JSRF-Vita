#include "stack_blocks.h"

#include <xplat/xplat.h>
#include <xmem/guest.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>

#include "kernel_state.h"
#include "stack_switch.h"
#include "thread_context.h"

namespace xkrnl::detail {

bool uses_stack_blocks(const KernelState& k) {
    return (k.token && stack_switch_supported()) || k.config.guest_stack_blocks;
}

void allocate_thread_stack_block(ThreadContext& t, uint32_t guest_stack_bytes) {
    KernelState& k = *t.owner;
    ThreadStacks& s = t.stacks;
    const size_t granule = 0x10000;
    const size_t guest = (size_t(guest_stack_bytes) + granule - 1) / granule * granule;
    // [guard][host stack][guard][guest stack]: the second guard makes a guest stack overflow fault instead of
    // overwriting the host stack's top frames.
    const size_t total = kStackGuardBytes + kHostStackBytes + kStackGuardBytes + guest;
    const int rw = XPLAT_VM_READ | XPLAT_VM_WRITE;
    const std::optional<uintptr_t> base = k.arena.reserve(total, granule, ArenaKind::Stack, rw);
    const uintptr_t guest_low = base ? *base + total - guest : 0;
    // The host stack is committed on every host, used or not, so the arena's committed pages are the same too.
    if (!base || !k.arena.commit(*base + kStackGuardBytes, kHostStackBytes, rw, ArenaKind::Stack) ||
        !k.arena.commit(guest_low, guest, rw, ArenaKind::Stack)) {
        std::fprintf(stderr, "xkrnl: cannot allocate a %llu-byte stack block for thread %u\n",
                     static_cast<unsigned long long>(total), t.unique_id);
        std::abort();
    }
    s.block = *base;
    s.block_size = total;
    const uintptr_t host_high = *base + kStackGuardBytes + kHostStackBytes;
    const uintptr_t first_sp = *base + total - kGuestStackTopGap;
#if defined(_M_IX86)
    s.sw.host_low = uint32_t(*base + kStackGuardBytes);
    s.sw.host_high = uint32_t(host_high);
    s.sw.guest_sp = uint32_t(first_sp);
#endif
    // The hybrid host puts the block's first exception registration (Next = -1) 16 bytes below the top of its host
    // stack, so that is where fs:[0] points when guest code starts.
    s.guest_start = xmem::guest(reinterpret_cast<const void*>(first_sp));
    s.terminal_record = xmem::guest(reinterpret_cast<const void*>(host_high - 16));
}

void start_native_guest_stack(ThreadContext& t) {
    const uint32_t terminal = t.stacks.terminal_record;
    const uint32_t record[2] = {0xFFFFFFFFu, 0};   // Next, Handler (no handler: the native host stops on a raise)
    std::memcpy(xmem::host<void>(terminal), record, sizeof record);
    std::memcpy(t.kpcr, &terminal, 4);   // NT_TIB.ExceptionList, the KPCR's first dword
}

void release_thread_stacks(ThreadContext& t) {
    if (!t.stacks.block) return;
    t.owner->arena.release(t.stacks.block, ArenaKind::Stack);
    t.stacks.block = 0;
}

}  // namespace xkrnl::detail
