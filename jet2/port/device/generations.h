// When did a resource's memory last change? Windows tells Jet2 through MEM_WRITE_WATCH which pages were written
// (host/watch.cpp); the Vita has no such thing, so here every call through which the game can change a resource's
// memory raises the generation of the resource's base address (hooks.h lists the calls).
//
// The counts are in two tables, each indexed by its own mix of the address, and hold no keys. A write raises the
// resource's count in both, and its generation is the lower of the two: it always rises with a write of the resource,
// and with a write of another one only while that one shares the lower count. A buffer the game fills every frame
// therefore moves a neighbour's generation until its count has passed the other table's, and never again. (With one
// table a mesh that shared a slot with such a buffer looked written every frame and was never kept.) It is lock-free,
// as resources are registered on the game's loader threads while the main thread draws.
#pragma once

#include <stdint.h>

#include <algorithm>
#include <atomic>

namespace jet2::device {

class Generations {
public:
    static constexpr unsigned SLOTS = 1u << 14;   // of a table: 64 KB

    // The memory of the resource at base changed (or is about to: Lock is told before the game writes).
    void written(uintptr_t base) {
        folded_[fold(base)].fetch_add(1, std::memory_order_release);
        mixed_[mix(base)].fetch_add(1, std::memory_order_release);
    }
    // Any memory may have changed: a mission's files were loaded.
    void everything_written() { all_.fetch_add(1, std::memory_order_release); }

    // Never 0, and different after any written(base) or everything_written() since: both counts only rise.
    uint32_t of(uintptr_t base) const {
        return 1 + std::min(folded_[fold(base)].load(std::memory_order_acquire),
                            mixed_[mix(base)].load(std::memory_order_acquire)) +
               all_.load(std::memory_order_acquire);
    }
    // Rises when base is written and when everything is, so what it said before stands exactly as long as base was not
    // written since (a write to another base of the same place can raise it too). One line of memory where of() reads
    // two, and the one that neighbouring resources share: a kept draw compares this (kept_table.h).
    uint32_t since(uintptr_t base) const {
        return folded_[fold(base)].load(std::memory_order_acquire) + all_.load(std::memory_order_acquire);
    }
    // How many times everything was written.
    uint32_t epoch() const { return all_.load(std::memory_order_acquire); }

private:
    // Resources lie 16 bytes apart at least, and large ones 4 KB apart.
    static unsigned fold(uintptr_t base) { return unsigned((base >> 4) ^ (base >> 16)) & (SLOTS - 1); }
    static unsigned mix(uintptr_t base) { return (uint32_t(base >> 4) * 0x9E3779B1u) >> 18; }   // Knuth's multiplier
    static_assert(SLOTS == 1u << (32 - 18));

    std::atomic<uint32_t> folded_[SLOTS] = {}, mixed_[SLOTS] = {};
    std::atomic<uint32_t> all_{0};
};

}  // namespace jet2::device
