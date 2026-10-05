#include "state_storage.h"

#include <xplat/xplat.h>

#include <cstdio>
#include <new>
#include <utility>

namespace xkrnl::detail {
namespace {

size_t slot_bytes() {
    const size_t granularity = xplat_vm_granularity();
    return (sizeof(KernelState) + granularity - 1) / granularity * granularity;
}

}  // namespace

KernelState* create_state(Config config, HostHooks hooks) {
    if (config.deterministic && config.arena.base) {
        void* wanted = static_cast<uint8_t*>(config.arena.base) - kStateSlotBelowArena;
        void* slot = xplat_vm_reserve_fixed(wanted, slot_bytes());
        if (slot && xplat_vm_commit(slot, slot_bytes(), XPLAT_VM_READ | XPLAT_VM_WRITE)) {
            return new (slot) KernelState(std::move(config), hooks, /*in_fixed_slot=*/true);
        }
        if (slot) xplat_vm_release(slot);
        if (hooks.log) {
            char line[200];
            std::snprintf(line, sizeof line,
                          "kernel state: the fixed slot at 0x%08X is not available; the state is on the host heap, so "
                          "runs may differ by stale host pointers in guest memory",
                          unsigned(reinterpret_cast<uintptr_t>(wanted)));
            hooks.log(LogLevel::Warn, line);
        }
    }
    return new KernelState(std::move(config), hooks, /*in_fixed_slot=*/false);
}

void StateDeleter::operator()(KernelState* state) const {
    if (!state) return;
    if (state->in_fixed_slot) {
        state->~KernelState();
        xplat_vm_release(state);   // the slot is its own reservation
    } else {
        delete state;
    }
}

}  // namespace xkrnl::detail
