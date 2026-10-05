#include "state_storage.h"

#include <xplat/xplat.h>

#include <cstdio>
#include <cstdlib>
#include <new>
#include <utility>

namespace xkrnl::detail {
namespace {

static_assert(sizeof(KernelState) <= kKernelStateSlotBytes, "the host's state slot is too small for KernelState");

size_t committed_bytes() {
    const size_t page = xplat_vm_page_size();
    return (sizeof(KernelState) + page - 1) / page * page;
}

}  // namespace

KernelState* create_state(Config config, HostHooks hooks) {
    if (config.deterministic && config.state_slot.base) {
        void* slot = config.state_slot.base;
        if (config.state_slot.size < committed_bytes() ||
            !xplat_vm_commit(slot, committed_bytes(), XPLAT_VM_READ | XPLAT_VM_WRITE)) {
            std::fprintf(stderr, "xkrnl: cannot commit %zu bytes at the kernel state slot %p\n", committed_bytes(), slot);
            std::abort();
        }
        try {
            return new (slot) KernelState(std::move(config), hooks, /*in_fixed_slot=*/true);
        } catch (...) {
            xplat_vm_decommit(slot, committed_bytes());   // the host keeps the reservation; give the pages back
            throw;
        }
    }
    return new KernelState(std::move(config), hooks, /*in_fixed_slot=*/false);
}

void StateDeleter::operator()(KernelState* state) const {
    if (!state) return;
    if (state->in_fixed_slot) {
        state->~KernelState();
        xplat_vm_decommit(state, committed_bytes());   // the slot's reservation belongs to the host
    } else {
        delete state;
    }
}

}  // namespace xkrnl::detail
