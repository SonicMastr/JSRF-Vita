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
        // A slot in committed memory (jsrf.exe's image, spec M14-D1) is used as it is; a reserved one is committed.
        const bool commit = !config.state_slot.committed;
        if (config.state_slot.size < committed_bytes() ||
            (commit && !xplat_vm_commit(slot, committed_bytes(), XPLAT_VM_READ | XPLAT_VM_WRITE))) {
            std::fprintf(stderr, "xkrnl: cannot commit %llu bytes at the kernel state slot %p\n",
                         static_cast<unsigned long long>(committed_bytes()), slot);
            std::abort();
        }
        try {
            return new (slot) KernelState(std::move(config), hooks, /*in_fixed_slot=*/true);
        } catch (...) {
            if (commit) xplat_vm_decommit(slot, committed_bytes());   // the host keeps the reservation
            throw;
        }
    }
    return new KernelState(std::move(config), hooks, /*in_fixed_slot=*/false);
}

void StateDeleter::operator()(KernelState* state) const {
    if (!state) return;
    if (state->in_fixed_slot) {
        const bool committed = state->config.state_slot.committed;
        state->~KernelState();
        if (!committed) xplat_vm_decommit(state, committed_bytes());   // the slot's reservation belongs to the host
    } else {
        delete state;
    }
}

}  // namespace xkrnl::detail
