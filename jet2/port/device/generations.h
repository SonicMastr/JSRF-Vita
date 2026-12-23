// When did a resource's memory last change? Windows tells Jet2 through MEM_WRITE_WATCH which pages were written
// (host/watch.cpp); the Vita has no such thing, so here every call through which the game can change a resource's
// memory raises the generation of the resource's base address (hooks.h lists the calls).
//
// The table is indexed by a mix of the address and holds no keys: two resources sharing a slot only make each other's
// data look written, which costs one extra hash and can never hide a write. It is lock-free, as resources are
// registered on the game's loader threads while the main thread draws.
#pragma once

#include <stdint.h>

#include <atomic>

namespace jet2::device {

class Generations {
public:
    static constexpr unsigned SLOTS = 1u << 16;

    // The memory of the resource at base changed (or is about to: Lock is told before the game writes).
    void written(uintptr_t base) { slots_[slot(base)].fetch_add(1, std::memory_order_release); }
    // Any memory may have changed: a mission's files were loaded.
    void everything_written() { all_.fetch_add(1, std::memory_order_release); }

    // Never 0, and different after any written(base) or everything_written() since: both counts only rise.
    uint32_t of(uintptr_t base) const {
        return 1 + slots_[slot(base)].load(std::memory_order_acquire) + all_.load(std::memory_order_acquire);
    }
    // How many times everything was written.
    uint32_t epoch() const { return all_.load(std::memory_order_acquire); }

private:
    // Resources lie 16 bytes apart at least, and large ones 4 KB apart.
    static unsigned slot(uintptr_t base) { return unsigned((base >> 4) ^ (base >> 16)) & (SLOTS - 1); }

    std::atomic<uint32_t> slots_[SLOTS] = {};
    std::atomic<uint32_t> all_{0};
};

}  // namespace jet2::device
