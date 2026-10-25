#include "snapshot_gate.h"

#include <xplat/xplat.h>

namespace native {

std::atomic<int> g_snapshot_gate_state{0};

namespace {
xplat_semaphore* g_semaphore = nullptr;
}

bool install_snapshot_gate() {
    if (!g_semaphore) g_semaphore = xplat_semaphore_create(0);
    g_snapshot_gate_state.store(0, std::memory_order_relaxed);
    return g_semaphore != nullptr;
}

void remove_snapshot_gate() {
    g_snapshot_gate_state.store(0, std::memory_order_relaxed);
    if (g_semaphore) xplat_semaphore_destroy(g_semaphore);
    g_semaphore = nullptr;
}

void snapshot_gate_begin() {
    if (g_semaphore) g_snapshot_gate_state.store(1, std::memory_order_release);
}

void snapshot_gate_end() {
    if (g_snapshot_gate_state.exchange(0, std::memory_order_acq_rel) == 2) xplat_semaphore_post(g_semaphore);
}

void snapshot_gate_wait_slow() {
    int expected = 1;
    if (g_snapshot_gate_state.compare_exchange_strong(expected, 2, std::memory_order_acq_rel)) {
        while (!xplat_semaphore_wait_timeout_ns(g_semaphore, 1000000000ull)) {
        }
    }   // else the state was 0 already (ready), or 2 (not possible: one draw thread)
}

}  // namespace native
